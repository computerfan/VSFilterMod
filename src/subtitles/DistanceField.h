#pragma once

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <vector>

#include "Parallel.h"

namespace vsfm {

// How far each pixel's middle is from the edge of what a coverage covers: below 0 inside, above 0 outside.
//
// The edge is where half of a pixel is covered. It is marked at every place where it crosses a line between two pixels' middles
// that lie beside or above one another. Such a place comes from the coverage of the two pixels: a straight edge that covers this
// much of a pixel, and goes the way the coverage falls, lies exactly there (Cut). So the marks keep their place when the letters
// move by a part of a pixel.
//
// The nearest mark is found exactly, by the two passes of an Euclidean distance transform (P. Felzenszwalb, D. Huttenlocher,
// Distance Transforms of Sampled Functions, Theory of Computing 8, 2012). Marks on a row have a whole y, so for them the nearest in
// each row comes first and then the lowest of the parabolas over the rows; for marks on a column the other way round. Beside the
// edge the straight pieces between the marks count too, and not the marks alone.
class DistanceField
{
public:
    // cover: 0 to 255, step bytes from a pixel to the next, pitch bytes to a row, cw by ch pixels that lie at (cx, cy) of the field.
    // ux, uy: a pixel's size in the unit of the distances. Made: w * h floats. false: nothing has an edge there
    static bool Make(const unsigned char* cover, ptrdiff_t pitch, int step, int cw, int ch, int cx, int cy, int w, int h, float ux, float uy, float* out)
    {
        DistanceField f(cover, pitch, step, cw, ch, cx, cy, w, h, ux, uy);
        return f.Run(out);
    }

private:
    const unsigned char* const m_cover;
    const ptrdiff_t m_pitch;
    const int m_step, m_cw, m_ch, m_cx, m_cy, m_w, m_h;
    const float m_ux, m_uy;
    std::vector<float> m_side, m_down; // where the edge crosses the way from pixel (x, y) to (x + 1, y), to (x, y + 1): 0 to 1; -1: it does not

    DistanceField(const unsigned char* cover, ptrdiff_t pitch, int step, int cw, int ch, int cx, int cy, int w, int h, float ux, float uy)
        : m_cover(cover), m_pitch(pitch), m_step(step), m_cw(cw), m_ch(ch), m_cx(cx), m_cy(cy), m_w(w), m_h(h), m_ux(ux), m_uy(uy) {}

    int At(int x, int y) const
    {
        x -= m_cx;
        y -= m_cy;
        return x < 0 || y < 0 || x >= m_cw || y >= m_ch ? 0 : m_cover[m_pitch * y + (ptrdiff_t)x * m_step];
    }
    static bool In(int a) { return a > 127; }

    // The straight edge through pixel (x, y): (nx, ny) goes straight out of the letters, and the edge is `off` pixels that way from the
    // pixel's middle. false: the pixel is covered whole or not at all, or there is no way out
    bool Cut(int x, int y, float& nx, float& ny, float& off) const
    {
        const int a = At(x, y);
        if(a <= 0 || a >= 255) return false;
        const float r = 1.41421356f;
        const float gx = (float)(At(x - 1, y - 1) - At(x + 1, y - 1) + At(x - 1, y + 1) - At(x + 1, y + 1)) + r * (At(x - 1, y) - At(x + 1, y));
        const float gy = (float)(At(x - 1, y - 1) - At(x - 1, y + 1) + At(x + 1, y - 1) - At(x + 1, y + 1)) + r * (At(x, y - 1) - At(x, y + 1));
        const float g = sqrtf(gx * gx + gy * gy);
        if(!(g > 0)) return false;
        nx = gx / g;
        ny = gy / g;
        // a unit square cut by a line: the corners that it cuts off are triangles, between them the area grows evenly
        const float big = std::max(fabsf(nx), fabsf(ny)), less = std::min(fabsf(nx), fabsf(ny)), c = a * (1.0f / 255);
        const float corner = less / (2 * big);
        if(c < corner) off = sqrtf(2 * big * less * c) - (big + less) / 2;
        else if(c <= 1 - corner) off = (c - 0.5f) * big;
        else off = (big + less) / 2 - sqrtf(2 * big * less * (1 - c));
        return true;
    }
    // where the edge crosses the way from pixel (x, y) to its neighbour on the right, or below: 0 to 1
    float Crossing(int x, int y, bool down) const
    {
        const int x1 = x + !down, y1 = y + down, a = At(x, y), b = At(x1, y1);
        const float even = (127.5f - a) / (float)(b - a);
        float sum = 0, weight = 0;
        for(int k = 0; k < 2; k++)
        {
            float nx, ny, off;
            if(!Cut(k ? x1 : x, k ? y1 : y, nx, ny, off)) continue;
            const float n = down ? ny : nx;
            if(fabsf(n) < 0.3f) continue; // it goes nearly along the way
            const float at = k + off / n, w = k ? even : 1 - even;
            if(!(at > -0.25f && at < 1.25f)) continue;
            sum += at * (w + 1e-3f);
            weight += w + 1e-3f;
        }
        return weight > 0 ? std::min(std::max(sum / weight, 0.0f), 1.0f) : even;
    }

