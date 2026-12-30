// Standalone regression test: cl /O2 /EHsc /fp:fast tests\edge_blur_tiles.cpp
// Also build with /DVSFM_DISABLE_EDGE_TILES to check the streaming dispatcher.
#define NOMINMAX
#define DNew new
#include <cstdio>
#include <random>
#include "../src/subtitles/Blur.h"
#include "../src/subtitles/EdgeBlurTiles.h"

typedef unsigned short Sample;
typedef std::vector<Sample> Plane;
typedef std::vector<unsigned char> Overlay;

struct Case
{
    int w, h;
    double strength;
    int pattern;
    bool fine;
    int plane;
};

// Scalar, out of place, with unchanged outer rows and columns.
static Plane integer(Plane a, int w, int h, int count)
{
    Plane b = a;
    for(int t = 0; t < count; ++t)
    {
        bool changed = false;
        for(int y = 1; y + 1 < h; ++y)
            for(int x = 1; x + 1 < w; ++x)
            {
                const int i = y * w + x;
                const int q = a[i-w-1] + a[i-w+1] + a[i+w-1] + a[i+w+1]
                            + 2 * (a[i-1] + a[i+1] + a[i-w] + a[i+w]) + 4 * a[i];
                b[i] = (Sample)(q == 16 * a[i] ? a[i] : (std::max)(0, q - 471) / 16);
                changed |= b[i] != a[i];
            }
        if(!changed) break;
        a.swap(b);
    }
    return a;
}

// The fractional pass instead sees zero outside and updates the edges.
static void fractional(Plane& a, int w, int h, int side)
{
    for(int axis = 0; axis < 2; ++axis)
    {
        const Plane b = a;
        const int step = axis ? w : 1;
        for(int y = 0; y < h; ++y)
            for(int x = 0; x < w; ++x)
            {
                const int i = y * w + x;
                const int l = (axis ? y : x) ? b[i-step] : 0;
                const int r = (axis ? y+1 < h : x+1 < w) ? b[i+step] : 0;
                a[i] = (Sample)(((256 - 2 * side) * b[i] + side * (l + r) + 128) / 256);
            }
    }
}

static bool direct(const Case& c, const Plane& input, const Plane& wanted, bool wide)
{
    const int w = c.w, h = c.h, n = (int)c.strength, pitch = (w + 31) & ~15, guard = 23;
    vsfm::edge_tiles::Plan plan(w, h, pitch, n);
    if(!plan.workers) return true;
    const vsfm::BigHeld extra = { plan.reserve() };
    if(!extra.p) return false;
    Plane data(2 * guard + pitch * h, 0xbaba);
    Sample* a = data.data() + guard;
    Sample* b = (Sample*)extra.p;
    memset(b, 0xcd, pitch * h * sizeof(Sample));
    for(int y = 0; y < h; ++y) memcpy(a + y*pitch, input.data() + y*w, w * sizeof(Sample));
    const Sample* out = plan.run(a, b, n, 471, wide);
    for(int y = 0; y < h; ++y)
        for(int x = 0; x < pitch; ++x)
        {
            const int p = y*pitch + x;
            if(x >= w ? (a[p] != 0xbaba || b[p] != 0xcdcd) : out[p] != wanted[y*w+x])
            {
                std::fprintf(stderr, "%s at (%d,%d) got %u expected %u\n",
                    wide ? "AVX2" : "SSE2", x, y, (unsigned)out[p], x < w ? (unsigned)wanted[y*w+x] : 0u);
                return false;
            }
        }
    for(int i = 0; i < guard; ++i)
        if(data[i] != 0xbaba || data[data.size()-1-i] != 0xbaba) return false;
    return true;
}

