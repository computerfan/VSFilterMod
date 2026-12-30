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
#include <stdint.h>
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

#if defined(_M_X64) && !defined(VMOD_SIMDE)
// Four neighbouring pixels need not share a cell at the finer octaves.
// Store both Z gradients in one byte. The upper two bits of each
// nibble select (x,y), (x,z) or (y,z), the lower two are their signs.
struct Gradients
{
    unsigned char pair[512];
    static constexpr int code(int k)
    {
        const int h = s_perm[k & 255] & 15;
        if(h == 12 || h == 14) return (h-12)/2; // y+x and y-x
        return h >= 8 ? h | 4 : h;
    }
    constexpr Gradients() : pair{}
    {
        for(int i=0; i<512; ++i) pair[i] = (unsigned char)(code(i) | (code(i+1)<<4));
    }
    __forceinline unsigned corners(int key, int z) const
    {
        const int x=key&255, y=key>>8;
        const int a=s_perm[x]+y, b=s_perm[x+1]+y;
        return unsigned(pair[s_perm[a]+z]) | unsigned(pair[s_perm[b]+z])<<8 |
               unsigned(pair[s_perm[a+1]+z])<<16 | unsigned(pair[s_perm[b+1]+z])<<24;
    }
};
static constexpr Gradients gradients;

template<int shift>
static __forceinline V corner(__m256i bits, V x, V y, V z)
{
    const V sign = _mm256_castsi256_pd(_mm256_set1_epi64x(INT64_MIN));
    const V u = _mm256_blendv_pd(x,y,_mm256_castsi256_pd(_mm256_slli_epi64(bits,60-shift)));
    const V v = _mm256_blendv_pd(y,z,_mm256_castsi256_pd(_mm256_slli_epi64(bits,61-shift)));
    return add(_mm256_xor_pd(u,_mm256_and_pd(sign,_mm256_castsi256_pd(_mm256_slli_epi64(bits,63-shift)))),
               _mm256_xor_pd(v,_mm256_and_pd(sign,_mm256_castsi256_pd(_mm256_slli_epi64(bits,62-shift)))));
}
#endif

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
#if defined(_M_X64) && !defined(VMOD_SIMDE)
            int keys[4];
            _mm_storeu_si128((__m128i*)keys, xy);
            const auto bits = _mm256_setr_epi64x(gradients.corners(keys[0],plane),gradients.corners(keys[1],plane),
                                                gradients.corners(keys[2],plane),gradients.corners(keys[3],plane));
            const V x=sub(xx,fx), y=sub(yy,fy), z0=all(z);
            const V x1=sub(x,all(1)), y1=sub(y,all(1)), z1=all(z-1);
            const V u=fade(x), v=fade(y);
            return lerp(lerp(lerp(corner<0>(bits,x,y,z0),corner<8>(bits,x1,y,z0),u),
                             lerp(corner<16>(bits,x,y1,z0),corner<24>(bits,x1,y1,z0),u),v),
                        lerp(lerp(corner<4>(bits,x,y,z1),corner<12>(bits,x1,y,z1),u),
                             lerp(corner<20>(bits,x,y1,z1),corner<28>(bits,x1,y1,z1),u),v),all(w));
#else
            double X[4], Y[4], out[4];
            _mm256_storeu_pd(X, xx);
            _mm256_storeu_pd(Y, yy);
            for(int i = 0; i < 4; i++) out[i] = pnoise3(X[i], Y[i], ordinate);
            return _mm256_loadu_pd(out);
#endif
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

