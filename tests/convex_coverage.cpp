// Standalone x64 test from the root of the checkout
// cl /EHsc /O2 /std:c++17 tests\convex_coverage.cpp
#include "../src/subtitles/ConvexCoverage.h"
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <random>
#include <utility>

using Buffer = std::vector<std::pair<uint64_t, uint64_t>>;
using Bytes = std::vector<unsigned char>;
constexpr unsigned Origin = 0x40000000u;
static int cases = 0, rejected = 0;

static void require(bool ok, const char* what)
{
    if(ok) return;
    std::fprintf(stderr, "case %d: %s\n", cases, what);
    std::exit(1);
}

struct Shape
{
    int w, h;
    unsigned dx, dy;
    Buffer planes[2];

    void add(int i, int y, int a, int b)
    {
        const uint64_t row = uint64_t(Origin + y - dy) << 32;
        planes[i].emplace_back(row | (Origin + a - dx), row | (Origin + b - dx));
    }

    void check(bool valid = true) const
    {
        ++cases;
        constexpr int pad = 31; // deliberately unaligned, with a guard at both ends
        const size_t n = 2 * size_t(w) * h;
        Bytes got(n + 2 * pad, 0xad), want(got);
        std::vector<int> from[2], to[2], low[2], high[2];
        for(int i = 0; i < 2; ++i)
        {
            from[i].assign(h + 1, -33);
            to[i].assign(h + 1, -91);
            low[i] = from[i];
            high[i] = to[i];
        }
        const vsfm::RimRow sentinel = {1, 3, 4, 9};
        std::vector<vsfm::RimRow> rim(h + 1, sentinel);
        vsfm::SolidBox solid;
        const bool ok = vsfm::ConvexCoverage(got.data() + pad, w, h, from, to,
                                             planes[0], planes[1], dx, dy, rim.data(), false, &solid);
        require(ok == valid, "dispatch");
        if(valid)
        {
            // Independent reference. Count the exact length of each pixel's
            // intersection with each subrow, without a difference array.
            std::fill_n(want.begin() + pad, n, 0);
            Bytes ordinary(n, 0);
            for(int i = 0; i < 2; ++i)
            {
                std::fill_n(low[i].begin(), h, w);
                std::fill_n(high[i].begin(), h, 0);
                vsfm::AccumulatePlane(ordinary.data() + i, w, low[i].data(), high[i].data(),
                                      planes[i], dx, dy);
                for(const auto& s : planes[i])
                {
                    const int y = int(uint32_t(s.first >> 32) - Origin + dy) / 8;
                    const int a = int(uint32_t(s.first) - Origin + dx);
                    const int b = int(uint32_t(s.second) - Origin + dx);
                    for(int x = a / 8; 8 * x < b; ++x)
                        want[pad + 2 * (size_t(w) * y + x) + i] +=
                            (unsigned char)((std::min)(8*x + 8, b) - (std::max)(8*x, a));
                }
            }
            for(int y = 0; y < h; ++y)
                vsfm::ResolveCoverage(ordinary.data() + 2 * size_t(y) * w,
                                      (std::min)(low[0][y], low[1][y]),
                                      (std::max)(high[0][y], high[1][y]), w);
            for(size_t i = 0; i < n; ++i)
                want[pad + i] = (unsigned char)((255 * want[pad + i] + 32) / 64);
            if(solid.bottom)
            {
                require(solid.bottom <= h && solid.right <= w, "solid bounds");
                for(int y = solid.top; y < solid.bottom; ++y)
                    for(int x = solid.left; x < solid.right; ++x)
                        require(want[pad + 2*(size_t(y)*w+x)] == 255, "solid coverage");
                require(!solid.covers(solid.left, solid.top, solid.right - solid.left + 1, 1) &&
                        !solid.covers(solid.left, solid.top, 1, solid.bottom - solid.top + 1), "solid overrun");
            }
            require(std::equal(ordinary.begin(), ordinary.end(), want.begin() + pad),
                    "original resolve versus reference");
        }
        else ++rejected;
        for(int y = valid ? h : 0; y <= h; ++y)
            require(!std::memcmp(&rim[y], &sentinel, sizeof(sentinel)), "rim guards");

        // Check untrimmed, clipped and band-local coordinates against an
        // independently resolved pair. Omitted samples must subtract to 0.
        if(valid) for(int y = 0; y < h; ++y)
        {
            const auto& span = rim[y];
            for(int k = 0; k < 4; ++k)
            {
                const int origin = k ? (cases + y) % w : 0;
                const int begin = k >= 2 ? (w - origin) / 5 : 0;
                const int end = w - origin - (k == 3 ? (w - origin) / 4 : 0);
                int next = begin;
                auto skip = [&](int until) {
                    require(next <= until && until <= end, "order and clip");
                    for(; next < until; ++next)
                    {
                        const size_t i = pad + 2 * (size_t(w) * y + origin + next);
                        require(want[i + 1] <= want[i], "visible border omitted");
                    }
                };
                span.paint(origin, begin, end, [&](int a, int b) {
                    skip(a);
                    require(a < b && b <= end, "nonempty clipped strip");
                    next = b;
                });
                skip(end);
            }
        }
        require(got == want, "coverage or guards");

        // The deferred representation starts with poison in the hidden
        // intervals. Every borrowed byte must already be exact. Expanding
        // twice must give the complete pair with identical padding.
        std::fill(got.begin() + pad, got.begin() + pad + n, 0xad);
        vsfm::RimMask sparse(h,true);
        require(vsfm::ConvexCoverage(got.data()+pad, w,h,from,to,
                                     planes[0],planes[1],dx,dy,sparse.rows.get(),true) == valid,
                "deferred dispatch");
        if(valid)
        {
            for(int y = 0; y < h; ++y)
            {
                const auto& r = sparse.rows[y];
                r.paint(0,0,w,[&](int a,int b) {
                    const size_t begin = pad + 2 * (size_t(y) * w + a);
                    require(!std::memcmp(&got[begin], &want[begin], 2 * size_t(b-a)), "borrowed strip");
                });
            }
            sparse.complete(got.data()+pad,w);
            sparse.complete(got.data()+pad,w);
        }
        require(got == want, "restored coverage and guards");
        for(int i = 0; i < 2; ++i)
            require(from[i] == low[i] && to[i] == high[i], "from/to or extent guards");
    }
};

