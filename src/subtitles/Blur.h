#pragma once

// The blurs of the overlay: \blur (a Gaussian) and \be (a small blur, many times over). The overlay holds two planes,
// every other byte each (the body's coverage and the border's), 0 to 255. Both blurs work in 16 bits and round once, at
// the end, so a wide soft edge goes up by one level at a time. Where a plane has a finer one beside it (for \dither: a
// value a pixel, 256 to a level), a blur reads that instead and leaves its result in both.
//
// The Gaussian's weights are whole numbers (GaussianKernel), and few of them differ: at \blur20 a pixel weighs 2 to 5, at
// \blur60 1 or 2. Such a kernel is a pile of boxes, one on the other, and the sum under a box is had from the one before
// it by adding what comes in and taking away what falls out (running sums; for the Gaussian: Elboher and Werman,
// "Efficient and accurate Gaussian image filtering using running sums", 2012). So a wide blur takes no longer than a
// narrow one, and its result is exact: the very same kernel, not one like it. Narrow kernels are summed tap by tap.

#include <vector>
#include <algorithm>
#include <cstring>
#include "SeparableFilter.h"
#include "Parallel.h"
#include "DrawingJobs.h"
#include "BigBlocks.h"
#ifdef __wasm_simd128__
#include "WasmStampBlur.h"
#endif
#ifdef VMOD_WEB_HELPERS
#include "../libass-vmod/platform/WebPool.h"
#endif
#ifdef VMOD_ACCEL
#include "../libass-vmod/gpu/Device.h"
#endif

namespace vsfm
{
    // the 16-bit values between the two passes: 64 to a level, so that two of them still add up within 15 bits
    const int kBlurUnit = 64;
    // a finer plane's values, to a level (RasterizerNfo::cover)
    const int kFineUnit = 256;
    const int kFineCovered = 255 * kFineUnit;
    // kernels that reach farther than this to either side go by running sums
    const int kBlurTaps = 8;

    struct BlurKernel
    {
        int r;                 // reach to either side
        int divisor;           // the sum of the weights
        std::vector<int> tap;  // tap[t]: the weight of the pixels t away, t = 0..r
        struct Box { int t, weight; };
        std::vector<Box> box;  // the same kernel as boxes from -t to t

        explicit BlurKernel(const GaussianKernel& f) : r(f.width / 2), divisor(f.divisor)
        {
            tap.assign(f.kernel + r, f.kernel + f.width);
            while(r > 0 && !tap[r]) tap.pop_back(), r--;
            for(int t = 0; t <= r; t++)
            {
                const Box b = { t, tap[t] - (t < r ? tap[t + 1] : 0) };
                if(b.weight) box.push_back(b);
            }
        }
        bool boxes() const { return r > kBlurTaps; }
    };

    // two weights as SumPairs takes them
    inline int WeightPair(int a, int b) { return (int)((unsigned)b << 16 | ((unsigned)a & 0xffff)); }

    // a pair of rows of 16-bit values, added or subtracted value by value
    struct RowPair { const short* a; const short* b; };

    // acc[x] = (add ? acc[x] : 0) + the sum over j of (a_j[x] + b_j[x]) * w_j, or of (a_j[x] - b_j[x]) * w_j, for x0 <= x < x1.
    // n is even, weights come in pairs (WeightPair). Works in blocks of 16: reads and writes up to 15 values more
    template<bool SUB> void SumPairs_AVX2(const RowPair* rows, const int* weights, int n, bool add, int* acc, int x0, int x1)
    {
        for(int x = x0; x < x1; x += 16)
        {
            // (lo: values 0-3 and 8-11, hi: 4-7 and 12-15)
            __m256i lo = _mm256_setzero_si256(), hi = lo;
            for(int j = 0; j < n; j += 2)
            {
                const __m256i a = _mm256_loadu_si256((const __m256i*)(rows[j].a + x)), b = _mm256_loadu_si256((const __m256i*)(rows[j].b + x));
                const __m256i c = _mm256_loadu_si256((const __m256i*)(rows[j + 1].a + x)), d = _mm256_loadu_si256((const __m256i*)(rows[j + 1].b + x));
                const __m256i p = SUB ? _mm256_sub_epi16(a, b) : _mm256_add_epi16(a, b), q = SUB ? _mm256_sub_epi16(c, d) : _mm256_add_epi16(c, d);
                const __m256i w = _mm256_set1_epi32(weights[j / 2]);
                lo = _mm256_add_epi32(lo, _mm256_madd_epi16(_mm256_unpacklo_epi16(p, q), w));
                hi = _mm256_add_epi32(hi, _mm256_madd_epi16(_mm256_unpackhi_epi16(p, q), w));
            }
            __m256i s = _mm256_permute2x128_si256(lo, hi, 0x20), t = _mm256_permute2x128_si256(lo, hi, 0x31);
            if(add)
            {
                s = _mm256_add_epi32(s, _mm256_loadu_si256((const __m256i*)(acc + x)));
                t = _mm256_add_epi32(t, _mm256_loadu_si256((const __m256i*)(acc + x + 8)));
            }
            _mm256_storeu_si256((__m256i*)(acc + x), s);
            _mm256_storeu_si256((__m256i*)(acc + x + 8), t);
        }
        _mm256_zeroupper();
    }

    template<bool SUB> void SumPairs_SSE2(const RowPair* rows, const int* weights, int n, bool add, int* acc, int x0, int x1)
    {
        for(int x = x0; x < x1; x += 8)
        {
            __m128i lo = _mm_setzero_si128(), hi = lo;
            for(int j = 0; j < n; j += 2)
            {
                const __m128i a = _mm_loadu_si128((const __m128i*)(rows[j].a + x)), b = _mm_loadu_si128((const __m128i*)(rows[j].b + x));
                const __m128i c = _mm_loadu_si128((const __m128i*)(rows[j + 1].a + x)), d = _mm_loadu_si128((const __m128i*)(rows[j + 1].b + x));
                const __m128i p = SUB ? _mm_sub_epi16(a, b) : _mm_add_epi16(a, b), q = SUB ? _mm_sub_epi16(c, d) : _mm_add_epi16(c, d);
                const __m128i w = _mm_set1_epi32(weights[j / 2]);
                lo = _mm_add_epi32(lo, _mm_madd_epi16(_mm_unpacklo_epi16(p, q), w));
                hi = _mm_add_epi32(hi, _mm_madd_epi16(_mm_unpackhi_epi16(p, q), w));
            }
            if(add)
            {
                lo = _mm_add_epi32(lo, _mm_loadu_si128((const __m128i*)(acc + x)));
                hi = _mm_add_epi32(hi, _mm_loadu_si128((const __m128i*)(acc + x + 4)));
            }
            _mm_storeu_si128((__m128i*)(acc + x), lo);
            _mm_storeu_si128((__m128i*)(acc + x + 4), hi);
        }
    }

