// Binning and validation adapted from qwe7989199/VSFilterMod PR #11
// (608d2d9), GPL-2.0-or-later. This client uses the renderer's own queue.
#pragma once
#include "Device.h"
#include "../../subtitles/Parallel.h"
#include "../../subtitles/SeparableFilter.h"
#include "../../subtitles/DrawingJobs.h"
#ifdef __EMSCRIPTEN__
#include <emscripten.h>
#include <wasm_simd128.h>
#endif

namespace vsfm {
namespace particles {

struct Client
{
    // Independent shader paths. In particular, a stationary shutter half
    // and an affine step use different coefficient layouts on WebGPU.
    enum Method : unsigned {
        Sharp = 1, Unshifted = 2, Axis = 4, Linear = 8, Affine = 16,
        Asymmetric = 32, Spilled = 64, SharedMask = 128
    };
    struct Profile {
        int64_t cpu = 0, gpu = 0;
        uint64_t checked = 0;
        unsigned samples = 0, slow = 0, cooldown = 0;
        bool unsupported = false;
#ifdef VMOD_NATIVE_REGION
        int lastTime = 0;
        unsigned trial = 0, wins = 0;
#endif
    } profiles[2][3][2], *current = nullptr;
    Packet data;
    Config config{};
    CRect bounds;
    unsigned atlasWords = 0, variants = 0;
    volatile LONG pending = 0, exceptions = 0;
    std::vector<unsigned> counts, boxes;
    bool automatic = false;
    int64_t start = 0, prepared = 0;

    static int64_t Now()
    {
#ifdef __EMSCRIPTEN__
        return (int64_t)(emscripten_get_now()*1000.);
#else
        LARGE_INTEGER t;
        QueryPerformanceCounter(&t);
        return t.QuadPart;
#endif
    }

    void Unsupported(int time)
    {
#ifdef VMOD_NATIVE_REGION
        current->lastTime=time;
#else
        (void)time;
#endif
        // A shutter at the first or last instant of a move can be
        // asymmetric for just one frame. Back off on consecutive misses.
        if(automatic && current->unsupported) current->cooldown = 12;
        current->unsupported = true;
    }

    bool Begin(int w, int h, int count, int moving, int time)
    {
        const int mode = vmod::particleMode();
        if(!mode || (mode==1 && moving<16384) || count<4096 || (unsigned)count>MaxJobs ||
           w<=0 || h<=0 || (unsigned)w>MaxWidth || (unsigned)h>MaxHeight) return false;
        automatic = mode==1;
        current = &profiles[moving!=0][count<16384 ? 0 : count<49152 ? 1 : 2][w*h>2359296];
        Profile& p = *current;
        if(p.cooldown)
        {
            if(!--p.cooldown) p = Profile();
            return false;
        }
#ifdef VMOD_NATIVE_REGION
        // Repainting the same unsupported shutter endpoint is a single
        // miss. Do not suppress the next twelve distinct frames after
        // pausing on an endpoint or requesting its preview twice.
        if(automatic && p.unsupported && p.lastTime==time) return false;
#else
        (void)time;
#endif
        start = Now();
        prepared = 0;
        data.jobCount = unsigned(count);
        if(!vmod::mapParticles(data,size_t(w)*h*4)) return false;
        if(!data.atlas) data.atlas.reset(new uint32_t[MaxAtlas]);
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
#ifndef __EMSCRIPTEN__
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
                _mm256_storeu_si256((__m256i*)(data.bins+i),start);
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
#endif
        for(; i<tiles; ++i)
        {
            data.bins[i] = cursor;
            for(int k=0; k<parts; ++k)
            {
                auto& a = counts[k*tiles+i];
                unsigned m = a;
                a = cursor;
                cursor += m;
            }
            if(cursor-data.bins[i]>8192) return 0;
        }
        return cursor;
    }

    // Each part owns whole events. Count tiles before the same worker
    // moves on to another block, while the freshly packed jobs are hot.
    static constexpr int MaxParts = 32;
    unsigned rowStart[MaxParts], firstJob[MaxParts+1];
    int tiles = 0;

    void StartBins(int h, int parts)
    {
        tiles = config.pitch*((h+Tile-1)/Tile);
        counts.resize(tiles*parts);
        boxes.resize(config.count);
        firstJob[parts] = config.count;
    }