int main()
{
    // Every possible number of contributing subrows in both planes.
    for(int w : {1, 7, 8, 9, 15, 16, 17, 127, 128, 129})
        for(int a = 0; a <= 8; ++a)
            for(int b = 0; b <= 8; ++b)
            {
                Shape s{w, 3, unsigned(a), unsigned(b)};
                for(int y = 0; y < a; ++y) s.add(0, 8 + y, 0, 8 * w);
                for(int y = 0; y < b; ++y) s.add(1, 8 + y, 1, 8 * w - 1);
                s.check();
            }
    // Aligned and fractional edges. Exercise both sides of the
    // independent-prefix guard and put the final delta on the last pixel.
    for(int margin = 0; margin <= 3; ++margin)
        for(int gap = 1; gap <= 4; ++gap)
            for(int a = 0; a < 8; ++a)
                for(int b = 0; b < 8; ++b)
                    for(int n = 0; n <= 8; ++n)
                    {
                        const int left = 10, right = left + gap;
                        Shape s{right + 12 + margin, 2, unsigned(a), unsigned(b)};
                        for(int y = 0; y < 16; ++y)
                        {
                            s.add(0, y, 8 * left - a, 8 * right + b);
                            if((y & 7) < n)
                                s.add(1, y, a, 8 * (right + 12) - b);
                        }
                        s.check();
                    }
    // Cropping an unfiltered pair commutes with exact coverage. Exercise
    // rejected rows, missing subrows, nonzero phases and a deferred body.
    for(int k=0;k<128;++k)
    {
        Shape src{71,55,unsigned(k%8),unsigned(k/8%8)};
        const bool flat=k%3==0;
        for(int y=0;y<8*src.h;++y)
        {
            if(y%17!=k%17) src.add(0,y,(y+2*k)%245,8*src.w-(3*y+k)%230);
            if(!flat) src.add(1,y,(y+2*k)%147,8*src.w-(2*y+k)%147);
        }
        std::vector<int> from[2],to[2];
        for(int i=0;i<2;++i) { from[i].resize(src.h); to[i].resize(src.h); }
        Bytes full(2*src.w*src.h,0xa7);
        require(vsfm::ConvexCoverage(full.data(),src.w,src.h,from,to,src.planes[0],src.planes[1],
                src.dx,src.dy),"full source");
        const int x=k%2 ? k%48 : 0, y=k%41;
        const int w=k%2 ? 1+k%(src.w-x) : src.w, h=1+k%(src.h-y);
        vsfm::RimMask rows(h,true,flat);
        Bytes crop(2*w*h+64,0xae);
        require(vsfm::ConvexCoverage<Buffer,true>(crop.data()+32,w,h,from,to,src.planes[0],src.planes[1],
                src.dx,src.dy,rows.rows.get(),true,nullptr,flat,{src.w,src.h,x,y}),"crop");
        rows.complete(crop.data()+32,w);
        for(int j=0;j<h;++j)
            require(!std::memcmp(crop.data()+32+2*j*w,full.data()+2*((y+j)*src.w+x),2*w),"crop equality");
        for(int j=0;j<32;++j) require(crop[j]==0xae && crop[crop.size()-1-j]==0xae,"crop guard");
    }
    std::mt19937 rng(134037);
    auto pick = [&](int n) { return int(rng() % n); };
    for(int test = 0; test < 2400; ++test)
    {
        Shape s{1 + pick(203), 1 + pick(15), unsigned(pick(128)), unsigned(pick(128))};
        const int end = 8 * s.w;
        for(int i = 0; i < 2; ++i)
        {
            if(pick(7) == 0) continue;
            for(int y = 0; y < 8 * s.h; ++y)
            {
                if(pick(9) == 0) continue;
                const int a = pick(test % 2 ? end / 3 : end);
                const int b = test % 2 ? end - pick(end / 3) : a + 1 + pick(end - a);
                s.add(i, y, a, b);
            }
        }
        s.check();
    }

    // A large tilted ellipse with unequal body and outline extrema.
    Shape oval{2737, 1381, 31, 33};
    for(int i = 0; i < 2; ++i)
        for(int y = 0; y < 8 * oval.h; ++y)
        {
            const double t = (y + .5 - 4 * oval.h) / (4 * oval.h - 26 + 17 * i);
            if(std::abs(t) >= 1) continue;
            const double mid = (4 + 1.7 * t) * oval.w;
            const double radius = (3.5 * oval.w + 21 * i) * std::sqrt(1 - t*t);
            oval.add(i, y, int(mid - radius), int(mid + radius));
        }
    oval.check();

    // Invalid input must leave all pixels and both pairs of extrema intact.
    Shape bad{64, 3, 71, 85};
    bad.add(0, 0, 0, 512);
    bad.add(1, 19, 1, 52);
    const int failures[][3] = {{19, 60, 70}, {16, 1, 10}, {24, 1, 10}, {-1, 1, 10},
                               {20, 1, 513}, {20, 1, 1}, {20, 3, 2}, {21, -1, 22}};
    for(const auto& extra : failures)
    {
        Shape s = bad;
        s.add(1, extra[0], extra[1], extra[2]);
        s.check(false);
    }
    bad.planes[1].front().second += uint64_t(1) << 32;
    bad.check(false);
    Shape{0, 3, 0, 0}.check(false);
    Shape{4, 0, 0, 0}.check(false);
    std::printf("ok: %d accepted, %d rejected\n", cases - rejected, rejected);
}