    template<bool SUB> void SumPairs(const RowPair* rows, const int* weights, int n, bool add, int* acc, int x0, int x1)
    {
        if(HasAVX2()) SumPairs_AVX2<SUB>(rows, weights, n, add, acc, x0, x1);
        else SumPairs_SSE2<SUB>(rows, weights, n, add, acc, x0, x1);
    }

    // Full overlay rows have 32 samples of padding. The smaller
    // BlurStamp scratch arrays retain the 16-sample loop above.
    template<bool SUB> void SumPlane(const RowPair* rows, const int* weights, int n, bool add, int* acc, int x0, int x1)
    {
#ifdef __wasm_simd128__
        WasmBlurSums<SUB>(rows,weights,n,add,acc,x0,x1);
#else
        SumPairs<SUB>(rows,weights,n,add,acc,x0,x1);
#endif
    }

    inline __m128i ScaleBlock(const int* acc, float k)
    {
#ifdef __wasm_simd128__
        return ScaleBlur8(wasm_v128_load(acc),wasm_v128_load(acc+4),wasm_f32x4_splat(k));
#else
        const __m128 f = _mm_set1_ps(k);
        const __m128i a = _mm_cvtps_epi32(_mm_mul_ps(_mm_cvtepi32_ps(_mm_loadu_si128((const __m128i*)acc)), f));
        const __m128i b = _mm_cvtps_epi32(_mm_mul_ps(_mm_cvtepi32_ps(_mm_loadu_si128((const __m128i*)(acc + 4))), f));
        return _mm_packs_epi32(a, b);
#endif
    }

    // out[x] = acc[x] * k, rounded, for x0 <= x < x1 (0 <= acc < 2^24, the result below 2^15); up to 7 values more
    inline void ScaleRow(const int* acc, float k, short* out, int x0, int x1)
    {
        for(int x = x0; x < x1; x += 8)
            _mm_storeu_si128((__m128i*)(out + x), ScaleBlock(acc+x,k));
    }

    // the same into one plane of the overlay, 0 to 255; the other plane stays. Nothing is touched beyond x1
    inline void PutRow(const int* acc, float k, unsigned char* row, int plane, int x0, int x1)
    {
        const __m128i keep = _mm_set1_epi16(plane ? (short)0x00ff : (short)0xff00), top = _mm_set1_epi16(255);
        unsigned char last[16] = {};
        for(int x = x0; x < x1; x += 8)
        {
            __m128i v = _mm_min_epi16(ScaleBlock(acc+x,k), top);
            if(plane) v = _mm_slli_epi16(v, 8);
            unsigned char* o = row + 2 * x;
            const int n = 2 * (x1 - x);
            if(n < 16)
            {
                memcpy(last, o, n);
                _mm_storeu_si128((__m128i*)last, _mm_or_si128(_mm_and_si128(_mm_loadu_si128((const __m128i*)last), keep), v));
                memcpy(o, last, n);
            }
            else
                _mm_storeu_si128((__m128i*)o, _mm_or_si128(_mm_and_si128(_mm_loadu_si128((const __m128i*)o), keep), v));
        }
    }

    // the same into a finer plane (k: to its units)
    inline void PutFineRow(const int* acc, float k, unsigned short* row, int x0, int x1)
    {
        for(int x = x0; x < x1; x++) row[x] = (unsigned short)(std::min)(kFineCovered, (int)(acc[x] * k + 0.5f));
    }

    // acc[x] = the sum of the boxes about x, for x0 <= x < x1; s[x] is the sum of the row's pixels left of x. Writes up to
    // 7 values more, for which it reads s as far as they need it
    inline void SumBoxes(const BlurKernel& k, const int* s, int* acc, int x0, int x1)
    {
        const int n = (int)k.box.size();
        if(HasAVX2())
        {
            for(int x = x0; x < x1; x += 8)
            {
                __m256i a = _mm256_setzero_si256();
                for(int j = 0; j < n; j++)
                {
                    const int t = k.box[j].t, w = k.box[j].weight;
                    const __m256i d = _mm256_sub_epi32(_mm256_loadu_si256((const __m256i*)(s + x + t + 1)), _mm256_loadu_si256((const __m256i*)(s + x - t)));
                    a = _mm256_add_epi32(a, w == 1 ? d : _mm256_mullo_epi32(d, _mm256_set1_epi32(w)));
                }
                _mm256_storeu_si256((__m256i*)(acc + x), a);
            }
            _mm256_zeroupper();
            return;
        }
        for(int x = x0; x < x1; x++) acc[x] = 0;
        for(int j = 0; j < n; j++)
        {
            const int w = k.box[j].weight;
            const int* const p = s + k.box[j].t + 1;
            const int* const q = s - k.box[j].t;
            for(int x = x0; x < x1; x++) acc[x] += (p[x] - q[x]) * w;
        }
    }

