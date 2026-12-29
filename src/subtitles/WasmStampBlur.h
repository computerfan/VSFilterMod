#pragma once

#include <algorithm>
#include <wasm_simd128.h>

namespace vsfm {
// Both Gaussian passes produce nonnegative coverage below 32768.
// Between 2^23 and 2^24 consecutive floats are one unit apart. Adding
// 2^23 therefore rounds the already scaled value to nearest even and
// leaves that integer in the low bits of the significand. Read only
// those bits, packing eight results without saturating conversions.
inline v128_t ScaleBlur8(v128_t lo, v128_t hi, v128_t scale)
{
    auto rounded = [&](v128_t v) {
        const auto product = wasm_f32x4_mul(wasm_f32x4_convert_i32x4(v),scale);
        return wasm_f32x4_add(product,wasm_f32x4_splat(8388608.0f));
    };
    return wasm_i16x8_shuffle(rounded(lo),rounded(hi),0,2,4,6,8,10,12,14);
}

// Full-size overlays have 32 spare samples per row. Reuse the two
// addresses and the weight of each tap across four SIMD vectors.
// Small stamps have less padding and use a separate loop.
template<bool Sub, class Pair>
inline void WasmBlurSums(const Pair* rows, const int* weights, int n, bool add,
                         int* acc, int x0, int x1)
{
    for(int x=x0; x<x1; x+=32)
    {
        v128_t lo[4]{}, hi[4]{};
        for(int j=0; j<n; j+=2)
        {
            const auto w = wasm_i32x4_splat(weights[j/2]);
#pragma clang loop unroll(full)
            for(int i=0; i<4; ++i)
            {
                auto combine = [&](const Pair& pair) {
                    const auto a = wasm_v128_load(pair.a+x+8*i);
                    const auto b = wasm_v128_load(pair.b+x+8*i);
                    return Sub ? wasm_i16x8_sub(a,b) : wasm_i16x8_add(a,b);
                };
                const auto p = combine(rows[j]), q = combine(rows[j+1]);
                const auto l = wasm_i16x8_shuffle(p,q,0,8,1,9,2,10,3,11);
                const auto h = wasm_i16x8_shuffle(p,q,4,12,5,13,6,14,7,15);
                lo[i] = wasm_i32x4_add(lo[i],wasm_i32x4_dot_i16x8(l,w));
                hi[i] = wasm_i32x4_add(hi[i],wasm_i32x4_dot_i16x8(h,w));
            }
        }
#pragma clang loop unroll(full)
        for(int i=0; i<4; ++i)
        {
            int* p = acc+x+i*8;
            if(add)
            {
                lo[i] = wasm_i32x4_add(lo[i],wasm_v128_load(p));
                hi[i] = wasm_i32x4_add(hi[i],wasm_v128_load(p+4));
            }
            wasm_v128_store(p,lo[i]);
            wasm_v128_store(p+4,hi[i]);
        }
    }
}

// Prefix sums modulo 65536. Only their differences matter. A box
// reaching up to 63 pixels on either side contains at most 127*255,
// which fits in the positive range of a signed 16-bit dot product.
// The input is interleaved, with nonzero samples confined to [a,b).
inline void WasmBlurPrefix(const unsigned char* row, int plane, int a, int b,
                           short* sums, int first, int end)
{
    std::fill(sums+first,sums+a+1,short(0));
    const auto zero = wasm_i32x4_splat(0);
    auto carry = zero;
    int x = a;
    for(; x+8<=b; x+=8)
    {
        const auto packed = wasm_v128_load(row+2*x);
        auto v = plane ? wasm_u16x8_shr(packed,8) : wasm_v128_and(packed,wasm_i16x8_splat(255));
        v = wasm_i16x8_add(v,wasm_i16x8_shuffle(zero,v,7,8,9,10,11,12,13,14));
        v = wasm_i16x8_add(v,wasm_i16x8_shuffle(zero,v,6,7,8,9,10,11,12,13));
        v = wasm_i16x8_add(v,wasm_i16x8_shuffle(zero,v,4,5,6,7,8,9,10,11));
        v = wasm_i16x8_add(v,carry);
        wasm_v128_store(sums+x+1,v);
        carry = wasm_i16x8_shuffle(v,v,7,7,7,7,7,7,7,7);
    }
    int total = wasm_i16x8_extract_lane(carry,7);
    for(; x<b; ++x) sums[x+1] = short(total+=row[2*x+plane]);
    std::fill(sums+b+1,sums+end,short(total));
}

// A private stamp has two interleaved planes and 32 readable/writable
// spare bytes at the end. Work eight columns at a time. Keep the same
// paired integer taps and round-to-even at both boundaries as BlurPlane.
template<bool Long>
inline bool WasmStampBlur(unsigned char* data, int plane, int w, int h, const int* k,
                          int r, int divisor, int unit, int left, int right, int top, int bottom)
{
    const int lo = (std::max)(0,left-r), end = (std::min)(w,right+r);
    const int n = (end-lo+7)/8;
    if(n < 1 || n > 4 || h > 48) return false;
    const v128_t zero = wasm_i32x4_splat(0), low = wasm_i16x8_splat(255);
    auto pair = [&](int i) {
        unsigned a = i <= r ? k[i] : 0, b = i < r ? k[i+1] : 0;
        return wasm_i32x4_splat((a & 65535) | (b << 16));
    };
    const auto k01 = pair(0), k23 = pair(2), k45 = Long ? pair(4) : zero;
    const auto first = wasm_f32x4_splat(float(unit)/divisor);
    const auto last = wasm_f32x4_splat(1.f/(float(unit)*divisor));
    auto sum = [&](v128_t a, v128_t b, v128_t c, v128_t d, v128_t e, v128_t f, v128_t scale) {
        v128_t l = wasm_i32x4_add(
            wasm_i32x4_dot_i16x8(wasm_i16x8_shuffle(a,b,0,8,1,9,2,10,3,11),k01),
            wasm_i32x4_dot_i16x8(wasm_i16x8_shuffle(c,d,0,8,1,9,2,10,3,11),k23));
        v128_t u = wasm_i32x4_add(
            wasm_i32x4_dot_i16x8(wasm_i16x8_shuffle(a,b,4,12,5,13,6,14,7,15),k01),
            wasm_i32x4_dot_i16x8(wasm_i16x8_shuffle(c,d,4,12,5,13,6,14,7,15),k23));
        if(Long)
        {
            l = wasm_i32x4_add(l,wasm_i32x4_dot_i16x8(wasm_i16x8_shuffle(e,f,0,8,1,9,2,10,3,11),k45));
            u = wasm_i32x4_add(u,wasm_i32x4_dot_i16x8(wasm_i16x8_shuffle(e,f,4,12,5,13,6,14,7,15),k45));
        }
        return ScaleBlur8(l,u,scale);
    };
    const int pad = Long ? 10 : 6;
    v128_t rows[4][48+2*pad];
    const auto tail = wasm_i16x8_lt(wasm_i16x8_make(0,1,2,3,4,5,6,7),wasm_i16x8_splat(end-lo-(n-1)*8));
    // Read the sharp image completely before writing any of the passes.
    for(int y = top; y < bottom; ++y)
    {
        v128_t in[6];
        in[0] = in[n+1] = zero;
        const unsigned char* p = data + 2*(y*w+lo);
        for(int j = 0; j < n; ++j)
        {
            const auto v = wasm_v128_load(p+16*j);
            in[j+1] = plane ? wasm_u16x8_shr(v,8) : wasm_v128_and(v,low);
        }
        in[n] = wasm_v128_and(in[n],tail);
        for(int j = 0; j < n; ++j)
        {
            const auto a = in[j+1], l = in[j], u = in[j+2];
            const auto b = wasm_i16x8_add(wasm_i16x8_shuffle(l,a,7,8,9,10,11,12,13,14),
                                          wasm_i16x8_shuffle(a,u,1,2,3,4,5,6,7,8));
            const auto c = wasm_i16x8_add(wasm_i16x8_shuffle(l,a,6,7,8,9,10,11,12,13),
                                          wasm_i16x8_shuffle(a,u,2,3,4,5,6,7,8,9));
            const auto d = wasm_i16x8_add(wasm_i16x8_shuffle(l,a,5,6,7,8,9,10,11,12),
                                          wasm_i16x8_shuffle(a,u,3,4,5,6,7,8,9,10));
            const auto e = Long ? wasm_i16x8_add(wasm_i16x8_shuffle(l,a,4,5,6,7,8,9,10,11),
                                                 wasm_i16x8_shuffle(a,u,4,5,6,7,8,9,10,11)) : zero;
            const auto f = Long ? wasm_i16x8_add(wasm_i16x8_shuffle(l,a,3,4,5,6,7,8,9,10),
                                                 wasm_i16x8_shuffle(a,u,5,6,7,8,9,10,11,12)) : zero;
            rows[j][y+pad] = sum(a,b,c,d,e,f,first);
        }
    }
    const auto mask = plane ? wasm_i16x8_shl(low,8) : low;
    for(int j = 0; j < n; ++j)
    {
        auto* mid = rows[j]+pad;
        for(int y = 0; y < pad; ++y) mid[top-1-y] = mid[bottom+y] = zero;
        const auto write = j == n-1 ? wasm_v128_and(mask,tail) : mask;
        for(int y = (std::max)(0,top-r); y < (std::min)(h,bottom+r); ++y)
        {
            auto add = [&](int i) { return wasm_i16x8_add(mid[y-i],mid[y+i]); };
            const auto v = wasm_i16x8_min(low,sum(mid[y],add(1),add(2),add(3),
                                               Long ? add(4) : zero,Long ? add(5) : zero,last));
            unsigned char* p = data + 2*(y*w+lo+8*j);
            const auto out = plane ? wasm_i16x8_shl(v,8) : v;
            wasm_v128_store(p,wasm_v128_bitselect(out,wasm_v128_load(p),write));
        }
    }
    return true;
}
}
