#pragma once

#include "SpanCoverage.h"
#include "RimRows.h"
#include <algorithm>
#include <climits>
#include <cstring>
#include <vector>

namespace vsfm {
namespace convex_detail {

// Validate both planes before touching any destination bytes. A single
// horizontal interval per eighth-pixel row suffices, regardless of winding.
template<class Buffer>
inline bool Single(const Buffer& spans, unsigned w, unsigned h, unsigned dx, unsigned dy)
{
    if(spans.size() > 8 * h) return false;
    unsigned next = 0;
    for(const auto& s : spans)
    {
        const unsigned y = uint32_t(s.first >> 32) + dy;
        const unsigned a = uint32_t(s.first) + dx, b = uint32_t(s.second) + dx;
        if(y < next || y >= 8 * h || (s.first >> 32) != (s.second >> 32) ||
           a >= b || b > 8 * w) return false;
        next = y + 1;
    }
    return true;
}

// Each contributing subrow covers all eight samples in the common
// interior. A missing subrow contributes zero, including on a blank plane.
inline void Fill(unsigned char* p, int n, int bodyRows, int borderRows)
{
    const int a = (bodyRows * 8 * 255 + 32) >> 6;
    const int b = (borderRows * 8 * 255 + 32) >> 6;
    if(a == b)
    {
        std::memset(p, a, 2 * size_t(n));
        return;
    }
    const __m128i pair = _mm_set1_epi16(short(a | (b << 8)));
    for(; n >= 8; n -= 8, p += 16) _mm_storeu_si128((__m128i*)p, pair);
    for(; n; --n, p += 2)
    {
        p[0] = (unsigned char)a;
        p[1] = (unsigned char)b;
    }
}

inline void Edge(unsigned char* row, int a, int b, int width)
{
    AccumulateSpan(row + 2 * (a >> 3), a >> 3, (b - 1) >> 3, a, b, width);
}

} // namespace convex_detail

// Same packed spans, interleaved destination and [from,to) limits as
// AccumulatePlane + ResolveCoverage. A caller may explicitly defer the
// known zero and full regions to RimRow::complete(). Other callers get
// the entire bitmap. On failure all caller storage is unchanged.
// Original dimensions and pixel offset for a clipped destination.
struct ConvexWindow { int width, height, left, top; };

template<class Buffer, bool Cropped=false>
inline bool ConvexCoverage(unsigned char* pixels, int w, int h,
                           std::vector<int> (&from)[2], std::vector<int> (&to)[2],
                           const Buffer& body, const Buffer& border, unsigned xsub, unsigned ysub,
                           RimRow* rim = nullptr, bool defer = false, SolidBox* solid = nullptr,
                           bool bodyOnly = false, ConvexWindow window = {})
{
    if(!pixels || w <= 0 || h <= 0 || w > INT_MAX / 8 || h > INT_MAX / 8 ||
       size_t(w) > SIZE_MAX / 2 / size_t(h)) return false;
    if((rim && w > 65535) || (defer && !rim)) return false;
    if(bodyOnly && (!defer || !border.empty())) return false;
    const Buffer* const planes[2] = {&body, &border};
    const unsigned dx = xsub - 0x40000000u;
    unsigned dy = ysub - 0x40000000u;
    if(!Cropped) window={w,h,0,0};
    if(window.width<w || window.height<h || window.width>INT_MAX/8 || window.height>INT_MAX/8 ||
       window.left<0 || window.top<0 || window.left>window.width-w || window.top>window.height-h)
        return false;
    size_t pos[2]={};
    for(int i=0;i<2;++i)
    {
        const auto& src=*planes[i];
        if(from[i].size()<size_t(h) || to[i].size()<size_t(h) ||
           !convex_detail::Single(src,window.width,window.height,dx,dy)) return false;
        // The checked subrows increase strictly. Start directly at the
        // first visible eighth-row without copying or mutating the source.
        if(Cropped && window.top)
            pos[i]=std::lower_bound(src.begin(),src.end(),unsigned(8*window.top),
                [&](const auto& span,unsigned y) {
                    return uint32_t(span.first>>32)+dy<y;
                })-src.begin();
    }
    dy-=unsigned(8*window.top);
    const bool clipX=Cropped && window.width!=w;

    if(solid)
    {
        *solid = {};
        if(w > 65535 || h > 65535) solid = nullptr;
    }
    for(int y = 0; y < h; ++y)
    {
        struct Interval { int a, b; } spans[2][8];
        int count[2] = {}, left = 0, right = w;
        for(int i = 0; i < 2; ++i)
        {
            const Buffer& src = *planes[i];
#ifndef VSFM_DISABLE_GROUP_EIGHT
            // Single proved strictly increasing subrows. If the eighth
            // unread sample lies in this row, there are exactly eight.
            // Collect pixel bounds once after the endpoint reductions.
            if(!clipX && pos[i]+8<=src.size() &&
               (uint32_t(src[pos[i]+7].first >> 32)+dy)/8==unsigned(y))
            {
                int minA=8*w, maxA=0, minB=8*w, maxB=0;
                for(int j=0;j<8;++j)
                {
                    const auto& s=src[pos[i]+j];
                    const int a=int(uint32_t(s.first)+dx), b=int(uint32_t(s.second)+dx);
                    spans[i][j]={a,b};
                    minA=(std::min)(minA,a);
                    maxA=(std::max)(maxA,a);
                    minB=(std::min)(minB,b);
                    maxB=(std::max)(maxB,b);
                }
                count[i]=8;
                pos[i]+=8;
                left=(std::max)(left,(maxA+7)>>3);
                right=(std::min)(right,minB>>3);
                from[i][y]=minA>>3;
                to[i][y]=(maxB+7)>>3;
                continue;
            }
#endif
            int lo = w, hi = 0;
            while(pos[i] < src.size() && (uint32_t(src[pos[i]].first >> 32) + dy) / 8 == unsigned(y))
            {
                const auto& s = src[pos[i]++];
                int a=int(uint32_t(s.first)+dx), b=int(uint32_t(s.second)+dx);
                if(clipX)
                {
                    a=(std::max)(0,a-8*window.left);
                    b=(std::min)(8*w,b-8*window.left);
                    if(a>=b) continue;
                }
                spans[i][count[i]++] = {a, b};
                lo = (std::min)(lo, a >> 3);
                hi = (std::max)(hi, (b + 7) >> 3);
                left = (std::max)(left, (a + 7) >> 3);
                right = (std::min)(right, b >> 3);
            }
            from[i][y] = lo;
            to[i][y] = hi;
        }

        // If the intersection is empty, the left strip is the whole row.
        if(left >= right) left = right = w;
        unsigned char* row = pixels + 2 * size_t(y) * w;
        const int lo = (std::min)(from[0][y], from[1][y]), hi = (std::max)(to[0][y], to[1][y]);
        if(solid && count[0] == 8) solid->add(y, left, right);
        const bool full = count[0] == 8 && (bodyOnly || count[1] == 8) && left < right;
        if(rim)
        {
            // Lack of any eighth-row in a required plane makes the central
            // interval potentially visible. Keep the entire span then.
            rim[y] = {uint16_t(lo), uint16_t(full ? left : hi),
                      uint16_t(full ? right : hi), uint16_t(hi)};
        }
        if(defer && lo >= hi) continue;
#if (defined(_M_X64) || defined(__wasm_simd128__)) && !defined(VSFM_DISABLE_COVERAGE_ENDS)
        // Every active subrow contains [left,right). Enter at a and leave
        // at b exactly once. A second prefix sum starts at right with
        // eight samples per contributing subrow. The two spare pixels on
        // each side keep aligned endpoints and their deltas in the row.
        if(lo < hi && right - left >= 2 && hi <= w - 2)
        {
            const bool lazy = defer && full;
            const int start = lazy ? lo : 0;
            const int end = lazy ? hi + 2 : w;
            std::memset(row + 2 * start, 0, 2 * size_t(left + 2 - start));
            std::memset(row + 2 * right, 0, 2 * size_t(end - right));
            for(int i = 0; i < 2; ++i)
            {
                row[2*right + i] = (unsigned char)(count[i] << 3);
                for(int j = 0; j < count[i]; ++j)
                {
                    const unsigned a = spans[i][j].a, b = spans[i][j].b;
                    unsigned char* const x = row + 2*(a >> 3) + i;
                    unsigned char* const z = row + 2*(b >> 3) + i;
                    x[0] += 8 - (a & 7);
                    x[2] += a & 7;
                    z[0] -= 8 - (b & 7);
                    z[2] -= b & 7;
                }
            }
            ResolveCoverage(row, lo, left, left);
            ResolveCoverage(row, right, hi, w);
            if(!lazy) convex_detail::Fill(row + 2 * left, right - left, count[0], count[1]);
            continue;
        }
#endif
        if(defer && full)
        {
            // AccumulateSpan also updates the first byte after the last
            // sample. The left strip uses left as its exclusive bound.
            if(lo < left) std::memset(row + 2 * lo, 0, 2 * size_t(left - lo));
            if(right < hi) std::memset(row + 2 * right, 0, 2 * size_t(hi - right + (hi < w)));
        }
        else
        {
            if(left) std::memset(row, 0, 2 * size_t(left));
            if(right < w) std::memset(row + 2 * right, 0, 2 * size_t(w - right));
            if(left < right) convex_detail::Fill(row + 2 * left, right - left, count[0], count[1]);
        }

        // Clip the subrows to two independent strips. Limit the left strip's
        // outgoing difference and ResolveCoverage's sentinel to its own width.
        for(int i = 0; i < 2; ++i)
            for(int j = 0; j < count[i]; ++j)
            {
                const Interval s = spans[i][j];
                if(s.a < 8 * left) convex_detail::Edge(row + i, s.a, (std::min)(s.b, 8 * left), left);
                if(s.b > 8 * right) convex_detail::Edge(row + i, 8 * right, s.b, w);
            }
        ResolveCoverage(row, lo, (std::min)(hi, left), left);
        if(right < hi) ResolveCoverage(row, right, hi, w);
    }
    return true;
}
} // namespace vsfm
