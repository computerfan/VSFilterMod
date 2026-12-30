#include "stdafx.h"
#include "NoiseClient.h"
#if VSFM_NATIVE_GPU
#include "NoiseProtocol.h"
#include "ComputeSession.h"
#include "STS.h"
#include "Parallel.h"
#include <memory>
#include <new>
#include <cmath>

namespace vsfm {
namespace gpu {
namespace {
static unsigned NoisePreference(bool allowed)
{
    wchar_t s[16];
    const DWORD n = vsfm::gpu::Preference(L"VSFILTERMOD_NOISE_BACKEND", allowed, s);
    if(!n || n >= _countof(s)) return Cpu;
    if(!_wcsicmp(s, L"auto")) return Both;
    if(!_wcsicmp(s, L"opengl")) return OpenGL;
    if(!_wcsicmp(s, L"vulkan")) return Vulkan;
    return Cpu;
}

struct Profile
{
    unsigned samples[2] = {};
    int64_t device[2] = {}, cpu = 0;
    unsigned slow = 0, reject = 0;
    unsigned last = ~0u;
    unsigned cooldown = 0;
    unsigned pair = 0, splitSlow = 0;
    bool togetherOff = false;
    bool settled = false; // the processor draws these fills: no device is needed for them
    double fraction = 0;

    unsigned Pick(unsigned available, bool automatic, bool& probe) const
    {
        available &= ~reject;
        unsigned selected = Cpu;
        int64_t best = cpu;
        for(unsigned i=0; i<2; i++)
        {
            const unsigned bit = 1u << i;
            if(!(available & bit)) continue;
            if(samples[i] < 2)
            {
                probe = true;
                return bit;
            }
            if(!automatic || (device[i] * 10 < cpu * 9 && device[i] < best))
            {
                selected = bit;
                best = device[i];
            }
        }
        return selected;
    }
};

// A sparse subtitle should never pay for a rectangular GPU readback.
// Use stratified centre samples to keep eligibility cheap.
static bool Dense(const BYTE* src, ptrdiff_t pitch, int w, int h)
{
    int count = 0;
    for(int y=0; y<16; y++)
    {
        const BYTE* p = src + pitch * ((2*y+1)*h/32);
        for(int x=0; x<32; x++)
            count += p[2*((2*x+1)*w/64)] != 0;
    }
    return count >= 192;
}

static bool Parameters(uint32_t* p, MOD_GRADIENT& g, int slot, int w, int h)
{
    const MOD_NOISE& n = g.noise[slot];
    if(n.nstops < 2 || n.nstops > 8 || unsigned(n.screen) > 1 || unsigned(n.type) > 1 ||
       n.octaves < 1 || n.octaves > 6 || !(n.scale >= 0.5)) return false;
    p[0] = w;
    p[1] = h;
    p[2] = n.octaves;
    p[3] = n.type;
    p[4] = n.nstops;
    p[5] = n.screen;
    p[6] = 255 - (g.alphas[slot] & 255);
    p[7] = 255 - g.fadalpha;
    memcpy(p+8, n.stops, 4*n.nstops);
    double x,y;
    g.basecoords(g.xoffset, h-1, n.screen, x, y);
    const double stretch = fabs(n.stretch) > .01 ? n.stretch/100. : .0001;
    const double a[] = {x, y, n.cosa, n.sina, stretch, n.offset, n.scale,
                        n.seed*17.137, n.seed*7.913, n.z+n.seed*3.271, n.warp, n.contrast};
    for(double v : a) if(!std::isfinite(v)) return false;
    // Keep floor -> int well defined in all octaves on both devices.
    const double radius = fabs(x)+w+fabs(y)+h;
    const double bound = (radius*(1+1/fabs(stretch))+fabs(n.offset))/n.scale +
                         fabs(a[7])+fabs(a[8])+fabs(a[9])+2*fabs(a[10])+64;
    if(bound > 25000000) return false;
    static_assert(16*4 + sizeof(a) == Params*4, "shader inputs");
    memcpy(p+16, a, sizeof(a));
    return true;
}
}

struct Client : Channel<Header>
{
    unsigned ready = 0, requested = Cpu;
    unsigned barred = 0; // backends whose colours were wrong
    unsigned known = 0;  // those that were ready when the session ended for want of work
    bool started = false, trace = false, dead = false, split = false;
    bool canTryGL = false, waiting = false, adaptive = false;
    int64_t freq = 0;
    Profile profile[3][2][3];
    Profile* watch = nullptr;
    int64_t cpuStart = 0;

