/*
 *	Copyright (C) 2003-2006 Gabest
 *	http://www.gabest.org
 *
 *  This Program is free software; you can redistribute it and/or modify
 *  it under the terms of the GNU General Public License as published by
 *  the Free Software Foundation; either version 2, or (at your option)
 *  any later version.
 *
 *  This Program is distributed in the hope that it will be useful,
 *  but WITHOUT ANY WARRANTY; without even the implied warranty of
 *  MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the
 *  GNU General Public License for more details.
 *
 *  You should have received a copy of the GNU General Public License
 *  along with GNU Make; see the file COPYING.  If not, write to
 *  the Free Software Foundation, 675 Mass Ave, Cambridge, MA 02139, USA.
 *  http://www.gnu.org/copyleft/gpl.html
 *
 */

// Row primitives shared by the ordinary motion blur and the small
// AVX2 stamp kernel. The latter is a separate translation unit in the
// Windows SDK so its SSE and AVX instructions can all use VEX encoding.
// \shutter: the first pixel of an overlay row at or after x that is covered in a plane (pixels two bytes apart, the
// plane's byte first or second), w if none; and the end of the last covered one before e, x if none
static int FirstCovered(const byte* row, int plane, int x, int w)
{
    const __m128i m = _mm_set1_epi16(plane ? (short)0xff00 : 0x00ff), z = _mm_setzero_si128();
    for(; x + 8 <= w; x += 8)
    {
        const int eq = _mm_movemask_epi8(_mm_cmpeq_epi16(_mm_and_si128(_mm_loadu_si128((const __m128i*)(row + 2 * x)), m), z));
        if(eq != 0xffff)
        {
            unsigned long b;
            _BitScanForward(&b, (unsigned long)(~eq & 0xffff));
            return x + (int)b / 2;
        }
    }
    for(; x < w; x++) if(row[2 * x + plane]) return x;
    return w;
}

static int EndCovered(const byte* row, int plane, int x, int e)
{
    const __m128i m = _mm_set1_epi16(plane ? (short)0xff00 : 0x00ff), z = _mm_setzero_si128();
    for(; e - 8 >= x; e -= 8)
    {
        const int eq = _mm_movemask_epi8(_mm_cmpeq_epi16(_mm_and_si128(_mm_loadu_si128((const __m128i*)(row + 2 * (e - 8))), m), z));
        if(eq != 0xffff)
        {
            unsigned long b;
            _BitScanReverse(&b, (unsigned long)(~eq & 0xffff));
            return e - 8 + (int)b / 2 + 1;
        }
    }
    for(; e > x; e--) if(row[2 * (e - 1) + plane]) return e;
    return x;
}

// a row of coverage, 0 to 255, as a finer plane has it
static void FineRow(const float* v, unsigned short* fine, int n)
{
    for(int x = 0; x < n; x++) fine[x] = (unsigned short)min(vsfm::kFineCovered, (int)(v[x] * vsfm::kFineUnit + 0.5f));
}

// \shutter, with AVX2: a band of sums (rows d0..d1, columns from xb0, cwp a row; the columns are wide enough for
// every step that lands in the band within the overlay, those that land anywhere else are let go)
struct MotionBand
{
    float* acc;
    int cwp, xb0, d0, d1;
    float* row(int y) const { return y >= d0 && y < d1 ? acc + (size_t)(y - d0) * cwp - xb0 : nullptr; }
    bool col(int x) const { return x >= xb0 && x - xb0 < cwp; }
};

// n of a row's pixels, eight at most, as floats; false where they are all 0
static inline bool Eight(const byte* p, int n, __m256& v)
{
    unsigned __int64 bytes;
    memcpy(&bytes, p, 8);
    if(n < 8) bytes &= (1ull << (8 * n)) - 1;
    v = _mm256_cvtepi32_ps(_mm256_cvtepu8_epi32(_mm_loadl_epi64((const __m128i*)&bytes)));
    return bytes != 0;
}

