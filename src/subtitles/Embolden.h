#pragma once

#include <algorithm>
#include <cmath>
#include <cstring>
#include <vector>

namespace vsfm {

// \embolden: the strokes of an outline made wider or narrower by moving its points outwards or inwards.
//
// A point goes along the line between the two edges that meet there, so far that both edges keep their direction and move by
// half of what is asked: an upright one by across / 2, a level one by down / 2. FreeType's FT_Outline_EmboldenXY has the same
// rule. A curve's control points move as its ends do.
//
// Where a stroke is thinner than what is taken from it, its two sides change places. The outline then goes round nothing the
// other way, and by the usual rule (whatever an outline goes round is filled) the stroke would come back, thicker and
// thicker. So what is filled is only what the outline goes round the right way: Way says to ScanConvert which that is.
struct FillWay
{
    int way = 0;              // 0: whatever the outline goes round. 1 or -1: what it goes round with an area of that sign
    size_t figure = 0;        // the figure that tells whether the picture is mirrored, as \fry180 does,
    double area = 0;          // and its area before that
    std::vector<BYTE> turned; // figures that count as if they went the other way round; none: no figure does
};

// a figure's area by its points alone, those of its curves too: twice the area, positive if they go clockwise on the screen
inline double FigureArea(const BYTE* types, const POINT* points, size_t n, size_t figure)
{
    size_t from = 0, k = 0;
    for(size_t i = 1; i <= n; i++)
    {
        if(i < n && (types[i] & ~PT_CLOSEFIGURE) != PT_MOVETO && (types[i] & ~PT_CLOSEFIGURE) != PT_MOVETONC) continue;
        if(k++ == figure)
        {
            double area = 0;
            for(size_t a = i - 1, b = from; b < i; a = b++)
                area += (double)points[a].x * points[b].y - (double)points[b].x * points[a].y;
            return area;
        }
        from = i;
    }
    return 0;
}

class Emboldened
{
    struct Pt
    {
        double x, y;
    };
    struct Figure
    {
        size_t from, to;    // its points
        size_t first, last; // and those of its flat outline
        double area, lo[2], hi[2];
        bool root, turned;
    };
    std::vector<Figure> figures;
    std::vector<Pt> flat;
    std::vector<std::vector<unsigned>> rows; // the figures that reach into each strip of the outline
    double top = 0, strip = 0;
    double work = 0; // steps taken to find out which figure lies in which

    static BYTE Kind(BYTE type) { return type & ~PT_CLOSEFIGURE; }
    static bool Begins(BYTE type) { return Kind(type) == PT_MOVETO || Kind(type) == PT_MOVETONC; }

    // the outline with its curves as a few straight edges, in 64ths of a pixel as it will be seen before it is turned
    void Flatten(const BYTE* types, const POINT* points, size_t n, double sx, double sy)
    {
        auto at = [&](size_t i) { return Pt{points[i].x * sx, points[i].y * sy}; };
        for(size_t from = 0; from < n; )
        {
            Figure f = {};
            f.from = from;
            f.to = from + 1;
            while(f.to < n && !Begins(types[f.to])) f.to++;
            f.first = flat.size();
            flat.push_back(at(from));
            for(size_t i = from + 1; i < f.to; i++)
            {
                const BYTE kind = Kind(types[i]);
                const bool spline = kind == PT_BSPLINETO || kind == PT_BSPLINEPATCHTO;
                const size_t p = kind == PT_BSPLINEPATCHTO ? i - 3 : i - 1; // the first of the four points
                if((kind != PT_BEZIERTO && !spline) || i < from + (kind == PT_BSPLINEPATCHTO ? 3 : 1) || p + 3 >= f.to)
                {
                    flat.push_back(at(i));
                    continue;
                }
                const Pt a = at(p), b = at(p + 1), c = at(p + 2), d = at(p + 3);
                for(int k = 1; k <= 4; k++)
                {
                    const double t = k / 4.0, u = 1 - t;
                    const double w0 = spline ? u * u * u / 6 : u * u * u, w3 = spline ? t * t * t / 6 : t * t * t;
                    const double w1 = spline ? (3 * t * t * t - 6 * t * t + 4) / 6 : 3 * u * u * t;
                    const double w2 = 1 - w0 - w1 - w3;
                    flat.push_back({w0 * a.x + w1 * b.x + w2 * c.x + w3 * d.x, w0 * a.y + w1 * b.y + w2 * c.y + w3 * d.y});
                }
                if(kind != PT_BSPLINEPATCHTO) i += 2;
            }
            f.last = flat.size();
            f.lo[0] = f.lo[1] = 1e300;
            f.hi[0] = f.hi[1] = -1e300;
            for(size_t a = f.last - 1, b = f.first; b < f.last; a = b++)
            {
                f.area += flat[a].x * flat[b].y - flat[b].x * flat[a].y;
                f.lo[0] = (std::min)(f.lo[0], flat[b].x);
                f.hi[0] = (std::max)(f.hi[0], flat[b].x);
                f.lo[1] = (std::min)(f.lo[1], flat[b].y);
                f.hi[1] = (std::max)(f.hi[1], flat[b].y);
            }
            figures.push_back(f);
            from = f.to;
        }
    }

