// cl /nologo /EHsc /O2 /std:c++17 tests\dual_coverage.cpp
#include "../src/subtitles/SpanCoverage.h"
#include "../src/subtitles/DualCoverage.h"
#include <cstdio>
#include <cstdlib>
#include <intrin.h>
#include <random>
#include <utility>
#include <vector>
#include <chrono>

namespace {
using Buffer = std::vector<std::pair<uint64_t,uint64_t>>;
using Bytes = std::vector<unsigned char>;
constexpr unsigned origin = 0x40000000;
constexpr int guard = 35;
unsigned long long count = 0;
std::mt19937 rng(740627);

bool hasAvx2()
{
    int f[4];
    __cpuid(f,0);
    if(f[0] < 7) return false;
    __cpuid(f,1);
    if((f[2] & 0x18000000) != 0x18000000 || (_xgetbv(0)&6) != 6) return false;
    __cpuidex(f,7,0);
    return (f[1]&32)!=0;
}

void test(int w, int h, int id, bool speed = false)
{
    const size_t bytes = 2*size_t(w)*h;
    const int lead = guard + id%32;
    Bytes expected(bytes+lead+guard,0xca), actual(expected);
    const unsigned dx = rng()%256, dy = rng()%256;
    Buffer shape[2];
    for(int plane=0; plane<2; ++plane)
    {
        if(!speed && (id%19 == plane || id%41 == 2)) continue;
        for(int y=0; y<8*h; ++y)
        {
            if(id%9 && (rng()%9==0 || y < id%7)) continue;
            const uint64_t row = uint64_t(origin+y-dy) << 32;
            const int stop = 8*w;
            int x = 0;
            while(x < stop)
            {
                const int step = speed ? w/3 : w>128 ? 173 : 19;
                const int len = speed ? w : w>128 ? 904 : 53;
                const int a = id%13 ? (std::min)(stop-1,x+int(rng()%step)) : x;
                const int b = id%5 ? (std::min)(stop,a+1+int(rng()%len)) : stop;
                shape[plane].emplace_back(row|(origin+a-dx),row|(origin+b-dx));
                x=b;
                if(!speed && id%4==3 && rng()%3==0) break;
            }
        }
    }
    using Bound = std::vector<int>;
    Bound lo[2],hi[2],u[2],v[2];
    for(int k=0; k<2; ++k)
    {
        u[k].assign(h+1,-1);
        v[k]=u[k];lo[k]=u[k];hi[k]=u[k];
    }
    auto reference=[&]
    {
        unsigned char* base=expected.data()+lead;
        std::memset(base,0,bytes);
        for(int k=0; k<2; ++k)
        {
            std::fill_n(lo[k].data(),h,w);
            std::fill_n(hi[k].data(),h,0);
            vsfm::AccumulatePlane(base+k,w,lo[k].data(),hi[k].data(),shape[k],dx,dy);
        }
        for(int y=0; y<h; ++y)
            vsfm::ResolveCoverage(base+2*size_t(y)*w,(std::min)(lo[0][y],lo[1][y]),
                                  (std::max)(hi[0][y],hi[1][y]),w);
    };
    auto candidate=[&]
    {
        if(!vsfm::dual_coverage::paint(actual.data()+lead,w,h,u[0].data(),v[0].data(),
           u[1].data(),v[1].data(),shape[0],shape[1],dx,dy)) std::exit(4);
    };
    reference();
    candidate();
    if(expected != actual || lo[0]!=u[0] || lo[1]!=u[1] || hi[0]!=v[0] || hi[1]!=v[1])
    {
        std::fprintf(stderr,"Difference in trial %d (%dx%d)\n",id,w,h);
        std::exit(5);
    }
    count+=bytes/2;
    if(speed)
    {
        for(int r=0;r<10;++r)for(int k=0;k<2;++k)
        {
            const bool test = (k ^ (r&1)) != 0;
            auto start=std::chrono::steady_clock::now();
            if(test) candidate(); else reference();
            const double ms=std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-start).count();
            if(expected!=actual) std::exit(6);
            std::printf("width=%d height=%d dual=%d round=%d ms=%.6f\n",w,h,int(test),r,ms);
        }
    }
}
}
int main(int argc, char** argv)
{
    if(!hasAvx2()) return 77;
    if(argc==2 && std::strcmp(argv[1],"--speed")==0)
    {
        test(661,699,3,true);test(1155,1257,7,true);test(2213,706,9,true);test(3974,1577,31,true);
        return 0;
    }
    for(int i=0;i<5000;++i)
    {
        int w = i<950 ? 4096 - i%74 : 1+i%257;
        test(w,1+rng()%12,i);
    }
    unsigned char dst[64]={};
    int lo[2],hi[2];
    uint64_t base=(uint64_t(origin)<<32)|origin;
    Buffer a,b{{base,base+257}};
    auto bad=[&](int w){return vsfm::dual_coverage::paint(dst,w,1,lo,hi,lo+1,hi+1,a,b,0,0);};
    if(bad(32) || bad(4097) || bad(0)) return 7;
    b[0].first += uint64_t(9)<<32;
    if(bad(32)) return 8;
    std::printf("5000 pairs of masks, %llu pixels, both plane bounds and guards matched, 4 rejected\n",count);
}
