#include "../platform/Compat.h"
#include "../../subtitles/SpanCoverage.h"

#include <algorithm>
#include <cstdio>
#include <random>
#include <vector>

// Directly count subpixels as an oracle. Exercise an arbitrary unaligned
// start, contiguous spans, zero rows, both planes and no right padding.
int main()
{
    std::mt19937 rng(6679);
    for(int pass=0; pass<512; ++pass)
    {
        const int width=1+rng()%1024, height=1+rng()%17;
        const int dx=rng()%65, dy=rng()%65, plane=pass&1;
        std::vector<std::pair<uint64_t,uint64_t>> spans;
        std::vector<int> lo(height,width), hi(height), from=lo, to=hi;
        std::vector<unsigned char> actual(2*width*height), expected=actual;
        for(int y=0; y<8*height; ++y)
        {
            if((y/8)%5==3 || rng()%7==0) continue;
            const uint64_t pos=(uint64_t(y+0x40000000-dy)<<32)+0x40000000-dx;
            for(int a=rng()%32; a<width*8;)
            {
                const int b=(std::min)(width*8,a+1+int(rng()%145));
                spans.emplace_back(pos+a,pos+b);
                lo[y/8]=(std::min)(lo[y/8], a/8);
                hi[y/8]=(std::max)(hi[y/8], (b+7)/8);
                for(int x=a; x<b; ++x) ++expected[2*(width*(y/8)+x/8)+plane];
                a=b+rng()%37;
            }
        }
        vsfm::AccumulatePlane(actual.data()+plane,width,from.data(),to.data(),spans,dx,dy);
        if(lo!=from || hi!=to) return 2;
        for(int y=0; y<height; ++y)
            vsfm::ResolveCoverage(actual.data()+2*width*y,from[y],to[y],width);
        for(auto& c : expected) c=(unsigned char)((c*255+32)>>6);
        if(actual!=expected) return 3;
    }
    for(int width = 1; width <= 513; ++width)
    for(int pass = 0; pass < 24; ++pass)
    {
        const int prefix = 1 + rng()%31;
        std::vector<unsigned char> buffer(prefix + 2*width + 33, 0xab);
        std::fill_n(buffer.data()+prefix, 2*width, 0);
        auto reference = buffer;
        int lo = width, hi = 0;
        for(int c = 0; c < 2; ++c)
        for(int row = 0; row < 8; ++row)
        {
            if(pass == c || pass == 2) continue;
            for(int a = pass == 3 ? 0 : int(rng()%31); a < width*8;)
            {
                const int b = pass == 3 ? width*8 : (std::min)(width*8, a+1+int(rng()%137));
                const int first = a/8, last = (b-1)/8;
                lo = (std::min)(lo, first);
                hi = (std::max)(hi, last+1);
                vsfm::AccumulateSpan(buffer.data()+prefix+2*first+c, first, last, a, b, width);
                for(int x = a; x < b; ++x) ++reference[prefix+2*(x/8)+c];
                a = b + int(rng()%45);
            }
        }
        auto counts = buffer;
        for(int x=0; x<width; ++x) counts[prefix+2*x+1]=reference[prefix+2*x+1];
        vsfm::ResolveCoverage<true>(counts.data()+prefix, lo, hi, width);
        vsfm::ResolveCoverage(buffer.data()+prefix, lo, hi, width);
        for(int i = prefix; i < prefix+2*width; ++i)
            reference[i] = (unsigned char)((reference[i]*255+32) >> 6);
        if(buffer != reference || counts != reference)
        {
            fprintf(stderr,"Coverage mismatch at width %d pass %d\n", width, pass);
            return 1;
        }
    }
    return 0;
}
