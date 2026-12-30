#pragma once
#include "NativeBackend.h"
#if VSFM_NATIVE_SURFACE
#include "ComputeSession.h"
#include "ParticleProtocol.h"
#include "Parallel.h"
#include "SeparableFilter.h"
#include <vector>
#include <algorithm>

namespace vsfm {
namespace particles {
using gpu::Now;

// One instance per DynamicDrawings cache. Neither the cache nor a channel
// is shared across scripts. Jobs are built after the sorted slots are known.
struct Client : gpu::Channel<Packet>
{
    struct Profile {
        int64_t cpu = 0, gpu = 0;
        unsigned samples = 0, slow = 0, cooldown = 0, checked = 0;
        unsigned lost = 0, good = 0; // how often the processor was chosen; draws on the card since
        bool rendered = false;

        // The processor draws the next runs of this kind: four times as many each time, up to about a thousand times.
        // The device then ends for want of work, and is not started again and again for scenes it is no help with.
        void Rest(unsigned runs)
        {
            cooldown = runs << 2*(std::min)(lost,5u);
            ++lost;
            good = 0;
        }
        void Again()
        {
            const unsigned n = lost;
            *this = Profile();
            lost = n;
        }
    } profiles[2][3][2], *current = nullptr;
    bool allowed = false; // by the setting of the script's host
    bool available = false, automatic = false, trace = false, disabled = false, waiting = false;
    int64_t freq = 0, start = 0, prepared = 0;
    Config config{};
    CRect bounds;
    unsigned atlasWords = 0, synced = 0, variants = 0, localKiB = 0;
    volatile LONG pending = 0, exceptions = 0;
    std::vector<unsigned> counts, boxes;

    void Log(const char* action, int64_t cpu=0, int64_t gpu=0) const
    {
        if(!trace) return;
        char msg[256];
        int n = sprintf_s(msg,"VSFM particles %s jobs=%u motion=%u side=%u exceptions=%ld localKiB=%u cpu=%.3f gpu=%.3f prep=%.3f ms\n",
            action,config.count,config.moving,config.side,exceptions,localKiB,cpu*1000./freq,gpu*1000./freq,prepared*1000./freq);
        OutputDebugStringA(msg);
        HANDLE err = GetStdHandle(STD_ERROR_HANDLE);
        if(n>0 && err && err!=INVALID_HANDLE_VALUE)
        {
            DWORD written;
            WriteFile(err,msg,(DWORD)n,&written,nullptr);
        }
    }

    void Fail(const char* reason)
    {
        Log(reason);
        // (a session that has just ended for want of work is no failure)
        disabled = !Expired();
        Reset();
    }

    // Without a device. The owner sends the stamps again when atlasWords is 0.
    void Reset()
    {
        Close();
        available = false;
        atlasWords = synced = 0;
        for(auto& motion : profiles) for(auto& count : motion) for(Profile& p : count)
            if(!p.cooldown) p.Again();
    }

    // Called for every frame: a session that ended for want of work leaves its buffers here.
    void Tidy()
    {
        if(!Expired()) return;
        Log("released");
        Reset();
    }

    void Unsupported()
    {
        Log("unsupported");
        // A single frame at a cut or seek can exceed the mask budget.
        // Keep a proven profile for the next attempt, but back off on
        // consecutive misses or a batch that has never rendered.
        if(automatic && !current->rendered) current->Rest(12);
        current->rendered = false;
    }

