/*
    Copyright 2007  Niels Martin Hansen

    This program is free software; you can redistribute it and/or modify
    it under the terms of the GNU General Public License as published by
    the Free Software Foundation; either version 2 of the License, or
    (at your option) any later version.

    This program is distributed in the hope that it will be useful,
    but WITHOUT ANY WARRANTY; without even the implied warranty of
    MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
    GNU General Public License for more details.

    You should have received a copy of the GNU General Public License along
    with this program; if not, write to the Free Software Foundation, Inc.,
    51 Franklin Street, Fifth Floor, Boston, MA 02110-1301 USA.

    Contact:
    E-mail: <jiifurusu@gmail.com>
    IRC: jfs in #aegisub on irc.rizon.net

 */

#pragma once

#ifdef _OPENMP
#include <omp.h>
#endif
#include <math.h>
#include <vector>
#include <intrin.h>
#include <immintrin.h>
#include "Parallel.h"

namespace vsfm
{
// whether the processor and the system run AVX2 (asked once)
inline bool HasAVX2()
{
    static const bool has = []
    {
        int r[4];
        __cpuid(r, 0);
        if(r[0] < 7) return false;
        __cpuid(r, 1);
        if(!(r[2] & (1 << 27)) || !(r[2] & (1 << 28))) return false; // OSXSAVE, AVX
        if((_xgetbv(0) & 6) != 6) return false;                      // the system saves the ymm registers
        __cpuidex(r, 7, 0);
        return (r[1] & (1 << 5)) != 0;
    }();
    return has;
}

// One plane of two interleaved (every other byte) filtered two taps at a time: the pixels of two taps go in 16-bit
// pairs and are multiplied by the pair of weights and summed in one step, exactly as one by one, since the weights fit
// in 16 bits. taps[k] + 2 x is tap k's pixel for output x (2 * npairs taps: an odd last one comes twice, the second
// time with weight 0); pairs[j] holds the weights of taps 2j and 2j+1. Writes acc[x] for x0 <= x < x1, x1 - x0 a
// multiple of 16; reads the 32 bytes from taps[k] + 2 x0 on, for each block of 16.
inline void SumTapPairs_SSE2(const unsigned char* const* taps, const int* pairs, int npairs, int* acc, int x0, int x1)
{
    const __m128i m = _mm_set1_epi16(0x00ff);
    for(int x = x0; x < x1; x += 16)
    {
        __m128i a0 = _mm_setzero_si128(), a1 = a0, a2 = a0, a3 = a0;
        for(int j = 0; j < npairs; j++)
        {
            const __m128i kk = _mm_set1_epi32(pairs[j]);
            const unsigned char* p = taps[2 * j] + 2 * x;
            const unsigned char* q = taps[2 * j + 1] + 2 * x;
            const __m128i p0 = _mm_and_si128(_mm_loadu_si128((const __m128i*)p), m);
            const __m128i q0 = _mm_and_si128(_mm_loadu_si128((const __m128i*)q), m);
            const __m128i p1 = _mm_and_si128(_mm_loadu_si128((const __m128i*)(p + 16)), m);
            const __m128i q1 = _mm_and_si128(_mm_loadu_si128((const __m128i*)(q + 16)), m);
            a0 = _mm_add_epi32(a0, _mm_madd_epi16(_mm_unpacklo_epi16(p0, q0), kk));
            a1 = _mm_add_epi32(a1, _mm_madd_epi16(_mm_unpackhi_epi16(p0, q0), kk));
            a2 = _mm_add_epi32(a2, _mm_madd_epi16(_mm_unpacklo_epi16(p1, q1), kk));
            a3 = _mm_add_epi32(a3, _mm_madd_epi16(_mm_unpackhi_epi16(p1, q1), kk));
        }
        _mm_storeu_si128((__m128i*)(acc + x), a0);
        _mm_storeu_si128((__m128i*)(acc + x + 4), a1);
        _mm_storeu_si128((__m128i*)(acc + x + 8), a2);
        _mm_storeu_si128((__m128i*)(acc + x + 12), a3);
    }
}

inline void SumTapPairs_AVX2(const unsigned char* const* taps, const int* pairs, int npairs, int* acc, int x0, int x1)
{
    const __m256i m = _mm256_set1_epi16(0x00ff);
    int x = x0;
    // the 128-bit halves are paired separately: lo holds the sums of pixels 0-3 and 8-11, hi those of 4-7 and 12-15
    for(; x + 32 <= x1; x += 32)
    {
        __m256i lo0 = _mm256_setzero_si256(), hi0 = lo0, lo1 = lo0, hi1 = lo0;
        for(int j = 0; j < npairs; j++)
        {
            const __m256i kk = _mm256_set1_epi32(pairs[j]);
            const unsigned char* p = taps[2 * j] + 2 * x;
            const unsigned char* q = taps[2 * j + 1] + 2 * x;
            const __m256i p0 = _mm256_and_si256(_mm256_loadu_si256((const __m256i*)p), m);
            const __m256i q0 = _mm256_and_si256(_mm256_loadu_si256((const __m256i*)q), m);
            const __m256i p1 = _mm256_and_si256(_mm256_loadu_si256((const __m256i*)(p + 32)), m);
            const __m256i q1 = _mm256_and_si256(_mm256_loadu_si256((const __m256i*)(q + 32)), m);
            lo0 = _mm256_add_epi32(lo0, _mm256_madd_epi16(_mm256_unpacklo_epi16(p0, q0), kk));
            hi0 = _mm256_add_epi32(hi0, _mm256_madd_epi16(_mm256_unpackhi_epi16(p0, q0), kk));
            lo1 = _mm256_add_epi32(lo1, _mm256_madd_epi16(_mm256_unpacklo_epi16(p1, q1), kk));
            hi1 = _mm256_add_epi32(hi1, _mm256_madd_epi16(_mm256_unpackhi_epi16(p1, q1), kk));
        }
        _mm256_storeu_si256((__m256i*)(acc + x), _mm256_permute2x128_si256(lo0, hi0, 0x20));
        _mm256_storeu_si256((__m256i*)(acc + x + 8), _mm256_permute2x128_si256(lo0, hi0, 0x31));
        _mm256_storeu_si256((__m256i*)(acc + x + 16), _mm256_permute2x128_si256(lo1, hi1, 0x20));
        _mm256_storeu_si256((__m256i*)(acc + x + 24), _mm256_permute2x128_si256(lo1, hi1, 0x31));
    }
    for(; x < x1; x += 16)
    {
        __m256i lo = _mm256_setzero_si256(), hi = lo;
        for(int j = 0; j < npairs; j++)
        {
            const __m256i kk = _mm256_set1_epi32(pairs[j]);
            const __m256i p = _mm256_and_si256(_mm256_loadu_si256((const __m256i*)(taps[2 * j] + 2 * x)), m);
            const __m256i q = _mm256_and_si256(_mm256_loadu_si256((const __m256i*)(taps[2 * j + 1] + 2 * x)), m);
            lo = _mm256_add_epi32(lo, _mm256_madd_epi16(_mm256_unpacklo_epi16(p, q), kk));
            hi = _mm256_add_epi32(hi, _mm256_madd_epi16(_mm256_unpackhi_epi16(p, q), kk));
        }
        _mm256_storeu_si256((__m256i*)(acc + x), _mm256_permute2x128_si256(lo, hi, 0x20));
        _mm256_storeu_si256((__m256i*)(acc + x + 8), _mm256_permute2x128_si256(lo, hi, 0x31));
    }
    _mm256_zeroupper();
}

inline void SumTapPairs(const unsigned char* const* taps, const int* pairs, int npairs, int* acc, int x0, int x1)
{
    if(HasAVX2()) SumTapPairs_AVX2(taps, pairs, npairs, acc, x0, x1);
    else SumTapPairs_SSE2(taps, pairs, npairs, acc, x0, x1);
}

// One plane of two interleaved: out[2 x] = acc[x] / d rounded down, 0 to 255, eight at a time with AVX2, for x from 0
// to where it returns (the rest is left to the caller). The quotient is first had from a float reciprocal, which is
// within one of it (acc[x] is held to 256 d at most), then put right by one step, as ExactDivider does. The other
// plane's bytes stay if keep, else they become 0. Reads and writes nothing past out[2 width - 3].
inline int DivideRow(const int* acc, unsigned char* out, int width, int d, bool keep)
{
    if(!HasAVX2() || d <= 0 || d > 0x7fffffff / 258) return 0;
    const __m256i dv = _mm256_set1_epi32(d), zero = _mm256_setzero_si256(), capv = _mm256_set1_epi32(256 * d);
    const __m256i one = _mm256_set1_epi32(1);
    const __m256 inv = _mm256_set1_ps(1.0f / d);
    const __m128i other = _mm_set1_epi16((short)0xff00), top = _mm_set1_epi16(255);
    int x = 0;
    for(; x + 8 < width; x += 8)
    {
        const __m256i a = _mm256_min_epi32(_mm256_max_epi32(_mm256_loadu_si256((const __m256i*)(acc + x)), zero), capv);
        __m256i q = _mm256_cvttps_epi32(_mm256_mul_ps(_mm256_cvtepi32_ps(a), inv));
        const __m256i qd = _mm256_mullo_epi32(q, dv);
        // one less where q d > a, one more where (q + 1) d <= a
        q = _mm256_add_epi32(q, _mm256_cmpgt_epi32(qd, a));
        q = _mm256_add_epi32(q, _mm256_add_epi32(one, _mm256_cmpgt_epi32(_mm256_add_epi32(qd, dv), a)));
        const __m128i v = _mm_min_epu16(_mm_packus_epi32(_mm256_castsi256_si128(q), _mm256_extracti128_si256(q, 1)), top);
        __m128i* o = (__m128i*)(out + 2 * x);
        _mm_storeu_si128(o, keep ? _mm_or_si128(_mm_and_si128(_mm_loadu_si128(o), other), v) : v);
    }
    _mm256_zeroupper();
    return x;
}

// the weights of the taps two by two for SumTapPairs; empty if one does not fit in 16 bits
inline std::vector<int> TapPairs(const int* kernel, int kernel_size)
{
    std::vector<int> pairs((kernel_size + 1) / 2);
    for(int k = 0; k < kernel_size; k++)
        if(kernel[k] < 0 || kernel[k] > 32767) return std::vector<int>();
    for(int j = 0; 2 * j < kernel_size; j++)
    {
        const int k0 = kernel[2 * j], k1 = 2 * j + 1 < kernel_size ? kernel[2 * j + 1] : 0;
        pairs[j] = (k1 << 16) | k0;
    }
    return pairs;
}
}

