// AVX is enabled for this translation unit only. The caller checks both
// the hardware and the OS. Do not add any startup code to this file.
#include "stdafx.h"
#include "STS.h"
#ifdef _VSMOD
#include "NoiseShared.h"
#include <immintrin.h>

namespace noise_row
{
using V = __m256d;
static __forceinline V all(double x) { return _mm256_set1_pd(x); }
static __forceinline V add(V x, V y) { return _mm256_add_pd(x, y); }
static __forceinline V sub(V x, V y) { return _mm256_sub_pd(x, y); }
static __forceinline V mul(V x, V y) { return _mm256_mul_pd(x, y); }
static __forceinline V lerp(V x, V y, V t) { return add(x, mul(sub(y, x), t)); }
static __forceinline V fade(V x)
{
    return mul(mul(mul(x, x), x), add(mul(x, sub(mul(x, all(6)), all(15))), all(10)));
}

// Each corner chooses two signed coordinates. Save their indices, never their
// values. Even a warped octave usually stays in one cell for many pixels.
struct Cell
{
    int key;
    struct Edge
    {
        BYTE a, b;
        void set(int h, int dx, int dy, int dz)
        {
            h &= 15;
            a = (BYTE)((h < 8 ? dx : dy) + (h & 1));
            b = (BYTE)((h < 4 ? dy : h == 12 || h == 14 ? dx : dz) + ((h >> 1) & 1));
        }
        __forceinline V dot(const V* d) const { return add(d[a], d[b]); }
    } edge[8];

    void prepare(int k, int z)
    {
        key = k;
        const int X = k & 255, Y = (k >> 8) & 255;
        for(int j = 0; j < 4; j++)
        {
            const int i = j & 1, p = j >> 1;
            const int hash = s_perm[s_perm[X+i] + Y+p] + z;
            edge[j].set(s_perm[hash], 2*i, 4+2*p, 8);
            edge[j+4].set(s_perm[hash+1], 2*i, 4+2*p, 10);
        }
    }

    V sample(V xx, V yy, double zz)
    {
        const V fx = _mm256_floor_pd(xx), fy = _mm256_floor_pd(yy);
        const __m128i low = _mm_set1_epi32(255);
        const __m128i xy = _mm_or_si128(_mm_and_si128(_mm256_cvttpd_epi32(fx), low),
            _mm_slli_epi32(_mm_and_si128(_mm256_cvttpd_epi32(fy), low), 8));
        const int k = _mm_cvtsi128_si32(xy);
        if(_mm_movemask_epi8(_mm_cmpeq_epi32(xy, _mm_set1_epi32(k))) != 0xffff)
        {
            double X[4], Y[4], out[4];
            _mm256_storeu_pd(X, xx);
            _mm256_storeu_pd(Y, yy);
            for(int i = 0; i < 4; i++) out[i] = pnoise3(X[i], Y[i], zz);
            return _mm256_loadu_pd(out);
        }
        const double fz = floor(zz), z = zz - fz;
        const int Z = (int)fz & 255;
        // Bit 24 keeps the initial all-zero key distinct from the origin.
        const int id = k | (Z << 16) | (1 << 24);
        if(id != key) prepare(id, Z);
        const V x = sub(xx, fx), y = sub(yy, fy);
        const V u = fade(x), v = fade(y), w = all(nfade(z));
        const V d[12] = {x, sub(all(0), x), sub(x, all(1)), sub(all(1), x),
                          y, sub(all(0), y), sub(y, all(1)), sub(all(1), y),
                          all(z), all(-z), all(z - 1), all(1 - z)};
        return lerp(lerp(lerp(edge[0].dot(d), edge[1].dot(d), u), lerp(edge[2].dot(d), edge[3].dot(d), u), v),
                    lerp(lerp(edge[4].dot(d), edge[5].dot(d), u), lerp(edge[6].dot(d), edge[7].dot(d), u), v), w);
    }
};

static V field(Cell* cells, V x, V y, double z, int count)
{
    V sum = cells[0].sample(x, y, z);
    double amp = 1, norm = 1;
    for(int i = 1; i < count; i++)
    {
        x = add(mul(x, all(2.03)), all(17.1));
        y = add(mul(y, all(2.03)), all(3.7));
        z = z * 1.6 + 5.3;
        amp *= 0.5;
        norm += amp;
        sum = add(sum, mul(all(amp), cells[i].sample(x, y, z)));
    }
    return _mm256_div_pd(sum, all(norm));
}
}

