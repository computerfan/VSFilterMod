#include "stdafx.h"
#include "NoiseClient.h"
#if defined(_VSMOD) && defined(_M_X64)
#include "NoiseProtocol.h"
#include "STS.h"
#include "Parallel.h"
#include <memory>
#include <new>
#include <cmath>

namespace vsfm {
namespace gpu {
namespace {
struct Handle
{
    HANDLE h = nullptr;
    ~Handle() { if(h) CloseHandle(h); }
    Handle() = default;
    Handle(const Handle&) = delete;
    Handle& operator=(const Handle&) = delete;
};

static int64_t Now()
{
    LARGE_INTEGER t;
    QueryPerformanceCounter(&t);
    return t.QuadPart;
}

static unsigned Preference()
{
    wchar_t s[16];
    const DWORD n = GetEnvironmentVariableW(L"VSFILTERMOD_NOISE_BACKEND", s, _countof(s));
    if(!n || n >= _countof(s)) return Cpu;
    if(!_wcsicmp(s, L"auto")) return Both;
    if(!_wcsicmp(s, L"opengl")) return OpenGL;
    if(!_wcsicmp(s, L"vulkan")) return Vulkan;
    return Cpu;
}

// Attribute list limits inheritance to the five IPC handles, even when
// running inside an editor that owns inheritable files, pipes and sockets.
static bool Spawn(HANDLE (&objects)[5], HANDLE& process)
{
    HMODULE mod = nullptr;
    if(!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                          reinterpret_cast<LPCWSTR>(&Spawn), &mod)) return false;
    wchar_t path[MAX_PATH];
    DWORD n = GetModuleFileNameW(mod, path, _countof(path));
    if(!n || n >= _countof(path)) return false;
    auto slash = wcsrchr(path, L'\\');
    constexpr wchar_t worker[] = L"VSFilterMod.Noise.exe";
    if(!slash || slash+1-path+_countof(worker) > _countof(path)) return false;
    memcpy(slash+1, worker, sizeof(worker));
    if(GetFileAttributesW(path) == INVALID_FILE_ATTRIBUTES) return false;
    wchar_t cmd[MAX_PATH+160];
    if(swprintf_s(cmd, L"\"%s\" --ipc-v1 %llu %llu %llu %llu %llu", path,
            (uintptr_t)objects[0], (uintptr_t)objects[1], (uintptr_t)objects[2],
            (uintptr_t)objects[3], (uintptr_t)objects[4]) < 0) return false;
    SIZE_T bytes = 0;
    InitializeProcThreadAttributeList(nullptr, 1, 0, &bytes);
    if(!bytes) return false;
    std::unique_ptr<BYTE[]> storage(new(std::nothrow) BYTE[bytes]);
    if(!storage) return false;
    STARTUPINFOEXW si = {};
    si.StartupInfo.cb = sizeof(si);
    si.lpAttributeList = (PPROC_THREAD_ATTRIBUTE_LIST)storage.get();
    if(!InitializeProcThreadAttributeList(si.lpAttributeList, 1, 0, &bytes)) return false;
    PROCESS_INFORMATION pi = {};
    BOOL ok = UpdateProcThreadAttribute(si.lpAttributeList, 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST,
                                       objects, sizeof(objects), nullptr, nullptr) &&
        CreateProcessW(path, cmd, nullptr, nullptr, TRUE, EXTENDED_STARTUPINFO_PRESENT | CREATE_NO_WINDOW,
                       nullptr, nullptr, &si.StartupInfo, &pi);
    DeleteProcThreadAttributeList(si.lpAttributeList);
    if(!ok) return false;
    CloseHandle(pi.hThread);
    process = pi.hProcess;
    return true;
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
       n.octaves < 1 || n.octaves > 6 || !(n.scale >= 40)) return false;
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

struct Client
{
    Handle stop, send, done, mapping, process;
    Header* hdr = nullptr;
    unsigned ready = 0, requested = Cpu;
    bool started = false, trace = false, dead = false, split = false;
    int64_t freq = 0, launch = 0;
    Profile profile[3][2][3];
    Profile* watch = nullptr;
    int64_t cpuStart = 0;

