#pragma once

// Optional compact snapshots for large single-interval masks. A constant
// square of radius n gives the same centre after n integer edge passes.
// The empty exterior also admits a tighter bound from the per-pass loss.
// Keep the original tile kernel, including its fixed outermost pixels.
#include "EdgeBlurTiles.h"
#include "EdgeSamples.h"
#include "RimRows.h"
#include <vector>

namespace vsfm { namespace edge_tiles
{
    struct Strips
    {
        struct Extent
        {
            int lo, left, right, hi;

            // Expand to include another pair of strips. The intersection of
            // the two gaps is the only gap we can still omit.
            void add(const Extent& r)
            {
                if(r.lo >= r.hi) return;
                lo = (std::min)(lo, r.lo);
                hi = (std::max)(hi, r.hi);
                left = (std::max)(left, r.left);
                right = (std::min)(right, r.right);
            }

            void close(int w)
            {
                if(lo >= hi) { lo = left = right = hi = 0; return; }
                lo = (std::max)(lo, 0);
                hi = (std::min)(hi, w);
                if(left >= right) left = right = hi;
            }

            bool has(int x) const
            {
                return (x >= lo && x < left) || (x >= right && x < hi);
            }
        };

        // Bound all cores in one tile row. Missing subrows or empty rows
        // invalidate the common full interval, including at a pointed end.
        static Extent active(const RimRow* rim, int w, int h, int y, int n, int loss)
        {
            Extent s = {w, 0, w, 0};
            // A zero square of radius 11 stays zero at its centre for any
            // number of whole passes with loss >= 464. Relative to that
            // centre, U = min(4080, 29*(x*x+y*y)) bounds the initial mask:
            // at distance 12 the cap is already reached. The [1 2 1]^2
            // sum of its neighbours is at most 16*U + 464 wherever U is
            // uncapped. The loss cancels that increment. The unchanged
            // mean and fixed boundary cases just keep the previous value.
            // Full samples have no such bound: retain the full n on both
            // axes when proving an untouched central interval.
            const int reach = loss >= 464 ? (std::min)(n, 11) : n;
            const int a = (std::max)(0, y - n), b = (std::min)(h, y + Height + n);
            for(int i = a; i < b; ++i)
            {
                const RimRow r = rim[i];
                if(i >= y - reach && i < y + Height + reach)
                {
                    s.lo = (std::min)(s.lo, int(r.lo));
                    s.hi = (std::max)(s.hi, int(r.hi));
                }
                s.left = (std::max)(s.left, int(r.left));
                s.right = (std::min)(s.right, int(r.right));
            }
            if(s.lo >= s.hi) return {0, 0, 0, 0};
            auto down = [](int x) { return (std::max)(0, x) / Width * Width; };
            auto up = [](int x) { return (x + Width - 1) / Width * Width; };
            s.lo = down(s.lo - reach);
            s.right = down(s.right - n);
            s.left = up(s.left + n);
            s.hi = up(s.hi + reach);
            s.close(w);
            return s;
        }

        struct Band
        {
            Extent first, all, saved;
            size_t start;
            int pitch;
        };
        std::vector<Band> bands;
        size_t samples = 0;

        Strips(const RimRow* rim, int w, int h, int n, int rows, int loss = 0)
        {
            try { bands.resize(rows); }
            catch(const std::bad_alloc&) { return; }
            for(int j = 0; j < rows; ++j)
            {
                bands[j].first = active(rim, w, h, j * Height, Steps, loss);
                bands[j].all = active(rim, w, h, j * Height, n, loss);
            }
            for(int j = 0; j < rows; ++j)
            {
                Band& b = bands[j];
                // Include every halo that can read from this band. At the
                // far right tile() can borrow up to one extra SIMD vector.
                Extent s = {w, 0, w, 0};
                if(j) s.add(bands[j - 1].all);
                s.add(b.all);
                if(j + 1 < rows) s.add(bands[j + 1].all);
                if(s.lo < s.hi)
                {
                    s.lo -= AVX2::N + 2;
                    s.right -= AVX2::N + 2;
                    s.hi += Steps;
                    s.left += Steps;
                }
                s.close(w);
                b.saved = s;
                b.pitch = s.left - s.lo + s.hi - s.right;
                b.start = samples;
                samples += size_t(b.pitch) * (std::min)(int(Height), h - j * Height);
            }
        }