static inline bool Eight(const float* p, int n, __m256& v)
{
    v = _mm256_loadu_ps(p);
    if(n < 8) v = _mm256_and_ps(v, _mm256_castsi256_ps(_mm256_cmpgt_epi32(_mm256_set1_epi32(n), _mm256_setr_epi32(0, 1, 2, 3, 4, 5, 6, 7))));
    return _mm256_movemask_ps(_mm256_cmp_ps(v, _mm256_setzero_ps(), _CMP_NEQ_UQ)) != 0;
}

// What row sy of a plane's copy (covered from sx0 to sx1) puts into a band at one step, where the pixel at sx goes by
// Ex0 + Ex1 * sx across and Ey0 + Ey1 * sx down. Eight pixels are taken at once: their moves differ by little, so
// mostly they go to eight pixels in a row (and the row below), and each pixel's share for the pixel right of it is
// added to that one's own share before the eight sums are read and written, once a step. When the eight do not go to
// eight in a row they are taken one by one. (The sums are added up in another order than one pixel after another, so
// they can differ in their last bits.)
#ifdef VMOD_EXTERNAL_STAMP
// The Windows SDK builds both row types in StampAVX2.cpp. Keep the
// runtime dispatch in Rasterizer.cpp at the baseline instruction set.
template<class T>
void MotionRow_AVX2(const MotionBand&, const T*, int, int, int, double, double, double, double, float);
#else
template<class T>
void MotionRow_AVX2(const MotionBand& b, const T* row, int sx0, int sx1, int sy,
                    double Ex0, double Ex1, double Ey0, double Ey1, float wk)
{
    const __m256 iota = _mm256_setr_ps(0, 1, 2, 3, 4, 5, 6, 7);
    const __m256i rot = _mm256_setr_epi32(7, 0, 1, 2, 3, 4, 5, 6);
    const __m256 one = _mm256_set1_ps(1.0f), zero = _mm256_setzero_ps(), wkv = _mm256_set1_ps(wk);
    const __m256 ex = _mm256_mul_ps(_mm256_set1_ps((float)Ex1), iota), ey = _mm256_mul_ps(_mm256_set1_ps((float)Ey1), iota);
    // the share of the last eight's last pixel for the pixel right of it (lane 0), in the row they went to and the
    // row below, and that pixel
    int pendX = INT_MIN, pendY = 0;
    __m256 pend0 = zero, pend1 = zero;
    auto flush = [&]()
    {
        if(pendX == INT_MIN) return;
        if(float* a = b.row(pendY)) a[pendX] += _mm256_cvtss_f32(pend0);
        if(float* a = b.row(pendY + 1)) a[pendX] += _mm256_cvtss_f32(pend1);
        pendX = INT_MIN;
    };
    for(int sx = sx0; sx < sx1; sx += 8)
    {
        const int n = sx1 - sx;
        __m256 v;
        if(!Eight(row + sx, n, v)) continue;
        const __m256 e = _mm256_add_ps(_mm256_set1_ps((float)(Ex0 + Ex1 * sx)), ex);
        const __m256 g = _mm256_add_ps(_mm256_set1_ps((float)(Ey0 + Ey1 * sx)), ey);
        const __m256 fe = _mm256_floor_ps(e), fg = _mm256_floor_ps(g);
        v = _mm256_mul_ps(v, wkv);
        const __m256 fx = _mm256_sub_ps(e, fe), fy = _mm256_sub_ps(g, fg);
        // the steps as whole pixels, held within +-2^24 (and a NaN at the low end) so that they stay ints when added
        // to sx and sy: one held there lands far outside every band and is let go
        const __m256 hi = _mm256_set1_ps(16777216.0f), lo = _mm256_set1_ps(-16777216.0f);
        const __m256 ie = _mm256_min_ps(_mm256_max_ps(fe, lo), hi), ig = _mm256_min_ps(_mm256_max_ps(fg, lo), hi);
        const int x0 = sx + (int)_mm256_cvtss_f32(ie), y0 = sy + (int)_mm256_cvtss_f32(ig);
        const __m256 same = _mm256_and_ps(_mm256_cmp_ps(fe, _mm256_broadcastss_ps(_mm256_castps256_ps128(fe)), _CMP_EQ_OQ),
                                          _mm256_cmp_ps(fg, _mm256_broadcastss_ps(_mm256_castps256_ps128(fg)), _CMP_EQ_OQ));
        // eight in a row are written at once only where all nine columns they touch (x0..x0 + 8) are in the band
        if(_mm256_movemask_ps(same) != 0xff || !b.col(x0) || !b.col(x0 + 8))
        {
            flush();
            alignas(32) float va[8], fea[8], fga[8], fxa[8], fya[8];
            _mm256_store_ps(va, v);
            _mm256_store_ps(fea, ie);
            _mm256_store_ps(fga, ig);
            _mm256_store_ps(fxa, fx);
            _mm256_store_ps(fya, fy);
            for(int k = 0; k < 8 && k < n; k++)
            {
                if(va[k] == 0) continue;
                const int xk = sx + k + (int)fea[k], yk = sy + (int)fga[k];
                const float vv = va[k], fxk = fxa[k], fyk = fya[k];
                const bool l = b.col(xk), r = b.col(xk + 1);
                if(float* a = b.row(yk))
                {
                    if(l) a[xk] += vv * (1 - fxk) * (1 - fyk);
                    if(r) a[xk + 1] += vv * fxk * (1 - fyk);
                }
                if(float* a = b.row(yk + 1))
                {
                    if(l) a[xk] += vv * (1 - fxk) * fyk;
                    if(r) a[xk + 1] += vv * fxk * fyk;
                }
            }
            continue;
        }
        float* const a0 = b.row(y0);
        float* const a1 = b.row(y0 + 1);
        if(!a0 && !a1) continue;
        const bool cont = pendX == x0 && pendY == y0;
        if(!cont) flush();
        const __m256 vl = _mm256_mul_ps(v, _mm256_sub_ps(one, fx)), vr = _mm256_mul_ps(v, fx);
        if(a0)
        {
            const __m256 oy = _mm256_sub_ps(one, fy);
            const __m256 r = _mm256_permutevar8x32_ps(_mm256_mul_ps(vr, oy), rot);
            const __m256 t = _mm256_add_ps(_mm256_mul_ps(vl, oy), _mm256_blend_ps(r, cont ? pend0 : zero, 1));
            _mm256_storeu_ps(a0 + x0, _mm256_add_ps(_mm256_loadu_ps(a0 + x0), t));
            pend0 = r;
        }
        else pend0 = zero;
        if(a1)
        {
            const __m256 r = _mm256_permutevar8x32_ps(_mm256_mul_ps(vr, fy), rot);
            const __m256 t = _mm256_add_ps(_mm256_mul_ps(vl, fy), _mm256_blend_ps(r, cont ? pend1 : zero, 1));
            _mm256_storeu_ps(a1 + x0, _mm256_add_ps(_mm256_loadu_ps(a1 + x0), t));
            pend1 = r;
        }
        else pend1 = zero;
        pendX = x0 + 8;
        pendY = y0;
    }
    flush();
}
#endif