static bool check(const Case& c, std::mt19937& random)
{
    const int w = c.w, h = c.h, guard = 19;
    const int n = w < 3 || h < 3 ? 0 : (int)c.strength;
    const double part = c.strength - floor(c.strength);
    const int side = (int)(256 * part / (1 + 3 * part));
    Overlay pixels(2 * guard + 2 * w * h, 0x78);
    Plane fine(2 * guard + w * h, 0xbdbd), input(w * h);
    for(int y = 0; y < h; ++y)
        for(int x = 0; x < w; ++x)
        {
            const int i = y*w+x;
            int v = random() % 65281;
            switch(c.pattern)
            {
            case 1: v = 29829; break;
            case 2: v = x < 97 || y > 158 ? 65280 : 0; break;
            case 3: v = (200 + x + y) * 16 + (int)(random() % 15) - 7; break;
            case 4:
                v = (x == 95 && y == 31) || (x == w-1 && y == h-1) ||
                    (x == 1 && y == h-2) || y == 0 || x == 192 ? 65280 : 0;
                break;
            case 5: v = (x-w/2)*(x-w/2) + (y-h/2)*(y-h/2) < 22000 ? 65280 : 0; break;
            }
            pixels[guard+2*i+c.plane] = (unsigned char)(c.fine ? random() : v / 256);
            pixels[guard+2*i+1-c.plane] = (unsigned char)random();
            fine[guard+i] = (Sample)v;
            input[i] = (Sample)(c.fine ? (v + 8) / 16 : (v / 256) * 16);
        }

    Plane result = integer(input, w, h, n);
    if(!direct(c, input, result, false) || (vsfm::HasAVX2() && !direct(c, input, result, true))) return false;
    if(side) fractional(result, w, h, side);
    Overlay expected = pixels;
    Plane high = fine;
    if(n || side)
        for(int i = 0; i < w * h; ++i)
        {
            expected[guard+2*i+c.plane] = (unsigned char)((result[i]+8) / 16);
            if(c.fine) high[guard+i] = (Sample)(result[i] * 16);
        }
    return vsfm::EdgeBlur(pixels.data() + guard, c.plane, w, h, c.strength, c.fine ? fine.data() + guard : nullptr)
        && pixels == expected && fine == high;
}

#if !defined(VSFM_DISABLE_EDGE_TILES) && !defined(VSFM_DISABLE_EDGE_STRIPS)
// Every row can have different empty margins and a different completely
// covered centre. The fractional and dense paths must remain usable too.
static bool strips(std::mt19937& random)
{
    int compacted = 0;
    for(int test = 0; test < 48; ++test)
    {
        const int passes[] = {8, 9, 16, 17, 33, 60, 63, 80};
        const int n = passes[test % 8];
        const int w = 96 * (16 + test % 7) + test % 22;
        const int h = 65 + int(random() % 145);
        const int guard = 23;
        Overlay src(2 * guard + 2 * w * h, 0xc5);
        Plane inputs(w * h);
        std::vector<vsfm::RimRow> rows(h);
        for(int y = 0; y < h; ++y)
        {
            int a = w / 6 + y / 3, b = w - w / 6 + y / 3;
            switch(test / 8)
            {
            case 0: a = y % 3; b = w; break; // fixed edge and short right tile
            case 1: if(y < 10 || y > h - 18) a = b = 0; break;
            case 2: a = 95; b = w - 95; break;
            case 3: a = w/2 - 19 + y; b = a + 25; break;
            case 4: a = w - 48; b = w; if(y % 11 == 3) a = b = 0; break;
            case 5: if(y == 31 || y == h - 1) { a = 0; b = w; } break;
            }
            const int l = (std::min)(b, a + 1 + int(random() % 16));
            const int r = (std::max)(l, b - 1 - int(random() % 16));
            rows[y] = {uint16_t(a == b ? w : a), uint16_t(l), uint16_t(r), uint16_t(b)};
            for(int x = 0; x < w; ++x)
            {
                const int i = y * w + x;
                const bool full = l <= x && x < r;
                const int v = x < a || x >= b ? 0 : full ? 255 : random() % 256;
                src[guard + 2*i] = (unsigned char)(x < a || x >= b ? 0 : full ? 255 : random());
                src[guard + 2*i + 1] = (unsigned char)v;
                inputs[i] = (Sample)(v * 16);
            }
        }
        const Plane out = integer(inputs, w, h, n);
        Overlay expected = src;
        for(int i = 0; i < w*h; ++i) expected[guard+2*i+1] = (unsigned char)((out[i]+8)/16);
        const vsfm::edge_tiles::Plan plan(w, h, (w + 31) & ~15, n);
        for(int path = 0; path < 6; ++path)
        {
            Overlay trial = src;
            auto rim = rows;
            const bool lazy = path >= 3;
            if(lazy)
            {
                // Poison every byte which the producer is allowed to skip.
                for(int y = 0; y < h; ++y)
                    for(int x = 0; x < w; ++x)
                        if(x < rim[y].lo || x >= rim[y].hi || (x >= rim[y].left && x < rim[y].right))
                            std::memset(trial.data()+guard+2*(y*w+x), 0xb5, 2);
            }
            const Overlay before = trial;
            if(path % 3 < 2)
            {
                const bool wide = path % 3 != 0;
                if(wide && !vsfm::HasAVX2()) continue;
                if(!vsfm::edge_tiles::compact(plan, trial.data()+guard, 1, n, 471, wide, rim.data(), lazy))
                {
                    if(trial != before || memcmp(rim.data(), rows.data(), h*sizeof(rows[0]))) return false;
                    continue;
                }
                if(!path) ++compacted;
            }
            else if(!vsfm::EdgeBlur(trial.data()+guard, 1, w, h, n, nullptr, rim.data(), lazy)) return false;
            if(lazy) for(int y = 0; y < h; ++y) rim[y].complete(trial.data()+guard+2*y*w, w);
            if(trial != expected)
            {
                const int off = int(std::mismatch(trial.begin(), trial.end(), expected.begin()).first - trial.begin());
                std::fprintf(stderr, "Strip %d path %d w %d h %d n %d offset %d got %d expected %d\n",
                             test,path,w,h,n,off,trial[off],expected[off]);
                return false;
            }
            for(int y = 0; y < h; ++y)
            {
                const auto& bounds = rim[y];
                for(int x = 0; x < w; ++x)
                {
                    if(x >= bounds.lo && x < bounds.hi && (x < bounds.left || x >= bounds.right)) continue;
                    const int at = guard + 2 * (y*w + x);
                    if(trial[at] < trial[at+1]) return false;
                }
            }
        }
    }
    std::printf("%d compact, %d guarded dense including opacity, partial tiles and edge contact\n",
                compacted,48-compacted);
    return compacted >= 24;
}
#endif


