#include "stdafx.h"
#include "Smoke.h"
#include <math.h>
#include <vector>
#include <algorithm>
#include <climits>
#include <exception>
#include "Parallel.h"
#include "Limits.h"

// \smoke(amount[,rise[,life[,swirl[,wind[,glow]]]]]): smoke given off by a line's glyphs.
//
// The smoke lives on a grid laid over the frame, cells a 360th of its height, so that it looks the same at any size
// of video. It is simulated as Jos Stam's stable fluids: the smoke and its heat carried by the flow, the heat lifting
// it (the cold sinking it, when rise is below 0), its curls kept (vorticity confinement) and stirred by curl noise,
// the flow kept free of divergence by a pressure solve, with a little viscosity. A line's simulation runs at 60 steps
// a second from its start, from the glyphs as they are in the frame drawn (moved along the line's \move), and is kept
// between frames with a checkpoint every second: a frame shows the same smoke whichever frames came before it, as
// long as the glyphs keep their shape. Wisps finer than the grid come from a noise texture carried by the flow, two
// layers taking turns. The smoke is shaded by its own depth from a light above.

namespace
{
const double kStepMs = 1000.0 / 60;
const float kDt = 1.0f / 60;
const int kCheckEvery = 60;        // steps between checkpoints
const int kJacobi = 20;            // pressure iterations a step, from the last step's pressure
const float kDrag = 1.2f;          // 1/s: how fast the flow falls back to the wind
const float kRate = 2.5f;          // smoke a second from full coverage at amount 100
const float kOpacity = 1.1f;       // density to opacity: 1 - e^(-k d)
const float kShade = 0.3f;         // density to shade, looking up to the light
const float kAmbient = 0.55f;      // the light a fully shaded cell keeps
const float kDetail = 0.35f;       // how far the fine noise moves the density
const float kFlowPeriod = 0.45f;   // s: how long a noise layer is carried before it starts again
const float kTexPerCell = 2.5f;    // noise texels a cell
const float kLift = 3.8f;          // the heat's lift, times rise (the air it pushes aside and the grid take about half)
const float kVisc = 0.15f;         // the viscosity's share of a cell's neighbours a step
const float kHeatLife = 1.5f;      // the heat lasts this many times as long as the smoke, which so rises while seen
#ifdef _M_X64
const size_t kBudget = (size_t)768 << 20;
#else
const size_t kBudget = (size_t)160 << 20;
#endif

enum { AMOUNT, RISE, LIFE, SWIRL, WIND, GLOW, NPARAM };
const double kDefault[NPARAM] = {0, 80, 900, 50, 0, 0};

// the values of a line's \smoke tags at t ms from its start, as CalcAnimation reaches them
void ParamsAt(const std::vector<SmokeOp>& ops, double t, int duration, double v[NPARAM])
{
    for(int q = 0; q < NPARAM; q++) v[q] = kDefault[q];
    for(size_t k = 0; k < ops.size(); k++)
    {
        const SmokeOp& op = ops[k];
        double f = 1;
        if(op.anim)
        {
            const int s = op.t1 ? op.t1 : 0, e = op.t2 ? op.t2 : duration;
            f = t < s ? 0 : t < e ? pow((t - s) / (double)(e - s), op.accel) : 1;
        }
        for(int q = 0; q < NPARAM; q++)
            if(op.given >> q & 1) v[q] += (op.v[q] - v[q]) * f;
    }
    for(int q = 0; q < NPARAM; q++) v[q] = vsfm::Bounded(v[q]);
    v[AMOUNT] = max(0.0, v[AMOUNT]);
    v[LIFE] = max(50.0, v[LIFE]);
    v[SWIRL] = max(0.0, v[SWIRL]);
    v[GLOW] = max(0.0, min(100.0, v[GLOW]));
}

// the least and greatest each value takes over the line (an animated value stays between its ends)
void ParamRange(const std::vector<SmokeOp>& ops, double lo[NPARAM], double hi[NPARAM])
{
    for(int q = 0; q < NPARAM; q++) lo[q] = hi[q] = kDefault[q];
    for(size_t k = 0; k < ops.size(); k++)
        for(int q = 0; q < NPARAM; q++)
        {
            if(!(ops[k].given >> q & 1)) continue;
            lo[q] = min(lo[q], (double)ops[k].v[q]);
            hi[q] = max(hi[q], (double)ops[k].v[q]);
        }
    lo[LIFE] = max(50.0, lo[LIFE]);
    hi[LIFE] = max(50.0, hi[LIFE]);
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

// ---- noise: a fixed permutation, so the smoke is the same on every run
struct Perm
{
    unsigned char p[512];
    Perm()
    {
        for(int i = 0; i < 256; i++) p[i] = (unsigned char)i;
        unsigned s = 0x2545F491u;
        for(int i = 255; i > 0; i--)
        {
            s = s * 1664525u + 1013904223u;
            const int j = (int)((s >> 8) % (unsigned)(i + 1));
            const unsigned char t = p[i];
            p[i] = p[j];
            p[j] = t;
        }
        for(int i = 0; i < 256; i++) p[256 + i] = p[i];
    }
};
const Perm s_perm;

inline float Fade(float t) { return t * t * t * (t * (t * 6 - 15) + 10); }
inline float Lerp(float a, float b, float t) { return a + (b - a) * t; }
inline float Grad3(int h, float x, float y, float z)
{
    h &= 15;
    const float u = h < 8 ? x : y, v = h < 4 ? y : (h == 12 || h == 14 ? x : z);
    return ((h & 1) ? -u : u) + ((h & 2) ? -v : v);
}

float Noise3(float x, float y, float z)
{
    const float fx = floorf(x), fy = floorf(y), fz = floorf(z);
    const int X = (int)fx & 255, Y = (int)fy & 255, Z = (int)fz & 255;
    x -= fx; y -= fy; z -= fz;
    const float u = Fade(x), v = Fade(y), w = Fade(z);
    const unsigned char* P = s_perm.p;
    const int A = P[X] + Y, AA = P[A] + Z, AB = P[A + 1] + Z, B = P[X + 1] + Y, BA = P[B] + Z, BB = P[B + 1] + Z;
    return Lerp(Lerp(Lerp(Grad3(P[AA], x, y, z), Grad3(P[BA], x - 1, y, z), u),
                     Lerp(Grad3(P[AB], x, y - 1, z), Grad3(P[BB], x - 1, y - 1, z), u), v),
                Lerp(Lerp(Grad3(P[AA + 1], x, y, z - 1), Grad3(P[BA + 1], x - 1, y, z - 1), u),
                     Lerp(Grad3(P[AB + 1], x, y - 1, z - 1), Grad3(P[BB + 1], x - 1, y - 1, z - 1), u), v), w);
}

// gradient noise that repeats every per lattice cells (per at most 256)
float Noise2P(float x, float y, int per)
{
    const int X = (int)floorf(x), Y = (int)floorf(y);
    const float fx = x - X, fy = y - Y;
    auto g = [&](int i, int j, float dx, float dy)
    {
        i = ((i % per) + per) % per;
        j = ((j % per) + per) % per;
        const float a = s_perm.p[s_perm.p[i] + j] * (6.2831853f / 256);
        return cosf(a) * dx + sinf(a) * dy;
    };
    const float u = Fade(fx), v = Fade(fy);
    const float a = Lerp(g(X, Y, fx, fy), g(X + 1, Y, fx - 1, fy), u);
    const float b = Lerp(g(X, Y + 1, fx, fy - 1), g(X + 1, Y + 1, fx - 1, fy - 1), u);
    return Lerp(a, b, v);
}

// the fine detail: noise over three octaves on a tile that repeats, about a half on average
const int kTex = 256;
struct DetailTex
{
    std::vector<float> t;
    DetailTex() : t(kTex * kTex)
    {
        double sum = 0, sum2 = 0;
        for(int y = 0; y < kTex; y++)
            for(int x = 0; x < kTex; x++)
            {
                float a = 0, amp = 1, norm = 0;
                for(int o = 0, per = 4; o < 3; o++, per *= 2, amp *= 0.5f)
                {
                    a += amp * Noise2P(x * per / (float)kTex, y * per / (float)kTex, per);
                    norm += amp;
                }
                a /= norm;
                t[y * kTex + x] = a;
                sum += a;
                sum2 += (double)a * a;
            }
        const double n = (double)kTex * kTex, mean = sum / n, sd = sqrt(max(1e-12, sum2 / n - mean * mean));
        for(size_t i = 0; i < t.size(); i++)
            t[i] = (float)max(0.0, min(1.0, 0.5 + (t[i] - mean) / (4 * sd)));
    }
};
const DetailTex& Tex()
{
    static const DetailTex d;
    return d;
}

inline float TexAt(const float* T, float x, float y)
{
    const float fx = floorf(x), fy = floorf(y);
    const int X = (int)fx & (kTex - 1), Y = (int)fy & (kTex - 1), X1 = (X + 1) & (kTex - 1), Y1 = (Y + 1) & (kTex - 1);
    const float tx = x - fx, ty = y - fy;
    const float a = Lerp(T[Y * kTex + X], T[Y * kTex + X1], tx);
    const float b = Lerp(T[Y1 * kTex + X], T[Y1 * kTex + X1], tx);
    return Lerp(a, b, ty);
}

// ---- the grid
struct Fields
{
    std::vector<float> u, v, d, T, p; // the flow (cells a second), the smoke, its heat, the pressure
    void clear(size_t n)
    {
        u.assign(n, 0.0f);
        v.assign(n, 0.0f);
        d.assign(n, 0.0f);
        T.assign(n, 0.0f);
        p.assign(n, 0.0f);
    }
};

struct Sim
{
    unsigned long long key;
    int i0, j0, W, H;        // W x H cells from cell (i0, j0) of the frame
    int step;                // the step f holds
    Fields f;
    std::vector<float> dPrev; // the smoke at prevStep
    int prevStep;
    std::vector<std::pair<int, Fields> > cps;
    unsigned long long used;
    size_t Bytes() const { return (size_t)W * H * sizeof(float) * (6 + 5 * cps.size()); }
};

std::vector<Sim*> s_sims;
unsigned long long s_clock = 0;
SRWLOCK s_lock = SRWLOCK_INIT;

void MoveField(std::vector<float>& a, int oi, int oj, int oW, int oH, int ni, int nj, int nW, int nH)
{
    if(a.empty()) return;
    std::vector<float> b((size_t)nW * nH, 0.0f);
    for(int j = 0; j < oH; j++)
    {
        const int y = oj + j - nj;
        if(y < 0 || y >= nH) continue;
        for(int i = 0; i < oW; i++)
        {
            const int x = oi + i - ni;
            if(x >= 0 && x < nW) b[(size_t)y * nW + x] = a[(size_t)j * oW + i];
        }
    }
    a.swap(b);
}

void MoveFields(Fields& F, const Sim& S, int ni, int nj, int nW, int nH)
{
    MoveField(F.u, S.i0, S.j0, S.W, S.H, ni, nj, nW, nH);
    MoveField(F.v, S.i0, S.j0, S.W, S.H, ni, nj, nW, nH);
    MoveField(F.d, S.i0, S.j0, S.W, S.H, ni, nj, nW, nH);
    MoveField(F.T, S.i0, S.j0, S.W, S.H, ni, nj, nW, nH);
    MoveField(F.p, S.i0, S.j0, S.W, S.H, ni, nj, nW, nH);
}

// a grid grown to take in glyphs that moved or grew beyond it: what it holds is kept where it is on the frame
void Regrid(Sim& S, int ni, int nj, int nW, int nH)
{
    MoveFields(S.f, S, ni, nj, nW, nH);
    MoveField(S.dPrev, S.i0, S.j0, S.W, S.H, ni, nj, nW, nH);
    for(size_t c = 0; c < S.cps.size(); c++) MoveFields(S.cps[c].second, S, ni, nj, nW, nH);
    S.i0 = ni;
    S.j0 = nj;
    S.W = nW;
    S.H = nH;
}

template<class F> void Rows(int H, int W, F f)
{
    const int band = max(4, H / max(1, 2 * vsfm::CpuCount()));
    vsfm::ParallelRows(H, W, f, band, 40000);
}

// bilinear, held at the edges
inline float Bilin(const float* a, int W, int H, float x, float y)
{
    x = x >= 0 ? (x <= W - 1.001f ? x : W - 1.001f) : 0;
    y = y >= 0 ? (y <= H - 1.001f ? y : H - 1.001f) : 0;
    const int i = (int)x, j = (int)y;
    const float fx = x - i, fy = y - j;
    const float* r = a + (size_t)j * W + i;
    return Lerp(Lerp(r[0], r[1], fx), Lerp(r[W], r[W + 1], fx), fy);
}

// the same, with the least and greatest of the four cells read
inline float BilinRange(const float* a, int W, int H, float x, float y, float& lo, float& hi)
{
    x = x >= 0 ? (x <= W - 1.001f ? x : W - 1.001f) : 0;
    y = y >= 0 ? (y <= H - 1.001f ? y : H - 1.001f) : 0;
    const int i = (int)x, j = (int)y;
    const float fx = x - i, fy = y - j;
    const float* r = a + (size_t)j * W + i;
    lo = min(min(r[0], r[1]), min(r[W], r[W + 1]));
    hi = max(max(r[0], r[1]), max(r[W], r[W + 1]));
    return Lerp(Lerp(r[0], r[1], fx), Lerp(r[W], r[W + 1], fx), fy);
}

// one row of a Jacobi iteration for the pressure: o from the rows above, at and below, and the divergence
void JacobiRow(const float* __restrict pu, const float* __restrict pc, const float* __restrict pd,
               const float* __restrict dr, float* __restrict o, int W)
{
    o[0] = 0.25f * (pc[1] + pu[0] + pd[0] - dr[0]);
    for(int i = 1; i < W - 1; i++)
        o[i] = 0.25f * (pc[i - 1] + pc[i + 1] + pu[i] + pd[i] - dr[i]);
    o[W - 1] = 0.25f * (pc[W - 2] + pu[W - 1] + pd[W - 1] - dr[W - 1]);
}

struct Work
{
    std::vector<float> a, b, c, e, src, psi, ncx, ncy, zero;
    int noiseStep, noiseI0, noiseJ0, noiseW, noiseH; // what ncx, ncy were made for
    float noiseX, noiseY, noiseZ;
    Work() : noiseStep(-1), noiseI0(0), noiseJ0(0), noiseW(0), noiseH(0), noiseX(0), noiseY(0), noiseZ(0) {}
};
Work s_work; // kept between calls (under s_lock)

struct StepIn
{
    double v[NPARAM];
    const float* src;   // the glyphs' coverage of each cell (NULL: none)
    float riseC, windC; // cells a second
    float tsec;         // the step's time, s from the line's start
    int step;           // the step's number
    float nx, ny, nz;   // where the curl noise is read from
};

// one step of 1/60 s
void Step(Sim& S, const StepIn& in, Work& w)
{
    const int W = S.W, H = S.H;
    const size_t N = (size_t)W * H;
    Fields& F = S.f;
    w.a.resize(N);
    w.b.resize(N);
    w.c.resize(N);
    w.e.resize(N);

    const float amount = (float)(in.v[AMOUNT] / 100), swirl = (float)(in.v[SWIRL] / 100);
    const float rate = kRate * amount, heat = min(1.0f, amount);
    const float buoy = kLift * in.riseC * kDrag;
    const float eps = 8 * swirl;
    const float speed = max(max(fabsf(in.riseC), fabsf(in.windC)), 15.0f);
    const float turb = 0.6f * swirl * speed * kDrag;
    const float drag = expf(-kDrag * kDt);
    const float lifeS = (float)(in.v[LIFE] / 1000);
    const float kd = expf(-0.693147f * kDt / lifeS), kT = expf(-0.693147f * kDt / (kHeatLife * lifeS));
    const float wind = in.windC;

    // the curl noise: a potential on a lattice of every G cells, its curl there scaled to about 1
    const int G = 4, NW = W / G + 2, NH = H / G + 2;
    const float lam = 16; // cells
    // made anew every second step (it changes slowly), from the step's number alone
    const int nstep = in.step & ~1;
    if(turb > 0 && (w.noiseStep != nstep || w.noiseI0 != S.i0 || w.noiseJ0 != S.j0 || w.noiseW != W || w.noiseH != H
                    || w.noiseX != in.nx || w.noiseY != in.ny || w.noiseZ != in.nz))
    {
        w.noiseStep = nstep;
        w.noiseX = in.nx;
        w.noiseY = in.ny;
        w.noiseZ = in.nz;
        w.noiseI0 = S.i0;
        w.noiseJ0 = S.j0;
        w.noiseW = W;
        w.noiseH = H;
        w.psi.resize((size_t)(NW + 2) * (NH + 2));
        w.ncx.resize((size_t)NW * NH);
        w.ncy.resize((size_t)NW * NH);
        const float z = (float)(nstep / 60.0) * 0.35f + in.nz;
        float* psi = w.psi.data();
        auto row = [&](int b)
        {
            for(int a = 0; a < NW + 2; a++)
            {
                const float x = (S.i0 + (a - 1) * G) / lam + in.nx, y = (S.j0 + (b - 1) * G) / lam + in.ny;
                psi[(size_t)b * (NW + 2) + a] = Noise3(x, y, z) + 0.5f * Noise3(2 * x + 31.7f, 2 * y + 11.3f, 1.7f * z + 5.1f);
            }
        };
        if((NW + 2) * (NH + 2) >= 1024) vsfm::ParallelFor(NH + 2, row);
        else for(int b = 0; b < NH + 2; b++) row(b);
        const float k = lam / (2.0f * G);
        for(int b = 0; b < NH; b++)
            for(int a = 0; a < NW; a++)
            {
                const float* q = &w.psi[(size_t)(b + 1) * (NW + 2) + a + 1];
                w.ncx[(size_t)b * NW + a] = (q[NW + 2] - q[-(NW + 2)]) * k;
                w.ncy[(size_t)b * NW + a] = -(q[1] - q[-1]) * k;
            }
    }

    // the flow's curl, then: the smoke and heat the glyphs give off, the heat's lift, the curls kept, the noise's
    // stirring and the pull back to the wind
    {
        float* u = F.u.data();
        float* v = F.v.data();
        float* d = F.d.data();
        float* T = F.T.data();
        float* om = w.c.data();
        const float* src = in.src;
        Rows(H, W, [&](int r0, int r1)
        {
            for(int j = r0; j < r1; j++)
                for(int i = 0; i < W; i++)
                {
                    const size_t k = (size_t)j * W + i;
                    const float dv = (i + 1 < W ? v[k + 1] : v[k]) - (i > 0 ? v[k - 1] : v[k]);
                    const float du = (j + 1 < H ? u[k + W] : u[k]) - (j > 0 ? u[k - W] : u[k]);
                    om[k] = 0.5f * (dv - du);
                }
        });
        Rows(H, W, [&](int r0, int r1)
        {
            for(int j = r0; j < r1; j++)
            {
                const float by = j / (float)G;
                const int b0 = min((int)by, NH - 2);
                const float fb = by - b0;
                for(int i = 0; i < W; i++)
                {
                    const size_t k = (size_t)j * W + i;
                    const float s = src ? src[k] : 0.0f;
                    if(s > 0)
                    {
                        d[k] += s * rate * kDt;
                        T[k] = max(T[k], min(1.0f, 2 * s) * heat);
                    }
                    float fx = 0, fy = -buoy * T[k];
                    if(eps > 0 && i > 0 && j > 0 && i + 1 < W && j + 1 < H)
                    {
                        const float gx = 0.5f * (fabsf(om[k + 1]) - fabsf(om[k - 1]));
                        const float gy = 0.5f * (fabsf(om[k + W]) - fabsf(om[k - W]));
                        const float len = sqrtf(gx * gx + gy * gy) + 1e-5f;
                        fx += eps * (gy / len) * om[k];
                        fy -= eps * (gx / len) * om[k];
                    }
                    if(turb > 0)
                    {
                        const float ax = i / (float)G;
                        const int a0 = min((int)ax, NW - 2);
                        const float fa = ax - a0;
                        const float* cx = &w.ncx[(size_t)b0 * NW + a0];
                        const float* cy = &w.ncy[(size_t)b0 * NW + a0];
                        fx += turb * Lerp(Lerp(cx[0], cx[1], fa), Lerp(cx[NW], cx[NW + 1], fa), fb);
                        fy += turb * Lerp(Lerp(cy[0], cy[1], fa), Lerp(cy[NW], cy[NW + 1], fa), fb);
                    }
                    u[k] = (u[k] + fx * kDt) * drag;
                    v[k] = (v[k] + fy * kDt) * drag;
                }
            }
        });
    }

    // the flow carried by itself and the wind, and its divergence
    {
        const float* u = F.u.data();
        const float* v = F.v.data();
        float* nu = w.a.data();
        float* nv = w.b.data();
        Rows(H, W, [&](int r0, int r1)
        {
            for(int j = r0; j < r1; j++)
                for(int i = 0; i < W; i++)
                {
                    const size_t k = (size_t)j * W + i;
                    const float x = i - (u[k] + wind) * kDt, y = j - v[k] * kDt;
                    nu[k] = Bilin(u, W, H, x, y);
                    nv[k] = Bilin(v, W, H, x, y);
                }
        });
        F.u.swap(w.a);
        F.v.swap(w.b);
    }
    {
        const float* u = F.u.data();
        const float* v = F.v.data();
        float* div = w.c.data();
        Rows(H, W, [&](int r0, int r1)
        {
            for(int j = r0; j < r1; j++)
                for(int i = 0; i < W; i++)
                {
                    const size_t k = (size_t)j * W + i;
                    const float ur = i + 1 < W ? u[k + 1] : u[k], ul = i > 0 ? u[k - 1] : u[k];
                    const float vd = j + 1 < H ? v[k + W] : v[k], vu = j > 0 ? v[k - W] : v[k];
                    div[k] = 0.5f * (ur - ul + vd - vu);
                }
        });
    }

    // the pressure that takes the divergence away (0 beyond the grid, so that the smoke may leave it): Jacobi's
    // iterations, on one core unless the grid is large (a row is a few microseconds' work)
    {
        const float* div = w.c.data();
        w.zero.assign(W, 0.0f);
        const float* zero = w.zero.data();
        for(int it = 0; it < kJacobi; it++)
        {
            const float* p = F.p.data();
            float* np = w.e.data();
            auto rows = [&](int r0, int r1)
            {
                for(int j = r0; j < r1; j++)
                    JacobiRow(j > 0 ? p + (size_t)(j - 1) * W : zero, p + (size_t)j * W,
                              j + 1 < H ? p + (size_t)(j + 1) * W : zero, div + (size_t)j * W, np + (size_t)j * W, W);
            };
            if(N >= 400000) Rows(H, W, rows);
            else rows(0, H);
            F.p.swap(w.e);
        }
    }

    // its gradient taken off the flow, and then a little viscosity: on this grid (flow and pressure at the same
    // points) the pressure cannot see a flow that zigzags from cell to cell, which would draw streaks in the smoke
    {
        const float* p = F.p.data();
        float* u = F.u.data();
        float* v = F.v.data();
        Rows(H, W, [&](int r0, int r1)
        {
            for(int j = r0; j < r1; j++)
                for(int i = 0; i < W; i++)
                {
                    const size_t k = (size_t)j * W + i;
                    const float pr = i + 1 < W ? p[k + 1] : 0.0f, pl = i > 0 ? p[k - 1] : 0.0f;
                    const float pd = j + 1 < H ? p[k + W] : 0.0f, pu = j > 0 ? p[k - W] : 0.0f;
                    u[k] -= 0.5f * (pr - pl);
                    v[k] -= 0.5f * (pd - pu);
                }
        });
        float* nu = w.a.data();
        float* nv = w.b.data();
        Rows(H, W, [&](int r0, int r1)
        {
            for(int j = r0; j < r1; j++)
                for(int i = 0; i < W; i++)
                {
                    const size_t k = (size_t)j * W + i;
                    const size_t l = i > 0 ? k - 1 : k, r = i + 1 < W ? k + 1 : k;
                    const size_t a = j > 0 ? k - W : k, b = j + 1 < H ? k + W : k;
                    nu[k] = u[k] + kVisc * (u[l] + u[r] + u[a] + u[b] - 4 * u[k]);
                    nv[k] = v[k] + kVisc * (v[l] + v[r] + v[a] + v[b] - 4 * v[k]);
                }
        });
        F.u.swap(w.a);
        F.v.swap(w.b);
    }

    // the smoke and heat carried by the flow (the smoke by MacCormack's scheme, which keeps it sharp), fading as
    // they go, and let out at the grid's edges
    {
        const float* u = F.u.data();
        const float* v = F.v.data();
        const float* d = F.d.data();
        const float* T = F.T.data();
        float* d1 = w.a.data();
        float* nT = w.b.data();
        Rows(H, W, [&](int r0, int r1)
        {
            for(int j = r0; j < r1; j++)
                for(int i = 0; i < W; i++)
                {
                    const size_t k = (size_t)j * W + i;
                    const float x = i - (u[k] + wind) * kDt, y = j - v[k] * kDt;
                    d1[k] = Bilin(d, W, H, x, y);
                    nT[k] = Bilin(T, W, H, x, y) * kT;
                }
        });
        float* nd = w.e.data();
        Rows(H, W, [&](int r0, int r1)
        {
            for(int j = r0; j < r1; j++)
                for(int i = 0; i < W; i++)
                {
                    const size_t k = (size_t)j * W + i;
                    const float vx = u[k] + wind, vy = v[k];
                    float lo, hi;
                    BilinRange(d, W, H, i - vx * kDt, j - vy * kDt, lo, hi);
                    const float back = Bilin(d1, W, H, i + vx * kDt, j + vy * kDt);
                    float r = d1[k] + 0.5f * (d[k] - back);
                    r = r < lo ? lo : r > hi ? hi : r;
                    const int e = min(min(i, j), min(W - 1 - i, H - 1 - j));
                    const float edge = e >= 8 ? 1.0f : 1 - 0.12f * (1 - e / 8.0f);
                    nd[k] = r * kd * edge;
                    nT[k] *= edge;
                }
        });
        F.d.swap(w.e);
        F.T.swap(w.b);
    }
}

// where the line's \move puts it at t ms from its start, in eighths of a pixel, as Render works it out
void MovedTo(const SmokeLine& L, double t, int& x, int& y)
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

const float s_bayer[4][4] = {{0.5f / 16, 8.5f / 16, 2.5f / 16, 10.5f / 16}, {12.5f / 16, 4.5f / 16, 14.5f / 16, 6.5f / 16},
                             {3.5f / 16, 11.5f / 16, 1.5f / 16, 9.5f / 16}, {15.5f / 16, 7.5f / 16, 13.5f / 16, 5.5f / 16}};

struct Box
{
    int x0, y0, x1, y1;
    Box() : x0(INT_MAX), y0(INT_MAX), x1(INT_MIN), y1(INT_MIN) {}
    void add(int x, int y)
    {
        x0 = min(x0, x); x1 = max(x1, x + 1);
        y0 = min(y0, y); y1 = max(y1, y + 1);
    }
};

// the smoke between its last two steps onto the frame
RECT Composite(void* bits, int pitch, int fw, int fh, const Sim& S, double cs, float frac, const SmokeLine& L,
               const double v[NPARAM], float windC, unsigned seed, Work& w)
{
    RECT out = {0, 0, 0, 0};
    const int W = S.W, H = S.H;
    const size_t N = (size_t)W * H;
    w.a.resize(N);
    w.b.resize(N);
    float* disp = w.a.data();
    float* lit = w.b.data();
    const float* d0 = S.dPrev.size() == N ? S.dPrev.data() : S.f.d.data();
    const float* d1 = S.f.d.data();
    float most = 0;
    for(size_t k = 0; k < N; k++)
    {
        disp[k] = max(0.0f, Lerp(d0[k], d1[k], frac));
        most = max(most, disp[k]);
    }
    if(most < 1e-4f) return out;
    // the light from above, through the smoke over each cell
    for(int i = 0; i < W; i++)
    {
        float acc = 0;
        for(int j = 0; j < H; j++)
        {
            const size_t k = (size_t)j * W + i;
            lit[k] = kAmbient + (1 - kAmbient) * expf(-kShade * acc);
            acc += disp[k];
        }
    }

    const int X0 = max(0, (int)ceil(S.i0 * cs - 0.5)), X1 = min(fw, (int)floor((S.i0 + W) * cs + 0.5));
    const int Y0 = max(0, (int)ceil(S.j0 * cs - 0.5)), Y1 = min(fh, (int)floor((S.j0 + H) * cs + 0.5));
    if(X1 <= X0 || Y1 <= Y0) return out;

    const float* tex = Tex().t.data();
    const float tsec = L.time / 1000.0f;
    float lw[2], lph[2], lox[2], loy[2];
    for(int l = 0; l < 2; l++)
    {
        const float ph = tsec / kFlowPeriod + 0.5f * l;
        const float c = floorf(ph);
        lph[l] = ph - c;
        lw[l] = 1 - fabsf(2 * lph[l] - 1);
        const unsigned h = Hash(seed ^ Hash((unsigned)(int)c * 2u + l));
        lox[l] = (h & 0xffff) / 65536.0f * kTex;
        loy[l] = (h >> 16) / 65536.0f * kTex;
    }
    const float tpp = kTexPerCell / (float)cs; // texels a pixel
    const float glow = (float)(v[GLOW] / 100), opacity = (float)L.opacity;
    const float cr = (float)L.r, cg = (float)L.g, cb = (float)L.b;
    const float* uu = S.f.u.data();
    const float* vv = S.f.v.data();

    const int BH = Y1 - Y0;
    std::vector<Box> boxes((BH + 7) / 8 + 1);
    vsfm::ParallelRows(BH, X1 - X0, [&](int r0, int r1)
    {
        Box& bb = boxes[r0 / 8];
        for(int yy = r0; yy < r1; yy++)
        {
            const int Y = Y0 + yy;
            DWORD* dst = (DWORD*)((char*)bits + (ptrdiff_t)Y * pitch);
            const float gy = (float)((Y + 0.5) / cs - S.j0 - 0.5);
            const float gyc = gy >= 0 ? (gy <= H - 1.001f ? gy : H - 1.001f) : 0;
            const int j = (int)gyc;
            const float fy = gyc - j;
            for(int X = X0; X < X1; X++)
            {
                const float gx = (float)((X + 0.5) / cs - S.i0 - 0.5);
                const float gxc = gx >= 0 ? (gx <= W - 1.001f ? gx : W - 1.001f) : 0;
                const int i = (int)gxc;
                const float fx = gxc - i;
                const size_t k = (size_t)j * W + i;
                const float* q = disp + k;
                if(q[0] < 1e-4f && q[1] < 1e-4f && q[W] < 1e-4f && q[W + 1] < 1e-4f) continue;
                const float dd = Lerp(Lerp(q[0], q[1], fx), Lerp(q[W], q[W + 1], fx), fy);
                const float* lq = lit + k;
                const float li = Lerp(Lerp(lq[0], lq[1], fx), Lerp(lq[W], lq[W + 1], fx), fy);
                // the fine wisps, carried by the flow
                const float* uq = uu + k;
                const float* vq = vv + k;
                const float vx = (Lerp(Lerp(uq[0], uq[1], fx), Lerp(uq[W], uq[W + 1], fx), fy) + windC) * (float)cs;
                const float vy = Lerp(Lerp(vq[0], vq[1], fx), Lerp(vq[W], vq[W + 1], fx), fy) * (float)cs;
                float n = 0;
                for(int l = 0; l < 2; l++)
                {
                    const float back = lph[l] * kFlowPeriod;
                    n += lw[l] * TexAt(tex, (X - vx * back) * tpp + lox[l], (Y - vy * back) * tpp + loy[l]);
                }
                const float D = dd * max(0.0f, 1 + kDetail * (2 * n - 1));
                const float a = (1 - expf(-kOpacity * D)) * opacity;
                if(a < 1.0f / 512) continue;
                const float ao = a * (1 - glow), as = a * glow;
                const float dth = s_bayer[Y & 3][X & 3];
                const DWORD o = dst[X];
                float c[3] = {(float)(o & 0xff), (float)((o >> 8) & 0xff), (float)((o >> 16) & 0xff)};
                const float col[3] = {cb * li, cg * li, cr * li};
                DWORD r = 0;
                for(int ch = 0; ch < 3; ch++)
                {
                    float x = c[ch] * (1 - ao) + col[ch] * ao;
                    x += col[ch] / 255 * as * (255 - x);
                    const int iv = (int)(x + dth);
                    r |= (DWORD)(iv > 255 ? 255 : iv < 0 ? 0 : iv) << (8 * ch);
                }
                const int na = (int)((o >> 24) * (1 - ao) + dth);
                dst[X] = r | ((DWORD)(na > 255 ? 255 : na) << 24);
                bb.add(X, Y);
            }
        }
    }, 8);
    for(size_t i = 0; i < boxes.size(); i++)
    {
        const Box& b = boxes[i];
        if(b.x1 <= b.x0) continue;
        if(out.right <= out.left) { out.left = b.x0; out.top = b.y0; out.right = b.x1; out.bottom = b.y1; }
        else
        {
            out.left = min(out.left, (LONG)b.x0); out.top = min(out.top, (LONG)b.y0);
            out.right = max(out.right, (LONG)b.x1); out.bottom = max(out.bottom, (LONG)b.y1);
        }
    }
    return out;
}

inline int FloorDiv(int a, int b) { return a >= 0 ? a / b : -((-a + b - 1) / b); }
}

RECT SmokeDraw(void* bits, int pitch, int fw, int fh, const SmokeLine& L)
{
    RECT none = {0, 0, 0, 0};
    if(!bits || fw <= 0 || fh <= 0 || !L.ops || L.ops->empty() || !L.pieces || L.npieces <= 0) return none;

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

    const double cs = fh / 360.0;
    const int FW = (int)ceil(fw / cs), FH = (int)ceil(fh / cs);

    // the glyphs' coverage of the cells of a grid of their own, laid from the first glyph's corner: the same in every
    // frame, as the glyphs are painted at a whole pixel and keep their places on the line
    const double rx = L.pieces[0].x, ry = L.pieces[0].y;
    double lx0 = 1e30, ly0 = 1e30, lx1 = -1e30, ly1 = -1e30;
    for(int k = 0; k < L.npieces; k++)
    {
        const SmokePiece& P = L.pieces[k];
        lx0 = min(lx0, P.x - rx); lx1 = max(lx1, P.x - rx + P.w);
        ly0 = min(ly0, P.y - ry); ly1 = max(ly1, P.y - ry + P.h);
    }
    const double LX0 = floor(lx0), LY0 = floor(ly0);
    const int BW = (int)ceil((lx1 - LX0) / cs) + 1, BH = (int)ceil((ly1 - LY0) / cs) + 1;
    if(BW <= 1 || BH <= 1 || BW > 4 * FW || BH > 4 * FH) return none;
    std::vector<float> base((size_t)BW * BH, 0.0f);
    {
        const float k64 = (float)(1 / (64 * cs * cs));
        for(int k = 0; k < L.npieces; k++)
        {
            const SmokePiece& P = L.pieces[k];
            const double ox = P.x - rx - LX0 + 0.5, oy = P.y - ry - LY0 + 0.5;
            for(int y = 0; y < P.h; y++)
            {
                const unsigned char* row = P.cov + (size_t)y * P.pitch;
                const int b = (int)floor((oy + y) / cs);
                if(b < 0 || b >= BH) continue;
                float* dst = &base[(size_t)b * BW];
                for(int x = 0; x < P.w; x++)
                {
                    const unsigned char c = row[(size_t)x * P.step];
                    if(!c) continue;
                    const int a = (int)floor((ox + x) / cs);
                    if(a >= 0 && a < BW) dst[a] += min(64, (int)c) * k64;
                }
            }
        }
        float most = 0;
        for(size_t q = 0; q < base.size(); q++)
        {
            base[q] = min(1.0f, base[q]);
            most = max(most, base[q]);
        }
        if(most <= 0) return none;
    }

    // the line's place now and over its whole move
    int nowX, nowY, ax, ay, bx, by;
    MovedTo(L, L.time, nowX, nowY);
    MovedTo(L, 0, ax, ay);
    MovedTo(L, L.duration, bx, by);
    const double dx0 = min(0, min(ax - nowX, bx - nowX)) / 8.0, dx1 = max(0, max(ax - nowX, bx - nowX)) / 8.0;
    const double dy0 = min(0, min(ay - nowY, by - nowY)) / 8.0, dy1 = max(0, max(ay - nowY, by - nowY)) / 8.0;

    // the grid: the glyphs over the move, with room for the smoke to travel while it lasts
    double lo[NPARAM], hi[NPARAM];
    ParamRange(*L.ops, lo, hi);
    const double lifeS = hi[LIFE] / 1000;
    const double up = max(0.0, hi[RISE]) * L.scaley * lifeS * 5, down = max(0.0, -lo[RISE]) * L.scaley * lifeS * 5;
    const double side = 12 * cs + 0.3 * max(up, down) + hi[SWIRL] / 100 * 10 * cs;
    const double left = side + max(0.0, -lo[WIND]) * L.scalex * lifeS * 5;
    const double right = side + max(0.0, hi[WIND]) * L.scalex * lifeS * 5;
    const double gx0 = rx + lx0, gx1 = rx + lx1, gy0 = ry + ly0, gy1 = ry + ly1;
    int i0 = vsfm::ToInt(floor((gx0 + dx0 - left) / cs)), i1 = vsfm::ToInt(ceil((gx1 + dx1 + right) / cs));
    int j0 = vsfm::ToInt(floor((gy0 + dy0 - up - side) / cs)), j1 = vsfm::ToInt(ceil((gy1 + dy1 + down + side) / cs));
    i0 = FloorDiv(i0, 8) * 8; j0 = FloorDiv(j0, 8) * 8;
    i1 = -FloorDiv(-i1, 8) * 8; j1 = -FloorDiv(-j1, 8) * 8;
    i0 = max(0, i0); j0 = max(0, j0); i1 = min(FW, i1); j1 = min(FH, j1);
    if(i1 - i0 < 4 || j1 - j0 < 4) return none;

    // its simulation: kept, grown to the glyphs, or begun
    Sim* S = NULL;
    for(size_t k = 0; k < s_sims.size() && !S; k++)
        if(s_sims[k]->key == L.key) S = s_sims[k];
    if(S)
    {
        if(i0 < S->i0 || j0 < S->j0 || i1 > S->i0 + S->W || j1 > S->j0 + S->H)
        {
            const int ni = min(i0, S->i0), nj = min(j0, S->j0);
            Regrid(*S, ni, nj, max(i1, S->i0 + S->W) - ni, max(j1, S->j0 + S->H) - nj);
        }
    }
    else
    {
        S = new Sim();
        S->key = L.key;
        S->i0 = i0;
        S->j0 = j0;
        S->W = i1 - i0;
        S->H = j1 - j0;
        S->step = 0;
        S->f.clear((size_t)S->W * S->H);
        S->prevStep = -1;
        s_sims.push_back(S);
    }
    S->used = ++s_clock;
    const int W = S->W, H = S->H;
    const size_t N = (size_t)W * H;
    const unsigned seed = L.seed;

    Work& w = s_work;
    // the glyphs' coverage of the grid's cells with the line moved to mx, my (eighths of a pixel)
    int srcAt[2] = {INT_MIN, INT_MIN};
    auto source = [&](int mx, int my) -> const float*
    {
        if(srcAt[0] == mx && srcAt[1] == my) return w.src.data();
        srcAt[0] = mx;
        srcAt[1] = my;
        w.src.assign(N, 0.0f);
        const double ox = rx + (mx - nowX) / 8.0 + LX0, oy = ry + (my - nowY) / 8.0 + LY0; // the base's corner
        float* out = w.src.data();
        for(int j = 0; j < H; j++)
        {
            const double b = ((S->j0 + j + 0.5) * cs - oy) / cs - 0.5;
            if(b <= -1 || b >= BH) continue;
            const int b0 = (int)floor(b);
            const float fb = (float)(b - b0);
            for(int i = 0; i < W; i++)
            {
                const double a = ((S->i0 + i + 0.5) * cs - ox) / cs - 0.5;
                if(a <= -1 || a >= BW) continue;
                const int a0 = (int)floor(a);
                const float fa = (float)(a - a0);
                auto at = [&](int aa, int bb) { return aa < 0 || bb < 0 || aa >= BW || bb >= BH ? 0.0f : base[(size_t)bb * BW + aa]; };
                out[(size_t)j * W + i] = Lerp(Lerp(at(a0, b0), at(a0 + 1, b0), fa), Lerp(at(a0, b0 + 1), at(a0 + 1, b0 + 1), fa), fb);
            }
        }
        return out;
    };

    // the steps up to the frame: K is the first at or after it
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
                S->f = S->cps[best].second;
                S->step = S->cps[best].first;
            }
            else
            {
                S->f.clear(N);
                S->step = 0;
            }
            S->prevStep = -1;
        }
        StepIn in;
        in.nx = (Hash(seed + 1) & 1023) * 0.731f;
        in.ny = (Hash(seed + 2) & 1023) * 0.517f;
        in.nz = (Hash(seed + 3) & 1023) * 0.113f;
        while(S->step < K)
        {
            if(S->step == K - 1)
            {
                S->dPrev = S->f.d;
                S->prevStep = K - 1;
            }
            const double tms = (S->step + 1) * kStepMs;
            ParamsAt(*L.ops, tms, L.duration, in.v);
            in.riseC = (float)(in.v[RISE] * L.scaley / cs);
            in.windC = (float)(in.v[WIND] * L.scalex / cs);
            in.tsec = (float)(tms / 1000);
            in.step = S->step;
            int mx, my;
            MovedTo(L, tms, mx, my);
            in.src = in.v[AMOUNT] > 0 ? source(mx, my) : NULL;
            Step(*S, in, w);
            S->step++;
            if(S->step % kCheckEvery == 0)
            {
                bool have = false;
                for(size_t c = 0; c < S->cps.size() && !have; c++) have = S->cps[c].first == S->step;
                if(!have) S->cps.push_back(std::make_pair(S->step, S->f));
            }
        }
    }

    double v[NPARAM];
    ParamsAt(*L.ops, L.time, L.duration, v);
    RECT out = none;
    if(L.opacity > 0)
        out = Composite(bits, pitch, fw, fh, *S, cs, frac, L, v, (float)(v[WIND] * L.scalex / cs), seed, w);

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
    return out;
}