    size_t Row(double y) const { return strip > 0 ? (size_t)(std::max)(0.0, (std::min)((y - top) / strip, rows.size() - 1.0)) : 0; }

    void Sort()
    {
        double lo = 1e300, hi = -1e300;
        for(const Figure& f : figures) lo = (std::min)(lo, f.lo[1]), hi = (std::max)(hi, f.hi[1]);
        rows.resize((std::min)(figures.size() / 8 + 1, (size_t)256));
        top = lo;
        strip = (hi - lo) / rows.size();
        for(size_t k = 0; k < figures.size(); k++)
            if(figures[k].area)
                for(size_t r = Row(figures[k].lo[1]); r <= Row(figures[k].hi[1]); r++) rows[r].push_back((unsigned)k);
    }

    // how often a figure goes round a point, clockwise ones positive
    int Around(const Figure& f, Pt p)
    {
        work += 1;
        if(p.x < f.lo[0] || p.x > f.hi[0] || p.y < f.lo[1] || p.y > f.hi[1]) return 0;
        work += (double)(f.last - f.first);
        int n = 0;
        for(size_t i = f.last - 1, j = f.first; j < f.last; i = j++)
        {
            const Pt a = flat[i], b = flat[j];
            if((a.y <= p.y) != (b.y <= p.y) && a.x + (p.y - a.y) * (b.x - a.x) / (b.y - a.y) > p.x) n += b.y > a.y ? 1 : -1;
        }
        return n;
    }

    // four places just inside a figure, at its outermost points
    void Places(const Figure& f, Pt p[4]) const
    {
        for(int k = 0; k < 4; k++) p[k] = flat[f.first];
        for(size_t i = f.first; i < f.last; i++)
        {
            if(flat[i].x < p[0].x) p[0] = flat[i];
            if(flat[i].x > p[1].x) p[1] = flat[i];
            if(flat[i].y < p[2].y) p[2] = flat[i];
            if(flat[i].y > p[3].y) p[3] = flat[i];
        }
        p[0].x += 0.5;
        p[1].x -= 0.5;
        p[2].y += 0.5;
        p[3].y -= 0.5;
    }

    // whether a figure stands by itself, with nothing filled round it: a shape, or one in the hole of another
    bool Root(size_t k)
    {
        Pt p[4];
        Places(figures[k], p);
        int free = 0;
        for(int i = 0; i < 4; i++)
        {
            int n = 0;
            for(unsigned o : rows[Row(p[i].y)])
                if(o != k) n += Around(figures[o], p[i]);
            free += !n;
        }
        return free >= 2;
    }

