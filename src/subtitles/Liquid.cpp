#include "stdafx.h"
#include "Liquid.h"
#include <math.h>
#include <vector>
#include <algorithm>
#include <climits>
#include <exception>
#include "Parallel.h"
#include "Limits.h"

// \liquid(melt[,firm[,gravity[,viscosity[,floor]]]]): the glyphs as a liquid that holds their shape until it melts.
//
// Each word's glyphs are laid as particles on a lattice, a 240th of the frame's height apart, every particle held to
// its place on the word by a spring. melt (percent) is how much of the glyphs has let go: a particle lets go when the
// melt passes its own mark, the marks spread by noise in patches and lower on the glyphs' lower parts, so that the
// glyphs melt in patches from below. firm (percent) is how stiff the springs are while held: 100 holds the glyphs
// still; less lets them trail and sway as the line moves, softer at the top than at the foot, as a jelly does. Let
// go, the particles fall as a liquid: Clavet's double density relaxation (2005) keeps it from squeezing together and
// holds its surface together, as drops; XSPH viscosity and a drag make it thicker. It lands on the floor, the frame's
// bottom or the script line given, and spreads there (with gravity below 0 it falls up, onto the frame's top or the
// line given).
//
// The word is drawn as an outline traced (marching squares) where the particles' field passes a half: as long as a
// particle stays near its place it carries the glyphs' own coverage around it, so that a glyph that sags is the same
// glyph bent, and as it moves away it turns to a round drop of the coverage it took. The outline takes the place of
// the word's own, so the line's fill, border, shadow, blur and the effects on it are drawn on the liquid as they are
// on the glyphs. A word whose particles all keep their places keeps its own outline.
//
// The simulation runs at 240 steps a second from the line's start and is kept between frames with a checkpoint
// every second: a frame shows the same liquid whichever frames came before it. The steps use only sums, products,
// quotients and square roots of floats, in an order fixed whatever the threads, so that the 32 and 64-bit builds
// agree.

// the same sums in the same order on x86 and x64 (the project builds with /fp:fast), so that both builds move the
// particles alike: the liquid is chaotic, and a last bit grows into another splash in a few seconds
#pragma float_control(precise, on)
#pragma fp_contract(off)

namespace
{
const int kStepsPerSec = 240;
const double kStepMs = 1000.0 / kStepsPerSec;
const float kDt = 1.0f / kStepsPerSec;
const int kCheckEvery = kStepsPerSec;   // steps between checkpoints
const float kH = 2.0f;                  // how far a particle pushes, in spacings
const float kR = 2.0f;                  // how far a particle's share of the shape reaches, in spacings
const float kPress = 0.8f;              // how hard the liquid keeps its density
const float kNear = 0.5f;               // how hard particles keep apart (which holds the surface together)
const int kRelax = 2;                   // density relaxations a step
const float kDamp = 0.15f;              // the springs' damping ratio
const float kFriction = 0.3f;           // the share of the sliding along the floor taken a step
const float kBand = 0.12f;              // the melt over which a particle lets go
const float kXsph0 = 0.05f;             // XSPH viscosity: this, and kXsph1 times the viscosity squared
const float kXsph1 = 1.0f;
const float kDrag = 50;                 // 1/s, times the viscosity squared: the speed against the line taken away
const float kSpacing = 240;             // the frame's height over the lattice's spacing
const float kPatch = 10;                // the patches that let go together, in spacings
const float kBias = 1.2f;               // how much sooner the lower parts let go
const float kMinCov = 0.03f;            // a lattice cell's least coverage to be given a particle
const int kMaxParticles = 60000;        // the lattice is made coarser for a line that would have more
const float kTrail = 0.6f;              // how far a held glyph's springs let it trail its place as a whole
#ifdef _M_X64
const size_t kBudget = (size_t)256 << 20;
#else
const size_t kBudget = (size_t)64 << 20;
#endif

enum { MELT, FIRM, GRAVITY, VISC, FLOOR, NPARAM };
const double kDefault[NPARAM] = {0, 100, 800, 35, -1};

void Clamp(double v[NPARAM])
{
    v[MELT] = max(0.0, min(100.0, v[MELT]));
    v[FIRM] = max(0.0, min(100.0, v[FIRM]));
    v[VISC] = max(0.0, min(100.0, v[VISC]));
}

// the values of a line's \liquid tags at t ms from its start, as CalcAnimation reaches them
void ParamsAt(const std::vector<LiquidOp>& ops, double t, int duration, double v[NPARAM])
{
    for(int q = 0; q < NPARAM; q++) v[q] = kDefault[q];
    for(size_t k = 0; k < ops.size(); k++)
    {
        const LiquidOp& op = ops[k];
        double f = 1;
        if(op.anim)
        {
            const int s = op.t1 ? op.t1 : 0, e = op.t2 ? op.t2 : duration;
            f = t < s ? 0 : t < e ? (op.accel == 1 ? (t - s) / (double)(e - s) : pow((t - s) / (double)(e - s), op.accel)) : 1;
        }
        for(int q = 0; q < NPARAM; q++)
            if(op.given >> q & 1) v[q] += (op.v[q] - v[q]) * f;
    }
    for(int q = 0; q < NPARAM; q++) v[q] = vsfm::Bounded(v[q]);
    Clamp(v);
}

// the least and greatest each value takes over the line (an animated value stays between its ends)
void ParamRange(const std::vector<LiquidOp>& ops, double lo[NPARAM], double hi[NPARAM])
{
    for(int q = 0; q < NPARAM; q++) lo[q] = hi[q] = kDefault[q];
    for(size_t k = 0; k < ops.size(); k++)
        for(int q = 0; q < NPARAM; q++)
        {
            if(!(ops[k].given >> q & 1)) continue;
            lo[q] = min(lo[q], (double)ops[k].v[q]);
            hi[q] = max(hi[q], (double)ops[k].v[q]);
        }
    Clamp(lo);
    Clamp(hi);
}

inline unsigned Hash(unsigned a)
{
    a ^= a >> 16;
    a *= 0x7feb352du;
    a ^= a >> 15;
    a *= 0x846ca68bu;
    a ^= a >> 16;
    return a;
}

inline float Smooth(float t) { return t * t * (3 - 2 * t); }

inline float SmoothStep(float a, float b, float x)
{
    const float t = (x - a) / (b - a);
    return t <= 0 ? 0 : t >= 1 ? 1 : Smooth(t);
}

// value noise, -1..1, on a lattice of unit cells
float Noise(float x, float y, unsigned seed)
{
    const float fx = floorf(x), fy = floorf(y);
    const int ix = (int)fx, iy = (int)fy;
    const float tx = Smooth(x - fx), ty = Smooth(y - fy);
    auto at = [&](int a, int b)
    {
        return (Hash(seed ^ Hash((unsigned)a * 73856093u ^ (unsigned)b * 19349663u)) & 0xffff) / 32767.5f - 1;
    };
    const float v00 = at(ix, iy), v10 = at(ix + 1, iy), v01 = at(ix, iy + 1), v11 = at(ix + 1, iy + 1);
    const float a = v00 + (v10 - v00) * tx, b = v01 + (v11 - v01) * tx;
    return a + (b - a) * ty;
}

// how firmly a particle that lets go at melt thr is held at melt m (0..1): 1 held, 0 let go
inline float Hold(float thr, float m)
{
    return 1 - SmoothStep(thr - kBand, thr + kBand, m);
}

struct State
{
    std::vector<float> x, y, vx, vy;
    void resize(size_t n) { x.resize(n); y.resize(n); vx.resize(n); vy.resize(n); }
    size_t Bytes() const { return (x.capacity() + y.capacity() + vx.capacity() + vy.capacity()) * sizeof(float); }
};

struct Sim
{
    unsigned long long key;
    float s;                                // the lattice's spacing, video pixels
    // each particle: its place from its word's bitmap corner, its word, the coverage it took (0..1), the melt at
    // which it lets go (0..1) and its share of the springs' stiffness
    std::vector<float> ox, oy, m, thr, stiff;
    std::vector<int> word;
    std::vector<int> first;                 // each word's first particle, and the count after the last word
    float rho0;                             // the lattice's density
    float wfull;                            // the lattice's sum of shares of the shape
    State st;                               // after `step` steps
    int step;
    std::vector<float> px, py;              // the places a step before (prevStep)
    int prevStep;
    std::vector<std::pair<int, State> > cps;
    unsigned long long used;
    size_t Bytes() const
    {
        size_t b = sizeof(*this) + st.Bytes() + (ox.capacity() * 5 + px.capacity() * 2) * sizeof(float)
                   + (word.capacity() + first.capacity()) * sizeof(int);
        for(size_t k = 0; k < cps.size(); k++) b += cps[k].second.Bytes();
        return b;
    }
};

std::vector<Sim*> s_sims;
unsigned long long s_clock = 0;
SRWLOCK s_lock = SRWLOCK_INIT;

// particles sorted by the cell of a grid they are in, to find each one's neighbours
struct Grid
{
    float x0, y0, cell;
    int nx, ny;
    std::vector<int> start;     // each cell's first entry in idx, and the count after the last
    std::vector<int> idx;
    std::vector<int> at;        // each particle's cell

