// Standalone: cl /EHsc /O2 /std:c++17 tests\scan_sides.cpp
#include "../src/subtitles/ScanSides.h"
#include <vector>
#include <array>
#include <utility>
#include <cstdio>
#include <random>
using Buffer=std::vector<std::pair<uint64_t,uint64_t>>;
struct Point { int x,y; };

// Independent version of the original edge loop, including slope
// quantization, winding, coincident crossings and implicit closure.
struct Row { std::array<int,8> edges; int n=0; };
static std::vector<Row> reference(const Point* path, size_t n, int turn)
{
    std::vector<Row> rows;
    for(size_t i=0; i<n; ++i)
    {
        auto a=path[i], b=path[(i+1)%n];
        if(a.y==b.y) continue;
        const int down=b.y>a.y;
        if(!down) std::swap(a,b);
        const int y=((a.y+3)&~7)+4;
        const int first=y>>3, last=(b.y-5)>>3;
        if(first>last) continue;
        if(rows.size()<=size_t(last)) rows.resize(last+1);
        const int64_t slope=int64_t(b.x-a.x)*65536/(b.y-a.y);
        int64_t x=int64_t(a.x)*8192+((slope*(y-a.y))>>3);
        for(int k=first; k<=last; ++k)
        {
            Row& r=rows[k];
            r.edges[r.n++]=2*int((x+32768)>>16)+(down^turn);
            x+=slope;
        }
    }
    for(auto& r:rows) std::sort(r.edges.begin(),r.edges.begin()+r.n);
    return rows;
}

static int accepted=0, declined=0;
static bool compare(const Point* path, size_t n, int turn)
{
    const auto rows=reference(path,n,turn);
    bool paired=false;
    for(const auto& r:rows)
    {
        if(r.n>2) { paired=false; break; }
        paired |= r.n==2;
    }
    for(int way : {0,1,-1})
    {
        Buffer got;
        if(!vsfm::ScanSides(got,path,n,way,turn))
        {
            if(paired || !got.empty()) return false;
            ++declined;
            continue;
        }
        if(!paired) return false;
        size_t at=0;
        for(size_t i=0; i<rows.size(); ++i)
        {
            const Row& r=rows[i];
            const uint64_t row=(uint64_t(i)<<32)+0x4000000040000000ull;
            int count=0, first=0;
            for(int j=0; j<r.n; ++j)
            {
                const int x=r.edges[j];
                const int delta=(x&1) ? -1 : 1;
                if(!count) first=x>>1;
                count+=delta;
                if(!count && (!way || delta*way<0) && first<x/2)
                {
                    if(at>=got.size() || got[at++]!=std::make_pair(row+first,row+x/2)) return false;
                }
            }
        }
        if(at!=got.size()) return false;
        ++accepted;
    }
    return true;
}

int main()
{
    Point shape[8]={};
    std::mt19937 gen(0xb08eab9);
    for(int k=0; k<16384; ++k)
    {
        const int n=3+gen()%6;
        for(int i=0; i<n; ++i)
        {
            const int x=int(gen()%(k%13==1 ? (1u<<30) : 4096u));
            const int y=int(gen()%(k%23==5 ? 17 : 1024));
            shape[i]={x,y};
        }
        if(k%3==0) std::sort(shape,shape+n,[](Point a,Point b){return a.y<b.y;});
        if(k%5==0) shape[n-1]=shape[0];
        if(!compare(shape,n,k&1)) return 1;
    }
    for(int phase=0; phase<4096; ++phase)
    {
        const int left=phase&7, right=1024+((phase>>3)&7);
        const int top=(phase>>6)&7, bottom=1017+((phase>>9)&7);
        Point box[]={{left,top},{right,top},{right,bottom},{left,bottom}};
        if(!compare(box,4,phase&1)) return 2;
        std::swap(box[1],box[2]);
        if(!compare(box,4,(phase>>1)&1)) return 3;
    }
    Point split[]={{0,0},{32,150},{64,80},{128,160},{132,0}};
    Buffer dst;
    if(vsfm::ScanSides(dst,split,5,0,0) || !dst.empty()) return 4;
    if(vsfm::ScanSides(dst,split,3,0,2) || vsfm::ScanSides(dst,split,2,0,0) ||
       vsfm::ScanSides(dst,split,9,0,0)) return 5;
    dst.emplace_back(1,2);
    if(vsfm::ScanSides(dst,split,3,0,0) || dst.size()!=1 || dst[0].first!=1 || dst[0].second!=2) return 6;
    std::printf("%d paired paths matched winding, %d fallbacks preserved the output\n",accepted,declined);
    return accepted>=30000 && declined>=1000 ? 0 : 7;
}