// accum / divisor for 0 <= accum < 2^31, exactly, without a division per pixel
struct ExactDivider
{
    int d; double inv;
    explicit ExactDivider(int divisor) : d(divisor), inv(1.0 / divisor) {}
    int operator()(int accum) const
    {
        int q = (int)(accum * inv);
        if (q * d > accum) q--;
        else if ((q + 1) * d <= accum) q++;
        return q;
    }
};

// Filter an image in horizontal direction with a one-dimensional filter
// PixelDist is the distance in bytes between pixels. Taps that fall off a row wrap around to its other end.
// Each row is summed tap by tap into a buffer of integer sums (the same sums as tap by tap per pixel); bands of rows
// go to several threads.
template<ptrdiff_t PixelDist>
void SeparableFilterX(unsigned char *src, unsigned char *dst, int width, int height, ptrdiff_t stride, int *kernel, int kernel_size, int divisor, int direction)
{
    const ExactDivider div(divisor);
    const int r = kernel_size / 2;
    // the pixels whose taps all fall inside the row, but for the last pixel, go to SumTapPairs
    const std::vector<int> pairs = PixelDist == 2 && direction != 2 ? vsfm::TapPairs(kernel, kernel_size) : std::vector<int>();
    const int s0 = r, s1 = pairs.empty() ? r : r + max(0, (width - 1 - 2 * r) / 16 * 16);
    vsfm::ParallelRows(height, width * (direction == 2 ? 1 : kernel_size), [&](int y0, int y1)
    {
    std::vector<int> acc(width);
    std::vector<const unsigned char*> taps(pairs.size() * 2);
    for(int y = y0; y < y1; y++)
    {
        const unsigned char *in = src + y * stride;
        unsigned char *out = dst + y * stride;
        if (direction == 2)
        {
            int ksum = 0;
            for(int k = 0; k < kernel_size; k++) ksum += kernel[k];
            for(int x = 0; x < width; x++) acc[x] = in[x * PixelDist] * ksum;
        }
        else if (s1 > s0)
        {
            for(int k = 0; k < (int)taps.size(); k++) taps[k] = in + (min(k, kernel_size - 1) - r) * PixelDist;
            vsfm::SumTapPairs(taps.data(), pairs.data(), (int)pairs.size(), acc.data(), s0, s1);
            for(int x = 0; x < width; x = x + 1 == s0 ? s1 : x + 1)
            {
                int a = 0;
                for(int k = 0; k < kernel_size; k++)
                {
                    int xx = x + k - r;
                    if(xx < 0) xx += width;
                    else if(xx >= width) xx -= width;
                    a += in[xx * PixelDist] * kernel[k];
                }
                acc[x] = a;
            }
        }
        else
        {
            for(int x = 0; x < width; x++) acc[x] = 0;
            for(int k = 0; k < kernel_size; k++)
            {
                const int off = k - r, kv = kernel[k];
                const int xa = off < 0 ? min(-off, width) : 0, xb = off > 0 ? max(width - off, 0) : width;
                for(int x = 0; x < xa; x++) acc[x] += in[(x + off + width) * PixelDist] * kv;
                const unsigned char *p = in + off * PixelDist;
                for(int x = xa; x < xb; x++) acc[x] += p[x * PixelDist] * kv;
                for(int x = xb; x < width; x++) acc[x] += in[(x + off - width) * PixelDist] * kv;
            }
        }
        for(int x = PixelDist == 2 ? vsfm::DivideRow(acc.data(), out, width, divisor, false) : 0; x < width; x++)
        {
            int v = div(acc[x]);
            if(v > 255) v = 255;
            if(v < 0) v = 0;
            out[x * PixelDist] = (unsigned char)v;
        }
    }
    });
}


