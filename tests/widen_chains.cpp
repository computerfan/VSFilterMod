// Standalone: cl /EHsc /O2 /std:c++17 tests\widen_chains.cpp
// Compare with a full, unpruned union, independently of the reach table.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <random>
#include <utility>
#include <vector>
#include "../src/subtitles/WidenChains.h"
#include "../src/subtitles/WidenReach.h"
#ifdef _M_X64
#include <intrin.h>
#endif

using Span = std::pair<uint64_t,uint64_t>;
using Buffer = std::vector<Span>;
constexpr unsigned Origin = 0x40000000u;

static Buffer reference(const Buffer& src, int height, const size_t* at, const int* pen, int ry)
{
    Buffer result, row;
    for(int y=-ry; y<height+ry; ++y)
    {
        const uint64_t base = uint64_t(Origin+y)<<32;
        row.clear();
        for(int j=(std::max)(0,y-ry); j<=(std::min)(height-1,y+ry); ++j)
        {
            const int w=pen[std::abs(y-j)];
            for(size_t i=at[j]; i<at[j+1]; ++i)
                row.emplace_back(base+uint32_t(src[i].first)-w,base+uint32_t(src[i].second)+w);
        }
        std::sort(row.begin(),row.end());
        for(const auto& s:row)
            if(result.empty() || result.back().second < s.first) result.push_back(s);
            else result.back().second=(std::max)(result.back().second,s.second);
    }
    return result;
}

#ifdef _M_X64
static int connected(vsfm::WidenChains& fast)
{
    std::mt19937 rng(0x579441);
    Buffer actual, src;
    int tested=0;
    for(int test=0; test<260; ++test)
    {
        const int ry=test%13==0 ? 160 : 1+int(rng()%72);
        const int rx=test%17==0 ? 0 : 1+int(rng()%420);
        const int n=(std::max)(128+test%65,4*ry+test%31);
        const unsigned start=test%2 ? 0x7fffffa0u : 0x40000000u;
        std::vector<int> pen(ry+1);
        std::vector<size_t> at(n+1);
        for(int i=0; i<=ry; ++i)
            pen[i]=int(0.5+std::sqrt(float(ry*ry-i*i))*float(rx)/float(ry));
        src.clear();
        for(int i=0; i<n; ++i)
        {
            const uint64_t row=uint64_t(Origin+i)<<32;
            const unsigned left=start+(test%7 ? rng()%104 : 0);
            const unsigned right=test%11 ? left+104+rng()%31 : start+65535-2*rx;
            src.emplace_back(row+left,row+right);
            at[i]=i;
        }
        at[n]=n;
        actual.clear();
        if(!fast.Connected(actual,src,pen.data(),ry)) return 10;
        if(actual!=reference(src,n,at.data(),pen.data(),ry)) return 11;
        ++tested;
    }
    // A growing prefix, an arbitrary plateau and a shrinking suffix.
    // Include a one-sided violation, tails and a pen with equal widths.
    for(int pivot : {0,1,30,31,32,65,128,224,255})
    for(int radius : {1,7,16,47,64})
    {
        const int n=256+pivot%11;
        std::vector<int> pen(radius+1);
        std::vector<size_t> at(n+1);
        for(int i=0;i<=radius;++i) pen[i]=128-i/2;
        src.clear();
        for(int i=0;i<n;++i)
        {
            const uint64_t row=(uint64_t(Origin+i)<<32)+Origin;
            const int delta=std::abs(i-pivot);
            src.emplace_back(row+delta,row+1024-delta+(i==30 ? 17 : 0));
            at[i]=i;
        }
        at[n]=n;
        actual.clear();
        if(!fast.Connected(actual,src,pen.data(),radius) ||
           actual!=reference(src,n,at.data(),pen.data(),radius)) return 41;
        ++tested;
    }
    // Contact at a single endpoint is sufficient. The two distance
    // fields can attain 65535, including an endpoint at UINT32_MAX.
    for(unsigned start : {16u,Origin,UINT32_MAX-65535u+16u})
    {
        int pen[]={16,14,8,0};
        const int n=257;
        std::vector<size_t> at(n+1);
        src.clear();
        for(int i=0; i<n; ++i)
        {
            const uint64_t row=(uint64_t(Origin+i)<<32)+start;
            if(i&1) src.emplace_back(row+1,row+65535-32);
            else src.emplace_back(row,row+1);
            at[i]=i;
        }
        at[n]=n;
        actual.clear();
        if(!fast.Connected(actual,src,pen,3) || actual!=reference(src,n,at.data(),pen,3)) return 12;
        const auto saved=actual;
        if(fast.Connected(actual,src,pen,3) || actual!=saved) return 13;
        ++tested;
    }
    src.clear();
    for(int i=0; i<1025; ++i)
    {
        const uint64_t row=(uint64_t(Origin+i)<<32)+Origin;
        src.emplace_back(row,row+25);
    }
    int pen[]={16,14,8,0};
    auto declines=[&](Buffer v, int radius=3) {
        actual.clear();
        return !fast.Connected(actual,v,pen,radius) && actual.empty();
    };
    auto p=src;
    p[511]=p[510];
    if(!declines(p)) return 14;
    p=src; p[512].first+=26; p[512].second+=27;
    if(!declines(p)) return 15;
    p=src; p[516].second+=uint64_t(1)<<32;
    if(!declines(p)) return 16;
    p=src; p[515].second=p[515].first;
    if(!declines(p)) return 17;
    p=src; p[510].second=p[510].first+65536-32;
    if(!declines(p)) return 18;
    p=src; p[510].first-=Origin;
    if(!declines(p)) return 19;
    p=src; p[513].second=(p[513].first&~uint64_t(UINT32_MAX))+UINT32_MAX;
    if(!declines(p)) return 20;
    p=src; p.front().first=Origin;
    if(!declines(p)) return 21;
    p=src; p.resize(127);
    if(!declines(p) || !declines(src,0) || !declines(src,161)) return 22;
    pen[1]=17;
    if(!declines(src)) return 23;
    pen[1]=-1;
    if(!declines(src)) return 24;
    std::printf("%d connected outlines matched full unions and guarded fallbacks passed\n",tested);
    return 0;
}
#endif



