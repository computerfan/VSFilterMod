#include "stdafx.h"
#include "Ink.h"
#include <math.h>
#include <vector>
#include <memory>
#include <algorithm>
#include <climits>
#include <immintrin.h>
#include "Parallel.h"
#include "BigBlocks.h"
#include "Limits.h"
#include "SeparableFilter.h"

// \ink(amount[,speed[,life[,size[,sink[,spread]]]]]): ink the glyphs give off into the water about them.
//
// Nothing is simulated from frame to frame: the ink at a point is worked out from the time alone, so any frame can be
// drawn straight away and shows the same ink however it was reached. The water moves as curl noise (a flow that swirls
// without gathering or thinning anywhere), the same water for every line of the script, its swirls changing with the
// script's time, so that the ink of neighbouring lines flows together; to it are added a push away from the strokes
// and a slow sinking. The ink at a point now is the ink the strokes gave off where the water there was before: its
// path is followed back a step at a time, and the glyphs' coverage where the path was at each time (the line as it
// was then, moved along its \move) is added up, weighed by how much ink the strokes gave off then (amount, as its \t
// had it), halved with each life since, and blurred the more the older it is, as ink spreads into water. The strokes
// give off more ink at some places than at others, so that it leaves them in threads. How far the water about a path
// was drawn out since is followed as well: ink drawn out thinner than a cell of the grid is blurred by as much, or it
// would break up into dots. A path is followed back three lives at most, the oldest ink fading out over the last of
// them. The ink lies on a grid of cells a 540th of the frame's height; the swirls are kept on a lattice over the frame
// for each step of the script's time, shared by every line with the same size of swirls, and the glyphs' coverage,
// blurred more and more, for as long as the glyphs stay the same.

// the same results in either build (the project is built with fast floating point)
#pragma float_control(precise, on)
#pragma fp_contract(off)

namespace
{
const int kCells = 540;            // the grid's cells over the frame's height (a pixel each at least)
const int kLattice = 270;          // the water's lattice: this many points over the frame's height at most
const float kPerSwirl = 10.0f;     // ... and this many a swirl
const double kDt = 1.0 / 24;       // s: the steps of the script's time the water is known at
const int kMaxSamples = 56;        // the most steps a path is followed back by (a longer life: steps of several kDt)
const float kSub = 1.25f;          // between the coverage's samples along a step at most, in its blur's deviations
const int kCoarse = 8;             // cells between the paths followed first, to find where the ink is
const float kHot = 0.0001f;        // the ink there that counts
const float kFoot = 0.5f;          // a cell's own blur (cells, as a deviation), drawn out as the water was
const double kReach = 3.0;         // lives a path is followed back
const double kTaper = 0.6;         // the share of the reach after which old ink fades out
const float kRate = 0.8f;          // ink a second from full coverage at amount 100
const float kEdge = 2.5f;          // the ink's edges seen thicker: its change over a cell, times this, added
const float kGrain = 1.0f;         // how unevenly the strokes give ink off: 0 evenly, 1 not at all at some places
const float kGrainMost = 2.0f;     // ... as much as this many times the even at most (what the glyphs' grids hold)
const float kGrainSize = 12.0f;    // ... script pixels from one such place to the next
const float kCurlMax = 2.5f;       // the swirls' speed at most, in their mean speeds
const double kEvolve = 0.12;       // noise periods a second the swirls change by
const float kPush = 0.15f;         // the push away from the strokes: -grad B / (B + kPush), B the blurred coverage
const float kPushGain = 2.0f;      // ... times this (and the blur's radius), at most 1
const float kBlur = 1.2f;          // cells of blur of ink a life old, growing as the square root of its age
const float kBlur0 = 0.6f;         // ... and of ink just given off
const int kLevels = 5;             // the coverage blurred more and more: twice each by boxes of these radii
const int kLevelBox[kLevels] = {0, 1, 2, 4, 9};
const float kLevelSigma[kLevels] = {0.0f, 1.1547f, 2.3094f, 4.3205f, 8.8694f}; // ... as deviations (cells)
const float kStretch2 = 1e6f;      // water drawn out this much (squared) holds no ink to be seen
#ifdef _M_X64
const size_t kBudget = (size_t)256 << 20;
#else
const size_t kBudget = (size_t)64 << 20;
#endif

enum { AMOUNT, SPEED, LIFE, SWIRL, SINK, SPREAD, NPARAM };
const double kDefault[NPARAM] = {0, 60, 2000, 60, 30, 20};

// the values of a line's \ink tags at t ms from its start, as CalcAnimation reaches them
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
    v[SPEED] = max(0.0, v[SPEED]);
    v[LIFE] = max(50.0, v[LIFE]);
    v[SWIRL] = max(4.0, v[SWIRL]);
    v[SPREAD] = max(0.0, min(100.0, v[SPREAD]));
}

