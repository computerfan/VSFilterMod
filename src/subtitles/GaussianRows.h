#pragma once

// The same two Gaussian passes as BlurPlane, with their separate rounding.
// Only called on AVX2 hosts, on byte input with radius 1..63. The padded
// short line already supplied by BlurPlane holds either pixels or exclusive
// prefix sums. The latter can wrap: a difference spans at most 127 pixels,
// so 0 <= difference <= 127*255 < 32768 even after many wraps.
#include <immintrin.h>
#include <algorithm>
#include <cstring>

namespace vsfm { namespace gaussian_rows {

inline __m256i samples(const unsigned char* row, int plane, int x)
{
    const __m256i v = _mm256_loadu_si256((const __m256i*)(row + 2 * x));
    return plane ? _mm256_srli_epi16(v,8) : _mm256_and_si256(v,_mm256_set1_epi16(255));
}

inline void prefix(short* line, const unsigned char* row, int plane,
                   int first, int last, int left, int stop)
{
    std::fill(line + left, line + first + 1, (short)0);
    const __m256i pick = _mm256_set1_epi16(0x0f0e);
    __m256i carry = _mm256_setzero_si256();
    int x = first;
    for(; x + 16 <= last; x += 16)
    {
        __m256i v = samples(row,plane,x);
        v = _mm256_add_epi16(v, _mm256_slli_si256(v,2));
        v = _mm256_add_epi16(v, _mm256_slli_si256(v,4));
        v = _mm256_add_epi16(v, _mm256_slli_si256(v,8));
        const __m256i ends = _mm256_shuffle_epi8(v,pick);
        const __m256i lower = _mm256_permute2x128_si256(ends,ends,0x08);
        const __m256i total = _mm256_add_epi16(ends,_mm256_permute2x128_si256(ends,ends,0x01));
        v = _mm256_add_epi16(_mm256_add_epi16(v,lower),carry);
        _mm256_storeu_si256((__m256i*)(line+x+1),v);
        carry = _mm256_add_epi16(carry,total);
    }
    unsigned short sum = (unsigned short)_mm_cvtsi128_si32(_mm256_castsi256_si128(carry));
    for(; x < last; ++x)
    {
        sum += row[2*x+plane];
        line[x+1] = (short)sum;
    }
    std::fill(line + last + 1, line + stop, (short)sum);
}

template<bool Difference, class Pair>
inline __m256i combine(const Pair& pair, int x)
{
    const __m256i a = _mm256_loadu_si256((const __m256i*)(pair.a+x));
    const __m256i b = _mm256_loadu_si256((const __m256i*)(pair.b+x));
    return Difference ? _mm256_sub_epi16(a,b) : _mm256_add_epi16(a,b);
}

// Preserve the unpack order in the running vertical sums. The final
// signed pack restores all 16 lanes without reordering the accumulator.
struct Block
{
    __m256i lo, hi;
    template<bool Difference, class Pair>
    void sum(const Pair* pairs, const int* weights, int n, int x)
    {
        lo = hi = _mm256_setzero_si256();
        for(int i = 0; i < n; i += 2)
        {
            const __m256i a = combine<Difference>(pairs[i],x);
            const __m256i b = combine<Difference>(pairs[i+1],x);
            const __m256i w = _mm256_set1_epi32(weights[i/2]);
            lo = _mm256_add_epi32(lo,_mm256_madd_epi16(_mm256_unpacklo_epi16(a,b),w));
            hi = _mm256_add_epi32(hi,_mm256_madd_epi16(_mm256_unpackhi_epi16(a,b),w));
        }
    }
    __m256i scaled(__m256 k) const
    {
        const __m256i a = _mm256_cvtps_epi32(_mm256_mul_ps(_mm256_cvtepi32_ps(lo),k));
        const __m256i b = _mm256_cvtps_epi32(_mm256_mul_ps(_mm256_cvtepi32_ps(hi),k));
        return _mm256_packs_epi32(a,b);
    }
};

template<class Kernel, class Pair>
__declspec(noinline) void across(const unsigned char* row, int plane, int a, int b,
                               int x0, int x1, const Kernel& ker, short* line,
                               const short* zero, Pair* pairs, const int* tw, int nt,
                               const int* bw, int nb, float scale, short* mid)
{
    const bool boxes = ker.boxes();
    const int first = x0 - ker.r, stop = x1 + ker.r + 16;
    if(boxes)
    {
        prefix(line,row,plane,a,b,first,stop);
        for(int j = 0; j < nb; ++j)
        {
            const int t = j < (int)ker.box.size() ? ker.box[j].t : 0;
            pairs[j] = {line+t+1,line-t};
        }
    }
    else
    {
        std::fill(line + first, line + a, (short)0);
        int x = a;
        for(; x + 16 <= b; x += 16)
            _mm256_storeu_si256((__m256i*)(line+x),samples(row,plane,x));
        for(; x < b; ++x) line[x] = row[2*x+plane];
        std::fill(line + b, line + stop, (short)0);
        for(int t = 0; t < nt; ++t)
            pairs[t] = {t <= ker.r ? line-t : zero,t && t <= ker.r ? line+t : zero};
    }
    const __m256 k = _mm256_set1_ps(scale);
    for(int x = x0; x < x1; x += 16)
    {
        Block v;
        if(boxes) v.sum<true>(pairs,bw,nb,x);
        else v.sum<false>(pairs,tw,nt,x);
        _mm256_storeu_si256((__m256i*)(mid+x),v.scaled(k));
    }
    _mm256_zeroupper();
}

template<bool Difference, class Pair>
__declspec(noinline) void down(unsigned char* row, int plane, int a, int b, const Pair* pairs,
                             const int* weights, int n, int* acc, float scale)
{
    const __m256 k = _mm256_set1_ps(scale);
    const __m256i keep = _mm256_set1_epi16(plane ? (short)0x00ff : (short)0xff00);
    for(int x = a; x < b; x += 16)
    {
        Block v;
        v.sum<Difference>(pairs,weights,n,x);
        if(acc)
        {
            __m256i* p = (__m256i*)(acc+x);
            if(Difference)
            {
                v.lo = _mm256_add_epi32(v.lo,_mm256_loadu_si256(p));
                v.hi = _mm256_add_epi32(v.hi,_mm256_loadu_si256(p+1));
            }
            _mm256_storeu_si256(p,v.lo);
            _mm256_storeu_si256(p+1,v.hi);
        }
        __m256i out = _mm256_min_epi16(v.scaled(k),_mm256_set1_epi16(255));
        if(plane) out = _mm256_slli_epi16(out,8);
        unsigned char* dst = row + 2*x;
        if(b-x >= 16)
        {
            const __m256i old = _mm256_loadu_si256((const __m256i*)dst);
            _mm256_storeu_si256((__m256i*)dst,_mm256_or_si256(_mm256_and_si256(old,keep),out));
        }
        else
        {
            __m256i old = _mm256_setzero_si256();
            std::memcpy(&old,dst,2*size_t(b-x));
            out = _mm256_or_si256(_mm256_and_si256(old,keep),out);
            std::memcpy(dst,&out,2*size_t(b-x));
        }
    }
    _mm256_zeroupper();
}
} }
