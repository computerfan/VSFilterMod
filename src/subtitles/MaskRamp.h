#pragma once
#ifdef _M_X64
#include "StampMix.h"
#endif

namespace vsfm {
// Recognize the integer result, not the input parameters. A custom gamma,
// inverted levels or a different rounding mode may produce another table.
// Keep such tables on the general path unless every one of the 256 output
// opacities is identical. The stored alpha channel is inverted.
inline bool IsMaskRamp(const int* table, unsigned color, int shift)
{
    if(shift != 0 && shift != 8 && shift != 16 && shift != 24) return false;
    for(int k = 0; k < 256; ++k)
    {
        const int level = shift == 24 ? 255 - k : k;
        const int scale = level + (level == 255);
        if(table[k] != (int(color >> 24) * scale >> 8)) return false;
    }
    return true;
}

#ifdef _M_X64
// Only for AVX2 and a verified table. Consume complete 16-pixel blocks.
// All reads and writes stay within the caller's slice, even at a karaoke
// boundary. Keep the original truncation before multiplying by coverage.
template<bool Body>
inline int MaskRampPixels(unsigned char* dest, const unsigned char* src,
                          const unsigned char* matte, int count, unsigned color, int shift)
{
    if(!(color >> 24)) return count;
    const StampInk ink(color);
    const __m256i ff = _mm256_set1_epi16(255), mask = _mm256_set1_epi32(255);
    const __m256i opacity = _mm256_set1_epi16(short(color >> 24));
    const __m128i bits = _mm_cvtsi32_si128(shift);
    int x = 0;
    for(; x + 16 <= count; x += 16)
    {
        const __m256i v = _mm256_loadu_si256((const __m256i*)(src + 2*x));
        const __m256i inside = _mm256_and_si256(v, ff);
        const __m256i cover = Body ? inside : _mm256_subs_epu16(_mm256_srli_epi16(v,8),inside);
        if(_mm256_testz_si256(cover, cover)) continue;
        const __m256i* input = (const __m256i*)(matte + 4*x);
        const __m256i leftMask = _mm256_loadu_si256(input);
        const __m256i rightMask = _mm256_loadu_si256(input+1);
        const __m256i inverse = _mm256_set1_epi32(-16777216);
        // Alpha mattes often contain long transparent and opaque runs.
        // IsMaskRamp has proved that these endpoints yield 0 and opacity.
        if(shift==24 && _mm256_testc_si256(_mm256_and_si256(leftMask,rightMask),inverse)) continue;
        __m256i weights;
        if(shift==24 && (color>>24)==255 && _mm256_testz_si256(_mm256_or_si256(leftMask,rightMask),inverse))
            weights = cover;
        else
        {
            const __m256i a = _mm256_and_si256(_mm256_srl_epi32(leftMask,bits),mask);
            const __m256i b = _mm256_and_si256(_mm256_srl_epi32(rightMask,bits),mask);
            const __m256i raw = _mm256_permute4x64_epi64(_mm256_packus_epi32(a,b),0xd8);
            const __m256i level = shift == 24 ? _mm256_xor_si256(raw,ff) : raw;
            const __m256i scale = _mm256_sub_epi16(level,_mm256_cmpeq_epi16(level,ff));
            const __m256i alpha = _mm256_srli_epi16(_mm256_mullo_epi16(opacity,scale),8);
            const __m256i t = _mm256_add_epi16(_mm256_mullo_epi16(cover,alpha),_mm256_set1_epi16(128));
            weights = _mm256_mulhi_epu16(t,_mm256_set1_epi16(257));
        }
        if(_mm256_testz_si256(weights,weights)) continue;
        __m256i* const dst = (__m256i*)(dest + 4*x);
        if(_mm256_testc_si256(weights,ff))
        {
            const __m256i rgb = _mm256_set1_epi32(color & 0xffffff);
            _mm256_storeu_si256(dst,rgb);
            _mm256_storeu_si256(dst+1,rgb);
            continue;
        }
        const __m256i left = ink.Blend(_mm256_loadu_si256(dst),_mm256_castsi256_si128(weights));
        const __m256i right = ink.Blend(_mm256_loadu_si256(dst+1),_mm256_extracti128_si256(weights,1));
        _mm256_storeu_si256(dst,left);
        _mm256_storeu_si256(dst+1,right);
    }
    return x;
}
#endif
}