// \shutter: a band's sums into its rows of a plane (columns x0..x1), rounded, 255 at most; with AVX2 eight at once
static void MotionWrite(const MotionBand& b, byte* overlay, unsigned short* fine, int w, int plane, int x0, int x1, bool avx2)
{
    const __m128i keep = _mm_set1_epi16(plane ? (short)0x00ff : (short)0xff00), top = _mm_set1_epi16(255);
    for(int y = b.d0; y < b.d1; y++)
    {
        const float* a = b.row(y);
        byte* o = overlay + 2 * (size_t)y * w;
        int x = x0;
        // On narrow stamps the last vector often covers just a few
        // new pixels. Rewriting the overlap is exact because the sums
        // are immutable and the other plane is preserved.
        while(avx2 && x + 8 <= x1)
        {
            const __m256i iv = _mm256_cvttps_epi32(_mm256_add_ps(_mm256_loadu_ps(a + x), _mm256_set1_ps(0.5f)));
            __m128i p = _mm_min_epu16(_mm_packus_epi32(_mm256_castsi256_si128(iv), _mm256_extracti128_si256(iv, 1)), top);
            if(plane) p = _mm_slli_epi16(p, 8);
            __m128i* q = (__m128i*)(o + 2 * x);
            _mm_storeu_si128(q, _mm_or_si128(_mm_and_si128(_mm_loadu_si128(q), keep), p));
            x += 8;
            if(x < x1 && x+8 > x1) x = x1-8;
        }
        for(; x < x1; x++)
        {
            const int v = (int)(a[x] + 0.5f);
            o[2 * x + plane] = (byte)(v > 255 ? 255 : v);
        }
        if(fine) FineRow(a + x0, fine + (size_t)y * w + x0, x1 - x0);
    }
}

