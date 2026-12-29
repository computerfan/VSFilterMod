#pragma once

// The operations of made tags (MadeTags.cpp) on runs of pixels: each is written once, over V4 (SSE2) or V8 (AVX2), and
// gives the same bits with both. There is no fused multiply-add for that reason.
//
// No operation gives a value that is no number out of ones that are: a division by 0, the root and logarithm of a negative
// number and the like give 0. Where a picture is read, a place is brought into it by comparisons that also bring one that
// is no number into it.

#ifdef VMOD_SIMDE
#include "../libass-vmod/platform/Simd.h"
#else
#include <emmintrin.h>
#include <immintrin.h>
#endif

namespace vsfm
{
namespace made
{
struct V4
{
    typedef __m128 F;
    typedef __m128i I;
    enum { N = 4 };
    static __forceinline F load(const float* p) { return _mm_load_ps(p); }
    static __forceinline void store(float* p, const F& v) { _mm_store_ps(p, v); }
    static __forceinline F loadu(const float* p) { return _mm_loadu_ps(p); }
    static __forceinline F set(float v) { return _mm_set1_ps(v); }
    static __forceinline I seti(int v) { return _mm_set1_epi32(v); }
    static __forceinline F add(const F& a, const F& b) { return _mm_add_ps(a, b); }
    static __forceinline F sub(const F& a, const F& b) { return _mm_sub_ps(a, b); }
    static __forceinline F mul(const F& a, const F& b) { return _mm_mul_ps(a, b); }
    static __forceinline F div(const F& a, const F& b) { return _mm_div_ps(a, b); }
    static __forceinline F min(const F& a, const F& b) { return _mm_min_ps(a, b); }
    static __forceinline F max(const F& a, const F& b) { return _mm_max_ps(a, b); }
    static __forceinline F sqrt(const F& a) { return _mm_sqrt_ps(a); }
    static __forceinline F and_(const F& a, const F& b) { return _mm_and_ps(a, b); }
    static __forceinline F or_(const F& a, const F& b) { return _mm_or_ps(a, b); }
    static __forceinline F xor_(const F& a, const F& b) { return _mm_xor_ps(a, b); }
    static __forceinline F andnot(const F& a, const F& b) { return _mm_andnot_ps(a, b); } // not a, and b
    static __forceinline F lt(const F& a, const F& b) { return _mm_cmplt_ps(a, b); }
    static __forceinline F le(const F& a, const F& b) { return _mm_cmple_ps(a, b); }
    static __forceinline F eq(const F& a, const F& b) { return _mm_cmpeq_ps(a, b); }
    static __forceinline F neq(const F& a, const F& b) { return _mm_cmpneq_ps(a, b); }
    static __forceinline I toint(const F& a) { return _mm_cvttps_epi32(a); }
    static __forceinline F tofloat(const I& a) { return _mm_cvtepi32_ps(a); }
    static __forceinline F asf(const I& a) { return _mm_castsi128_ps(a); }
    static __forceinline I asi(const F& a) { return _mm_castps_si128(a); }
    static __forceinline I addi(const I& a, const I& b) { return _mm_add_epi32(a, b); }
    static __forceinline I subi(const I& a, const I& b) { return _mm_sub_epi32(a, b); }
    static __forceinline I andi(const I& a, const I& b) { return _mm_and_si128(a, b); }
    static __forceinline I ori(const I& a, const I& b) { return _mm_or_si128(a, b); }
    static __forceinline I xori(const I& a, const I& b) { return _mm_xor_si128(a, b); }
    static __forceinline I eqi(const I& a, const I& b) { return _mm_cmpeq_epi32(a, b); }
    static __forceinline I lti(const I& a, const I& b) { return _mm_cmplt_epi32(a, b); }
    template<int n> static __forceinline I shl(const I& a) { return _mm_slli_epi32(a, n); }
    template<int n> static __forceinline I shr(const I& a) { return _mm_srli_epi32(a, n); }
    static __forceinline I muli(const I& a, const I& b)
    {
#if defined(__wasm_simd128__)
        return wasm_i32x4_mul(a, b);
#else
        const __m128i e = _mm_mul_epu32(a, b), o = _mm_mul_epu32(_mm_srli_si128(a, 4), _mm_srli_si128(b, 4));
        return _mm_unpacklo_epi32(_mm_shuffle_epi32(e, 0x08), _mm_shuffle_epi32(o, 0x08));
#endif
    }
    static __forceinline F floor(const F& x)
    {
#if defined(__wasm_simd128__)
        return wasm_f32x4_floor(x);
#else
        const F one = _mm_set1_ps(1), t = _mm_cvtepi32_ps(_mm_cvttps_epi32(x));
        const F f = _mm_sub_ps(t, _mm_and_ps(_mm_cmplt_ps(x, t), one));
        // from 2^23 on every number is whole
        const F big = _mm_cmple_ps(_mm_set1_ps(8388608.0f), _mm_andnot_ps(_mm_set1_ps(-0.0f), x));
        return _mm_or_ps(_mm_and_ps(big, x), _mm_andnot_ps(big, f));
#endif
    }
    static __forceinline F gather(const float* p, const I& i)
    {
        __declspec(align(16)) int k[4];
        _mm_store_si128((__m128i*)k, i);
        return _mm_setr_ps(p[k[0]], p[k[1]], p[k[2]], p[k[3]]);
    }
    static __forceinline I gather(const int* p, const I& i)
    {
        __declspec(align(16)) int k[4];
        _mm_store_si128((__m128i*)k, i);
        return _mm_setr_epi32(p[k[0]], p[k[1]], p[k[2]], p[k[3]]);
    }
    static __forceinline F ramp() { return _mm_setr_ps(0, 1, 2, 3); }
    static __forceinline void end() {}
};

struct V8
{
    typedef __m256 F;
    typedef __m256i I;
    enum { N = 8 };
    static __forceinline F load(const float* p) { return _mm256_load_ps(p); }
    static __forceinline void store(float* p, const F& v) { _mm256_store_ps(p, v); }
    static __forceinline F loadu(const float* p) { return _mm256_loadu_ps(p); }
    static __forceinline F set(float v) { return _mm256_set1_ps(v); }
    static __forceinline I seti(int v) { return _mm256_set1_epi32(v); }
    static __forceinline F add(const F& a, const F& b) { return _mm256_add_ps(a, b); }
    static __forceinline F sub(const F& a, const F& b) { return _mm256_sub_ps(a, b); }
    static __forceinline F mul(const F& a, const F& b) { return _mm256_mul_ps(a, b); }
    static __forceinline F div(const F& a, const F& b) { return _mm256_div_ps(a, b); }
    static __forceinline F min(const F& a, const F& b) { return _mm256_min_ps(a, b); }
    static __forceinline F max(const F& a, const F& b) { return _mm256_max_ps(a, b); }
    static __forceinline F sqrt(const F& a) { return _mm256_sqrt_ps(a); }
    static __forceinline F and_(const F& a, const F& b) { return _mm256_and_ps(a, b); }
    static __forceinline F or_(const F& a, const F& b) { return _mm256_or_ps(a, b); }
    static __forceinline F xor_(const F& a, const F& b) { return _mm256_xor_ps(a, b); }
    static __forceinline F andnot(const F& a, const F& b) { return _mm256_andnot_ps(a, b); }
    static __forceinline F lt(const F& a, const F& b) { return _mm256_cmp_ps(a, b, _CMP_LT_OS); }
    static __forceinline F le(const F& a, const F& b) { return _mm256_cmp_ps(a, b, _CMP_LE_OS); }
    static __forceinline F eq(const F& a, const F& b) { return _mm256_cmp_ps(a, b, _CMP_EQ_OQ); }
    static __forceinline F neq(const F& a, const F& b) { return _mm256_cmp_ps(a, b, _CMP_NEQ_UQ); }
    static __forceinline I toint(const F& a) { return _mm256_cvttps_epi32(a); }
    static __forceinline F tofloat(const I& a) { return _mm256_cvtepi32_ps(a); }
    static __forceinline F asf(const I& a) { return _mm256_castsi256_ps(a); }
    static __forceinline I asi(const F& a) { return _mm256_castps_si256(a); }
    static __forceinline I addi(const I& a, const I& b) { return _mm256_add_epi32(a, b); }
    static __forceinline I subi(const I& a, const I& b) { return _mm256_sub_epi32(a, b); }
    static __forceinline I andi(const I& a, const I& b) { return _mm256_and_si256(a, b); }
    static __forceinline I ori(const I& a, const I& b) { return _mm256_or_si256(a, b); }
    static __forceinline I xori(const I& a, const I& b) { return _mm256_xor_si256(a, b); }
    static __forceinline I eqi(const I& a, const I& b) { return _mm256_cmpeq_epi32(a, b); }
    static __forceinline I lti(const I& a, const I& b) { return _mm256_cmpgt_epi32(b, a); }
    template<int n> static __forceinline I shl(const I& a) { return _mm256_slli_epi32(a, n); }
    template<int n> static __forceinline I shr(const I& a) { return _mm256_srli_epi32(a, n); }
    static __forceinline I muli(const I& a, const I& b) { return _mm256_mullo_epi32(a, b); }
    static __forceinline F floor(const F& x) { return _mm256_floor_ps(x); }
    static __forceinline F gather(const float* p, const I& i) { return _mm256_i32gather_ps(p, i, 4); }
    static __forceinline I gather(const int* p, const I& i) { return _mm256_i32gather_epi32(p, i, 4); }
    static __forceinline F ramp() { return _mm256_setr_ps(0, 1, 2, 3, 4, 5, 6, 7); }
    static __forceinline void end() { _mm256_zeroupper(); }
};

// ---- functions
template<class V> __forceinline typename V::F Pick(const typename V::F& m, const typename V::F& a, const typename V::F& b)
{
    return V::or_(V::and_(m, a), V::andnot(m, b));
}
template<class V> __forceinline typename V::F Truth(const typename V::F& m) { return V::and_(m, V::set(1)); }
template<class V> __forceinline typename V::F Abs(const typename V::F& a) { return V::andnot(V::set(-0.0f), a); }

// a / b, 0 where b is 0
template<class V> __forceinline typename V::F Quotient(const typename V::F& a, const typename V::F& b)
{
    const typename V::F z = V::eq(b, V::set(0));
    return V::andnot(z, V::div(a, V::or_(b, V::and_(z, V::set(1)))));
}

// The polynomials of exp, log, sine, cosine and arc tangent are those of the Cephes library (Stephen L. Moshier)
template<class V> __forceinline typename V::F Exp(const typename V::F& v)
{
    typedef typename V::F F;
    const F least = V::set(-87.0f), none = V::lt(v, least);
    F x = V::max(V::min(v, V::set(69.0f)), least);
    const F e = V::floor(V::add(V::mul(x, V::set(1.44269504088896341f)), V::set(0.5f)));
    x = V::sub(x, V::mul(e, V::set(0.693359375f)));
    x = V::sub(x, V::mul(e, V::set(-2.12194440e-4f)));
    F y = V::set(1.9875691500e-4f);
    y = V::add(V::mul(y, x), V::set(1.3981999507e-3f));
    y = V::add(V::mul(y, x), V::set(8.3334519073e-3f));
    y = V::add(V::mul(y, x), V::set(4.1665795894e-2f));
    y = V::add(V::mul(y, x), V::set(1.6666665459e-1f));
    y = V::add(V::mul(y, x), V::set(5.0000001201e-1f));
    y = V::add(V::add(V::mul(y, V::mul(x, x)), x), V::set(1));
    const F p = V::asf(V::template shl<23>(V::addi(V::toint(e), V::seti(127))));
    return V::andnot(none, V::mul(y, p));
}

// 0 where v <= 0
template<class V> __forceinline typename V::F Log(const typename V::F& v)
{
    typedef typename V::F F;
    typedef typename V::I I;
    const F good = V::lt(V::set(0), v), one = V::set(1);
    const I b = V::asi(Pick<V>(good, v, one));
    F e = V::tofloat(V::subi(V::template shr<23>(b), V::seti(126)));
    F x = V::asf(V::ori(V::andi(b, V::seti(0x007fffff)), V::seti(0x3f000000))); // 0.5 to 1
    const F low = V::lt(x, V::set(0.707106781186547524f));
    e = V::sub(e, V::and_(low, one));
    x = V::sub(V::add(x, V::and_(low, x)), one);
    const F z = V::mul(x, x);
    F y = V::set(7.0376836292e-2f);
    y = V::add(V::mul(y, x), V::set(-1.1514610310e-1f));
    y = V::add(V::mul(y, x), V::set(1.1676998740e-1f));
    y = V::add(V::mul(y, x), V::set(-1.2420140846e-1f));
    y = V::add(V::mul(y, x), V::set(1.4249322787e-1f));
    y = V::add(V::mul(y, x), V::set(-1.6668057665e-1f));
    y = V::add(V::mul(y, x), V::set(2.0000714765e-1f));
    y = V::add(V::mul(y, x), V::set(-2.4999993993e-1f));
    y = V::add(V::mul(y, x), V::set(3.3333331174e-1f));
    y = V::mul(V::mul(y, x), z);
    y = V::add(y, V::mul(e, V::set(-2.12194440e-4f)));
    y = V::sub(y, V::mul(z, V::set(0.5f)));
    x = V::add(V::add(x, y), V::mul(e, V::set(0.693359375f)));
    return V::and_(good, x);
}

// degrees; turn 0: the sine, 1: the cosine
template<class V, int turn> __forceinline typename V::F Sine(const typename V::F& v)
{
    typedef typename V::F F;
    typedef typename V::I I;
    F r = V::div(v, V::set(360));
    r = V::mul(V::sub(r, V::floor(r)), V::set(4)); // quarter turns, 0 to 4
    const F j = V::floor(V::add(r, V::set(0.5f)));
    const F x = V::mul(V::sub(r, j), V::set(1.57079632679489662f)), z = V::mul(x, x);
    const I q = V::addi(V::toint(j), V::seti(turn));
    F s = V::set(-1.9515295891e-4f);
    s = V::add(V::mul(s, z), V::set(8.3321608736e-3f));
    s = V::add(V::mul(s, z), V::set(-1.6666654611e-1f));
    s = V::add(V::mul(V::mul(s, z), x), x);
    F c = V::set(2.443315711809948e-5f);
    c = V::add(V::mul(c, z), V::set(-1.388731625493765e-3f));
    c = V::add(V::mul(c, z), V::set(4.166664568298827e-2f));
    c = V::add(V::sub(V::mul(V::mul(c, z), z), V::mul(z, V::set(0.5f))), V::set(1));
    const F odd = V::asf(V::eqi(V::andi(q, V::seti(1)), V::seti(1)));
    const F sign = V::asf(V::template shl<30>(V::andi(q, V::seti(2))));
    return V::xor_(Pick<V>(odd, c, s), sign);
}

// degrees; 0 where both are 0
template<class V> __forceinline typename V::F Atan2(const typename V::F& y, const typename V::F& x)
{
    typedef typename V::F F;
    const F ay = Abs<V>(y), ax = Abs<V>(x), one = V::set(1);
    F a = Quotient<V>(V::min(ax, ay), V::max(ax, ay));
    const F big = V::lt(V::set(0.4142135623730950f), a);
    a = Pick<V>(big, V::div(V::sub(a, one), V::add(a, one)), a);
    const F z = V::mul(a, a);
    F p = V::set(8.05374449538e-2f);
    p = V::add(V::mul(p, z), V::set(-1.38776856032e-1f));
    p = V::add(V::mul(p, z), V::set(1.99777106478e-1f));
    p = V::add(V::mul(p, z), V::set(-3.33329491539e-1f));
    p = V::add(V::mul(V::mul(p, z), a), a);
    p = V::add(p, V::and_(big, V::set(0.785398163397448309f)));
    p = Pick<V>(V::lt(ax, ay), V::sub(V::set(1.57079632679489662f), p), p);
    p = Pick<V>(V::lt(x, V::set(0)), V::sub(V::set(3.14159265358979324f), p), p);
    p = V::mul(p, V::set(57.2957795130823209f));
    return V::xor_(p, V::and_(V::lt(y, V::set(0)), V::set(-0.0f)));
}

// a negative number to a whole power is what it is at school, to any other 0; so is 0 to a power below 0. Anything to
// the power of 0 is 1
template<class V> __forceinline typename V::F Power(const typename V::F& a, const typename V::F& b)
{
    typedef typename V::F F;
    const F zero = V::set(0), one = V::set(1), half = V::set(0.5f);
    const F m = Exp<V>(V::mul(b, Log<V>(Abs<V>(a))));
    const F whole = V::eq(V::floor(b), b), hb = V::mul(b, half), odd = V::and_(whole, V::neq(V::floor(hb), hb));
    F r = Pick<V>(V::lt(a, zero), V::and_(whole, V::xor_(m, V::and_(odd, V::set(-0.0f)))), m);
    r = V::andnot(V::eq(a, zero), r);
    return Pick<V>(V::eq(b, zero), one, r);
}

// ---- Ken Perlin's improved noise of 2002
extern __declspec(align(32)) int g_perm[512];
template<class V> __forceinline typename V::F Grad(const typename V::I& hash, const typename V::F& x, const typename V::F& y,
                                                  const typename V::F& z)
{
    typedef typename V::F F;
    typedef typename V::I I;
    const I h = V::andi(hash, V::seti(15));
    const F u = Pick<V>(V::asf(V::lti(h, V::seti(8))), x, y);
    const F xz = Pick<V>(V::asf(V::eqi(V::andi(h, V::seti(13)), V::seti(12))), x, z); // 12 and 14
    const F v = Pick<V>(V::asf(V::lti(h, V::seti(4))), y, xz);
    return V::add(V::xor_(u, V::asf(V::template shl<31>(h))),
                  V::xor_(v, V::asf(V::template shl<30>(V::andi(h, V::seti(2))))));
}
template<class V> __forceinline typename V::F Fade(const typename V::F& t)
{
    const typename V::F p = V::add(V::mul(t, V::sub(V::mul(t, V::set(6)), V::set(15))), V::set(10));
    return V::mul(V::mul(V::mul(t, t), t), p);
}
template<class V> __forceinline typename V::F Lerp(const typename V::F& t, const typename V::F& a, const typename V::F& b)
{
    return V::add(a, V::mul(t, V::sub(b, a)));
}
// a whole number of the lattice, 0 to 255
template<class V> __forceinline typename V::I Cell(const typename V::F& f)
{
    // out of the reach of a 32-bit whole number the last bits are 0 in any case
    const typename V::F r = V::sub(f, V::mul(V::floor(V::mul(f, V::set(1.0f / 256))), V::set(256)));
    return V::andi(V::toint(r), V::seti(255));
}
template<class V> __forceinline typename V::F Perlin(typename V::F x, typename V::F y, typename V::F z)
{
    typedef typename V::F F;
    typedef typename V::I I;
    const F fx = V::floor(x), fy = V::floor(y), fz = V::floor(z), one = V::set(1);
    const I X = Cell<V>(fx), Y = Cell<V>(fy), Z = Cell<V>(fz), i1 = V::seti(1);
    x = V::sub(x, fx);
    y = V::sub(y, fy);
    z = V::sub(z, fz);
    const F u = Fade<V>(x), v = Fade<V>(y), w = Fade<V>(z), x1 = V::sub(x, one), y1 = V::sub(y, one), z1 = V::sub(z, one);
    const I A = V::addi(V::gather(g_perm, X), Y), B = V::addi(V::gather(g_perm, V::addi(X, i1)), Y);
    const I AA = V::addi(V::gather(g_perm, A), Z), AB = V::addi(V::gather(g_perm, V::addi(A, i1)), Z);
    const I BA = V::addi(V::gather(g_perm, B), Z), BB = V::addi(V::gather(g_perm, V::addi(B, i1)), Z);
    const F l0 = Lerp<V>(v, Lerp<V>(u, Grad<V>(V::gather(g_perm, AA), x, y, z), Grad<V>(V::gather(g_perm, BA), x1, y, z)),
                         Lerp<V>(u, Grad<V>(V::gather(g_perm, AB), x, y1, z), Grad<V>(V::gather(g_perm, BB), x1, y1, z)));
    const F l1 = Lerp<V>(v, Lerp<V>(u, Grad<V>(V::gather(g_perm, V::addi(AA, i1)), x, y, z1),
                                    Grad<V>(V::gather(g_perm, V::addi(BA, i1)), x1, y, z1)),
                         Lerp<V>(u, Grad<V>(V::gather(g_perm, V::addi(AB, i1)), x, y1, z1),
                                 Grad<V>(V::gather(g_perm, V::addi(BB, i1)), x1, y1, z1)));
    return Lerp<V>(w, l0, l1);
}

// ---- operations
#define MADE_OP2(name, expr) \
    struct name { template<class V> static __forceinline typename V::F f(const typename V::F& a, const typename V::F& b) \
        { return expr; } };
MADE_OP2(FAdd, (V::add(a, b)))
MADE_OP2(FSub, (V::sub(a, b)))
MADE_OP2(FMul, (V::mul(a, b)))
MADE_OP2(FDiv, (Quotient<V>(a, b)))
MADE_OP2(FMin, (V::min(a, b)))
MADE_OP2(FMax, (V::max(a, b)))
MADE_OP2(FLt, (Truth<V>(V::lt(a, b))))
MADE_OP2(FLe, (Truth<V>(V::le(a, b))))
MADE_OP2(FEq, (Truth<V>(V::eq(a, b))))
MADE_OP2(FNe, (Truth<V>(V::neq(a, b))))
MADE_OP2(FAnd, (Truth<V>(V::and_(V::neq(a, V::set(0)), V::neq(b, V::set(0))))))
MADE_OP2(FOr, (Truth<V>(V::or_(V::neq(a, V::set(0)), V::neq(b, V::set(0))))))
MADE_OP2(FPow, (Power<V>(a, b)))
MADE_OP2(FAtan2, (Atan2<V>(a, b)))
#undef MADE_OP2

#define MADE_OP1(name, expr) \
    struct name { template<class V> static __forceinline typename V::F f(const typename V::F& a) { return expr; } };
MADE_OP1(FNeg, (V::xor_(a, V::set(-0.0f))))
MADE_OP1(FNot, (Truth<V>(V::eq(a, V::set(0)))))
MADE_OP1(FAbs, (Abs<V>(a)))
MADE_OP1(FSign, (V::sub(Truth<V>(V::lt(V::set(0), a)), Truth<V>(V::lt(a, V::set(0))))))
MADE_OP1(FFloor, (V::floor(a)))
MADE_OP1(FSqrt, (V::sqrt(V::max(a, V::set(0)))))
MADE_OP1(FExp, (Exp<V>(a)))
MADE_OP1(FLog, (Log<V>(a)))
MADE_OP1(FSin, (Sine<V, 0>(a)))
MADE_OP1(FCos, (Sine<V, 1>(a)))
MADE_OP1(FLimit, (V::max(V::min(a, V::set(1e30f)), V::set(-1e30f))))
MADE_OP1(FCopy, (a))
#undef MADE_OP1

// KA, KB: whether that value differs from pixel to pixel
template<class V, class OP, bool KA, bool KB> void Kernel2(const Ins& i, float* m, const Picture*, int n)
{
    typedef typename V::F F;
    float* const d = m + (size_t)i.d * 8;
    const float* const a = m + (size_t)i.a * 8;
    const float* const b = m + (size_t)i.b * 8;
    const F sa = V::load(a), sb = V::load(b);
    for(int k = 0; k < n; k += V::N)
        V::store(d + k, OP::template f<V>(KA ? V::load(a + k) : sa, KB ? V::load(b + k) : sb));
}
template<class V, class OP> void Kernel1(const Ins& i, float* m, const Picture*, int n)
{
    float* const d = m + (size_t)i.d * 8;
    const float* const a = m + (size_t)i.a * 8;
    for(int k = 0; k < n; k += V::N) V::store(d + k, OP::template f<V>(V::load(a + k)));
}
// one number for the whole run
template<class V> void KernelSpread(const Ins& i, float* m, const Picture*, int n)
{
    float* const d = m + (size_t)i.d * 8;
    const typename V::F v = V::load(m + (size_t)i.a * 8);
    for(int k = 0; k < n; k += V::N) V::store(d + k, v);
}
template<class V> void KernelPick(const Ins& i, float* m, const Picture*, int n)
{
    float* const d = m + (size_t)i.d * 8;
    const float* const a = m + (size_t)i.a * 8;
    const float* const b = m + (size_t)i.b * 8;
    const float* const c = m + (size_t)i.c * 8;
    for(int k = 0; k < n; k += V::N)
        V::store(d + k, Pick<V>(V::neq(V::load(a + k), V::set(0)), V::load(b + k), V::load(c + k)));
}
// aux: the octaves
template<class V> void KernelNoise(const Ins& i, float* m, const Picture*, int n)
{
    typedef typename V::F F;
    float* const d = m + (size_t)i.d * 8;
    const float* const a = m + (size_t)i.a * 8;
    const float* const b = m + (size_t)i.b * 8;
    const float* const c = m + (size_t)i.c * 8;
    const F most = V::set(1e30f), least = V::set(-1e30f);
    for(int k = 0; k < n; k += V::N)
    {
        F x = V::load(a + k), y = V::load(b + k), z = V::load(c + k), sum = V::set(0);
        float amp = 1, norm = 0;
        for(int o = 0; o < i.aux; o++)
        {
            if(o)
            {
                x = V::max(V::min(V::add(V::mul(x, V::set(2.03f)), V::set(17.1f)), most), least);
                y = V::max(V::min(V::add(V::mul(y, V::set(2.03f)), V::set(3.7f)), most), least);
                z = V::max(V::min(V::add(V::mul(z, V::set(1.6f)), V::set(5.3f)), most), least);
            }
            sum = V::add(sum, V::mul(V::set(amp), Perlin<V>(x, y, z)));
            norm += amp;
            amp *= 0.5f;
        }
        V::store(d + k, V::div(sum, V::set(norm)));
    }
}
// rounded down, as a whole number of 32 bits (what is beyond them is dropped)
template<class V> __forceinline typename V::I Whole(const typename V::F& v)
{
    typedef typename V::F F;
    const F f = V::floor(v);
    const F r = V::sub(f, V::mul(V::floor(V::div(f, V::set(4294967296.0f))), V::set(4294967296.0f)));
    const F hi = V::floor(V::mul(r, V::set(1.0f / 65536)));
    const typename V::I far_ = V::addi(V::template shl<16>(V::toint(hi)), V::toint(V::sub(r, V::mul(hi, V::set(65536)))));
    // the way above is exact from 2^31 on, where a float is a multiple of 256; below it the number itself is at hand
    return V::asi(Pick<V>(V::lt(Abs<V>(f), V::set(2147483648.0f)), V::asf(V::toint(f)), V::asf(far_)));
}
template<class V> void KernelRand(const Ins& i, float* m, const Picture*, int n)
{
    typedef typename V::I I;
    float* const d = m + (size_t)i.d * 8;
    const float* const a = m + (size_t)i.a * 8;
    const float* const b = m + (size_t)i.b * 8;
    const float* const c = m + (size_t)i.c * 8;
    for(int k = 0; k < n; k += V::N)
    {
        I h = V::addi(V::addi(V::muli(Whole<V>(V::load(a + k)), V::seti((int)0x9E3779B1)),
                              V::muli(Whole<V>(V::load(b + k)), V::seti((int)0x85EBCA77))),
                      V::muli(Whole<V>(V::load(c + k)), V::seti((int)0xC2B2AE3D)));
        h = V::muli(V::xori(h, V::template shr<15>(h)), V::seti(0x2C1B3C6D));
        h = V::muli(V::xori(h, V::template shr<12>(h)), V::seti(0x297A2D39));
        h = V::xori(h, V::template shr<15>(h));
        V::store(d + k, V::mul(V::tofloat(V::template shr<8>(h)), V::set(1.0f / 16777216)));
    }
}
// a reading along a row of the picture, from pixel to pixel: the same two weights all along. A place that lies within a
// 1024th of a pixel's middle is taken as the middle
template<class V> bool ReadAlong(const Picture& p, const float* a, const float* b, float* const out[4], int n)
{
    typedef typename V::F F;
    const float step = (a[7] - a[0]) * p.sx * (1.0f / 7), u = (a[0] - p.x0) * p.sx, v = (b[0] - p.y0) * p.sy;
    if(!(step > 0.998f && step < 1.002f) || !(u > -1e6f && u < 1e6f) || !(v > -1e6f && v < 1e6f)) return false;
    const float near_ = 1.0f / 1024;
    int c = (int)(u + near_ + 1048576) - 1048576, r = (int)(v + near_ + 1048576) - 1048576;
    float fu = u - c, fv = v - r;
#if defined(__EMSCRIPTEN__) && defined(VMOD_ACCEL)
    c -= p.originX;
    r -= p.originY;
#endif
    if(fu < near_) fu = 0;
    if(fv < near_) fv = 0;
    const int r0 = r < p.loY ? p.loY : r > p.hiY ? p.hiY : r, r1 = r + 1 < p.loY ? p.loY : r + 1 > p.hiY ? p.hiY : r + 1;
    // Whole vectors, plus the right neighbour only if it contributes.
    const int count = (n + V::N - 1) / V::N * V::N;
    const bool inside = c >= p.loX && c + count - (fu == 0 ? 1 : 0) <= p.hiX;
    const F wu = V::set(fu), wv = V::set(fv);
    for(int q = 0; q < 4; q++)
    {
        if(!out[q]) continue;
        const float* const f = p.plane[q] ? p.plane[q] : p.plane[0];
        const float* s = f + r0 * p.pitch;
        const float* t = f + r1 * p.pitch;
        // At a grid edge most of an aligned read is still contiguous.
        // Copy that run once, and clamp only the two tails.
        if(!inside && fu == 0 && fv == 0)
        {
            int k = 0;
            for(; k < count && c+k < p.loX; k++) out[q][k] = s[p.loX];
            const int end = c+count-1 <= p.hiX ? count : p.hiX-c+1;
            if(k < end)
            {
                memcpy(out[q]+k, s+(c+k), (end-k)*sizeof(float));
                k = end;
            }
            for(; k < count; k++) out[q][k] = s[p.hiX];
            continue;
        }
        float held[2][kRun + 8];
        if(inside)
        {
            s += c;
            t += c;
        }
        else
        {
            // as far as whole vectors read, so that no lane is left unset
            for(int k = 0; k <= count; k++)
            {
                const int x = c + k < p.loX ? p.loX : c + k > p.hiX ? p.hiX : c + k;
                held[0][k] = f[r0 * p.pitch + x];
                held[1][k] = f[r1 * p.pitch + x];
            }
            s = held[0];
            t = held[1];
        }
        if(fu == 0 && fv == 0) for(int k = 0; k < n; k += V::N) V::store(out[q] + k, V::loadu(s + k));
        else if(fv == 0) for(int k = 0; k < n; k += V::N) V::store(out[q] + k, Lerp<V>(wu, V::loadu(s + k), V::loadu(s + k + 1)));
        else if(fu == 0) for(int k = 0; k < n; k += V::N) V::store(out[q] + k, Lerp<V>(wv, V::loadu(s + k), V::loadu(t + k)));
        else
            for(int k = 0; k < n; k += V::N)
                V::store(out[q] + k, Lerp<V>(wv, Lerp<V>(wu, V::loadu(s + k), V::loadu(s + k + 1)),
                                             Lerp<V>(wu, V::loadu(t + k), V::loadu(t + k + 1))));
    }
    return true;
}
// aux: the picture; d to d3: its channels, those that are wanted; imm: 1 where x goes along with the pixels and y stays
template<class V> void KernelRead(const Ins& i, float* m, const Picture* pics, int n)
{
    typedef typename V::F F;
    typedef typename V::I I;
    const Picture& p = pics[i.aux];
    const float* const a = m + (size_t)i.a * 8;
    const float* const b = m + (size_t)i.b * 8;
    float* out[4];
    const int to[4] = { i.d, i.d1, i.d2, i.d3 };
    for(int q = 0; q < 4; q++) out[q] = to[q] < 0 ? NULL : m + (size_t)to[q] * 8;
    if(!p.frame && !p.plane[0]) // not there: nothing
    {
        for(int q = 0; q < 4; q++)
            for(int k = 0; out[q] && k < n; k++) out[q][k] = 0;
        return;
    }
    if(i.imm == 1 && !p.frame && ReadAlong<V>(p, a, b, out, n)) return;
    const F x0 = V::set(p.x0), y0 = V::set(p.y0), sx = V::set(p.sx), sy = V::set(p.sy), one = V::set(1);
    int ox = 0, oy = 0;
#if defined(__EMSCRIPTEN__) && defined(VMOD_ACCEL)
    ox = p.originX;
    oy = p.originY;
#endif
    const F lx = V::set((float)(p.loX + ox)), hx = V::set((float)(p.hiX + ox));
    const F ly = V::set((float)(p.loY + oy)), hy = V::set((float)(p.hiY + oy));
    const I pitch = V::seti((int)p.pitch), byte = V::seti(255);
    const F unit = V::set(1.0f / 255);
    for(int k = 0; k < n; k += V::N)
    {
        const F u = V::mul(V::sub(V::load(a + k), x0), sx), v = V::mul(V::sub(V::load(b + k), y0), sy);
        // max and min give their second value where the first is no number: a place is inside in any case
        const F fu = V::min(V::max(V::floor(u), lx), hx), fv = V::min(V::max(V::floor(v), ly), hy);
        const F gu = V::min(V::max(V::add(V::floor(u), one), lx), hx), gv = V::min(V::max(V::add(V::floor(v), one), ly), hy);
        const F wu = V::min(V::max(V::sub(u, V::floor(u)), V::set(0)), one);
        const F wv = V::min(V::max(V::sub(v, V::floor(v)), V::set(0)), one);
        const I i0 = V::subi(V::toint(fu), V::seti(ox)), i1 = V::subi(V::toint(gu), V::seti(ox));
        const I r0 = V::muli(V::subi(V::toint(fv), V::seti(oy)), pitch);
        const I r1 = V::muli(V::subi(V::toint(gv), V::seti(oy)), pitch);
        const I i00 = V::addi(r0, i0), i01 = V::addi(r0, i1), i10 = V::addi(r1, i0), i11 = V::addi(r1, i1);
        if(p.frame)
        {
            const int* const f = (const int*)p.frame;
            const I c00 = V::gather(f, i00), c01 = V::gather(f, i01), c10 = V::gather(f, i10), c11 = V::gather(f, i11);
#define MADE_CHANNEL(q, sh) \
            if(out[q]) \
            { \
                const F t = Lerp<V>(wu, V::tofloat(V::andi(V::template shr<sh>(c00), byte)), \
                                    V::tofloat(V::andi(V::template shr<sh>(c01), byte))); \
                const F s = Lerp<V>(wu, V::tofloat(V::andi(V::template shr<sh>(c10), byte)), \
                                    V::tofloat(V::andi(V::template shr<sh>(c11), byte))); \
                V::store(out[q] + k, V::mul(Lerp<V>(wv, t, s), unit)); \
            }
            MADE_CHANNEL(0, 16)
            MADE_CHANNEL(1, 8)
            MADE_CHANNEL(2, 0)
#undef MADE_CHANNEL
            if(out[3]) V::store(out[3] + k, one);
        }
        else
            for(int q = 0; q < 4; q++)
            {
                if(!out[q]) continue;
                const float* const f = p.plane[q] ? p.plane[q] : p.plane[0];
                const F t = Lerp<V>(wu, V::gather(f, i00), V::gather(f, i01));
                const F s = Lerp<V>(wu, V::gather(f, i10), V::gather(f, i11));
                V::store(out[q] + k, Lerp<V>(wv, t, s));
            }
    }
}
}
}