    bool Ready(int moving)
    {
        if(disabled) return false;
        if(!freq)
        {
            wchar_t s[16]{};
            const DWORD n = gpu::Preference(L"VSFILTERMOD_PARTICLE_BACKEND",allowed,s);
            if(!n || n>=_countof(s) || (_wcsicmp(s,L"auto") && _wcsicmp(s,L"vulkan")))
            {
                disabled = true;
                return false;
            }
            automatic = !_wcsicmp(s,L"auto");
            trace = GetEnvironmentVariableW(L"VSFILTERMOD_PARTICLE_TRACE",s,_countof(s))==1 && s[0]=='1';
            LARGE_INTEGER f;
            QueryPerformanceFrequency(&f);
            freq = f.QuadPart;
        }
        // The cached CPU blitter is cheaper than two transfers on short
        // runs and on drawings without a shutter. Do not even start a device.
        if(automatic && moving<16384) return false;
        if(available) return true;
        if(!hdr)
        {
            if(Open(gpu::Effect::Drawings,1)) Log("launch");
            else if(!busy) Fail("unavailable");
            else if(!waiting) Log("busy"); // another script has the card: the processor draws this frame
            waiting = busy;
            return false;
        }
        const DWORD status = PollStartup(freq);
        if(status==WAIT_OBJECT_0)
        {
            if(hdr->prepare)
            {
                if(!hdr->success) { Fail("unavailable"); return false; }
                hdr->prepare = 0;
                available = true;
                Log("compiled",0,Now()-launch);
            }
            else if(!(hdr->available&1)) Fail("unavailable");
            else
            {
                available = true;
                if(hdr->available & gpu::Reused) Log("reuse");
                Log(hdr->available&2 ? "ready-direct" : "ready-staged",0,Now()-launch);
            }
        }
        else if(status!=WAIT_TIMEOUT) Fail("unavailable");
        return available;
    }

    bool Begin(int w, int h, int count, int moving)
    {
        if(count<4096 || (unsigned)count>MaxJobs || w<=0 || h<=0 ||
           (unsigned)w>MaxWidth || (unsigned)h>MaxHeight) return false;
        Profile& p = profiles[moving!=0][count<16384 ? 0 : count<49152 ? 1 : 2][w*h>2359296];
        if(p.cooldown)
        {
            if(!--p.cooldown) p.Again();
            return false;
        }
        if(!Ready(moving)) return false;
        current = &p;
        Touch();
        start = Now();
        prepared = 0;
        variants = 0;
        exceptions = 0;
        config = {};
        config.count = count;
        config.moving = moving;
        config.side = Side;
        config.pitch = (w+Tile-1)/Tile;
        return true;
    }

    // Prefix sums for eight adjacent tiles at a time. Each worker still
    // receives its own consecutive span inside each tile in paint order.
    unsigned Offsets(int tiles, int parts)
    {
        unsigned cursor = tiles+1;
        int i = 0;
        if(parts>1 && vsfm::HasAVX2())
        {
            const auto limit = _mm256_set1_epi32(8192);
            for(; i+8<=tiles; i+=8)
            {
                auto* row = counts.data()+i;
                auto total = _mm256_setzero_si256();
                for(int k=0; k<parts; ++k)
                    total = _mm256_add_epi32(total,_mm256_loadu_si256((const __m256i*)(row+k*tiles)));
                if(_mm256_movemask_epi8(_mm256_cmpgt_epi32(total,limit)))
                {
                    _mm256_zeroupper();
                    return 0;
                }
                auto s = _mm256_add_epi32(total,_mm256_slli_si256(total,4));
                s = _mm256_add_epi32(s,_mm256_slli_si256(s,8));
                auto carry = _mm256_permute2x128_si256(s,s,0x08);
                s = _mm256_add_epi32(s,_mm256_shuffle_epi32(carry,0xff));
                auto start = _mm256_add_epi32(_mm256_set1_epi32(cursor),_mm256_sub_epi32(s,total));
                cursor += _mm256_extract_epi32(s,7);
                _mm256_storeu_si256((__m256i*)(hdr->bins+i),start);
                for(int k=0; k<parts; ++k)
                {
                    auto* p = (__m256i*)(row+k*tiles);
                    auto a = _mm256_loadu_si256(p);
                    _mm256_storeu_si256(p,start);
                    start = _mm256_add_epi32(start,a);
                }
            }
            _mm256_zeroupper();
        }
        for(; i<tiles; ++i)
        {
            hdr->bins[i] = cursor;
            for(int k=0; k<parts; ++k)
            {
                auto& a = counts[k*tiles+i];
                unsigned m = a;
                a = cursor;
                cursor += m;
            }
            if(cursor-hdr->bins[i]>8192) return 0;
        }
        return cursor;
    }

