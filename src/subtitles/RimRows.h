#pragma once
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <memory>
#include <mutex>

// Single-interval scanlines have at most two strips where the outline
// can be visible. The common opaque centre contributes zero to outer
// minus inner, exactly like the zero margins. Coordinates are in the
// word's bitmap. They are independent of the frame origin and the clip.
namespace vsfm {
// A rectangle known to be fully covered by the body. Only a single
// consecutive run of equal intervals is recorded. A missing or shorter
// row ends the proof, and all unproved rectangles use the ordinary mask.
struct SolidBox
{
    uint16_t left = 0, top = 0, right = 0, bottom = 0;

    void add(int y, int a, int b)
    {
        if(a >= b) return;
        if(!bottom) { left = uint16_t(a); right = uint16_t(b); top = uint16_t(y); }
        else if(y != bottom || a != left || b != right) return;
        bottom = uint16_t(y + 1);
    }
    bool covers(int x, int y, int w, int h) const
    {
        return x >= left && y >= top && w > 0 && h > 0 && w <= right - x && h <= bottom - y;
    }
};

struct RimRow
{
    uint16_t lo, left, right, hi;

    void complete(unsigned char* row, int w, bool bodyOnly = false) const
    {
        if(lo >= hi) { std::memset(row, 0, 2 * size_t(w)); return; }
        if(lo) std::memset(row, 0, 2 * size_t(lo));
        if(bodyOnly)
        {
            // No outer plane. A full reader must see (255,0), including
            // after the cached word switches to a different mixer.
            for(int x = left; x < right; ++x)
            {
                row[2*x] = 255;
                row[2*x+1] = 0;
            }
        }
        else if(left < right) std::memset(row + 2 * left, 255, 2 * size_t(right - left));
        if(hi < w) std::memset(row + 2 * hi, 0, 2 * size_t(w - hi));
    }

    // Materialize only the part a compact blur will sample. Both
    // interleaved bytes are needed when the blurred edge is unpacked.
    void expose(unsigned char* row, int a, int b) const
    {
        if(a >= b) return;
        auto fill = [&](int x, int z, int value)
        {
            if(x < z) std::memset(row + 2 * x, value, 2 * size_t(z - x));
        };
        if(lo >= hi) { fill(a, b, 0); return; }
        fill(a, (std::min)(int(lo), b), 0);
        fill((std::max)(int(left), a), (std::min)(int(right), b), 255);
        fill((std::max)(int(hi), a), b, 0);
    }

    template<class F>
    void paint(int origin, int from, int until, F draw) const
    {
        const int x = (std::max)(from, int(lo) - origin);
        const int z = (std::min)(until, int(hi) - origin);
        if(x >= z) return;
        if(left == right) { draw(x, z); return; }
        const int l = (std::min)(z, int(left) - origin);
        const int r = (std::max)(x, int(right) - origin);
        if(x < l) draw(x, l);
        if(r < z) draw(r, z);
    }
};

// Optional data for large masks only. A plain outline draw can consume
// just the two strips. Other users may ask for the entire mask, including
// on different worker threads. Publish the missing constants exactly once.
struct RimMask
{
    const int h;
    const bool partial, bodyOnly;
    std::unique_ptr<RimRow[]> rows;
    std::once_flag completed;

    RimMask(int height, bool defer, bool flat = false)
        : h(height), partial(defer), bodyOnly(flat), rows(new RimRow[height]) {}
    void complete(unsigned char* mask, int w)
    {
        if(!partial) return;
        std::call_once(completed, [&] {
            for(int y = 0; y < h; ++y) rows[y].complete(mask + 2 * size_t(y) * w, w, bodyOnly);
        });
    }
};
}
