#include "stdafx.h"
#include <math.h>
#include <float.h>
#include "Rasterizer.h"
#include "MatteDepth.h"

#ifdef _VSMOD
static const double kOnPicture = -1e9;  // the depth of what lies on the picture
static const double kSamePlane = 0.25;  // cards this near to each other are on the same plane, pixels

static double Dot(const double p[3], const double q[3]) { return p[0] * q[0] + p[1] * q[1] + p[2] * q[2]; }

CardPlane::CardPlane(const Lit3D& l) : flat(false), lens(l.lens), cx(l.cx), cy(l.cy), zoom(l.zoom), ortho(l.ortho),
                                       k1(l.k1), k2(l.k2), r0(l.r0)
{
    straight = (lens == 0 || lens == 4) && k1 == 0 && k2 == 0;
    double to[3], ball[3];
    for(int i = 0; i < 3; i++)
    {
        eye[i] = l.c[i];
        right[i] = l.r[i];
        down[i] = l.d[i];
        ahead[i] = l.f[i];
        at[i] = l.p0[i];
        n[i] = l.n[i];
        across[i] = l.ux[i];
        along[i] = l.uy[i];
        to[i] = at[i] - eye[i];
        ball[i] = l.sc[i] - eye[i];
    }
    origin[0] = l.flat[0];
    origin[1] = l.flat[1];
    // On a plane seen from its edge the depth runs away within a pixel. It stays about as far as the card reaches (what is
    // drawn beside the card, as its shadow, is on the same plane)
    middle = lens == 0 || lens == 4 ? Dot(ball, ahead) : sqrt(Dot(ball, ball));
    nearest = middle - 4 * l.sr;
    farthest = middle + 4 * l.sr;
    k = Dot(to, n);
    a = b = c = 0;
    if(!straight) return;
    const double f = Dot(ahead, n);
    a = Dot(right, n) / (lens == 4 ? ortho : zoom);
    b = Dot(down, n) / (lens == 4 ? ortho : zoom);
    c = (lens == 4 ? k : f) - (lens == 4 ? -1 : 1) * (cx * a + cy * b);
    if(lens != 4) return; // k / (a u + b v + c)
    // along a parallel view: a u + b v + c
    if(fabs(f) < 1e-9) a = b = 0, c = middle;
    else a /= -f, b /= -f, c /= f;
}

bool CardPlane::Same(const CardPlane& q) const
{
    if(flat || q.flat) return flat == q.flat;
    if(lens != q.lens || cx != q.cx || cy != q.cy || zoom != q.zoom || ortho != q.ortho || k1 != q.k1 || k2 != q.k2) return false;
    double off = 0;
    for(int i = 0; i < 3; i++)
    {
        if(eye[i] != q.eye[i] || ahead[i] != q.ahead[i] || right[i] != q.right[i] || n[i] != q.n[i]) return false;
        off += (at[i] - q.at[i]) * n[i];
    }
    return fabs(off) < 0.001;
}

// The ray through (u, v) as the lens bends it, and how far along it the plane is met. False: it is not
bool CardPlane::Ray(double u, double v, double from[3], double way[3], double& far_) const
{
    u -= cx;
    v -= cy;
    if(k1 != 0 || k2 != 0)
    {
        // what the lens's distortion has moved from s to r = s (1 + k1 s^2 + k2 s^4), by Newton's steps
        const double r = sqrt(u * u + v * v) / r0;
        double s = r;
        for(int i = 0; i < 12 && r > 0; i++)
        {
            const double q = s * s, slope = 1 + 3 * k1 * q + 5 * k2 * q * q;
            if(!(slope > 0.05)) break;
            const double step = (s * (1 + k1 * q + k2 * q * q) - r) / slope;
            s -= step;
            if(fabs(step) < 1e-9) break;
        }
        if(r > 0) u *= s / r, v *= s / r;
    }
    if(lens == 4)
        for(int i = 0; i < 3; i++)
        {
            from[i] = eye[i] + (right[i] * u + down[i] * v) / ortho;
            way[i] = ahead[i];
        }
    else
    {
        u /= zoom;
        v /= zoom;
        double ff = 1, ss = 1;
        if(lens >= 1 && lens <= 3)
        {
            const double rho = sqrt(u * u + v * v);
            const double th = lens == 1 ? rho : lens == 2 ? 2 * asin(min(1.0, rho / 2)) : 2 * atan(rho / 2);
            ff = cos(th);
            ss = rho > 1e-12 ? sin(th) / rho : 1;
        }
        for(int i = 0; i < 3; i++)
        {
            from[i] = eye[i];
            way[i] = ahead[i] * ff + (right[i] * u + down[i] * v) * ss;
        }
    }
    const double w = Dot(way, n), to[3] = { at[0] - from[0], at[1] - from[1], at[2] - from[2] };
    far_ = fabs(w) < 1e-12 ? 0 : Dot(to, n) / w;
    return fabs(w) >= 1e-12 && (lens == 4 || far_ > 0);
}

