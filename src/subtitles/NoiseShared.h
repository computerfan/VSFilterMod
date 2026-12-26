#pragma once

// The scalar and packed implementations use the same lattice and quantization.
// Ken Perlin's reference permutation, twice: the noise is a fixed function of its inputs (no runtime randomness)
static const unsigned char s_perm[512] = {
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

// colour stops, evenly spaced over 0..1 (clamped); 0xAARRGGBB with AA = opacity
static DWORD stopColor(const MOD_NOISE& n, double t)
{
    if(n.nstops <= 1) return n.nstops ? n.stops[0] : 0xFFFFFFFF;
    if(t < 0) t = 0; else if(t > 1) t = 1;
    const double k = t * (n.nstops - 1);
    int k0 = (int)k; if(k0 > n.nstops - 2) k0 = n.nstops - 2;
    const DWORD w = (DWORD)((k - k0) * 256), iw = 256 - w;
    const DWORD a = n.stops[k0], b = n.stops[k0 + 1];
    const DWORD rb = (((a & 0x00FF00FF) * iw + (b & 0x00FF00FF) * w) >> 8) & 0x00FF00FF;
    const DWORD ag = ((((a >> 8) & 0x00FF00FF) * iw + ((b >> 8) & 0x00FF00FF) * w) >> 8) & 0x00FF00FF;
    return rb | ag << 8;
}