    Client()
    {
        wchar_t flag[4];
        trace = GetEnvironmentVariableW(L"VSFILTERMOD_NOISE_TRACE", flag, _countof(flag)) == 1 && flag[0] == L'1';
        split = GetEnvironmentVariableW(L"VSFILTERMOD_NOISE_SPLIT", flag, _countof(flag)) == 1 && flag[0] == L'1';
        LARGE_INTEGER f;
        QueryPerformanceFrequency(&f);
        freq = f.QuadPart;
    }
    ~Client()
    {
        // No driver waits or background code in this DLL at shutdown.
        if(stop.h) SetEvent(stop.h);
        if(hdr) UnmapViewOfFile(hdr);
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
        Handle parent;
        if(!DuplicateHandle(GetCurrentProcess(), GetCurrentProcess(), GetCurrentProcess(),
                            &parent.h, SYNCHRONIZE, TRUE, 0)) return false;
        SECURITY_ATTRIBUTES sa = { sizeof(sa), nullptr, TRUE };
        stop.h = CreateEventW(&sa, TRUE, FALSE, nullptr);
        send.h = CreateEventW(&sa, FALSE, FALSE, nullptr);
        done.h = CreateEventW(&sa, FALSE, FALSE, nullptr);
        mapping.h = CreateFileMappingW(INVALID_HANDLE_VALUE, &sa, PAGE_READWRITE, 0, MapBytes, nullptr);
        if(!stop.h || !send.h || !done.h || !mapping.h) return false;
        hdr = (Header*)MapViewOfFile(mapping.h, FILE_MAP_WRITE, 0, 0, MapBytes);
        if(!hdr) return false;
        hdr->version = Protocol;
        hdr->requested = requested;
        HANDLE all[] = {parent.h, stop.h, send.h, done.h, mapping.h};
        launch = Now();
        if(!Spawn(all, process.h)) return false;
        for(HANDLE h : all) SetHandleInformation(h, HANDLE_FLAG_INHERIT, 0);
        Log("launch", mode);
        return true;
    }

    void Fail()
    {
        Log("fallback", Cpu);
        dead = true;
        if(stop.h) SetEvent(stop.h);
    }

    bool Ready()
    {
        if(dead || started) return !dead && ready;
        // Startup is asynchronous. Frames continue on CPU during shader or
        // driver initialization, even in single-backend diagnostic modes.
        if(WaitForSingleObject(done.h, 0) == WAIT_OBJECT_0)
        {
            started = true;
            ready = hdr->available & requested;
            Log("ready", ready, 0, Now()-launch);
            if(!ready || hdr->version != Protocol) Fail();
        }
        else if(WaitForSingleObject(process.h, 0) != WAIT_TIMEOUT || Now()-launch > 10*freq) Fail();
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
            if((ready & (1u<<i)) && b.samples[i]) fastest = min(fastest,b.device[i]);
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
        if(!split || requested != Both || w*h < 524288 || h < 96 || !b.cpu) return 0;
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
        if(!Ready() || !Dense(src, step, w, h) || !Parameters(hdr->data, g, slot, w, h)) return nullptr;
        const MOD_NOISE& n = g.noise[slot];
        Profile& b = profile[w*h <= 524288 ? 0 : w*h <= 2359296 ? 1 : 2]
                            [n.warp != 0][n.octaves == 1 ? 0 : n.octaves <= 3 ? 1 : 2];
        bool probe = false;
        unsigned backend = b.Pick(ready, requested == Both, probe);
        const int tail = probe ? 0 : Tail(b, backend, w, h);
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

        // Time the actual CPU implementation during commissioning, not an
        // estimate from core count. Let the two devices work concurrently.
        std::unique_ptr<DWORD[]> ref;
        if(probe)
        {
            ref.reset(new(std::nothrow) DWORD[(size_t)w*h]);
            if(!ref) return nullptr;
        }
        const uint32_t serial = ++hdr->serial;
        hdr->success = 0;
        hdr->backend = backend;
        hdr->data[1] = h-tail;
        const int64_t start = Now();
        if(!SetEvent(send.h)) { Fail(); return nullptr; }
        int64_t cpu = 0;
        if(probe || tail)
        {
            const int firstRow = probe ? 0 : h-tail;
            DWORD* target = probe ? ref.get() : reinterpret_cast<DWORD*>(hdr+1);
            ParallelRows(h-firstRow, w, [&](int lo, int hi) {
                for(int y=firstRow+lo; y<firstRow+hi; y++)
                {
                    const BYTE* a = src + y*step;
                    DWORD* row = target + (size_t)y*w;
                    for(int x=0; x<w; x+=256)
                        g.noiseRow(x, h-1-y, slot, min(256, w-x), a+2*x, row+x);
                }
            }, 4, 2048);
            cpu = Now()-start;
        }

        HANDLE both[] = {done.h, process.h};
        if(WaitForMultipleObjects(2, both, FALSE, 500) != WAIT_OBJECT_0 ||
           hdr->completed != serial || hdr->version != Protocol)
        {
            Fail();
            return nullptr;
        }
        const int64_t elapsed = (probe ? hdr->finished : Now()) - start;
        const unsigned k = backend-1;
        if(!hdr->success || elapsed <= 0)
        {
            Log("error", backend);
            ready &= ~backend;
            if(!ready) Fail();
            return nullptr;
        }
        const DWORD* result = reinterpret_cast<const DWORD*>(hdr+1);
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
                        ready &= ~backend;
                        if(!ready) Fail();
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
        return result;
    }
};

Host::~Host() { delete client; }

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
        const unsigned mode = Preference();
        if(!mode) { host->disabled = true; return nullptr; }
        if(!Dense(src,step,w,h)) return nullptr;
        std::unique_ptr<Client> c(new(std::nothrow) Client);
        if(!c || !c->Start(mode))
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
