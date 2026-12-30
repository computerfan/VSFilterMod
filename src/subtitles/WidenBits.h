#pragma once

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <new>
#include <vector>
#ifdef __wasm_simd128__
#include <wasm_simd128.h>
#include "WidenChains.h"
#endif
#ifdef _MSC_VER
#include <intrin.h>
#ifndef VMOD_SIMDE
#include <immintrin.h>
#include "CpuAvx2.h"
#endif
#endif

namespace vsfm {
// A dense outline has many small intersecting spans. Union them at the
// original 1/8-pixel resolution, without sorted insertions into each row.
// For sparse or very large outlines the streaming span merger is cheaper.
class WidenBits
{
    using Word = uint64_t;
    std::vector<Word> bits;
    std::vector<unsigned> leftEnds, rightEnds;

    static unsigned FirstBit(Word x)
    {
#ifdef _MSC_VER
        unsigned long bit;
#if defined(_M_X64) || defined(_M_ARM64)
        _BitScanForward64(&bit, x);
#else
        if(!_BitScanForward(&bit, (unsigned long)x))
        {
            _BitScanForward(&bit, (unsigned long)(x >> 32));
            bit += 32;
        }
#endif
        return bit;
#else
        return (unsigned)__builtin_ctzll(x);
#endif
    }

    // A slanted line can have a large empty rectangle on both sides.
    // Only in that case, give each 64-row band its own word range.
    enum : unsigned { Rows = 64, Limit = 256*1024 };
    struct Band { unsigned lo, hi, start; };
    std::vector<Band> bands;
    std::vector<int> bases;

    template<class Buffer>
    size_t Layout(const Buffer& src, const int* up, const int* down, unsigned radius,
                  unsigned left, uint64_t first, unsigned height)
    {
        bands.assign((height + Rows-1)/Rows, Band{UINT32_MAX,0,0});
        for(size_t i = 0; i < src.size(); ++i)
        {
            const unsigned y = unsigned((src[i].first >> 32)-first);
            const unsigned a = ((unsigned)src[i].first-left-radius) >> 6;
            const unsigned b = (((unsigned)src[i].second-left+radius-1) >> 6) + 1;
            for(unsigned k = (y-up[i])/Rows; k <= (y+down[i])/Rows; ++k)
            {
                if(a < bands[k].lo) bands[k].lo = a;
                if(b > bands[k].hi) bands[k].hi = b;
            }
        }
        bases.resize(height);
        unsigned words = 0;
        for(unsigned k = 0; k < bands.size(); ++k)
        {
            Band& band = bands[k];
            if(!band.hi) band.lo = 0;
            const unsigned stride = band.hi-band.lo;
            const unsigned h = (std::min)(unsigned(Rows), height-k*Rows);
            if(stride > (Limit-words)/h) return 0;
            band.start = words;
            // Add each word's x coordinate before forming a pointer.
            for(unsigned r = 0; r < h; ++r)
            {
                bases[k*Rows+r] = int(words)-int(band.lo);
                words += stride;
            }
        }
        return words;
    }

#ifdef __wasm_simd128__
    struct Prefix
    {
        uint8_t mask[2][257][16]{};
        constexpr Prefix()
        {
            for(unsigned n = 1; n <= 256; ++n)
                for(unsigned i = 0; i < n; ++i) mask[i/128][n][(i/8)&15] |= 1u << (i&7);
        }
    };

    static v128_t LowBits(unsigned n, unsigned offset = 0)
    {
        static constexpr Prefix table;
        return wasm_v128_load(table.mask[offset/16][n]);
    }

