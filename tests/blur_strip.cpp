// Standalone AVX2 regression test, built with cl /O2 /EHsc /fp:fast.
// The generic two-pass kernel is the oracle, including intermediate rounding.
#define NOMINMAX
#define DNew new
#include <cstdio>
#include <random>
#include "../src/subtitles/Blur.h"

int main()
{
    if(!vsfm::HasAVX2()) return 77;
    std::mt19937 gen(758136);
    const double sigmas[] = {.5, 1.5, 2, 3, 3.5};
    int compared = 0, shortRows = 0;
    for(double sigma : sigmas)
    {
        GaussianKernel kernel(sigma);
        for(int w=kernel.width; w<=56; ++w)
            for(int i=0; i<512; ++i)
            {
                const int plane = i & 1;
                const int h = kernel.width + gen()%(49-kernel.width);
                const int span = 1+gen()%(std::min)(w,30);
                const int left = i%3==0 ? 0 : i%3==1 ? w-span : gen()%(w-span+1);
                const int right = left+span;
                const int top = i%5==0 ? 0 : gen()%h;
                const int bottom = i%7==0 ? h : top+1+gen()%(h-top);
                std::vector<unsigned char> a(2*w*h+64, 197);
                std::vector<int> from(h,w), to(h,w);
                for(int y=0; y<h; ++y)
                {
                    if(y>=top && y<bottom) { from[y]=left; to[y]=right; }
                    for(int x=0; x<w; ++x)
                    {
                        unsigned char* p = a.data()+32+2*(y*w+x);
                        p[1-plane] = (unsigned char)gen();
                        p[plane] = x>=from[y] && x<to[y] ? (unsigned char)gen() : 0;
                    }
                }
                auto b = a;
                // For a single vector the renderer passes the whole stamp.
                // Leave the other plane and the bytes past the final row dirty.
                const bool full = w <= 16;
                if(!vsfm::BlurNarrowStamp(a.data()+32,plane,w,h,kernel,
                                           full ? 0 : left,full ? w : right,
                                           full ? 0 : top,full ? h : bottom)) continue;
                if(w < 16) ++shortRows;
                if(!vsfm::BlurStamp(b.data()+32,plane,w,h,kernel,from,to) || a!=b)
                {
                    std::fprintf(stderr,"Mismatch at %dx%d plane %d sigma %g bounds %d %d %d %d\n",
                                 w,h,plane,sigma,left,top,right,bottom);
                    return 1;
                }
                ++compared;
            }
    }
    std::printf("%d matching masks and guard bytes, %d with short rows\n",compared,shortRows);
    return compared < 50000 || shortRows == 0;
}
