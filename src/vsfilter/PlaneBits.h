#pragma once
#include <cstdint>
#include <emmintrin.h>

namespace vsfm {
// Host samples are low-justified. The two temporary byte planes are the
// high and low bytes after scaling to the full 16-bit range by a shift.
// Rows of a cropped frame need not be 16-byte aligned.
template<int Bits>
inline void SplitBits(int n, const uint16_t* in, uint8_t* hi, uint8_t* lo)
{
    static_assert(Bits>=8 && Bits<=16, "Unsupported planar depth");
    const __m128i mask = _mm_set1_epi16(255);
    for(; n>=16; n-=16, in+=16, hi+=16, lo+=16)
    {
        const __m128i a = _mm_loadu_si128((const __m128i*)in);
        const __m128i b = _mm_loadu_si128((const __m128i*)(in+8));
        const __m128i high = _mm_packus_epi16(_mm_srli_epi16(a,Bits-8),_mm_srli_epi16(b,Bits-8));
        const __m128i low = _mm_packus_epi16(_mm_and_si128(_mm_slli_epi16(a,16-Bits),mask),
                                             _mm_and_si128(_mm_slli_epi16(b,16-Bits),mask));
        _mm_storeu_si128((__m128i*)hi,high);
        _mm_storeu_si128((__m128i*)lo,low);
    }
    if(n>=8)
    {
        const __m128i a = _mm_loadu_si128((const __m128i*)in);
        const __m128i b = _mm_srli_epi16(a,Bits-8);
        const __m128i c = _mm_and_si128(_mm_slli_epi16(a,16-Bits),mask);
        _mm_storel_epi64((__m128i*)hi,_mm_packus_epi16(b,b));
        _mm_storel_epi64((__m128i*)lo,_mm_packus_epi16(c,c));
        in+=8; hi+=8; lo+=8; n-=8;
    }
    for(int i=0; i<n; ++i)
    {
        hi[i] = (uint8_t)(in[i]>>(Bits-8));
        lo[i] = (uint8_t)(in[i]<<(16-Bits));
    }
}

template<int Bits>
inline void MergeBits(int n, uint16_t* out, const uint8_t* hi, const uint8_t* lo)
{
    static_assert(Bits>=8 && Bits<=16, "Unsupported planar depth");
    for(; n>=16; n-=16, out+=16, hi+=16, lo+=16)
    {
        const __m128i a = _mm_loadu_si128((const __m128i*)lo);
        const __m128i b = _mm_loadu_si128((const __m128i*)hi);
        _mm_storeu_si128((__m128i*)out,_mm_srli_epi16(_mm_unpacklo_epi8(a,b),16-Bits));
        _mm_storeu_si128((__m128i*)(out+8),_mm_srli_epi16(_mm_unpackhi_epi8(a,b),16-Bits));
    }
    if(n>=8)
    {
        const __m128i a = _mm_loadl_epi64((const __m128i*)lo);
        const __m128i b = _mm_loadl_epi64((const __m128i*)hi);
        _mm_storeu_si128((__m128i*)out,_mm_srli_epi16(_mm_unpacklo_epi8(a,b),16-Bits));
        out+=8; hi+=8; lo+=8; n-=8;
    }
    for(int i=0; i<n; ++i) out[i] = (uint16_t)(((hi[i]<<8)|lo[i])>>(16-Bits));
}
}