int main()
{
    // Partial tiles, short final batches, convergence, affine and constant
    // fields, and moving fronts crossing previously quiet tile boundaries.
    // Two concurrent 4K scratch planes exceed the shared request
    // limit. Reject the second immediately, release on every exit.
    const vsfm::edge_tiles::Plan full(3840,2160,3856,60);
    for(int i = 0; i < 2; ++i)
    {
        const vsfm::edge_tiles::Quota a(full), b(full);
        if(!a || b) return 2;
    }
    const Case cases[] = {
        {1,1,60.5,0,true,0}, {2,257,9,0,true,1}, {95,701,8.5,0,false,0},
        {96,683,8,0,true,0}, {2048,32,9.25,4,true,1}, {256,256,7.75,2,true,0},
        {256,256,8,0,false,1}, {288,256,16.001,3,true,0}, {289,257,9.5,0,true,1},
        {290,258,17,0,false,1}, {301,261,15.875,4,true,0}, {305,265,24,1,true,1},
        {383,255,60,2,true,1}, {384,192,41.125,5,false,0}, {385,385,25.625,0,true,1},
        {576,512,60.5,2,false,1}, {579,451,61,5,true,0}, {673,257,120.25,4,true,1},
        // Integer-only coarse planes skip writeback on untouched tiles.
        {687,443,60,2,false,0}, {672,467,64,1,false,1}, {961,326,97,5,false,1},
        {713,465,50,0,false,0}, {965,337,8,4,false,1}, {937,379,65,2,true,1},
        {513,513,8,4,true,0}, {1009,385,60.25,5,true,1}, {192,127,24.5,0,true,0}
    };
    std::mt19937 random(74126);
    for(const Case& c : cases)
        if(!check(c, random))
        {
            std::fprintf(stderr, "Mismatch at %dx%d strength %.6g pattern %d fine %d plane %d\n",
                         c.w, c.h, c.strength, c.pattern, (int)c.fine, c.plane);
            return 1;
        }
    std::printf("%u matching scalar, %s and dispatcher cases including both planes and guards\n",
        (unsigned)(sizeof(cases)/sizeof(*cases)), vsfm::HasAVX2() ? "SSE2, AVX2" : "SSE2");
#if !defined(VSFM_DISABLE_EDGE_TILES) && !defined(VSFM_DISABLE_EDGE_STRIPS)
    if(!strips(random)) return 3;
#endif
    return 0;
}
