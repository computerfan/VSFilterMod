#include "FramePixels.h"
#include <immintrin.h>
#include <cstddef>

namespace vmod {
namespace {
template<int shift>
__m256i channel(__m256i pixels, __m256i scale, __m256i bias)
{
    const auto mask = _mm256_set1_epi32(255);
    auto value = _mm256_and_si256(_mm256_srli_epi32(pixels,shift),mask);
    value = _mm256_add_epi32(_mm256_mullo_epi32(value,scale),bias);
    return _mm256_slli_epi32(_mm256_min_epu32(mask,_mm256_srli_epi32(value,16)),shift);
}

__m256i unpremultiply(__m256i v)
{
    const auto alpha = _mm256_srli_epi32(v,24);
    // The common cases are a clear or opaque run, or a mixture of the two.
    const auto partial = _mm256_andnot_si256(_mm256_cmpeq_epi32(alpha,_mm256_set1_epi32(255)),alpha);
    if(_mm256_testz_si256(partial,partial)) return v;
    const auto scale = _mm256_i32gather_epi32((const int*)straightChannel.scale,alpha,4);
    const auto bias = _mm256_set1_epi32(32768);
    return _mm256_or_si256(_mm256_slli_epi32(alpha,24),_mm256_or_si256(channel<16>(v,scale,bias),
           _mm256_or_si256(channel<8>(v,scale,bias),channel<0>(v,scale,bias))));
}
}

bool opaqueAVX2(const unsigned char* src, std::size_t count)
{
    const auto alpha = _mm256_set1_epi32(int(0xff000000u));
    auto a = alpha, b = alpha;
    size_t i=0;
    for(; i+16<=count; i+=16)
    {
        a = _mm256_and_si256(a,_mm256_loadu_si256((const __m256i*)(src+4*i)));
        b = _mm256_and_si256(b,_mm256_loadu_si256((const __m256i*)(src+4*i+32)));
    }
    const bool opaque = _mm256_testc_si256(_mm256_and_si256(a,b),alpha)!=0;
    _mm256_zeroupper();
    if(!opaque) return false;
    for(; i<count; ++i) if(src[4*i+3]!=255) return false;
    return true;
}

void convertAVX2(unsigned char* dst, int outPitch, const unsigned char* src, int inPitch,
                 int w, int h, bool rgba, bool video, bool straight, bool csri)
{
    const auto reorder = _mm256_broadcastsi128_si256(rgba ?
        _mm_setr_epi8(2,1,0,3,6,5,4,7,10,9,8,11,14,13,12,15) :
        _mm_setr_epi8(0,1,2,3,4,5,6,7,8,9,10,11,12,13,14,15));
    const auto invert = _mm256_set1_epi32(!csri && !video ? int(0xff000000u) : 0);
    const auto opaque = _mm256_set1_epi32(!csri && video ? int(0xff000000u) : 0);
    const bool divide = !csri && !video && straight;
    const auto tail = _mm256_cmpgt_epi32(_mm256_set1_epi32(w%8),_mm256_setr_epi32(0,1,2,3,4,5,6,7));
    for(int y=0; y<h; ++y)
    {
        const unsigned char* in = src + size_t(y)*inPitch;
        unsigned char* out = dst + size_t(y)*outPitch;
        const auto convert = [&](const __m256i v) {
            auto pixel = _mm256_shuffle_epi8(_mm256_or_si256(_mm256_xor_si256(v,invert),opaque),reorder);
            return divide ? unpremultiply(pixel) : pixel;
        };
        int x=0;
        for(; x+8<=w; x+=8)
        {
            const auto pixels = _mm256_loadu_si256((const __m256i*)(in+x*4));
            _mm256_storeu_si256((__m256i*)(out+x*4),convert(pixels));
        }
        if(x<w)
        {
            const auto pixels = _mm256_maskload_epi32((const int*)(in+4*x),tail);
            _mm256_maskstore_epi32((int*)(out+4*x),tail,convert(pixels));
        }
    }
    _mm256_zeroupper();
}
}
