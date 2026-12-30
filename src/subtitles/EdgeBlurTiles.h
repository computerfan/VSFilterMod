#pragma once

// Integer passes of EdgeBlur on large planes. After t passes a pixel depends
// only on the square of radius t about it. Workers read that much extra from
// the same snapshot and write only their disjoint cores to the other plane.
#include <algorithm>
#include <atomic>
#include <cstring>
#include "SeparableFilter.h"
#include "BigBlocks.h"
#include "Parallel.h"
#ifdef VMOD_WEB_HELPERS
#include "../libass-vmod/platform/WebPool.h"
#endif

namespace vsfm { namespace edge_tiles
{
    typedef unsigned short Sample;
    // Smaller cores leave fewer inactive pixels in a moving outline.
    // Keep the same eight full passes and halo on each side.
#if defined(_M_X64) && !defined(VSFM_DISABLE_SMALL_EDGE_TILES)
    enum { Width = 64, Height = 24, Steps = 8, Stride = Width + 2 * Steps,
#else
    enum { Width = 96, Height = 32, Steps = 8, Stride = Width + 2 * Steps,
#endif
           Tile = Stride * (Height + 2 * Steps) };

    struct SSE2
    {
        typedef __m128i V;
        enum { N = 8 };
        static __forceinline V load(const Sample* p) { return _mm_loadu_si128((const V*)p); }
        static __forceinline void store(Sample* p, V v) { _mm_storeu_si128((V*)p, v); }
        static __forceinline V set(int x) { return _mm_set1_epi16((short)x); }
        static __forceinline V diff(V m, V a, V b) { return _mm_or_si128(m, _mm_xor_si128(a, b)); }
        static __forceinline bool any(V m) { return _mm_movemask_epi8(_mm_cmpeq_epi8(m, set(0))) != 0xffff; }
        static __forceinline V sum(V a, V b, V c)
        {
            return _mm_add_epi16(_mm_add_epi16(a, c), _mm_add_epi16(b, b));
        }
        static __forceinline V result(V q, V c, V loss)
        {
            const V even = _mm_cmpeq_epi16(q, _mm_slli_epi16(c, 4));
            return _mm_srli_epi16(_mm_subs_epu16(q, _mm_andnot_si128(even, loss)), 4);
        }
    };

    struct AVX2
    {
        typedef __m256i V;
        enum { N = 16 };
        static __forceinline V load(const Sample* p) { return _mm256_loadu_si256((const V*)p); }
        static __forceinline void store(Sample* p, V v) { _mm256_storeu_si256((V*)p, v); }
        static __forceinline V set(int x) { return _mm256_set1_epi16((short)x); }
        static __forceinline V diff(V m, V a, V b) { return _mm256_or_si256(m, _mm256_xor_si256(a, b)); }
        static __forceinline bool any(V m) { return !_mm256_testz_si256(m, m); }
        static __forceinline V sum(V a, V b, V c)
        {
            return _mm256_add_epi16(_mm256_add_epi16(a, c), _mm256_add_epi16(b, b));
        }
        static __forceinline V result(V q, V c, V loss)
        {
            const V even = _mm256_cmpeq_epi16(q, _mm256_slli_epi16(c, 4));
            return _mm256_srli_epi16(_mm256_subs_epu16(q, _mm256_andnot_si256(even, loss)), 4);
        }
    };

    // Hold three horizontal sums in registers while walking down the tile.
    // The largest two-dimensional sum is 16 * 4080. Do the loss and shift
    // exactly once per pass, including the exception for an unchanged mean.
    template<class S, bool Check>
    inline bool pass(const Sample* src, Sample* dst, int w, int first, int end, int loss)
    {
        typedef typename S::V V;
        const V amount = S::set(loss);
        V changed = S::set(0);
        for(int i = 1; i < w - 1; i += S::N)
        {
            // Overlap the last vector. Both writes read the same source.
            const int x = (std::min)(i, w - 1 - S::N);
            const Sample* p = src + first * Stride + x;
            V a = S::sum(S::load(p - Stride - 1), S::load(p - Stride), S::load(p - Stride + 1));
            V c = S::load(p), b = S::sum(S::load(p - 1), c, S::load(p + 1));
            for(int y = first; y < end; ++y)
            {
                p += Stride;
                const V next = S::load(p), d = S::sum(S::load(p - 1), next, S::load(p + 1));
                const V r = S::result(S::sum(a, b, d), c, amount);
                if(Check) changed = S::diff(changed, r, c);
                S::store(dst + y * Stride + x, r);
                a = b;
                b = d;
                c = next;
            }
        }
        return !Check || S::any(changed);
    }