    Client()
    {
        wchar_t flag[4];
        trace = GetEnvironmentVariableW(L"VSFILTERMOD_NOISE_TRACE", flag, _countof(flag)) == 1 && flag[0] == L'1';
        const DWORD n = GetEnvironmentVariableW(L"VSFILTERMOD_NOISE_SPLIT", flag, _countof(flag));
        split = n == 1 && flag[0] == L'1';
        adaptive = !n;
        LARGE_INTEGER f;
        QueryPerformanceFrequency(&f);
        freq = f.QuadPart;
    }
    void Log(const char* action, unsigned backend, int64_t cpu=0, int64_t gpu=0) const
    {
        if(!trace) return;
        char msg[256];
        const int n = sprintf_s(msg, "VSFM noise %s backend=%u cpu=%.3f gpu=%.3f ms\n",
            action, backend, cpu*1000./freq, gpu*1000./freq);
        OutputDebugStringA(msg);
        const HANDLE err = GetStdHandle(STD_ERROR_HANDLE);
        if(n > 0 && err && err != INVALID_HANDLE_VALUE)
        {
            DWORD written;
            WriteFile(err, msg, (DWORD)n, &written, nullptr);
        }
    }

    bool Start(unsigned mode)
    {
        requested = mode;
        const bool opened = Open(Effect::Noise, mode & ~barred);
        if(opened) Log("launch", mode);
        else if(busy && !waiting) Log("busy", Cpu); // another script has the card: the processor draws this one
        waiting = !opened && busy;
        return opened;
    }

    void Fail()
    {
        // (a session that has just ended for want of work is no failure)
        if(Expired()) return Rest();
        Log("fallback", Cpu);
        dead = true;
        Close();
    }

    // The session ended for want of work. What is known of the processor stays; a device is measured and checked anew.
    void Rest()
    {
        Log("released", ready);
        Close();
        known |= ready;
        ready = 0;
        started = canTryGL = false;
        watch = nullptr;
        for(auto& area : profile) for(auto& warp : area) for(Profile& b : warp)
            if(!b.settled) b = Profile();
    }

    Profile& Kind(const MOD_NOISE& n, int w, int h)
    {
        return profile[w*h <= 524288 ? 0 : w*h <= 2359296 ? 1 : 2]
                      [n.warp != 0][n.octaves == 1 ? 0 : n.octaves <= 3 ? 1 : 2];
    }

    void Tidy()
    {
        if(Expired()) Rest();
    }

    bool Waits() const { return waiting; }

    // Without a session: this fill waits for one, unless the processor was found to be the better one for its kind
    void Resume(MOD_GRADIENT& g, int slot, int w, int h, const BYTE* src, ptrdiff_t step)
    {
        uint32_t parameters[Params];
        if(!Dense(src, step, w, h) || !Parameters(parameters, g, slot, w, h)) return;
        Profile& b = Kind(g.noise[slot], w, h);
        if(!b.settled)
        {
            if(!Start(requested) && !busy) dead = true;
        }
        else if(b.cooldown) b.cooldown--;
        else if(requested == Both && b.cpu)
        {
            watch = &b;
            cpuStart = Now();
        }
    }

    void TryGL()
    {
        canTryGL = false;
        started = false;
        hdr->prepare = OpenGL;
        hdr->success = 0;
        launch = Now();
        if(!Submit()) Fail();
        else Log("probe-gl", OpenGL);
    }

    void Reject(unsigned backend)
    {
        rejected = true;
        ready &= ~backend;
        barred |= backend;
        if(canTryGL) TryGL();
        else if(!ready) Fail();
    }

    bool Ready()
    {
        if(dead || started) return !dead && ready;
        // Startup is asynchronous. Frames continue on CPU during shader or
        // driver initialization, even in single-backend diagnostic modes.
        const DWORD status = PollStartup(freq);
        if(status == WAIT_OBJECT_0)
        {
            started = true;
            if(hdr->prepare)
            {
                // A rejected Vulkan backend must never be re-enabled by
                // the completion of a later OpenGL initialization.
                if(hdr->success) ready |= hdr->available & OpenGL;
                hdr->prepare = 0;
                Log(hdr->success ? "gl-ready" : "gl-unavailable", ready, 0, Now()-launch);
            }
            else
            {
                ready = hdr->available & requested;
                canTryGL = requested == Both && ready == Vulkan;
                if((hdr->available & Reused) && (ready & Vulkan)) Log("reuse", Vulkan);
                Log("ready", ready, 0, Now()-launch);
                if(hdr->available & Aligned) Log("direct", Vulkan);
            }
            if(!ready) Fail();
        }
        else if(status != WAIT_TIMEOUT) Fail();
        return started && !dead;
    }