double CardPlane::Depth(double u, double v) const
{
    if(flat) return kOnPicture;
    double z;
    if(straight)
    {
        z = a * u + b * v + c;
        if(lens == 0) z = fabs(z) < 1e-12 ? middle : k / z;
    }
    else
    {
        double from[3], way[3];
        if(!Ray(u, v, from, way, z) && z == 0) z = middle;
    }
    if(lens != 4 && !(z > 0)) return farthest; // beyond the plane's horizon
    return z < nearest ? nearest : z > farthest ? farthest : z;
}

bool CardPlane::Place(double u, double v, double& x, double& y) const
{
    double from[3], way[3], t;
    if(flat || !Ray(u, v, from, way, t)) return false;
    double p[3];
    for(int i = 0; i < 3; i++) p[i] = from[i] + t * way[i] - at[i];
    // (with \ortho the card's right and down are not at a right angle, nor whole)
    const double aa = Dot(across, across), bb = Dot(along, along), ab = Dot(across, along), den = aa * bb - ab * ab;
    if(!(den > 1e-9)) return false;
    const double pa = Dot(p, across), pb = Dot(p, along);
    x = origin[0] + (pa * bb - pb * ab) / den;
    y = origin[1] + (pb * aa - pa * ab) / den;
    return fabs(x) < 1e8 && fabs(y) < 1e8;
}

void MatteDepth::Begin(int width, int height)
{
    if(w != width || h != height)
    {
        const Spot none = { 0, 0, 0xFF000000 };
        std::vector<Spot>().swap(spots);
        spots.assign((size_t)width * height, none);
        w = width;
        h = height;
    }
    planes.assign(2, CardPlane()); // (the first is no plane, the second the picture)
}

void MatteDepth::Clear(const RECT& r)
{
    const Spot none = { 0, 0, 0xFF000000 };
    for(int y = r.top; y < r.bottom; y++)
        for(Spot* s = &spots[(size_t)y * w] + r.left, *end = &spots[(size_t)y * w] + r.right; s < end; s++) *s = none;
}

int MatteDepth::Add(const CardPlane& plane)
{
    if(plane.Flat()) return 1;
    for(size_t i = planes.size(); i > 2 && i + 8 > planes.size(); i--)
        if(planes[i - 1].Same(plane)) return (int)i - 1;
    if(planes.size() < 65536) planes.push_back(plane);
    return (int)planes.size() - 1;
}

// a pixel of a layer with a of it covered by the colour c
static DWORD Over(DWORD d, float a, const float* c)
{
    DWORD out = (DWORD)((d >> 24) * (1 - a) + 0.5f) << 24;
    for(int i = 0; i < 3; i++)
        out |= (DWORD)min(255.0f, ((d >> (8 * i)) & 0xff) * (1 - a) + c[i] * a + 0.5f) << (8 * i);
    return out;
}

