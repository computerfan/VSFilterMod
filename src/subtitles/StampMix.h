#pragma once

#include <immintrin.h>

namespace vsfm {
// Trim full transparent blocks only. A slanted glyph can have a much
// larger box than its ink. Avoid saving unmodified video on both sides.
inline void TrimSolidRow(const unsigned char* src, int& left, int& right, bool body)
{
    const __m256i low = _mm256_set1_epi16(255);
    auto clear = [&](int x) {
        const __m256i v = _mm256_loadu_si256((const __m256i*)(src+2*x));
        if(body) return _mm256_testz_si256(v,low);
        const auto edge = _mm256_subs_epu16(_mm256_srli_epi16(v,8),_mm256_and_si256(v,low));
        return _mm256_testz_si256(edge,edge);
    };
    while(left+16<=right && clear(left)) left+=16;
    while(left+16<=right && clear(right-16)) right-=16;
}

// Eight source-over operations. Bias the two colour bytes by -128 so
// maddubs can accumulate both weighted terms without saturating. Their
// weights always sum to 255, hence the range is [-32640,32385].
// Rebiasing and rounding adds 128*255 + 128, just the sign bit.
struct StampInk
{
    __m256i rgb;
    __m128i opacity;

    explicit StampInk(unsigned color)
        : rgb(_mm256_set1_epi32((color & 0xffffff) ^ 0x80808080u))
        , opacity(_mm_set1_epi16((short)(color >> 24))) {}

    __forceinline __m256i Over(__m256i dst, __m128i cover) const
    {
        const __m128i t = _mm_add_epi16(_mm_mullo_epi16(cover, opacity), _mm_set1_epi16(128));
        const __m128i a = _mm_mulhi_epu16(t, _mm_set1_epi16(257));
        return Blend(dst,a);
    }

    __forceinline __m256i Blend(__m256i dst, __m128i a) const
    {
        // Each word now holds the bytes (255-a, a).
        const __m128i ones = _mm_set1_epi16(255);
        const __m256i weights = _mm256_broadcastsi128_si256(_mm_add_epi16(_mm_mullo_epi16(a, ones), ones));
        const __m256i lo = _mm256_shuffle_epi8(weights, _mm256_setr_epi8(
            0,1,0,1,0,1,0,1,2,3,2,3,2,3,2,3,8,9,8,9,8,9,8,9,10,11,10,11,10,11,10,11));
        const __m256i hi = _mm256_shuffle_epi8(weights, _mm256_setr_epi8(
            4,5,4,5,4,5,4,5,6,7,6,7,6,7,6,7,12,13,12,13,12,13,12,13,14,15,14,15,14,15,14,15));
        const __m256i d = _mm256_xor_si256(dst, _mm256_set1_epi8(-128));
        const __m256i p = _mm256_maddubs_epi16(lo, _mm256_unpacklo_epi8(d,rgb));
        const __m256i q = _mm256_maddubs_epi16(hi, _mm256_unpackhi_epi8(d,rgb));
        const __m256i sign = _mm256_set1_epi16(-32768), factor = _mm256_set1_epi16(257);
        return _mm256_packus_epi16(_mm256_mulhi_epu16(_mm256_xor_si256(p,sign),factor),
                                   _mm256_mulhi_epu16(_mm256_xor_si256(q,sign),factor));
    }
};

// One row of interleaved coverage. This is also used for karaoke
// slices and clipped rows, neither of which guarantees tail padding.
template<bool Opaque, bool Body>
inline int SolidRow(unsigned char* dest, const unsigned char* src, int count, unsigned color)
{
    const StampInk ink(color);
    const __m256i ff = _mm256_set1_epi16(255);
    const __m256i rgb = _mm256_set1_epi32(color&0xffffff);
    int x = 0;
    for(; x+16<=count; x+=16)
    {
        const __m256i v = _mm256_loadu_si256((const __m256i*)(src+2*x));
        const __m256i inside = _mm256_and_si256(v,ff);
        const __m256i k = Body ? inside : _mm256_subs_epu16(_mm256_srli_epi16(v,8),inside);
        if(_mm256_testz_si256(k,k)) continue;
        __m256i* const dst = (__m256i*)(dest+4*x);
        if(Opaque && _mm256_testc_si256(k,ff))
        {
            _mm256_storeu_si256(dst,rgb);
            _mm256_storeu_si256(dst+1,rgb);
            continue;
        }
        __m256i weights = k;
        if(!Opaque)
        {
            const __m256i t = _mm256_add_epi16(_mm256_mullo_epi16(k,_mm256_set1_epi16((short)(color>>24))),_mm256_set1_epi16(128));
            weights = _mm256_mulhi_epu16(t,_mm256_set1_epi16(257));
        }
        const __m256i left = ink.Blend(_mm256_loadu_si256(dst), _mm256_castsi256_si128(weights));
        const __m256i right = ink.Blend(_mm256_loadu_si256(dst+1), _mm256_extracti128_si256(weights,1));
        _mm256_storeu_si256(dst,left);
        _mm256_storeu_si256(dst+1,right);
    }
    return x;
}

inline int SolidPixels(unsigned char* dest, const unsigned char* src, int count, unsigned color, bool body)
{
    if(!(color>>24)) return count;
    if((color>>24) == 255)
        return body ? SolidRow<true,true>(dest,src,count,color) : SolidRow<true,false>(dest,src,count,color);
    return body ? SolidRow<false,true>(dest,src,count,color) : SolidRow<false,false>(dest,src,count,color);
}

// Each trimmed image has 32 readable bytes of padding. Destination rows
// may end exactly at the last pixel. Blend the outline and then the body,
// preserving the rounding after each layer and touching the target once.
inline void StampPixels(unsigned char* dest, int pitch, const unsigned char* src, int stride,
                        int w, int h, unsigned color, unsigned outline, bool full)
{
    const StampInk fill(color), border(outline);
    const __m256i lanes = _mm256_setr_epi32(0,1,2,3,4,5,6,7);
    const __m256i tail = _mm256_cmpgt_epi32(_mm256_set1_epi32(w&7),lanes);
    for(int y = 0; y < h; ++y)
    {
        int* dst = (int*)(dest + (ptrdiff_t)y*pitch);
        const unsigned char* row = src + (ptrdiff_t)y*stride;
        for(int x = 0; x < w; x += 8)
        {
            const __m128i v = _mm_loadu_si128((const __m128i*)(row + 2*x));
            if(_mm_testz_si128(v,v)) continue;
            const bool all = x + 8 <= w;
            __m256i d = all ? _mm256_loadu_si256((const __m256i*)(dst+x)) : _mm256_maskload_epi32(dst+x,tail);
            const __m128i in = _mm_and_si128(v,_mm_set1_epi16(255));
            if(outline >> 24)
            {
                const __m128i out = _mm_srli_epi16(v,8);
                d = border.Over(d, full ? out : _mm_subs_epu16(out,in));
            }
            if(color >> 24) d = fill.Over(d,in);
            if(all) _mm256_storeu_si256((__m256i*)(dst+x),d);
            else _mm256_maskstore_epi32(dst+x,tail,d);
        }
    }
}
}