    void Build(const float* x, const float* y, int n, float c)
    {
        float lx = x[0], hx = x[0], ly = y[0], hy = y[0];
        for(int i = 1; i < n; i++)
        {
            lx = min(lx, x[i]); hx = max(hx, x[i]);
            ly = min(ly, y[i]); hy = max(hy, y[i]);
        }
        // particles thrown far apart: bigger cells, so that there are not too many (those near one are still about it)
        for(int k = 0; k < 100 && ((hx - lx) / c + 3) * ((hy - ly) / c + 3) > 1e6f; k++) c *= 2;
        cell = c;
        x0 = lx - c;
        y0 = ly - c;
        nx = max(2, min(1000000, (int)((hx - x0) / c) + 2));
        ny = max(2, min(1000000 / nx + 1, (int)((hy - y0) / c) + 2));
        start.assign((size_t)nx * ny + 1, 0);
        at.resize(n);
        for(int i = 0; i < n; i++)
        {
            const int cx = max(0, min(nx - 1, (int)((x[i] - x0) / c))), cy = max(0, min(ny - 1, (int)((y[i] - y0) / c)));
            at[i] = cy * nx + cx;
            start[at[i] + 1]++;
        }
        for(size_t k = 1; k < start.size(); k++) start[k] += start[k - 1];
        idx.resize(n);
        std::vector<int> fill(start.begin(), start.end() - 1);
        for(int i = 0; i < n; i++) idx[fill[at[i]]++] = i;
    }