    // The process may lose CPU cores to the player, or settle at a different
    // sustained clock. Only arm a fresh comparison after several slow draws.
    // Wall time includes the final mix, so allow more slack than on probes.
    void Finish()
    {
        if(!watch) return;
        Profile& b = *watch;
        watch = nullptr;
        const int64_t elapsed = Now()-cpuStart;
        int64_t fastest = INT64_MAX;
        for(unsigned i=0; i<2; i++)
            if(((ready | known) & ~barred & (1u<<i)) && b.samples[i]) fastest = min(fastest,b.device[i]);
        if(fastest == INT64_MAX) return;
        const bool slow = elapsed > freq/250 && elapsed*10 > b.cpu*22 && elapsed*2 > fastest*3;
        b.slow = slow ? b.slow+1 : 0;
        if(b.slow < 3) return;
        Log("recheck", Cpu, elapsed, fastest);
        b = Profile();
        b.cooldown = 90;
    }

    // The last rows of the image can be filled in parallel with the device.
    // A result buffer has space for the full extent. Only shorten the device
    // dispatch, never change the already calculated base coordinates.
    int Tail(Profile& b, unsigned& backend, int w, int h)
    {
        // Discrete GPUs can overlap an independent tail on the CPU.
        // Let an explicit 0 or 1 override this on either kind of device.
        if(!split && !(adaptive && (hdr->available & Discrete) && (ready & Vulkan))) return 0;
        if(requested != Both || w*h < 524288 || h < 96 || !b.cpu) return 0;
        unsigned best = 0;
        for(unsigned i=0; i<2; ++i)
            if((ready & ~b.reject & (1u<<i)) && b.samples[i] >= 2 &&
               (!best || b.device[i] < b.device[best-1])) best = 1u<<i;
        if(!best || b.togetherOff) return 0;
        const int64_t gpu = b.device[best-1];
        // For a highly asymmetric pair there is little time to save.
        if(gpu*8 < b.cpu || gpu > b.cpu*2 || min(gpu,b.cpu) < freq/400) return 0;
        if(b.pair != best)
        {
            b.pair = best;
            b.splitSlow = 0;
            b.fraction = (double)gpu / (gpu+b.cpu);
            Log("split", best, b.cpu, gpu);
        }
        backend = best;
        const int rows = (int)(h*b.fraction+4) & ~7;
        return max(8,min(h-8,rows));
    }

    void Balance(Profile& b, unsigned backend, int rows, int h, int64_t cpu, int64_t gpu, int64_t total)
    {
        // Estimate per-row rates from this draw, but limit how quickly a
        // transient preemption can move the dividing line.
        const double share = (double)rows/h;
        if(cpu > 0 && gpu > 0)
        {
            const double c = cpu/share, g = gpu/(1-share);
            const double diff = g/(c+g) - b.fraction;
            b.fraction = min(.75,max(.08,b.fraction + max(-.08,min(.08,.4*diff))));
        }
        const int64_t solo = min(b.cpu,b.device[backend-1]);
        b.splitSlow = total >= solo ? b.splitSlow+1 : 0;
        if(b.splitSlow >= 3)
        {
            b.togetherOff = true;
            Log("solo",backend,cpu,gpu);
        }
    }