    struct Flat
    {
        size_t pitch;
        bool enabled(int, int, bool) const { return true; }
        bool initialCopy() const { return true; }
        size_t offset(int x, int y) const { return y * pitch + x; }
    };

    template<class S, class Layout>
    inline bool tile(const Sample* src, Sample* dst, const Layout& layout, int w, int h, int x, int y,
                     int steps, int loss, Sample* work, bool copy)
    {
        const int cw = (std::min)(int(Width), w - x), ch = (std::min)(int(Height), h - y);
        const int right = (std::min)(w, x + cw + steps), bottom = (std::min)(h, y + ch + steps);
        // A short last tile may borrow a few extra columns on its left.
        const int left = (std::min)((std::max)(0, x - steps), right - S::N - 2);
        const int top = (std::max)(0, y - steps), tw = right - left, th = bottom - top;
        Sample* a = work;
        Sample* b = work + Tile;
        const Sample* base = src + layout.offset(left, top);
        const typename S::V initial = S::set(*base);
        typename S::V different = S::set(0);
        for(int j = 0; j < th; ++j)
        {
            const Sample* row = src + layout.offset(left, top + j);
            for(int i = 0; i < tw; i += S::N)
            {
                const int k = (std::min)(i, tw - S::N);
                const typename S::V v = S::load(row + k);
                S::store(a + j * Stride + k, v);
                different = S::diff(different, initial, v);
            }
        }

        // A constant input including the halo is fixed. For other tiles
        // check all interior pixels of the first pass for the same property.
        const bool moved = th > 2 && S::any(different) && pass<S, true>(a, b, tw, 1, th - 1, loss);
        if(moved)
        {
            // Both scratch planes keep their perimeter. On an image edge
            // this is the required boundary condition. At an artificial
            // edge the frozen values cannot reach the core in these steps.
            memcpy(b, a, tw * sizeof(Sample));
            memcpy(b + (th - 1) * Stride, a + (th - 1) * Stride, tw * sizeof(Sample));
            for(int j = 1; j < th - 1; ++j)
            {
                b[j * Stride] = a[j * Stride];
                b[j * Stride + tw - 1] = a[j * Stride + tw - 1];
            }
            std::swap(a, b);
            for(int t = 2; t <= steps; ++t)
            {
                // At artificial row boundaries one less row is needed each time.
                pass<S, false>(a, b, tw, top ? t : 1, th - (bottom < h ? t : 1), loss);
                std::swap(a, b);
            }
        }
        // If the previous batch held this tile fixed, its two copies
        // agree. Only a new change then needs a write to the other plane.
        if(!moved && !copy) return false;
        const Sample* out = a + (y - top) * Stride + (x - left);
        for(int j = 0; j < ch; ++j)
            memcpy(dst + layout.offset(x, y + j), out + j * Stride, cw * sizeof(Sample));
        return moved;
    }

    struct Plan
    {
        int w, h, cols, rows, workers;
        size_t pitch, plane, flags;

        Plan(int width, int height, size_t stride, int n)
            : w(width), h(height), cols(0), rows(0), workers(0), pitch(stride), plane(0), flags(0)
        {
            // Leave small jobs and planes requiring over 64 MiB extra to
            // the original streaming pass. Limit the number of helpers on
            // frames that may already have several words in flight.
            if(n < Steps || w < Width || h < Height || (size_t)w * h < 65536 ||
               pitch > ((size_t)32 << 20) / h) return;
            cols = (w + Width - 1) / Width;
            rows = (h + Height - 1) / Height;
            plane = pitch * h;
            flags = (size_t)(cols + 2) * (rows + 2);
            const int share = (cols * rows + 47) / 48;
#ifdef VMOD_WEB_HELPERS
            // A paint job already on the Web pool must not fork a nested batch.
            workers = (std::min)(WebWorkers().Capacity(), share);
#else
            workers = (std::min)(CpuCount(), share);
#endif
        }

        size_t scratchBytes() const
        {
            return (plane + 2 * Tile * workers) * sizeof(Sample) + 2 * flags;
        }

        void* reserve() const
        {
            if(!workers) return nullptr;
            // Allocate before modifying either plane. Falling back after
            // a failed optional allocation costs no passes.
            try { return BigAlloc(scratchBytes()); }
            catch(const std::bad_alloc&) { return nullptr; }
        }