// \shutter: the steps in which what a card shows is spread along its way: how many, when each is (frames from the
// frame's time), how far a pixel goes at most, up or down (R) and left or right (RX), and how far down or up it goes at
// each step at the least and the most
struct Rasterizer::MotionSteps
{
    int K, R, RX;
    double taus[64], dyLo[64], dyHi[64];
};

// One AVX2 band, with known sharp bounds and no fine coverage. Keep
// the full overlay coordinates: both the exposure schedule and the first
// lane of each row depend on them. Only the source scan and storage shrink.
// The padding of a 4K drawing with a small Gaussian often takes a
// ten-pixel sharp stamp just beyond 32. Keep its short exposure on
// the same AVX2 path without allocating and scanning a full overlay.
static const int kStampSide = 48;
#ifndef VMOD_EXTERNAL_STAMP
#if defined(_M_X64) || defined(__wasm_simd128__)
#if defined(_MSC_VER) && !defined(__clang__)
#pragma float_control(precise, on, push)
#endif
// An axis-aligned affine map has the same horizontal weights on every
// row that starts at the same column. Reserve one zero lane so the
// right-hand contribution of the last pixel stays inside the vector.
// Decline before writing the overlay if the ordinary kernel would take
// a different accumulation order on any of the eight lanes.
static bool ShortRows(const MotionBand& b, const RECT& ink, const int* first, const int* last,
                      int lo, int hi, const byte* src, int w, const float m[2][6],
                      double cx, double cy, const double* times, int count, float weight)
{
    if(hi-lo >= 8 || ink.bottom-ink.top > 12 || m[0][2] || m[0][4] || m[1][2] || m[1][4]) return false;
    __m256 pixels[12];
    for(int y = ink.top; y < ink.bottom; ++y)
    {
        if(first[y] == last[y]) continue;
        if(first[y] != lo) return false;
        __m256 v;
        Eight(src+y*w+lo, last[y]-lo, v);
        pixels[y-ink.top] = _mm256_mul_ps(v, _mm256_set1_ps(weight));
    }
    const __m256 one = _mm256_set1_ps(1.f);
    for(int j = 0; j < count; ++j)
    {
        const double t = fabs(times[j]);
        const float* f = m[times[j] < 0 ? 0 : 1];
        const double x = t*(f[0]+f[1]*cx), slope = t*f[1];
        const __m256 dx = _mm256_mul_ps(_mm256_set1_ps((float)slope), _mm256_setr_ps(0,1,2,3,4,5,6,7));
        const __m256 e = _mm256_add_ps(_mm256_set1_ps((float)(x+slope*lo)), dx);
        const __m256 fe = _mm256_floor_ps(e);
        const float base = _mm256_cvtss_f32(fe);
        if(!(fabs(base) <= kStampSide) ||
           _mm256_movemask_ps(_mm256_cmp_ps(fe, _mm256_set1_ps(base), _CMP_EQ_OQ)) != 255) return false;
        const int x0 = lo + (int)base;
        if(!b.col(x0) || !b.col(x0+8)) return false;
        const __m256 fx = _mm256_sub_ps(e, fe);
        for(int y = ink.top; y < ink.bottom; ++y)
        {
            if(first[y] == last[y]) continue;
            const float g = (float)(t*(f[3]+f[5]*(y+cy)));
            const float fg = floorf(g);
            if(!(fabs(fg) <= kStampSide)) return false;
            float* row = b.row(y+(int)fg);
            if(!row || y+(int)fg+1 >= b.d1) return false;
            const __m256 fy = _mm256_set1_ps(g-fg);
            const __m256 v = pixels[y-ink.top];
            const __m256 l = _mm256_mul_ps(v, _mm256_sub_ps(one,fx));
            const __m256 r = _mm256_permutevar8x32_ps(_mm256_mul_ps(v,fx), _mm256_setr_epi32(7,0,1,2,3,4,5,6));
            for(int k = 0; k < 2; ++k)
            {
                const __m256 a = k ? fy : _mm256_sub_ps(one,fy);
                const __m256 sum = _mm256_add_ps(_mm256_mul_ps(l,a), _mm256_mul_ps(r,a));
                float* dst = row + x0 + k*b.cwp;
                _mm256_storeu_ps(dst, _mm256_add_ps(_mm256_loadu_ps(dst), sum));
            }
        }
    }
    return true;
}
#if defined(_MSC_VER) && !defined(__clang__)
#pragma float_control(pop)
#endif
#endif