    const DWORD* Draw(MOD_GRADIENT& g, int slot, int w, int h, const BYTE* src, ptrdiff_t step)
    {
        if(Expired()) Rest();
        if(!hdr)
        {
            Resume(g, slot, w, h, src, step);
            return nullptr;
        }
        if(!Ready() || !Dense(src, step, w, h) || !Parameters(hdr->data, g, slot, w, h)) return nullptr;
        Profile& b = Kind(g.noise[slot], w, h);
        // Avoid opening a second graphics context simply because the CPU
        // is competitive. Keep the fallback for a rejected or very slow
        // Vulkan device. An explicit OpenGL request bypasses this policy.
        if(canTryGL && b.samples[0] >= 2 &&
           ((b.reject & Vulkan) || b.device[0] >= 2*b.cpu))
        {
            TryGL();
            return nullptr;
        }
        bool probe = false;
        unsigned backend = b.Pick(ready, requested == Both, probe);
        const int tail = probe ? 0 : Tail(b, backend, w, h);
        b.settled = !backend;
        if(!probe && backend != b.last)
        {
            b.last = backend;
            b.slow = 0;
            Log("selected", backend, b.cpu, backend ? b.device[backend-1] : 0);
        }
        if(!backend)
        {
            if(b.cooldown) b.cooldown--;
            else if(requested == Both && b.cpu)
            {
                watch = &b;
                cpuStart = Now();
            }
            return nullptr;
        }

        Touch();

        // Overlapping the full CPU reference with the device can hide a
        // fast renderer on a shared-memory GPU. Use the last verification
        // to measure it alone before switching to CPU or starting WGL.
        const unsigned k = backend-1;
        const bool separate = probe && requested == Both && b.samples[k] == 1 &&
            (canTryGL ? b.device[k]*2 >= b.cpu : b.device[k]*10 >= b.cpu*9);
        std::unique_ptr<DWORD[]> ref;
        if(probe)
        {
            ref.reset(new(std::nothrow) DWORD[(size_t)w*h]);
            if(!ref) return nullptr;
        }
        hdr->success = 0;
        hdr->backend = backend;
        hdr->data[1] = h-tail;
        if(separate) Log("isolate", backend, b.cpu, b.device[k]);
        const int64_t start = Now();
        if(!Submit() || (separate && !Completed())) { Fail(); return nullptr; }
        int64_t cpu = 0;
        if(probe || tail)
        {
            const int64_t before = separate ? Now() : start;
            const int firstRow = probe ? 0 : h-tail;
            DWORD* target = probe ? ref.get() : static_cast<DWORD*>(Output(hdr));
            ParallelRows(h-firstRow, w, [&](int lo, int hi) {
                for(int y=firstRow+lo; y<firstRow+hi; y++)
                {
                    const BYTE* a = src + y*step;
                    DWORD* row = target + (size_t)y*w;
                    for(int x=0; x<w; x+=256)
                        g.noiseRow(x, h-1-y, slot, min(256, w-x), a+2*x, row+x);
                }
            }, 4, 2048);
            cpu = Now()-before;
        }

        if(!separate && !Completed())
        {
            Fail();
            return nullptr;
        }
        const int64_t elapsed = (probe ? hdr->finished : Now()) - start;
        if(!hdr->success || elapsed <= 0)
        {
            Log("error", backend);
            Reject(backend);
            return nullptr;
        }
        const DWORD* result = static_cast<const DWORD*>(Output(hdr));
        if(probe)
        {
            for(int y=0; y<h; y++)
            {
                const BYTE* a = src + y*step;
                const size_t first = (size_t)y*w;
                for(int x=0; x<w; x++)
                    if(a[2*x] && ref[first+x] != result[first+x])
                    {
                        Log("mismatch", backend);
                        Reject(backend);
                        return nullptr;
                    }
            }
            // The first dispatch may still include lazy driver setup.
            if(!b.cpu || cpu < b.cpu) b.cpu = cpu;
            if(!b.samples[k] || elapsed < b.device[k]) b.device[k] = elapsed;
            b.samples[k]++;
            Log("verified", backend, cpu, elapsed);
        }
        else if(tail)
        {
            Balance(b, backend, tail, h, cpu, hdr->finished-start, elapsed);
        }
        else if(requested == Both)
        {
            // Hysteresis for transient spikes. Switch only to another
            // validated device, or to the CPU if none remains competitive.
            b.slow = elapsed * 10 > b.cpu * 14 ? b.slow+1 : 0;
            if(b.slow >= 3)
            {
                b.reject |= backend;
                b.cooldown = 45;
                Log("slow", backend, b.cpu, elapsed);
            }
        }
        if(trace) Log(tail ? "render-split" : probe ? "render-probe" : "render",backend,cpu,elapsed);
        return result;
    }
};

Host::~Host() { delete client; }

void Host::Allow(bool on)
{
    AcquireSRWLockExclusive(&lock);
    delete client;
    client = nullptr;
    disabled = false;
    allowed = on;
    ReleaseSRWLockExclusive(&lock);
}

void Host::Tidy()
{
    if(!client || !TryAcquireSRWLockExclusive(&lock)) return;
    client->Tidy();
    ReleaseSRWLockExclusive(&lock);
}

Fill::~Fill()
{
    if(!host) return;
    if(host->client) host->client->Finish();
    ReleaseSRWLockExclusive(&host->lock);
}

const DWORD* Fill::Get(MOD_GRADIENT& g, int slot, int w, int h, const BYTE* src, ptrdiff_t step)
{
    if(!Dimensions(w,h) || w*h < 131072) return nullptr;
    Host* hst = CurrentHost();
    if(!hst || !TryAcquireSRWLockExclusive(&hst->lock)) return nullptr;
    host = hst;
    if(host->disabled) return nullptr;
    if(!host->client)
    {
        const unsigned mode = NoisePreference(host->allowed);
        if(!mode) { host->disabled = true; return nullptr; }
        uint32_t parameters[Params];
        if(!Dense(src,step,w,h) || !Parameters(parameters,g,slot,w,h)) return nullptr;
        std::unique_ptr<Client> c(new(std::nothrow) Client);
        if(!c || (!c->Start(mode) && !c->Waits()))
        {
            if(c) c->Log("unavailable", mode);
            host->disabled = true;
            return nullptr;
        }
        host->client = c.release();
        return nullptr;
    }
    const DWORD* pixels = nullptr;
    try { pixels = host->client->Draw(g, slot, w, h, src, step); }
    catch(const std::bad_alloc&) { host->client->Fail(); }
    if(host->client->dead)
    {
        delete host->client;
        host->client = nullptr;
        host->disabled = true;
    }
    return pixels;
}

}
}
#endif