#ifdef _M_X64
static int multichain(vsfm::WidenChains& fast)
{
    int accepted=0;
    Buffer src, got;
    for(int ry:{5,16,31,32,33,64,80,95,96})
        for(int tail=0; tail<32; ++tail)
        {
            const int rx=tail%9 ? 19 : 0;
            const int n=1536+tail;
            std::vector<int> pen(ry+1);
            for(int i=0; i<=ry; ++i)
                pen[i]=int(0.5+std::sqrt(float(ry*ry-i*i))*float(rx)/float(ry));
            std::vector<size_t> at(n+1);
            src.clear();
            // Both fields reach 65535, at either unsigned coordinate
            // boundary. Include short branches and missing rows in one lane.
            const unsigned start=(tail&1 ? UINT32_MAX-65535u : 0)+rx;
            for(int y=0; y<n; ++y)
            {
                at[y]=src.size();
                const uint64_t base=(uint64_t(Origin+y)<<32)+start;
                src.emplace_back(base,base+8);
                if(y>127 && y<=127+tail) src.emplace_back(base+11,base+33);
                if(y==517) src.emplace_back(base+78,base+168);
                if(y!=325 && y!=n-3) src.emplace_back(base+65526-2*rx,base+65535-2*rx);
            }
            at[n]=src.size();
            got.clear();
            if(!fast.Dense(got,src,pen.data(),ry)) return 31;
            if(got!=reference(src,n,at.data(),pen.data(),ry)) return 32;
            ++accepted;
        }
    src.clear();
    // At both size limits. Check expected ends without allocating the
    // full projection table. Use the highest representable output row.
    const int ry=17, n=65536;
    const uint64_t top=uint64_t(UINT32_MAX)-ry-n+1;
    for(int i=0; i<n; ++i)
    {
        const uint64_t base=(top+i)<<32;
        src.emplace_back(base+100,base+120);
        src.emplace_back(base+300,base+320);
    }
    std::vector<int> pen(ry+1);
    for(int i=0; i<=ry; ++i) pen[i]=ry-i;
    got.clear();
    if(!fast.Dense(got,src,pen.data(),ry) || got.size()!=2*(n+2*ry)) return 33;
    for(int i=0; i<n+2*ry; ++i)
    {
        const uint64_t base=(top-ry+i)<<32;
        const int r=(std::min)(ry,(std::min)(i,n+2*ry-1-i));
        if(got[2*i]!=Span(base+100-r,base+120+r) ||
           got[2*i+1]!=Span(base+300-r,base+320+r)) return 34;
    }
    ++accepted;
    const auto saved=got;
    if(fast.Dense(got,src,pen.data(),ry) || got!=saved) return 35;
    got.clear();
    auto declines=[&](int radius) {
        return !fast.Dense(got,src,pen.data(),radius) && got.empty();
    };
    if(!declines(4) || !declines(97)) return 36;
    src.push_back(src.back());
    if(!declines(ry)) return 37;
    src.pop_back();
    src.back().first+=uint64_t(1)<<32;
    if(!declines(ry)) return 38;
    src.resize(4096);
    std::swap(src[512],src[256]);
    if(!declines(ry)) return 39;
    std::swap(src[512],src[256]);
    pen[9]=ry+1;
    if(!declines(ry)) return 40;
    pen[9]=-1;
    if(!declines(ry)) return 41;
    pen[9]=ry-9;
    src[10].first-=100;
    if(!declines(ry)) return 42;
    src[10].first+=100;
    src[10].second=src[10].first+65536-2*ry;
    if(!declines(ry)) return 43;
    src.clear();
    for(int i=0; i<2048; ++i)
    {
        const uint64_t row=(uint64_t(Origin+i)<<32)+(i&1)*100;
        src.emplace_back(row+100,row+120);
        src.emplace_back(row+300,row+320);
    }
    if(!declines(ry)) return 44;
    std::printf("%d multi-chain boundary cases matched full unions or exact envelopes\n",accepted);
    return 0;
}
#endif

