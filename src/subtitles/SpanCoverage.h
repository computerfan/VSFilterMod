#pragma once

#include <cstddef>
#include <cstdint>
#ifdef VMOD_SIMDE
#include "../libass-vmod/platform/Simd.h"
#else
#include <emmintrin.h>
#endif
#ifdef __wasm_simd128__
#include <wasm_simd128.h>
#endif

namespace vsfm {
// Store the changes in coverage across a scanline. At a left edge,
// 8-fraction samples enter the current pixel, then the rest enter the
// next one. At a right edge the same two contributions leave. This
// also works when both endpoints are inside a single pixel.
inline void AccumulateSpan(unsigned char* dst, size_t first, size_t last,
                           size_t x1, size_t x2, size_t width)
{
    const unsigned a = x1 & 7, b = x2 - (last << 3);
    dst[0] += 8 - a;
    if(first + 1 < width) dst[2] += a;
    dst += (last - first) * 2;
    dst[0] -= 8 - b;
    if(last + 1 < width) dst[2] -= b;
}

// Scan conversion and widening both emit spans in increasing row order.
// Keep one row's address and extrema in registers for its eight subrows.
template<class Buffer>
inline void AccumulatePlane(unsigned char* plane, int width, int* from, int* to,
                            const Buffer& spans, unsigned xsub, unsigned ysub)
{
    const unsigned dx = xsub - 0x40000000u, dy = ysub - 0x40000000u;
    auto it = spans.begin();
    const auto end = spans.end();
    while(it != end)
    {
        const unsigned y = (uint32_t(it->first >> 32) + dy) >> 3;
        auto* row = plane + 2*size_t(width)*y;
        size_t lo = width, hi = 0;
        do
        {
            const unsigned a = uint32_t(it->first) + dx, b = uint32_t(it->second) + dx;
            if(b > a)
            {
                const unsigned l = a >> 3, r = (b-1) >> 3;
                lo = l < lo ? l : lo;
                hi = r+1 > hi ? r+1 : hi;
                AccumulateSpan(row+2*l,l,r,a,b,width);
            }
            ++it;
        } while(it != end && ((uint32_t(it->first >> 32) + dy) >> 3) == y);
        from[y] = int(lo);
        to[y] = int(hi);
    }
}

// A directly reduced outline already contains its 8x8 sample count.
// Only its companion fill plane needs the horizontal prefix sum.
template<bool Direct=false>
inline void ResolveCoverage(unsigned char* row, int x, int end, int width)
{
    if(x >= end) return;
    // Clear the departing edge if it lies just outside the painted row.
    if(end < width) row[2*end] = row[2*end+1] = 0;
    __m128i carry = _mm_setzero_si128();
    const __m128i half = _mm_set1_epi8(32);
    for(; x + 8 <= end; x += 8)
    {
        __m128i* p = (__m128i*)(row + 2*x);
        const __m128i samples = _mm_loadu_si128(p);
        __m128i v = Direct ? _mm_and_si128(samples,_mm_set1_epi16(255)) : samples;
        // Prefix sums of eight independent body/outline pairs. Addition
        // modulo 256 restores both original 8x8 counts exactly.
        v = _mm_add_epi8(v, _mm_slli_si128(v, 2));
        v = _mm_add_epi8(v, _mm_slli_si128(v, 4));
        v = _mm_add_epi8(v, _mm_slli_si128(v, 8));
        v = _mm_add_epi8(v, carry);
#ifdef __wasm_simd128__
        carry = wasm_i16x8_shuffle(v, v, 7,7,7,7,7,7,7,7);
#else
        carry = _mm_shuffle_epi32(_mm_shufflehi_epi16(v, 255), 255);
#endif
        // The union covers at most 64 samples. Within [0,64],
        // (255*v + 32) >> 6 = 4*v - (v > 32), even at 64.
        if(Direct) v = _mm_or_si128(v,_mm_and_si128(samples,_mm_set1_epi16(-256)));
        const __m128i twice = _mm_add_epi8(v,v);
        _mm_storeu_si128(p, _mm_add_epi8(_mm_add_epi8(twice,twice), _mm_cmpgt_epi8(v,half)));
    }
    unsigned char body = (unsigned char)_mm_cvtsi128_si32(carry);
    unsigned char edge = (unsigned char)(_mm_cvtsi128_si32(carry) >> 8);
    for(; x < end; ++x)
    {
        body += row[2*x];
        edge = (unsigned char)((Direct ? 0 : edge) + row[2*x+1]);
        row[2*x] = (unsigned char)((body*255 + 32) >> 6);
        row[2*x+1] = (unsigned char)((edge*255 + 32) >> 6);
    }
}
}
