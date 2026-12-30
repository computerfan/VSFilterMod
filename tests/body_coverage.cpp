// cl /nologo /O2 /EHsc /std:c++17 tests\body_coverage.cpp
#define VSFM_TEST_TEXT_MASK
#include "../src/subtitles/WebTextMask.h"
#include "../src/subtitles/BodyCoverage.h"
#include "../src/subtitles/BodyPhases.h"
#include "../src/subtitles/ScanMemo.h"
#include "../src/subtitles/SpanCoverage.h"
#include <cstdio>
#include <cstdlib>
#include <random>
#include <utility>
#include <vector>

using Buffer = std::vector<std::pair<uint64_t,uint64_t>>;
// Compare four-byte intervals with sorted uncompressed winding fills.
// Exercise the previous permutation, nested loops, ties and empty rows.
static bool shortRows()
{
    std::mt19937 rng(423573);
    std::vector<int> keys;
    std::vector<size_t> ends;
    std::vector<uint32_t> rows;
    for(int test=0;test<192;++test)
    {
        const int width=test%7 ? 45+int(rng()%216) : 2048;
        const int height=131+int(rng()%82);
        const int way=test/64-1;
        const unsigned dx=test&7, dy=(test>>3)&7;
        const int h=(height+int(dy)+7)/8+1;
        const int limit=width*8-int(dx);
        keys.clear(); ends.clear(); rows.clear();
        Buffer ref;
        for(int y=0;y<height;++y)
        {
            const size_t first=keys.size();
            if(y%11<=3)
                for(int j=11;j>=0;--j)
                {
                    keys.push_back((j*18+17)*2+1);
                    keys.push_back((j*18+1)*2);
                }
            else if(y%11)
                for(int j=int(rng()%9);j;--j)
                {
                    const int a=int(rng()%(limit+1)), b=j==2 ? a : int(rng()%(limit+1));
                    keys.push_back(a*2);
                    keys.push_back(b*2+1);
                }
            ends.push_back(keys.size());
            std::vector<int> sorted(keys.begin()+first,keys.end());
            std::sort(sorted.begin(),sorted.end());
            const uint64_t base=(uint64_t(y)<<32)+0x4000000040000000ull;
            int winding=0, x=0;
            for(int q:sorted)
            {
                if(!winding) x=q>>1;
                int sign=q&1 ? -1 : 1;
                winding+=sign;
                if(!winding && (!way || sign*way<0) && x<(q>>1))
                    ref.emplace_back(base+x,base+(q>>1));
            }
        }
        if(!vsfm::ShortRows(keys.data(),ends.data(),height,way,rows) ||
           rows[0]!=unsigned(height)+1 || rows[height]!=rows.size() ||
           rows.size()-rows[0]!=ref.size()) return false;
        size_t at=0;
        for(int y=0;y<height;++y)
        {
            if(rows[y]>rows[y+1] || rows[y+1]>rows.size()) return false;
            const uint64_t base=(uint64_t(y)<<32)+0x4000000040000000ull;
            for(unsigned i=rows[y];i<rows[y+1];++i)
            {
                const uint32_t p=rows[i];
                if(at>=ref.size() || ref[at].first!=base+(p&65535) ||
                   ref[at].second!=base+(p>>16)) return false;
                ++at;
            }
        }
        std::vector<unsigned char> a(size_t(width)*h+74,0xad), b(a);
        if(!vsfm::BodyCoverage<false,true>(a.data()+37,width,h,nullptr,nullptr,ref,dx,dy) ||
           !vsfm::ShortBody(b.data()+37,width,h,rows.data(),dx,dy) || a!=b) return false;
    }
    // A legal 16-bit endpoint is fine. A value one unit larger must
    // fail the whole tape, including a row that took PairOrder.
    keys.clear(); ends.clear();
    for(int y=0;y<128;++y)
    {
        for(int j=0;j<5;++j)
        {
            keys.push_back(2*j*24);
            keys.push_back(2*(j==4 ? 65535 : j*24+10)+1);
        }
        ends.push_back(keys.size());
    }
    if(!vsfm::ShortRows(keys.data(),ends.data(),128,0,rows)) return false;
    unsigned char p[256]={};
    if(vsfm::ShortBody(p,8,16,rows.data(),0,0)) return false;
    keys.back()+=2;
    return !vsfm::ShortRows(keys.data(),ends.data(),128,0,rows) && rows.empty();
}

