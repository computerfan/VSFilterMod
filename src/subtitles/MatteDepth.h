#pragma once

// \mask(name) in a scene of \3d cards: how far away what a group has drawn is (the channels front, behind and z), and
// where on the reader's own card a pixel of the frame lies (card)
#ifdef _VSMOD
#include <vector>
#ifdef VMOD_PORTABLE
#include <cstdint>
#endif

struct Lit3D;
class MOD_GRADIENT;

// The plane of a \3d card as its camera sees it. Made from nothing: the picture itself, on which a line without \3d lies,
// in front of all cards
class CardPlane
{
public:
    CardPlane() : flat(true), straight(true), lens(0) {}
    explicit CardPlane(const Lit3D& card);

    bool Flat() const { return flat; }
    bool Same(const CardPlane& q) const;
    // how far away the point is that is seen at (u, v) of the frame, pixels: along the camera's view, or from the camera
    // itself with a fisheye lens, as \dof counts it
    double Depth(double u, double v) const;
    // where that point is before anything turns the card or moves the camera; false: nothing of the plane is seen there
    bool Place(double u, double v, double& x, double& y) const;
#ifdef VMOD_PORTABLE
    bool Pixel(int64_t u, int64_t v, double& x, double& y) const;
#endif

private:
    bool flat, straight;            // straight: the depth is given by k, a, b and c alone
    int lens;
    double cx, cy, zoom, ortho, k1, k2, r0;
    double eye[3], right[3], down[3], ahead[3];
    double at[3], n[3], across[3], along[3], origin[2];
    double k, a, b, c;
    double middle, nearest, farthest;
#ifdef VMOD_PORTABLE
    uint64_t serial = 0;
    double aa, ab, bb, invDen;
#endif

    bool Ray(double u, double v, double from[3], double way[3], double& far_) const;
};

// Beside a group's layer: what card is the nearest at each pixel, what is seen of it, and what card is the next behind it
class MatteDepth
{
public:
    // first, next: places in `planes`, 0: none. top: what the first one has there, as a pixel of the layer
    struct Spot { unsigned short first, next; DWORD top; };

    std::vector<Spot> spots;
    std::vector<CardPlane> planes;
    int w, h;

    MatteDepth() : w(0), h(0) {}
    void Begin(int width, int height);
    void Clear(const RECT& r);
    int Add(const CardPlane& plane);
    // Whether nothing but the card `id` is at a pixel (or nothing at all): Put then needs no more than `now`
    bool Alone(int x, int y, int id) const { const Spot& s = spots[(size_t)w * y + x]; return !s.first || (s.first == id && !s.next); }
    // The card `id` has been drawn over `a` of the pixel (0 to 1) in the colour c (blue, green, red, 0 to 255). whole: how
    // much that would be if nothing held it out. now: the layer's pixel after that
    void Put(int x, int y, int id, float a, float whole, const float* c, DWORD now);

private:
    double Of(int id, int x, int y) const { return planes[id].Depth(x + 0.5, y + 0.5); }
};

// What `front` leaves of a line at a pixel (0 to 1), and what of the matte lies over it there: blue, green, red and coverage,
// 0 to 255, times how much of the pixel it covers
struct MatteHold
{
    float left, over[4];
    // a pixel d of the picture that has the matte in it, or of its layer, with the line under it: a of the pixel in the
    // colour c. up: what is rounded up by
    DWORD Under(DWORD d, float a, const float c[3], float up) const;
    // The same in two steps, for a line that is not simply laid over the picture, as with a blend mode: the picture as it is
    // behind the matte, and that with the matte over it again. (Only where the matte is over something: left < 1)
    DWORD Behind(DWORD d) const;
    DWORD Join(DWORD behind) const;
};

// What `behind` and `z` leave of a line at a pixel of a matte that is in the picture: it goes onto the matte's cards alone,
// each by its own depth. Laid over the whole pixel, it would leave some of the matte's colour at the edges
struct MatteOnto
{
    // of the nearest card and of the rest: how much of the pixel it covers, and how much of the line is seen there, 0 to 1
    float share[2], level[2];
    float first[4], all[4]; // the nearest card's colours and coverage, and those of all, 0 to 255, times the share
    float Seen() const { return share[0] * level[0] + share[1] * level[1]; }
    // a pixel of the picture, or of the matte's layer, taken apart: what is beside the cards, and what is on each
    void Part(DWORD d, float beside[4], float on[2][4]) const;
    static DWORD Whole(const float beside[4], const float on[2][4]);
    // a card's part as a pixel of its own, and back
    DWORD Card(const float on[4], int k) const;
    void Set(float on[4], int k, DWORD card) const;
    // the pixel with a of the cards covered by the colour c, up: as in MatteHold::Under
    DWORD Laid(DWORD d, float a, const float c[3], float up) const;
};
#endif
