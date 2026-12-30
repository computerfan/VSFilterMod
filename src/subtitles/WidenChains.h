#pragma once

// Exact union of widened spans. Join spans that touch on consecutive
// source rows, one predecessor and one successor per span. Every chain
// reaching a destination row contributes one continuous interval: each
// projection contains its source span and touches the next projection.
// Only the two extreme endpoints of each chain need to be accumulated.
//
// WidenReach can suppress a projection when a different chain covers it.
// Taking extrema after that pruning is still exact. The new interval
// contains all retained projections and lies within the full connected
// interval. The union of the retained projections is already complete.
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <new>
#include <vector>
#if defined(__wasm_simd128__)
#include <wasm_simd128.h>
#elif defined(_M_X64)
#include <immintrin.h>
#endif

namespace vsfm {
class WidenChains
{
    struct Chain
    {
        int top, length, offset;
    };
    using Pair = uint32_t;
    std::vector<Chain> chains;
    std::vector<uint16_t> link;
    std::vector<Pair> pen, ranges, ordered;
    std::vector<int> ends;

    // Keep small recurring jobs hot. Do not retain the largest job on
    // every worker thread for the entire life of the process.
    void trim() noexcept
    {
        const size_t bytes = chains.capacity()*sizeof(Chain) + link.capacity()*sizeof(uint16_t) +
            (pen.capacity()+ranges.capacity()+ordered.capacity())*sizeof(Pair) + ends.capacity()*sizeof(int);
        if(bytes > 256*1024)
        {
            try { *this = WidenChains{}; }
            catch(...) {} // Debug STL container bookkeeping may allocate.
        }
    }

    // Each word stores the distance of its left end from the right
    // bound, then of its right end from the left bound. Both grow on
    // expansion. Bounds are checked before any 16-bit arithmetic.
    static void project(Pair* out, const Pair* radius, int n, Pair v)
    {
#if defined(_M_X64) && !defined(__wasm_simd128__)
        const __m256i x = _mm256_set1_epi32(int(v));
        for(; n >= 8; n -= 8, out += 8, radius += 8)
        {
            const __m256i old = _mm256_loadu_si256((const __m256i*)out);
            const __m256i r = _mm256_loadu_si256((const __m256i*)radius);
            _mm256_storeu_si256((__m256i*)out, _mm256_max_epu16(old, _mm256_add_epi16(x, r)));
        }
#elif defined(__wasm_simd128__)
        const v128_t x = wasm_i32x4_splat(int(v));
        for(; n >= 4; n -= 4, out += 4, radius += 4)
        {
            const v128_t r = wasm_i16x8_add(x, wasm_v128_load(radius));
            wasm_v128_store(out, wasm_u16x8_max(wasm_v128_load(out), r));
        }
#endif
        for(int i = 0; i < n; ++i)
        {
            const Pair a = v + radius[i], b = out[i];
            out[i] = (std::max)(a & 65535u, b & 65535u) | (std::max)(a & ~65535u, b & ~65535u);
        }
    }