// ---- noise: a fixed permutation, so the water is the same on every run
struct Perm
{
    unsigned char p[512];
    Perm()
    {
        for(int i = 0; i < 256; i++) p[i] = (unsigned char)i;
        unsigned s = 0x6C8E9CF5u;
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

// the water's stream function: two octaves of noise and one drawn out down the frame, for the threads ink sinks in;
// its curl is the flow
inline float Psi(float x, float y, float z)
{
    return Noise3(x, y, z) + 0.45f * Noise3(2.13f * x + 17.3f, 2.13f * y + 5.1f, 1.7f * z + 9.7f)
         + 0.8f * Noise3(1.9f * x + 71.9f, 0.45f * y + 13.7f, 1.3f * z + 57.1f);
}

// the mean speed of Psi's curl, measured once at fixed points
float CurlNorm()
{
    static const float norm = []
    {
        double s = 0;
        unsigned h = 0x9E3779B9u;
        const int n = 4096;
        const float e = 0.01f;
        for(int i = 0; i < n; i++)
        {
            float c[3];
            for(int q = 0; q < 3; q++)
            {
                h = h * 1664525u + 1013904223u;
                c[q] = (h >> 8) * (64.0f / 16777216.0f);
            }
            const double dx = (Psi(c[0] + e, c[1], c[2]) - Psi(c[0] - e, c[1], c[2])) / (2 * e);
            const double dy = (Psi(c[0], c[1] + e, c[2]) - Psi(c[0], c[1] - e, c[2])) / (2 * e);
            s += dx * dx + dy * dy;
        }
        return (float)sqrt(s / n);
    }();
    return norm;
}

// ---- values between the points of a grid of 16-bit numbers, for one place or for eight at once with AVX2: the same
// operations, so the same results
const float kOne14 = 16384.0f;
const float kFull = 32767.0f;      // 1 in the glyphs' grids
const float kFieldFull = 32767.0f / 2.5f; // the swirls' mean speed in the water's (kCurlMax: 32767)

__forceinline float Of(float a, float*) { return a; }
__forceinline float Min(float a, float b) { return a < b ? a : b; }
__forceinline float Max(float a, float b) { return a > b ? a : b; }
__forceinline float Sqrt(float a) { return sqrtf(a); }
__forceinline float Ceil(float a) { return ceilf(a); }
__forceinline int Trunc(float a) { return (int)a; }
__forceinline float ToF(int a) { return (float)a; }
__forceinline bool Less(float a, float b) { return a < b; }
__forceinline bool Both(bool a, bool b) { return a && b; }
__forceinline float Where(bool m, float a) { return m ? a : 0.0f; }
__forceinline bool Any(bool m) { return m; }
__forceinline float Largest(float a) { return a; }
__forceinline int At(int J, int W, int I) { return J * W + I; }
// a grid's row between two points: the pair at i lerped by f, and how much it changes from one to the other
struct Weight1 { int w0, w1; };
__forceinline Weight1 WeightOf(float f)
{
    const int w = _mm_cvtss_si32(_mm_set_ss(f * kOne14));
    const Weight1 r = {16384 - w, w};
    return r;
}
__forceinline float Pair(const short* g, int i, const Weight1& w, float* d)
{
    if(d) *d = (float)(g[i + 1] - g[i]);
    return (float)(g[i] * w.w0 + g[i + 1] * w.w1);
}
// the blur's level below sig, and how far on to the next
__forceinline int LevelOf(float sig, float& f)
{
    int l = 0;
    while(l < kLevels - 2 && kLevelSigma[l + 1] <= sig) l++;
    f = Min((sig - kLevelSigma[l]) * (1 / (kLevelSigma[l + 1] - kLevelSigma[l])), 1.0f);
    return l;
}

struct F8 { __m256 v; };
struct I8 { __m256i v; };
struct M8 { __m256 v; };
struct Weight8 { __m256i v; };
__forceinline F8 Mk(__m256 v) { F8 r; r.v = v; return r; }
__forceinline I8 Mk(__m256i v) { I8 r; r.v = v; return r; }
__forceinline F8 Of(float a, F8*) { return Mk(_mm256_set1_ps(a)); }
__forceinline F8 operator+(const F8& a, const F8& b) { return Mk(_mm256_add_ps(a.v, b.v)); }
__forceinline F8 operator-(const F8& a, const F8& b) { return Mk(_mm256_sub_ps(a.v, b.v)); }
__forceinline F8 operator*(const F8& a, const F8& b) { return Mk(_mm256_mul_ps(a.v, b.v)); }
__forceinline F8 operator/(const F8& a, const F8& b) { return Mk(_mm256_div_ps(a.v, b.v)); }
__forceinline F8 Min(const F8& a, const F8& b) { return Mk(_mm256_min_ps(a.v, b.v)); }
__forceinline F8 Max(const F8& a, const F8& b) { return Mk(_mm256_max_ps(a.v, b.v)); }
__forceinline F8 Sqrt(const F8& a) { return Mk(_mm256_sqrt_ps(a.v)); }
__forceinline F8 Ceil(const F8& a) { return Mk(_mm256_ceil_ps(a.v)); }
__forceinline I8 Trunc(const F8& a) { return Mk(_mm256_cvttps_epi32(a.v)); }
__forceinline F8 ToF(const I8& a) { return Mk(_mm256_cvtepi32_ps(a.v)); }
__forceinline M8 Less(const F8& a, const F8& b) { M8 r; r.v = _mm256_cmp_ps(a.v, b.v, _CMP_LT_OQ); return r; }
__forceinline M8 Both(const M8& a, const M8& b) { M8 r; r.v = _mm256_and_ps(a.v, b.v); return r; }
__forceinline F8 Where(const M8& m, const F8& a) { return Mk(_mm256_and_ps(m.v, a.v)); }
__forceinline bool Any(const M8& m) { return _mm256_movemask_ps(m.v) != 0; }
__forceinline float Largest(const F8& a)
{
    const __m128 h = _mm_max_ps(_mm256_castps256_ps128(a.v), _mm256_extractf128_ps(a.v, 1));
    const __m128 q = _mm_max_ps(h, _mm_movehl_ps(h, h));
    return _mm_cvtss_f32(_mm_max_ss(q, _mm_shuffle_ps(q, q, 1)));
}
__forceinline I8 operator+(const I8& a, int b) { return Mk(_mm256_add_epi32(a.v, _mm256_set1_epi32(b))); }
__forceinline I8 At(const I8& J, int W, const I8& I)
{
    return Mk(_mm256_add_epi32(_mm256_mullo_epi32(J.v, _mm256_set1_epi32(W)), I.v));
}
__forceinline Weight8 WeightOf(const F8& f)
{
    const __m256i w = _mm256_cvtps_epi32(_mm256_mul_ps(f.v, _mm256_set1_ps(kOne14)));
    Weight8 r;
    r.v = _mm256_or_si256(_mm256_slli_epi32(w, 16), _mm256_sub_epi32(_mm256_set1_epi32(16384), w));
    return r;
}
__forceinline F8 Pair(const short* g, const I8& i, const Weight8& w, F8* d)
{
    const __m256i p = _mm256_i32gather_epi32((const int*)g, i.v, 2);
    if(d) d->v = _mm256_cvtepi32_ps(_mm256_madd_epi16(p, _mm256_set1_epi32(0x0001ffff)));
    return Mk(_mm256_cvtepi32_ps(_mm256_madd_epi16(p, w.v)));
}
__forceinline I8 LevelOf(const F8& sig, F8& f)
{
    __m256i l = _mm256_setzero_si256();
    for(int q = 1; q < kLevels - 1; q++)
        l = _mm256_sub_epi32(l, _mm256_castps_si256(_mm256_cmp_ps(_mm256_set1_ps(kLevelSigma[q]), sig.v, _CMP_LE_OQ)));
    const __m256 s0 = _mm256_setr_ps(kLevelSigma[0], kLevelSigma[1], kLevelSigma[2], kLevelSigma[3], 0, 0, 0, 0);
    const __m256 k = _mm256_setr_ps(1 / (kLevelSigma[1] - kLevelSigma[0]), 1 / (kLevelSigma[2] - kLevelSigma[1]),
                                    1 / (kLevelSigma[3] - kLevelSigma[2]), 1 / (kLevelSigma[4] - kLevelSigma[3]), 0, 0, 0, 0);
    f.v = _mm256_min_ps(_mm256_mul_ps(_mm256_sub_ps(sig.v, _mm256_permutevar8x32_ps(s0, l)), _mm256_permutevar8x32_ps(k, l)),
                        _mm256_set1_ps(1.0f));
    return Mk(l);
}

// ---- the water at one step of the script's time: its swirls' velocity at the points of a lattice over the frame
// (kFieldFull: their mean speed), across and down, at most kCurlMax
struct Field
{
    long long k;               // the step: k kDt into the script
    double sx, sy;             // pixels a swirl across and down
    int fw, fh;
    double gp;                 // pixels between the lattice's points
    int GW, GH;
    std::vector<short> u, v;
    unsigned long long used;
    size_t Bytes() const { return sizeof(*this) + (u.size() + v.size()) * sizeof(short); }
    bool Same(const Field& f) const { return f.k == k && f.sx == sx && f.sy == sy && f.fw == fw && f.fh == fh; }
};

// the glyphs' coverage of the cells of a grid of their own, and what is made of it
struct Base
{
    unsigned long long hash;   // of the glyphs' bitmaps and how they lie, and of the pattern
    int BW, BH;                // cells
    int ro;                    // the push's blur
    double cs, grain;          // pixels a cell, a grain
    std::vector<short> lev;    // the coverage blurred more and more, a level after another (kFull: kGrainMost)
    std::vector<short> pu, pv; // the push away from the strokes, across and down (kFull: 1)
    unsigned long long used;
    size_t Bytes() const { return sizeof(*this) + (lev.size() + pu.size() + pv.size()) * sizeof(short); }
    bool Same(const Base& b) const
    {
        return b.hash == hash && b.BW == BW && b.BH == BH && b.ro == ro && b.cs == cs && b.grain == grain;
    }
};

SRWLOCK s_lock = SRWLOCK_INIT;
unsigned long long s_clock = 0;

// things worked out once and kept, those used longest ago let go beyond the budget; one not there yet is made by make
// (outside the lock)
template<class T> struct Kept
{
    std::vector<std::shared_ptr<T>> all;

    template<class Make> std::shared_ptr<const T> Get(const T& key, size_t budget, Make make)
    {
        std::shared_ptr<T> r = Find(key);
        if(r) return r;
        std::shared_ptr<T> made = std::make_shared<T>(key);
        make(*made);
        vsfm::Held held(s_lock);
        for(size_t q = 0; q < all.size() && !r; q++)
            if(all[q]->Same(key)) r = all[q];
        if(!r)
        {
            r = made;
            all.push_back(r);
        }
        r->used = ++s_clock;
        for(;;)
        {
            size_t total = 0;
            int oldest = -1;
            for(int q = 0; q < (int)all.size(); q++)
            {
                total += all[q]->Bytes();
                if(all[q] != r && (oldest < 0 || all[q]->used < all[oldest]->used)) oldest = q;
            }
            if(total <= budget || oldest < 0) break;
            all.erase(all.begin() + oldest);
        }
        return r;
    }

    std::shared_ptr<T> Find(const T& key)
    {
        std::shared_ptr<T> r;
        vsfm::Held held(s_lock);
        for(size_t q = 0; q < all.size() && !r; q++)
            if(all[q]->Same(key))
            {
                r = all[q];
                r->used = ++s_clock;
            }
        return r;
    }
};
Kept<Field> s_fields;
Kept<Base> s_bases;

short Short(float a, float full)
{
    const float v = floorf(a * full + 0.5f);
    return (short)(v > 32767 ? 32767 : v < -32767 ? -32767 : v);
}

void MakeField(Field& F)
{
    const double gp = F.gp, sx = F.sx, sy = F.sy;
    const int GW = F.GW, GH = F.GH;
    const int PW = GW + 2, PH = GH + 2; // the stream function, a point more all round
    std::vector<float> psi((size_t)PW * PH);
    const float z = (float)(F.k * kDt * kEvolve);
    vsfm::ParallelRows(PH, PW * 4, [&](int r0, int r1)
    {
        for(int r = r0; r < r1; r++)
        {
            const float Y = (float)((r - 1) * gp / sy);
            float* row = &psi[(size_t)r * PW];
            for(int q = 0; q < PW; q++) row[q] = Psi((float)((q - 1) * gp / sx), Y, z);
        }
    }, 4);
    F.u.resize((size_t)GW * GH);
    F.v.resize((size_t)GW * GH);
    const float norm = CurlNorm();
    const float ky = (float)(sy / (2 * gp)) / norm, kx = (float)(sx / (2 * gp)) / norm;
    for(int J = 0; J < GH; J++)
    {
        const float* p = &psi[(size_t)(J + 1) * PW + 1];
        short *u = &F.u[(size_t)J * GW], *v = &F.v[(size_t)J * GW];
        for(int I = 0; I < GW; I++, p++)
        {
            float cx = (p[PW] - p[-PW]) * ky, cy = -(p[1] - p[-1]) * kx;
            const float m2 = cx * cx + cy * cy;
            if(m2 > kCurlMax * kCurlMax)
            {
                const float s = kCurlMax / sqrtf(m2);
                cx *= s;
                cy *= s;
            }
            u[I] = Short(cx, kFieldFull);
            v[I] = Short(cy, kFieldFull);
        }
    }
}

std::shared_ptr<const Field> GetField(long long k, double sx, double sy, int fw, int fh)
{
    Field key;
    key.k = k;
    key.sx = sx;
    key.sy = sy;
    key.fw = fw;
    key.fh = fh;
    key.gp = max(fh / (double)kLattice, min(sx, sy) / kPerSwirl);
    key.GW = (int)ceil(fw / key.gp) + 2;
    key.GH = (int)ceil(fh / key.gp) + 2;
    key.used = 0;
    return s_fields.Get(key, kBudget, MakeField);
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

// a box blur of radius r over a W by H grid, across then down (outside it: nothing)
void BoxBlur(std::vector<float>& a, int W, int H, int r, std::vector<float>& tmp)
{
    tmp.resize(a.size());
    const float k = 1.0f / (2 * r + 1);
    for(int y = 0; y < H; y++)
    {
        const float* s = &a[(size_t)y * W];
        float* d = &tmp[(size_t)y * W];
        float acc = 0;
        for(int x = 0; x <= r && x < W; x++) acc += s[x];
        for(int x = 0; x < W; x++)
        {
            d[x] = max(0.0f, acc * k);
            if(x - r >= 0) acc -= s[x - r];
            if(x + r + 1 < W) acc += s[x + r + 1];
        }
    }
    std::vector<float> sum(W, 0.0f);
    float* acc = &sum[0];
    for(int y = 0; y <= r && y < H; y++)
    {
        const float* s = &tmp[(size_t)y * W];
        for(int x = 0; x < W; x++) acc[x] += s[x];
    }
    for(int y = 0; y < H; y++)
    {
        float* d = &a[(size_t)y * W];
        for(int x = 0; x < W; x++) d[x] = max(0.0f, acc[x] * k);
        if(y - r >= 0)
        {
            const float* s = &tmp[(size_t)(y - r) * W];
            for(int x = 0; x < W; x++) acc[x] -= s[x];
        }
        if(y + r + 1 < H)
        {
            const float* s = &tmp[(size_t)(y + r + 1) * W];
            for(int x = 0; x < W; x++) acc[x] += s[x];
        }
    }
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

// one of the times a path is followed back to
struct Sample
{
    double a;                          // its age: s before now
    std::shared_ptr<const Field> F;    // the water for the step on from it (further back)
    float lat;                         // the lattice's points a frame cell
    float cx, cy;                      // the swirls' speed: frame cells a second across and down, at their mean speed
    float px, py;                      // the push's, at its most
    float sink;                        // frame cells a second down
    float bx, by;                      // the base's cell 0 then: its centre, in frame cells
    float we;                          // ink given off then (a second, at full coverage), faded since
    float sig;                         // its blur since (cells, as a deviation)
    float wseg;                        // the step back to it from the time before: its length by the two times' mean we
    float ux0, uy0, ux1, uy1;          // the base's boxes from this time on, frame cells
    float reach2;                      // how far a path can go on from here, squared
};

// the paths' way back, for F a float or eight
struct Water
{
    const Sample* sm;
    int S;
    const Base* B;

    // a grid pair's two values at (gx, gy); with g, their changes a point across and down as well (a's, then b's)
    template<class F> static __forceinline void Look(const short* a, const short* b, int W, const F& gx, const F& gy,
                                                     F& va, F& vb, F* g)
    {
        F* const none = nullptr;
        const auto I = Trunc(gx), J = Trunc(gy);
        const auto w = WeightOf(gx - ToF(I));
        const F fy = gy - ToF(J);
        const auto i = At(J, W, I);
        const auto i2 = i + W;
        F da0, da1, db0, db1;
        const F a0 = Pair(a, i, w, g ? &da0 : none), a1 = Pair(a, i2, w, g ? &da1 : none);
        const F b0 = Pair(b, i, w, g ? &db0 : none), b1 = Pair(b, i2, w, g ? &db1 : none);
        va = a0 + (a1 - a0) * fy;
        vb = b0 + (b1 - b0) * fy;
        if(g)
        {
            const F k = Of(kOne14, none);
            g[0] = (da0 + (da1 - da0) * fy) * k;
            g[1] = a1 - a0;
            g[2] = (db0 + (db1 - db0) * fy) * k;
            g[3] = b1 - b0;
        }
    }

    // the water's velocity at (x, y) at the time q (frame cells a second), and its changes a cell across and down
    template<class F> __forceinline void Velocity(const Sample& q, const F& x, const F& y, F& ux, F& uy, F* g) const
    {
        F* const t = nullptr;
        const Field& D = *q.F;
        const F zero = Of(0.0f, t), lat = Of(q.lat, t);
        const F gx = Min(Max(x * lat, zero), Of(D.GW - 1.001f, t)), gy = Min(Max(y * lat, zero), Of(D.GH - 1.001f, t));
        F a, b;
        Look(D.u.data(), D.v.data(), D.GW, gx, gy, a, b, g);
        const float k = 1 / (kOne14 * kFieldFull);
        const F cx = Of(q.cx * k, t), cy = Of(q.cy * k, t);
        ux = a * cx;
        uy = b * cy + Of(q.sink, t);
        if(g)
        {
            const F gcx = cx * lat, gcy = cy * lat;
            g[0] = g[0] * gcx;
            g[1] = g[1] * gcx;
            g[2] = g[2] * gcy;
            g[3] = g[3] * gcy;
        }
        // the push away from the strokes, where the glyphs were then
        const F bx = x - Of(q.bx, t), by = y - Of(q.by, t);
        const auto in = Inside(bx, by);
        if(Any(in))
        {
            const float kp = 1 / (kOne14 * kFull);
            const F px = Of(q.px * kp, t), py = Of(q.py * kp, t);
            F h[4];
            Look(B->pu.data(), B->pv.data(), B->BW, Where(in, bx), Where(in, by), a, b, g ? h : t);
            ux = ux + Where(in, a * px);
            uy = uy + Where(in, b * py);
            if(g)
            {
                g[0] = g[0] + Where(in, h[0] * px);
                g[1] = g[1] + Where(in, h[1] * px);
                g[2] = g[2] + Where(in, h[2] * py);
                g[3] = g[3] + Where(in, h[3] * py);
            }
        }
    }

    template<class F> __forceinline auto Inside(const F& bx, const F& by) const -> decltype(Less(bx, by))
    {
        F* const t = nullptr;
        const F low = Of(-1e-30f, t);
        return Both(Both(Less(low, bx), Less(low, by)), Both(Less(bx, Of(B->BW - 1.0f, t)), Less(by, Of(B->BH - 1.0f, t))));
    }

    // the coverage at (bx, by) of the base, blurred by sig
    template<class F> __forceinline F Cover(const F& bx, const F& by, const F& sig) const
    {
        F *const t = nullptr, *const none = nullptr;
        const auto in = Inside(bx, by);
        if(!Any(in)) return Of(0.0f, t);
        const int W = B->BW, N = W * B->BH;
        const F gx = Max(Where(in, bx), Of(0.0f, t)), gy = Max(Where(in, by), Of(0.0f, t));
        F lf;
        const auto l = LevelOf(sig, lf);
        const auto I = Trunc(gx), J = Trunc(gy);
        const auto w = WeightOf(gx - ToF(I));
        const F fy = gy - ToF(J);
        const auto i = At(l, N, At(J, W, I));
        const short* g = B->lev.data();
        const F a0 = Pair(g, i, w, none), a1 = Pair(g, i + W, w, none);
        const F b0 = Pair(g, i + N, w, none), b1 = Pair(g, i + (N + W), w, none);
        const F a = a0 + (a1 - a0) * fy, b = b0 + (b1 - b0) * fy;
        // blurred more than the last level: that much less
        const F least = Min(Of(kLevelSigma[kLevels - 1], t) / Max(sig, Of(1e-3f, t)), Of(1.0f, t));
        return Where(in, (a + (b - a) * lf) * least);
    }

    // the ink at (x, y), where active: its path followed back, the coverage it passed through added up; foot: the
    // blur of what is looked at there (cells, as a deviation)
    template<class F, class M> __forceinline F Trace(F x, F y, M active, float foot) const
    {
        F* const t = nullptr;
        const F zero = Of(0.0f, t), one = Of(1.0f, t), half = Of(0.5f, t);
        const F foot2 = Of(foot * foot, t);
        F acc = zero;
        F j00 = one, j01 = zero, j10 = zero, j11 = one; // where water a cell away was, from the path
        F sg0 = Sqrt(Of(sm[0].sig * sm[0].sig, t) + foot2);
        active = Both(active, Near(sm[0], x, y));
        if(!Any(active)) return acc;
        for(int j = 1; j < S; j++)
        {
            // back from the time before along the water then (the midpoint's velocity)
            const Sample& q = sm[j - 1];
            const Sample& s = sm[j];
            const float hs = (float)(s.a - q.a);
            if(hs <= 0) continue;
            const F h = Of(hs, t), h2 = Of(0.5f * hs, t);
            F vx, vy, ux, uy, g[4];
            Velocity(q, x, y, vx, vy, t);
            Velocity(q, x - h2 * vx, y - h2 * vy, ux, uy, g);
            const F nx = x - h * ux, ny = y - h * uy;
            // what the step makes of a cell of water: 1 - h grad u + (h grad u)^2 / 2
            const F c = g[1] * g[2], hh = Of(0.5f * hs * hs, t);
            const F m00 = one - h * g[0] + hh * (g[0] * g[0] + c), m01 = zero - h * g[1];
            const F m10 = zero - h * g[2], m11 = one - h * g[3] + hh * (g[3] * g[3] + c);
            const F n00 = m00 * j00 + m01 * j10, n01 = m00 * j01 + m01 * j11;
            const F n10 = m10 * j00 + m11 * j10, n11 = m10 * j01 + m11 * j11;
            j00 = n00;
            j01 = n01;
            j10 = n10;
            j11 = n11;
            // its longer side, squared (its area stays 1)
            const F long2 = Max(j00 * j00 + j01 * j01 + j10 * j10 + j11 * j11 - one, one);
            const F sg1 = Sqrt(Of(s.sig * s.sig, t) + foot2 * long2);
            // the coverage along the step, the glyphs moving as they did over it
            if(s.wseg > 0)
            {
                const F ax0 = x - Of(q.bx, t), ay0 = y - Of(q.by, t), ax1 = nx - Of(s.bx, t), ay1 = ny - Of(s.by, t);
                const M hit = Both(active, Both(Both(Less(zero, Max(ax0, ax1)), Less(zero, Max(ay0, ay1))),
                                                Both(Less(Min(ax0, ax1), Of(B->BW - 1.0f, t)), Less(Min(ay0, ay1), Of(B->BH - 1.0f, t)))));
                if(Any(hit))
                {
                    const F dx = ax1 - ax0, dy = ay1 - ay0, ds = sg1 - sg0;
                    const F kx = h * (ux - vx), ky = h * (uy - vy); // the step's bend: how far off straight it runs
                    const F m = Where(hit, Min(Max(Ceil(Sqrt(dx * dx + dy * dy) / (Of(kSub, t) * Min(sg0, sg1))), one), Of(32.0f, t)));
                    const F im = one / Max(m, one);
                    const int n = (int)Largest(m);
                    F sum = zero;
                    for(int u = 0; u < n; u++)
                    {
                        const F T = Of(u + 0.5f, t) * im, tb = T * (one - T);
                        sum = sum + Where(Less(Of((float)u, t), m), Cover(ax0 + dx * T + kx * tb, ay0 + dy * T + ky * tb, sg0 + ds * T));
                    }
                    acc = acc + sum * im * Of(s.wseg, t);
                }
            }
            x = nx;
            y = ny;
            sg0 = sg1;
            active = Both(active, Both(Near(s, x, y), Less(long2, Of(kStretch2, t))));
            if(!Any(active)) break;
        }
        return acc * Of(1 / (kOne14 * kFull), t);
    }

    // whether a path at (x, y) at the time s can still come upon the glyphs
    template<class F> __forceinline auto Near(const Sample& s, const F& x, const F& y) const -> decltype(Less(x, y))
    {
        F* const t = nullptr;
        const F zero = Of(0.0f, t);
        const F dx = Max(zero, Max(Of(s.ux0, t) - x, x - Of(s.ux1, t))), dy = Max(zero, Max(Of(s.uy0, t) - y, y - Of(s.uy1, t)));
        return Less(dx * dx + dy * dy, Of(s.reach2 + 1e-3f, t));
    }

    // the ink at n points of a row at y, d cells from one to the next, from x on; where on is 0, none
    void Row(float x, float y, float d, int n, const unsigned char* on, float foot, float* out) const
    {
        for(int i = 0; i < n; i++) out[i] = on[i] ? Trace<float, bool>(x + i * d, y, true, foot) : 0.0f;
    }
    void Row_AVX2(float x, float y, float d, int n, const unsigned char* on, float foot, float* out) const
    {
        const __m256 iota = _mm256_setr_ps(0, 1, 2, 3, 4, 5, 6, 7);
        for(int i = 0; i < n; i += 8)
        {
            unsigned __int64 b = 0;
            const int m = min(8, n - i);
            memcpy(&b, on + i, m);
            __m256 r = _mm256_setzero_ps();
            if(b)
            {
                M8 active;
                active.v = _mm256_castsi256_ps(_mm256_cmpgt_epi32(_mm256_cvtepu8_epi32(_mm_loadl_epi64((const __m128i*)&b)), _mm256_setzero_si256()));
                const F8 X = Mk(_mm256_add_ps(_mm256_set1_ps(x), _mm256_mul_ps(_mm256_add_ps(_mm256_set1_ps((float)i), iota), _mm256_set1_ps(d))));
                const F8 v = Trace<F8, M8>(X, Mk(_mm256_set1_ps(y)), active, foot);
                r = v.v;
            }
            if(m == 8) _mm256_storeu_ps(out + i, r);
            else
            {
                float o[8];
                _mm256_storeu_ps(o, r);
                memcpy(out + i, o, m * sizeof(float));
            }
        }
        _mm256_zeroupper();
    }
};

// the glyphs' coverage of the base's cells, how much ink each gives off, and what is made of it
void MakeBase(Base& B, const SmokeLine& L, double rx, double ry, double LX0, double LY0, int CW, int CH, int pad)
{
    const int BW = B.BW, BH = B.BH;
    const size_t BN = (size_t)BW * BH;
    const double cs = B.cs;
    std::vector<float> c(BN, 0.0f), tmp;
    const float k64 = (float)(1 / (64 * cs * cs));
    for(int k = 0; k < L.npieces; k++)
    {
        const SmokePiece& P = L.pieces[k];
        const double ox = P.x - rx - LX0 + 0.5, oy = P.y - ry - LY0 + 0.5;
        for(int y = 0; y < P.h; y++)
        {
            const unsigned char* row = P.cov + (size_t)y * P.pitch;
            const int b = (int)floor((oy + y) / cs);
            if(b < 0 || b >= CH) continue;
            float* dst = &c[(size_t)(b + pad) * BW + pad];
            for(int x = 0; x < P.w; x++)
            {
                const unsigned char v = row[(size_t)x * P.step];
                if(!v) continue;
                const int a = (int)floor((ox + x) / cs);
                if(a >= 0 && a < CW) dst[a] += min(64, (int)v) * k64;
            }
        }
    }
    for(size_t q = 0; q < BN; q++) c[q] = min(1.0f, c[q]);

    // the push away from the strokes
    B.pu.assign(BN, 0);
    B.pv.assign(BN, 0);
    {
        std::vector<float> b = c;
        for(int q = 0; q < 3; q++) BoxBlur(b, BW, BH, B.ro, tmp);
        for(int y = 1; y < BH - 1; y++)
            for(int x = 1; x < BW - 1; x++)
            {
                const size_t i = (size_t)y * BW + x;
                const float g = kPushGain * B.ro / (b[i] + kPush) * 0.5f;
                float ox = -(b[i + 1] - b[i - 1]) * g, oy = -(b[i + BW] - b[i - BW]) * g;
                const float m2 = ox * ox + oy * oy;
                if(m2 > 1)
                {
                    const float s = 1 / sqrtf(m2);
                    ox *= s;
                    oy *= s;
                }
                B.pu[i] = Short(ox, kFull);
                B.pv[i] = Short(oy, kFull);
            }
    }

    // more ink from some places than from others, as much as before in all
    if(kGrain > 0)
    {
        const float f = (float)(cs / B.grain), z = (L.seed & 63) + 0.5f;
        double before = 0, after = 0;
        for(int y = pad; y < pad + CH; y++)
            for(int x = pad; x < pad + CW; x++)
            {
                float& v = c[(size_t)y * BW + x];
                if(v <= 0) continue;
                float n = 0.5f + 0.9f * Noise3((x - pad) * f + 7.7f, (y - pad) * f + 3.3f, z);
                n = n < 0 ? 0 : n > 1 ? 1 : n;
                n = n * n * (3 - 2 * n);
                before += v;
                v *= 1 - kGrain + kGrain * n;
                after += v;
            }
        const float k = after > 0 ? (float)(before / after) : 1.0f;
        for(size_t q = 0; q < BN; q++) c[q] = min(kGrainMost, c[q] * k);
    }

    // blurred more and more (kFull: kGrainMost)
    B.lev.resize(BN * kLevels);
    for(int l = 0; l < kLevels; l++)
    {
        if(kLevelBox[l] > 0)
            for(int q = 0; q < 2; q++) BoxBlur(c, BW, BH, kLevelBox[l], tmp);
        short* d = &B.lev[BN * l];
        for(size_t q = 0; q < BN; q++) d[q] = Short(c[q], kFull / kGrainMost);
    }
}

// a grid smoothed over a cell's neighbours (1 2 1 across and down)
void Smooth(std::vector<float>& a, std::vector<float>& t, int W, int H)
{
    t.resize(a.size());
    vsfm::ParallelRows(H, W, [&](int r0, int r1)
    {
        for(int r = r0; r < r1; r++)
        {
            const float* s = &a[(size_t)r * W];
            float* d = &t[(size_t)r * W];
            d[0] = 0.75f * s[0] + 0.25f * s[1];
            for(int i = 1; i < W - 1; i++) d[i] = 0.5f * s[i] + 0.25f * (s[i - 1] + s[i + 1]);
            d[W - 1] = 0.75f * s[W - 1] + 0.25f * s[W - 2];
        }
    }, 16);
    vsfm::ParallelRows(H, W, [&](int r0, int r1)
    {
        for(int r = r0; r < r1; r++)
        {
            const float* s = &t[(size_t)r * W];
            const float* u = &t[(size_t)(r > 0 ? r - 1 : r) * W];
            const float* v = &t[(size_t)(r + 1 < H ? r + 1 : r) * W];
            float* d = &a[(size_t)r * W];
            for(int i = 0; i < W; i++) d[i] = 0.5f * s[i] + 0.25f * (u[i] + v[i]);
        }
    }, 16);
}
}

RECT InkDraw(void* bits, int pitch, int fw, int fh, const SmokeLine& L)
{
    RECT none = {0, 0, 0, 0};
    if(!bits || fw <= 0 || fh <= 0 || !L.ops || L.ops->empty() || !L.pieces || L.npieces <= 0 || L.opacity <= 0)
        return none;
    {
        double most = kDefault[AMOUNT];
        for(size_t k = 0; k < L.ops->size(); k++)
            if((*L.ops)[k].given >> AMOUNT & 1) most = max(most, (double)(*L.ops)[k].v[AMOUNT]);
        if(most <= 0) return none;
    }

    double now[NPARAM];
    ParamsAt(*L.ops, L.time, L.duration, now);
    const double cs = max(1.0, fh / (double)kCells);
    const int FW = (int)ceil(fw / cs), FH = (int)ceil(fh / cs);
    const double scale = (L.scalex + L.scaley) / 2;

    // the glyphs' coverage of the cells of a grid of their own (the base), laid from the first glyph's corner, with
    // room about them for the blurs
    Base key;
    key.cs = cs;
    key.grain = kGrainSize * scale;
    key.ro = max(1, min(24, (int)floor(now[SWIRL] * scale / cs / 3 + 0.5))); // the push's blur
    key.used = 0;
    int blurs = 0;
    for(int l = 0; l < kLevels; l++) blurs += 2 * kLevelBox[l];
    const int pad = max(3 * key.ro, blurs) + 2;
    const double rx = L.pieces[0].x, ry = L.pieces[0].y;
    double lx0 = 1e30, ly0 = 1e30, lx1 = -1e30, ly1 = -1e30;
    unsigned long long hash = 14695981039346656037ull;
    auto mix = [&](unsigned long long v) { hash = (hash ^ v) * 1099511628211ull; hash ^= hash >> 32; };
    mix(L.seed & 63);
    bool any = false;
    for(int k = 0; k < L.npieces; k++)
    {
        const SmokePiece& P = L.pieces[k];
        lx0 = min(lx0, P.x - rx); lx1 = max(lx1, P.x - rx + P.w);
        ly0 = min(ly0, P.y - ry); ly1 = max(ly1, P.y - ry + P.h);
        mix((unsigned long long)(long long)floor((P.x - rx) * 64 + 0.5));
        mix((unsigned long long)(long long)floor((P.y - ry) * 64 + 0.5));
        mix(((unsigned long long)P.w << 32) | (unsigned)P.h);
        for(int y = 0; y < P.h; y++)
        {
            const unsigned char* row = P.cov + (size_t)y * P.pitch;
            for(int x = 0; x < P.w; x++)
            {
                const unsigned char v = row[(size_t)x * P.step];
                any |= v != 0;
                mix(v);
            }
        }
    }
    if(!any) return none;
    const double LX0 = floor(lx0), LY0 = floor(ly0);
    const int CW = (int)ceil((lx1 - LX0) / cs) + 1, CH = (int)ceil((ly1 - LY0) / cs) + 1;
    if(CW <= 1 || CH <= 1 || CW > 4 * FW || CH > 4 * FH) return none;
    key.hash = hash;
    const int BW = key.BW = CW + 2 * pad, BH = key.BH = CH + 2 * pad;
    const std::shared_ptr<const Base> base =
        s_bases.Get(key, kBudget / 8, [&](Base& B) { MakeBase(B, L, rx, ry, LX0, LY0, CW, CH, pad); });

    // the times the paths are followed back to: now, then the steps of the script's time before it, as far as three
    // lives back or the line's start
    const double ts = (L.start + (double)L.time) / 1000;
    const double life = now[LIFE] / 1000, A = kReach * life;
    const int stride = max(1, (int)ceil(A / (kDt * kMaxSamples)));
    const double sd = stride * kDt;
    const long long n0 = (long long)floor(ts / sd);
    std::vector<double> ages(1, 0.0);
    for(long long q = n0; (int)ages.size() < kMaxSamples + 2; q--)
    {
        const double a = ts - q * sd;
        if(a > A || L.time - a * 1000 < 0) break;
        ages.push_back(a);
    }
    int nowX, nowY;
    MovedTo(L, L.time, nowX, nowY);
    const double bo_x = (rx + LX0) / cs - pad + 0.5, bo_y = (ry + LY0) / cs - pad + 0.5;
    const int S = (int)ages.size();
    std::vector<Sample> sm(S);
    std::vector<float> vmax(S);
    double total = 0;
    for(int j = 0; j < S; j++)
    {
        Sample& s = sm[j];
        s.a = ages[j];
        const double tms = L.time - s.a * 1000;
        double v[NPARAM];
        ParamsAt(*L.ops, tms, L.duration, v);
        const long long k = (n0 - max(0, j - 1)) * stride;
        s.F = GetField(k, v[SWIRL] * L.scalex, v[SWIRL] * L.scaley, fw, fh);
        s.lat = (float)(cs / s.F->gp);
        const double f = v[SPREAD] / 100, spx = v[SPEED] * L.scalex / cs, spy = v[SPEED] * L.scaley / cs;
        s.cx = (float)(spx * (1 - f));
        s.cy = (float)(spy * (1 - f));
        s.px = (float)(spx * f);
        s.py = (float)(spy * f);
        s.sink = (float)(v[SINK] * L.scaley / cs);
        vmax[j] = (float)(max(spx, spy) * ((1 - f) * kCurlMax + f) + fabs(s.sink));
        int mx, my;
        MovedTo(L, tms, mx, my);
        s.bx = (float)(bo_x + (mx - nowX) / 8.0 / cs);
        s.by = (float)(bo_y + (my - nowY) / 8.0 / cs);
        // ink given off then, faded since
        const double u = s.a / A;
        double taper = 1;
        if(u > kTaper)
        {
            const double q = min(1.0, (u - kTaper) / (1 - kTaper));
            taper = 1 - q * q * (3 - 2 * q);
        }
        s.we = (float)(v[AMOUNT] / 100 * kRate * pow(2.0, -s.a / life) * taper);
        s.sig = (float)(kBlur0 + (kBlur - kBlur0) * sqrt(s.a / life));
        s.wseg = j > 0 ? (float)((s.a - ages[j - 1]) * 0.5 * (s.we + sm[j - 1].we) * kGrainMost) : 0.0f; // (the base's: its share)
        total += s.wseg;
    }
    if(total <= 0) return none;
    // how far a path can still go from each time, and where the glyphs are from it on
    {
        double reach = 0;
        float x0 = 1e30f, y0 = 1e30f, x1 = -1e30f, y1 = -1e30f;
        for(int j = S - 1; j >= 0; j--)
        {
            Sample& s = sm[j];
            if(j + 1 < S) reach += vmax[j] * (ages[j + 1] - ages[j]);
            x0 = min(x0, s.bx - 0.5f); x1 = max(x1, s.bx + BW - 0.5f);
            y0 = min(y0, s.by - 0.5f); y1 = max(y1, s.by + BH - 0.5f);
            s.ux0 = x0; s.uy0 = y0; s.ux1 = x1; s.uy1 = y1;
            s.reach2 = (float)(reach * reach);
        }
    }

    // the cells ink can reach
    const double R0 = sqrt((double)sm[0].reach2);
    const int Ri0 = max(0, (int)floor(sm[0].ux0 - R0)) / kCoarse * kCoarse, Rj0 = max(0, (int)floor(sm[0].uy0 - R0)) / kCoarse * kCoarse;
    const int Ri1 = min(FW, (int)ceil(sm[0].ux1 + R0)), Rj1 = min(FH, (int)ceil(sm[0].uy1 + R0));
    if(Ri1 - Ri0 < 2 || Rj1 - Rj0 < 2) return none;
    Water water;
    water.sm = sm.data();
    water.S = S;
    water.B = base.get();
    const bool avx2 = vsfm::HasAVX2();
    // first every kCoarse-th cell across and down, looking at all that lies about it; then every cell near one of
    // those that found ink, the rest left with none
    const int KW = (Ri1 - Ri0 - 1) / kCoarse + 2, KH = (Rj1 - Rj0 - 1) / kCoarse + 2;
    std::vector<unsigned char> hot((size_t)KW * KH, 0), warm((size_t)KW * KH, 0);
    vsfm::ParallelRows(KH, KW * S, [&](int r0, int r1)
    {
        std::vector<unsigned char> on(KW, 1);
        std::vector<float> ink(KW);
        for(int R = r0; R < r1; R++)
        {
            const float x = Ri0 + 0.5f, y = Rj0 + R * kCoarse + 0.5f;
            if(avx2) water.Row_AVX2(x, y, (float)kCoarse, KW, &on[0], 0.5f * kCoarse, &ink[0]);
            else water.Row(x, y, (float)kCoarse, KW, &on[0], 0.5f * kCoarse, &ink[0]);
            for(int I = 0; I < KW; I++) hot[(size_t)R * KW + I] = ink[I] > kHot ? 1 : 0;
        }
    }, 1);
    int wi0 = INT_MAX, wi1 = -1, wr0 = INT_MAX, wr1 = -1;
    for(int R = 0; R < KH; R++)
        for(int I = 0; I < KW; I++)
        {
            if(!hot[(size_t)R * KW + I]) continue;
            for(int r = max(0, R - 1); r <= min(KH - 1, R + 1); r++)
                for(int i = max(0, I - 1); i <= min(KW - 1, I + 1); i++) warm[(size_t)r * KW + i] = 1;
            wi0 = min(wi0, I - 1); wi1 = max(wi1, I + 1);
            wr0 = min(wr0, R - 1); wr1 = max(wr1, R + 1);
        }
    if(wi1 < 0) return none;
    // the grid: those cells, and two more all round for the smoothing
    const int Qi0 = Ri0 + max(0, wi0) * kCoarse, Qi1 = min(Ri1, Ri0 + wi1 * kCoarse);
    const int Qj0 = Rj0 + max(0, wr0) * kCoarse, Qj1 = min(Rj1, Rj0 + wr1 * kCoarse);
    const int RW = Qi1 - Qi0 + 4, RH = Qj1 - Qj0 + 4;
    if(RW < 6 || RH < 6) return none;
    std::vector<float> D((size_t)RW * RH, 0.0f), T;
    vsfm::ParallelRows(Qj1 - Qj0, RW * S, [&](int r0, int r1)
    {
        std::vector<unsigned char> on(RW);
        for(int r = r0; r < r1; r++)
        {
            const unsigned char* n0 = &warm[(size_t)((Qj0 - Rj0 + r) / kCoarse) * KW];
            const unsigned char* n1 = n0 + KW;
            const int n = Qi1 - Qi0;
            for(int i = 0; i < n; i++)
            {
                const int I = (Qi0 - Ri0 + i) / kCoarse;
                on[i] = n0[I] | n0[I + 1] | n1[I] | n1[I + 1];
            }
            float* out = &D[(size_t)(r + 2) * RW + 2];
            if(avx2) water.Row_AVX2(Qi0 + 0.5f, Qj0 + r + 0.5f, 1.0f, n, &on[0], kFoot, out);
            else water.Row(Qi0 + 0.5f, Qj0 + r + 0.5f, 1.0f, n, &on[0], kFoot, out);
        }
    }, 2);

    // a sheet of ink seen edge on: where it changes, more of it is looked through
    Smooth(D, T, RW, RH);
    {
        std::vector<float> E(D.size(), 0.0f);
        vsfm::ParallelRows(RH, RW, [&](int r0, int r1)
        {
            for(int r = max(1, r0); r < min(RH - 1, r1); r++)
            {
                const float *a = &D[(size_t)r * RW], *u = a - RW, *d = a + RW;
                float* e = &E[(size_t)r * RW];
                for(int i = 1; i < RW - 1; i++)
                {
                    const float gx = 0.5f * (a[i + 1] - a[i - 1]), gy = 0.5f * (d[i] - u[i]);
                    e[i] = gx * gx + gy * gy;
                }
            }
        }, 16);
        Smooth(E, T, RW, RH);
        for(size_t i = 0; i < D.size(); i++) D[i] += kEdge * sqrtf(E[i]);
    }

    // onto the frame: the cells' ink between their centres
    RECT out = none;
    const int Oi = Qi0 - 2, Oj = Qj0 - 2;
    const int X0 = max(0, (int)ceil(Oi * cs - 0.5)), X1 = min(fw, (int)floor((Oi + RW) * cs + 0.5));
    const int Y0 = max(0, (int)ceil(Oj * cs - 0.5)), Y1 = min(fh, (int)floor((Oj + RH) * cs + 0.5));
    if(X1 <= X0 || Y1 <= Y0) return out;
    const float opacity = (float)L.opacity, cr = (float)L.r, cg = (float)L.g, cb = (float)L.b;
    const int BHp = Y1 - Y0;
    std::vector<Box> boxes((BHp + 7) / 8 + 1);
    const float* Dd = D.data();
    vsfm::ParallelRows(BHp, X1 - X0, [&](int r0, int r1)
    {
        Box& bb = boxes[r0 / 8];
        for(int yy = r0; yy < r1; yy++)
        {
            const int Y = Y0 + yy;
            DWORD* dst = (DWORD*)((char*)bits + (ptrdiff_t)Y * pitch);
            const float gy = (float)((Y + 0.5) / cs - Oj - 0.5);
            const float gyc = gy >= 0 ? (gy <= RH - 1.001f ? gy : RH - 1.001f) : 0;
            const int j = (int)gyc;
            const float fy = gyc - j;
            for(int X = X0; X < X1; X++)
            {
                const float gx = (float)((X + 0.5) / cs - Oi - 0.5);
                const float gxc = gx >= 0 ? (gx <= RW - 1.001f ? gx : RW - 1.001f) : 0;
                const int i = (int)gxc;
                const float fx = gxc - i;
                const float* q = Dd + (size_t)j * RW + i;
                if(q[0] < 1e-4f && q[1] < 1e-4f && q[RW] < 1e-4f && q[RW + 1] < 1e-4f) continue;
                const float dd = Lerp(Lerp(q[0], q[1], fx), Lerp(q[RW], q[RW + 1], fx), fy);
                const float a = (1 - expf(-dd)) * opacity;
                if(a < 1.0f / 512) continue;
                const float dth = s_bayer[Y & 3][X & 3];
                const DWORD o = dst[X];
                const float c[3] = {(float)(o & 0xff), (float)((o >> 8) & 0xff), (float)((o >> 16) & 0xff)};
                const float col[3] = {cb, cg, cr};
                DWORD res = 0;
                for(int ch = 0; ch < 3; ch++)
                {
                    const int iv = (int)(c[ch] * (1 - a) + col[ch] * a + dth);
                    res |= (DWORD)(iv > 255 ? 255 : iv < 0 ? 0 : iv) << (8 * ch);
                }
                const int na = (int)((o >> 24) * (1 - a) + dth);
                dst[X] = res | ((DWORD)(na > 255 ? 255 : na) << 24);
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