// Stripe coordinates move along the turned X axis. Warp is one
// two-octave field at its own depth, not a pair of offsets.
static void stripes(const vsfm::NoiseSpan& n, int count, const unsigned char* coverage, double* out, double stretch, bool clampStops)
{
    Cell cells[2];
    if(n.warp!=0) start(cells,n.z*0.5,2);
    // Each gradient sums two signed unit offsets. Interpolation and
    // normalized octave weights keep the magnitude below 2 plus roundoff.
    // Even a bound of 4 times 0.35 leaves margin here, including contrast.
    const double bound = clampStops && n.contrast!=0 ?
        2*fabs(n.warp)+1+1/fabs(n.contrast) : HUGE_VAL;
    for(int r=0; r+4<=count; r+=4)
    {
        const unsigned char* a=coverage+2*r;
        if(!(a[0]|a[2]|a[4]|a[6])) continue;
        const V dx=add(all(n.u+r),_mm256_setr_pd(0,1,2,3));
        const V px=sub(_mm256_div_pd(add(mul(dx,all(n.cosa)),all(n.v*n.sina)),all(stretch)),all(n.offset));
        V pos=sub(_mm256_div_pd(px,all(n.scale)),all(n.z));
        const V distance = _mm256_andnot_pd(all(-0.),pos);
        if(n.warp!=0 && _mm256_movemask_pd(_mm256_cmp_pd(distance,all(bound),_CMP_GT_OQ))!=15)
        {
            const V py=sub(all(n.v*n.cosa),mul(dx,all(n.sina)));
            const V sc=all(n.scale*3);
            const V x=add(_mm256_div_pd(px,sc),all(n.seed*1.37));
            const V y=add(_mm256_div_pd(py,sc),all(n.seed*0.71));
            pos=add(pos,mul(all(n.warp*0.35),field(cells,x,y,2)));
        }
        const V level=add(pos,all(0.5));
        _mm256_storeu_pd(out+r,add(mul(sub(level,all(0.5)),all(n.contrast)),all(0.5)));
    }
}
}

void vsfm::NoiseLevels(const NoiseSpan& n, int count, const unsigned char* coverage, double* t, bool clampStops)
{
    using namespace noise_row;
    const double stretch = fabs(n.stretch) > 0.01 ? n.stretch / 100.0 : 0.0001;
    if(n.type == 2) return stripes(n,count,coverage,t,stretch,clampStops);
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

#if defined(_M_X64) && !defined(VMOD_SIMDE)
void vsfm::NoiseColours(const double* levels, int count, const unsigned char* coverage, const void* stops,
                        int last, int opacity, int fade, void* colours)
{
    using namespace noise_row;
    const __m256i palette = _mm256_loadu_si256(static_cast<const __m256i*>(stops));
    const __m128i one = _mm_set1_epi32(1);
    const __m128i end = _mm_set1_epi32(last-1);
    const __m128i mask = _mm_set1_epi32(0x00ff00ff);
    const __m128i maskRGB = _mm_set1_epi32(0x00ffffff);
    // floor(v/255) on [0,65025]. Keep the two truncations separate.
    const auto attenuate = [](__m128i v, int opacity)
    {
        v = _mm_mullo_epi16(v,_mm_set1_epi32(opacity));
        return _mm_srli_epi16(_mm_mulhi_epu16(v,_mm_set1_epi16(short(0x8081))),7);
    };
    for(int r=0;r<count;r+=4)
    {
        const auto* p = coverage+2*r;
        if(!(p[0]|p[2]|p[4]|p[6])) continue;
        const V t = _mm256_max_pd(all(0),_mm256_min_pd(all(1),_mm256_loadu_pd(levels+r)));
        const V k = mul(t,all(last));
        const __m128i i = _mm_min_epi32(_mm256_cvttpd_epi32(k),end);
        const __m128i w = _mm256_cvttpd_epi32(mul(sub(k,_mm256_cvtepi32_pd(i)),all(256)));
        const __m128i weights = _mm_or_si128(w,_mm_slli_epi32(w,16));
        const __m256i indices = _mm256_set_m128i(_mm_add_epi32(i,one),i);
        const __m256i pair = _mm256_permutevar8x32_epi32(palette,indices);
        const __m128i a = _mm256_castsi256_si128(pair), b = _mm256_extracti128_si256(pair,1);
        // Interpolate two independent lanes per word. Even when b<a
        // the final unsigned numerator fits in 16 bits (255*256).
        const auto blend = [&](__m128i a,__m128i b)
        {
            a = _mm_and_si128(a,mask);
            b = _mm_and_si128(b,mask);
            return _mm_srli_epi16(_mm_add_epi16(_mm_slli_epi16(a,8),
                _mm_mullo_epi16(_mm_sub_epi16(b,a),weights)),8);
        };
        const __m128i rb = blend(a,b);
        const __m128i ag = blend(_mm_srli_epi16(a,8),_mm_srli_epi16(b,8));
        const __m128i alpha = attenuate(attenuate(_mm_srli_epi32(ag,16),opacity),fade);
        const __m128i rgb = _mm_or_si128(rb,_mm_and_si128(maskRGB,_mm_slli_epi16(ag,8)));
        _mm_storeu_si128(static_cast<__m128i*>(colours)+r/4,_mm_or_si128(rgb,_mm_slli_epi32(alpha,24)));
    }
}
#endif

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
