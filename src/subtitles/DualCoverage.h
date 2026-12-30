#pragma once
#include <algorithm>
#include <cstdint>
#include <cstring>
#include <immintrin.h>

namespace vsfm { namespace dual_coverage {
// Interleaved body and border deltas for one scanline. The two subsamples
// beyond width absorb both endpoint updates, even at the rightmost edge.
// A final unaligned vector is safe because the entire padding is cleared.
enum { Limit = 4096, Padding = 16 };

template<class Iter>
inline bool accumulate(unsigned char* d, Iter& it, Iter stop, unsigned y,
                       int w, unsigned dx, unsigned dy, int& lo, int& hi)
{
    unsigned first = w, last = 0;
    while(it != stop && (uint32_t(it->first >> 32) + dy) / 8 == y)
    {
        const unsigned a = uint32_t(it->first) + dx, b = uint32_t(it->second) + dx;
        ++it;
        if(b <= a) continue;
        if(b > unsigned(w) * 8) return false;
        const unsigned l = a >> 3, r = b >> 3;
        d[2*l] += 8 - (a & 7);
        d[2*l+2] += a & 7;
        d[2*r] -= 8 - (b & 7);
        d[2*r+2] -= b & 7;
        first = (std::min)(first, l);
        last = (std::max)(last, (b+7) >> 3);
    }
    lo = int(first);
    hi = int(last);
    return true;
}

inline __m256i resolve(const unsigned char* p, __m256i& carry)
{
    __m256i a = _mm256_loadu_si256((const __m256i*)p);
    a = _mm256_add_epi8(a,_mm256_slli_si256(a,2));
    a = _mm256_add_epi8(a,_mm256_slli_si256(a,4));
    a = _mm256_add_epi8(a,_mm256_slli_si256(a,8));
    // Each 128-bit lane has its own prefix. Add the first lane's total
    // to the second, and broadcast their combined total to the next vector.
    const __m256i ends = _mm256_shuffle_epi8(a,_mm256_set1_epi16(0x0f0e));
    const __m256i first = _mm256_permute2x128_si256(ends,ends,0x08);
    const __m256i both = _mm256_add_epi8(ends,_mm256_permute2x128_si256(ends,ends,0x01));
    a = _mm256_add_epi8(_mm256_add_epi8(a,first),carry);
    carry = _mm256_add_epi8(carry,both);
    // Same 0..64 union and rounding as ResolveCoverage.
    const __m256i twice = _mm256_add_epi8(a,a);
    return _mm256_add_epi8(_mm256_add_epi8(twice,twice),_mm256_cmpgt_epi8(a,_mm256_set1_epi8(32)));
}

template<class Buffer>
__declspec(noinline) bool paint(unsigned char* pixels, int w, int h, int* a0, int* b0,
                                int* a1, int* b1, const Buffer& body, const Buffer& border,
                                unsigned xsub, unsigned ysub)
{
    if(!pixels || w < 1 || w > Limit || h < 1 || size_t(w) > SIZE_MAX / 2 / size_t(h)) return false;
    alignas(32) unsigned char delta[2 * (Limit + Padding)];
    const unsigned dx = xsub - 0x40000000u, dy = ysub - 0x40000000u;
    auto p = body.begin(), q = border.begin();
    for(int y = 0; y < h; ++y)
    {
        std::memset(delta,0,2 * (size_t(w) + Padding));
        if(!accumulate(delta,p,body.end(),y,w,dx,dy,a0[y],b0[y]) ||
           !accumulate(delta+1,q,border.end(),y,w,dx,dy,a1[y],b1[y])) return false;
        int x = (std::min)(a0[y],a1[y]);
        const int end = (std::max)(b0[y],b1[y]);
        unsigned char* row = pixels + 2 * size_t(y) * w;
        if(x) std::memset(row,0,2 * size_t(x));
        if(x >= end) continue;
        __m256i carry = _mm256_setzero_si256();
        for(; x+16 <= end; x+=16)
            _mm256_storeu_si256((__m256i*)(row+2*x),resolve(delta+2*x,carry));
        if(x < end)
        {
            const __m256i tail = resolve(delta+2*x,carry);
            std::memcpy(row+2*x,&tail,2 * size_t(end-x));
        }
        if(end < w) std::memset(row+2*end,0,2 * size_t(w-end));
    }
    _mm256_zeroupper();
    return p == body.end() && q == border.end();
}
} }