    // the lowest of the parabolas d[q] + (unit (p - q))^2 at every p. d: 1e30 where there is none
    struct Envelope
    {
        std::vector<int> v;
        std::vector<float> z;
        explicit Envelope(int n) : v(n), z(n + 1) {}
        // best: which q it was; -1: none
        void Run(const float* d, int n, float unit, int* best)
        {
            const double uu = (double)unit * unit;
            int k = -1;
            for(int q = 0; q < n; q++)
            {
                if(d[q] >= 1e29f) continue;
                double s = 0;
                while(k >= 0)
                {
                    // where the parabola of q comes to lie below that of v[k]
                    s = (((double)d[q] - d[v[k]]) / uu + (double)(q + v[k]) * (q - v[k])) / (2.0 * (q - v[k]));
                    if(s > z[k]) break;
                    k--;
                }
                v[++k] = q;
                z[k] = k ? (float)s : -1e30f;
            }
            if(k < 0)
            {
                for(int p = 0; p < n; p++) best[p] = -1;
                return;
            }
            for(int p = 0, j = 0; p < n; p++)
            {
                while(j < k && z[j + 1] < p) j++;
                best[p] = v[j];
            }
        }
    };

    struct Best { float dd; int x, y; char down; }; // the nearest mark: on which way it lies

    // the square of the distance from (px, py) to the straight pieces of the edge that begin at the mark m
    float Pieces(float px, float py, const Best& m) const
    {
        const float ax = m.down ? (float)m.x : m.x + Side(m.x, m.y), ay = m.down ? m.y + Down(m.x, m.y) : (float)m.y;
        float dd = m.dd;
        // the two squares of four pixels that have this way as a side
        for(int k = 0; k < 2; k++)
        {
            const int x = m.down ? m.x - k : m.x, y = m.down ? m.y : m.y - k;
            float bx[4], by[4];
            int n = 0;
            const float s[4] = { Side(x, y), Side(x, y + 1), Down(x, y), Down(x + 1, y) };
            if(s[0] >= 0) { bx[n] = x + s[0]; by[n++] = (float)y; }
            if(s[1] >= 0) { bx[n] = x + s[1]; by[n++] = (float)y + 1; }
            if(s[2] >= 0) { bx[n] = (float)x; by[n++] = y + s[2]; }
            if(s[3] >= 0) { bx[n] = (float)x + 1; by[n++] = y + s[3]; }
            if(n != 2) continue; // two pieces cross here: the marks alone will do
            const int q = fabsf(bx[0] - ax) + fabsf(by[0] - ay) < 1e-6f ? 1 : 0;
            const float vx = (bx[q] - ax) * m_ux, vy = (by[q] - ay) * m_uy, wx = (px - ax) * m_ux, wy = (py - ay) * m_uy;
            const float vv = vx * vx + vy * vy;
            if(!(vv > 1e-12f)) continue;
            const float t = std::min(std::max((wx * vx + wy * vy) / vv, 0.0f), 1.0f), ex = wx - t * vx, ey = wy - t * vy;
            dd = std::min(dd, ex * ex + ey * ey);
        }
        return dd;
    }
    float Side(int x, int y) const { return x < 0 || y < 0 || x >= m_w || y >= m_h ? -1.0f : m_side[(size_t)m_w * y + x]; }
    float Down(int x, int y) const { return x < 0 || y < 0 || x >= m_w || y >= m_h ? -1.0f : m_down[(size_t)m_w * y + x]; }