    // A small stamp fits one or two vectors across. For widths 24..31
    // the two spans overlap, with at least eight neighbours on the inner
    // side of each. Finish both horizontal passes before replacing any
    // pixels. The overlapping vertical outputs are then identical.
    template<int Spans, bool Long, bool Short = false>
    inline void BlurStrip_AVX2(unsigned char* buf, int plane, int w, const GaussianKernel& f,
                               int x, int top, int bottom, int h)
    {
        const int r = f.width/2;
        const __m256i zero = _mm256_setzero_si256(), mask = _mm256_set1_epi16(255);
        const __m256i k01 = _mm256_set1_epi32(WeightPair(f.kernel[r],f.kernel[r+1]));
        const __m256i k23 = _mm256_set1_epi32(WeightPair(r >= 2 ? f.kernel[r+2] : 0,r >= 3 ? f.kernel[r+3] : 0));
        const __m256i k45 = Long ? _mm256_set1_epi32(WeightPair(f.kernel[r+4],r >= 5 ? f.kernel[r+5] : 0)) : zero;
        const __m256 first = _mm256_set1_ps((float)kBlurUnit/f.divisor);
        const __m256 last = _mm256_set1_ps(1.f/((float)kBlurUnit*f.divisor));
        const __m256i keep = plane ? mask : _mm256_slli_epi16(mask,8);
        // A private motion stamp has 32 spare bytes, even on its last
        // row. For a short row zero the adjacent samples on input and
        // preserve the entire next row on output, including both planes.
        const __m256i lanes = _mm256_cmpgt_epi16(_mm256_set1_epi16((short)w),
            _mm256_setr_epi16(0,1,2,3,4,5,6,7,8,9,10,11,12,13,14,15));
        const __m256i write = _mm256_andnot_si256(keep,lanes);
        auto sum = [&](__m256i a, __m256i b, __m256i c, __m256i d, __m256i e, __m256i g, __m256 scale)
        {
            __m256i lo = _mm256_add_epi32(_mm256_madd_epi16(_mm256_unpacklo_epi16(a,b),k01),
                                           _mm256_madd_epi16(_mm256_unpacklo_epi16(c,d),k23));
            __m256i hi = _mm256_add_epi32(_mm256_madd_epi16(_mm256_unpackhi_epi16(a,b),k01),
                                           _mm256_madd_epi16(_mm256_unpackhi_epi16(c,d),k23));
            if(Long)
            {
                lo = _mm256_add_epi32(lo,_mm256_madd_epi16(_mm256_unpacklo_epi16(e,g),k45));
                hi = _mm256_add_epi32(hi,_mm256_madd_epi16(_mm256_unpackhi_epi16(e,g),k45));
            }
            return _mm256_packs_epi32(_mm256_cvtps_epi32(_mm256_mul_ps(_mm256_cvtepi32_ps(lo),scale)),
                                      _mm256_cvtps_epi32(_mm256_mul_ps(_mm256_cvtepi32_ps(hi),scale)));
        };
        auto input = [&] (const unsigned char* row) {
            __m256i p = _mm256_loadu_si256((const __m256i*)row);
            if(Short) p = _mm256_and_si256(p,lanes);
            return plane ? _mm256_srli_epi16(p,8) : _mm256_and_si256(p,mask);
        };
        // Output extends r rows past the ink and the vertical taps
        // read up to another r rows beyond each of those outputs.
        const int pad = Long ? 10 : 6;
        __m256i rows[Spans][48+2*pad];
        for(int k=0; k<Spans; ++k)
        {
            __m256i* mid = rows[k]+pad;
            const int base = k ? (std::min)(w-16,x+16) : x;
            for(int y = 0; y < pad; ++y) mid[top-y-1] = mid[bottom+y] = zero;
            for(int y = top; y < bottom; ++y)
            {
                const unsigned char* row = buf+2*(y*w+base);
                const __m256i a = input(row);
                const __m256i l = k ? input(row-16) : _mm256_permute2x128_si256(zero,a,0x20);
                const __m256i u = k+1 < Spans ? input(row+16) : _mm256_permute2x128_si256(a,zero,0x21);
                const __m256i b = _mm256_add_epi16(_mm256_alignr_epi8(a,l,14),_mm256_alignr_epi8(u,a,2));
                const __m256i c = _mm256_add_epi16(_mm256_alignr_epi8(a,l,12),_mm256_alignr_epi8(u,a,4));
                const __m256i d = _mm256_add_epi16(_mm256_alignr_epi8(a,l,10),_mm256_alignr_epi8(u,a,6));
                const __m256i e = Long ? _mm256_add_epi16(_mm256_alignr_epi8(a,l,8),_mm256_alignr_epi8(u,a,8)) : zero;
                const __m256i g = Long ? _mm256_add_epi16(_mm256_alignr_epi8(a,l,6),_mm256_alignr_epi8(u,a,10)) : zero;
                mid[y] = sum(a,b,c,d,e,g,first);
            }
        }
        for(int k=0; k<Spans; ++k)
        {
            const __m256i* mid = rows[k]+pad;
            const int base = k ? (std::min)(w-16,x+16) : x;
            for(int y = (std::max)(0,top-r); y < (std::min)(h,bottom+r); ++y)
            {
                const __m256i b = _mm256_add_epi16(mid[y-1],mid[y+1]);
                const __m256i c = _mm256_add_epi16(mid[y-2],mid[y+2]);
                const __m256i d = _mm256_add_epi16(mid[y-3],mid[y+3]);
                const __m256i e = Long ? _mm256_add_epi16(mid[y-4],mid[y+4]) : zero;
                const __m256i g = Long ? _mm256_add_epi16(mid[y-5],mid[y+5]) : zero;
                const __m256i v = _mm256_min_epi16(mask,sum(mid[y],b,c,d,e,g,last));
                __m256i* p = (__m256i*)(buf+2*(y*w+base));
                const __m256i out = plane ? _mm256_slli_epi16(v,8) : v;
                const __m256i old = _mm256_loadu_si256(p);
                _mm256_storeu_si256(p,Short ? _mm256_blendv_epi8(old,out,write) :
                    _mm256_or_si256(_mm256_and_si256(old,keep),out));
            }
        }
    }

    inline bool BlurNarrowStamp(unsigned char* buf, int plane, int w, int h, const GaussianKernel& filter,
                                int left, int right, int top, int bottom)
    {
        const int r = filter.width/2;
        if(h > 48 || r < 1 || r > 5 || !filter.kernel[0]) return false;
#ifdef __wasm_simd128__
        return (r <= 3 ? WasmStampBlur<false> : WasmStampBlur<true>)(
            buf,plane,w,h,filter.kernel+r,r,filter.divisor,kBlurUnit,left,right,top,bottom);
#else
        if(!HasAVX2()) return false;
        if(w < 16)
        {
            if(r <= 3) BlurStrip_AVX2<1,false,true>(buf,plane,w,filter,0,top,bottom,h);
            else BlurStrip_AVX2<1,true,true>(buf,plane,w,filter,0,top,bottom,h);
            return true;
        }
        const int lo = (std::max)(0,left-r), hi = (std::min)(w,right+r);
        if(hi-lo <= 16)
        {
            const int x = (std::min)(w-16,lo);
            if(r <= 3) BlurStrip_AVX2<1,false>(buf,plane,w,filter,x,top,bottom,h);
            else BlurStrip_AVX2<1,true>(buf,plane,w,filter,x,top,bottom,h);
            return true;
        }
        if(w >= 24 && hi-lo <= 32)
        {
            const int x = (std::max)(0,(std::min)(w-32,lo));
            if(r <= 3) BlurStrip_AVX2<2,false>(buf,plane,w,filter,x,top,bottom,h);
            else BlurStrip_AVX2<2,true>(buf,plane,w,filter,x,top,bottom,h);
            return true;
        }
        return false;
#endif
    }