    // All projections of a short span can start at the same byte.
    // Layout reserves the full pen width in every band the span reaches.
    // With a radius <= 120 even the narrowest projection starts within
    // the first vector (at most 120 + 7 bits from the anchor).
    template<bool Wide, class Index>
    static void Project(Word* data, const int* pen, int y, unsigned x, unsigned a, unsigned b,
                        Word up, Word down, Index base, bool repeat, bool repeatNext)
    {
        auto write = [&](int row, v128_t v, v128_t tail) {
            auto* dst = reinterpret_cast<uint8_t*>(data) + (base(row)*8 + int(x>>3));
            if constexpr(Wide)
                wasm_v128_store(dst+16,wasm_v128_or(wasm_v128_load(dst+16),tail));
            wasm_v128_store(dst,wasm_v128_or(wasm_v128_load(dst),v));
        };
        auto put = [&](int row, unsigned r) {
            const unsigned end = b-x+r;
            write(row,wasm_v128_xor(LowBits(a-x-r),LowBits(end)),LowBits(end,16));
        };
        // Near the middle, several adjacent rows of a rounded ellipse
        // often have identical widths. Reuse one vector for a complete
        // group. Unselected rows must stay untouched, even at the end of
        // a strip. The first step to a narrower width may be absent.
        const unsigned end = b-x+pen[0];
        const auto v = wasm_v128_xor(LowBits(a-x-pen[0]),LowBits(end));
        const auto tail = LowBits(end,16);
        write(y,v,tail);
        if(repeat && (up&15)==15)
        {
            for(int d=1; d<=4; ++d) write(y-d,v,tail);
            up &= ~Word(15);
        }
        if(repeat && (down&15)==15)
        {
            for(int d=1; d<=4; ++d) write(y+d,v,tail);
            down &= ~Word(15);
        }
        constexpr Word group = Word(7)<<5; // distances 6 to 8
        if(repeatNext && ((up|down)&group))
        {
            const unsigned e = b-x+pen[5];
            const auto a2 = wasm_v128_xor(LowBits(a-x-pen[5]),LowBits(e));
            const auto b2 = LowBits(e,16);
            if((up&group)==group)
            {
                for(int d=6; d<=8; ++d) write(y-d,a2,b2);
                up &= ~group;
            }
            if((down&group)==group)
            {
                for(int d=6; d<=8; ++d) write(y+d,a2,b2);
                down &= ~group;
            }
        }
        for(; up; up &= up-1)
        {
            const int d = FirstBit(up)+1;
            put(y-d,pen[d]);
        }
        for(; down; down &= down-1)
        {
            const int d = FirstBit(down)+1;
            put(y+d,pen[d]);
        }
    }
#endif

    static void Add(Word* data, int base, unsigned a, unsigned b)
    {
#ifdef __wasm_simd128__
        // Anchor a short span at the byte containing its first bit. The
        // XOR of two prefixes covers exactly [a,b). This is a single-worker
        // union. Bytes past the row have a zero mask and keep their value.
        const unsigned end = b - (a & ~7u);
        if(end <= 256)
        {
            auto* dst = reinterpret_cast<uint8_t*>(data + (base + int(a >> 6))) + ((a >> 3) & 7);
            if(end > 128)
            {
                const v128_t tail = LowBits(end-128);
                wasm_v128_store(dst+16,wasm_v128_or(wasm_v128_load(dst+16),tail));
            }
            const v128_t head = wasm_v128_xor(LowBits(a&7),LowBits((std::min)(end,128u)));
            wasm_v128_store(dst,wasm_v128_or(wasm_v128_load(dst),head));
            return;
        }
#endif
        // Half-open [a,b), including the b%64 == 0 case.
        const int i = base + int(a >> 6), j = base + int((b-1) >> 6);
        const Word left = ~Word(0) << (a & 63), right = ~Word(0) >> ((0u-b) & 63);
        if(i == j) data[i] |= left & right;
        else
        {
            data[i] |= left;
            data[j] |= right;
            for(int k = i+1; k < j; ++k) data[k] = ~Word(0);
        }
    }

    // WidenRows gives the last distance d whose pen step is smaller
    // than the span's need. Hence every later step is an upper bound
    // on that need. The rounded pen can have earlier steps just as
    // large, where the nearer neighbour already covers the entire span.
    static void Distances(Word mask[65], const int* pen, int ry)
    {
        int bound = pen[0]+1;
        for(int d = ry; d > 0; --d)
        {
            if(pen[d-1]-pen[d] >= bound) continue;
            Word active = 0;
            for(int r = 1; r <= d; ++r)
                if(pen[r-1]-pen[r] < bound) active |= Word(1) << (r-1);
            mask[d] = active;
            bound = pen[d-1]-pen[d];
        }
        mask[0] = 0;
    }