    template<class Buffer>
    bool join(const Buffer& in, int n, int ry, size_t padding, unsigned& lo, unsigned& hi)
    {
        chains.clear();
        link.resize(n);
        int row = 0, prev = 0;
        const uint64_t top = in.front().first >> 32;
        for(int i = 0; i < n; ++i)
        {
            const auto& s = in[i];
            const unsigned a = unsigned(s.first), b = unsigned(s.second);
            if(a >= b || (s.first >> 32) != (s.second >> 32)) return false;
            lo = (std::min)(lo, a);
            hi = (std::max)(hi, b);
            const uint64_t y = s.first >> 32;
            if(y != (in[row].first >> 32))
            {
                if(y < (in[row].first >> 32)) return false;
                prev = y == (in[row].first >> 32) + 1 ? row : i;
                row = i;
            }
            while(prev < row && unsigned(in[prev].second) < a) ++prev;
            if(prev < row && unsigned(in[prev].first) <= b)
            {
                link[i] = link[prev++];
                ++chains[link[i]].length;
            }
            else
            {
                // A fragmented point cloud or a shape with many short
                // branches belongs on the regular span merger.
                if(chains.size() >= 1024 || (chains.size()+1)*2*ry > padding) return false;
                link[i] = uint16_t(chains.size());
                chains.push_back({int(y-top), 1, 0});
            }
        }
        return true;
    }

public:
    static WidenChains& Scratch()
    {
        static thread_local WidenChains instance;
        return instance;
    }

#if defined(_M_X64) || defined(__wasm_simd128__)
private:
    // Compute both expanded ends of 32 destination rows in registers.
    // Pen widths are duplicated across the two halves of each word.
    static void block32(Pair* out, const Pair* in, const Pair* widths, int steps)
    {
#ifdef __wasm_simd128__
        v128_t a=wasm_i32x4_splat(0), b=a, c=a, d=a, e=a, f=a, g=a, h=a;
        for(int i=0; i<steps; ++i)
        {
            const auto radius=wasm_i32x4_splat(int(widths[i]));
            const Pair* p=in+i;
            a=wasm_u16x8_max(a,wasm_i16x8_add(wasm_v128_load(p),radius));
            b=wasm_u16x8_max(b,wasm_i16x8_add(wasm_v128_load(p+4),radius));
            c=wasm_u16x8_max(c,wasm_i16x8_add(wasm_v128_load(p+8),radius));
            d=wasm_u16x8_max(d,wasm_i16x8_add(wasm_v128_load(p+12),radius));
            e=wasm_u16x8_max(e,wasm_i16x8_add(wasm_v128_load(p+16),radius));
            f=wasm_u16x8_max(f,wasm_i16x8_add(wasm_v128_load(p+20),radius));
            g=wasm_u16x8_max(g,wasm_i16x8_add(wasm_v128_load(p+24),radius));
            h=wasm_u16x8_max(h,wasm_i16x8_add(wasm_v128_load(p+28),radius));
        }
        wasm_v128_store(out,a); wasm_v128_store(out+4,b);
        wasm_v128_store(out+8,c); wasm_v128_store(out+12,d);
        wasm_v128_store(out+16,e); wasm_v128_store(out+20,f);
        wasm_v128_store(out+24,g); wasm_v128_store(out+28,h);
#else
        __m256i a=_mm256_setzero_si256(), b=a, c=a, d=a;
        for(int i=0; i<steps; ++i)
        {
            const __m256i radius=_mm256_set1_epi32(int(widths[i]));
            const __m256i* p=(const __m256i*)(in+i);
            a=_mm256_max_epu16(a,_mm256_add_epi16(_mm256_loadu_si256(p),radius));
            b=_mm256_max_epu16(b,_mm256_add_epi16(_mm256_loadu_si256(p+1),radius));
            c=_mm256_max_epu16(c,_mm256_add_epi16(_mm256_loadu_si256(p+2),radius));
            d=_mm256_max_epu16(d,_mm256_add_epi16(_mm256_loadu_si256(p+3),radius));
        }
        _mm256_storeu_si256((__m256i*)out,a);
        _mm256_storeu_si256((__m256i*)(out+8),b);
        _mm256_storeu_si256((__m256i*)(out+16),c);
        _mm256_storeu_si256((__m256i*)(out+24),d);
#endif
    }

public:
    // A single touching span on every row makes every projected row
    // connected. Take its two extrema without building reach or links.
    // The caller checks SIMD and the full unpruned work bound first.
    template<class Buffer>
#ifdef __wasm_simd128__
    __attribute__((noinline))
#else
    __declspec(noinline)
#endif
    bool Connected(Buffer& dst, const Buffer& src, const int* widths, int ry)
    {
        const size_t n=src.size();
        if(n<128 || n>65536 || ry<1 || ry>160 || n<size_t(4*ry) || !dst.empty()) return false;
        const uint64_t top=src.front().first>>32;
        if(top<unsigned(ry) || top+n+ry>(uint64_t(1)<<32) || (src.back().first>>32)+1!=top+n)
            return false;
        unsigned lo=UINT32_MAX, hi=0, prevL=0, prevR=UINT32_MAX;
        size_t firstShrink=n, lastGrowth=0;
        for(size_t i=0; i<n; ++i)
        {
            const auto& s=src[i];
            const unsigned a=unsigned(s.first), b=unsigned(s.second);
            if((s.first>>32)!=top+i || (s.second>>32)!=top+i ||
               a>=b || a>prevR || b<prevL) return false;
            lo=(std::min)(lo,a);
            hi=(std::max)(hi,b);
            // While the spans are nested, all earlier (or all later)
            // projections are contained in the centre projection. Use
            // both endpoints: no assumption about symmetry or winding.
            if(i)
            {
                if(a>prevL || b<prevR) firstShrink=(std::min)(firstShrink,i);
                if(a<prevL || b>prevR) lastGrowth=i;
            }
            prevL=a;
            prevR=b;
        }
        const unsigned r=unsigned(widths[0]);
        if(lo<r || hi>UINT32_MAX-r || uint64_t(hi)-lo+2ull*r>65535) return false;
        const unsigned first=lo-r, last=hi+r;
        const size_t height=n+2*ry;
        struct Trim { WidenChains* self; ~Trim() { self->trim(); } } trimOnExit{this};
        try
        {
            ranges.resize(n+4*ry+32);
            pen.resize(2*ry+1);
            dst.reserve(height);
        }
        catch(const std::bad_alloc&) { return false; }
#ifdef _MFC_VER
        catch(CMemoryException* e) { e->Delete(); return false; }
#endif
        for(int i=0; i<=ry; ++i)
        {
            if(unsigned(widths[i])>r) return false;
            pen[ry+i]=pen[ry-i]=unsigned(widths[i])*65537u;
        }

        // Zero padding can grow by at most r. Each real span has two
        // distances of at least r+1 and every output row sees one.
        std::fill_n(ranges.data(),2*ry,0u);
        std::fill_n(ranges.data()+n+2*ry,2*ry+32,0u);
        for(size_t i=0; i<n; ++i)
            ranges[i+2*ry]=((last-unsigned(src[i].first))<<16) | (unsigned(src[i].second)-first);
        for(size_t y=0; y<height; y+=32)
        {
            alignas(32) Pair result[32];
            const size_t count=(std::min)(size_t(32),height-y);
            // Output row y is centred on source y-ry. Never discard
            // the only non-padding half, including in the final block.
            const int from=y+count<=firstShrink+ry ? ry : 0;
            const int through=y>=lastGrowth+ry ? ry : 2*ry;
            block32(result,ranges.data()+y+from,pen.data()+from,through-from+1);
            for(size_t j=0; j<count; ++j)
            {
                const uint64_t base=(top-ry+y+j)<<32;
                dst.emplace_back(base+last-(result[j]>>16),base+first+(result[j]&65535u));
            }
        }
        return true;
    }

#endif
#if defined(_M_X64)
    // Each touching chain projects to a continuous interval on every
    // output row it reaches. Compute the complete extrema before the
    // usual row merge. The caller checks AVX2 and the full work limit.
    template<class Buffer>
    __declspec(noinline)
    bool Dense(Buffer& dst, const Buffer& src, const int* widths, int ry)
    {
        if(ry<5 || ry>96 || src.size()<128 || src.size()>131072 || !dst.empty()) return false;
        const int n=int(src.size());
        const uint64_t top=src.front().first>>32, bottom=src.back().first>>32;
        if(top<unsigned(ry) || bottom+ry>UINT32_MAX || bottom<top || bottom-top>=65536) return false;
        const int rows=int(bottom-top+1), height=rows+2*ry;
        if(rows==n || n*(2*ry+1)<32768) return false;
        const unsigned r=unsigned(widths[0]);
        unsigned lo=UINT32_MAX, hi=0;
        struct Trim { WidenChains* self; ~Trim() { self->trim(); } } trimOnExit{this};

        // A 32-row block needs at most 31 empty source lanes on either
        // side. Only load vectors with at least one real source span.
        const int pad=31, stride=2*pad-2*ry;
        try
        {
            // Bound the extra output rows by the number of input spans.
            if(!join(src,n,ry,src.size(),lo,hi) || lo<r || hi>UINT32_MAX-r ||
               uint64_t(hi)-lo+2ull*r>65535) return false;
            lo-=r;
            hi+=r;
            int m=0;
            for(auto& c:chains)
            {
                c.offset=m;
                m+=c.length+2*ry;
            }
            pen.resize(2*ry+1);
            for(int d=0; d<=ry; ++d)
            {
                if(unsigned(widths[d])>r) return false;
                pen[ry-d]=pen[ry+d]=unsigned(widths[d])*65537u;
            }
            // Tail stores may extend into the next chain. Consecutive
            // chains overwrite these lanes. Only the last needs space.
            ranges.resize(m+pad);
            ordered.resize((std::max)(size_t(m),src.size()+2*pad*chains.size()));
            ends.assign(height+1,0);
        }
        catch(const std::bad_alloc&) { return false; }
#ifdef _MFC_VER
        catch(CMemoryException* e) { e->Delete(); return false; }
#endif
        // Input and output chain offsets differ only by the padding.
        for(int i=0; i<n; ++i)
        {
            const auto& s=src[i];
            const int index=link[i];
            const Chain& c=chains[index];
            const int j=c.offset+stride*index+pad+int((s.first>>32)-top)-c.top;
            ordered[j]=((hi-unsigned(s.first))<<16) | (unsigned(s.second)-lo);
        }
        int shift=0;
        for(const auto& c:chains)
        {
            Pair* raw=ordered.data()+(c.offset+shift);
            std::fill_n(raw,pad,0u);
            std::fill_n(raw+pad+c.length,pad,0u);
            const int length=c.length+2*ry;
            for(int y=0; y<length; y+=32)
            {
                // Source index for lane k at step d is y+k+d-2*ry.
                // Intersect the full step range with the steps for
                // which any lane could reach [0, c.length).
                const int first=(std::max)(0,2*ry-y-pad);
                const int end=(std::min)(2*ry+1,length-y);
                block32(ranges.data()+c.offset+y,raw+(pad+y+first-2*ry),
                        pen.data()+first,end-first);
            }
            shift+=stride;
            ++ends[c.top];
            --ends[c.top+length];
        }

        // Prefix-sum the intervals by destination row. All of the
        // chain's rows are nonempty, even its two extreme projections.
        for(int y=0, active=0, offset=0; y<height; ++y)
        {
            active+=ends[y];
            ends[y]=offset;
            offset+=active;
        }
        for(const auto& c:chains)
            for(int j=0; j<c.length+2*ry; ++j)
                ordered[ends[c.top+j]++]=ranges[c.offset+j];
        return Merge(dst,top,ry,height,lo,hi);
    }
#endif