    // Small two-pass Gaussian for stamps up to 128x128. Same weights,
    // paired sums, intermediate rounding and byte writes as BlurPlane.
    // No nested workers or per-row vector allocations for these tiny masks.
    inline bool BlurStamp(unsigned char* buf, int plane, int w, int h, const GaussianKernel& f,
                          const std::vector<int>& from, const std::vector<int>& to)
    {
        const int r = f.width/2, nt = (r+2)&~1;
        const int pitch = w+16; // SumPairs can read 15 more samples
        const size_t bytes = pitch*h*sizeof(short);
        short* mid = (short*)BigAlloc(bytes);
        if(!mid) return false;
        const BigHeld held = { mid };
        memset(mid,0,bytes);

        int weights[kBlurTaps/2+1], sums[128+16];
        short empty[128+16] = {}, line[128+16+2*kBlurTaps] = {};
        short* in = line+kBlurTaps;
        RowPair pairs[kBlurTaps+2];
        for(int t = 0; t < nt; t += 2)
            weights[t/2] = WeightPair(f.kernel[r+t],t < r ? f.kernel[r+t+1] : 0);
        for(int t = 0; t < nt; ++t)
            pairs[t] = { t <= r ? in-t : empty, t && t <= r ? in+t : empty };

        int left = w, right = 0, top = h, bottom = 0;
        for(int y = 0; y < h; ++y)
        {
            const int a = from[y], b = to[y];
            if(a >= b) continue;
            const unsigned char* row = buf+2*w*y+plane;
            for(int x = a; x < b; ++x) in[x] = row[2*x];
            const int lo = (std::max)(0,a-r), hi = (std::min)(w,b+r);
            SumPairs<false>(pairs,weights,nt,false,sums,lo,hi);
            ScaleRow(sums,(float)kBlurUnit/f.divisor,mid+y*pitch,lo,hi);
            memset(in+a,0,(b-a)*sizeof(short));
            left = (std::min)(left,lo);
            right = (std::max)(right,hi);
            top = (std::min)(top,y); bottom = y+1;
        }
        if(left >= right) return true;
        for(int y = (std::max)(0,top-r); y < (std::min)(h,bottom+r); ++y)
        {
            for(int t = 0; t < nt; ++t)
                pairs[t] = { t <= r && y >= t ? mid+(y-t)*pitch : empty,
                             t && t <= r && y+t < h ? mid+(y+t)*pitch : empty };
            SumPairs<false>(pairs,weights,nt,false,sums,left,right);
            PutRow(sums,1.0f/((float)kBlurUnit*f.divisor),buf+2*w*y,plane,left,right);
        }
        return true;
    }

