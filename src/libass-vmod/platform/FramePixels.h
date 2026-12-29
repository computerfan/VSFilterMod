#pragma once
#include <cstddef>
#include <cstdint>
#ifdef __wasm_simd128__
#include <wasm_simd128.h>
#endif

// Evaluate round(255*c/a) with a single lookup and a common half-unit
// bias. For even a, round the scale up to keep ties rounding up. The
// excess for c <= a is below c/65536 <= 255/65536 < 1/a. Odd a has no
// ties, but can get within 1/(2*a) of one. Round its scale to nearest
// to halve the error bound too. Larger c saturates either way and even
// 255*255*65536 + 32768 fits in uint32_t. Keep c for zero alpha.
namespace vmod {
struct StraightChannel
{
    uint32_t scale[256]{};
    constexpr StraightChannel(bool inverse=false)
    {
        scale[inverse ? 255 : 0] = 65536;
        for(uint32_t a = 1; a < 256; ++a)
        {
            scale[inverse ? 255-a : a] = (255u*65536 + (a&1 ? a/2 : a-1))/a;
        }
    }
};
inline constexpr StraightChannel straightChannel;

#ifdef __wasm_simd128__
// Use the same fixed-point coefficients as the scalar conversion. Alpha
// zero and 255 are identity entries, including within a mixed group.
inline v128_t StraightPixels(v128_t v, const uint32_t* src)
{
    static constexpr StraightChannel inverse(true);
    const auto* table = inverse.scale;
    const auto* p = reinterpret_cast<const unsigned char*>(src);
    const v128_t scale = wasm_i32x4_make(table[p[3]],table[p[7]],table[p[11]],table[p[15]]);
    const v128_t bias = wasm_i32x4_splat(32768);
    const v128_t mask = wasm_i32x4_splat(255);
    auto component = [&](int shift) {
        const auto c = wasm_v128_and(wasm_u32x4_shr(v,shift),mask);
        const auto t = wasm_i32x4_add(wasm_i32x4_mul(c,scale),bias);
        return wasm_i32x4_shl(wasm_u32x4_min(mask,wasm_u32x4_shr(t,16)),shift);
    };
    return wasm_v128_or(wasm_v128_and(v,wasm_i32x4_splat(0xff000000u)),
                        wasm_v128_or(component(16),wasm_v128_or(component(8),component(0))));
}
#endif

#ifdef VMOD_FRAME_AVX2
// Only for tightly packed pixels. Call after HasAVX2().
bool opaqueAVX2(const unsigned char* src, std::size_t count);

// Call only after HasAVX2(). Both row strides are in bytes. The destination
// may start before the source when packing a region on a single thread.
void convertAVX2(unsigned char* dst, int outPitch, const unsigned char* src, int inPitch,
                 int w, int h, bool rgba, bool video, bool straight, bool csri);
#endif
}
