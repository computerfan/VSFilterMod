#pragma once
#include "CanvasProtocol.h"
#include <algorithm>
#include <cstring>
#include <vector>

namespace vsfm {
namespace gpu {
namespace canvas {

// The passes that make the light of glows and rays (tools/canvas), take it through a lens, and make the slopes of glass.
// Nothing in here is of one system or of one device.

struct Box
{
    int32_t x0, y0, x1, y1;
    int width() const { return x1 - x0; }
    int height() const { return y1 - y0; }
};

// What the shader of a pass is told, value by value
struct Values
{
    Pass& pass;
    int n;
    template<class T> Values& operator<<(const T& v)
    {
        static_assert(sizeof(T) % 4 == 0, "words");
        memcpy(pass.values + n, &v, sizeof(T));
        n += sizeof(T) / 4;
        return *this;
    }
};

// Passes of one stage do not touch what another of them does, so those of all glows and rays can run side by side
struct Stages
{
    std::vector<std::vector<Pass>> of;
    void Clear() { for(auto& s : of) s.clear(); }
    // x, y: groups
    Values Put(size_t stage, Shader shader, uint32_t x, uint32_t y)
    {
        if(of.size() <= stage) of.resize(stage + 1);
        of[stage].push_back(Pass{ shader, 0, x, y });
        return Values{ of[stage].back(), 0 };
    }
    // for w x h pixels
    Values Over(size_t stage, Shader shader, int w, int h) { return Put(stage, shader, (w + 7) / 8, (h + 7) / 8); }
};

struct GlowPlan
{
    int width, height;  // of what is worked on, pixels
    int levels, radius; // radius: of the blur of each level, pixels to either side
    Box lit;            // where the pieces are in it

    // of light: the levels, and one more as large as the first for between the two halves of a blur
    double floats() const
    {
        double n = 3. * width * height;
        for(int k = 0, w = width, h = height; k < levels; ++k, w = (w + 1) / 2, h = (h + 1) / 2) n += 3. * w * h;
        return n;
    }
    // products of all blurs, at most
    double work() const { return 3. * width * height * 2 * (2 * radius + 1) * (levels > 1 ? 4 / 3. : 1); }

    // squares, count: those of the light. weights: where they are in data[]. share(k): how much of the sum level k has.
    // field: floats that are taken, those of this glow come behind them. Gives back where its light will be: in the box seen
    template<class F> uint32_t Plan(Stages& stages, int left, int top, uint32_t squares, uint32_t count,
                                    uint32_t weights, F share, uint32_t& field, Box& seen) const
    {
        uint32_t at[8];
        int w[8], h[8];
        Box has[8];
        for(int k = 0; k < levels; ++k)
        {
            w[k] = k ? (w[k - 1] + 1) / 2 : width;
            h[k] = k ? (h[k - 1] + 1) / 2 : height;
            at[k] = field;
            field += 3u * w[k] * h[k];
        }
        const uint32_t between = field;
        field += 3u * width * height;
        auto over = [&](int stage, Shader shader, const Box& b) { return stages.Over(stage, shader, b.width(), b.height()); };

        stages.Put(0, GlowLight, count, SquarePixels / 64) << squares << at[0] << w[0] << left << top << lit;
        for(int k = 0; k < levels; ++k)
        {
            Box b = lit;
            if(k)
            {
                const Box& p = has[k - 1];
                b = Box{ p.x0 / 2, p.y0 / 2, (std::min)(w[k], (p.x1 + 1) / 2), (std::min)(h[k], (p.y1 + 1) / 2) };
                over(3 * k, GlowHalf, b) << at[k - 1] << w[k - 1] << h[k - 1] << p << at[k] << w[k] << b;
            }
            const Box along = { (std::max)(0, b.x0 - radius), b.y0, (std::min)(w[k], b.x1 + radius), b.y1 };
            has[k] = Box{ along.x0, (std::max)(0, b.y0 - radius), along.x1, (std::min)(h[k], b.y1 + radius) };
            // (the levels of a glow run one after another, so they can share what lies in between)
            over(3 * k + 1, GlowBlur, along) << at[k] << w[k] << b << between << along << radius << weights << 0;
            over(3 * k + 2, GlowBlur, has[k]) << between << w[k] << along << at[k] << has[k] << radius << weights << 1;
        }
        seen = has[levels - 1];
        for(int k = levels - 2; k >= 0; --k)
        {
            const Box had = seen;
            seen = Box{ (std::max)(0, (std::min)(2 * had.x0 - 2, has[k].x0)), (std::max)(0, (std::min)(2 * had.y0 - 2, has[k].y0)),
                        (std::min)(w[k], (std::max)(2 * had.x1 + 2, has[k].x1)), (std::min)(h[k], (std::max)(2 * had.y1 + 2, has[k].y1)) };
            over(3 * levels + levels - 2 - k, GlowSum, seen) << at[k + 1] << w[k + 1] << h[k + 1] << had << at[k] << w[k] << has[k] << seen
                << (k == levels - 2 ? share(levels - 1) : 1.f) << share(k);
        }
        return at[0];
    }
};

struct RaysPlan
{
    Box cells;              // those with light, among
    int width, height;      // all
    int cell, rim;          // pixels
    float u, v;             // the source, in cells
    int start, reach, count; // where the rays begin, how many steps each has, how many there are
    float first, turn;      // angles
    float before;
    bool round;