// Filter an image in vertical direction with a one-dimensional filter
// This one templated with PixelWidth since the channel interlacing is horizontal only,
// filtering once vertically will automatically catch all channels.
// (Width must be multiplied by pixel width for that to happen though.)
// Rows are summed whole, tap by tap, so memory is read along rows; bands of rows go to several threads.
template<ptrdiff_t PixelDist>
void SeparableFilterY(unsigned char *src, unsigned char *dst, int width, int height, ptrdiff_t stride, int *kernel, int kernel_size, int divisor, int direction)
{
    const ExactDivider div(divisor);
    const int r = kernel_size / 2;
    // all pixels but the last few go to SumTapPairs
    const std::vector<int> pairs = PixelDist == 2 && direction != 1 ? vsfm::TapPairs(kernel, kernel_size) : std::vector<int>();
    const int s1 = pairs.empty() ? 0 : (width - 1) / 16 * 16;
    vsfm::ParallelRows(height, width * (direction == 1 ? 1 : kernel_size), [&](int y0, int y1)
    {
    std::vector<int> acc(width);
    std::vector<const unsigned char*> taps(pairs.size() * 2);
    for(int y = y0; y < y1; y++)
    {
        if(s1 > 0)
        {
            for(int k = 0; k < (int)taps.size(); k++)
            {
                int yy = y + min(k, kernel_size - 1) - r;
                if (yy < 0) yy += height;
                if (yy >= height) yy -= height;
                taps[k] = src + yy * stride;
            }
            vsfm::SumTapPairs(taps.data(), pairs.data(), (int)pairs.size(), acc.data(), 0, s1);
            for(int x = s1; x < width; x++)
            {
                int a = 0;
                for(int k = 0; k < kernel_size; k++) a += taps[k][x * PixelDist] * kernel[k];
                acc[x] = a;
            }
        }
        else
        {
        for(int x = 0; x < width; x++) acc[x] = 0;
        for(int k = 0; k < kernel_size; k++)
        {
            int yy = y;
            if (direction != 1)
            {
                yy = y + k - r;
                if (yy < 0) yy += height;
                if (yy >= height) yy -= height;
            }
            const unsigned char *p = src + yy * stride;
            const int kv = kernel[k];
            for(int x = 0; x < width; x++) acc[x] += p[x * PixelDist] * kv;
        }
        }
        unsigned char *out = dst + y * stride;
        for(int x = PixelDist == 2 ? vsfm::DivideRow(acc.data(), out, width, divisor, true) : 0; x < width; x++)
        {
            int v = div(acc[x]);
            if(v > 255) v = 255;
            if(v < 0) v = 0;
            out[x * PixelDist] = (unsigned char)v;
        }
    }
    });
}


static inline double NormalDist(double sigma, double x)
{
    if(sigma <= 0 && x == 0) return 1;
    else if(sigma <= 0) return 0;
    else return exp(-(x * x) / (2 * sigma * sigma)) / (sigma * sqrt(2 * 3.1415926535));
}


struct GaussianKernel
{
    int *kernel;
    int width;
    int divisor;
    inline GaussianKernel(double sigma)
    {
        width = (int)(sigma * 3 + 0.5) | 1; // binary-or with 1 to make sure the number is odd
        if(width < 3) width = 3;
        kernel = DNew int[width];
        kernel[width/2] = (int)(NormalDist(sigma, 0) * 255);
        divisor = kernel[width/2];
        for(int x = width / 2 - 1; x >= 0; x--)
        {
            int val = (int)(NormalDist(sigma, width / 2 - x) * 255 + 0.5);
            divisor += val * 2;
            kernel[x] = val;
            kernel[width - x - 1] = val;
        }
    }
    inline ~GaussianKernel()
    {
        delete[] kernel;
    }
};