void MatteDepth::Put(int x, int y, int id, float a, float whole, const float* c, DWORD now)
{
    Spot& s = spots[(size_t)w * y + x];
    if(!s.first)
    {
        if(now == 0xFF000000) return;
        s.first = (unsigned short)id;
        s.top = now;
        return;
    }
    if(id == s.first && !s.next)
    {
        s.top = now;
        return;
    }
    if(!(whole > 0)) return;
    a = min(a, 1.0f);
    const double z = Of(id, x, y), z1 = id == s.first ? z : Of(s.first, x, y);
    if(fabs(z - z1) < kSamePlane) s.top = s.next ? Over(s.top, a, c) : now;
    else if(z < z1)
    {
        s.next = s.first;
        s.first = (unsigned short)id;
        s.top = Over(0xFF000000, a, c);
    }
    else if(!s.next || z < Of(s.next, x, y)) s.next = (unsigned short)id;
}

DWORD MatteHold::Under(DWORD d, float a, const float c[3], float up) const
{
    // d is what lies over the line and, in what that leaves of the pixel, what lies behind: `behind`. The line covers a of the
    // second alone, so that the edges of the matte stay as they are
    const float room = 255 * left;
    DWORD out = 0;
    for(int i = 0; i < 3; i++)
    {
        const float was = (float)((d >> (8 * i)) & 0xff), behind = min(max(was - over[i], 0.0f), room);
        const float v = was + a * (left * c[i] - behind) + up;
        out |= (DWORD)(v < 0 ? 0 : v < 255 ? v : 255) << (8 * i);
    }
    // the transparency left, rounded the other way
    const float was = (float)(d >> 24), behind = min(max(255 - was - over[3], 0.0f), room);
    const float v = was - a * (room - behind) + 1 - up;
    return out | (DWORD)(v < 0 ? 0 : v < 255 ? v : 255) << 24;
}

DWORD MatteHold::Behind(DWORD d) const
{
    if(!(left > 0)) return 0xFF000000;
    d ^= 0xFF000000; // (now its coverage)
    DWORD out = 0;
    for(int i = 0; i < 4; i++)
        out |= (DWORD)min(255.0f, max(0.0f, (d >> (8 * i) & 0xff) - over[i]) / left + 0.5f) << (8 * i);
    return out ^ 0xFF000000;
}

DWORD MatteHold::Join(DWORD behind) const
{
    behind ^= 0xFF000000;
    DWORD out = 0;
    for(int i = 0; i < 4; i++)
        out |= (DWORD)min(255.0f, over[i] + (behind >> (8 * i) & 0xff) * left + 0.5f) << (8 * i);
    return out ^ 0xFF000000;
}

void MatteOnto::Part(DWORD d, float beside[4], float on[2][4]) const
{
    d ^= 0xFF000000; // (now its coverage)
    const float room = 255 * max(0.0f, 1 - share[0] - share[1]);
    for(int i = 0; i < 4; i++)
    {
        const float v = (float)(d >> (8 * i) & 0xff);
        beside[i] = min(max(v - all[i], 0.0f), room);
        const float in = v - beside[i];
        on[0][i] = share[1] > 0 ? min(first[i], in) : in;
        on[1][i] = in - on[0][i];
    }
}

DWORD MatteOnto::Whole(const float beside[4], const float on[2][4])
{
    DWORD out = 0;
    for(int i = 0; i < 4; i++) out |= (DWORD)min(255.0f, beside[i] + on[0][i] + on[1][i] + 0.5f) << (8 * i);
    return out ^ 0xFF000000;
}

DWORD MatteOnto::Card(const float on[4], int k) const
{
    DWORD out = 0;
    for(int i = 0; i < 4; i++) out |= (DWORD)min(255.0f, on[i] / share[k] + 0.5f) << (8 * i);
    return out ^ 0xFF000000;
}

void MatteOnto::Set(float on[4], int k, DWORD card) const
{
    card ^= 0xFF000000;
    for(int i = 0; i < 4; i++) on[i] = (card >> (8 * i) & 0xff) * share[k];
}