    double floats() const { return 3. * ((double)cells.width() * cells.height() + (double)reach * count + (double)width * height); }
    double work() const
    {
        const double rimmed = (double)cells.width() * cells.height() * cell * cell * (2 * rim + 1) * (2 * rim + 1);
        return rimmed + 20. * reach * count;
    }

    // piece: whose light it is. x, y: the first pixel of all cells, counted on it. from: its pixels that count. steps: where
    // RaysPath::steps are in data[]. lamp: where the numbers of the lamp are there, or 0. Gives back where the light of all
    // cells will be
    uint32_t Plan(Stages& stages, uint32_t piece, int x, int y, const Box& from, uint32_t steps, uint32_t lamp, uint32_t& field) const
    {
        const uint32_t light = field, rays = light + 3u * cells.width() * cells.height(), back = rays + 3u * reach * count;
        field = back + 3u * width * height;
        stages.Over(0, RaysLight, cells.width(), cells.height()) << piece << x + cells.x0 * cell << y + cells.y0 * cell << cell << rim
            << cells.width() << cells.height() << light << from << lamp;
        stages.Put(1, RaysAlong, (count + 63) / 64, 1) << light << cells.x0 << cells.y0 << cells.width() << cells.height() << u << v
            << start << reach << count << first << turn << steps << before << rays;
        stages.Over(2, RaysBack, width, height) << rays << back << width << height << u << v << start << reach << count << first << turn << (round ? 1 : 0);
        return back;
    }
};

// Light of width x height pixels that goes through a lens. Its parts are those of LensSteps, whose lists are in data[]
struct LensPlan
{
    struct Part
    {
        int w, h, reach;
        bool even, scaled;
        float share;
        int taps[4];             // smaller across and down, larger across and down
        uint32_t lists[4], table; // of these, and of the iris
    };
    int width, height;
    std::vector<Part> parts;

    double floats() const
    {
        double n = 0;
        for(const Part& p : parts) n += 3. * ((double)p.w * p.h * (p.scaled ? 2 : 1) + (p.even ? (p.w + 1.) * p.h : 0));
        return n + (parts.empty() ? 0 : 3. * width * height);
    }
    double work() const
    {
        double n = 0;
        for(const Part& p : parts)
        {
            const double side = 2 * p.reach + 1;
            n += 3. * p.w * p.h * (p.even ? 4 * side + 1 : side * side);
            if(p.scaled) n += 3. * p.w * p.h * p.taps[0] * p.taps[1] + 3. * width * height * p.taps[2] * p.taps[3];
        }
        return n;
    }

    // light: where it is, finished after the stage before `stage`. Gives back where it is after the lens
    uint32_t Plan(Stages& stages, size_t stage, uint32_t light, uint32_t& field) const
    {
        if(parts.empty()) return light;
        const auto some = [&](int n) { const uint32_t at = field; field += (uint32_t)n; return at; };
        const uint32_t out = some(3 * width * height);
        for(size_t k = 0; k < parts.size(); ++k)
        {
            const Part& p = parts[k];
            uint32_t from = light, sums = 0;
            if(p.scaled)
            {
                from = some(3 * p.w * p.h);
                stages.Over(stage, LensScale, p.w, p.h) << light << width << height << from << p.w << p.h << p.taps[0] << p.taps[1] << p.lists[0] << p.lists[1] << 0;
            }
            if(p.even)
            {
                sums = some(3 * (p.w + 1) * p.h);
                stages.Put(stage + 1, LensRun, (p.h + 63) / 64, 1) << from << p.w << p.h << sums;
            }
            // What the iris makes of a part that is not scaled are the pixels themselves. Only the first one can be such a part:
            // the second falls off, and is made smaller sooner (Iris::Shrink)
            const uint32_t to = p.scaled ? some(3 * p.w * p.h) : out;
            stages.Over(stage + 2, p.even ? LensEven : LensFall, p.w, p.h) << from << p.w << p.h << to << p.reach << p.table << p.share << sums;
            if(!p.scaled) continue;
            stages.Over(stage + 3 + k, LensScale, width, height) << to << p.w << p.h << out << width << height << p.taps[2] << p.taps[3] << p.lists[2] << p.lists[3]
                << (k ? 1 : 0);
        }
        return out;
    }
};

struct GlassPlan
{
    int width, height, box; // box: of the bevel's box passes, pixels to either side. 0: it has none

    double floats() const { return 4. * width * height; }
    double work() const { return (6. * (box ? 2 * box + 1 : 0) + 100) * width * height; }

    // pane: where it is in data[]
    void Plan(Stages& stages, uint32_t pane) const
    {
        // three times along the rows, from the coverage (3) on, then three times down the columns
        static const uint32_t passes[6][3] = { { 1, 3, 0 }, { 1, 0, 1 }, { 1, 1, 2 }, { 0, 2, 0 }, { 0, 0, 1 }, { 0, 1, 0 } };
        for(int i = 0; box && i < 6; ++i) stages.Over(i, PaneBlur, width, height) << pane << passes[i];
        stages.Over(box ? 6 : 0, PaneSlope, width, height) << pane;
    }
};

}
}
}
