#pragma once

#include <cmath>
#include <wasm_simd128.h>

namespace vsfm {
// Short, axis-aligned motion. For two shutter steps whose integral shifts
// are -1 or 0, each source row spans at most nine destination columns.
// Use the same eight lanes, origin, order of additions and rounding as
// MotionRow_AVX2. Reject before the first write on a different lane layout.
inline bool TwoStepExposure(unsigned char* pixels, int w, int h, int plane,
                            int left, int top, int right, int bottom, const float m[2][6],
                            double cx, double cy, const double* times)
{
    const int width = right-left, height = bottom-top;
    if(width <= 0 || width > 7 || height <= 0 || height > 12 || top < 1 || bottom >= h ||
       m[0][2] || m[0][4] || m[1][2] || m[1][4]) return false;
    const auto zero = wasm_i32x4_splat(0), one = wasm_f32x4_splat(1.f);
    const auto mask = wasm_v128_and(wasm_i16x8_splat(255),
        wasm_i16x8_lt(wasm_i16x8_make(0,1,2,3,4,5,6,7),wasm_i16x8_splat(width)));
    v128_t rows[12], values[12][2];
    int lo = -1;
    for(int y = 0; y < height; ++y)
    {
        auto v = wasm_v128_load(pixels + 2*((top+y)*w+left));
        rows[y] = wasm_v128_and(plane ? wasm_u16x8_shr(v,8) : v,mask);
        const int ink = wasm_i16x8_bitmask(wasm_i16x8_ne(rows[y],zero));
        if(!ink) continue;
        const int x = left+__builtin_ctz(ink);
        if(lo >= 0 && x != lo) return false;
        lo = x;
    }
    if(lo < 0) return true;
    if(lo < 1 || lo+8 > w) return false;
    const auto shift = wasm_i8x16_add(wasm_i8x16_make(0,1,2,3,4,5,6,7,8,9,10,11,12,13,14,15),
                                      wasm_i8x16_splat(2*(lo-left)));
    const auto half = wasm_f32x4_splat(.5f);
    for(int y = 0; y < height; ++y)
    {
        const auto v = wasm_i8x16_swizzle(rows[y],shift);
        values[y][0] = wasm_f32x4_mul(half,wasm_f32x4_convert_i32x4(wasm_u32x4_extend_low_u16x8(v)));
        values[y][1] = wasm_f32x4_mul(half,wasm_f32x4_convert_i32x4(wasm_u32x4_extend_high_u16x8(v)));
    }
    float sum[14][9] = {};
    for(int j = 0; j < 2; ++j)
    {
        const double t = std::fabs(times[j]);
        const float* f = m[times[j] < 0 ? 0 : 1];
        const double slope = t*f[1];
        const auto dx = wasm_f32x4_splat(float(slope));
        const auto start = wasm_f32x4_splat(float(t*(f[0]+f[1]*cx)+slope*lo));
        const auto a = wasm_f32x4_add(start,wasm_f32x4_mul(dx,wasm_f32x4_make(0,1,2,3)));
        const auto b = wasm_f32x4_add(start,wasm_f32x4_mul(dx,wasm_f32x4_make(4,5,6,7)));
        const float base = std::floor(wasm_f32x4_extract_lane(a,0));
        // The slope is monotone. Check the unused lanes too, because they
        // can force the ordinary kernel into its one-pixel fallback.
        if((base != -1 && base != 0) || std::floor(wasm_f32x4_extract_lane(b,3)) != base) return false;
        const auto f0 = wasm_f32x4_sub(a,wasm_f32x4_splat(base)), f1 = wasm_f32x4_sub(b,wasm_f32x4_splat(base));
        const auto l0 = wasm_f32x4_sub(one,f0), l1 = wasm_f32x4_sub(one,f1);
        for(int y = 0; y < height; ++y)
        {
            const float g = float(t*(f[3]+f[5]*(top+y+cy)));
            const float fg = std::floor(g);
            if(fg != -1 && fg != 0) return false;
            const auto fy = wasm_f32x4_splat(g-fg);
            const auto u = wasm_f32x4_mul(values[y][0],f0), v = wasm_f32x4_mul(values[y][1],f1);
            const auto x0 = wasm_f32x4_mul(values[y][0],l0), x1 = wasm_f32x4_mul(values[y][1],l1);
            const auto r0 = wasm_i32x4_shuffle(v,u,3,4,5,6), r1 = wasm_i32x4_shuffle(u,v,3,4,5,6);
            for(int k = 0; k < 2; ++k)
            {
                auto* dst = sum[y+1+int(fg)+k]+1+int(base);
                const auto weight = k ? fy : wasm_f32x4_sub(one,fy);
                const auto p = wasm_f32x4_add(wasm_f32x4_mul(x0,weight),wasm_f32x4_mul(r0,weight));
                const auto q = wasm_f32x4_add(wasm_f32x4_mul(x1,weight),wasm_f32x4_mul(r1,weight));
                wasm_v128_store(dst,wasm_f32x4_add(wasm_v128_load(dst),p));
                wasm_v128_store(dst+4,wasm_f32x4_add(wasm_v128_load(dst+4),q));
            }
        }
    }
    const auto ff = wasm_i16x8_splat(255);
    const auto write = plane ? wasm_i16x8_shl(ff,8) : ff;
    for(int y = 0; y < height+2; ++y)
    {
        auto* dst = pixels+2*((top+y-1)*w+lo-1);
        auto rounded = [&](int i) {
            return wasm_i32x4_trunc_sat_f32x4(wasm_f32x4_add(wasm_v128_load(sum[y]+i),half));
        };
        const auto v = wasm_i16x8_min(ff,wasm_i16x8_narrow_i32x4(rounded(0),rounded(4)));
        wasm_v128_store(dst,wasm_v128_bitselect(plane ? wasm_i16x8_shl(v,8) : v,wasm_v128_load(dst),write));
        const int last = int(sum[y][8]+.5f);
        dst[16+plane] = (unsigned char)(last > 255 ? 255 : last);
    }
    return true;
}
}