// A moving fill has a complete pair on every return. Exercise every
// horizontal phase transition in both directions, changing pitch by one
// pixel, and compare with fresh coverage from full 64-bit intervals.
static bool movingRows()
{
    constexpr int narrow=1024, lines=1634, h=((lines+14)>>3)+1, guard=37;
    constexpr size_t cap=size_t(narrow+1)*h*2;
    std::mt19937 random(537731);
    Buffer spans;
    for(int y=0;y<lines;++y)
    {
        if(y%13==0) continue;
        const uint64_t row=(uint64_t(y)<<32)+0x4000000040000000ull;
        for(int j=0;j<8;++j)
        {
            const unsigned a=j*1024+(y%9)*2+random()%7;
            const unsigned b=j==7 ? 8*narrow-8 : a+1+(j%2)*473+random()%7;
            spans.emplace_back(row+a,row+b);
        }
    }
    using Plan=vsfm::BodyPhases;
    using Bytes=std::vector<uint8_t>;
    std::vector<uint32_t> rows;
    if(!Plan::Compact(spans,narrow,lines,rows)) return false;
    size_t point=0;
    for(int y=0;y<lines;++y)
    {
        const uint64_t row=(uint64_t(y)<<32)+0x4000000040000000ull;
        for(unsigned i=rows[y];i<rows[y+1];++i)
        {
            const auto v=rows[i];
            if(point>=spans.size() || spans[point].first!=row+(v&65535) ||
               spans[point].second!=row+(v>>16)) return false;
            ++point;
        }
    }
    if(point!=spans.size()) return false;
    for(int dy=0;dy<8;++dy)
    {
        auto plan=Plan::Build(rows,narrow,h,dy);
        if(!plan) return false;
        auto width=[&](int dx){return narrow+((dx+dy)>>3);};
        Bytes want[8];
        for(int dx=0;dx<8;++dx)
        {
            const int w=width(dx), phase=dx+dy*8;
            Bytes pair(size_t(2)*w*h+2*guard,0xac);
            want[dx]=pair;
            if(!vsfm::BodyCoverage<false>(want[dx].data()+guard,w,h,nullptr,nullptr,spans,dx,dy) ||
               !vsfm::ShortBody<false>(pair.data()+guard,w,h,rows.data(),dx,dy) ||
               pair!=want[dx] || plan->Ready(1,width(0),h,phase,w)) return false;
            plan->Keep(phase,w,h,pair.data()+guard,dx+1);
            if(plan->Ready(0,w,h,phase,w) || plan->Ready(9,w,h,phase,w) ||
               plan->Ready(dx+1,w,h,phase^8,w) || plan->Ready(dx+1,w,h,phase,w+1) ||
               plan->Ready(dx+1,w+1,h,phase,w) || plan->Ready(dx+1,w,h+1,phase,w)) return false;
        }
        auto check=[&]() {
            Bytes got(cap+2*guard,0xac);
            for(int a=0;a<8;++a) for(int b=0;b<8;++b)
            {
                const int phase=b+dy*8;
                auto* dst=got.data()+guard;
                std::memcpy(dst,want[a].data()+guard,2*width(a)*h);
                if(!plan->Ready(a+1,width(a),h,phase,width(b)) ||
                   plan->Apply(dst,width(a),phase,width(b))!=uint64_t(b+1) ||
                   std::memcmp(dst,want[b].data()+guard,2*width(b)*h)) return false;
                for(int j=0;j<guard;++j) if(got[j]!=0xac || got[guard+cap+j]!=0xac) return false;
            }
            return true;
        };
        if(!check()) return false;
        // The first upload must work without sampling any previous pair.
        plan.reset();
        plan=Plan::Build(rows,narrow,h,dy);
        if(!plan) return false;
        const int units=(narrow-2)*8+dy+1;
        uint64_t ids=0;
        auto next=[&] { return ++ids; };
        Bytes first(want[dy].size(),0xac);
        auto put=[&](int w) { return plan->Prime(rows,units,next,first.data()+guard,9*dy,w,h); };
        if(put(width(dy)-1) || put(width(dy))!=uint64_t(dy+1) || put(width(dy)) ||
           first!=want[dy]) return false;
        if(ids!=8) return false;
        if(!check()) return false;
    }
    rows.clear();
    const auto saved=spans[1];
    spans[1]=spans[0];
    if(Plan::Compact(spans,narrow,lines,rows) || !rows.empty()) return false;
    spans[1]=saved;
    std::swap(spans.front(),spans.back());
    if(Plan::Compact(spans,narrow,lines,rows) || !rows.empty()) return false;
    std::swap(spans.front(),spans.back());
    ++spans.back().second;
    return !Plan::Compact(spans,narrow,lines,rows) && rows.empty();
}