    template<class Buffer, class Index>
    void Paint(const Buffer& src, const int* pen, int ry, const int* up, const int* down,
               unsigned left, uint64_t first, Index base)
    {
        Word mask[65] = {};
        if(ry <= 64) Distances(mask, pen, ry);
#ifdef __wasm_simd128__
        const bool repeat = ry>=4 && pen[0]==pen[4];
        const bool repeatNext = ry>=8 && pen[5]==pen[8];
#endif
        Word* data = bits.data();
        for(size_t i = 0; i < src.size(); ++i)
        {
            const unsigned a = (unsigned)src[i].first-left, b = (unsigned)src[i].second-left;
            const int y = int((src[i].first >> 32)-first);
#ifdef __wasm_simd128__
            const unsigned x = (a-pen[0]) & ~7u;
            if(ry <= 64 && b+pen[0]-x <= 128)
            {
                Project<false>(data,pen,y,x,a,b,mask[up[i]],mask[down[i]],base,repeat,repeatNext);
                continue;
            }
            if(ry <= 64 && b+pen[0]-x <= 256 && pen[0] <= 120)
            {
                Project<true>(data,pen,y,x,a,b,mask[up[i]],mask[down[i]],base,repeat,repeatNext);
                continue;
            }
#endif
            Add(data, base(y), a-pen[0], b+pen[0]);
            if(ry <= 64)
            {
                for(Word m = mask[up[i]]; m; m &= m-1)
                {
                    const int d = FirstBit(m)+1;
                    Add(data, base(y-d), a-pen[d], b+pen[d]);
                }
                for(Word m = mask[down[i]]; m; m &= m-1)
                {
                    const int d = FirstBit(m)+1;
                    Add(data, base(y+d), a-pen[d], b+pen[d]);
                }
            }
            else
            {
                for(int d = 1; d <= up[i]; ++d) Add(data, base(y-d), a-pen[d], b+pen[d]);
                for(int d = 1; d <= down[i]; ++d) Add(data, base(y+d), a-pen[d], b+pen[d]);
            }
        }
    }

public:
    static WidenBits& Scratch()
    {
        static thread_local WidenBits instance;
        return instance;
    }

    // If every row has one span and adjacent spans intersect or touch,
    // all the source rows reaching an output row form one interval, even
    // before the pen grows them. Its ends are the two extrema. A gap, a
    // hole or a disjoint pair sends the entire shape to the general union.
    template<class Buffer>
    bool Connected(Buffer& dst, const Buffer& src, const int* pen, int ry)
    {
        const size_t n = src.size();
        if(n < 16 || n > 65536 || ry < 1 || ry > 256 || !dst.empty()) return false;
#if defined(__wasm_simd128__) && !defined(VSFM_DISABLE_WIDEN_CONNECTED)
        // Pack both ends into one lane and update destination intervals
        // in registers. Wider coordinates still use the 32-bit path.
        if(n>=512 && ry>=4 && WidenChains::Scratch().Connected(dst,src,pen,ry)) return true;
#endif
        const uint64_t top = src.front().first >> 32;
        if(top < unsigned(ry) || (src.back().first >> 32) - top + 1 != n) return false;
        const unsigned radius = pen[0];
        for(size_t i = 0; i < n; ++i)
        {
            const unsigned a = unsigned(src[i].first), b = unsigned(src[i].second);
            if((src[i].first >> 32) != top+i || a < radius || b > UINT32_MAX-radius ||
               (i && (a > unsigned(src[i-1].second) || b < unsigned(src[i-1].first))))
                return false;
        }
        const size_t rows = n + 2*ry;
        try
        {
            leftEnds.assign(rows,UINT32_MAX);
            rightEnds.assign(rows,0);
            dst.reserve(rows);
        }
        catch(const std::bad_alloc&) { return false; }
        unsigned widths[513];
        for(int d = 0; d <= ry; ++d) widths[ry-d] = widths[ry+d] = pen[d];
#if defined(_MSC_VER) && !defined(VMOD_SIMDE)
        const bool avx2 = HasAVX2();
#endif
        for(size_t i = 0; i < n; ++i)
        {
            const unsigned a = unsigned(src[i].first), b = unsigned(src[i].second);
            unsigned* l = leftEnds.data()+i;
            unsigned* r = rightEnds.data()+i;
            int j = 0;
#ifdef __wasm_simd128__
            const v128_t x = wasm_i32x4_splat(a), y = wasm_i32x4_splat(b);
            for(; j+4 <= 2*ry+1; j+=4)
            {
                const v128_t w = wasm_v128_load(widths+j);
                wasm_v128_store(l+j,wasm_u32x4_min(wasm_v128_load(l+j),wasm_i32x4_sub(x,w)));
                wasm_v128_store(r+j,wasm_u32x4_max(wasm_v128_load(r+j),wasm_i32x4_add(y,w)));
            }
#endif
#if defined(_MSC_VER) && !defined(VMOD_SIMDE)
            if(avx2)
            {
                const __m256i x = _mm256_set1_epi32(int(a)), y = _mm256_set1_epi32(int(b));
                for(; j+8 <= 2*ry+1; j+=8)
                {
                    const __m256i w = _mm256_loadu_si256((const __m256i*)(widths+j));
                    _mm256_storeu_si256((__m256i*)(l+j),_mm256_min_epu32(_mm256_loadu_si256((const __m256i*)(l+j)),_mm256_sub_epi32(x,w)));
                    _mm256_storeu_si256((__m256i*)(r+j),_mm256_max_epu32(_mm256_loadu_si256((const __m256i*)(r+j)),_mm256_add_epi32(y,w)));
                }
            }
#endif
            for(; j <= 2*ry; ++j)
            {
                l[j] = (std::min)(l[j],a-widths[j]);
                r[j] = (std::max)(r[j],b+widths[j]);
            }
        }
#if defined(_MSC_VER) && !defined(VMOD_SIMDE)
        if(avx2) _mm256_zeroupper();
#endif
        for(size_t y = 0; y < rows; ++y)
        {
            const uint64_t row = (top+y-ry) << 32;
            dst.emplace_back(row+leftEnds[y],row+rightEnds[y]);
        }
        return true;
    }

