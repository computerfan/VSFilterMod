// Rows of noise and of gradients with AVX2 (from qwe7989199's fork, 622b6611).
//
// AVX is switched on for this file alone, and nobody calls it without having asked the processor and Windows. It holds
// plain arithmetic: see NoiseShared.h for why no header of the filter may be included.
#ifdef VMOD_SIMDE
#include "../libass-vmod/platform/Simd.h"
#else
#include <immintrin.h>
#endif
#include <string.h>
#include "NoiseShared.h"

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
    // Each octave keeps the same z plane across the whole span.
    int key, plane;
    double ordinate, z, w;
    void start(double height)
    {
        key = -1;
        ordinate = height;
        const double f = floor(height);
        plane = (int)f & 255;
        z = height - f;
        w = nfade(z);
    }
    struct Edge
    {
        unsigned char a, b;
        void set(int h, int dx, int dy, int dz)
        {
            h &= 15;
            a = (unsigned char)((h < 8 ? dx : dy) + (h & 1));
            b = (unsigned char)((h < 4 ? dy : h == 12 || h == 14 ? dx : dz) + ((h >> 1) & 1));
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

    V sample(V xx, V yy)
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
            for(int i = 0; i < 4; i++) out[i] = pnoise3(X[i], Y[i], ordinate);
            return _mm256_loadu_pd(out);
        }
        if(k != key) prepare(k, plane);
        const V x = sub(xx, fx), y = sub(yy, fy);
        const V u = fade(x), v = fade(y);
        const V d[12] = {x, sub(all(0), x), sub(x, all(1)), sub(all(1), x),
                          y, sub(all(0), y), sub(y, all(1)), sub(all(1), y),
                          all(z), all(-z), all(z - 1), all(1 - z)};
        return lerp(lerp(lerp(edge[0].dot(d), edge[1].dot(d), u), lerp(edge[2].dot(d), edge[3].dot(d), u), v),
                    lerp(lerp(edge[4].dot(d), edge[5].dot(d), u), lerp(edge[6].dot(d), edge[7].dot(d), u), v), all(w));
    }
};

static void start(Cell* cells, double z, int count)
{
    cells[0].start(z);
    for(int i = 1; i < count; ++i)
    {
        z = z * 1.6 + 5.3;
        cells[i].start(z);
    }
}

static V field(Cell* cells, V x, V y, int count)
{
    V sum = cells[0].sample(x, y);
    double amp = 1, norm = 1;
    for(int i = 1; i < count; i++)
    {
        x = add(mul(x, all(2.03)), all(17.1));
        y = add(mul(y, all(2.03)), all(3.7));
        amp *= 0.5;
        norm += amp;
        sum = add(sum, mul(all(amp), cells[i].sample(x, y)));
    }
    return _mm256_div_pd(sum, all(norm));
}
}

void vsfm::NoiseLevels(const NoiseSpan& n, int count, const unsigned char* coverage, double* t)
{
    using namespace noise_row;
    const double stretch = fabs(n.stretch) > 0.01 ? n.stretch / 100.0 : 0.0001;
    const double z = n.z + n.seed * 3.271;
    const V sc = all(n.scale);
    Cell cells[4 + 6]; // two octaves for each warp, one to six for the fill
    if(n.warp != 0)
    {
        start(cells, z, 2);
        start(cells+2, z + 1.9, 2);
    }
    start(cells+4, z, n.octaves);
    for(int r = 0; r + 4 <= count; r += 4)
    {
        const unsigned char* a = coverage + 2*r;
        if(!(a[0] | a[2] | a[4] | a[6])) continue;
        const V dx = add(all(n.u + r), _mm256_setr_pd(0, 1, 2, 3));
        const V px = sub(_mm256_div_pd(add(mul(dx, all(n.cosa)), all(n.v*n.sina)), all(stretch)), all(n.offset));
        const V py = sub(all(n.v*n.cosa), mul(dx, all(n.sina)));
        V x = add(_mm256_div_pd(px, sc), all(n.seed * 17.137));
        V y = add(_mm256_div_pd(py, sc), all(n.seed * 7.913));
        if(n.warp != 0)
        {
            const V qx = field(cells, add(x, all(1.7)), add(y, all(9.2)), 2);
            const V qy = field(cells+2, add(x, all(8.3)), add(y, all(2.8)), 2);
            x = add(x, mul(all(n.warp), qx));
            y = add(y, mul(all(n.warp), qy));
        }
        const V f = field(cells+4, x, y, n.octaves);
        const V pos = _mm256_andnot_pd(all(-0.), f);
        const V level = n.type == 1 ? sub(all(1), mul(pos, all(2.4))) : add(mul(f, all(0.9)), all(0.5));
        _mm256_storeu_pd(t + r, add(mul(sub(level, all(0.5)), all(n.contrast)), all(0.5)));
    }
}