    // f(j) for every particle in the cells around particle i's, in a fixed order
    template<class F> void Around(int i, F f) const
    {
        const int cx = at[i] % nx, cy = at[i] / nx;
        for(int yy = max(0, cy - 1); yy <= min(ny - 1, cy + 1); yy++)
            for(int xx = max(0, cx - 1); xx <= min(nx - 1, cx + 1); xx++)
            {
                const int c = yy * nx + xx;
                // (a whole glyph squeezed onto the floor's line would have every particle look at every other)
                const int e = min(start[c + 1], start[c] + vsfm::kMostNear);
                for(int k = start[c]; k < e; k++) f(idx[k]);
            }
    }
};

struct Work
{
    Grid grid;
    std::vector<float> rx0, ry0, rx1, ry1;  // the particles' places on the words at a step's start and end
    std::vector<float> px, py, rho, rhoN, dx, dy, vx2, vy2;
    std::vector<unsigned char> kin;         // held still on the word
    std::vector<float> hold;                // how firmly each is held (1: held, 0: let go)
    std::vector<float> wc;                  // each word's held particles: how far their centre trails the word's, and
                                            // its speed against the word's (x, y, vx, vy a word)
};
Work s_work; // kept between calls (under s_lock)

struct StepIn
{
    double v[NPARAM];
    double g;           // gravity, video pixels a second squared
    double floorY;      // where it lands, video pixels
    int fw;
};

// in blocks of particles, on all cores
template<class F> void Blocks(int n, F f)
{
    const int B = 512;
    vsfm::ParallelFor((n + B - 1) / B, [&](int b)
    {
        const int e = min(n, (b + 1) * B);
        for(int i = b * B; i < e; i++) f(i);
    });
}

// one step of 1/240 s, the places on the words being w.rx0, w.ry0 at its start and w.rx1, w.ry1 at its end
void Step(Sim& S, const StepIn& in, Work& w)
{
    const int n = (int)S.ox.size();
    const float s = S.s, h = kH * s, dt = kDt;
    const float melt = (float)(in.v[MELT] / 100);
    const bool still = in.v[FIRM] >= 100;
    const float wf = (float)(2 * 3.14159265358979 * (0.3 + 9.7 * in.v[FIRM] / 100)); // the springs' pace, radians a second
    const float g = (float)in.g;
    const float visc = (float)(in.v[VISC] / 100);
    const float xsph = kXsph0 + kXsph1 * visc * visc;
    const float drag = kDrag * visc * visc;
    float* x = S.st.x.data();
    float* y = S.st.y.data();
    float* vx = S.st.vx.data();
    float* vy = S.st.vy.data();
    w.px.resize(n); w.py.resize(n); w.kin.resize(n);
    w.rho.resize(n); w.rhoN.resize(n); w.dx.resize(n); w.dy.resize(n); w.vx2.resize(n); w.vy2.resize(n);
    w.hold.resize(n);

    // each word's held particles: where their centre is, and how fast it goes, against the word's (Mueller et al.'s
    // shape matching, 2005, without the turn: each particle is held to its place moved by part of that, so that a soft
    // glyph trails its line as a whole and bends only a little)
    const int nw = (int)S.first.size() - 1;
    w.wc.assign((size_t)4 * nw, 0.0f);
    for(int k = 0; k < nw; k++)
    {
        float sa = 0, sx = 0, sy = 0, su = 0, sv = 0;
        for(int i = S.first[k]; i < S.first[k + 1]; i++)
        {
            const float h1 = w.hold[i] = Hold(S.thr[i], melt);
            if(h1 <= 0) continue;
            const float a = h1 * h1;    // as the springs' pull goes
            const float rvx = (w.rx1[i] - w.rx0[i]) / dt, rvy = (w.ry1[i] - w.ry0[i]) / dt;
            sa += a;
            sx += a * (x[i] - w.rx0[i]);
            sy += a * (y[i] - w.ry0[i]);
            su += a * (vx[i] - rvx);
            sv += a * (vy[i] - rvy);
        }
        if(sa > 0)
        {
            w.wc[4 * k] = kTrail * sx / sa;
            w.wc[4 * k + 1] = kTrail * sy / sa;
            w.wc[4 * k + 2] = kTrail * su / sa;
            w.wc[4 * k + 3] = kTrail * sv / sa;
        }
    }

    // gravity, the springs, the words' move
    Blocks(n, [&](int i)
    {
        const float a = w.hold[i];
        const float rvx = (w.rx1[i] - w.rx0[i]) / dt, rvy = (w.ry1[i] - w.ry0[i]) / dt;
        w.px[i] = x[i];
        w.py[i] = y[i];
        if(still && a >= 1)
        {
            w.kin[i] = 1;
            x[i] = w.rx1[i];
            y[i] = w.ry1[i];
            vx[i] = rvx;
            vy[i] = rvy;
            return;
        }
        w.kin[i] = 0;
        // (gravity takes a particle as far as it has let go: a held glyph keeps its shape, and only wobbles)
        float ux = vx[i], uy = vy[i] + g * (1 - a) * dt;
        if(drag > 0)
        {
            const float k = 1 / (1 + drag * dt);
            ux = rvx + (ux - rvx) * k;
            uy = rvy + (uy - rvy) * k;
        }
        if(a > 0)
        {
            const float* c = &w.wc[4 * S.word[i]];
            const float om = wf * a * a * S.stiff[i];    // (softer as it lets go)
            ux += dt * (om * om * (w.rx0[i] + c[0] - x[i]) + 2 * kDamp * om * (rvx + c[2] - ux));
            uy += dt * (om * om * (w.ry0[i] + c[1] - y[i]) + 2 * kDamp * om * (rvy + c[3] - uy));
        }
        vx[i] = ux;
        vy[i] = uy;
        x[i] += ux * dt;
        y[i] += uy * dt;
    });

    // the density kept, the particles apart
    w.grid.Build(x, y, n, h);
    const float ih = 1 / h, h2 = h * h;
    for(int it = 0; it < kRelax; it++)
    {
        Blocks(n, [&](int i)
        {
            float r = 0, rn = 0;
            const float xi = x[i], yi = y[i];
            w.grid.Around(i, [&](int j)
            {
                if(j == i) return;
                const float ex = x[j] - xi, ey = y[j] - yi, d2 = ex * ex + ey * ey;
                if(d2 >= h2) return;
                const float u = 1 - sqrtf(d2) * ih;
                r += u * u;
                rn += u * u * u;
            });
            w.rho[i] = r;
            w.rhoN[i] = rn;
        });
        Blocks(n, [&](int i)
        {
            w.dx[i] = w.dy[i] = 0;
            if(w.kin[i]) return;
            float ax = 0, ay = 0;
            const float xi = x[i], yi = y[i], ri = w.rho[i], rni = w.rhoN[i];
            const float hi = w.hold[i];
            w.grid.Around(i, [&](int j)
            {
                // (as far as both are held, their springs keep them apart, not the liquid)
                const float f = 1 - hi * w.hold[j];
                if(j == i || f <= 0) return;
                float ex = x[j] - xi, ey = y[j] - yi;
                const float d2 = ex * ex + ey * ey;
                if(d2 >= h2) return;
                float d = sqrtf(d2);
                if(d < 1e-4f * s)
                {
                    // on top of each other: apart along a way of their own
                    const unsigned q = Hash((unsigned)(i < j ? i * 7919 + j : j * 7919 + i));
                    ex = (q & 1) ? 1.0f : -1.0f;
                    ey = (q & 2) ? 0.5f : -0.5f;
                    if(i > j) { ex = -ex; ey = -ey; }
                    d = 1;
                }
                const float u = 1 - d * ih;
                const float D = s * (kPress * ((ri + w.rho[j]) * 0.5f - S.rho0) * u + kNear * ((rni + w.rhoN[j]) * 0.5f) * u * u);
                const float share = (w.kin[j] ? 1.0f : 0.5f) * f;
                ax -= D * share * ex / d;
                ay -= D * share * ey / d;
            });
            w.dx[i] = ax;
            w.dy[i] = ay;
        });
        Blocks(n, [&](int i)
        {
            x[i] += w.dx[i];
            y[i] += w.dy[i];
        });
    }

    // the floor and the frame's sides; the speed from the way moved
    const float lo = s * 0.5f, hi = (float)in.fw - s * 0.5f;
    const float fl = (float)in.floorY + (g >= 0 ? -s * 0.5f : s * 0.5f);
    const float vmax = 0.5f * h / dt;
    Blocks(n, [&](int i)
    {
        if(w.kin[i]) return;
        if(g >= 0 ? y[i] > fl : y[i] < fl)
        {
            y[i] = fl;
            x[i] = w.px[i] + (x[i] - w.px[i]) * (1 - kFriction);
        }
        x[i] = x[i] < lo ? lo : x[i] > hi ? hi : x[i];
        // (no faster than half its reach a step, against the word it belongs to)
        const float rvx = (w.rx1[i] - w.rx0[i]) / dt, rvy = (w.ry1[i] - w.ry0[i]) / dt;
        float ux = (x[i] - w.px[i]) / dt - rvx, uy = (y[i] - w.py[i]) / dt - rvy;
        const float sp2 = ux * ux + uy * uy;
        if(sp2 > vmax * vmax)
        {
            const float k = vmax / sqrtf(sp2);
            ux *= k;
            uy *= k;
        }
        vx[i] = ux + rvx;
        vy[i] = uy + rvy;
    });

    // viscosity: each particle's speed drawn towards its neighbours'
    Blocks(n, [&](int i)
    {
        w.vx2[i] = vx[i];
        w.vy2[i] = vy[i];
        if(w.kin[i]) return;
        float sw = 0, sx = 0, sy = 0;
        const float xi = x[i], yi = y[i], ui = vx[i], vi = vy[i];
        w.grid.Around(i, [&](int j)
        {
            if(j == i) return;
            const float ex = x[j] - xi, ey = y[j] - yi, d2 = ex * ex + ey * ey;
            if(d2 >= h2) return;
            const float u = 1 - sqrtf(d2) * ih, q = u * u;
            sw += q;
            sx += q * (vx[j] - ui);
            sy += q * (vy[j] - vi);
        });
        if(sw > 0)
        {
            w.vx2[i] = ui + xsph * sx / sw;
            w.vy2[i] = vi + xsph * sy / sw;
        }
    });
    S.st.vx.swap(w.vx2);
    S.st.vy.swap(w.vy2);
}

// where the line's \move puts it at t ms from its start, in eighths of a pixel, as Render works it out
void MovedTo(const LiquidLine& L, double t, int& x, int& y)
{
    x = y = 0;
    if(!L.moving) return;
    if(t <= L.mt1 || (L.mx1 == L.mx2 && L.my1 == L.my2)) x = L.mx1, y = L.my1;
    else if(L.mt1 < t && t < L.mt2)
    {
        const double f = (t - L.mt1) / (L.mt2 - L.mt1);
        x = (int)((1 - f) * L.mx1 + f * L.mx2);
        y = (int)((1 - f) * L.my1 + f * L.my2);
    }
    else x = L.mx2, y = L.my2;
}

// the lattice's density and its sum of shares of the shape, from a patch of it
void LatticeSums(float& rho0, float& wfull)
{
    rho0 = 0;
    for(int j = -3; j <= 3; j++)
        for(int i = -3; i <= 3; i++)
        {
            if(!i && !j) continue;
            const float d = sqrtf((float)(i * i + j * j));
            if(d >= kH) continue;
            const float u = 1 - d / kH;
            rho0 += u * u;
        }
    // the shares at points spread over a cell, averaged
    double sum = 0;
    int cnt = 0;
    for(int b = 0; b < 4; b++)
        for(int a = 0; a < 4; a++)
        {
            const float qx = (a + 0.5f) / 4, qy = (b + 0.5f) / 4;
            float W = 0;
            for(int j = -4; j <= 4; j++)
                for(int i = -4; i <= 4; i++)
                {
                    const float ex = i - qx, ey = j - qy, d2 = (ex * ex + ey * ey) / (kR * kR);
                    if(d2 >= 1) continue;
                    const float u = 1 - d2;
                    W += u * u * u;
                }
            sum += W;
            cnt++;
        }
    wfull = (float)(sum / cnt);
}

// the particles from the words' coverage: the same in every frame, as the words are painted at a whole pixel. They lie
// on one lattice across the frame, so a line gets the same ones however it is split into words (syllables)
Sim* Seed(const LiquidLine& L, int fh, const double* bx, const double* by, unsigned seed)
{
    Sim* S = new Sim();
    float s = (float)(fh / kSpacing);
    for(int tries = 0; tries < 4; tries++)
    {
        S->ox.clear(); S->oy.clear(); S->m.clear(); S->word.clear(); S->first.clear();
        for(int k = 0; k < L.nwords; k++)
        {
            const LiquidWord& W = L.words[k];
            S->first.push_back((int)S->ox.size());
            const int I0 = (int)floor(bx[k] / s), I1 = (int)ceil((bx[k] + W.w) / s);
            const int J0 = (int)floor(by[k] / s), J1 = (int)ceil((by[k] + W.h) / s);
            for(int j = J0; j < J1; j++)
            {
                const int v0 = max(0, (int)ceil(j * (double)s - by[k] - 0.5));
                const int v1 = min(W.h, (int)ceil((j + 1) * (double)s - by[k] - 0.5));
                for(int i = I0; i < I1; i++)
                {
                    const int u0 = max(0, (int)ceil(i * (double)s - bx[k] - 0.5));
                    const int u1 = min(W.w, (int)ceil((i + 1) * (double)s - bx[k] - 0.5));
                    int sum = 0, cnt = 0;
                    for(int v = v0; v < v1; v++)
                    {
                        const unsigned char* row = W.cov + (size_t)v * W.pitch;
                        for(int u = u0; u < u1; u++)
                        {
                            sum += min(64, (int)row[(size_t)u * W.step]);
                            cnt++;
                        }
                    }
                    if(!cnt) continue;
                    const float m = sum / (64.0f * cnt);
                    if(m < kMinCov) continue;
                    S->ox.push_back((float)((i + 0.5) * s - bx[k]));
                    S->oy.push_back((float)((j + 0.5) * s - by[k]));
                    S->m.push_back(min(1.0f, m));
                    S->word.push_back(k);
                }
            }
        }
        S->first.push_back((int)S->ox.size());
        if((int)S->ox.size() <= kMaxParticles) break;
        s *= sqrtf((float)S->ox.size() / kMaxParticles) * 1.02f;
    }
    S->s = s;
    const int n = (int)S->ox.size();

    // where each lets go, and how stiffly it is held: in patches a few spacings wide, the glyphs' lower parts first
    float ylo = 1e30f, yhi = -1e30f;
    for(int i = 0; i < n; i++)
    {
        const float Y = (float)by[S->word[i]] + S->oy[i];
        ylo = min(ylo, Y);
        yhi = max(yhi, Y);
    }
    S->thr.resize(n);
    S->stiff.resize(n);
    const float patch = 1 / (kPatch * s);
    for(int i = 0; i < n; i++)
    {
        const float X = (float)bx[S->word[i]] + S->ox[i], Y = (float)by[S->word[i]] + S->oy[i];
        const float low = yhi > ylo ? (Y - ylo) / (yhi - ylo) : 0.5f;
        const unsigned cell = (unsigned)(int)floorf(X / s) * 73856093u ^ (unsigned)(int)floorf(Y / s) * 19349663u;
        const float jit = ((Hash(seed ^ Hash(cell + 77u)) & 0xffff) / 65535.0f - 0.5f) * 0.06f;
        float t = 0.5f + 0.75f * Noise(X * patch, Y * patch, seed) - kBias * (low - 0.5f) + jit;
        t = t < 0 ? 0 : t > 1 ? 1 : t;
        S->thr[i] = kBand + 0.02f + (1 - 2 * kBand - 0.04f) * t;
        // (stiffer at the foot than at the top, so that a soft glyph sways from its foot as a jelly does)
        float k = (1 + 0.25f * Noise(X * patch * 0.5f + 31.7f, Y * patch * 0.5f + 12.3f, seed ^ 0x5bd1e995u))
            * (0.65f + 0.7f * low);
        S->stiff[i] = k < 0.5f ? 0.5f : k > 1.5f ? 1.5f : k;
    }
    LatticeSums(S->rho0, S->wfull);
    return S;
}

// the places of the particles on their words at t ms
void PlacesAt(const Sim& S, const LiquidLine& L, const double* bx, const double* by, double t, float* rx, float* ry)
{
    int mx, my;
    MovedTo(L, t, mx, my);
    const int nw = L.nwords;
    for(int k = 0; k < nw; k++)
    {
        const float ox = (float)(bx[k] + mx / 8.0), oy = (float)(by[k] + my / 8.0);
        for(int i = S.first[k]; i < S.first[k + 1]; i++)
        {
            rx[i] = ox + S.ox[i];
            ry[i] = oy + S.oy[i];
        }
    }
}

inline float CovAt(const LiquidWord& W, float u, float v)
{
    // bilinear, pixel centres at half pixels, nothing beyond the bitmap
    u -= 0.5f;
    v -= 0.5f;
    if(u <= -1 || v <= -1 || u >= W.w || v >= W.h) return 0;
    const float fu = floorf(u), fv = floorf(v);
    const int a = (int)fu, b = (int)fv;
    const float tu = u - fu, tv = v - fv;
    auto px = [&](int aa, int bb) -> float
    {
        if(aa < 0 || bb < 0 || aa >= W.w || bb >= W.h) return 0;
        return (float)min(64, (int)W.cov[(size_t)bb * W.pitch + (size_t)aa * W.step]);
    };
    const float c00 = px(a, b), c10 = px(a + 1, b), c01 = px(a, b + 1), c11 = px(a + 1, b + 1);
    const float top = c00 + (c10 - c00) * tu, bot = c01 + (c11 - c01) * tu;
    return (top + (bot - top) * tv) * (1.0f / 64);
}

// the line's liquid: every particle's share of the shape, and of the liquid, summed over pixel centres
struct LineField
{
    int X0, Y0, NX, NY;
    std::vector<float> W, L;
    float at(const std::vector<float>& a, int X, int Y) const
    {
        X -= X0;
        Y -= Y0;
        return X < 0 || Y < 0 || X >= NX || Y >= NY ? 0 : a[(size_t)Y * NX + X];
    }
};

void LineSums(const Sim& S, const float* xd, const float* yd, const float* lw, LineField& F, int fw, int fh)
{
    const int n = (int)S.ox.size();
    const float R = kR * S.s, R2 = R * R, iR2 = 1 / R2;
    float lx = 1e30f, hx = -1e30f, ly = 1e30f, hy = -1e30f;
    for(int i = 0; i < n; i++)
    {
        lx = min(lx, xd[i]); hx = max(hx, xd[i]);
        ly = min(ly, yd[i]); hy = max(hy, yd[i]);
    }
    F.X0 = max(-2, (int)floorf(lx - R) - 1);
    F.Y0 = max(-2, (int)floorf(ly - R) - 1);
    F.NX = max(0, min(fw + 2, (int)ceilf(hx + R) + 1) - F.X0);
    F.NY = max(0, min(fh + 2, (int)ceilf(hy + R) + 1) - F.Y0);
    F.W.assign((size_t)F.NX * F.NY, 0.0f);
    F.L.assign((size_t)F.NX * F.NY, 0.0f);
    for(int i = 0; i < n; i++)
    {
        const int ax = max(F.X0, (int)ceilf(xd[i] - R - 0.5f)), bx = min(F.X0 + F.NX - 1, (int)floorf(xd[i] + R - 0.5f));
        const int ay = max(F.Y0, (int)ceilf(yd[i] - R - 0.5f)), by = min(F.Y0 + F.NY - 1, (int)floorf(yd[i] + R - 0.5f));
        for(int Y = ay; Y <= by; Y++)
        {
            const float ey = Y + 0.5f - yd[i];
            float* wr = &F.W[(size_t)(Y - F.Y0) * F.NX - F.X0];
            float* lr = &F.L[(size_t)(Y - F.Y0) * F.NX - F.X0];
            for(int X = ax; X <= bx; X++)
            {
                const float ex = X + 0.5f - xd[i], d2 = ex * ex + ey * ey;
                if(d2 >= R2) continue;
                const float u = 1 - d2 * iR2, wt = u * u * u;
                wr[X] += wt;
                lr[X] += wt * lw[i];
            }
        }
    }
}

// the word's outline from its particles at (xd, yd), its bitmap's corner now at (cx, cy): its glyphs carried by its
// own particles, and the line's liquid where its own particles have a fair share of it
void Outline(const Sim& S, int k, const float* xd, const float* yd, const float* lq, const LineField& LF, LiquidWord& W,
             int fw, int fh)
{
    W.pts.clear();
    W.types.clear();
    const int i0 = S.first[k], i1 = S.first[k + 1];
    if(i1 <= i0) return;
    const float s = S.s;
    const float cx = (float)W.x, cy = (float)W.y;
    float most = 0;
    float lx = 1e30f, hx = -1e30f, ly = 1e30f, hy = -1e30f;
    for(int i = i0; i < i1; i++)
    {
        const float dx = xd[i] - (cx + S.ox[i]), dy = yd[i] - (cy + S.oy[i]);
        most = max(most, max(fabsf(dx), fabsf(dy)));
        lx = min(lx, xd[i]); hx = max(hx, xd[i]);
        ly = min(ly, yd[i]); hy = max(hy, yd[i]);
    }
    if(most < 0.02f) return; // its own shape
    W.changed = true;

    const float R = kR * s, R2 = R * R, iR2 = 1 / R2;
    // the field's nodes: pixel centres, a node of nothing all round
    const int X0 = max(-2, (int)floorf(lx - R) - 1), X1 = min(fw + 2, (int)ceilf(hx + R) + 1);
    const int Y0 = max(-2, (int)floorf(ly - R) - 1), Y1 = min(fh + 2, (int)ceilf(hy + R) + 1);
    if(X1 <= X0 || Y1 <= Y0) return;
    const int NX = X1 - X0 + 2, NY = Y1 - Y0 + 2; // with the ring
    const size_t N = (size_t)NX * NY;
    std::vector<float> Wsum(N, 0.0f), Csum(N, 0.0f);
    for(int i = i0; i < i1; i++)
    {
        const float dx = xd[i] - (cx + S.ox[i]), dy = yd[i] - (cy + S.oy[i]);
        const float l = lq[i];
        const int ax = max(X0, (int)ceilf(xd[i] - R - 0.5f)), bx = min(X1 - 1, (int)floorf(xd[i] + R - 0.5f));
        const int ay = max(Y0, (int)ceilf(yd[i] - R - 0.5f)), by = min(Y1 - 1, (int)floorf(yd[i] + R - 0.5f));
        for(int Y = ay; Y <= by; Y++)
        {
            const float ey = Y + 0.5f - yd[i];
            const size_t row = (size_t)(Y - Y0 + 1) * NX + 1 - X0;
            for(int X = ax; X <= bx; X++)
            {
                const float ex = X + 0.5f - xd[i], d2 = ex * ex + ey * ey;
                if(d2 >= R2) continue;
                const float u = 1 - d2 * iR2, wt = u * u * u;
                const size_t q = row + X;
                Wsum[q] += wt;
                if(l < 1) Csum[q] += wt * (1 - l) * CovAt(W, X + 0.5f - dx - cx, Y + 0.5f - dy - cy);
            }
        }
    }
    const float iwf = 1 / S.wfull;
    std::vector<float>& F = Wsum; // the field, in place
    for(int j = 1; j + 1 < NY; j++)
        for(int i = 1; i + 1 < NX; i++)
        {
            const size_t q = (size_t)j * NX + i;
            const float Wq = Wsum[q];
            if(Wq <= 1e-6f) { F[q] = 0; continue; }
            const int X = X0 - 1 + i, Y = Y0 - 1 + j;
            const float Wa = LF.at(LF.W, X, Y);
            const float share = Wa > 0 ? Wq / Wa : 1;
            F[q] = Csum[q] / Wq * SmoothStep(0.12f, 0.3f, Wq * iwf) + LF.at(LF.L, X, Y) * iwf * SmoothStep(0.15f, 0.4f, share);
        }

    // marching squares: each edge where the field crosses a half starts one segment and ends one, with the inside on
    // the same hand all round
    const float iso = 0.5f;
    std::vector<int> next(2 * N, -1);
    auto H = [&](int i, int j) { return (int)(2 * ((size_t)j * NX + i)); };
    auto V = [&](int i, int j) { return (int)(2 * ((size_t)j * NX + i) + 1); };
    for(int j = 0; j + 1 < NY; j++)
        for(int i = 0; i + 1 < NX; i++)
        {
            const float c[4] = {F[(size_t)j * NX + i], F[(size_t)j * NX + i + 1], F[(size_t)(j + 1) * NX + i + 1],
                                F[(size_t)(j + 1) * NX + i]};
            const bool in[4] = {c[0] > iso, c[1] > iso, c[2] > iso, c[3] > iso};
            if(in[0] == in[1] && in[1] == in[2] && in[2] == in[3]) continue;
            // the edges walked round the cell: top, right, bottom, left
            const int e[4] = {H(i, j), V(i + 1, j), H(i, j + 1), V(i, j)};
            int xs[4], xt[4], nx = 0; // the crossings in the walk's order, and whether each enters the inside
            for(int q = 0; q < 4; q++)
                if(in[q] != in[(q + 1) & 3])
                {
                    xs[nx] = q;
                    xt[nx] = in[(q + 1) & 3] ? 1 : 0;
                    nx++;
                }
            if(nx == 2)
            {
                const int L = xt[0] ? xs[1] : xs[0], E = xt[0] ? xs[0] : xs[1];
                next[e[L]] = e[E];
            }
            else if(nx == 4)
            {
                // a saddle: the inside joined through the middle, or two corners of it apart
                const bool joined = (c[0] + c[1] + c[2] + c[3]) * 0.25f > iso;
                for(int a = 0; a < 4; a++)
                {
                    if(xt[a]) continue; // a leaving crossing
                    const int E = joined ? xs[(a + 1) & 3] : xs[(a + 3) & 3];
                    next[e[xs[a]]] = e[E];
                }
            }
        }
    auto point = [&](int id, double& px, double& py)
    {
        const size_t node = (size_t)id >> 1;
        const int i = (int)(node % NX), j = (int)(node / NX);
        const bool vert = (id & 1) != 0;
        const float fa = F[node], fb = vert ? F[node + NX] : F[node + 1];
        const float t = (iso - fa) / (fb - fa);
        px = X0 - 1 + i + 0.5 + (vert ? 0 : t);
        py = Y0 - 1 + j + 0.5 + (vert ? t : 0);
    };
    for(size_t q = 0; q < next.size(); q++)
    {
        if(next[q] < 0) continue;
        int cur = (int)q;
        bool firstPt = true;
        const size_t begin = W.pts.size();
        while(cur >= 0)
        {
            double px, py;
            point(cur, px, py);
            POINT p = {(LONG)floor(px * 64 + 0.5), (LONG)floor(py * 64 + 0.5)};
            if(firstPt || p.x != W.pts.back().x || p.y != W.pts.back().y)
            {
                W.pts.push_back(p);
                W.types.push_back(firstPt ? PT_MOVETO : PT_LINETO);
            }
            firstPt = false;
            const int nx = next[cur];
            next[cur] = -1;
            cur = nx;
        }
        if(W.pts.size() - begin < 3)
        {
            W.pts.resize(begin);
            W.types.resize(begin);
        }
    }
}

inline unsigned long long Mix(unsigned long long h, const void* data, size_t n)
{
    const unsigned char* b = (const unsigned char*)data;
    for(size_t i = 0; i < n; i++) { h ^= b[i]; h *= 1099511628211ULL; }
    return h;
}
}