    // One plane of the overlay blurred by f, across (unless direction is 2) and down (unless it is 1). from[y] <= x < to[y]
    // are the pixels of row y that are covered (from >= to: none). What lies outside the overlay counts as not covered.
    // fine: the finer plane, or NULL. False when there is no memory
    inline bool BlurPlane(unsigned char* buf, int plane, int w, int h, const GaussianKernel& f, int direction,
                          const std::vector<int>& from, const std::vector<int>& to, unsigned short* fine)
    {
        int top = h, bottom = -1;
        for(int y = 0; y < h; y++)
            if(from[y] < to[y]) top = (std::min)(top, y), bottom = y;
        if(bottom < 0) return true;
        const BlurKernel ker(f);
#ifdef VMOD_ACCEL
        if(vmod::accelerate({buf, fine, plane, w, h, ker.tap.data(), ker.r, ker.divisor, direction, 0, 0,
                             from.data(), to.data()})) return true;
#endif
        const int rx = direction == 2 ? 0 : ker.r, ry = direction == 1 ? 0 : ker.r;

        // the rows that come out, in bands; and the columns each band can hold anything in
        const int y0 = (std::max)(0, top - ry), y1 = (std::min)(h, bottom + ry + 1);
        int band = ker.boxes() && ry ? (std::max)(48, ry) : 32;
#ifdef VMOD_WEB_HELPERS
        // A large word may be the only word in the frame. A parallel
        // word job already owns the pool and runs its own passes locally.
        const bool keep = w<=16384 && ker.r<=4096;
        const bool split = keep && int64_t(y1-y0)*w>=65536 && WebWorkers().Capacity()>1;
        if(split) band = 12;
#endif
        const int bands = (y1 - y0 + band - 1) / band;
        std::vector<int> b0(bands, w), b1(bands, 0);
        for(int k = 0; k < bands; k++)
            for(int y = (std::max)(top, y0 + k * band - ry); y <= (std::min)(bottom, y0 + (k + 1) * band - 1 + ry); y++)
                if(from[y] < to[y])
                {
                    b0[k] = (std::min)(b0[k], (std::max)(0, from[y] - rx));
                    b1[k] = (std::max)(b1[k], (std::min)(w, to[y] + rx));
                }

        const int pad = 32;                                      // the vector loops' blocks reach past a row's end
        const size_t pitch = ((size_t)w + pad + 15) & ~(size_t)15;
        const int rows = bottom - top + 1;
        short* const mid = (short*)BigAlloc(pitch * rows * sizeof(short));
        if(!mid) return false;
        const BigHeld held = { mid };
        const std::vector<short> none(pitch, 0);
        auto Mid = [&](int y) -> const short* { return y < top || y > bottom ? none.data() : mid + pitch * (y - top); };

        // the weights in pairs
        const int nt = (ker.r + 2) & ~1, nb = ((int)ker.box.size() + 1) & ~1;
        std::vector<int> tw(nt / 2), bw(nb / 2);
        auto Tap = [&](int t) { return t <= ker.r ? ker.tap[t] : 0; };
        for(int j = 0; j < nt; j += 2) tw[j / 2] = WeightPair(Tap(j), Tap(j + 1));
        auto Weight = [&](int j) { return j < (int)ker.box.size() ? ker.box[j].weight : 0; };
        for(int j = 0; j < nb; j += 2) bw[j / 2] = WeightPair(Weight(j), Weight(j + 1));

        // across: the covered rows, in the columns the bands that read them need
        const int work = (int)(std::min<long long>)(1 << 20, (long long)w * (direction == 2 ? 1 : ker.boxes() ? 4 : 2));
        struct Scratch
        {
            std::vector<short> line;
            std::vector<int> acc, sum;
            std::vector<RowPair> pairs;
        };
        auto scratch = [&](Scratch& local) -> Scratch& {
#ifdef VMOD_WEB_HELPERS
            // Obtain the cache on the worker itself. Limit retained
            // capacity for both long rows and unusually wide kernels.
            static thread_local Scratch cache;
            if(keep) return cache;
#endif
            return local;
        };
        auto across = [&](int r0, int r1)
        {
            const int m = ker.r + pad;
            Scratch local;
            auto& tmp = scratch(local);
            auto& line = tmp.line;
            auto& acc = tmp.acc;
            auto& sum = tmp.sum;
            auto& pairs = tmp.pairs;
            line.assign((size_t)w+2*m,0); // line[m + x] is zero beyond both ends
            acc.resize((size_t)w+pad);
            pairs.resize(nt);
            for(int k = r0; k < r1; k++)
            {
                const int y = top + k;
                short* const o = mid + pitch * k;
                int v0 = w, v1 = 0;
                for(int q = (std::max)(0, (y - ry - y0) / band); q < bands && y0 + q * band - ry <= y; q++)
                    if(y <= y0 + (q + 1) * band - 1 + ry) v0 = (std::min)(v0, b0[q]), v1 = (std::max)(v1, b1[q]);
                if(v0 >= v1) continue;
                const int a = from[y], b = to[y];
                if(a >= b)
                {
                    memset(o + v0, 0, (size_t)(v1 - v0) * sizeof(short));
                    continue;
                }
                const unsigned char* const in = buf + 2 * (size_t)w * y + plane;
                // the finer plane goes in with as many parts to a level as come out
                const unsigned short* const soft = fine ? fine + (size_t)w * y : NULL;
                const int kSoft = kFineUnit / kBlurUnit;
                const float scale = (float)(soft ? 1 : kBlurUnit) / ker.divisor;
                short* const l = line.data() + m;
                const int c0 = (std::max)(0, a - rx), c1 = (std::min)(w, b + rx); // where it is not 0
                if(v0 < c0) memset(o + v0, 0, (size_t)(c0 - v0) * sizeof(short));
                if(!rx)
                    for(int x = a; x < b; x++) o[x] = (short)(soft ? (soft[x] + kSoft / 2) / kSoft : in[2 * x] * kBlurUnit);
                else if(!ker.boxes())
                {
                    if(soft) for(int x = a; x < b; x++) l[x] = (short)((soft[x] + kSoft / 2) / kSoft);
                    else for(int x = a; x < b; x++) l[x] = in[2 * x];
                    // (tap 0 is one pixel, not two: the other row of its pair is the empty one)
                    for(int t = 0; t < nt; t++)
                    {
                        const RowPair p = { t ? l - t : l, t && t <= ker.r ? l + t : none.data() };
                        pairs[t] = p;
                    }
                    SumPlane<false>(pairs.data(), tw.data(), nt, false, acc.data(), c0, c1);
                    ScaleRow(acc.data(), scale, o, c0, c1);
                    memset(l + a, 0, (size_t)(b - a) * sizeof(short));
                }
#ifdef __wasm_simd128__
                else if(!soft && ker.r<=63)
                {
                    WasmBlurPrefix(in-plane,plane,a,b,l,c0-ker.r,c1+ker.r+pad);
                    for(int j=0; j<nb; ++j)
                    {
                        const int t = j<(int)ker.box.size() ? ker.box[j].t : 0;
                        pairs[j] = {l+t+1,l-t};
                    }
                    SumPlane<true>(pairs.data(),bw.data(),nb,false,acc.data(),c0,c1);
                    ScaleRow(acc.data(),scale,o,c0,c1);
                }
#endif
                else
                {
                    // s[x]: the sum of the pixels left of x
                    sum.resize((size_t)w + 2 * m + 2);
                    int* const s = sum.data() + m;
                    int all = 0;
                    for(int x = c0 - ker.r - 1; x <= a; x++) s[x] = 0;
                    if(soft) for(int x = a; x < b; x++) s[x + 1] = all += (soft[x] + kSoft / 2) / kSoft;
                    else for(int x = a; x < b; x++) s[x + 1] = all += in[2 * x];
                    for(int x = b + 1; x < c1 + ker.r + 18; x++) s[x] = all;
                    SumBoxes(ker, s, acc.data(), c0, c1);
                    ScaleRow(acc.data(), scale, o, c0, c1);
                }
                if(c1 < v1) memset(o + c1, 0, (size_t)(v1 - c1) * sizeof(short));
            }
        };
#ifdef VMOD_WEB_HELPERS
        if(split) WebRows(rows,work,across,8,16384);
        else across(0,rows);
#else
        ParallelRows(rows,work,across,16);
#endif

        // down, back into the plane
        auto down = [&](int k)
        {
            const int a = b0[k], b = b1[k];
            if(a >= b) return;
            const int s0 = y0 + k * band, s1 = (std::min)(y1, s0 + band);
            Scratch local;
            auto& tmp = scratch(local);
            auto& acc = tmp.acc;
            auto& pairs = tmp.pairs;
            acc.resize((size_t)w+pad);
            pairs.resize((std::max)(nt, nb));
            const float scale = 1.0f / ((float)kBlurUnit * (ry ? ker.divisor : 1));
            for(int y = s0; y < s1; y++)
            {
                unsigned char* const o = buf + 2 * (size_t)w * y;
                if(!ry)
                {
                    const short* const m = Mid(y);
                    for(int x = a; x < b; x++) acc[x] = m[x];
                }
                else if(!ker.boxes() || y == s0)
                {
                    for(int t = 0; t < nt; t++)
                    {
                        const RowPair p = { t <= ker.r ? Mid(y - t) : none.data(), t && t <= ker.r ? Mid(y + t) : none.data() };
                        pairs[t] = p;
                    }
                    SumPlane<false>(pairs.data(), tw.data(), nt, false, acc.data(), a, b);
                }
                else
                {
                    // from the row above: each box takes one row in and lets one go
                    for(int j = 0; j < nb; j++)
                    {
                        const int t = j < (int)ker.box.size() ? ker.box[j].t : 0;
                        const RowPair p = { Mid(y + t), Mid(y - 1 - t) };
                        pairs[j] = p;
                    }
                    SumPlane<true>(pairs.data(), bw.data(), nb, true, acc.data(), a, b);
                }
                PutRow(acc.data(), scale, o, plane, a, b);
                if(fine) PutFineRow(acc.data(), scale * kFineUnit, fine + (size_t)w * y, a, b);
            }
        };
#ifdef VMOD_WEB_HELPERS
        if(split) WebWorkers().For(bands,down);
        else
#endif
        if((long long)(y1 - y0) * w < 16384) for(int k = 0; k < bands; k++) down(k);
        else ParallelFor(bands, down);
        return true;
    }