// AVX2 is checked once, before dispatching rows. As in noiseField, use doubles
// all the way to stopColor and work in the original (possibly clipped) space.
__declspec(noinline) void MOD_GRADIENT::noiseRow(int tx, int ty, int i, int count, const BYTE* coverage, DWORD* out)
{
    using namespace noise_row;
    const MOD_NOISE& n = noise[i];
    const double stretch = fabs(n.stretch) > 0.01 ? n.stretch / 100.0 : 0.0001;
    const double z = n.z + n.seed * 3.271;
    const V sc = all(n.scale);
    Cell cells[4 + 6] = {}; // two octaves for each warp, one to six for the fill
    double u, v;
    basecoords(tx + xoffset, ty, n.screen, u, v);
    int r = 0;
    for(; r + 4 <= count; r += 4)
    {
        const BYTE* a = coverage + 2*r;
        if(!(a[0] | a[2] | a[4] | a[6])) continue;
        const V dx = add(all(u + r), _mm256_setr_pd(0, 1, 2, 3));
        const V px = sub(_mm256_div_pd(add(mul(dx, all(n.cosa)), all(v*n.sina)), all(stretch)), all(n.offset));
        const V py = sub(all(v*n.cosa), mul(dx, all(n.sina)));
        V x = add(_mm256_div_pd(px, sc), all(n.seed * 17.137));
        V y = add(_mm256_div_pd(py, sc), all(n.seed * 7.913));
        if(n.warp != 0)
        {
            const V qx = field(cells, add(x, all(1.7)), add(y, all(9.2)), z, 2);
            const V qy = field(cells+2, add(x, all(8.3)), add(y, all(2.8)), z + 1.9, 2);
            x = add(x, mul(all(n.warp), qx));
            y = add(y, mul(all(n.warp), qy));
        }
        const V f = field(cells+4, x, y, z, n.octaves);
        const V pos = _mm256_andnot_pd(_mm256_castsi256_pd(_mm256_set1_epi64x(1ULL << 63)), f);
        const V t = n.type == 1 ? sub(all(1), mul(pos, all(2.4))) : add(mul(f, all(0.9)), all(0.5));
        double values[4];
        _mm256_storeu_pd(values, add(mul(sub(t, all(0.5)), all(n.contrast)), all(0.5)));
        for(int j = 0; j < 4; j++)
        {
            const DWORD c = stopColor(n, values[j]);
            const DWORD al = div_255_fast(div_255_fast((c >> 24) * (0xff - (alphas[i] & 0xff))) * (0xff - fadalpha));
            out[r+j] = al << 24 | (c & 0x00ffffff);
        }
    }
    for(; r < count; r++)
        if(coverage[2*r]) out[r] = getmixcolor(tx + r, ty, i);
}


// Use the same truncation as getmixcolor. The scalar file permits MSVC
// to reassociate products. When a result approaches an integer, delegate
// that pixel to it. All weights are in [0,1] and all channels in [0,255].
__declspec(noinline) void MOD_GRADIENT::gradientRow(int tx, int ty, int i, int count, const BYTE* coverage, DWORD* out)
{
    using namespace noise_row;
    struct Channel { V a,b,c,d; int shift; } channels[4];
    const V y = all((double)ty/height), iy = sub(all(1),y);
    int used = 0;
    for(int j=0; j<4; ++j)
    {
        const auto corner = [&](int k) { return j==3 ? alpha[i][k] : ((color[i][k] >> (8*j)) & 255); };
        const DWORD a=corner(0), b=corner(1), c=corner(2), d=corner(3);
        if(a|b|c|d) channels[used++] = {all(a),all(b),all(c),all(d),j};
    }
    const __m128i low = _mm_set1_epi32(255);
    const __m128i fade = _mm_set1_epi32(255-fadalpha);
    const int begin = tx+xoffset;
    int r = 0;
    for(; r+4<=count; r+=4)
    {
        const BYTE* s = coverage+2*r;
        if(!(s[0]|s[2]|s[4]|s[6])) continue;
        const V x = _mm256_div_pd(add(all(begin+r),_mm256_setr_pd(0,1,2,3)),all(width)), ix = sub(all(1),x);
        const V tl=mul(ix,y), tr=mul(x,y), bl=mul(ix,iy), br=mul(x,iy);
        __m128i value[4] = {};
        V boundary = _mm256_setzero_pd();
        for(int j=0; j<used; ++j)
        {
            const Channel& q = channels[j];
            const V sum = add(add(mul(q.a,tl),mul(q.b,tr)),add(mul(q.c,bl),mul(q.d,br)));
            const V rounded = _mm256_round_pd(sum,_MM_FROUND_TO_NEAREST_INT|_MM_FROUND_NO_EXC);
            const V error = _mm256_andnot_pd(all(-0.),sub(sum,rounded));
            boundary = _mm256_or_pd(boundary,_mm256_cmp_pd(error,all(1e-8),_CMP_LT_OQ));
            value[q.shift] = _mm_and_si128(_mm256_cvttpd_epi32(sum),low);
        }
        const __m128i a = _mm_mullo_epi32(_mm_sub_epi32(low,value[3]),fade);
        const __m128i ag = _mm_or_si128(_mm_slli_epi32(_mm_and_si128(a,_mm_set1_epi32(0xff00)),16),
                                       _mm_slli_epi32(value[1],8));
        const __m128i rb = _mm_or_si128(value[0],_mm_slli_epi32(value[2],16));
        _mm_storeu_si128((__m128i*)(out+r),_mm_or_si128(ag,rb));
        const int fix = _mm256_movemask_pd(boundary);
        if(fix)
            for(int j=0; j<4; ++j)
                if((fix & (1<<j)) && s[2*j]) out[r+j] = getmixcolor(tx+r+j,ty,i);
    }
    for(; r<count; ++r)
        if(coverage[2*r]) out[r] = getmixcolor(tx+r,ty,i);
}
#endif