    // A drawing may have shapes that go clockwise and others that do not; both are filled. Those that go the other way than
    // the largest one are counted turned, together with the holes in them. Letters go one way, and this finds nothing.
    void Turn(int side)
    {
        const double most = 2e7; // steps: a drawing that needs more has its figures taken as they are
        Sort();
        std::vector<unsigned> odd;
        for(size_t k = 0; k < figures.size() && work < most; k++)
            if(figures[k].area * side < 0 && Root(k)) odd.push_back((unsigned)k);
        if(odd.empty() || work >= most) return;
        std::vector<BYTE> root(figures.size());
        for(size_t k = 0; k < figures.size() && work < most; k++) root[k] = figures[k].area && Root(k);
        for(size_t k = 0; k < figures.size() && work < most; k++)
        {
            Figure& f = figures[k];
            if(root[k]) f.turned = f.area * side < 0;
            else if(f.area)
            {
                // the smallest shape round it
                Pt p[4];
                Places(f, p);
                const Figure* in = nullptr;
                for(int i = 0; i < 4 && !in; i++)
                    for(unsigned o : rows[Row(p[i].y)])
                        if(o != k && root[o] && (!in || fabs(figures[o].area) < fabs(in->area)) && Around(figures[o], p[i])) in = &figures[o];
                f.turned = in && in->area * side < 0;
            }
        }
    }

public:
    // across, down: how much wider and thicker, in 64ths of a pixel, once the points have been scaled by sx and sy
    void Move(const BYTE* types, POINT* points, size_t n, double sx, double sy, double across, double down, FillWay& fill)
    {
        fill.way = 0;
        fill.turned.clear();
        if(!n || !sx || !sy) return;
        Flatten(types, points, n, sx, sy);
        const Figure* largest = &figures[0];
        for(const Figure& f : figures)
            if(fabs(f.area) > fabs(largest->area)) largest = &f;
        if(!largest->area) return;
        const int side = largest->area > 0 ? 1 : -1;
        if(figures.size() > 1) Turn(side);

        fill.area = 0;
        std::vector<size_t> firsts; // the first of each run of points that lie in one place
        std::vector<Pt> old, now;
        for(size_t k = 0; k < figures.size(); k++)
        {
            const Figure& f = figures[k];
            if(f.turned)
            {
                fill.turned.resize(figures.size());
                fill.turned[k] = 1;
            }
            if(!f.area) continue;
            // a closed B-spline ends with its first three points once more
            const bool closed = f.to - f.from > 6 && Kind(types[f.to - 1]) == PT_BSPLINEPATCHTO
                                && !memcmp(points + f.from, points + f.to - 3, 3 * sizeof(POINT));
            const size_t to = closed ? f.to - 3 : f.to;
            firsts.clear();
            old.clear();
            for(size_t i = f.from; i < to; i++)
            {
                const Pt p = {points[i].x * sx, points[i].y * sy};
                if(!old.empty() && fabs(p.x - old.back().x) + fabs(p.y - old.back().y) < 1.5) continue;
                firsts.push_back(i);
                old.push_back(p);
            }
            // the last ones may lie where the first one does
            while(old.size() > 1 && fabs(old.back().x - old[0].x) + fabs(old.back().y - old[0].y) < 1.5) old.pop_back();
            const size_t m = old.size();
            if(m < 3) continue;
            const double way = f.turned ? -side : side;
            now.resize(m);
            for(size_t i = 0; i < m; i++)
            {
                const Pt a = old[(i + m - 1) % m], b = old[i], c = old[(i + 1) % m];
                const double la = hypot(b.x - a.x, b.y - a.y), lc = hypot(c.x - b.x, c.y - b.y);
                // outwards from the two edges
                const Pt u = {way * (b.y - a.y) / la, way * (a.x - b.x) / la}, v = {way * (c.y - b.y) / lc, way * (b.x - c.x) / lc};
                const double by = (std::max)(1 + u.x * v.x + u.y * v.y, 0.25); // (a needle's tip does not shoot away)
                now[i] = {b.x + (u.x + v.x) / by * across / 2, b.y + (u.y + v.y) / by * down / 2};
            }
            // a figure turned inside out both ways looks like itself again: there is nothing left of it
            double kept = 0;
            for(size_t i = 0; i < m; i++)
            {
                const size_t j = (i + 1) % m;
                kept += (old[j].x - old[i].x) * (now[j].x - now[i].x) + (old[j].y - old[i].y) * (now[j].y - now[i].y);
            }
            if(kept <= 0) std::fill(now.begin(), now.end(), old[0]);
            for(size_t i = f.from, run = 0; i < to; i++)
            {
                while(run + 1 < firsts.size() && firsts[run + 1] <= i) run++;
                const Pt p = now[run < m ? run : 0];
                points[i].x = (LONG)floor((std::max)(-1e9, (std::min)(p.x / sx, 1e9)) + 0.5);
                points[i].y = (LONG)floor((std::max)(-1e9, (std::min)(p.y / sy, 1e9)) + 0.5);
            }
            if(closed) memcpy(points + to, points + f.from, 3 * sizeof(POINT));
            const double area = FigureArea(types + f.from, points + f.from, f.to - f.from, 0);
            if(fabs(area) > fabs(fill.area))
            {
                fill.area = area;
                fill.figure = k;
            }
        }
        fill.way = sx * sy > 0 ? side : -side;
    }
};
}
