// cl /nologo /std:c++17 /EHsc /O2 /fp:fast tests\gaussian_rows.cpp
#define NOMINMAX
#define DNew new
#include <cstdio>
#include <cstdint>
#include <cstdlib>
#include <random>
#include <vector>
#include <chrono>
#include "../src/subtitles/Blur.h"

namespace {
std::mt19937 rng(18441);
uint64_t covered = 0;
int accepted = 0, other = 0;
using Bytes = std::vector<unsigned char>;
using Fine = std::vector<unsigned short>;
using Bounds = std::vector<int>;

void check(int w, int h, double sigma, int caseId, bool fine = false, int direction = 0)
{
    const int plane = caseId & 1;
    const int pattern = (caseId >> 1) % 8;
    const int guard = 35 + (caseId % 29);
    const size_t area = size_t(w) * h;
    GaussianKernel gaussian(sigma);
    vsfm::BlurKernel ker(gaussian);
    Bytes source(2*area + 2*guard, 0x56);
    Fine levels(fine ? area+2*guard : 0, 0x8ed2);
    Bounds from(h,w), to(h,0);
    for(int y = 0; y < h; ++y)
    {
        if(pattern == 0 || pattern == 1) from[y] = 0, to[y] = w;
        else if(pattern == 2) from[y] = y%31, to[y] = w - ((y*7)%31);
        else if(pattern == 3 && (y == 0 || y == h-1)) from[y] = 0, to[y] = w;
        else if(pattern == 4)
        {
            from[y] = (y & 1) ? w-1 : 0;
            to[y] = from[y]+1;
        }
        else if(pattern == 5 && y == h/2) from[y] = w/2, to[y] = w/2+1;
        else if(pattern >= 6 && (y%11) && (y > 24 || y%9 == 0))
        {
            from[y] = rng()%w;
            to[y] = from[y]+1+rng()%(w-from[y]);
        }
        for(int x = 0; x < w; ++x)
        {
            const size_t z = size_t(y)*w+x;
            const bool active = x >= from[y] && x < to[y];
            const unsigned value = active ? (pattern == 1 ? 255 : rng() & 255) : 0;
            source[guard+2*z+plane] = (unsigned char)value;
            source[guard+2*z+1-plane] = (unsigned char)((x+y*17) ^ 0xa6);
            if(fine) levels[guard+z] = (unsigned short)(active ? rng()%65281 : 0);
        }
    }
    Bytes trial = source;
    Fine precise = levels;
    if(!vsfm::BlurPlane<false>(source.data()+guard,plane,w,h,gaussian,direction,from,to,
                               fine ? levels.data()+guard : nullptr) ||
       !vsfm::BlurPlane(trial.data()+guard,plane,w,h,gaussian,direction,from,to,
                        fine ? precise.data()+guard : nullptr) ||
       trial != source || levels != precise)
    {
        size_t i = 0;
        while(i < trial.size() && source[i] == trial[i]) ++i;
        std::fprintf(stderr,"Mismatch id=%d, %dx%d, sigma=%g, fine=%d, direction=%d, offset=%llu\n",
                     caseId,w,h,sigma,int(fine),direction,(unsigned long long)i);
        std::exit(1);
    }
    covered += area;
    if(!fine && !direction && ker.r >= 1 && ker.r <= 63 && w >= 128 && area >= 65536) ++accepted;
    else ++other;
}

void speed()
{
    // Serial to permit an isolated kernel comparison. No cache of finished images.
    const int w=3417, h=796;
    Bounds low(h,17), high(h,w-18);
    Bytes original(2*w*h);
    for(int y=0;y<h;++y)
        for(int x=17; x<w-18; ++x)
            original[2*(y*w+x)]=(unsigned char)rng();
    for(double sigma : {2.2, 4.3, 6.1, 8., 12., 18., 32., 40.})
    {
        GaussianKernel f(sigma);
        for(int j=0;j<6;++j) for(int k=0;k<2;++k)
        {
            Bytes v=original;
            bool use = (k ^ (j&1)) != 0;
            auto t = std::chrono::steady_clock::now();
            if(!(use ? vsfm::BlurPlane(v.data(),0,w,h,f,0,low,high,nullptr) :
                        vsfm::BlurPlane<false>(v.data(),0,w,h,f,0,low,high,nullptr))) std::abort();
            double ms = std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-t).count();
            std::printf("sigma=%.1f round=%d packed=%d ms=%.5f check=%u\n",sigma,j,int(use),ms,(unsigned)v[w*h+13]);
        }
    }
}
}

int main(int argc, char** argv)
{
    if(!vsfm::HasAVX2()) return 77;
    vsfm::ActiveRenders()=vsfm::CpuCount()+1;
    if(argc==2 && std::strcmp(argv[1],"--speed")==0) { speed();return 0; }
    int id=0;
    for(double sigma : {.5,1.,1.9,2.71,3.2,4.,5.2,5.7,6.,7.75,8.5,10.,12.5,18.,26.,32.,41.5,42.,43.,60.})
        for(int extra=0;extra<32;++extra)
        {
            const int w=(extra==0 ? 512 : extra==1 ? 127 : 512+extra);
            check(w,128+int(rng()%113),sigma,id++);
        }
    for(int i=0; i<48; ++i)
    {
        const int w = i<12 ? 8191 : i<24 ? 3271 : 128+i;
        check(w,95+int(rng()%33),i%3==0 ? 7.4 : 41.5,id++);
    }
    for(int i=0; i<36; ++i)
        check(591,161,9.25,id++,i%3==0,i%3);
    vsfm::ActiveRenders()=1;
    for(int i=0; i<48; ++i)
        check(1531+i,227+i, i%3==0 ? 4.2 : 11.4,id++);
    std::printf("gaussian rows %d packed, %d fallback, %llu pixels and both guards matched\n",
                accepted,other,(unsigned long long)covered);
    return accepted < 384 || other == 0;
}