DWORD MatteOnto::Laid(DWORD d, float a, const float c[3], float up) const
{
    float beside[4], on[2][4];
    Part(d, beside, on);
    DWORD out = 0;
    for(int i = 0; i < 4; i++)
    {
        const float to = i < 3 ? c[i] : 255.0f, was = (float)((i < 3 ? d : ~d) >> (8 * i) & 0xff);
        // (what is transparent is rounded the other way)
        const float v = was + a * (level[0] * (share[0] * to - on[0][i]) + level[1] * (share[1] * to - on[1][i])) + up;
        out |= (DWORD)(v < 0 ? 0 : v < 255 ? v : 255) << (8 * i);
    }
    return out ^ 0xFF000000;
}

// How far the line has come from `black` to `white` at a pixel, against the plane m: 0 gone, 1 whole. own: the line's own
// depth there and a pixel to the right and down. Where the two are nearer than what lies between two pixels, as in a hard
// cut, the edge is as wide as a pixel
static double Level(const MOD_GRADIENT& g, const CardPlane& m, const double own[3], double u, double v)
{
    double d[3];
    for(int i = 0; i < 3; i++)
    {
        const double z = m.Depth(u + (i == 1), v + (i == 2));
        d[i] = g.matteChan == MOD_GRADIENT::Distance ? z : g.matteChan == MOD_GRADIENT::Front ? z - own[i] : own[i] - z;
    }
    const double slope = sqrt((d[1] - d[0]) * (d[1] - d[0]) + (d[2] - d[0]) * (d[2] - d[0]));
    double mid = ((double)g.maskLo + g.maskHi) / 2;
    // on the same plane the line is in front
    if(g.maskLo == g.maskHi) mid += g.matteChan == MOD_GRADIENT::Front ? -kSamePlane : g.matteChan == MOD_GRADIENT::Behind ? kSamePlane : 0;
    const double span = max(fabs((double)g.maskHi - g.maskLo), max(slope, 1e-6));
    const double t = 0.5 + (g.maskHi >= g.maskLo ? d[0] - mid : mid - d[0]) / span;
    return t <= 0 ? 0 : t >= 1 ? 1 : pow(t, g.maskGamma > 0.01 ? 1.0 / g.maskGamma : 100.0);
}

// The levels against the two cards at a pixel, and what there is of each. False: nothing is there
static bool Levels(const MOD_GRADIENT& g, int x, int y, double level[2], DWORD& top, DWORD& all)
{
    if(!g.matteDepth || !g.matteBits || x < 0 || y < 0 || x >= g.matteW || y >= g.matteH) return false;
    const MatteDepth& deep = *g.matteDepth;
    const MatteDepth::Spot& s = deep.spots[(size_t)y * deep.w + x];
    if(!s.first) return false;
    all = g.matteBits[(size_t)y * g.matteW + x];
    top = s.top;
    const double u = x + 0.5, v = y + 0.5;
    double own[3] = { 0, 0, 0 };
    for(int i = 0; i < 3 && g.matteChan != MOD_GRADIENT::Distance; i++) own[i] = g.matteOwn ? g.matteOwn->Depth(u + (i == 1), v + (i == 2)) : kOnPicture;
    level[0] = Level(g, deep.planes[s.first], own, u, v);
    level[1] = s.next ? Level(g, deep.planes[s.next], own, u, v) : level[0];
    return true;
}

// how much of the pixel the first card covers, and the rest that is seen beside and through it
static void Shares(DWORD top, DWORD all, double share[2])
{
    share[0] = (255 - (top >> 24)) / 255.0;
    share[1] = max(0.0, (255 - (all >> 24)) / 255.0 - share[0]);
}

double MOD_GRADIENT::depthMatte(int x, int y) const
{
    double level[2], share[2];
    DWORD top, all;
    if(!Levels(*this, x, y, level, top, all)) return matteChan == Front ? 1 : 0;
    Shares(top, all, share);
    if(matteChan == Front) return max(0.0, 1 - (1 - level[0]) * share[0] - (1 - level[1]) * share[1]);
    return min(1.0, level[0] * share[0] + level[1] * share[1]);
}