int main()
{
#ifdef _M_X64
    int regs[4];
    __cpuid(regs,0);
    if(regs[0]<7) return 77;
    __cpuid(regs,1);
    if((regs[2]&0x18000000)!=0x18000000 || (_xgetbv(0)&6)!=6) return 77;
    __cpuidex(regs,7,0);
    if(!(regs[1]&32)) return 77;
#endif
    vsfm::WidenChains fast;
#ifdef _M_X64
    if(int status=connected(fast)) return status;
    if(int status=multichain(fast)) return status;
    int dense=0;
#endif
    std::mt19937 rng(0x797);
    int hits = 0, declined = 0;
    unsigned long long trials = 0;
    for(int trial=0; trial<180; ++trial)
    {
        const int ry=trial%19==0 ? 160 : 7+int(rng()%68);
        const int rx=trial%7==0 ? 1 : 9+int(rng()%184);
        const int h=190+int(rng()%240);
        const int lanes=trial%6==0 ? 1 : 2+int(rng()%7);
        std::vector<int> widths(ry+1), below;
        for(int i=0; i<=ry; ++i) widths[i]=int(0.5+std::sqrt(float(ry*ry-i*i))*float(rx)/float(ry));
        std::vector<size_t> at(h+1);
        Buffer src;
        const unsigned start=trial%3==0 ? 0x7ffff800u : Origin;
        for(int y=0; y<h; ++y)
        {
            at[y]=src.size();
            if(trial%9==4 && y==h/3) continue;
            const uint64_t base=uint64_t(Origin+y)<<32;
            for(int j=0; j<lanes; ++j)
            {
                if(trial%3==1 && j==1 && y>h/4 && y<h/2) continue;
                const unsigned a=start+300*j+(y%61)+rng()%37;
                unsigned b=a+75+rng()%100;
                if(j==0 && y>h/2 && lanes>=2 && trial%5==0) b=start+300+(y%61);
                if(trial%13==0 && j+1==lanes) b+=68000;
                src.emplace_back(base+a,base+b);
            }
        }
        at[h]=src.size();
        std::vector<int> up(src.size()),down(src.size());
        vsfm::WidenReach(src,at.data(),h,widths.data(),ry,up.data(),down.data(),below);
        long long work=0;
        for(size_t i=0; i<src.size(); ++i) work+=1+up[i]+down[i];
        Buffer got;
#ifdef _M_X64
        if(fast.Dense(got,src,widths.data(),ry))
        {
            if(got!=reference(src,h,at.data(),widths.data(),ry)) return 45;
            ++dense;
            got.clear();
        }
        else if(!got.empty()) return 46;
#endif
        if(!fast.Draw(got,src,widths.data(),ry,up.data(),down.data(),h,work))
        {
            if(!got.empty()) return 2;
            ++declined;
            continue;
        }
        ++hits;
        trials+=src.size()*(2*ry+1);
        if(got!=reference(src,h,at.data(),widths.data(),ry))
        {
            std::fprintf(stderr,"Mismatch at %d (%d rows, %d x %d)\n",trial,h,rx,ry);
            return 1;
        }
    }
    // A four-pixel change in output size can move a border over
    // 512 subrows. Cover the transition and several short branches.
    for(int ry : {511, 512, 513, 576, 769, 1024})
    {
        const int rx = ry*3/4, h = 692;
        std::vector<int> widths(ry+1), below;
        for(int i=0; i<=ry; ++i) widths[i]=int(0.5+std::sqrt(float(ry*ry-i*i))*float(rx)/float(ry));
        std::vector<size_t> at(h+1);
        Buffer src;
        for(int y=0; y<h; ++y)
        {
            at[y]=src.size();
            const uint64_t base = (uint64_t(Origin+y)<<32)+Origin;
            for(int j=0; j<3; ++j)
            {
                if(j==2 && y>200 && y<288) continue;
                const unsigned left=1700*j+(y%7)*13+unsigned(rng()%11);
                src.emplace_back(base+left,base+left+230+unsigned(rng()%91));
            }
        }
        at[h]=src.size();
        std::vector<int> up(src.size()), down(src.size());
        vsfm::WidenReach(src,at.data(),h,widths.data(),ry,up.data(),down.data(),below);
        long long work=0;
        for(size_t i=0; i<src.size(); ++i) work+=1+up[i]+down[i];
        Buffer got;
        if(!fast.Draw(got,src,widths.data(),ry,up.data(),down.data(),h,work) ||
           got!=reference(src,h,at.data(),widths.data(),ry)) return 3;
        ++hits;
        trials+=src.size()*(2*ry+1);
    }
    std::printf("%d exact outlines, %d guarded fallbacks, %llu full projections\n",hits,declined,trials);
#ifdef _M_X64
    std::printf("%d more randomized multi-chain full unions matched\n",dense);
    if(dense<50) return 47;
#endif
    return hits>=90 && declined>=10 ? 0 : 1;
}
