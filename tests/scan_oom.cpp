// Standalone release build only. Override allocation in this executable,
// never in the player. Fail one allocation at a time, then try again.
#include "../src/subtitles/ScanMemo.h"
#include "../src/subtitles/ScanSides.h"
#include "../src/subtitles/WidenMemo.h"
#include "../src/subtitles/WidenChains.h"
#include <cstdio>
#include <cstdlib>
#ifdef _M_X64
#include <intrin.h>
#endif

using Buffer=std::vector<std::pair<uint64_t,uint64_t>>;
struct Point { int x,y; };
static thread_local int fail=-1;

void* operator new(size_t n)
{
    if(fail>=0 && !fail--) throw std::bad_alloc();
    if(void* p=std::malloc(n ? n : 1)) return p;
    throw std::bad_alloc();
}
void* operator new[](size_t n) { return ::operator new(n); }
void operator delete(void* p) noexcept { std::free(p); }
void operator delete[](void* p) noexcept { std::free(p); }
void operator delete(void* p,size_t) noexcept { std::free(p); }
void operator delete[](void* p,size_t) noexcept { std::free(p); }

int main()
{
    unsigned char types[16]={};
    Point p[16]={};
    std::vector<unsigned char> turns={1,0,1};
    Buffer in(320,{10,31}), out(338,{2,39});
    bool admit=false;
    int scans=0, widths=0, reads=0, connected=0, dense=0;
    for(int i=0; i<=32; ++i)
    {
        vsfm::ScanMemo<Point,Buffer> table;
        p[3].x=100;
        table.Keep(types,p,16,out,-1,&turns);
        auto old=table.Find(types,p,16,admit,-1,&turns);
        if(!old || *old!=out) return 1;
        p[3].x=101;
        fail=i;
        table.Keep(types,p,16,in,-1,&turns);
        const bool refused=fail<0;
        fail=0; // Neither a hit nor a miss can allocate.
        auto found=table.Find(types,p,16,admit,-1,&turns);
        p[3].x=100;
        auto saved=table.Find(types,p,16,admit,-1,&turns);
        if(fail || saved!=old || *saved!=out || bool(found)==refused) return 2;
        fail=-1;
        if(!refused)
        {
            if(*found!=in) return 3;
            break;
        }
        p[3].x=101;
        table.Keep(types,p,16,in,-1,&turns);
        auto retry=table.Find(types,p,16,admit,-1,&turns);
        if(!retry || *retry!=in) return 4;
        ++scans;
    }
    const auto shared=std::make_shared<const Buffer>(in);
    for(int owner=0; owner<2; ++owner)
    {
        const auto ptr=owner ? shared : std::shared_ptr<const Buffer>{};
        for(int i=0; i<=32; ++i)
        {
            vsfm::WidenMemo<Buffer> table;
            table.Keep(*shared,13,9,in,ptr);
            fail=i;
            table.Keep(*shared,12,9,out,ptr);
            const bool refused=fail<0;
            fail=-1;
            Buffer b;
            if(table.Find(*shared,12,9,b,admit,ptr)==refused) return 5;
            if(!refused)
            {
                if(b!=out) return 6;
                break;
            }
            if(!b.empty() || !table.Find(*shared,13,9,b,admit,ptr) || b!=in) return 7;
            table.Keep(*shared,12,9,out,ptr);
            Buffer retry;
            fail=0;
            if(table.Find(*shared,12,9,retry,admit,ptr) || fail>=0 || !retry.empty()) return 8;
            if(!table.Find(*shared,12,9,retry,admit,ptr) || retry!=out) return 9;
            ++widths; ++reads;
        }
    }
    if(scans<5 || scans>32 || widths<4 || widths>64) return 10;
    Point box[]={{0,0},{160,0},{160,800},{0,800}};
    Buffer straight;
    fail=0;
    if(vsfm::ScanSides(straight,box,4,0,0) || fail>=0 || !straight.empty()) return 21;
    if(!vsfm::ScanSides(straight,box,4,0,0) || straight.size()!=100) return 22;
#ifdef _M_X64
    int regs[4];
    __cpuid(regs,0);
    if(regs[0]<7) return 77;
    __cpuid(regs,1);
    if((regs[2]&0x18000000)!=0x18000000 || (_xgetbv(0)&6)!=6) return 77;
    __cpuidex(regs,7,0);
    if(!(regs[1]&32)) return 77;
    Buffer src, expected;
    int pen[]={8,7,5,0};
    for(unsigned y=0; y<320; ++y)
    {
        const uint64_t row=uint64_t(200+y)<<32;
        src.emplace_back(row+10,row+31);
    }
    if(!vsfm::WidenChains{}.Connected(expected,src,pen,3) || expected.size()!=326) return 11;
    for(int i=0; i<=32; ++i)
    {
        vsfm::WidenChains fast;
        Buffer got;
        fail=i;
        const bool success=fast.Connected(got,src,pen,3);
        const bool refused=fail<0;
        fail=-1;
        if(success==refused) return 12;
        if(success)
        {
            if(got!=expected) return 13;
            break;
        }
        if(!got.empty() || !fast.Connected(got,src,pen,3) || got!=expected) return 14;
        ++connected;
    }
    if(connected<3 || connected>32) return 15;
    src.clear();
    for(unsigned y=0; y<320; ++y)
    {
        const uint64_t row=uint64_t(100+y)<<32;
        src.emplace_back(row+100,row+130);
        src.emplace_back(row+300,row+330);
    }
    std::vector<int> brush(33);
    for(int d=0; d<=32; ++d) brush[d]=32-d;
    expected.clear();
    if(!vsfm::WidenChains{}.Dense(expected,src,brush.data(),32) || expected.size()!=768) return 16;
    for(int i=0; i<=32; ++i)
    {
        vsfm::WidenChains fast;
        Buffer got;
        fail=i;
        const bool success=fast.Dense(got,src,brush.data(),32);
        const bool refused=fail<0;
        fail=-1;
        if(success==refused) return 17;
        if(success)
        {
            if(got!=expected) return 18;
            break;
        }
        if(!got.empty() || !fast.Dense(got,src,brush.data(),32) || got!=expected) return 19;
        ++dense;
    }
    if(dense<7 || dense>32) return 20;
#endif
    std::printf("recovered from %d scan writes, %d width writes, %d width reads, one paired scan, %d connected and %d dense failures\n",
                scans,widths,reads,connected,dense);
    return 0;
}
