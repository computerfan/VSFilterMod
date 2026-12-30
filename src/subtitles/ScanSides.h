#pragma once

#include <algorithm>
#include <cstdint>
#include <cstddef>
#include <utility>
#include <new>

namespace vsfm {
// Sample the centres of the subpixel rows, including the upper end
// and excluding the lower end. Both the linked and the paired scan
// must use the same integer division and shift of the first offset.
struct ScanLine
{
    int start, stop;
    int64_t x, dx;
    bool Set(int x0, int y0, int x1, int y1)
    {
        const int y=((y0+3)&~7)+4;
        start=y>>3;
        stop=((y1-5)>>3)+1;
        if(start>=stop) return false;
        dx=int64_t(x1-x0)*65536/(y1-y0);
        x=int64_t(x0)*8192+((dx*(y-y0))>>3)+32768;
        return true;
    }
};

// A single line-only contour with two sides can be sampled directly.
// Each direction must cover the same rows, exactly once. This admits
// crossing sides: which side comes first is decided on each subrow.
// The caller checks commands, normalized coordinates and edge budget.
template<class Point, class Buffer>
bool ScanSides(Buffer& dst, const Point* p, size_t n, int way, unsigned turned)
{
    if(n<3 || n>8 || turned>1 || !dst.empty()) return false;
    ScanLine sides[2][8];
    int count[2]={};
    for(size_t i=0, j=n-1; i<n; j=i++)
    {
        const auto& a=p[j];
        const auto& b=p[i];
        if(a.y==b.y) continue;
        const bool down=a.y<b.y;
        const auto& upper=down ? a : b;
        const auto& lower=down ? b : a;
        ScanLine line;
        if(!line.Set(upper.x,upper.y,lower.x,lower.y)) continue;
        const int side=int(down)^int(turned);
        auto* edges=sides[side];
        int k=count[side]++;
        while(k && edges[k-1].start>line.start)
        {
            edges[k]=edges[k-1];
            --k;
        }
        edges[k]=line;
    }
    if(!count[0] || !count[1]) return false;
    const int first=sides[0][0].start, stop=sides[0][count[0]-1].stop;
    if(first<0 || first!=sides[1][0].start || stop!=sides[1][count[1]-1].stop) return false;
    for(int s=0; s<2; ++s)
        for(int i=1; i<count[s]; ++i)
            if(sides[s][i-1].stop!=sides[s][i].start) return false;

    try { dst.reserve(size_t(stop-first)); }
    catch(const std::bad_alloc&) { return false; }
#ifdef _MFC_VER
    catch(CMemoryException* e) { e->Delete(); return false; }
#endif
    // For a directed fill, the expected opening side comes first.
    // Otherwise a crossing in either order contributes a span.
    auto* firstSide=sides[way<0];
    auto* secondSide=sides[way>=0];
    uint64_t row=(uint64_t(first)<<32)+0x4000000040000000ull;
    for(int y=first; y<stop; )
    {
        const int end=(std::min)(firstSide->stop,secondSide->stop);
        int64_t x0=firstSide->x, x1=secondSide->x;
        const int64_t dx0=firstSide->dx, dx1=secondSide->dx;
        if(!dx0 && !dx1)
        {
            // Vertical sides repeat exactly, including a tied pair.
            int a=int(x0>>16), b=int(x1>>16);
            if(!way && a>b) std::swap(a,b);
            if(a<b)
                for(int i=0; i<end-y; ++i)
                {
                    const uint64_t base=row+(uint64_t(i)<<32);
                    dst.emplace_back(base+a,base+b);
                }
            row+=uint64_t(end-y)<<32;
            y=end;
        }
        else
        {
            for(; y<end; ++y)
            {
                const int a=int(x0>>16), b=int(x1>>16);
                if(a<b) dst.emplace_back(row+a,row+b);
                else if(!way && b<a) dst.emplace_back(row+b,row+a);
                row+=uint64_t(1)<<32;
                x0+=dx0; x1+=dx1;
            }
        }
        firstSide->x=x0; secondSide->x=x1;
        if(y==firstSide->stop) ++firstSide;
        if(y==secondSide->stop) ++secondSide;
    }
    return true;
}
}