        bool enabled(int x, int j, bool later) const
        {
            return (later ? bands[j].all : bands[j].first).has(x);
        }
        bool initialCopy() const { return false; }
        size_t offset(int x, int y) const
        {
            const Band& b = bands[y / Height];
            const Extent s = b.saved;
            return b.start + size_t(y % Height) * b.pitch +
                   (x - s.lo - (x >= s.right ? s.right - s.left : 0));
        }
    };

    // Allocation failure or too little space saved leaves the original
    // overlay untouched. The two snapshots are identical before pass 1.
    inline bool compact(Plan plan, unsigned char* buf, int plane, int n, int loss, bool wide, RimRow* rim,
                        bool partial = false)
    {
        if(!plan.workers || !rim || n > 256 || plan.w > 65535 || plan.h > 16384) return false;
        const int w = plan.w, h = plan.h;
        const Strips layout(rim, w, h, n, plan.rows, loss);
        if(!layout.samples || layout.samples > plan.plane * 3 / 4) return false;
        plan.plane = layout.samples;
        const Quota quota(plan);
        if(!quota) return false;
        const BigHeld extra = {plan.reserve()};
        if(!extra.p) return false;
        Sample* src = nullptr;
        try { src = (Sample*)BigAlloc(plan.plane * sizeof(Sample)); }
        catch(const std::bad_alloc&) { return false; }
        if(!src) return false;
        const BigHeld source = {src};
        Sample* dst = (Sample*)extra.p;
        plan.convert([&](int y) {
            const auto& b = layout.bands[y / Height];
            const auto& s = b.saved;
            if(!b.pitch) return;
            const size_t pos = b.start + size_t(y % Height) * b.pitch;
            unsigned char* pairs = buf + 2 * size_t(y) * w;
            if(partial)
            {
                rim[y].expose(pairs, s.lo, s.left);
                rim[y].expose(pairs, s.right, s.hi);
            }
            PackEdgeRow(src + pos, pairs + 2 * s.lo, nullptr, plane, s.left - s.lo);
            if(s.right < s.hi)
                PackEdgeRow(src + pos + (s.left - s.lo), pairs + 2 * s.right, nullptr, plane, s.hi - s.right);
            memcpy(dst + pos, src + pos, b.pitch * sizeof(Sample));
        });
        const unsigned char* touched = nullptr;
        const Sample* out = plan.sweep(src, extra.p, n, loss, wide, &touched, layout);
        plan.convert([&](int y) {
            const int j = y / Height;
            const auto& s = layout.bands[j].all;
            // The central body is still 255, even if the blurred border
            // shrank. No positive difference is possible in the old gap.
            rim[y].lo = uint16_t(s.lo);
            rim[y].hi = uint16_t(s.hi);
            // Later full reads must leave even a shrunken inner edge
            // alone. Only the proven constant gap can still be deferred.
            if(partial)
            {
                rim[y].left = uint16_t(s.left);
                rim[y].right = uint16_t(s.right);
            }
            const unsigned char* marks = touched + j * (plan.cols + 2);
            for(int k = 0; k < plan.cols; )
            {
                if(!(marks[k] & Plan::Touched)) { ++k; continue; }
                const int x = k * Width;
                do { ++k; } while(k < plan.cols && (marks[k] & Plan::Touched));
                const int end = (std::min)(w, k * Width);
                UnpackEdgeRow(buf + 2 * (size_t(y)*w + x), nullptr, out + layout.offset(x, y), plane, end - x);
            }
        });
        return true;
    }
}}