        // The two conversions operate on disjoint, consecutive rows.
        // Use the same share of the pool as the stencil, with no fork
        // on jobs already inside the Web worker pool.
        template<class F> void convert(F f) const
        {
            if(workers < 2 || plane < 256 * 1024)
            {
                for(int y = 0; y < h; ++y) f(y);
                return;
            }
            auto block = [&](int id)
            {
                const int first = h * id / workers, last = h * (id+1) / workers;
                for(int y = first; y < last; ++y) f(y);
            };
#ifdef VMOD_WEB_HELPERS
            WebWorkers().For(workers, block);
#else
            ParallelFor(workers, block);
#endif
        }

        // Bit 0 means that a tile may have moved in the last batch.
        // Bit 1 means it may have moved at any point since conversion.
        enum { Moving = 1, Touched = 2 };
        Sample* run(Sample* src, void* extra, int n, int loss, bool wide,
                    const unsigned char** touched = nullptr) const
        {
            return sweep(src, extra, n, loss, wide, touched, Flat{pitch});
        }

        template<class Layout>
        Sample* sweep(Sample* src, void* extra, int n, int loss, bool wide,
                      const unsigned char** touched, const Layout& layout) const
        {
            Sample* dst = (Sample*)extra;
            Sample* work = dst + plane;
            unsigned char* last = (unsigned char*)(work + 2 * Tile * workers);
            unsigned char* next = last + flags;
            memset(last, 0, 2 * flags);
            const int row = cols + 2;
            for(int done = 0; done < n; done += Steps)
            {
                const int steps = (std::min)(int(Steps), n - done);
                volatile LONG cursor = 0, changed = 0;
                auto worker = [&](int id)
                {
                    Sample* local = work + 2 * Tile * id;
                    bool moving = false;
                    int end = 0;
                    for(int i = 0;; ++i)
                    {
                        // Take a few adjacent tiles per atomic update.
                        if(i == end)
                        {
                            i = InterlockedExchangeAdd(&cursor, 4);
                            if(i >= cols * rows) break;
                            end = (std::min)(i + 4, cols * rows);
                        }
                        const int x = i % cols, y = i / cols, k = (y + 1) * row + x + 1;
                        const unsigned char* f = last + k;
                        // If the core and its eight neighbours were fixed
                        // throughout the previous batch, the two copies
                        // agree and every first-pass neighbourhood needed
                        // by this batch is fixed too. Revisit a quiet tile
                        // as soon as a neighbour changes.
                        if(done && !(Moving & (f[-row-1] | f[-row] | f[-row+1] | f[-1] | f[0] | f[1] |
                                     f[row-1] | f[row] | f[row+1])))
                        {
                            next[k] = f[0];
                            continue;
                        }
                        if(!layout.enabled(x * Width, y, done != 0))
                        {
                            next[k] = f[0];
                            continue;
                        }
                        const bool copy = done ? (f[0] & Moving) != 0 : layout.initialCopy();
                        const bool moved = wide
                            ? tile<AVX2>(src, dst, layout, w, h, x * Width, y * Height, steps, loss, local, copy)
                            : tile<SSE2>(src, dst, layout, w, h, x * Width, y * Height, steps, loss, local, copy);
                        next[k] = (unsigned char)(moved ? Moving | Touched : f[0] & Touched);
                        moving |= moved;
                    }
                    if(moving) InterlockedIncrement(&changed);
                };
#ifdef VMOD_WEB_HELPERS
                if(workers > 1) WebWorkers().For(workers, worker);
#else
                if(workers > 1) ParallelFor(workers, worker);
#endif
                else worker(0);
                if(!changed) break;
                std::swap(src, dst);
                std::swap(last, next);
            }
            if(touched) *touched = last + row + 1;
            return src;
        }
    };

    // Workers may be rendering other words or frames. Share one budget for
    // optional scratch requests per module. The original streaming pass
    // stays available without waiting for another word to finish.
    class Quota
    {
        static std::atomic<size_t>& active()
        {
            static std::atomic<size_t> bytes{0};
            return bytes;
        }
        size_t held = 0;
    public:
        explicit Quota(const Plan& plan)
        {
            if(!plan.workers) return;
            // Allow two medium outlines from a 4K frame, or one
            // full frame. The pool can reuse a larger idle block.
            constexpr size_t Limit = 24 * 1024 * 1024;
            const size_t ask = plan.scratchBytes();
            size_t live = active().load(std::memory_order_relaxed);
            while(ask <= Limit - live)
                if(active().compare_exchange_weak(live, live + ask, std::memory_order_relaxed))
                {
                    held = ask;
                    break;
                }
        }
        explicit operator bool() const { return held != 0; }
        Quota(const Quota&) = delete;
        Quota& operator=(const Quota&) = delete;
        ~Quota() { if(held) active().fetch_sub(held, std::memory_order_relaxed); }
    };
}}