    // \be works in 16ths of the overlay's levels: 255 * 16 * 16 fits 16 bits. A row of the overlay (or of its finer
    // plane) into these, and back
    const int kEdgeUnit = 16;
    inline void EdgeRead(const unsigned char* in, const unsigned short* soft, unsigned short* o, int w)
    {
        if(soft) for(int x = 0; x < w; x++) o[x] = (unsigned short)((soft[x] + kFineUnit / kEdgeUnit / 2) / (kFineUnit / kEdgeUnit));
        else for(int x = 0; x < w; x++) o[x] = (unsigned short)(in[2 * x] * kEdgeUnit);
    }
    inline void EdgeWrite(const unsigned short* p, unsigned char* o, unsigned short* fine, int w)
    {
        for(int x = 0; x < w; x++) o[2 * x] = (unsigned char)((p[x] + kEdgeUnit / 2) / kEdgeUnit);
        if(fine) for(int x = 0; x < w; x++) fine[x] = (unsigned short)(p[x] * (kFineUnit / kEdgeUnit));
    }

    // one row of a pass, from x on to end, kEdgeWide values at a time at the most: sums across (1 2 1), and three rows of
    // them made the new values. last gathers what changed
#ifdef VMOD_SIMDE
    const int kEdgeWide = 8;
#else
    const int kEdgeWide = 16;
#endif
    inline void EdgeSums(const unsigned short* p, unsigned short* o, int x, int end)
    {
#ifndef VMOD_SIMDE
        if(HasAVX2())
        {
            for(; x < end; x += 16)
            {
                const __m256i c = _mm256_loadu_si256((const __m256i*)(p + x));
                const __m256i e = _mm256_add_epi16(_mm256_loadu_si256((const __m256i*)(p + x - 1)), _mm256_loadu_si256((const __m256i*)(p + x + 1)));
                _mm256_storeu_si256((__m256i*)(o + x), _mm256_add_epi16(e, _mm256_add_epi16(c, c)));
            }
            _mm256_zeroupper();
            return;
        }
#endif
        for(; x < end; x += 8)
        {
            const __m128i c = _mm_loadu_si128((const __m128i*)(p + x));
            const __m128i e = _mm_add_epi16(_mm_loadu_si128((const __m128i*)(p + x - 1)), _mm_loadu_si128((const __m128i*)(p + x + 1)));
            _mm_storeu_si128((__m128i*)(o + x), _mm_add_epi16(e, _mm_add_epi16(c, c)));
        }
    }
    inline __m128i EdgeMix(unsigned short* p, const unsigned short* const* s, int x, int end, int kLoss, __m128i last)
    {
#ifndef VMOD_SIMDE
        if(HasAVX2())
        {
            const __m256i loss = _mm256_set1_epi16((short)kLoss);
            __m256i moved = _mm256_setzero_si256();
            for(; x < end; x += 16)
            {
                const __m256i c = _mm256_loadu_si256((const __m256i*)(p + x)), m = _mm256_loadu_si256((const __m256i*)(s[1] + x));
                const __m256i q = _mm256_add_epi16(_mm256_add_epi16(_mm256_loadu_si256((const __m256i*)(s[0] + x)), _mm256_loadu_si256((const __m256i*)(s[2] + x))), _mm256_add_epi16(m, m));
                const __m256i same = _mm256_cmpeq_epi16(q, _mm256_slli_epi16(c, 4));
                const __m256i o = _mm256_srli_epi16(_mm256_subs_epu16(q, _mm256_andnot_si256(same, loss)), 4);
                moved = _mm256_or_si256(moved, _mm256_xor_si256(o, c));
                _mm256_storeu_si256((__m256i*)(p + x), o);
            }
            const __m128i both = _mm_or_si128(_mm256_castsi256_si128(moved), _mm256_extracti128_si256(moved, 1));
            _mm256_zeroupper();
            return _mm_or_si128(last, both);
        }
#endif
        const __m128i loss = _mm_set1_epi16((short)kLoss);
        for(; x < end; x += 8)
        {
            const __m128i c = _mm_loadu_si128((const __m128i*)(p + x)), m = _mm_loadu_si128((const __m128i*)(s[1] + x));
            const __m128i q = _mm_add_epi16(_mm_add_epi16(_mm_loadu_si128((const __m128i*)(s[0] + x)), _mm_loadu_si128((const __m128i*)(s[2] + x))), _mm_add_epi16(m, m));
            const __m128i same = _mm_cmpeq_epi16(q, _mm_slli_epi16(c, 4));
            const __m128i o = _mm_srli_epi16(_mm_subs_epu16(q, _mm_andnot_si128(same, loss)), 4);
            last = _mm_or_si128(last, _mm_xor_si128(o, c));
            _mm_storeu_si128((__m128i*)(p + x), o);
        }
        return last;
    }