    // A byte holds eight horizontal samples. Sum counts from at most
    // eight subrows into each pixel. The last subrow of a band may share
    // a pixel with the next band; worker strips end on whole pixel rows.
    struct Coverage
    {
        uint8_t* pixels;
        int width, height;
        unsigned dx, dy;
        int* from;
        int* to;

        void Reduce(const Word* src, unsigned stride, unsigned left, uint64_t first, int n) const
        {
            if(!stride || !n) return;
            const int start = int((left+dx)>>3);
            const int w = (std::min)(int(8*stride),width-start);
            if(w<=0) return;
            for(int k=0;k<n;)
            {
                const unsigned row = unsigned(first+k)+dy;
                const unsigned y = row >> 3;
                const int rows = (std::min)(n-k,8-int(row&7));
                const auto* base = reinterpret_cast<const uint8_t*>(src+size_t(stride)*k);
                auto* dst = pixels+2*(size_t(y)*width+start);
                if(start<from[y]) from[y]=start;
                if(start+w>to[y]) to[y]=start+w;
                int x=0;
#ifdef __wasm_simd128__
                if(rows==8)
                {
                    const size_t pitch = stride*8;
                    for(; x+16<=w; x+=16)
                    {
                        auto pair = [&](int i) {
                            const auto* row = base+x+i*pitch;
                            return wasm_i8x16_add(wasm_i8x16_popcnt(wasm_v128_load(row)),
                                                  wasm_i8x16_popcnt(wasm_v128_load(row+pitch)));
                        };
                        const auto a = wasm_i8x16_add(pair(0),pair(2));
                        const auto b = wasm_i8x16_add(pair(4),pair(6));
                        const auto v = wasm_i8x16_add(a,b);
                        const auto zero = wasm_i32x4_splat(0);
                        wasm_v128_store(dst+2*x,wasm_i8x16_shuffle(zero,v,0,16,1,17,2,18,3,19,4,20,5,21,6,22,7,23));
                        wasm_v128_store(dst+2*x+16,wasm_i8x16_shuffle(zero,v,0,24,1,25,2,26,3,27,4,28,5,29,6,30,7,31));
                    }
                }
                else
                {
                    const size_t pitch = stride*8;
                    for(; x+16<=w; x+=16)
                    {
                        auto v = wasm_i32x4_splat(0);
                        for(int j=0;j<rows;++j)
                            v=wasm_i8x16_add(v,wasm_i8x16_popcnt(wasm_v128_load(base+x+j*pitch)));
                        const auto zero=wasm_i32x4_splat(0);
                        const auto a=wasm_i8x16_shuffle(zero,v,0,16,1,17,2,18,3,19,4,20,5,21,6,22,7,23);
                        const auto b=wasm_i8x16_shuffle(zero,v,0,24,1,25,2,26,3,27,4,28,5,29,6,30,7,31);
                        wasm_v128_store(dst+2*x,wasm_i8x16_add(a,wasm_v128_load(dst+2*x)));
                        wasm_v128_store(dst+2*x+16,wasm_i8x16_add(b,wasm_v128_load(dst+2*x+16)));
                    }
                }
#endif
                for(; x<w; ++x)
                {
                    unsigned sum=0;
                    for(int j=0;j<rows;++j)
                        for(unsigned v=base[x+j*stride*8];v;v&=v-1) ++sum;
                    dst[2*x+1]+=uint8_t(sum);
                }
                k+=rows;
            }
        }
    };

