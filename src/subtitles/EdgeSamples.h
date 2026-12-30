#pragma once

// One 12-bit sample per 16-bit lane. Edge blur retains four fractional
// bits across all integer and fractional passes. The host buffer and a
// packed device row differ only in their pitch and odd-width padding.
#include <cstddef>
#include <cstring>
#if defined(VMOD_SIMDE)
#include "../libass-vmod/platform/Simd.h"
#elif defined(_MSC_VER) || defined(__SSE2__)
#include <emmintrin.h>
#endif

namespace vsfm {
inline void PackEdgeRow(void* out, const unsigned char* pairs, const unsigned short* fine,
                        int plane, int width)
{
    unsigned char* dst = (unsigned char*)out;
    int x = 0;
#if defined(VMOD_SIMDE) || defined(_MSC_VER) || defined(__SSE2__)
    const __m128i low = _mm_set1_epi16(255);
    for(; x + 8 <= width; x += 8)
    {
        __m128i r;
        if(fine)
        {
            const __m128i v = _mm_loadu_si128((const __m128i*)(fine + x));
            // Round in the same direction as (v + 8) >> 4.
            r = _mm_add_epi16(_mm_srli_epi16(v, 4), _mm_and_si128(_mm_srli_epi16(v, 3), _mm_set1_epi16(1)));
        }
        else
        {
            const __m128i v = _mm_loadu_si128((const __m128i*)(pairs + 2*x));
            r = _mm_slli_epi16(plane ? _mm_srli_epi16(v, 8) : _mm_and_si128(v, low), 4);
        }
        _mm_storeu_si128((__m128i*)(dst + 2*x), r);
    }
#endif
    for(; x < width; ++x)
    {
        const unsigned short v = (unsigned short)(fine ? (fine[x] + 8) >> 4 : pairs[2*x + plane] << 4);
        memcpy(dst + 2*x, &v, sizeof(v));
    }
}

inline void UnpackEdgeRow(unsigned char* pairs, unsigned short* fine, const void* in,
                          int plane, int width)
{
    const unsigned char* src = (const unsigned char*)in;
    int x = 0;
#if defined(VMOD_SIMDE) || defined(_MSC_VER) || defined(__SSE2__)
    const __m128i keep = _mm_set1_epi16(plane ? 255 : -256);
    for(; x + 8 <= width; x += 8)
    {
        const __m128i v = _mm_loadu_si128((const __m128i*)(src + 2*x));
        if(fine) _mm_storeu_si128((__m128i*)(fine + x), _mm_slli_epi16(v, 4));
        const __m128i a = _mm_srli_epi16(_mm_add_epi16(v, _mm_set1_epi16(8)), 4);
        const __m128i r = plane ? _mm_slli_epi16(a, 8) : a;
        __m128i* p = (__m128i*)(pairs + 2*x);
        _mm_storeu_si128(p, _mm_or_si128(_mm_and_si128(_mm_loadu_si128(p), keep), _mm_andnot_si128(keep, r)));
    }
#endif
    for(; x < width; ++x)
    {
        unsigned short v;
        memcpy(&v, src + 2*x, sizeof(v));
        pairs[2*x + plane] = (unsigned char)((v + 8) >> 4);
        if(fine) fine[x] = (unsigned short)(v << 4);
    }
}
}
