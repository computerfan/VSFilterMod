#pragma once
#include <algorithm>
#include <cstdint>
#include <cstring>
#ifdef VMOD_SIMDE
#include "../libass-vmod/platform/Simd.h"
#else
#include <emmintrin.h>
#endif
#ifdef __wasm_simd128__
#include <wasm_simd128.h>
#endif

namespace vsfm {
namespace body_detail {
// Deltas for 16 body samples, not eight body/outline pairs. Preserve
// modulo-byte accumulation and the rounding in ResolveCoverage.
inline __m128i resolve(__m128i delta, __m128i& carry)
{
    delta = _mm_add_epi8(delta, _mm_slli_si128(delta, 1));
    delta = _mm_add_epi8(delta, _mm_slli_si128(delta, 2));
    delta = _mm_add_epi8(delta, _mm_slli_si128(delta, 4));
    delta = _mm_add_epi8(delta, _mm_slli_si128(delta, 8));
    const __m128i sum = _mm_add_epi8(delta, carry);
#ifdef __wasm_simd128__
    carry = wasm_i8x16_shuffle(sum,sum,15,15,15,15,15,15,15,15,15,15,15,15,15,15,15,15);
#else
    carry = _mm_shuffle_epi32(_mm_shufflehi_epi16(_mm_unpackhi_epi8(sum, sum), 255), 255);
#endif
    const __m128i twice = _mm_add_epi8(sum, sum);
    return _mm_add_epi8(_mm_add_epi8(twice, twice), _mm_cmpgt_epi8(sum, _mm_set1_epi8(32)));
}

template<bool Mono=false>
inline void row(unsigned char* dst, const unsigned char* delta, int x, int end)
{
    const __m128i zero = _mm_setzero_si128();
    __m128i carry = zero;
    for(; x + 16 <= end; x += 16)
    {
        const auto* p = (const __m128i*)(delta + x);
        const __m128i v = resolve(_mm_loadu_si128(p), carry);
        if(Mono) _mm_storeu_si128((__m128i*)(dst+x),v);
        else
        {
            auto* out = (__m128i*)(dst + 2*x);
            _mm_storeu_si128(out, _mm_unpacklo_epi8(v, zero));
            _mm_storeu_si128(out+1, _mm_unpackhi_epi8(v, zero));
        }
    }
    if(x + 8 <= end)
    {
        const __m128i v = resolve(_mm_loadl_epi64((const __m128i*)(delta + x)), carry);
        if(Mono) _mm_storel_epi64((__m128i*)(dst+x),v);
        else _mm_storeu_si128((__m128i*)(dst + 2*x), _mm_unpacklo_epi8(v, zero));
        x += 8;
    }
    unsigned char v = (unsigned char)_mm_cvtsi128_si32(carry);
    for(; x < end; ++x)
    {
        v += delta[x];
        dst[Mono ? x : 2*x] = (unsigned char)((v * 255 + 32) >> 6);
        if(!Mono) dst[2*x+1] = 0;
    }
}
}

// Consume a checked index without rebuilding y for every interval.
template<bool Mono=true>
inline bool ShortBody(unsigned char* dst,int w,int h,const uint32_t* rows,unsigned dx,unsigned dy)
{
    if(!dst || !rows || w<1 || w>2048 || h<1 || h>65536 || dx>7 || dy>7 ||
       !rows[0] || rows[0]>16385 || rows[0]-1+dy>unsigned(h)*8) return false;
    const int height=int(rows[0])-1;
    const unsigned limit=8u*w-dx;
    alignas(16) unsigned char delta[2048+16];
    unsigned pos=rows[0];
    const int pitch=Mono ? w : 2*w;
    for(int y=0;y<h;++y,dst+=pitch)
    {
        const int end=(std::min)(height,(y+1)*8-int(dy));
        const unsigned stop=rows[end];
        if(pos==stop) { std::memset(dst,0,pitch); continue; }
        std::memset(delta,0,size_t(w)+2);
        for(;pos<stop;++pos)
        {
            const uint32_t both=rows[pos];
            if((both>>16)>limit) return false;
            const unsigned a=(both&65535)+dx,b=(both>>16)+dx;
            const unsigned x=a>>3, z=b>>3;
            delta[x]+=8-(a&7);
            delta[x+1]+=a&7;
            delta[z]-=8-(b&7);
            delta[z+1]-=b&7;
        }
        body_detail::row<Mono>(dst,delta,0,w);
    }
    return true;
}

// Only one accumulated plane. Resolve it while the differences are hot
// and write a complete pair once. Both deltas of an aligned right edge
// fit in the scratch row even when the endpoint is exactly 8*w.
// A full unfiltered body needs no per-row blur extents. In that
// case run the byte prefix over the whole row, including the margins.
template<bool Bounds=true,bool Mono=false,class Buffer>
inline bool BodyCoverage(unsigned char* pixels, int w, int h, int* from, int* to,
                         const Buffer& spans, unsigned xsub, unsigned ysub)
{
    constexpr int Limit = 8192;
    static_assert(!Mono || !Bounds,"Compact masks have no filtered row bounds");
    constexpr int Pitch=Mono ? 1 : 2;
    if(w < 1 || w > Limit || h < 1 || !pixels || (Bounds && (!from || !to)) ||
       size_t(w) > SIZE_MAX / 2 / size_t(h)) return false;
    alignas(16) unsigned char delta[Limit + 16];
    const unsigned dx = xsub - 0x40000000u, dy = ysub - 0x40000000u;
    auto it = spans.begin();
    const auto last = spans.end();
    for(int y = 0; y < h; ++y)
    {
        unsigned char* dst = pixels + size_t(y) * w * Pitch;
        if(!Bounds && (it==last || (uint32_t(it->first>>32)+dy)/8!=unsigned(y)))
        {
            std::memset(dst,0,Pitch*size_t(w));
            continue;
        }
        int lo = Bounds ? w : 0, hi = Bounds ? 0 : w;
        std::memset(delta, 0, size_t(w) + 2);
        while(it != last && (uint32_t(it->first >> 32) + dy) / 8 == unsigned(y))
        {
            const unsigned a = uint32_t(it->first) + dx, b = uint32_t(it->second) + dx;
            ++it;
            if(a >= b) continue;
            if(b > 8u * w) return false;
            const unsigned x = a >> 3, z = b >> 3;
            delta[x] += 8 - (a & 7);
            delta[x+1] += a & 7;
            delta[z] -= 8 - (b & 7);
            delta[z+1] -= b & 7;
            if(Bounds)
            {
                lo = (std::min)(lo, int(x));
                hi = (std::max)(hi, int((b+7) >> 3));
            }
        }
        if(Bounds)
        {
            from[y] = lo;
            to[y] = hi;
        }
        if(lo) std::memset(dst, 0, 2 * size_t(lo));
        if(lo >= hi) continue;
        body_detail::row<Mono>(dst, delta, lo, hi);
        if(hi < w) std::memset(dst + 2*hi, 0, 2 * size_t(w-hi));
    }
    return it == last;
}
}