    // Each part counts the tiles touched by its own consecutive events.
    // Prefix sums give disjoint output spans in script order, even when
    // worker threads finish out of order. No atomic colour operations.
    bool Bin(int w, int h)
    {
        const int pitch = config.pitch;
        const int tiles = pitch*((h+Tile-1)/Tile);
        const unsigned n = config.count;
        const int parts = min(16,1+(int)n/4096);
        counts.assign(tiles*parts,0);
        boxes.resize(n);
        // Count live mask words while binning. These two passes already visit
        // every job, including jobs without a visible colour. A shadow
        // and its body can straddle two parts, so composite reads the
        // matching shadow's offset by job index.
        unsigned wordStart[16]{};
        ParallelFor(parts,[&](int k) {
            unsigned words = 0;
            auto histogram = counts.data()+k*tiles;
            for(unsigned i=n*k/parts; i<n*(k+1)/parts; ++i)
            {
                const Job& a = hdr->jobs[i];
                words += a.MaskWords();
                boxes[i] = 0;
                if(!((a.color|a.outline)>>24)) continue;
                const int x = (short)a.xy, y = (short)(a.xy>>16);
                const int pad = 2*(((a.shape>>16)&15)+((a.shape>>20)&15));
                const int l = max(0,x), t = max(0,y);
                const int r = min(w,x+(int)(a.shape&255)+pad);
                const int b = min(h,y+(int)((a.shape>>8)&255)+pad);
                if(l>=r || t>=b) continue;
                const int x0 = l/Tile, y0 = t/Tile, nx = (r-1)/Tile+1-x0, ny = (b-1)/Tile+1-y0;
                boxes[i] = (y0*pitch+x0) | (nx<<16) | (ny<<24);
                for(int v=0; v<ny; ++v)
                    for(int u=0; u<nx; ++u) ++histogram[(y0+v)*pitch+x0+u];
            }
            wordStart[k] = words;
        });
        unsigned maskWords = 0;
        for(int k=0; k<parts; ++k)
        {
            const unsigned words = wordStart[k];
            wordStart[k] = maskWords;
            maskWords += words;
        }
        // Per-job offsets are in packed words. The buffer allocator
        // still counts whole rows at the shader variant's maximum pitch.
        const unsigned wordsPerRow = config.side/2;
        if(!wordsPerRow) return false;
        config.maskRows = (maskWords+wordsPerRow-1)/wordsPerRow;
        const unsigned cursor = Offsets(tiles,parts);
        if(cursor>MaxBins || cursor<=(unsigned)tiles+1) return false;
        hdr->bins[tiles] = cursor;
        ParallelFor(parts,[&](int k) {
            unsigned word = wordStart[k];
            auto dst = counts.data()+k*tiles;
            for(unsigned i=n*k/parts; i<n*(k+1)/parts; ++i)
            {
                Job& a = hdr->jobs[i];
                a.maskRow = word;
                word += a.MaskWords();
                unsigned box = boxes[i];
                if(!box) continue;
                int first = box&65535, nx = (box>>16)&255, ny = box>>24;
                for(int v=0; v<ny; ++v)
                    for(int u=0; u<nx; ++u) hdr->bins[dst[first+v*pitch+u]++] = i;
            }
        });
        config.bins = cursor;
        config.atlas = pending;
        // Only persistent sharp stamps survive to the next request.
        // The temporary CPU exceptions begin at atlasWords every frame.
        config.cached = synced;
        config.left = bounds.left/Tile*Tile;
        config.top = bounds.top/Tile*Tile;
        config.width = bounds.right-config.left;
        config.height = bounds.bottom-config.top;
        prepared = Now()-start;
        return Valid(config);
    }

    // Inspect every row before omitting a constant background. A subtitle
    // plane may already contain paint from any earlier layer.
    void Background(const SubPicDesc& spd)
    {
        const int w = config.width, h = config.height;
        auto line = [&](int y) {
            return (const BYTE*)spd.bits+(ptrdiff_t)(config.top+y)*spd.pitch+4*config.left;
        };
        memcpy(&config.background,line(0),4);
        volatile LONG changed = 0;
        ParallelRows(h,w,[&](int lo,int hi) {
            const __m256i fill = _mm256_set1_epi32((int)config.background);
            for(int y=lo; y<hi; ++y)
            {
                const BYTE* row = line(y);
                __m256i diff = _mm256_setzero_si256();
                int x=0;
                for(; x+8<=w; x+=8)
                    diff = _mm256_or_si256(diff,_mm256_xor_si256(fill,_mm256_loadu_si256((const __m256i*)(row+4*x))));
                if(_mm256_testz_si256(diff,diff))
                {
                    for(; x<w; ++x) if(memcmp(row+4*x,&config.background,4)) break;
                    if(x==w) continue;
                }
                InterlockedExchange(&changed,1);
                break;
            }
            _mm256_zeroupper();
        },64,1048576);
        config.uniform = !changed;
        if(!config.uniform)
            ParallelRows(h,w,[&](int lo,int hi) {
                for(int y=lo; y<hi; ++y) memcpy(hdr->pixels+y*w,line(y),w*4);
            },64,1048576);
    }

