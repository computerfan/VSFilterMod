#pragma once

// The noise for one pixel (STS.cpp) and for rows of them (NoiseRow.cpp). No other header of the filter belongs in here:
// NoiseRow.cpp is compiled for AVX, and the linker keeps one copy of an inline function for the whole program. A copy
// that comes from there would stop the filter on a computer without AVX.
#include <math.h>

namespace vsfm {
// a row of a noise field, from the place u, v of its first pixel
struct NoiseSpan
{
    double u, v, cosa, sina, stretch, offset, scale, seed, z, warp, contrast;
    int octaves, type;
};
// both take whole groups of four pixels and pass over a group without coverage (two bytes a pixel). AVX2 has to be there
// Levels before the colour stops. When clamping to [0,1] immediately,
// a saturated stripe needs only to stay on the same side of the ramp.
void NoiseLevels(const NoiseSpan& n, int count, const unsigned char* coverage, double* t, bool clampStops = false);

#if defined(_M_X64) && !defined(VMOD_SIMDE)
// 2..8 packed ARGB stops, four levels per group as in NoiseLevels.
void NoiseColours(const double* levels, int count, const unsigned char* coverage, const void* stops,
                  int last, int opacity, int fade, void* colours);
#endif

struct GradientSpan
{
    double y;           // 0 at the bottom, 1 at the top
    int begin, width;   // of the first pixel in the gradient, and the gradient's own
    unsigned corner[4][4]; // blue, green, red, transparency
    int fade;
};
// a set bit k in redo[j]: pixel 4j + k lies so close to a whole number that the formula for one pixel has to round it
void GradientColours(const GradientSpan& g, int count, const unsigned char* coverage, unsigned* out, unsigned char* redo);
}

// The scalar and packed implementations use the same lattice and quantization.
// Ken Perlin's reference permutation, twice: the noise is a fixed function of its inputs (no runtime randomness)
static constexpr unsigned char s_perm[512] = {
    151,160,137,91,90,15,131,13,201,95,96,53,194,233,7,225,140,36,103,30,69,142,8,99,37,240,21,10,23,190,6,148,
    247,120,234,75,0,26,197,62,94,252,219,203,117,35,11,32,57,177,33,88,237,149,56,87,174,20,125,136,171,168,68,175,
    74,165,71,134,139,48,27,166,77,146,158,231,83,111,229,122,60,211,133,230,220,105,92,41,55,46,245,40,244,102,143,54,
    65,25,63,161,1,216,80,73,209,76,132,187,208,89,18,169,200,196,135,130,116,188,159,86,164,100,109,198,173,186,3,64,
    52,217,226,250,124,123,5,202,38,147,118,126,255,82,85,212,207,206,59,227,47,16,58,17,182,189,28,42,223,183,170,213,
    119,248,152,2,44,154,163,70,221,153,101,155,167,43,172,9,129,22,39,253,19,98,108,110,79,113,224,232,178,185,112,104,
    218,246,97,228,251,34,242,193,238,210,144,12,191,179,162,241,81,51,145,235,249,14,239,107,49,192,214,31,181,199,106,157,
    184,84,204,176,115,121,50,45,127,4,150,254,138,236,205,93,222,114,67,29,24,72,243,141,128,195,78,66,215,61,156,180,
    151,160,137,91,90,15,131,13,201,95,96,53,194,233,7,225,140,36,103,30,69,142,8,99,37,240,21,10,23,190,6,148,
    247,120,234,75,0,26,197,62,94,252,219,203,117,35,11,32,57,177,33,88,237,149,56,87,174,20,125,136,171,168,68,175,
    74,165,71,134,139,48,27,166,77,146,158,231,83,111,229,122,60,211,133,230,220,105,92,41,55,46,245,40,244,102,143,54,
    65,25,63,161,1,216,80,73,209,76,132,187,208,89,18,169,200,196,135,130,116,188,159,86,164,100,109,198,173,186,3,64,
    52,217,226,250,124,123,5,202,38,147,118,126,255,82,85,212,207,206,59,227,47,16,58,17,182,189,28,42,223,183,170,213,
    119,248,152,2,44,154,163,70,221,153,101,155,167,43,172,9,129,22,39,253,19,98,108,110,79,113,224,232,178,185,112,104,
    218,246,97,228,251,34,242,193,238,210,144,12,191,179,162,241,81,51,145,235,249,14,239,107,49,192,214,31,181,199,106,157,
    184,84,204,176,115,121,50,45,127,4,150,254,138,236,205,93,222,114,67,29,24,72,243,141,128,195,78,66,215,61,156,180
};

static inline double nfade(double t) { return t * t * t * (t * (t * 6 - 15) + 10); }
static inline double nlerp(double a, double b, double t) { return a + (b - a) * t; }
static inline double ngrad(int h, double x, double y, double z)
{
    h &= 15;
    const double u = h < 8 ? x : y;
    const double v = h < 4 ? y : (h == 12 || h == 14 ? x : z);
    return ((h & 1) ? -u : u) + ((h & 2) ? -v : v);
}

static double pnoise3(double x, double y, double z)
{
    const double fx = floor(x), fy = floor(y), fz = floor(z);
    const int X = (int)fx & 255, Y = (int)fy & 255, Z = (int)fz & 255;
    x -= fx; y -= fy; z -= fz;
    const double u = nfade(x), v = nfade(y), w = nfade(z);
    const int A = s_perm[X] + Y, AA = s_perm[A] + Z, AB = s_perm[A + 1] + Z;
    const int B = s_perm[X + 1] + Y, BA = s_perm[B] + Z, BB = s_perm[B + 1] + Z;
    return nlerp(nlerp(nlerp(ngrad(s_perm[AA], x, y, z), ngrad(s_perm[BA], x - 1, y, z), u),
                       nlerp(ngrad(s_perm[AB], x, y - 1, z), ngrad(s_perm[BB], x - 1, y - 1, z), u), v),
                 nlerp(nlerp(ngrad(s_perm[AA + 1], x, y, z - 1), ngrad(s_perm[BA + 1], x - 1, y, z - 1), u),
                       nlerp(ngrad(s_perm[AB + 1], x, y - 1, z - 1), ngrad(s_perm[BB + 1], x - 1, y - 1, z - 1), u), v), w);
}
