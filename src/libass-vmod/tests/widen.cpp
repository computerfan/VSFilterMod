#include "../platform/Compat.h"
#include "../../subtitles/WidenBits.h"
#include "../../subtitles/WidenReach.h"
#include "../../subtitles/ScanMemo.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <random>
#include <utility>

using Span = std::pair<uint64_t, uint64_t>;
using Buffer = std::vector<Span>;

// The last distance where the span is not covered by a single nearer
// neighbour. Use an exhaustive search, independent of WidenRows.
static int reach(const Span& s, const Buffer& neighbour, const std::vector<int>& pen)
{
    int64_t need = INT64_MAX;
    for(const auto& q : neighbour)
    {
        const int64_t a = int64_t(uint32_t(q.first)) - int64_t(uint32_t(s.first));
        const int64_t b = int64_t(uint32_t(s.second)) - int64_t(uint32_t(q.second));
        need = std::min(need, std::max(a,b));
    }
    for(int d = int(pen.size())-1; d; --d)
        if(pen[d-1]-pen[d] < need) return d;
    return 0;
}

int main()
{
    std::mt19937 rng(9173);
    {
        vsfm::PairOrder order;
        const Span guard{~uint64_t(0),~uint64_t(0)};
        std::mt19937 gen(9385);
        int hits=0;
        for(unsigned trial=0;trial<3600;++trial)
        {
            const unsigned n=(trial/12)%134;
            std::vector<int> keys;
            for(unsigned i=0;i<n;++i)
                keys.push_back(int(20*i+2*(trial%5)+(i&1)));
            if(n>=4)
            {
                std::swap(keys[0],keys[3]);
                switch(trial%12)
                {
                    case 2: std::swap(keys[n-2],keys[n-3]); break;
                    case 3: keys[1]^=1; break;
                    case 4: keys[0]=keys[1]; break;
                    case 5: keys[3]=-2; break;
                    case 6: keys[1]=keys[3]+1; break;
                    case 7: keys[1]=0x7fffffff; break;
                    case 8: std::shuffle(keys.begin(),keys.end(),gen); break;
                    case 9: std::reverse(keys.begin(),keys.end()); break;
                    case 10: for(int& x:keys) x=int(gen()%128)-64; break;
                }
            }
            const auto orig=keys;
            const uint64_t base=(uint64_t(trial)<<32)+0x4000000040000000ULL;
            Buffer actual(2+n/2,guard),expected;
            const bool ok=order.Write(keys.data(),n,base,actual.data()+1);
            if(keys!=orig || actual.front()!=guard || actual.back()!=guard) return 71;
            if(!ok) continue;
            ++hits;
            std::sort(keys.begin(),keys.end());
            vsfm::ScanSpans<false>(keys.data(),keys.data()+n,0,[&](size_t a,size_t b) {
                if(b>a) expected.emplace_back(base+a,base+b);
            });
            if(expected.size()!=n/2 ||
               !std::equal(expected.begin(),expected.end(),actual.begin()+1)) return 72;
        }
        if(hits<300) return 73;
    }
    {
        struct Edge { int next, posandflag; };
        vsfm::EdgeRows cache;
        std::mt19937 gen(502);
        for(int n : {0,1,60,4095,4096,4097,262144,262145,203})
        {
            const int h = 413;
            std::vector<size_t> at(h);
            std::vector<Edge> edges(n+1);
            std::vector<std::vector<int>> expected(h);
            for(int i=1; i<=n; ++i)
            {
                const int y = 3*(gen()%(h/3)), value = int(gen()%2048)-1024;
                ++at[y];
                edges[i] = { y,value };
                expected[y].push_back(value);
            }
            int* p = cache.Group(edges.data(),edges.size(),at.data(),h);
            if(!!p != (n>0 && n<=262144)) return 8;
            size_t first = 0;
            for(int y=0; y<h; ++y)
            {
                std::vector<int> actual;
                if(p)
                {
                    actual.assign(p+first,p+at[y]);
                    first = at[y];
                }
                else
                {
                    for(size_t j=at[y]; j; j=edges[j].next) actual.push_back(edges[j].posandflag);
                    std::reverse(actual.begin(),actual.end());
                }
                if(actual != expected[y]) return 9;
            }
        }
    }
    {
        std::mt19937 gen(12027);
        for(int trial=0; trial<800; ++trial)
        {
            std::vector<int> a(trial);
            for(int& x : a) x = int(gen()%1024)-512;
            if(trial%4!=0)
            {
                std::sort(a.begin(),a.end());
                if(trial%4==2) std::reverse(a.begin(),a.end());
                if(trial%4==3)
                    for(int j=2; j<trial; j+=3) std::swap(a[j-2],a[j]);
            }
            auto b = a;
            std::sort(b.begin(),b.end());
            vsfm::SortEdges(a.data(),a.size());
            if(a!=b) return 7;
        }
    }
    {
        std::mt19937 gen(711);
        for(int trial=0;trial<24000;++trial)
        {
            const int n=trial%13;
            int edges[12];
            for(int i=0;i<n;++i) edges[i]=int(gen() % (trial%2 ? 8 : 4096));
            const int way=trial%4>=2 ? 0 : trial%2 ? 1 : -1;
            Buffer actual, expected;
            const bool ok=vsfm::ScanFew(edges,n,way,[&](size_t a,size_t b) {
                if(b>a) actual.emplace_back(a,b);
            });
            if(!ok && !actual.empty()) return 27;
            if(!ok) continue;
            std::sort(edges,edges+n);
            vsfm::ScanSpans<false>(edges,edges+n,way,[&](size_t a,size_t b) {
                if(b>a) expected.emplace_back(a,b);
            });
            if(actual!=expected) return 28;
        }
    }
    {
        // At each crossing, compare the winding on the two sides to
        // decide whether to start/end an interval. Exercise tied edges,
        // odd tails and all directions of up to 12 nested crossings.
        std::mt19937 gen(827);
        for(unsigned trial=1; trial<14000; ++trial)
        {
            int edges[129];
            unsigned n = 0;
            if(trial<8192)
            {
                for(unsigned v=trial; v>1; v>>=1)
                {
                    edges[n] = int(n*2 + (v&1));
                    ++n;
                }
            }
            else
            {
                n = gen()%130;
                for(unsigned i=0; i<n; ++i) edges[i] = int(gen()%64);
                std::sort(edges,edges+n);
            }
            for(int way : {-1,0,1})
            {
                Buffer ref;
                auto inside = [way](int w) { return way ? way*w>0 : w!=0; };
                int winding = 0, left = 0;
                for(unsigned i=0; i<n; ++i)
                {
                    const bool before = inside(winding);
                    winding += (edges[i]&1) ? -1 : 1;
                    const int x = edges[i]>>1;
                    if(!before && inside(winding)) left = x;
                    if(before && !inside(winding) && x>left) ref.emplace_back(left,x);
                }
                for(bool pairs : {false,true})
                {
                    Buffer out;
                    unsigned calls = 0;
                    auto emit = [&](size_t a, size_t b) {
                        ++calls;
                        if(b>a) out.emplace_back(a,b);
                    };
                    if(pairs) vsfm::ScanSpans<true>(edges,edges+n,way,emit);
                    else vsfm::ScanSpans<false>(edges,edges+n,way,emit);
                    if(calls>n/2 || out!=ref)
                    {
                        fprintf(stderr,"Scan mismatch at %u, way %d, pairs %d\n",trial,way,pairs);
                        return 12;
                    }
                }
            }
        }
    }
    {
        struct Point { int x,y; };
        vsfm::ScanMemo<Point,Buffer> memo;
        unsigned char types[11]{};
        Point path[11]{};
        path[2].x=2;
        Buffer in(100,{123,456});
        std::shared_ptr<const Buffer> out;
        bool admit=false;
        auto find = [&]() { out=memo.Find(types,path,11,admit); return bool(out); };
        if(find() || admit || find() || !admit) return 2;
        memo.Keep(types,path,11,in);
        if(!find() || *out!=in) return 3;
        out.reset();
        // Same length, sampled points and bounding box. The different
        // control point or opcode must still cause a full scan.
        path[3].x=1;
        if(find() || out) return 4;
        path[3].x=0;
        types[6]=2;
        if(find() || out) return 5;
        types[6]=0;
        if(!find() || *out!=in) return 6;
    }
    // Exercise aligned neighbouring spans at both signed lookup limits,
    // one step outside, and where the two centres can just touch an end.
    // Abutting alternatives on both sides participate in the oracle.
    for(int k : {0,1,3,7,8,9,16})
    {
        const std::vector<int> pen{2*k,2*k,2*k-k/2,k,0};
        const int p=std::min(k,8);
        const size_t at[]{0,3,6};
        std::vector<int> below;
        int up[6],down[6];
        for(int w : {1,2*p-1,2*p,2*p+1,31})
        for(int x=-9; x<=9; ++x)
        for(int y=-9; y<=9; ++y)
        {
            if(w<=0 || w+y<=x) continue;
            const uint64_t a=(uint64_t(1)<<32)+(x<0 ? 0xffffff80u : 32u);
            const uint64_t b=a+w, c=a+(uint64_t(1)<<32)+x, e=b+(uint64_t(1)<<32)+y;
            Buffer first{{a-4,a},{a,b},{b,b+4}}, second{{c-3,c},{c,e},{e,e+3}};
            Buffer both=first;
            both.insert(both.end(),second.begin(),second.end());
            vsfm::WidenReach(both,at,2,pen.data(),4,up,down,below);
            for(int i=0;i<3;++i)
                if(down[i]!=reach(first[i],second,pen) || up[i+3]!=reach(second[i],first,pen))
                    return 10;
        }
    }
    vsfm::WidenBits dense;
    for(int trial=0; trial<2048; ++trial)
    {
        const int ry=1+rng()%128, rx=trial%337, h=1+rng()%12;
        std::vector<int> pen(ry+1), below, up, down;
        for(int d=0; d<=ry; ++d)
            pen[d]=int(.5+std::sqrt(float(ry*ry-d*d))*rx/ry);
        std::vector<Buffer> rows(h+2);
        std::vector<size_t> at;
        Buffer in;
        for(int y=1; y<=h; ++y)
        {
            at.push_back(in.size());
            const uint64_t base=(uint64_t(y)<<32)+(trial%3==0 && (y&1) ? 0xffff0000u : 0);
            if(trial%2 && y%4==0) continue;
            for(int a=rng()%24; a<512;)
            {
                const int b=a+1+rng()%63;
                rows[y].emplace_back(base+a,base+b);
                a=b+rng()%24;
            }
            in.insert(in.end(),rows[y].begin(),rows[y].end());
        }
        at.push_back(in.size());
        up.resize(in.size()); down.resize(in.size());
        vsfm::WidenReach(in,at.data(),h,pen.data(),ry,up.data(),down.data(),below);
        for(int y=1; y<=h; ++y)
        for(size_t i=at[y-1]; i<at[y]; ++i)
        {
            if(up[i]!=reach(in[i],rows[y-1],pen) || down[i]!=reach(in[i],rows[y+1],pen))
            {
                fprintf(stderr,"Projection mismatch, trial %d row %d\n",trial,y);
                return 1;
            }
        }
    }
    for(int trial=0; trial<256; ++trial)
    {
        const int ry = 1+trial, rx = rng()%97;
        const int height = 16+rng()%300;
        std::vector<int> pen(ry+1);
        for(int d=0; d<=ry; ++d)
            pen[d] = int(.5 + std::sqrt(float(ry*ry-d*d))*rx/ry);
        Buffer in, out;
        const uint64_t base = 0x4000000040000000ull;
        for(int i=0; i<height; ++i)
        {
            const uint64_t row = base+(uint64_t(i)<<32);
            in.emplace_back(row+rng()%256,row+256+rng()%400);
        }
        if(!dense.Connected(out,in,pen.data(),ry) || out.size()!=height+2u*ry) return 1;
        for(int y=-ry; y<height+ry; ++y)
        {
            const uint64_t row = base+(uint64_t(y)<<32);
            uint64_t left = UINT64_MAX, right = 0;
            for(int i=std::max(0,y-ry); i<std::min(height,y+ry+1); ++i)
            {
                const unsigned w = pen[std::abs(y-i)];
                left = std::min(left,row+(in[i].first & 0xffff)-w);
                right = std::max(right,row+(in[i].second & 0xffff)+w);
            }
            if(out[y+ry]!=Span(left,right)) return 1;
        }
        out.clear();
        in[1].first += 1000;
        in[1].second += 1000;
        if(dense.Connected(out,in,pen.data(),ry) || !out.empty()) return 1;
        in.erase(in.begin()+1);
        if(dense.Connected(out,in,pen.data(),ry) || !out.empty()) return 1;
    }
    int tested = 0;
    for(int trial=0; trial<144; ++trial)
    {
        const bool boundary = trial>=120;
        const int ry = boundary ? 24 : trial%10 < 2 ? 64 + trial%2 : 2 + rng()%31;
        const int rx = boundary ? (trial%2 ? 48 : 119+trial/2%4) : trial%41;
        std::vector<int> pen(ry+1), up, down;
        for(int d=0; d<=ry; ++d)
            pen[d] = int(.5 + std::sqrt(float(ry*ry-d*d))*rx/ry);
        Buffer in, all, expected, actual;
        // Two far-apart groups exercise empty and partially used bands.
        const bool split = trial%3 == 0;
        std::vector<Buffer> rows(2+96+(split ? 256 : 0));
        for(int y=0; y<96; ++y)
        {
            if(y%13 == 0) continue;
            const int offset = split && y >= 48 ? 256 : 0;
            const uint64_t row = 0x4000000040000000ull + (uint64_t(y+offset)<<32) + offset*512;
            if(boundary)
            {
                // Exercise the final byte of each SIMD prefix and both
                // fallbacks. At radius 121 the contracted left edge can
                // start in the second vector. Keep the last row partial.
                const int width = (rx==48 ? 128 : 256) + (trial/2)%3-1;
                rows[y+offset+1].emplace_back(row,row+1);
                for(int k=1; k<=6; ++k)
                {
                    const auto x=row+320*k;
                    const int l=(y+k)%8;
                    rows[y+offset+1].emplace_back(x+l,x+width-2*rx);
                }
                continue;
            }
            for(int x=0; x<512; x+=64)
            {
                const int l = trial%4 ? rng()%64 : 0;
                const int r = trial%5 ? l+1+rng()%(64-l) : 64;
                rows[y+offset+1].emplace_back(row+x+l, row+x+r);
            }
        }
        long long work = 0;
        for(size_t y=1; y+1<rows.size(); ++y)
        for(const auto& s : rows[y])
        {
            in.push_back(s);
            up.push_back(reach(s, rows[y-1], pen));
            down.push_back(reach(s, rows[y+1], pen));
            work += 1 + up.back() + down.back();
            // Compare against ALL projections, including those the
            // production reach test and pen-step mask can both omit.
            for(int d=-ry; d<=ry; ++d)
            {
                const uint64_t dy = uint64_t(d)<<32;
                all.emplace_back(s.first+dy-pen[std::abs(d)], s.second+dy+pen[std::abs(d)]);
            }
        }
        if(work<2048)
        {
            if(boundary) return 1;
            continue;
        }
        std::sort(all.begin(), all.end());
        for(const auto& p : all)
        {
            if(expected.empty() || p.first > expected.back().second) expected.push_back(p);
            else if(p.second > expected.back().second) expected.back().second = p.second;
        }
        if(!dense.Draw(actual,in,pen.data(),ry,up.data(),down.data(),work) || actual != expected)
        {
            fprintf(stderr,"Span union mismatch, trial %d\n",trial);
            return 1;
        }
        // Partition the output at arbitrary rows. A strip includes input
        // up to one pen radius beyond each end, even across a blank band.
        const int count=2+trial%7;
        const uint64_t top=(in.front().first>>32)-ry;
        const uint64_t height=(in.back().first>>32)+ry+1-top;
        Buffer strips;
        const auto at=[&](uint64_t y) {
            return std::lower_bound(in.begin(),in.end(),Span{y<<32,0})-in.begin();
        };
        for(int i=0; i<count; ++i)
        {
            const uint64_t a=top+height*i/count, b=top+height*(i+1)/count;
            const auto first=at(a-ry),last=at(b+ry);
            if(last==first) continue;
            const Buffer part(in.begin()+first,in.begin()+last);
            if(!dense.Draw(strips,part,pen.data(),ry,up.data()+first,down.data()+first,work,a,b)) return 1;
        }
        if(strips!=expected)
        {
            fprintf(stderr,"Strip union mismatch, trial %d\n",trial);
            return 1;
        }
        // Compare the byte-population path to independent 8x8 sample
        // counts. Vary both subpixel phases. Split gaps require compact
        // bands whose local origins need not agree across adjacent rows.
        const unsigned dx=unsigned(rx+trial%8)-0x40000000u;
        const unsigned dy=unsigned(ry+(trial/8)%8)-0x40000000u;
        unsigned width=1;
        for(const auto& s:expected)
            width=std::max(width,(unsigned(s.second)+dx+7)/8);
        const unsigned h=(unsigned(expected.back().first>>32)+dy)/8+1;
        std::vector<uint8_t> counts(size_t(width)*h*2,0), reference=counts;
        std::vector<int> left(h,width),right(h,0);
        for(const auto& s:expected)
        {
            const size_t y=(unsigned(s.first>>32)+dy)/8;
            for(unsigned x=unsigned(s.first)+dx; x<unsigned(s.second)+dx; ++x)
                ++reference[2*(y*width+x/8)+1];
        }
        vsfm::WidenBits::Coverage target{counts.data(),int(width),int(h),dx,dy,left.data(),right.data()};
        Buffer empty;
        if(!dense.Draw(empty,in,pen.data(),ry,up.data(),down.data(),work,0,UINT64_MAX,&target) ||
           !empty.empty() || counts!=reference)
        {
            fprintf(stderr,"Direct outline mismatch, trial %d\n",trial);
            return 1;
        }
        for(unsigned y=0;y<h;++y)
            for(unsigned x=0;x<width;++x)
                if(counts[2*(y*width+x)+1] && (int(x)<left[y] || int(x)>=right[y])) return 1;
        ++tested;
        // A sparse input must leave the destination untouched for fallback.
        in.back().second += 0x1000000;
        if(dense.Draw(actual,in,pen.data(),ry,up.data(),down.data(),work) || actual != expected) return 1;
    }
    printf("Checked %d outlines\n", tested);
    return tested>=100 ? 0 : 1;
}