    template<class Cpu>
    void Draw(SubPicDesc& spd, CRect& box, Cpu cpu)
    {
        const unsigned slot = ExposurePipeline(config);
        if(config.maskRows && !(hdr->pipelines & (1u << slot)))
        {
            // No frame or host pointers are borrowed while a new pipeline
            // compiles. Subsequent calls poll Ready() and draw on the CPU.
            available = false;
            hdr->prepare = slot;
            hdr->success = 0;
            launch = Now();
            if(!Submit()) Fail("fallback");
            else Log("compile");
            cpu();
            return;
        }
        Profile& p = *current;
        // Verify a new shader or exposure method even after the initial
        // commissioning, e.g. when a seek switches scaling to rotation.
        const unsigned shader = config.side==MaxSide ? 4 : 2*config.rotated + (config.side==LargeSide);
        const unsigned methods = (variants | 1u) << (4*shader);
        const bool probe = p.samples<3 || (methods & ~p.checked);
        // A full CPU reference running beside the GPU can starve the
        // driver thread or share its memory bandwidth. Retry without
        // that overlap while the initial samples favour the CPU.
        const bool separate = automatic && p.samples>0 && p.samples<3 && p.gpu*10>=p.cpu*9;
        if(separate) Log("isolate",p.cpu,p.gpu);
        const int64_t t = Now();
        Background(spd);
        hdr->config = config;
        hdr->success = 0;
        if(!Submit() || (separate && !Completed())) { Fail("fallback"); cpu(); return; }

        int64_t reference = 0;
        if(probe)
        {
            const int64_t before = Now();
            try { cpu(); }
            catch(...) { Fail("allocation"); throw; }
            reference = Now()-before;
        }
        if((!separate && !Completed()) || hdr->success!=1 ||
           hdr->finished<t || hdr->finished>Now())
        {
            Fail("fallback");
            if(!probe) cpu();
            return;
        }

        localKiB = hdr->localKiB;
        synced = atlasWords;
        const int w = config.width, h = config.height;
        const int64_t copyStart = Now();
        volatile LONG mismatch = 0;
        ParallelRows(h,w,[&](int lo,int hi) {
            for(int y=lo; y<hi; ++y)
            {
                BYTE* dst = (BYTE*)spd.bits+(ptrdiff_t)(config.top+y)*spd.pitch+4*config.left;
                const void* src = hdr->pixels+y*w;
                if(!probe) memcpy(dst,src,w*4);
                else if(memcmp(dst,src,w*4)) { InterlockedExchange(&mismatch,1); break; }
            }
        },64,1048576);
        if(mismatch) { Fail("mismatch"); return; }
        if(!probe) box |= bounds;
        const int64_t duration = prepared + (probe ? hdr->finished-t+Now()-copyStart : Now()-t);
        if(probe)
        {
            p.checked |= methods;
            if(!p.cpu || reference<p.cpu) p.cpu = reference;
            if(!p.gpu || duration<p.gpu) p.gpu = duration;
            Log("verified",reference,duration);
            if(++p.samples==3)
            {
                if(automatic && p.gpu*10>=p.cpu*9) p.Rest(120);
                Log(p.cooldown ? "cpu" : "selected",p.cpu,p.gpu);
            }
        }
        else
        {
            p.rendered = true;
            Log("render",p.cpu,duration);
            if(automatic)
            {
                p.slow = duration*10>p.cpu*14 ? p.slow+1 : 0;
                if(++p.good>=1000) p.lost = 0;
                if(p.slow>=3) { p.Rest(90); Log("slow",p.cpu,duration); }
            }
        }
    }
};
}
}
#endif