    void Count(int k, unsigned first, unsigned last, int w, int h)
    {
        const int pitch = config.pitch;
        unsigned rows = 0;
        firstJob[k] = first;
        auto histogram = counts.data()+k*tiles;
        memset(histogram,0,tiles*sizeof(unsigned));
        for(unsigned i=first; i<last; ++i)
        {
            const Job& a = data.jobs[i];
            rows += a.MaskUnits();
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
        rowStart[k] = rows;
    }

#ifndef __EMSCRIPTEN__
    // Pack only the part of each tile touched by this run. Job order and
    // the original tile lists stay intact. The appended pairs are an
    // absolute 12:12:4:4 rectangle and its pixel offset in the transfer.
    void PackTiles()
    {
        static_assert(Tile==16 && MaxWidth<=4096 && MaxHeight<=4096, "packed tile");
        const unsigned area=config.width*config.height;
        if(area<256*1024 || config.count>area/40) return;
        unsigned cursor=config.bins, pixels=0;
        const int right=config.left+config.width, bottom=config.top+config.height;
        // Avoid chasing every job in a dense run only to reject the
        // footprint. The offset table is already hot and read-only.
        unsigned active=0;
        for(int y=config.top; y<bottom; y+=Tile)
        {
            unsigned index=y/Tile*config.pitch+config.left/Tile;
            for(int x=config.left; x<right; x+=Tile,++index)
                active+=data.bins[index]!=data.bins[index+1];
        }
        if(active*Tile*Tile>area*3/4 || 2*active>data.binCapacity-cursor) return;

        for(int y=config.top; y<bottom; y+=Tile)
        {
            unsigned index=y/Tile*config.pitch+config.left/Tile;
            for(int x=config.left; x<right; x+=Tile,++index)
            {
                const unsigned first=data.bins[index], last=data.bins[index+1];
                if(first==last) continue;
                int l=x+int(Tile), t=y+int(Tile), r=x, b=y;
                for(unsigned k=first; k<last; ++k)
                {
                    const Job& a=data.jobs[data.bins[k]];
                    const int u=(short)a.xy, v=(short)(a.xy>>16);
                    const int pad=2*(((a.shape>>16)&15)+((a.shape>>20)&15));
                    l=min(l,u); t=min(t,v);
                    r=max(r,u+int(a.shape&255)+pad);
                    b=max(b,v+int((a.shape>>8)&255)+pad);
                }
                l=max(l,x); t=max(t,y);
                r=min(r,min(right,x+int(Tile)));
                b=min(b,min(bottom,y+int(Tile)));
                if(l>=r || t>=b) return;
                data.bins[cursor++]=unsigned(l)|(unsigned(t)<<12)|(unsigned(r-l-1)<<24)|(unsigned(b-t-1)<<28);
                data.bins[cursor++]=pixels;
                pixels+=(r-l)*(b-t);
                if(pixels>area/2) return;
            }
        }
        config.patches=(cursor-config.bins)/2;
        config.pixels=pixels;
        config.bins=cursor;
    }

    enum class Transfer { Gather, Publish, Compare };

    template<Transfer way>
    bool TransferTiles(const SubPicDesc& spd)
    {
        volatile LONG mismatch=0;
        const auto* rects=data.bins+config.bins-2*config.patches;
        DrawingRows(config.patches,256,[&](int lo,int hi) {
            for(int i=lo; i<hi; ++i)
            {
                unsigned rect=rects[2*i];
                const int x=rect&4095, y=(rect>>12)&4095;
                const int w=((rect>>24)&15)+1, h=(rect>>28)+1;
                uint32_t* packed=data.pixels+rects[2*i+1];
                for(int j=0; j<h; ++j)
                {
                    auto* row=(BYTE*)spd.bits+ptrdiff_t(y+j)*spd.pitch+4*x;
                    if(way==Transfer::Gather) memcpy(packed,row,4*w);
                    else if(way==Transfer::Publish) memcpy(row,packed,4*w);
                    else if(memcmp(row,packed,4*w)) { InterlockedOr(&mismatch,1); return; }
                    packed+=w;
                }
            }
        },192,65536);
        return !mismatch;
    }
#endif

    // Prefix sums give disjoint output spans in script order, even when
    // worker threads finish out of order. No atomic colour operations.
    bool Bin(int parts)
    {
        const int pitch = config.pitch;
        for(int k=0; k<parts; ++k)
        {
            unsigned rows = rowStart[k];
            rowStart[k] = config.maskRows;
            config.maskRows += rows;
        }
#ifndef __EMSCRIPTEN__
        // rowStart holds word offsets on Vulkan. Only the allocation
        // counter is rounded back to whole shader-side rows.
        const unsigned wordsPerRow = config.side/2;
        if(!wordsPerRow) return false;
        config.maskRows = (config.maskRows+wordsPerRow-1)/wordsPerRow;
#endif
        const unsigned cursor = Offsets(tiles,parts);
        if(cursor>data.binCapacity || cursor<=(unsigned)tiles+1) return false;
        data.bins[tiles] = cursor;
        DrawingJobs(parts,[&](int k) {
            unsigned row = rowStart[k];
            auto dst = counts.data()+k*tiles;
            for(unsigned i=firstJob[k]; i<firstJob[k+1]; ++i)
            {
                Job& a = data.jobs[i];
                a.maskRow = row;
                row += a.MaskUnits();
                unsigned box = boxes[i];
                if(!box) continue;
                int first = box&65535, nx = (box>>16)&255, ny = box>>24;
                for(int v=0; v<ny; ++v)
                    for(int u=0; u<nx; ++u) data.bins[dst[first+v*pitch+u]++] = i;
            }
        });
        config.bins = cursor;
        config.atlas = pending;
        config.left = bounds.left/Tile*Tile;
        config.top = bounds.top/Tile*Tile;
        config.width = bounds.right-config.left;
        config.height = bounds.bottom-config.top;
        if(!Valid(config)) return false;
#ifndef __EMSCRIPTEN__
        PackTiles();
#endif
        current->unsupported = false;
        prepared = Now()-start;
        return true;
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
#ifdef __EMSCRIPTEN__
        const auto* still = spd.still;
        const bool cached = still && spd.bits==still->surface && spd.w==still->width &&
            spd.h==still->height && spd.pitch==4*spd.w && w*h>=spd.w*spd.h/2;
#endif
        DrawingRows(h,w,[&](int lo,int hi) {
#ifdef __EMSCRIPTEN__
            const auto fill = wasm_i32x4_splat((int)config.background);
            for(int y=lo; y<hi; ++y)
            {
                const BYTE* row = line(y);
                const BYTE* src = cached ? (const BYTE*)still->original +
                    size_t(config.top+y)*spd.pitch+4*config.left : nullptr;
                auto diff = wasm_i32x4_splat(0);
                int x=0;
                for(; x+4<=w; x+=4)
                {
                    const auto expected = src ? wasm_v128_load(src+4*x) : fill;
                    diff = wasm_v128_or(diff,wasm_v128_xor(expected,wasm_v128_load(row+4*x)));
                }
                if(!wasm_v128_any_true(diff))
                {
                    const BYTE* pixel = (const BYTE*)&config.background;
                    for(; x<w; ++x) if(memcmp(row+4*x,src ? src+4*x : pixel,4)) break;
                    if(x==w) continue;
                }
                InterlockedOr(&changed,1);
                break;
            }
#else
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
#endif
        },64,1048576);
#ifdef __EMSCRIPTEN__
        // Never substitute the still for earlier paint, even if the
        // same script used a clean surface at the previous timestamp.
        if(cached && !changed) { config.stillWidth=spd.w; return; }
#endif
        config.uniform = !changed;
        if(!config.uniform)
            DrawingRows(h,w,[&](int lo,int hi) {
                for(int y=lo; y<hi; ++y) memcpy(data.pixels+y*w,line(y),w*4);
            },64,1048576);
    }

    // Never publish a failed readback. For each size and workload class
    // check three CPU frames and every previously unseen exposure variant.
    // The CPU renders the reference in place, so a mismatch needs no undo.
    template<class Cpu>
    void Draw(SubPicDesc& spd, CRect& box, Cpu cpu)
    {
        Profile& p = *current;
        const unsigned shader = config.side==MaxSide ? 4 : 2*config.rotated + (config.side==LargeSide);
        const int64_t t = Now();
        const int w = config.width, h = config.height;
#ifndef __EMSCRIPTEN__
        data.output=0;
        if(!vmod::mapParticleSurface(config,data)) { cpu(); return; }
#ifdef VMOD_NATIVE_REGION
        auto* pass = spd.regionPass;
        if(pass && !pass->intervals.empty())
        {
            if(!config.patches || !pass->gradient)
                pass->Touch(CRect(config.left,config.top,config.left+w,config.top+h));
            else
            {
                // PackTiles emits disjoint tiles in row-major order. Gather
                // and Publish only visit their patches. A CPU fallback still
                // calls Preserve on its own full drawing bounds.
                const auto* end=data.bins+config.bins;
                const auto* patch=end-2*config.patches;
                auto band=[](unsigned rect) { return int((rect>>12)&0xff0u); };
                while(patch!=end)
                {
                    const int x=*patch&4095, y=band(*patch);
                    do { patch+=2; } while(patch!=end && band(*patch)==y);
                    const unsigned last=patch[-2];
                    pass->Touch(CRect(x,y,int(last&4095)+int((last>>24)&15)+1,(std::min)(y+16,int(config.top)+h)));
                }
            }
        }
        if(pass && !pass->particles.IsRectEmpty())
        {
            // The shader keeps the original tile coordinates for bin
            // reads and packs the requested rectangle from offset zero.
            const unsigned x=bounds.left-config.left, y=bounds.top-config.top;
            data.output=4u | (pass->rgba ? 0u : 1u) | (pass->straight ? 0u : 2u) |
                        (x<<4) | (y<<8);
            config.background = 0xff000000u;
            config.uniform = 1;
        }
        else
#endif
        if(config.patches) TransferTiles<Transfer::Gather>(spd);
        else
#endif
        Background(spd);
        // Eight exposure paths for each of the five shader sizes, then
        // the background paths and private region formats. A shifted
        // origin needs a separate check from a tile-aligned full frame.
        unsigned input = config.uniform;
#ifdef __EMSCRIPTEN__
        if(config.stillWidth) input = 2;
#else
        if(config.patches) input = 3;
        if(data.output) input=(data.output&7u)+(data.output>=16u ? 4u : 0u);
#endif
        const uint64_t methods = (uint64_t(variants) << (8*shader)) | (uint64_t(1) << (40+input));
        const bool probe = p.samples<3 || (methods & ~p.checked);
        std::function<void()> preserve;
#ifdef VMOD_CSRI
        if(!probe && spd.backup) preserve = [&] {
            spd.Preserve(CRect(config.left,config.top,config.left+w,config.top+h));
        };
#endif
        if(!vmod::runParticles(config,data,preserve)) { cpu(); return; }
        const int64_t elapsed = prepared + Now()-t;
        int64_t reference = 0;
        CRect expected = box;
        expected |= bounds;
        if(probe)
        {
            const int64_t before = Now();
            cpu();
#ifdef VMOD_NATIVE_REGION
            if(data.output && box==bounds) pass->PackReference();
#endif
            reference = Now()-before;
            if(box.left!=expected.left || box.top!=expected.top || box.right!=expected.right || box.bottom!=expected.bottom) { vmod::rejectParticles(); return; }
        }
        const int64_t copyStart = Now();
        volatile LONG mismatch = 0;
#ifndef __EMSCRIPTEN__
#ifdef VMOD_NATIVE_REGION
        if(data.output)
        {
            if(probe)
            {
                const int width=bounds.Width();
                DrawingRows(bounds.Height(),width,[&](int lo,int hi) {
                    const size_t i=size_t(lo)*width;
                    if(memcmp(pass->frame+i,data.pixels+i,size_t(hi-lo)*width*4))
                        InterlockedOr(&mismatch,1);
                },32,128*1024);
            }
            else
            {
                pass->result=data.pixels;
                pass->dirty=false;
                pass->ready=true;
            }
        }
        else
#endif
        if(config.patches)
        {
            if(!probe) TransferTiles<Transfer::Publish>(spd);
            else if(!TransferTiles<Transfer::Compare>(spd)) mismatch=1;
        }
        else
#endif
        DrawingRows(h,w,[&](int lo,int hi) {
            for(int y=lo; y<hi; ++y)
            {
                BYTE* dst = (BYTE*)spd.bits+(ptrdiff_t)(config.top+y)*spd.pitch+4*config.left;
                const void* src = data.pixels+y*w;
                if(!probe) memcpy(dst,src,w*4);
                else if(memcmp(dst,src,w*4)) { InterlockedOr(&mismatch,1); break; }
            }
        },64,1048576);
        if(mismatch) { vmod::rejectParticles(); return; }
        if(!probe) box |= bounds;
        int64_t duration = elapsed + Now()-copyStart;
#ifdef VMOD_NATIVE_REGION
        if(data.output) duration=elapsed; // Comparing the probe is not part of a normal frame.
#endif
        if(probe)
        {
            p.checked |= methods;
            if(!p.cpu || reference<p.cpu) p.cpu = reference;
            if(!p.gpu || duration<p.gpu) p.gpu = duration;
            if(++p.samples==3 && automatic)
            {
#ifdef VMOD_NATIVE_REGION
                // After all three comparisons have passed, a GPU leaving
                // idle can still be at its initial clock. For a direct
                // result, measure a few ordinary frames before committing
                // to a long cooldown. Keep rejecting clear losses at once.
                if(data.output)
                {
                    if(p.gpu*10>=p.cpu*16) p.cooldown=120;
                    else if(p.gpu*100>=p.cpu*98) p.trial=6;
                }
                else
#endif
                if(p.gpu*10>=p.cpu*9) p.cooldown=120;
            }
        }
        else
        {
            if(automatic)
            {
                p.slow = duration*10>p.cpu*14 ? p.slow+1 : 0;
                if(p.slow>=3) p.cooldown = 90;
#ifdef VMOD_NATIVE_REGION
                if(p.trial)
                {
                    if(!data.output) p.cooldown=120;
                    else
                    {
                        if(duration*100<p.cpu*98) ++p.wins;
                        if(!--p.trial && p.wins<2) p.cooldown=120;
                    }
                }
#endif
            }
        }
    }
};
}
}