bool LiquidIdle(const std::vector<LiquidOp>& ops)
{
    if(ops.empty()) return true;
    double lo[NPARAM], hi[NPARAM];
    ParamRange(ops, lo, hi);
    return hi[MELT] <= 0 && lo[FIRM] >= 100;
}

bool LiquidShape(int fw, int fh, LiquidLine& L)
{
    for(int k = 0; k < L.nwords; k++)
    {
        L.words[k].pts.clear();
        L.words[k].types.clear();
        L.words[k].changed = false;
    }
    if(fw <= 0 || fh <= 0 || !L.ops || LiquidIdle(*L.ops) || !L.words || L.nwords <= 0) return false;

    AcquireSRWLockExclusive(&s_lock);
    struct Unlock { ~Unlock() { ReleaseSRWLockExclusive(&s_lock); } } unlockAtEnd;
    // (left for lack of memory, perhaps in the middle of a step: the simulations go, and begin again when there is some)
    struct Drop
    {
        ~Drop()
        {
            if(!std::uncaught_exception()) return;
            for(size_t k = 0; k < s_sims.size(); k++) delete s_sims[k];
            s_sims.clear();
        }
    } dropWhenThrown;

    // the line and its glyphs' coverage
    unsigned long long key = L.key;
    std::vector<double> bx(L.nwords), by(L.nwords); // the words' bitmaps' corners without the move
    int nowX, nowY;
    MovedTo(L, L.time, nowX, nowY);
    for(int k = 0; k < L.nwords; k++)
    {
        const LiquidWord& W = L.words[k];
        const int dims[2] = {W.w, W.h};
        key = Mix(key, dims, sizeof(dims));
        for(int v = 0; v < W.h; v++)
            for(int u = 0; u < W.w; u++)
            {
                const unsigned char c = W.cov[(size_t)v * W.pitch + (size_t)u * W.step];
                key = Mix(key, &c, 1);
            }
        bx[k] = W.x - nowX / 8.0;
        by[k] = W.y - nowY / 8.0;
        const double frac[2] = {bx[k] - floor(bx[k]), by[k] - floor(by[k])};
        key = Mix(key, frac, sizeof(frac));
    }
    const int dims[2] = {fw, fh};
    key = Mix(key, dims, sizeof(dims));

    Sim* S = NULL;
    for(size_t k = 0; k < s_sims.size() && !S; k++)
        if(s_sims[k]->key == key) S = s_sims[k];
    if(!S)
    {
        S = Seed(L, fh, bx.data(), by.data(), L.seed);
        S->key = key;
        S->step = 0;
        S->prevStep = -1;
        const int n = (int)S->ox.size();
        S->st.resize(n);
        PlacesAt(*S, L, bx.data(), by.data(), 0, S->st.x.data(), S->st.y.data());
        std::fill(S->st.vx.begin(), S->st.vx.end(), 0.0f);
        std::fill(S->st.vy.begin(), S->st.vy.end(), 0.0f);
        s_sims.push_back(S);
    }
    S->used = ++s_clock;
    const int n = (int)S->ox.size();
    if(n <= 0) return false;

    // the steps up to the frame: K is the first at or after it
    Work& w = s_work;
    const int K = (int)floor(L.time / kStepMs) + 1;
    const float frac = (float)(L.time / kStepMs - (K - 1));
    if(!(S->step == K && S->prevStep == K - 1))
    {
        if(S->step > K - 1)
        {
            int best = -1;
            for(int c = 0; c < (int)S->cps.size(); c++)
                if(S->cps[c].first <= K - 1 && (best < 0 || S->cps[c].first > S->cps[best].first)) best = c;
            if(best >= 0)
            {
                S->st = S->cps[best].second;
                S->step = S->cps[best].first;
            }
            else
            {
                S->step = 0;
                PlacesAt(*S, L, bx.data(), by.data(), 0, S->st.x.data(), S->st.y.data());
                std::fill(S->st.vx.begin(), S->st.vx.end(), 0.0f);
                std::fill(S->st.vy.begin(), S->st.vy.end(), 0.0f);
            }
            S->prevStep = -1;
        }
        w.rx0.resize(n); w.ry0.resize(n); w.rx1.resize(n); w.ry1.resize(n);
        StepIn in;
        in.fw = fw;
        while(S->step < K)
        {
            if(S->step == K - 1)
            {
                S->px = S->st.x;
                S->py = S->st.y;
                S->prevStep = K - 1;
            }
            const double t0 = S->step * kStepMs, t1 = (S->step + 1) * kStepMs;
            ParamsAt(*L.ops, t1, L.duration, in.v);
            in.g = in.v[GRAVITY] * L.scaley;
            in.floorY = in.v[FLOOR] >= 0 ? in.v[FLOOR] * L.scaley : in.g >= 0 ? fh : 0;
            PlacesAt(*S, L, bx.data(), by.data(), t0, w.rx0.data(), w.ry0.data());
            PlacesAt(*S, L, bx.data(), by.data(), t1, w.rx1.data(), w.ry1.data());
            Step(*S, in, w);
            S->step++;
            if(S->step % kCheckEvery == 0)
            {
                bool have = false;
                for(size_t c = 0; c < S->cps.size() && !have; c++) have = S->cps[c].first == S->step;
                if(!have) S->cps.push_back(std::make_pair(S->step, S->st));
            }
        }
    }

    // the particles between the last two steps, each word's outline from its own
    // (those held still exactly in their places, where the line is drawn)
    double v[NPARAM];
    ParamsAt(*L.ops, L.time, L.duration, v);
    const float meltNow = (float)(v[MELT] / 100);
    const bool stillNow = v[FIRM] >= 100;
    std::vector<float> xd(n), yd(n);
    for(int k = 0; k < L.nwords; k++)
        for(int i = S->first[k]; i < S->first[k + 1]; i++)
        {
            if(stillNow && Hold(S->thr[i], meltNow) >= 1)
            {
                xd[i] = (float)L.words[k].x + S->ox[i];
                yd[i] = (float)L.words[k].y + S->oy[i];
                continue;
            }
            const float ax = S->prevStep == K - 1 ? S->px[i] : S->st.x[i], ay = S->prevStep == K - 1 ? S->py[i] : S->st.y[i];
            xd[i] = ax + (S->st.x[i] - ax) * frac;
            yd[i] = ay + (S->st.y[i] - ay) * frac;
        }
    // the words at once, unless their fields would take too much memory together
    double nodes = 0;
    const double R = kR * S->s;
    for(int k = 0; k < L.nwords; k++)
    {
        float lx = 1e30f, hx = -1e30f, ly = 1e30f, hy = -1e30f;
        for(int i = S->first[k]; i < S->first[k + 1]; i++)
        {
            lx = min(lx, xd[i]); hx = max(hx, xd[i]);
            ly = min(ly, yd[i]); hy = max(hy, yd[i]);
        }
        if(hx >= lx) nodes += (min((double)fw, hx + R) - max(0.0, lx - R) + 6) * (min((double)fh, hy + R) - max(0.0, ly - R) + 6);
    }
    // how far each has gone from its place, as liquid (0: still its glyphs' coverage, 1: a drop), and the line's liquid
    std::vector<float> lq(n), lw(n);
    for(int k = 0; k < L.nwords; k++)
        for(int i = S->first[k]; i < S->first[k + 1]; i++)
        {
            const float dx = xd[i] - ((float)L.words[k].x + S->ox[i]), dy = yd[i] - ((float)L.words[k].y + S->oy[i]);
            lq[i] = SmoothStep(0.5f * S->s, 2.5f * S->s, sqrtf(dx * dx + dy * dy));
            lw[i] = lq[i] * min(1.0f, 2 * S->m[i]);
        }
    LineField LF;
    LineSums(*S, xd.data(), yd.data(), lw.data(), LF, fw, fh);
    auto one = [&](int k) { Outline(*S, k, xd.data(), yd.data(), lq.data(), LF, L.words[k], fw, fh); };
    if(nodes < 3e6) vsfm::ParallelFor(L.nwords, one);
    else for(int k = 0; k < L.nwords; k++) one(k);

    // the oldest simulations let go beyond the budget
    for(;;)
    {
        size_t total = 0;
        int oldest = -1;
        for(int k = 0; k < (int)s_sims.size(); k++)
        {
            total += s_sims[k]->Bytes();
            if(s_sims[k] != S && (oldest < 0 || s_sims[k]->used < s_sims[oldest]->used)) oldest = k;
        }
        if(total <= kBudget || oldest < 0) break;
        delete s_sims[oldest];
        s_sims.erase(s_sims.begin() + oldest);
    }

    bool any = false;
    for(int k = 0; k < L.nwords; k++) any = any || L.words[k].changed;
    return any;
}
