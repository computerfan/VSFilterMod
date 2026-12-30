// Standalone x64 AVX2 test. The background and omitted coverage
// deliberately disagree with both flat colours.
#include "../src/subtitles/ConvexCoverage.h"
#include "../src/subtitles/FlatRange.h"
#include <cstdint>
#include <cstdio>
#include <random>
#include <vector>
#include <utility>

static unsigned over(unsigned d, unsigned s, unsigned a)
{
    unsigned out = 0;
    for(int i = 0; i < 32; i += 8)
        out |= ((((d >> i)&255) * (255-a) + ((s >> i)&255) * a + 127) / 255) << i;
    return out;
}

int main()
{
    using Spans = std::vector<std::pair<uint64_t,uint64_t>>;
    std::mt19937 random(514429);
    const unsigned origin = 0x40000000;
    unsigned full = 0, skipped = 0;
    for(int t = 0; t < 2500; ++t)
    {
        int w = 1 + random()%560, h = 1 + random()%18;
        int dx = random()%8, dy = random()%8;
        Spans body, border;
        std::vector<unsigned char> mask(2*w*h+127,0x55), reference(mask);
        unsigned char* buf = mask.data()+31;
        unsigned char* ref = reference.data()+31;
        std::fill_n(ref, 2*w*h, 0);
        for(int y = 0; y < h; ++y)
        {
            int a = random()%(4*w), b = 8*w - random()%(4*w);
            for(int k = 0; k < 8; ++k)
            {
                if((t%4 == 0 && random()%4 == 0) || (t%5 == 0 && y%3 == 0)) continue;
                if(t%7 == 0)
                {
                    a = random()%(w*8);
                    b = a + 1 + random()%(w*8-a);
                }
                if(t%9 == 0) { a = 0; b = w*8; }
                const uint64_t row = uint64_t(origin + y*8+k-dy) << 32;
                body.emplace_back(row|(origin+a-dx),row|(origin+b-dx));
                for(int x = a; x < b; ++x) ++ref[2*(y*w+(x>>3))];
            }
        }
        for(int x = 0; x < w*h; ++x)
            ref[2*x] = (unsigned char)((255*ref[2*x]+32)/64);
        std::vector<int> from[2], to[2];
        for(int i = 0; i < 2; ++i) { from[i].resize(h); to[i].resize(h); }
        vsfm::RimMask sparse(h,true,true);
        auto render = [&]() {
            return vsfm::ConvexCoverage(buf,w,h,from,to,body,border,dx,dy,
                                         sparse.rows.get(),true,nullptr,true);
        };
        border.emplace_back(0,0);
        if(render() || !std::all_of(mask.begin(),mask.end(),[](unsigned char c){ return c==0x55; })) return 1;
        border.clear();
        if(!render()) return 2;
        for(int y = 0; y < h; ++y)
        {
            int start = random()%w, extent = 1 + random()%(w-start);
            if(t%2) { start = 0; extent = w; }
            auto& row = sparse.rows[y];
            if(row.right > row.left) full += row.right-row.left;
            if(row.hi <= row.lo) skipped += w;
            unsigned color = random();
            if(t%3 == 0) color |= 0xff000000;
            std::vector<uint32_t> frame(w+71);
            for(auto& u : frame) u = random();
            auto expect = frame;
            for(int j = start; j < start + extent; ++j)
                expect[j+13] = over(expect[j+13],color&0xffffff,((color>>24)*ref[2*(y*w+j)]+127)/255);
            const vsfm::FlatRange range{&row,start};
            auto edge = [&](int first, int end)
            {
                for(int j = first; j < end; ++j)
                {
                    const unsigned k = buf[2*(y*w+j+start)];
                    auto& d = frame[13+j+start];
                    d = over(d,color&0xffffff,((color>>24)*k+127)/255);
                }
            };
            if(!range.blit(0,frame.data()+13+start,extent,color,edge) || frame!=expect)
            {
                std::printf("body mismatch %d at y=%d start=%d width=%d\n",t,y,start,extent);
                return 3;
            }
        }
        sparse.complete(buf,w);
        sparse.complete(buf,w);
        if(mask != reference) return 4;
    }
    std::printf("2500 flat masks and guards, %u full pixels, %u empty pixels\n",full,skipped);
    return full && skipped ? 0 : 5;
}