// Truncates as MOD_GRADIENT::getmixcolor does. The place of a pixel may come out a little otherwise there, so a result that
// comes close to an integer is left to it; a channel that is the same in all corners is what it is. All weights are in [0,1]
// and all channels in [0,255].
void vsfm::GradientColours(const GradientSpan& g, int count, const unsigned char* coverage, unsigned* out, unsigned char* redo)
{
    using namespace noise_row;
    struct Channel { V bottom,top,alongBottom,alongTop; int shift; } channels[4]; // the left corners, and the way from each to the right one
    const V y = all(g.y);
    int used = 0;
    __m128i still[4];
    for(int j=0; j<4; ++j)
    {
        const unsigned* c = g.corner[j];
        still[j] = _mm_set1_epi32(c[0]);
        if(c[0]!=c[1] || c[0]!=c[2] || c[0]!=c[3])
            channels[used++] = {all(c[2]),all(c[0]),all((double)c[3]-c[2]),all((double)c[1]-c[0]),j};
    }
    const __m128i low = _mm_set1_epi32(255);
    const __m128i fade = _mm_set1_epi32(255-g.fade), half = _mm_set1_epi32(128);
    for(int r=0; r+4<=count; r+=4)
    {
        redo[r/4] = 0;
        const unsigned char* s = coverage+2*r;
        if(!(s[0]|s[2]|s[4]|s[6])) continue;
        const V x = _mm256_div_pd(add(all(g.begin+r),_mm256_setr_pd(0,1,2,3)),all(g.width));
        __m128i value[4] = {still[0],still[1],still[2],still[3]};
        V boundary = _mm256_setzero_pd();
        for(int j=0; j<used; ++j)
        {
            const Channel& q = channels[j];
            const V bottom = add(q.bottom,mul(q.alongBottom,x)), top = add(q.top,mul(q.alongTop,x));
            const V sum = add(bottom,mul(sub(top,bottom),y));
            const V rounded = _mm256_round_pd(sum,_MM_FROUND_TO_NEAREST_INT|_MM_FROUND_NO_EXC);
            const V error = _mm256_andnot_pd(all(-0.),sub(sum,rounded));
            boundary = _mm256_or_pd(boundary,_mm256_cmp_pd(error,all(1e-8),_CMP_LT_OQ));
            value[q.shift] = _mm_and_si128(_mm256_cvttpd_epi32(sum),low);
        }
        // Of255
        const __m128i a = _mm_add_epi32(_mm_mullo_epi32(_mm_sub_epi32(low,value[3]),fade),half);
        const __m128i ag = _mm_or_si128(_mm_slli_epi32(_mm_srli_epi32(_mm_add_epi32(a,_mm_srli_epi32(a,8)),8),24),
                                       _mm_slli_epi32(value[1],8));
        const __m128i rb = _mm_or_si128(value[0],_mm_slli_epi32(value[2],16));
        _mm_storeu_si128((__m128i*)(out+r),_mm_or_si128(ag,rb));
        redo[r/4] = (unsigned char)_mm256_movemask_pd(boundary);
    }
}