int main()
{
    if(!shortRows()) return 18;
    if(!movingRows()) return 19;
    std::mt19937 rng(237358);
    unsigned long long checked = 0;
    constexpr uint32_t origin = 0x40000000;
    constexpr int pad = 37;
    for(int trial = 0; trial < 4800; ++trial)
    {
        const int w = trial < 819 ? 8192 - trial%71 : (trial%137)+1;
        const int h = 1 + int(rng()%11);
        const unsigned dx = rng()%128, dy = rng()%128;
        const size_t size = 2 * size_t(w) * h;
        Buffer spans;
        for(int y=0; y<8*h; ++y)
        {
            const uint64_t base = uint64_t(origin + y - dy)<<32;
            if(rng()%10 == 0) continue;
            const int limit = 8*w;
            for(int at=0; at<limit;)
            {
                const int a = (std::min)(limit-1, at + int(rng()%(w>=256?121:13)));
                const int b = trial%5==0 ? limit : (std::min)(limit,a+1+int(rng()%(w>=256?733:35)));
                spans.emplace_back(base|(origin+a-dx), base|(origin+b-dx));
                at = b;
            }
        }
        std::vector<unsigned char> got(size+2*pad,0xad), want(got);
        std::fill_n(want.data()+pad,size,0);
        std::vector<int> lo(h+1,-1), hi(h+1,-1), from(lo), to(hi);
        std::fill_n(lo.data(),h,w);
        std::fill_n(hi.data(),h,0);
        vsfm::AccumulatePlane(want.data()+pad,w,lo.data(),hi.data(),spans,dx,dy);
        for(int y=0; y<h; ++y)
            vsfm::ResolveCoverage(want.data()+pad+2*size_t(w)*y,lo[y],hi[y],w);
        if(!vsfm::BodyCoverage(got.data()+pad,w,h,from.data(),to.data(),spans,dx,dy) ||
           got!=want || lo!=from || hi!=to)
        {
            std::fprintf(stderr,"trial %d at %d x %d\n", trial,w,h);
            return 1;
        }
        std::fill(got.begin(),got.end(),0xad);
        if(!vsfm::BodyCoverage<false>(got.data()+pad,w,h,nullptr,nullptr,spans,dx,dy) ||
           got!=want) return 5;
        std::fill(got.begin(),got.end(),0xad);
        unsigned char* ink=got.data()+pad;
        if(!vsfm::BodyCoverage<false,true>(ink,w,h,nullptr,nullptr,spans,dx,dy)) return 6;
        for(size_t i=0;i<size/2;++i) if(ink[i]!=want[pad+2*i]) return 7;
        for(size_t i=size/2;i<size+pad;++i) if(ink[i]!=0xad) return 8;
        struct Word { const void* word; };
        struct Piece {
            const unsigned char* coverage;
            int w,h,offset,step;
            bool body,rim;
        };
        using Table=vsfm::WebTextMask;
        const int x=w/5,y=h/3, off=2*(x+y*w);
        const Piece p{ink+off,w-x,h-y,off,2*w,true,false};
        auto dirty=p;
        dirty.offset+=2;
        for(int retry=0;retry<2;++retry)
        {
            Table table;
            {
                Table duplicate;
                std::vector<Word> entries{{&table},{&table},{nullptr}};
                duplicate.Plan(entries);
                Table::Bind deny(&duplicate,&table);
                if(Table::target) return 17;
            }
            std::vector<Word> words{{&table},{nullptr}};
            table.Plan(words);
            {
                Table::Bind a(&table,&table);
                if(!Table::target) return 9;
                Table::target->pixels=ink;
                Table::target->w=w;
                Table::target->h=h;
                {
                    Table::Bind none(&table,nullptr);
                    if(Table::target) return 10;
                }
                if(!Table::target || Table::target->pixels!=ink) return 11;
            }
            if(Table::target || Table::display) return 12;
            table.Publish();
            if(Table::Kind(p)!=1 || Table::Kind(dirty)!=-1) return 13;
            if(!retry) continue;
            Table::BeforeChange(&words);
            if(Table::display!=&table) return 17;
            Table::BeforeChange(&table);
            Table::Replay();
            if(Table::Kind(p) || got!=want) return 14;
        }
        checked+=size/2;
    }
    unsigned char data[64] = {};
    int lo,hi;
    Buffer bad{{uint64_t(origin)<<32|origin,uint64_t(origin)<<32|(origin+257)}};
    if(vsfm::BodyCoverage(data,32,1,&lo,&hi,bad,0,0)) return 2;
    if(vsfm::BodyCoverage(data,8193,1,&lo,&hi,bad,0,0)) return 3;
    bad[0].first += uint64_t(16)<<32;
    if(vsfm::BodyCoverage(data,32,1,&lo,&hi,bad,0,0)) return 4;
    std::printf("1024 phase transitions, 4800 masks, %llu pairs, row bounds and both guards matched, 3 rejected\n",checked);
}