    // up and down must be the last uncovered distances from WidenRows.
    template<class Buffer, class Input>
    bool Draw(Buffer& dst, const Input& src, const int* pen, int ry,
              const int* up, const int* down, long long work,
              uint64_t top = 0, uint64_t bottom = UINT64_MAX, const Coverage* coverage = nullptr)
    {
        if(work < 2048 || src.empty()) return false;
        const unsigned radius = pen[0];
        unsigned left = UINT32_MAX, right = 0;
        uint64_t writes = 0;
        for(size_t i = 0; i < src.size(); ++i)
        {
            const unsigned a = (unsigned)src[i].first, b = (unsigned)src[i].second;
            if(a < left) left = a;
            if(b > right) right = b;
            writes += (uint64_t(1+up[i]+down[i]) * (b-a+2*uint64_t(radius))) >> 6;
        }
        if(left < radius || right > UINT32_MAX-radius || writes > 8*uint64_t(work)) return false;
        left -= radius;
        if(coverage) left -= (left+coverage->dx)&7;
        const uint64_t first = (src.front().first >> 32) - ry;
        const uint64_t height = (src.back().first >> 32) + ry + 1 - first;
        if(coverage)
        {
            const unsigned x=left+coverage->dx, y=unsigned(first)+coverage->dy;
            if(uint64_t(x)+right+radius-left > 8ull*coverage->width ||
               uint64_t(y)+height > 8ull*coverage->height) return false;
            if(top>=first+height || bottom<=first || bottom<=top) return true;
        }
        const unsigned width = unsigned((uint64_t(right) + radius - left + 63) >> 6);
        const uint64_t area = width*height;
        const bool tiled = area > Limit || area > uint64_t(work);
        try
        {
            if(tiled && height > 32768) return false;
            const size_t words = tiled ? Layout(src, up, down, radius, left, first, unsigned(height)) : size_t(area);
            if(!words || words > 2*uint64_t(work)) return false;
            bits.assign(words+2, 0); // one spare vector for a partial last row
        }
        catch(const std::bad_alloc&) { return false; }

        if(tiled) Paint(src, pen, ry, up, down, left, first, [&](int y) { return bases[y]; });
        else Paint(src, pen, ry, up, down, left, first, [=](int y) { return y*int(width); });
        if(coverage)
        {
            const unsigned begin = first<top ? unsigned(top-first) : 0;
            const unsigned end = unsigned((std::min)(height,bottom-first));
            for(unsigned y=begin; y<end;)
            {
                unsigned stride=width, lo=0;
                const Word* row=bits.data();
                unsigned stop=end;
                if(tiled)
                {
                    const Band& band = bands[y/Rows];
                    stride = band.hi-band.lo;
                    row += band.start + (y%Rows)*stride;
                    lo = band.lo;
                    stop = (std::min)(stop,(y/Rows+1)*Rows);
                }
                else row += y*stride;
                coverage->Reduce(row,stride,left+lo*64,first+y,int(stop-y));
                y=stop;
            }
            return true;
        }
        dst.reserve(dst.size() + src.size() + 2*size_t(ry));
        for(size_t y = 0; y < height; ++y)
        {
            if(first+y < top || first+y >= bottom) continue;
            unsigned stride = width;
            const Word* row = bits.data();
            uint64_t pos = ((first+y) << 32) + left;
            if(tiled)
            {
                const Band& band = bands[y/Rows];
                stride = band.hi-band.lo;
                row += band.start + (y%Rows)*stride;
                pos += uint64_t(band.lo) << 6;
            }
            else row += y*stride;
            uint64_t start = 0;
            Word inside = 0;
            for(size_t x = 0; x < stride; ++x, pos += 64)
            {
                const Word v = row[x];
                // A transition at bit 0 depends on the last bit of the
                // previous word. Adjacent spans therefore stay joined.
                Word edges = v ^ ((v << 1) | inside);
                while(edges)
                {
                    const uint64_t edge = pos + FirstBit(edges);
                    if(inside) dst.emplace_back(start, edge);
                    else start = edge;
                    edges &= edges-1;
                    inside ^= 1;
                }
            }
            if(inside) dst.emplace_back(start, pos);
        }
        return true;
    }
};
}