void MOD_GRADIENT::matteHold(int x, int y, MatteHold& hold) const
{
    double level[2];
    DWORD top, all;
    hold.left = 1;
    for(int i = 0; i < 4; i++) hold.over[i] = 0;
    if(!Levels(*this, x, y, level, top, all)) return;
    const float first = (float)(1 - level[0]), rest = (float)(1 - level[1]);
    if(!(first > 0 || rest > 0)) return;
    top ^= 0xFF000000; // (now its coverage)
    all ^= 0xFF000000;
    for(int i = 0; i < 4; i++)
    {
        const float t = (float)((top >> (8 * i)) & 0xff), a = (float)((all >> (8 * i)) & 0xff);
        hold.over[i] = first * t + rest * max(0.0f, a - t);
    }
    hold.left = max(0.0f, 1 - hold.over[3] / 255);
}

bool MOD_GRADIENT::matteOnto(int x, int y, MatteOnto& onto) const
{
    double level[2], share[2];
    DWORD top, all;
    if(!Levels(*this, x, y, level, top, all)) return false;
    Shares(top, all, share);
    top ^= 0xFF000000;
    all ^= 0xFF000000;
    for(int k = 0; k < 2; k++)
    {
        onto.share[k] = (float)share[k];
        onto.level[k] = (float)level[k];
    }
    for(int i = 0; i < 4; i++)
    {
        onto.first[i] = (float)(top >> (8 * i) & 0xff);
        onto.all[i] = (float)(all >> (8 * i) & 0xff);
    }
    return onto.Seen() > 0;
}

// card: the matte's colours and coverage where the pixel lies on the card laid flat, 0 to 1. Where the card is seen smaller,
// as the mean of what the pixel shows of it
void MOD_GRADIENT::cardMatte(int sx, int sy, double ch[4]) const
{
    for(int i = 0; i < 4; i++) ch[i] = 0;
    if(!matteBits || !matteOwn) return;
    const double u = sx + 0.5, v = sy + 0.5;
    double x, y, x1, y1, x2, y2;
    if(!matteOwn->Place(u, v, x, y)) return;
    if(!matteOwn->Place(u + 1, v, x1, y1)) x1 = x, y1 = y;
    if(!matteOwn->Place(u, v + 1, x2, y2)) x2 = x, y2 = y;
    x1 -= x, y1 -= y, x2 -= x, y2 -= y;
    const int across = (int)min(8.0, max(1.0, ceil(sqrt(x1 * x1 + y1 * y1) - 0.01)));
    const int down = (int)min(8.0, max(1.0, ceil(sqrt(x2 * x2 + y2 * y2) - 0.01)));
    x -= matteFrom[0] + 0.5; // (from here on the middle of a pixel of the matte is a whole number)
    y -= matteFrom[1] + 0.5;
    for(int j = 0; j < down; j++)
        for(int i = 0; i < across; i++)
        {
            const double p = (i + 0.5) / across - 0.5, q = (j + 0.5) / down - 0.5;
            const double X = x + p * x1 + q * x2, Y = y + p * y1 + q * y2, X0 = floor(X), Y0 = floor(Y);
            if(!(X0 >= -1 && Y0 >= -1 && X0 < matteW && Y0 < matteH)) continue;
            for(int k = 0; k < 4; k++)
            {
                const int a = (int)X0 + (k & 1), b = (int)Y0 + (k >> 1);
                if(a < 0 || b < 0 || a >= matteW || b >= matteH) continue;
                const double part = (k & 1 ? X - X0 : 1 - X + X0) * (k >> 1 ? Y - Y0 : 1 - Y + Y0);
                const DWORD g = matteBits[(size_t)b * matteW + a] ^ 0xFF000000;
                for(int m = 0; m < 4; m++) ch[m] += part * ((g >> (m == 3 ? 24 : 16 - 8 * m)) & 0xff);
            }
        }
    for(int i = 0; i < 4; i++) ch[i] /= 255.0 * across * down;
}
#endif