    // Many passes of \be (see EdgeBlur) over v. A pass changes nothing where all is alike, and a value gets one pixel
    // farther with each, so the picture is done in tiles, kEdgeStage passes at a time: a tile with as many pixels around
    // it holds all that these passes read. Where the two are of one value the tile stays as it is; the others are made in
    // a scratch of their own, so any number at once. There too, a pass goes only over the stretch of each row that something
    // uneven has reached by then. The values are those of whole passes, one after another. v has w
    // values a row and is left with the result; spare is as large. After the passes the two may have changed places
#ifdef VMOD_SIMDE
    const int kEdgeStage = 16, kEdgeTileX = 64, kEdgeTileY = 32;
#else
    const int kEdgeStage = 16, kEdgeTileX = 256, kEdgeTileY = 64;
#endif
    inline void EdgePasses(unsigned short*& v, unsigned short*& spare, size_t pitch, int w, int h, int n, int kLoss)
    {
        const int across = (w + kEdgeTileX - 1) / kEdgeTileX, down = (h + kEdgeTileY - 1) / kEdgeTileY;
        std::vector<unsigned char> moved(down);
        for(int left = n; left > 0; left -= kEdgeStage)
        {
            const int passes = (std::min)(left, kEdgeStage);
            const unsigned short* const from = v;
            unsigned short* const to = spare;
            std::fill(moved.begin(), moved.end(), (unsigned char)0);
            auto tiles = [&](int j)
            {
                // a row of the scratch: the tile, what is around it, and room for the vector loops to write past its end
                enum { kRow = kEdgeTileX + 2 * kEdgeStage + 4 * kEdgeWide, kRows = kEdgeTileY + 2 * kEdgeStage };
                static thread_local std::vector<unsigned short> room;
                room.resize(kRow * (kRows + 3));
                unsigned short* const t = room.data();
                const int y0 = j * kEdgeTileY, y1 = (std::min)(h, y0 + kEdgeTileY);
                const int top = (std::max)(0, y0 - passes), bottom = (std::min)(h, y1 + passes), rows = bottom - top;
                for(int i = 0; i < across; i++)
                {
                    const int x0 = i * kEdgeTileX, x1 = (std::min)(w, x0 + kEdgeTileX);
                    const int a = (std::max)(0, x0 - passes), b = (std::min)(w, x1 + passes), cols = b - a;
                    const unsigned short one = from[pitch * top + a];
                    const __m128i ones = _mm_set1_epi16((short)one);
                    bool even = true;
                    for(int y = top; y < bottom && even; y++)
                    {
                        const unsigned short* const p = from + pitch * y;
                        __m128i other = _mm_setzero_si128();
                        int x = a;
                        for(; x + 8 <= b; x += 8) other = _mm_or_si128(other, _mm_xor_si128(_mm_loadu_si128((const __m128i*)(p + x)), ones));
                        for(; x < b; x++) if(p[x] != one) even = false;
                        if(_mm_movemask_epi8(_mm_cmpeq_epi8(other, _mm_setzero_si128())) != 0xffff) even = false;
                    }
                    if(even)
                    {
                        for(int y = y0; y < y1; y++) memcpy(to + pitch * y + x0, from + pitch * y + x0, (x1 - x0) * sizeof(short));
                        continue;
                    }
                    for(int y = 0; y < rows; y++) memcpy(t + kRow * y, from + pitch * (top + y) + a, cols * sizeof(short));
                    unsigned short* const sums = t + kRow * kRows;
                    // the stretch of each row where a value differs from the one after it or the one below: a pixel can
                    // only change in pass p if one of these is no farther than p from it
                    struct Stretch { int from, to; };
                    const Stretch none = { 1 << 20, -(1 << 20) };
                    Stretch near1[kRows + 2], near2[kRows + 2], go[kRows + 2]; // (row y at y + 1)
                    Stretch *reach = near1, *next = near2;
                    reach[0] = reach[rows + 1] = next[0] = next[rows + 1] = none;
                    for(int y = 0; y < rows; y++)
                    {
                        const unsigned short* const p = t + kRow * y;
                        const unsigned short* const q = y + 1 < rows ? p + kRow : p;
                        auto uneven = [&](int x) { return p[x] != q[x] || (x + 1 < cols && p[x] != p[x + 1]); };
                        int x = 0, e = cols;
                        while(x < e && !uneven(x)) x++;
                        while(e > x && !uneven(e - 1)) e--;
                        if(x < e) reach[y + 1].from = x, reach[y + 1].to = e;
                        else reach[y + 1] = none;
                    }
                    __m128i last = _mm_setzero_si128();
                    for(int pass = 1; pass <= passes; pass++)
                    {
                        // The picture's outermost pixels stay. Elsewhere what is right gets a pixel narrower with each pass
                        const int l = a ? pass : 1, r = b < w ? cols - pass : cols - 1;
                        const int u = top ? pass : 1, d = bottom < h ? rows - pass : rows - 1;
                        if(l >= r || u >= d) break;
                        for(int y = 1; y <= rows; y++)
                        {
                            next[y].from = (std::min)(reach[y].from, (std::min)(reach[y - 1].from, reach[y + 1].from)) - 1;
                            next[y].to = (std::max)(reach[y].to, (std::max)(reach[y - 1].to, reach[y + 1].to)) + 1;
                        }
                        std::swap(reach, next);
                        // kEdgeWide at a time: what is past a stretch comes out as it was
                        for(int y = 0; y < rows + 2; y++)
                        {
                            const int x = (std::max)(l, reach[y].from), e = (std::min)(r, reach[y].to);
                            if(y > u && y <= d && x < e) go[y].from = x, go[y].to = x + ((e - x + kEdgeWide - 1) & -kEdgeWide);
                            else go[y] = none;
                        }
                        unsigned short* s[3] = { sums, sums + kRow, sums + 2 * kRow };
                        auto sum = [&](int y, unsigned short* o)
                        {
                            // as far as the rows need it that read it: the one before, itself and the one after
                            EdgeSums(t + kRow * y, o, (std::min)(go[y].from, (std::min)(go[y + 1].from, go[y + 2].from)),
                                     (std::max)(go[y].to, (std::max)(go[y + 1].to, go[y + 2].to)));
                        };
                        sum(u - 1, s[0]);
                        sum(u, s[1]);
                        last = _mm_setzero_si128();
                        for(int y = u; y < d; y++)
                        {
                            sum(y + 1, s[2]);
                            unsigned short* const p = t + kRow * y;
                            const unsigned short edge = p[r];
                            last = EdgeMix(p, s, go[y + 1].from, go[y + 1].to, kLoss, last);
                            p[r] = edge; // (the picture's last column, or a value no later pass reads)
                            unsigned short* const f = s[0];
                            s[0] = s[1], s[1] = s[2], s[2] = f;
                        }
                    }
                    if(_mm_movemask_epi8(_mm_cmpeq_epi8(last, _mm_setzero_si128())) != 0xffff) moved[j] = 1;
                    for(int y = y0; y < y1; y++) memcpy(to + pitch * y + x0, t + kRow * (y - top) + x0 - a, (x1 - x0) * sizeof(short));
                }
            };
            if((long long)w * h * passes >= 1 << 19) DrawingJobs(down, tiles);
            else for(int j = 0; j < down; j++) tiles(j);
            std::swap(v, spare);
            if(std::find(moved.begin(), moved.end(), 1) == moved.end()) break; // the other passes would change nothing
        }
    }

