#pragma once

#include <atomic>
#include <cstdint>
#include <cstring>
#include <memory>
#include <new>
#include <vector>
#ifdef __wasm_simd128__
#include <wasm_simd128.h>
#endif

namespace vsfm {
// A moving word can revisit any of its 8 by 8 fractional pixel placements.
// The owner discards these copies when either outline changes. Only the two
// ordinary coverage planes are eligible, independent of paint and clipping.
class WebMasks
{
    struct Entry
    {
        std::unique_ptr<uint8_t[]> pixels;
        uint64_t id = 0;
        int w = 0, h = 0;
    };
    Entry entries[64];
    const double blur, reach, gx, gy;
    unsigned held = 0;
    const bool bodyOnly; // a plain Gaussian cannot produce an outline

    // Shared across all contexts and helpers in this Wasm module. A miss
    // or a failed optional allocation always leaves normal drawing intact.
    static constexpr unsigned Limit = 16*1024*1024;
    inline static std::atomic<unsigned> used{0};

    WebMasks(double b, double r, double x, double y, bool body)
        : blur(b), reach(r), gx(x), gy(y), bodyOnly(body) {}

    static void StoreBody(uint8_t* out, const uint8_t* pair, unsigned n)
    {
        unsigned i = 0;
#ifdef __wasm_simd128__
        for(; i+16<=n; i+=16)
        {
            const auto a = wasm_v128_load(pair+2*i);
            const auto b = wasm_v128_load(pair+2*i+16);
            wasm_v128_store(out+i,wasm_i8x16_shuffle(a,b,0,2,4,6,8,10,12,14,16,18,20,22,24,26,28,30));
        }
#endif
        for(; i<n; ++i) out[i] = pair[2*i];
    }

    static void LoadBody(uint8_t* pair, const uint8_t* in, unsigned n)
    {
        unsigned i = 0;
#ifdef __wasm_simd128__
        const auto z = wasm_i32x4_splat(0);
        for(; i+16<=n; i+=16)
        {
            const auto a = wasm_v128_load(in+i);
            wasm_v128_store(pair+2*i,wasm_i8x16_shuffle(a,z,0,16,1,17,2,18,3,19,4,20,5,21,6,22,7,23));
            wasm_v128_store(pair+2*i+16,wasm_i8x16_shuffle(a,z,8,16,9,17,10,18,11,19,12,20,13,21,14,22,15,23));
        }
#endif
        for(; i<n; ++i) { pair[2*i] = in[i]; pair[2*i+1] = 0; }
    }

public:
    static uint64_t NewId()
    {
        static std::atomic<uint64_t> next{1};
        return next.fetch_add(1,std::memory_order_relaxed);
    }

    static WebMasks* Prepare(std::unique_ptr<WebMasks>& owner, double b, double r, double x, double y, bool body)
    {
        if(owner && owner->blur==b && owner->reach==r && owner->gx==x && owner->gy==y && owner->bodyOnly==body)
            return owner.get();
        owner.reset();
        if(used.fetch_add(sizeof(WebMasks),std::memory_order_relaxed) <= Limit-sizeof(WebMasks))
        {
            owner.reset(new(std::nothrow) WebMasks(b,r,x,y,body));
            if(owner) return owner.get();
        }
        used.fetch_sub(sizeof(WebMasks),std::memory_order_relaxed);
        return nullptr;
    }

    ~WebMasks()
    {
        used.fetch_sub(sizeof(WebMasks)+held,std::memory_order_relaxed);
    }

    bool Read(int phase, int w, int h, uint8_t* out, uint64_t& id) const
    {
        const auto& e = entries[phase];
        if(!e.pixels || e.w!=w || e.h!=h) return false;
        if(bodyOnly) LoadBody(out,e.pixels.get(),unsigned(w)*h);
        else memcpy(out,e.pixels.get(),2u*w*h);
        id = e.id;
        return true;
    }

    void Keep(int phase, int w, int h, const uint8_t* src, uint64_t& id)
    {
        auto& e = entries[phase];
        const unsigned bytes = (bodyOnly ? 1u : 2u)*w*h;
        if(e.pixels || bytes>Limit/4-held) return;
        if(used.fetch_add(bytes,std::memory_order_relaxed) <= Limit-bytes)
        {
            e.pixels.reset(new(std::nothrow) uint8_t[bytes]);
            if(e.pixels)
            {
                held += bytes;
                if(bodyOnly) StoreBody(e.pixels.get(),src,bytes);
                else memcpy(e.pixels.get(),src,bytes);
                e.w = w;
                e.h = h;
                e.id = id = NewId();
                return;
            }
        }
        used.fetch_sub(bytes,std::memory_order_relaxed);
    }
};

// A new word with animated blur can have exactly the same fill, pen
// and fractional placement as its predecessor. Keep one unfiltered mask
// per worker. Exclude the variable filter margin, including in row bounds.
class WebCoverage
{
    struct Range { int first[2], end[2]; };
    std::unique_ptr<uint8_t[]> image;
    std::unique_ptr<Range[]> range;
    uint64_t shape = 0;
    int phase = 0, width = 0, height = 0;

public:
    bool Read(uint64_t id, int sub, int pad, int w, int h, uint8_t* pixels,
              std::vector<int>* from, std::vector<int>* to) const
    {
        if(shape!=id || phase!=sub || width!=w-2*pad || height!=h-2*pad) return false;
        for(int i=0; i<2; ++i)
        {
            from[i].assign(h,w);
            to[i].assign(h,0);
        }
        for(int y=0; y<height; ++y)
        {
            std::memcpy(pixels+2*((y+pad)*w+pad),image.get()+2*y*width,2*width);
            for(int i=0; i<2; ++i)
                if(range[y].first[i]<range[y].end[i])
                {
                    from[i][y+pad] = range[y].first[i]+pad;
                    to[i][y+pad] = range[y].end[i]+pad;
                }
        }
        return true;
    }

    void Keep(uint64_t id, int sub, int pad, int w, int h, const uint8_t* pixels,
              const std::vector<int>* from, const std::vector<int>* to)
    {
        const int cols=w-2*pad, rows=h-2*pad;
        if(rows<1 || cols<1 || size_t(rows)*(sizeof(Range)+2*cols)>512*1024) return;
        for(int y=0; y<h; ++y)
            for(int i=0; i<2; ++i)
                if(from[i][y]<to[i][y] &&
                   (y<pad || y>=h-pad || from[i][y]<pad || to[i][y]>w-pad)) return;
        if(width!=cols || height!=rows)
        {
            std::unique_ptr<Range[]> next(new(std::nothrow) Range[rows]);
            std::unique_ptr<uint8_t[]> data(new(std::nothrow) uint8_t[2*cols*rows]);
            if(!next || !data) return;
            image.swap(data);
            range.swap(next);
            width=cols;
            height=rows;
        }
        shape=id;
        phase=sub;
        for(int y=0; y<height; ++y)
        {
            std::memcpy(image.get()+2*y*width,pixels+2*((y+pad)*w+pad),2*width);
            for(int i=0; i<2; ++i)
            {
                range[y].first[i]=from[i][y+pad]-pad;
                range[y].end[i]=to[i][y+pad]-pad;
            }
        }
    }
};
}