    bool Run(float* out)
    {
        const int w = m_w, h = m_h;
        const size_t size = (size_t)w * h;
        m_side.assign(size, -1.0f);
        m_down.assign(size, -1.0f);
        std::vector<char> any(h, 0);
        const int top = std::max(m_cy - 1, 0), bottom = std::min(m_cy + m_ch, h), left = std::max(m_cx - 1, 0), right = std::min(m_cx + m_cw, w);
        if(bottom <= top || right <= left) return false;
        ParallelRows(bottom - top, (right - left) * 2, [&](int r0, int r1)
        {
            for(int y = top + r0; y < top + r1; y++)
                for(int x = left; x < right; x++)
                {
                    const bool in = In(At(x, y));
                    if(x + 1 < w && In(At(x + 1, y)) != in) { m_side[(size_t)w * y + x] = Crossing(x, y, false); any[y] = 1; }
                    if(y + 1 < h && In(At(x, y + 1)) != in) { m_down[(size_t)w * y + x] = Crossing(x, y, true); any[y] = 1; }
                }
        }, 8, 8192);
        if(std::find(any.begin(), any.end(), (char)1) == any.end()) return false;

        // marks on the rows: the nearest of its row for every pixel, then the parabolas down the columns
        std::vector<Best> best(size);
        std::vector<float> near_(size);
        std::vector<int> which(size);
        ParallelRows(h, w * 2, [&](int r0, int r1)
        {
            for(int y = r0; y < r1; y++)
            {
                const float* const s = &m_side[(size_t)w * y];
                float* const d = &near_[(size_t)w * y];
                int* const at = &which[(size_t)w * y];
                int last = -1;
                for(int x = 0; x < w; x++)
                {
                    if(x && s[x - 1] >= 0) last = x - 1;
                    at[x] = last;
                    d[x] = last < 0 ? 1e30f : x - (last + s[last]);
                }
                last = -1;
                for(int x = w - 1; x >= 0; x--)
                {
                    if(s[x] >= 0) last = x;
                    if(last >= 0 && last + s[last] - x < d[x]) { d[x] = last + s[last] - x; at[x] = last; }
                    if(at[x] >= 0) d[x] = d[x] * m_ux * (d[x] * m_ux);
                }
            }
        }, 8, 8192);
        const int kColumns = 16; // as many columns at a time, side by side in memory
        ParallelRows((w + kColumns - 1) / kColumns, h * kColumns * 8, [&](int b0, int b1)
        {
            Envelope lowest(h);
            std::vector<float> d((size_t)h * kColumns);
            std::vector<int> q(h);
            for(int b = b0; b < b1; b++)
            {
                const int c0 = b * kColumns, n = std::min(kColumns, w - c0);
                for(int y = 0; y < h; y++)
                    for(int c = 0; c < n; c++) d[(size_t)h * c + y] = near_[(size_t)w * y + c0 + c];
                for(int c = 0; c < n; c++)
                {
                    const float* const g = &d[(size_t)h * c];
                    lowest.Run(g, h, m_uy, &q[0]);
                    for(int y = 0; y < h; y++)
                    {
                        Best& m = best[(size_t)w * y + c0 + c];
                        const int r = q[y];
                        m.down = 0;
                        m.dd = 1e30f;
                        if(r < 0) continue;
                        const float e = (y - r) * m_uy;
                        m.dd = g[r] + e * e;
                        m.y = r;
                        m.x = which[(size_t)w * r + c0 + c];
                    }
                }
            }
        }, 1, 8192);

        // marks on the columns: the nearest of its column for every pixel, a row at a time, down and up again
        ParallelRows((w + 63) / 64, h * 64 * 2, [&](int b0, int b1)
        {
            const int c0 = b0 * 64, c1 = std::min(b1 * 64, w);
            std::vector<int> last(c1 - c0, -1);
            for(int y = 0; y < h; y++)
                for(int x = c0; x < c1; x++)
                {
                    const size_t i = (size_t)w * y + x;
                    if(y && m_down[i - w] >= 0) last[x - c0] = y - 1;
                    const int l = last[x - c0];
                    which[i] = l;
                    near_[i] = l < 0 ? 1e30f : y - (l + m_down[(size_t)w * l + x]);
                }
            std::fill(last.begin(), last.end(), -1);
            for(int y = h - 1; y >= 0; y--)
                for(int x = c0; x < c1; x++)
                {
                    const size_t i = (size_t)w * y + x;
                    if(m_down[i] >= 0) last[x - c0] = y;
                    const int l = last[x - c0];
                    if(l >= 0 && l + m_down[(size_t)w * l + x] - y < near_[i]) { near_[i] = l + m_down[(size_t)w * l + x] - y; which[i] = l; }
                    if(which[i] >= 0) near_[i] = near_[i] * m_uy * (near_[i] * m_uy);
                }
        }, 1, 8192);
        const float beside = 2.5f * std::max(m_ux, m_uy);
        ParallelRows(h, w * 8, [&](int r0, int r1)
        {
            Envelope lowest(w);
            std::vector<int> q(w);
            for(int y = r0; y < r1; y++)
            {
                const float* const g = &near_[(size_t)w * y];
                lowest.Run(g, w, m_ux, &q[0]);
                for(int x = 0; x < w; x++)
                {
                    Best m = best[(size_t)w * y + x];
                    if(q[x] >= 0)
                    {
                        const float e = (x - q[x]) * m_ux, dd = g[q[x]] + e * e;
                        if(dd < m.dd)
                        {
                            m.dd = dd;
                            m.x = q[x];
                            m.y = which[(size_t)w * y + q[x]];
                            m.down = 1;
                        }
                    }
                    if(m.dd < beside * beside) m.dd = Pieces((float)x, (float)y, m);
                    const float d = sqrtf(m.dd);
                    out[(size_t)w * y + x] = In(At(x, y)) ? -d : d;
                }
            }
        }, 4, 8192);
        return true;
    }
};
}