    // \be: each pixel becomes the mean of itself (4 parts), its four neighbours (2 each) and the four at the corners (1
    // each), and that n times. The outermost pixels stay as they are. This always rounded down, in 64ths of full
    // coverage, which took half of a 64th away with each pass wherever the coverage is not even: a part of its look, so
    // it is taken away here too, though the values are 16 times as fine as the overlay's. What the strength has behind the
    // point is one weaker pass more, across and then down, that takes nothing away. fine: the finer plane, or NULL.
    // False when there is no memory
    inline bool EdgeBlur(unsigned char* buf, int plane, int w, int h, double strength, unsigned short* fine)
    {
        if(w < 1 || h < 1 || !(strength > 0)) return true;
        const int n = w < 3 || h < 3 ? 0 : (int)strength;
        const double part = strength - floor(strength);
        const int side = (int)(256 * part / (1 + 3 * part)); // 256ths that each neighbour gets
        if(!n && !side) return true;
        const int kUnit = kEdgeUnit;
        const int kLoss = (int)(7.5 / 16 * 255 / 64 * kUnit * 16 - 7.5 + 0.5); // (what the shift lets go is part of it)
#ifdef VMOD_ACCEL
        if(vmod::accelerate({buf, fine, plane, w, h, nullptr, 0, 1, 0, n, kLoss, nullptr, nullptr, side})) return true;
#endif
        const size_t pitch = ((size_t)w + 31) & ~(size_t)15;
        unsigned short* v = (unsigned short*)BigAlloc(pitch * h * sizeof(short));
        if(!v) return false;
        struct Free { unsigned short* p; ~Free() { if(p) BigFree(p); } } freed = { v };
        // one pass needs little: tiles are for many of them over a large picture. (Without the memory: whole passes)
        unsigned short* spare = n >= 4 && (long long)w * h >= 16384 ? (unsigned short*)BigAlloc(pitch * h * sizeof(short)) : NULL;
        const Free freed2 = { spare };
        DrawingRows(h, w, [=](int first, int end)
        {
            for(int y = first; y < end; y++) EdgeRead(buf + 2 * (size_t)w * y + plane, fine ? fine + (size_t)w * y : NULL, v + pitch * y, w);
        }, 32, 1 << 18);
        if(spare) EdgePasses(v, spare, pitch, w, h, n, kLoss);

        // rows of sums across: 1 2 1
        std::vector<unsigned short> sums(3 * pitch, 0);
        const __m128i loss = _mm_set1_epi16((short)kLoss);
        for(int pass = spare ? n : 0; pass < n; pass++)
        {
            unsigned short* s[3] = { sums.data(), sums.data() + pitch, sums.data() + 2 * pitch };
            auto across = [&](int y, unsigned short* o)
            {
                const unsigned short* const p = v + pitch * y;
                int x = 1;
                for(; x + 8 < w; x += 8)
                {
                    const __m128i c = _mm_loadu_si128((const __m128i*)(p + x));
                    const __m128i e = _mm_add_epi16(_mm_loadu_si128((const __m128i*)(p + x - 1)), _mm_loadu_si128((const __m128i*)(p + x + 1)));
                    _mm_storeu_si128((__m128i*)(o + x), _mm_add_epi16(e, _mm_add_epi16(c, c)));
                }
                for(; x < w - 1; x++) o[x] = (unsigned short)(p[x - 1] + 2 * p[x] + p[x + 1]);
            };
            across(0, s[0]);
            across(1, s[1]);
            bool still = true;
            for(int y = 1; y < h - 1; y++)
            {
                across(y + 1, s[2]);
                unsigned short* const p = v + pitch * y;
                int x = 1;
                __m128i moved = _mm_setzero_si128();
                for(; x + 8 < w; x += 8)
                {
                    const __m128i c = _mm_loadu_si128((const __m128i*)(p + x)), m = _mm_loadu_si128((const __m128i*)(s[1] + x));
                    const __m128i q = _mm_add_epi16(_mm_add_epi16(_mm_loadu_si128((const __m128i*)(s[0] + x)), _mm_loadu_si128((const __m128i*)(s[2] + x))), _mm_add_epi16(m, m));
                    const __m128i even = _mm_cmpeq_epi16(q, _mm_slli_epi16(c, 4));
                    const __m128i r = _mm_srli_epi16(_mm_subs_epu16(q, _mm_andnot_si128(even, loss)), 4);
                    moved = _mm_or_si128(moved, _mm_xor_si128(r, c));
                    _mm_storeu_si128((__m128i*)(p + x), r);
                }
                if(_mm_movemask_epi8(_mm_cmpeq_epi8(moved, _mm_setzero_si128())) != 0xffff) still = false;
                for(; x < w - 1; x++)
                {
                    const int q = s[0][x] + 2 * s[1][x] + s[2][x], c = p[x], r = q == 16 * c ? c : (std::max)(0, q - kLoss) >> 4;
                    if(r != c) still = false;
                    p[x] = (unsigned short)r;
                }
                unsigned short* const t = s[0];
                s[0] = s[1], s[1] = s[2], s[2] = t;
            }
            if(still) break; // the rest of the passes would change nothing
        }
        if(side)
        {
            const int middle = 256 - 2 * side;
            for(int y = 0; y < h; y++)
            {
                unsigned short* const p = v + pitch * y;
                for(int x = 0, left = 0; x < w; x++)
                {
                    const int c = p[x], right = x + 1 < w ? p[x + 1] : 0;
                    p[x] = (unsigned short)(((left + right) * side + c * middle + 128) >> 8);
                    left = c;
                }
            }
            std::vector<unsigned short> above(w, 0);
            for(int y = 0; y < h; y++)
            {
                unsigned short* const p = v + pitch * y;
                const unsigned short* const below = y + 1 < h ? p + pitch : NULL;
                for(int x = 0; x < w; x++)
                {
                    const int c = p[x];
                    p[x] = (unsigned short)(((above[x] + (below ? below[x] : 0)) * side + c * middle + 128) >> 8);
                    above[x] = (unsigned short)c;
                }
            }
        }

        DrawingRows(h, w, [=](int first, int end)
        {
            for(int y = first; y < end; y++) EdgeWrite(v + pitch * y, buf + 2 * (size_t)w * y + plane, fine ? fine + (size_t)w * y : NULL, w);
        }, 32, 1 << 18);
        return true;
    }
}