#ifdef __wasm_simd128__
#include "WasmExposure.h"
#endif
void Rasterizer::SpreadStamp(const MotionSteps& s, const RECT& ink, int plane)
{
    const int w = mOverlayWidth, h = mOverlayHeight;
#ifdef __wasm_simd128__
    if(s.K == 2 && vsfm::TwoStepExposure(mpOverlayBuffer,w,h,plane,ink.left,ink.top,ink.right,ink.bottom,
                                         mMo,(4.+mOffsetX)/8,(4.+mOffsetY)/8,s.taus)) return;
#endif
    int first[kStampSide], last[kStampSide], lo = w, hi = 0;
    byte src[kStampSide*kStampSide+8];
    for(int y = ink.top; y < ink.bottom; ++y)
    {
        const byte* row = mpOverlayBuffer + 2*y*w;
        const int a = first[y] = FirstCovered(row,plane,ink.left,ink.right);
        const int b = last[y] = a < ink.right ? EndCovered(row,plane,a,ink.right) : a;
        if(a >= b) continue;
        lo = min(lo,a); hi = max(hi,b);
        for(int x = a; x < b; x += 8)
        {
            const __m128i both = _mm_loadu_si128((const __m128i*)(row+2*x));
            const __m128i p = plane ? _mm_srli_epi16(both,8) : _mm_and_si128(both,_mm_set1_epi16(255));
            _mm_storel_epi64((__m128i*)(src+y*w+x),_mm_packus_epi16(p,p));
        }
    }
    if(lo >= hi) return;
    MotionBand b;
    b.xb0 = lo - s.RX - 1;
    b.cwp = hi + s.RX + 9 - b.xb0;
    b.d0 = max(0, (int)ink.top - s.R);
    b.d1 = min(h, (int)ink.bottom + s.R);
    // RX <= w; leave room for row() to subtract a positive xb0.
    float sum[kStampSide+(3*kStampSide+10)*kStampSide];
    b.acc = sum+kStampSide;
    std::fill(b.acc,b.acc+(b.d1-b.d0)*b.cwp,0.f);
    const float wk = 1.f / s.K;
    const double cx = (4.0+mOffsetX)/8, cy = (4.0+mOffsetY)/8;
#if defined(_M_X64) || defined(__wasm_simd128__)
    if(ShortRows(b,ink,first,last,lo,hi,src,w,mMo,cx,cy,s.taus,s.K,wk))
    {
        MotionWrite(b,mpOverlayBuffer,nullptr,w,plane,max(0,b.xb0),min(w,b.xb0+b.cwp),true);
        return;
    }
    std::fill(b.acc,b.acc+(b.d1-b.d0)*b.cwp,0.f);
#endif
    for(int j = 0; j < s.K; ++j)
    {
        const double tau = s.taus[j], t = fabs(tau);
        const float* m = mMo[tau < 0 ? 0 : 1];
        for(int y = ink.top; y < ink.bottom; ++y)
        {
            if(first[y] >= last[y]) continue;
            const double Y = y+cy;
            MotionRow_AVX2(b,src+y*w,first[y],last[y],y,
                           t*(m[0]+m[1]*cx+m[2]*Y), t*m[1], t*(m[3]+m[4]*cx+m[5]*Y), t*m[4], wk);
        }
    }
    MotionWrite(b,mpOverlayBuffer,nullptr,w,plane,max(0,b.xb0),min(w,b.xb0+b.cwp),true);
}
#endif