    // On failure the caller can continue with the original merger.
    // width cannot exceed 65535 subpixels. Keep the scratch vectors
    // bounded even when the script requests very large borders.
    template<class Buffer>
#if defined(_M_X64) && defined(_MSC_VER)
    __declspec(noinline)
#endif
    bool Draw(Buffer& dst, const Buffer& src, const int* widths, int ry,
              const int* up, const int* down, int rows, long long work)
    {
        if(work < 32768 || ry < 5 || ry > 4096 || src.size() < 128 || src.size() > 131072 ||
           work < 8LL*int(src.size()) || rows < 1 || rows > 65536 || !dst.empty()) return false;
        const uint64_t top = src.front().first >> 32;
        if(top < unsigned(ry) || top+rows+ry > (uint64_t(1)<<32)) return false;
        const unsigned radius = unsigned(widths[0]);
        const int n = int(src.size()), height = rows + 2*ry;
        unsigned lo = UINT32_MAX, hi = 0;
        struct Trim { WidenChains* self; ~Trim() { self->trim(); } } trimOnExit{this};
        try
        {
            // A very wide pen may cover an entire short stroke. Allow
            // its extra rows when there are many projections to replace,
            // within the same 512K-pair scratch bound as narrow pens.
            const size_t padding = (std::min)(size_t(524288-n), 3*src.size()+size_t(work/128));
            if(!join(src, n, ry, padding, lo, hi) || lo < radius || hi > UINT32_MAX-radius ||
               uint64_t(hi)-lo+radius > 65535) return false;
            int m = 0;
            for(auto& c : chains)
            {
                c.offset = m;
                m += c.length + 2*ry;
            }
            pen.resize(2*ry+1);
            for(int d = 0; d <= ry; ++d)
                pen[ry-d] = pen[ry+d] = unsigned(widths[d])*65537u;
            ranges.assign(m, 0);
            if(chains.size() == 1) dst.reserve(m);
            else ends.assign(height + 1, 0);
        }
        catch(const std::bad_alloc&) { return false; }
#ifdef _MFC_VER
        catch(CMemoryException* e) { e->Delete(); return false; }
#endif

        for(int i = 0; i < n; ++i)
        {
            const auto& s = src[i];
            const Chain& c = chains[link[i]];
            const Pair pair = ((hi-unsigned(s.first)) << 16) | (unsigned(s.second)-lo);
            const int start = ry-up[i];
            Pair* out = ranges.data() + c.offset + int((s.first >> 32)-top) - c.top + start;
            project(out, pen.data()+start, up[i]+down[i]+1, pair);
        }

        if(chains.size() == 1)
        {
            for(int y = 0; y < height; ++y)
            {
                const uint64_t row = (top-ry+y) << 32;
                const Pair p = ranges[y];
                if(p) dst.emplace_back(row+hi-(p >> 16), row+lo+(p & 65535u));
            }
            return true;
        }

        // Bucket by output row. Sort a row by increasing left endpoint
        // (decreasing packed value), then join touching intervals.
        for(const auto& c : chains)
            for(int j = 0; j < c.length + 2*ry; ++j)
                ends[c.top+j+1] += ranges[c.offset+j] != 0;
        for(int i = 1; i <= height; ++i) ends[i] += ends[i-1];
        try { ordered.resize(ends[height]); }
        catch(const std::bad_alloc&) { return false; }
#ifdef _MFC_VER
        catch(CMemoryException* e) { e->Delete(); return false; }
#endif
        for(const auto& c : chains)
            for(int j = 0; j < c.length + 2*ry; ++j)
            {
                const Pair p = ranges[c.offset+j];
                if(p) ordered[ends[c.top+j]++] = p;
            }
        return Merge(dst,top,ry,height,lo,hi);
    }

private:
    template<class Buffer>
    bool Merge(Buffer& dst, uint64_t top, int ry, int height, unsigned lo, unsigned hi)
    {
        // Compact the sorted intervals in place. The write cursor never
        // passes the current read cursor. A broad pen can turn thousands
        // of projected chains into just one stored span per row.
        int used = 0;
        auto emit = [&](unsigned a, unsigned b) { ordered[used++] = ((hi-a) << 16) | (b-lo); };
        for(int y = 0, i = 0; y < height; ++y)
        {
            const int end = ends[y];
            if(i == end) { ends[y] = used; continue; }
            if(i+1 < end) std::sort(ordered.data()+i, ordered.data()+end, [](Pair a, Pair b) { return a > b; });
            unsigned a = hi-(ordered[i] >> 16), b = lo+(ordered[i] & 65535u);
            for(++i; i < end; ++i)
            {
                const unsigned x = hi-(ordered[i] >> 16), z = lo+(ordered[i] & 65535u);
                if(x > b)
                {
                    emit(a,b);
                    a = x;
                    b = z;
                }
                else b = (std::max)(b, z);
            }
            emit(a,b);
            ends[y] = used;
        }
        try { dst.reserve(used); }
        catch(const std::bad_alloc&) { return false; }
#ifdef _MFC_VER
        catch(CMemoryException* e) { e->Delete(); return false; }
#endif
        for(int y = 0, i = 0; y < height; ++y)
        {
            const uint64_t row = (top-ry+y) << 32;
            for(; i < ends[y]; ++i)
                dst.emplace_back(row+hi-(ordered[i] >> 16), row+lo+(ordered[i] & 65535u));
        }
        return true;
    }
};
}
