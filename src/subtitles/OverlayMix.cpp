
#include "stdafx.h"
#include <array>
#include "OverlayMix.h"
#ifdef __EMSCRIPTEN__
#include "NativeBackend.h"
#if VSFM_WEB_CANVAS
#include "CanvasClient.h"
#include "DrawList.h"
#endif
#endif
#include "WebStroke.h"
#include "MatteDepth.h"
#include "StillNoise.h"
#ifdef _M_X64
#include "StampMix.h"
#if defined(_M_X64) && !defined(VSFM_DISABLE_FLAT_RANGE)
#include "FlatRange.h"
#endif
#endif
#if (defined(_M_X64) || defined(__wasm_simd128__)) && !defined(VSFM_DISABLE_MASK_RAMP)
#include "MaskRamp.h"
#endif
#if defined(VMOD_VULKAN) || (defined(__EMSCRIPTEN__) && defined(VMOD_ACCEL))
#include "../libass-vmod/gpu/Device.h"
#endif
#include "Blur.h"
#include <math.h>
#include <vector>
#include <memory>
#include "DrawingJobs.h"
#include "BigBlocks.h"
#include "WebTextMask.h"
#include "SeparableFilter.h"
#include "NoiseClient.h"
#include "GlassClient.h"
#include "Limits.h"
#include <climits>
#ifdef __EMSCRIPTEN__
#include "../libass-vmod/platform/Simd.h"
#include "../libass-vmod/platform/WebTiles.h"
#include <atomic>
#endif
#ifdef __wasm_simd128__
#include <wasm_simd128.h>
#endif

// \group: set while the lines of a group are drawn into the group's own buffer (see groupAtop)
static thread_local bool s_isolated = false;
void SetBlendIsolated(bool on) { s_isolated = on; }
bool BlendIsolated() { return s_isolated; }
static thread_local bool s_share = false;
void SetBlendShare(bool on) { s_share = on; }
bool BlendShare() { return s_share && !s_isolated; }
bool LayerShares() { return s_share; }
#ifdef __EMSCRIPTEN__
// 2 is a read of just the pixel currently being composed. A general
// picture read always wins, regardless of the order of the two walks.
// Both values still report readsVideo to all public clients.
static thread_local unsigned char s_read = 0;
void NoteLocalBlendRead() { if(!s_isolated && !s_read) s_read = 2; }
bool OnlyLocalBlendRead() { return s_read == 2; }
#else
static thread_local bool s_read = false;
#endif
void SetPictureRead(bool on) { s_read = on; }
void NotePictureRead(bool frame) { if (frame || !s_isolated) s_read = true; }
bool PictureRead() { return s_read; }

// How much of a pixel still shows in what a blend mode made of it, 0..255. One that got lighter counts as screened and
// one that got darker as multiplied: most modes are one or the other at a pixel, and both stay within black and white
// when another picture takes the pixel's place.
static __forceinline DWORD shareLeft(DWORD was, DWORD is)
{
    DWORD sum = 0;
    for (int k = 0; k < 24; k += 8)
    {
        const DWORD d = (was >> k) & 0xff, b = (is >> k) & 0xff;
        sum += b >= d ? (d == 255 ? 255 : (255 - b) * 255 / (255 - d)) : b * 255 / d;
    }
    return sum / 3;
}
// the alpha of a pixel that was `was` once a mode has made `is` of it at the opacity a, 0..255
static __forceinline DWORD shareAlpha(DWORD was, DWORD is, DWORD a)
{
    return ((was >> 24) * (255 * 255 - a * (255 - shareLeft(was, is))) / (255 * 255)) << 24;
}
// the same for a row of pixels that light was screened onto
static void shareRow(const DWORD* was, DWORD* is, int n)
{
    for (int i = 0; i < n; i++)
        if (was[i] != is[i]) is[i] = (is[i] & 0xffffff) | shareAlpha(was[i], is[i], 255);
}
static inline bool modeOnly(MOD_BLEND mode) { return mode != BLEND_NORMAL && mode != BLEND_GLASS && mode != BLEND_BLOOM; }
#ifdef _VSMOD
// (a colour made from the picture's own counts as a mode does: most of it is that picture)
static inline bool shares(const RasterizerNfo* I) { return I->share && (modeOnly(I->mod_blendMode) || (I->film && I->mod_blendMode == BLEND_NORMAL)); }

bool CanBeLate(const vsfm::made::Tag& tag, bool grouped)
{
    return !(tag.OnFilm() & (grouped ? vsfm::made::Tag::kTints | vsfm::made::Tag::kTurns : vsfm::made::Tag::kTurns));
}

// A pixel d with a late colour on it, by the coverage a. under: the pixel the colour is made from. In a group (iso) that
// is not in the picture but lies under the group: what is taken of it goes into the transparency alone. t: what is
// rounded up by, 0.5 or \dither's
static __forceinline DWORD overLate(DWORD d, DWORD under, const float add[4], const float takes[3], float a, bool iso, float t)
{
    DWORD out = 0;
    float all = 0;
    for (int k = 0; k < 3; k++)
    {
        // (less light from more of it: as over grey)
        const float s = takes[k] > 0 ? takes[k] : 0, o = takes[k] < 0 ? add[k] + takes[k] / 2 : add[k];
        const float v = ((d >> (8 * k)) & 0xff) * (1 - a * add[3]) + a * (o * 255 + (iso ? 0 : s * ((under >> (8 * k)) & 0xff))) + t;
        out |= (DWORD)(v < 255 ? v : 255) << (8 * k);
        all += s;
    }
    const float left = (d >> 24) * (1 - a * add[3]) + a * all * (1 / 3.0f) * (iso ? 255 : under >> 24) + 1 - t;
    return out | (DWORD)(left < 255 ? left : 255) << 24;
}
// what a late colour shows of its tag (Tag::NoteOnFilm)
static __forceinline int lateShows(const float takes[3])
{
    const float lo = min(takes[0], min(takes[1], takes[2])), hi = max(takes[0], max(takes[1], takes[2]));
    return (hi - lo > 0.1f ? vsfm::made::Tag::kTints : 0) | (lo < -0.05f ? vsfm::made::Tag::kTurns : 0);
}
#endif

static inline double blendLum(const double* c) { return 0.3 * c[0] + 0.59 * c[1] + 0.11 * c[2]; }

// SetLum + ClipColor (W3C compositing): keep c's hue and saturation, take luminosity l
static inline void blendSetLum(double* c, double l)
{
    const double d = l - blendLum(c);
    for (int k = 0; k < 3; k++) c[k] += d;
    const double L = blendLum(c);
    const double n = min(c[0], min(c[1], c[2]));
    const double x = max(c[0], max(c[1], c[2]));
    if (n < 0 && L - n > 1e-9)
        for (int k = 0; k < 3; k++) c[k] = L + (c[k] - L) * L / (L - n);
    if (x > 1 && x - L > 1e-9)
        for (int k = 0; k < 3; k++) c[k] = L + (c[k] - L) * (1 - L) / (x - L);
}

static inline double blendChannel(double b, double s, MOD_BLEND m)
{
    switch (m) {
    case BLEND_SOFTLIGHT: {
        if (s <= 0.5) return b - (1 - 2 * s) * b * (1 - b);
        const double d = b <= 0.25 ? ((16 * b - 12) * b + 4) * b : sqrt(b);
        return b + (2 * s - 1) * (d - b);
    }
    case BLEND_HARDLIGHT:
        return s <= 0.5 ? b * 2 * s : 1 - (1 - b) * (1 - (2 * s - 1));
    case BLEND_DODGE:
        return b <= 0 ? 0 : (s >= 1 ? 1 : min(1.0, b / (1 - s)));
    case BLEND_BURN:
        return b >= 1 ? 1 : (s <= 0 ? 0 : 1 - min(1.0, (1 - b) / s));
    default:
        return s;
    }
}

static __forceinline DWORD blendMixColor(DWORD* dst, DWORD* color, MOD_BLEND mod_blendMode) {
    if (mod_blendMode == BLEND_NORMAL) {
        return *color;
    }
    if (mod_blendMode >= BLEND_SOFTLIGHT && mod_blendMode <= BLEND_BURN) {
        double s[3] = { ((*color >> 16) & 0xff) / 255.0, ((*color >> 8) & 0xff) / 255.0, (*color & 0xff) / 255.0 };
        double b[3] = { ((*dst >> 16) & 0xff) / 255.0, ((*dst >> 8) & 0xff) / 255.0, (*dst & 0xff) / 255.0 };
        double r[3];
        if (mod_blendMode == BLEND_COLOR) {
            r[0] = s[0]; r[1] = s[1]; r[2] = s[2];
            blendSetLum(r, blendLum(b));
        }
        else if (mod_blendMode == BLEND_LUMINOSITY) {
            r[0] = b[0]; r[1] = b[1]; r[2] = b[2];
            blendSetLum(r, blendLum(s));
        }
        else {
            for (int k = 0; k < 3; k++) r[k] = blendChannel(b[k], s[k], mod_blendMode);
        }
        DWORD out = 0;
        for (int k = 0; k < 3; k++) {
            const double v = r[k] < 0 ? 0 : (r[k] > 1 ? 1 : r[k]);
            out |= (DWORD)(v * 255 + 0.5) << (16 - 8 * k);
        }
        return out;
    }
    DWORD c_rb = (*color & 0x00ff00ff);
    DWORD c_g = (*color & 0x0000ff00);
    DWORD d_rb = (*dst & 0x00ff00ff);
    DWORD d_g = (*dst & 0x0000ff00);
    DWORD blend_rb, blend_g;
    if (mod_blendMode == BLEND_OVERLAY) {
        DWORD tmp_r, tmp_g, tmp_b;
        if (((d_rb >> 16) & 0x000000ff) < 0x80) {
            tmp_r = 2 * div_255_fast(((c_rb >> 16) & 0x000000ff) * ((d_rb >> 16) & 0x000000ff));
        }
        else {
            tmp_r = 0xff - 2 * div_255_fast((0x000000ff - ((c_rb >> 16) & 0x000000ff)) * (0x000000ff - ((d_rb >> 16) & 0x000000ff)));
        }
        if ((d_g >> 8) < 0x80) {
            tmp_g = 2 * div_255_fast((c_g >> 8) * (d_g >> 8));
        }
        else {
            tmp_g = 0xff - 2 * div_255_fast((0x000000ff - (c_g >> 8)) * (0x000000ff - (d_g >> 8)));
        }
        if ((d_rb & 0x000000ff) < 0x80) {
            tmp_b = 2 * div_255_fast((c_rb & 0x000000ff) * (d_rb & 0x000000ff));
        }
        else {
            tmp_b = 0xff - 2 * div_255_fast((0x000000ff - (c_rb & 0x000000ff)) * (0x000000ff - (d_rb & 0x000000ff)));
        }
        blend_rb = tmp_r << 16 | tmp_b;
        blend_g = tmp_g << 8;
    }
    else if (mod_blendMode == BLEND_ADD) {
        DWORD tmp_r = (c_rb & 0x00ff0000) + (d_rb & 0x00ff0000);
        DWORD tmp_g = c_g + d_g;
        DWORD tmp_b = (c_rb & 0x000000ff) + (d_rb & 0x000000ff);
        tmp_r = tmp_r <= 0x00ff0000 ? tmp_r : 0x00ff0000;
        tmp_g = tmp_g <= 0x0000ff00 ? tmp_g : 0x0000ff00;
        tmp_b = tmp_b <= 0x000000ff ? tmp_b : 0x000000ff;
        blend_rb = tmp_r | tmp_b;
        blend_g = tmp_g;
    }
    else if (mod_blendMode == BLEND_SUBSTRACT) {
        DWORD tmp_r = (d_rb & 0x00ff0000) > (c_rb & 0x00ff0000) ? (d_rb & 0x00ff0000) - (c_rb & 0x00ff0000) : 0;
        DWORD tmp_g = d_g > c_g ? d_g - c_g : 0;
        DWORD tmp_b = (d_rb & 0x000000ff) > (c_rb & 0x000000ff) ? (d_rb & 0x000000ff) - (c_rb & 0x000000ff) : 0;
        blend_rb = tmp_r | tmp_b;
        blend_g = tmp_g;
    }
    else if (mod_blendMode == BLEND_MULTIPLY) {
        DWORD tmp_r = div_255_fast(((c_rb >> 16) & 0x000000ff) * ((d_rb >> 16) & 0x000000ff));
        DWORD tmp_g = div_255_fast((c_g >> 8) * (d_g >> 8));
        DWORD tmp_b = div_255_fast((c_rb & 0x000000ff) * (d_rb & 0x000000ff));
        blend_rb = tmp_r << 16 | tmp_b;
        blend_g = tmp_g << 8;
    }
    else if (mod_blendMode == BLEND_SCREEN) {
        DWORD tmp_r = 0xff - div_255_fast((0x000000ff - ((c_rb >> 16) & 0x000000ff)) * (0x000000ff - ((d_rb >> 16) & 0x000000ff)));
        DWORD tmp_g = 0xff - div_255_fast((0x000000ff - (c_g >> 8)) * (0x000000ff - (d_g >> 8)));
        DWORD tmp_b = 0xff - div_255_fast((0x000000ff - (c_rb & 0x000000ff)) * (0x000000ff - (d_rb & 0x000000ff)));
        blend_rb = tmp_r << 16 | tmp_b;
        blend_g = tmp_g << 8;
    }
    else if (mod_blendMode == BLEND_DIFFERENCE) {
        DWORD tmp_r = (c_rb & 0x00ff0000) > (d_rb & 0x00ff0000) ? (c_rb & 0x00ff0000) - (d_rb & 0x00ff0000) : (d_rb & 0x00ff0000) - (c_rb & 0x00ff0000);
        DWORD tmp_g = c_g > d_g ? c_g - d_g : d_g - c_g;
        DWORD tmp_b = (c_rb & 0x000000ff) > (d_rb & 0x000000ff) ? (c_rb & 0x000000ff) - (d_rb & 0x000000ff) : (d_rb & 0x000000ff) - (c_rb & 0x000000ff);
        blend_rb = tmp_r | tmp_b;
        blend_g = tmp_g;
    }
    else if (mod_blendMode == BLEND_SUBSTRACT_REVERSE) {
        DWORD tmp_r = (c_rb & 0x00ff0000) > (d_rb & 0x00ff0000) ? (c_rb & 0x00ff0000) - (d_rb & 0x00ff0000) : 0;
        DWORD tmp_g = c_g > d_g ? c_g - d_g : 0;
        DWORD tmp_b = (c_rb & 0x000000ff) > (d_rb & 0x000000ff) ? (c_rb & 0x000000ff) - (d_rb & 0x000000ff) : 0;
        blend_rb = tmp_r | tmp_b;
        blend_g = tmp_g;
    }
    else if (mod_blendMode == BLEND_SUBSTRACT_INVERSE) {
        d_rb = 0x00ff00ff - d_rb;
        d_g = 0x0000ff00 - d_g;
        DWORD tmp_r = (c_rb & 0x00ff0000) > (d_rb & 0x00ff0000) ? (c_rb & 0x00ff0000) - (d_rb & 0x00ff0000) : 0;
        DWORD tmp_g = c_g > d_g ? c_g - d_g : 0;
        DWORD tmp_b = (c_rb & 0x000000ff) > (d_rb & 0x000000ff) ? (c_rb & 0x000000ff) - (d_rb & 0x000000ff) : 0;
        blend_rb = tmp_r | tmp_b;
        blend_g = tmp_g;
    }
    else {
        blend_rb = c_rb;
        blend_g = c_g;
    }
    return blend_rb | blend_g;
}

// In the HDR passes the picture is the light beyond white, black where there is none. Some modes make light out of that
// black, from the line's ordinary colour: what they add is the line's own light and counts by its factor k (none
// without \hdr); what they take away they take. k < 0: an ordinary render.
static __forceinline DWORD passLight(DWORD d, DWORD b, MOD_BLEND mode, float k)
{
    if (k < 0 || !(mode == BLEND_DIFFERENCE || mode == BLEND_SUBSTRACT_REVERSE || mode == BLEND_HARDLIGHT
                   || mode == BLEND_LUMINOSITY))
        return b;
    DWORD out = b & 0xff000000;
    for (int i = 0; i < 24; i += 8)
    {
        const int dc = (d >> i) & 0xff, bc = (b >> i) & 0xff;
        out |= (DWORD)(bc > dc ? dc + (int)((bc - dc) * k + 0.5f) : bc) << i;
    }
    return out;
}

// How much of a pixel of a group's buffer is covered: its opacity, or its brightest channel where light was added
// without coverage (bloom), so that such light still counts as something there.
static __forceinline DWORD groupCover(DWORD p)
{
    DWORD a = 255 - (p >> 24);
    const DWORD r = (p >> 16) & 0xff, g = (p >> 8) & 0xff, b = p & 0xff;
    const DWORD m = r > g ? (r > b ? r : b) : (g > b ? g : b);
    return m > a ? m : a;
}

// A group's pixels hold premultiplied colour, and their alpha byte is the transparency left (0xFF000000 = nothing
// drawn yet), so a pixel's own colour is the stored one divided by its coverage.
static __forceinline DWORD groupUnpremultiply(DWORD p, DWORD a)
{
    DWORD out = 0;
    for (int k = 0; k < 24; k += 8)
    {
        const DWORD v = ((p >> k) & 0xff) * 255 / a;
        out |= (v > 255 ? 255 : v) << k;
    }
    return out;
}

// Inside a \group a line with a blend mode works like an adjustment layer: it recolours what the group already holds
// below it, as far as that covers each pixel, and adds no coverage of its own, so it never reaches past the group's
// own pixels to the video. alpha is the line's opacity at the pixel, 0..255.
static __forceinline void groupAtop(DWORD* dst, DWORD color, DWORD alpha, MOD_BLEND mode, float hdrK)
{
    const DWORD ab = groupCover(*dst);
    if (ab == 0 || alpha == 0)
        return;
    DWORD cb = groupUnpremultiply(*dst, ab);
    const DWORD b = passLight(cb, blendMixColor(&cb, &color, mode), mode, hdrK);
    DWORD out = *dst & 0xff000000;
    for (int k = 0; k < 24; k += 8)
    {
        const int d = (*dst >> k) & 0xff, x = (int)(((b >> k) & 0xff) * ab / 255);
        out |= (DWORD)(d + (x - d) * (int)alpha / 255) << k;
    }
    *dst = out;
}

#ifdef _VSMOD
COverlayMade::COverlayMade(COverlayGetter& in, const RasterizerNfo& info, const vsfm::made::Scene& scene,
                           const vsfm::made::Word& word, int fill, int fade)
    : width(info.w), height(info.h)
{
    const int gran = info.Sung();
    const std::vector<vsfm::made::Use>& uses = info.mod_grad.made->uses;
    auto mine = [&](size_t k) { return uses[k].tag->on == vsfm::made::Tag::Fill && uses[k].tag->fill == fill; };
    bool reads = false;
    for (size_t k = 0; k < uses.size(); k++) reads = reads || (mine(k) && uses[k].tag->Reads(vsfm::made::pVideo));
    const bool other = reads && scene.late && scene.video;
    film = reads && scene.video && !scene.late;
    whole = (255 - fade) * (1.0f / 255);
    before = other ? scene.video + scene.videoPitch * (word.y + info.yo) + word.x + info.xo : NULL;
    beforePitch = scene.videoPitch;
    if (info.dither || other)
    {
        const size_t n = (size_t)width * height;
        fine.reset(new unsigned short[n * 4]);
        vsfm::ParallelRows(height, width, [&](int r0, int r1)
        {
            for (int r = r0; r < r1; r++)
                for (int x = 0; x < width; x++)
                {
                    unsigned short* const d = &fine[((size_t)width * r + x) * 4];
                    float c[4] = { 0, 0, 0, 0 };
                    if (info.covers(x, r))
                    {
                        if (x < gran) in.fine1(x, height - 1 - r, c);
                        else in.fine2(x, height - 1 - r, c);
                    }
                    for (int k = 0; k < 4; k++) d[k] = (unsigned short)(c[k < 3 ? 2 - k : 3] * 257 + 0.5f);
                }
        }, 4, 2048);
        const unsigned int dark = 0xff000000, light = 0xffffffff;
        for (size_t k = 0; k < uses.size(); k++)
        {
            if (!mine(k)) continue;
            if (other && !white && uses[k].tag->Reads(vsfm::made::pVideo))
            {
                white.reset(new unsigned short[n * 4]);
                memcpy(white.get(), fine.get(), n * 4 * sizeof(fine[0]));
            }
            if (white)
                vsfm::made::PaintFill(uses[k], scene.Over(light), word, word.x + info.xo, word.y + info.yo, width, height, white.get(), (ptrdiff_t)width * 4);
            vsfm::made::PaintFill(uses[k], white ? scene.Over(dark) : scene, word, word.x + info.xo, word.y + info.yo, width, height, fine.get(), (ptrdiff_t)width * 4);
        }
        if (white)
        {
            // what the tags show here: they are drawn otherwise from the next time on, where this does not do
            volatile LONG shown = 0;
            vsfm::ParallelRows(height, width, [&](int r0, int r1)
            {
                int s = 0;
                for (int r = r0; r < r1; r++)
                    for (int x = 0; x < width; x++)
                    {
                        if (!info.covers(x, r)) continue;
                        float add[4], takes[3];
                        over(x, height - 1 - r, false, add, takes);
                        s |= lateShows(takes);
                    }
                if (s) InterlockedOr(&shown, s);
            }, 8, 8192);
            for (size_t k = 0; shown && k < uses.size(); k++)
                if (mine(k) && uses[k].tag->Reads(vsfm::made::pVideo)) uses[k].tag->NoteOnFilm(shown);
            if (shown) NotePictureRead(true);
            return;
        }
        for (size_t k = 0; k < n && fade > 0; k++) fine[k * 4 + 3] = (unsigned short)((fine[k * 4 + 3] * (255 - fade) + 127) / 255);
        return;
    }
    colours.reset(new DWORD[(size_t)width * height]);
    auto rows = [&](int r0, int r1)
    {
        for (int r = r0; r < r1; r++)
        {
            const byte* const s = info.src + (ptrdiff_t)2 * info.overlayp * r;
            DWORD* const d = &colours[(size_t)width * r];
            const int h = height - 1 - r;
            for (int x = 0; x < width; x++)
                d[x] = !(s[x * 2] | s[x * 2 + 1]) ? 0 : x < gran ? in.getcolor1(x, h) : in.getcolor2(x, h);
        }
    };
    if (in.costly()) vsfm::ParallelRows(height, width, rows, 4, 2048);
    else vsfm::ParallelRows(height, width, rows, 16, 65536);
    const MOD_MADE& made = *info.mod_grad.made;
    for (size_t k = 0; k < made.uses.size(); k++)
        if (made.uses[k].tag->on == vsfm::made::Tag::Fill && made.uses[k].tag->fill == fill)
            vsfm::made::PaintFill(made.uses[k], scene, word, word.x + info.xo, word.y + info.yo, width, height,
                                  (unsigned int*)&colours[0], (ptrdiff_t)width * 4);
    if (fade > 0)
        for (size_t k = 0; k < (size_t)width * height; k++)
            colours[k] = (colours[k] & 0x00ffffff) | (((colours[k] >> 24) * (255 - fade) + 127) / 255) << 24;
}

Colours SoftColours(Colours of, const RasterizerNfo& card, const RasterizerNfo& shown, const CRect& through, CPoint sharp, bool Body,
                    const Rasterizer& word)
{
    // the columns of the letters sung, which are in the first colour
    const int gran = card.Sung();
    if (of->plain())
    {
        const DWORD c1 = of->getcolor1(0, 0), c2 = of->getcolor2(0, 0);
        if (c1 == c2) return of;
        if (gran >= card.w) return Colours(new COverlayColor(c1, c1));
        if (gran <= 0) return Colours(new COverlayColor(c2, c2));
    }
    const bool late = of->late();
    const int W = through.Width(), H = through.Height(), own = card.s != card.src ? 1 : 0;
    // Planes: the coverage, and times it the blue, green, red and opacity; late: what is added and what is left of the
    // video, seven of them
    const int count = late ? 8 : 5;
    const size_t n = (size_t)W * H;
    const vsfm::BigHeld store = { vsfm::BigAlloc(n * count * sizeof(float)) };
    if (!store.p) throw std::bad_alloc();
    float* planes[8];
    for (int k = 0; k < count; k++) planes[k] = (float*)store.p + n * k;
    const int left = sharp.x + card.xo - through.left, top = sharp.y + card.yo - through.top;
    SRWLOCK lock = SRWLOCK_INIT;
    float lo[4] = { 1e9f, 1e9f, 1e9f, 1e9f }, hi[4] = { -1, -1, -1, -1 };
    vsfm::ParallelRows(H, W, [&](int r0, int r1)
    {
        for (int k = 0; k < count; k++) memset(planes[k] + (size_t)W * r0, 0, (size_t)W * (r1 - r0) * sizeof(float));
        float l[4] = { 1e9f, 1e9f, 1e9f, 1e9f }, h[4] = { -1, -1, -1, -1 };
        for (int r = max(0, r0 - top); r < min(card.h, r1 - top); r++)
        {
            const size_t row = (size_t)W * (r + top) + left;
            const int y = card.h - 1 - r;
            for (int x = 0; x < card.w; x++)
            {
                const int cover = Body ? card.cover(own, x, r) : card.cover(1, x, r) - card.cover(0, x, r);
                if (cover <= 0) continue;
                const float s = cover * (1.0f / vsfm::kFineUnit);
                planes[0][row + x] = s;
                if (late)
                {
                    float add[4], takes[3];
                    of->over(x, y, x >= gran, add, takes);
                    for (int k = 0; k < 4; k++) planes[1 + k][row + x] = s * add[k];
                    for (int k = 0; k < 3; k++) planes[5 + k][row + x] = s * takes[k];
                    continue;
                }
                float c[4];
                if (x < gran) of->fine1(x, y, c);
                else of->fine2(x, y, c);
                for (int k = 0; k < 4; k++)
                {
                    l[k] = min(l[k], c[k]);
                    h[k] = max(h[k], c[k]);
                }
                const float a = s * c[3] * (1 / 255.0f);
                for (int k = 0; k < 3; k++) planes[1 + k][row + x] = a * c[k];
                planes[4][row + x] = a;
            }
        }
        if (late || h[3] < 0) return;
        const vsfm::Held held(lock);
        for (int k = 0; k < 4; k++)
        {
            lo[k] = min(lo[k], l[k]);
            hi[k] = max(hi[k], h[k]);
        }
    }, 8, of->costly() ? 2048 : 16384);
    std::unique_ptr<COverlaySoft> to(new COverlaySoft(shown.w, shown.h));
    if (!late)
    {
        if (hi[3] < 0) return Colours(new COverlayColor(0, 0)); // nothing of the card is there
        // one colour all over stays what it is
        if (!card.dither && lo[0] == hi[0] && lo[1] == hi[1] && lo[2] == hi[2] && lo[3] == hi[3])
        {
            DWORD one = 0;
            for (int k = 0; k < 4; k++) one |= (DWORD)(min(max(lo[k], 0.0f), 255.0f) + 0.5f) << (8 * k);
            return Colours(new COverlayColor(one, one));
        }
    }
    const bool even = !late && lo[3] == hi[3];
    if (!word.Soften(planes, even ? 4 : count, W, H, through.left, through.top)) throw std::bad_alloc();
    const size_t m = (size_t)shown.w * shown.h;
    if (late) to->parts.reset(new float[m * 7]);
    else to->colours.reset(new unsigned short[m * 4]);
    vsfm::ParallelRows(shown.h, shown.w, [&](int r0, int r1)
    {
        for (int r = r0; r < r1; r++)
        {
            const size_t row = (size_t)W * (r + shown.yo - through.top) + shown.xo - through.left;
            for (int x = 0; x < shown.w; x++)
            {
                const size_t q = row + x;
                const float s = planes[0][q];
                if (late)
                {
                    float* const d = &to->parts[((size_t)shown.w * r + x) * 7];
                    const float by = s > 0.001f ? 1 / s : 0;
                    for (int k = 0; k < 4; k++) d[k] = min(max(planes[1 + k][q] * by, 0.0f), 1.0f);
                    for (int k = 0; k < 3; k++) d[4 + k] = min(max(planes[5 + k][q] * by, -1.0f), 1.0f);
                    continue;
                }
                unsigned short* const d = &to->colours[((size_t)shown.w * r + x) * 4];
                const float a = even ? s * lo[3] * (1 / 255.0f) : planes[4][q];
                if (!(s > 0.001f) || !(a > 0))
                {
                    d[0] = d[1] = d[2] = d[3] = 0;
                    continue;
                }
                const float by = 257 / a;
                for (int k = 0; k < 3; k++) d[k] = (unsigned short)(min(max(planes[3 - k][q] * by, 0.0f), 65535.0f) + 0.5f);
                d[3] = (unsigned short)(min(even ? lo[3] * 257 : a / s * 65535, 65535.0f) + 0.5f);
            }
        }
    }, 16, 16384);
    if (late)
    {
        to->inHeight = card.h;
        to->dx = sharp.x + card.xo - shown.xo;
        to->dy = sharp.y + card.yo - shown.yo;
        to->in.swap(of);
    }
    return Colours(to.release());
}

void COverlayMade::over(int x, int y, bool, float add[4], float takes[3])
{
    x = x < 0 ? 0 : x < width ? x : width - 1;
    y = y < 0 ? 0 : y < height ? y : height - 1;
    const size_t at = ((size_t)width * (height - 1 - y) + x) * 4;
    const unsigned short* const d = &fine[at];
    const unsigned short* const l = &white[at];
    const float unit = 1 / 65535.0f, ad = d[3] * unit * whole, al = l[3] * unit * whole;
    add[3] = max(ad, al);
    for (int k = 0; k < 3; k++)
    {
        add[k] = d[2 - k] * unit * ad;
        takes[k] = add[3] - al + l[2 - k] * unit * al - add[k];
    }
}

COverlayBorders::COverlayBorders(Colours inner, const RasterizerNfo& info, bool withBody, const float* light)
    : in(std::move(inner)), src(info.src), width(info.w), height(info.h), pitch(info.overlayp), body(withBody)
{
    const MOD_GRADIENT& g = info.mod_grad;
    n = g.borders->count;
    const size_t pixels = (size_t)pitch * g.height;
    const int opacity = Of255((255 - g.borderAlpha) * (255 - g.fadalpha));
    for(int i = 0; i < n; i++)
    {
        edge[i] = src + (2 + (i & ~1)) * pixels + (i & 1);
        DWORD c = g.borders->rings[i].color;
        if(light)
        {
            const DWORD q = (DWORD)(light[i] * 256 + 0.5f);
            c = (c & 0xff000000) | (((c & 0xff00ff) * q >> 8) & 0xff00ff) | (((c & 0xff00) * q >> 8) & 0xff00);
        }
        color[i] = (c & 0xffffff) | (Of255(opacity * (c >> 24)) << 24);
    }
}

inline size_t COverlayBorders::offset(int x, int y) const
{
    // Glass can ask for the colour just past an edge.
    return 2 * ((size_t)(height - 1 - max(0, min(y, height - 1))) * pitch + max(0, min(x, width - 1)));
}

DWORD COverlayBorders::getcolor1(int x, int y)
{
    const size_t at = offset(x, y);
    const int start = body ? 0 : src[at], end = src[at + 1];
    if(end <= start) return color[n - 1]; // \dither may still see a fraction of one level
    int prev = start, a = 0, r = 0, g = 0, b = 0;
    for(int i = 0; i <= n; i++)
    {
        const int cut = i == n ? end : min(end, (int)edge[i][at]);
        if(cut <= prev) continue;
        const DWORD c = i ? color[i - 1] : in->getcolor1(x, y);
        if(cut == end && prev == start) return c;
        const int w = (cut - prev) * (c >> 24);
        a += w;
        r += w * (c >> 16 & 255);
        g += w * (c >> 8 & 255);
        b += w * (c & 255);
        if(cut == end) break;
        prev = cut;
    }
    if(!a) return 0;
    const DWORD opacity = (a + (end - start) / 2) / (end - start);
    return (opacity << 24) | ((r + a / 2) / a << 16) | ((g + a / 2) / a << 8) | ((b + a / 2) / a);
}

// With \dither, keep the existing gradient's fractional colours even where
// an antialiased edge puts two different rings in the same pixel.
void COverlayBorders::fine1(int x, int y, float c[4])
{
    const size_t at = offset(x, y);
    const int start = body ? 0 : src[at], end = src[at + 1];
    if(end <= start) return spread(color[n - 1], c);
    if(edge[0][at] >= end) return in->fine1(x, y, c);
    int prev = start;
    float sum[4] = {};
    for(int i = 0; i <= n; i++)
    {
        const int cut = i == n ? end : min(end, (int)edge[i][at]);
        if(cut <= prev) continue;
        if(i) spread(color[i - 1], c);
        else in->fine1(x, y, c);
        if(cut == end && prev == start) return;
        const float w = (cut - prev) * c[3];
        sum[3] += w;
        for(int k = 0; k < 3; k++) sum[k] += w * c[k];
        if(cut == end) break;
        prev = cut;
    }
    for(int k = 0; k < 3; k++) c[k] = sum[3] > 0 ? sum[k] / sum[3] : 0;
    c[3] = sum[3] / (end - start);
}

// An on-fill formula that reads the video can be composed when that video becomes available.
// Only the base border takes anything from the video. The extra rings contribute solid light.
void COverlayBorders::over(int x, int y, bool second, float add[4], float takes[3])
{
    const size_t at = offset(x, y);
    const int start = body ? 0 : src[at], end = src[at + 1];
    const int first = min(end, (int)edge[0][at]);
    int prev = start;
    const float unit = 1.0f / max(1, end - start);
    if(first > start)
    {
        in->over(x, y, second, add, takes);
        for(int k = 0; k < 4; k++) add[k] *= (first - start) * unit;
        for(int k = 0; k < 3; k++) takes[k] *= (first - start) * unit;
        prev = first;
    }
    else
    {
        add[0] = add[1] = add[2] = add[3] = 0;
        takes[0] = takes[1] = takes[2] = 0;
    }
    for(int i = 1; i <= n && prev < end; i++)
    {
        const int cut = i == n ? end : min(end, (int)edge[i][at]);
        if(cut <= prev) continue;
        const DWORD c = color[i - 1];
        const float a = (cut - prev) * unit * (c >> 24) * (1.0f / 255);
        add[3] += a;
        for(int k = 0; k < 3; k++) add[k] += a * ((c >> (k * 8)) & 255) * (1.0f / 255);
        prev = cut;
    }
}

void COverlayMasked::over(int x, int y, bool second, float add[4], float takes[3])
{
    in->over(x, y, second, add, takes);
    float c[4] = { 1, 1, 1, 1 }; // what the matte leaves of the colours, or of the opacity
    mod_grad.maskfine(c, x, y);
    for (int k = 0; k < 3; k++)
    {
        add[k] *= c[k] * c[3];
        takes[k] *= c[k] * c[3];
    }
    add[3] *= c[3];
}

DWORD COverlayMade::getcolor1(int x, int y)
{
    x = x < 0 ? 0 : x < width ? x : width - 1;
    y = y < 0 ? 0 : y < height ? y : height - 1;
    if (fine)
    {
        const unsigned short* const p = &fine[((size_t)width * (height - 1 - y) + x) * 4];
        return (DWORD)((p[3] + 128) / 257) << 24 | ((p[0] + 128) / 257) << 16 | ((p[1] + 128) / 257) << 8 | (p[2] + 128) / 257;
    }
    return colours[(size_t)width * (height - 1 - y) + x];
}

void COverlayMade::fine1(int x, int y, float c[4])
{
    if (!fine)
    {
        spread(getcolor1(x, y), c);
        return;
    }
    x = x < 0 ? 0 : x < width ? x : width - 1;
    y = y < 0 ? 0 : y < height ? y : height - 1;
    const unsigned short* const p = &fine[((size_t)width * (height - 1 - y) + x) * 4];
    for (int k = 0; k < 4; k++) c[k] = p[k < 3 ? 2 - k : 3] * (1 / 257.0f);
}
#endif

// COverlayMixer class
COverlayMixer::COverlayMixer(RasterizerNfo* Info, COverlayGetter* Color)
{
    this->Info = Info;
    this->Color = Color;
}

void COverlayMixer::PixMix(DWORD* dst, DWORD color, BYTE alpha, MOD_BLEND mod_blendMode = BLEND_NORMAL)
{
    if (mod_blendMode != BLEND_NORMAL && s_isolated)
    {
        groupAtop(dst, color, Of255(alpha * (color >> 24)), mod_blendMode, Info->hdrK);
        return;
    }
    // rounded to nearest, not truncated, which darkened mid tones (as in Masaiki's fork of VSFilterMod, 1d0fc536); so is
    // the coverage times the clip mask below
    const DWORD a = Of255(alpha * (color >> 24));

    DWORD blendColor = passLight(*dst, blendMixColor(dst, &color, mod_blendMode), mod_blendMode, Info->hdrK);
#ifdef _VSMOD
    const bool share = shares(Info);
#else
    const bool share = false;
#endif
    const DWORD left = share ? shareAlpha(*dst, blendColor, a) : 0;

    *dst = ColourOver(*dst, blendColor, a);
    if (share) *dst = (*dst & 0xffffff) | left;
}

DWORD COverlayMixer::SafeSubstract(DWORD a, DWORD b)
{
#ifndef _WIN64
    __m64 ap = _mm_cvtsi32_si64(a);
    __m64 bp = _mm_cvtsi32_si64(b);
    __m64 rp = _mm_subs_pu16(ap, bp);
    DWORD r = (DWORD)_mm_cvtsi64_si32(rp);
    _mm_empty();
    return r;
#else
    // For whatever reason Microsoft's x64 compiler doesn't support MMX intrinsics
    return (b > a) ? 0 : a - b;
#endif
}

#ifdef _VSMOD
// The scalar implementation owns extrapolation.
bool MOD_GRADIENT::packedGradient(int i, int w, int h) const
{
    return mode[i] == 1 && width >= w && height >= h && xoffset >= 0 && xoffset <= width-w;
}

// ColourOver for sixteen channels: what they come to in 255ths, over 255 and rounded
static __forceinline __m256i Over255(__m256i sum)
{
    return _mm256_mulhi_epu16(_mm256_add_epi16(sum, _mm256_set1_epi16(128)), _mm256_set1_epi16(257));
}

// Both CPU rows and optional GPU fills supply ARGB colours. Reproduce
// PixMix's rounded opacity and ColourOver in packed integers.
// Call only for normal unshared fills after checking AVX2. Leave the tail
// to the caller, so no vector ever reads the following pixel.
static __forceinline __m128i NoiseFactor8(__m128i a, int factor)
{
    // div_255_fast, not the rounded coverage product below.
    const __m128i t = _mm_add_epi16(_mm_mullo_epi16(a,_mm_set1_epi16((short)factor)),_mm_set1_epi16(1));
    return _mm_srli_epi16(_mm_add_epi16(t,_mm_srli_epi16(t,8)),8);
}

template<bool Faded = false, class Pixel>
static __declspec(noinline) int MixNoisePixels(DWORD* dst, const byte* s, const Pixel* colors, int count,
                                             int opacityFactor = 255, int fadeFactor = 255)
{
    const __m256i zero = _mm256_setzero_si256();
    const __m256i rgb = _mm256_set1_epi32(0xffffff);
    const __m256i whole = _mm256_set1_epi16(255);
    const __m128i low = _mm_set1_epi16(255), half = _mm_set1_epi16(128);
    int x = 0;
    for(; x+8<=count; x+=8)
    {
        const __m128i a = _mm_and_si128(_mm_loadu_si128((const __m128i*)(s+2*x)), low);
        if(_mm_testz_si128(a,a)) continue;
        const __m256i c = _mm256_loadu_si256((const __m256i*)(colors+x));
        const __m256i channels = _mm256_and_si256(c, rgb);
        const __m256i opacity = _mm256_srli_epi32(c, 24);
        __m128i op = _mm_packus_epi32(_mm256_castsi256_si128(opacity), _mm256_extracti128_si256(opacity,1));
        if(Faded) op = NoiseFactor8(NoiseFactor8(op,opacityFactor),fadeFactor);
        if(_mm_movemask_epi8(_mm_cmpeq_epi16(_mm_and_si128(a,op),low)) == 65535)
        {
            _mm256_storeu_si256((__m256i*)(dst+x),channels);
            continue;
        }
        const __m128i t = _mm_add_epi16(_mm_mullo_epi16(a,op),half);
        const __m128i v = _mm_srli_epi16(_mm_add_epi16(t,_mm_srli_epi16(t,8)),8);
        const __m256i k = _mm256_cvtepu16_epi32(v);
        const __m256i pair = _mm256_or_si256(k,_mm256_slli_epi32(k,16));
        const __m256i lo = _mm256_unpacklo_epi32(pair,pair), hi = _mm256_unpackhi_epi32(pair,pair);
        const __m256i d = _mm256_loadu_si256((const __m256i*)(dst+x));
        const __m256i p = _mm256_add_epi16(
            _mm256_mullo_epi16(_mm256_unpacklo_epi8(d,zero), _mm256_sub_epi16(whole,lo)),
            _mm256_mullo_epi16(_mm256_unpacklo_epi8(channels,zero), lo));
        const __m256i q = _mm256_add_epi16(
            _mm256_mullo_epi16(_mm256_unpackhi_epi8(d,zero), _mm256_sub_epi16(whole,hi)),
            _mm256_mullo_epi16(_mm256_unpackhi_epi8(channels,zero), hi));
        _mm256_storeu_si256((__m256i*)(dst+x), _mm256_packus_epi16(Over255(p),Over255(q)));
    }
    _mm256_zeroupper();
    return x;
}

#if defined(_M_X64)
// Repeated corner fills have a fixed local colour at every point,
// including holes that a later glyph may expose. Cache no coverage
// or video. A moving origin on the screen leaves this table valid.
static const DWORD* CornerColors(MOD_GRADIENT& g, int slot, int w, int h)
{
    const size_t area = size_t(w)*h;
    if(area<8192 || area>512*1024) return nullptr;
    using Key = std::array<DWORD,10>;
    const Key key = { DWORD(w),DWORD(h),DWORD(g.width),DWORD(g.height),DWORD(g.xoffset),g.fadalpha,
        (g.color[slot][0]&0xffffff) | DWORD(g.alpha[slot][0])<<24,
        (g.color[slot][1]&0xffffff) | DWORD(g.alpha[slot][1])<<24,
        (g.color[slot][2]&0xffffff) | DWORD(g.alpha[slot][2])<<24,
        (g.color[slot][3]&0xffffff) | DWORD(g.alpha[slot][3])<<24 };
    struct Cache
    {
        Key previous{}, cached{};
        std::unique_ptr<DWORD[]> pixels;
        size_t capacity = 0;
    };
    static thread_local Cache cache;
    if(cache.cached==key) return cache.pixels.get();
    if(cache.previous!=key)
    {
        cache.previous = key;
        return nullptr;
    }
    cache.cached = {};
    if(cache.capacity<area)
    {
        auto* next = new(std::nothrow) DWORD[area];
        if(!next) return nullptr;
        cache.pixels.reset(next);
        cache.capacity = area;
    }
    DWORD* dst = cache.pixels.get();
    vsfm::ParallelRows(h,w,[&](int first,int last) {
        BYTE full[512];
        memset(full,255,sizeof(full));
        for(int r=first; r<last; ++r)
            for(int x=0; x<w; x+=256)
                g.gradientRow(x,h-1-r,slot,min(256,w-x),full,dst+size_t(r)*w+x);
    },8,32768);
    cache.cached = key;
    return dst;
}
#endif

// The Win64 cross-cell kernel also handles fine noise. Other
// targets still evaluate four independent scalar samples there.
#if defined(_M_X64) && !defined(VMOD_SIMDE)
static constexpr double MinSpanScale = 0.5;
#else
static constexpr double MinSpanScale = 40;
#endif

bool vsfm::StillNoise::Draw(COverlayMixer& mix, MOD_GRADIENT& g, int slot, bool body)
{
    RasterizerNfo* const info = mix.Info;
    const int w = info->w, h = info->h;
    const MOD_NOISE& n = g.noise[slot];
    constexpr int limit = sizeof(void*) == 8 ? 4096*2304 : 2048*1152;
    const bool packed = vsfm::HasAVX2();
    // Use the same colour kernel as the uncached draw. The second
    // karaoke colour and hollow outlines are evaluated one pixel at a time.
    const bool span = body && info->Sung() && packed && n.scale >= MinSpanScale;
    if(n.speed != 0 || n.screen == 2 ||
       n.octaves < 1 || n.octaves > 6 || n.nstops < 2 || n.nstops > 8 ||
       info->mod_blendMode != BLEND_NORMAL || shares(info) || (double)w*h > limit || w*h < 8192 ||
       (!span && w*h>262144) ||
       !TryAcquireSRWLockExclusive(&lock)) return false;
    struct Release { SRWLOCK* m; ~Release() { ReleaseSRWLockExclusive(m); } } guard = {&lock};

    Signature key = {n,w,h,g.scrLeft,g.scrBottom,g.xoffset,g.clipDiff,
                     n.screen == 1 ? 0 : g.midX, n.screen == 1 ? 0 : g.midY, span};
    const ptrdiff_t step = (ptrdiff_t)2*info->overlayp;
    const byte* const base = body ? info->s : info->src;
    const auto coverage = [body](const byte* p) { return body ? int(p[0]) : p[1]-p[0]; };
    if(!sheet || !cached.Same(key))
    {
        // An animated offset or palette never pays for a frame allocation.
        if(!pending.Same(key)) { pending = key; return false; }
        int live = 0;
        for(int y=0; y<16; ++y)
        {
            const byte* s = base + step*((2*y+1)*h/32);
            for(int x=0; x<16; ++x) live += coverage(s+2*((2*x+1)*w/32)) > 0;
        }
        // A small repeated text mask need not fill most of its rectangle.
        // Avoid making a full sheet for sparse, screen-sized effects.
        if(live < (w*h<=262144 ? 40 : 192)) return false;
        if(!sheet || cached.w*cached.h != w*h)
        {
            sheet.reset();
            sheet.reset(new(std::nothrow) DWORD[(size_t)w*h]);
            if(!sheet) return false;
        }
        // Fill every cell, including holes. A different glyph or a new mask
        // may expose any of those pixels the next time this field is used.
        cached.w = 0;
        MOD_GRADIENT field = g;
        field.alphas[slot] = 0;
        field.fadalpha = 0;
        vsfm::DrawingRows(h,w,[&](int begin,int end) {
            if(!span)
            {
                for(int y=begin; y<end; ++y)
                    for(int x=0; x<w; ++x)
                        sheet[(size_t)y*w+x] = field.getmixcolor(x,h-1-y,slot);
                return;
            }
            BYTE full[2*256];
            memset(full,255,sizeof(full));
            for(int y=begin; y<end; ++y)
                for(int x=0; x<w; x+=256)
                    field.noiseRow(x,h-1-y,slot,min(256,w-x),full,sheet.get()+(size_t)y*w+x);
        },4,2048);
        cached = key;
    }

    const int opacity = 255-(g.alphas[slot]&255), fade = 255-g.fadalpha;
    const bool faded = opacity != 255 || fade != 255;
    const bool iso = s_isolated;
    vsfm::DrawingRows(h,w,[&](int begin,int end) {
        s_isolated = iso;
        for(int y=begin; y<end; ++y)
        {
            const DWORD* row = sheet.get()+(size_t)y*w;
            info->SaveVideoRow(y);
            const byte* s = base+step*y;
            DWORD* dst = (DWORD*)((char*)info->dst+(ptrdiff_t)info->pitch*y);
            const int done = !packed || !body ? 0 : faded ? MixNoisePixels<true>(dst,s,row,w,opacity,fade) :
                                                            MixNoisePixels(dst,s,row,w);
            for(int x=done; x<w; ++x)
            {
                const int k = coverage(s+2*x);
                if(k<=0) continue;
                const DWORD a = div_255_fast(div_255_fast((row[x]>>24)*opacity)*fade);
                mix.PixMix(dst+x,(row[x]&0xffffff)|(a<<24),(BYTE)k,BLEND_NORMAL);
            }
        }
    },4,2048);
    return true;
}
#endif

#ifdef __wasm_simd128__
// Each lane is in 0..255*255. Match Of255 at both rounding points,
// first for coverage times opacity, then for the four colour channels.
static inline v128_t Rounded255(v128_t x)
{
    const v128_t t = wasm_i16x8_add(x, wasm_i16x8_splat(128));
    return wasm_u16x8_shr(wasm_i16x8_add(t, wasm_u16x8_shr(t, 8)), 8);
}

// Keep two alternating channels in each word. The high byte of
// (x+128) + ((x+128)>>8) is the exact rounded quotient by 255.
static inline v128_t MixFour(v128_t dst, v128_t rgb, v128_t alpha)
{
    const v128_t mask = wasm_i16x8_splat(255);
    const auto rest = wasm_i16x8_sub(mask, alpha);
    const auto mix = [&](v128_t d, v128_t c) {
        const auto x = wasm_i16x8_add(wasm_i16x8_mul(d,rest),wasm_i16x8_mul(c,alpha));
        const auto y = wasm_i16x8_add(x,wasm_i16x8_splat(128));
        return wasm_i16x8_add(y,wasm_u16x8_shr(y,8));
    };
    const auto rb = mix(wasm_v128_and(dst,mask),wasm_v128_and(rgb,mask));
    const auto ga = mix(wasm_u16x8_shr(dst,8),wasm_u16x8_shr(rgb,8));
    return wasm_v128_or(wasm_u16x8_shr(rb,8),wasm_v128_andnot(ga,mask));
}

// Flat blending truncates the channel product before the two
// rounded opacity and source-over operations. Keep the exact same
// arithmetic for an immediate draw and a deferred mask replay.
template<MOD_BLEND Mode>
static inline v128_t MixFlatFour(v128_t p,v128_t alpha,v128_t solid)
{
    const auto m=wasm_i16x8_splat(255);
    auto product=[&](v128_t p,v128_t c) {
        if(Mode==BLEND_SCREEN) p=wasm_i16x8_sub(m,p);
        const auto t=wasm_i16x8_add(wasm_i16x8_mul(p,c),wasm_i16x8_splat(1));
        const auto q=wasm_u16x8_shr(wasm_i16x8_add(t,wasm_u16x8_shr(t,8)),8);
        return Mode==BLEND_SCREEN ? wasm_i16x8_sub(m,q) : q;
    };
    v128_t result;
    if(Mode==BLEND_DIFFERENCE)
        result=wasm_v128_or(wasm_u8x16_sub_sat(p,solid),wasm_u8x16_sub_sat(solid,p));
    else
    {
        const auto rb=product(wasm_v128_and(p,m),wasm_v128_and(solid,m));
        const auto ga=product(wasm_u16x8_shr(p,8),wasm_u16x8_shr(solid,8));
        result=wasm_v128_or(rb,wasm_i16x8_shl(ga,8));
    }
    return MixFour(p,wasm_v128_and(result,wasm_i32x4_splat(0xffffff)),alpha);
}

// This row always follows an observed fully opaque first body. Even
// on a pending-mask barrier or atlas overflow its destination has no
// video contribution, so shareAlpha cannot change the result.
template<bool Packed, MOD_BLEND Mode>
static void LocalBlendRow128(DWORD* dst,const BYTE* s,int x,int end,DWORD ink,bool body,bool high)
{
    const DWORD opacity=ink>>24;
    if(!opacity) return;
    if(Packed) ink=((ink&255)<<16) | (ink&0xff00) | ((ink>>16)&255);
    constexpr DWORD flip=Packed ? 0xff000000u : 0;
    const auto mask=wasm_i16x8_splat(255);
    const auto solid=wasm_i32x4_splat(Mode==BLEND_SCREEN ? ~ink : ink);
    const auto toggle=wasm_i32x4_splat(flip);
    for(;x+8<=end;x+=8)
    {
        // Always load a complete pair from its even address, including
        // the rightmost pixel of a full-outline body.
        const auto pair=wasm_v128_load(s+2*x);
        const auto lo=wasm_v128_and(pair,mask), hi=wasm_u16x8_shr(pair,8);
        const auto k=body ? (high ? hi : lo) : wasm_u16x8_sub_sat(hi,lo);
        if(!wasm_v128_any_true(k)) continue;
        const auto a=opacity==255 ? k : Rounded255(wasm_i16x8_mul(k,wasm_i16x8_splat(opacity)));
        auto apply=[&](int off,v128_t alpha) {
            const auto d=wasm_v128_xor(wasm_v128_load(dst+off),toggle);
            const auto b=MixFlatFour<Mode>(d,alpha,solid);
            wasm_v128_store(dst+off,wasm_v128_xor(b,toggle));
        };
        apply(x,wasm_i16x8_shuffle(a,a,0,0,1,1,2,2,3,3));
        apply(x+4,wasm_i16x8_shuffle(a,a,4,4,5,5,6,6,7,7));
    }
    for(;x<end;++x)
    {
        const int k=body ? s[2*x+int(high)] : int(s[2*x+1])-s[2*x];
        if(k<=0) continue;
        DWORD d=dst[x]^flip;
        const DWORD b=blendMixColor(&d,&ink,Mode);
        dst[x]=ColourOver(d,b,Of255(k*opacity))^flip;
    }
}

template<bool Packed = false>
static void PlainRow128(DWORD* dst, const byte* s, int x, int end, DWORD color, bool body)
{
    const DWORD opacity = color >> 24;
    if(!opacity || x >= end) return;
    const v128_t low = wasm_i16x8_splat(255);
    // RGBA has the reverse channel order and positive alpha. Replacing
    // (255-A) with A mixes the high byte towards 255 instead of zero.
    // Nearest division by 255 has no ties, so complementing is exact.
    if(Packed) color = ((color & 255)<<16) | (color & 0xff00) | ((color>>16)&255);
    const v128_t solid = wasm_i32x4_splat(Packed ? (color | 0xff000000u) : (color & 0xffffff));
    const auto cover = [=](v128_t v) {
        const v128_t in = wasm_v128_and(v, low);
        return body ? in : wasm_u16x8_sub_sat(wasm_u16x8_shr(v, 8), in);
    };
    const auto blend = [=](int x, v128_t k) {
        if(!wasm_v128_any_true(k)) return;
        if(opacity == 255 && wasm_i16x8_all_true(wasm_i16x8_eq(k, low)))
        {
            wasm_v128_store(dst+x, solid);
            wasm_v128_store(dst+x+4, solid);
            return;
        }
        const v128_t a = opacity == 255 ? k : Rounded255(wasm_i16x8_mul(k, wasm_i16x8_splat(opacity)));
        const v128_t d = wasm_v128_load(dst+x);
        const v128_t e = wasm_v128_load(dst+x+4);
        const auto p = MixFour(d,solid,wasm_i16x8_shuffle(a,a,0,0,1,1,2,2,3,3));
        const auto q = MixFour(e,solid,wasm_i16x8_shuffle(a,a,4,4,5,5,6,6,7,7));
        wasm_v128_store(dst+x,p);
        wasm_v128_store(dst+x+4,q);
    };
    // A rotated word or a wide blur can leave long empty runs. Skip
    // 32 pixels together before testing or reading their destination.
    for(; x+32 <= end; x+=32)
    {
        const byte* src = s+2*x;
        const auto a = cover(wasm_v128_load(src)), b = cover(wasm_v128_load(src+16));
        const auto c = cover(wasm_v128_load(src+32)), d = cover(wasm_v128_load(src+48));
        if(!wasm_v128_any_true(wasm_v128_or(wasm_v128_or(a,b),wasm_v128_or(c,d)))) continue;
        blend(x,a); blend(x+8,b); blend(x+16,c); blend(x+24,d);
    }
    for(; x+8 <= end; x+=8) blend(x,cover(wasm_v128_load(s+2*x)));
    for(; x < end; ++x)
    {
        const int k = body ? s[2*x] : s[2*x+1] - s[2*x];
        if(k > 0)
        {
            constexpr DWORD flip = Packed ? 0xff000000u : 0;
            dst[x] = ColourOver(dst[x]^flip, color, Of255(k*opacity))^flip;
        }
    }
}
#endif

#ifdef VMOD_PLAIN_BATCH
#ifndef __EMSCRIPTEN__
static void VideoRow(vmod::FrameBackup* backup, int y, int x, int w, DWORD* dst, const byte* s,
                     int split, DWORD a, DWORD b, bool body);
#endif

#ifdef __EMSCRIPTEN__
static bool WaitingForGlow();
PlainBatch::PlainBatch(const SubPicDesc& spd, bool enable, bool waitForMask)
#else
void PlainBatch::Commit()
{
    if(active != this) return;
    backup = nullptr;
    Finish();
}

void PlainBatch::Start(const SubPicDesc& spd, bool enable)
#endif
{
    if(active) active->Finish();
#ifdef __EMSCRIPTEN__
    packedTarget = spd.packed;
    if(waitForMask) return; // BeginMatte either activates this batch or clears the target
    if(enable && spd.bpp==32 && spd.pitch==4*spd.w && (BlendShare()
#ifdef VMOD_WEB_HELPERS
       || vsfm::WebWorkers().Capacity()>1
#endif
       )) active = this;
    else if(packedTarget) packedTarget->Clear();
#else
    if(!enable || spd.bpp!=32 || spd.pitch!=4*spd.w) return;
#ifdef VMOD_NATIVE_REGION
    region = spd.regionPass;
    deferredOverlay = spd.overlayBatch==this;
#endif
    backup = spd.backup;
    surface = spd.bits;
    if(surface && vsfm::HasAVX2()) active = this;
#endif
}

PlainBatch::~PlainBatch()
{
    // An exception discards the whole frame, including any borrowed masks.
    if(active == this) active = nullptr;
}

#ifdef __EMSCRIPTEN__
void PlainBatch::BeginMatte(const Rasterizer::GroupLayer& layer, CRect box)
{
    if(!active && packedTarget && BlendShare() && !PictureRead() &&
       !WaitingForGlow() && (layer.ranges || box.IsRectEmpty() ||
          int64_t(box.Width())*box.Height()<=256*1024))
    {
        active = this;
        matte = &layer;
        matteBox = box;
    }
    else if(packedTarget) packedTarget->Clear();
}

// Always return frame coordinates. A small drawing may be below the
// convex converter threshold. In that case keep all its actual samples.
vsfm::RimRow PlainBatch::MatteRow(int y) const
{
    if(y<matteBox.top || y>=matteBox.bottom) return {};
    if(!matte->ranges)
    {
        const uint16_t a=uint16_t(matteBox.left), b=uint16_t(matteBox.right);
        return {a,b,b,b};
    }
    if(unsigned(y-matte->y)>=unsigned(matte->ranges->h)) return {};
    const auto& row=matte->ranges->rows[y-matte->y];
    if(row.lo>=row.hi) return {};
    auto clip=[&](int x) { return uint16_t(max(int(matteBox.left),min(int(matteBox.right),matte->x+x))); };
    return {clip(row.lo),clip(row.left),clip(row.right),clip(row.hi)};
}

bool PlainBatch::AddMatte(const RasterizerNfo& info, COverlayGetter& getter)
{
    const auto& g=info.mod_grad;
    if(!matte || !pristine || !count || count>=Limit-1 || !BlendShare() ||
       g.matteBits!=matte->bits || g.matteChan || g.matteCard || g.maskOn!=2 ||
       info.fw!=matte->w || info.fh!=matte->h || g.matteW!=info.fw || g.matteH!=info.fh ||
       info.fbits==matte->bits || info.pitch!=info.fw*4 ||
       info.fx<0 || info.fy<0 || info.w>info.fw-info.fx || info.h>info.fh-info.fy ||
       int64_t(g.scrLeft)+g.xoffset!=info.fx ||
       int64_t(g.scrBottom)-g.clipDiff-(info.h-1)!=info.fy ||
       !SolidBase(info.fw,info.fh)) return false;
    auto* masked=dynamic_cast<COverlayMasked*>(&getter);
    DWORD ink;
    const int split=info.Sung();
    if(!masked || (split && split!=info.w) || !masked->FlatInk(!split,ink)) return false;
    // Match the original double/truncation for every possible stored alpha.
    // The alpha used by the shader is unassociated, in the range [0,255].
    for(int k=0;k<256;++k)
    {
        const DWORD q=DWORD(g.maskLevel(k/255.0)*256);
        const DWORD a=ink>>24;
        if((a*q>>8)!=(a*(k+(k==255))>>8)) return false;
    }
    if(!(ink>>24) || matteBox.IsRectEmpty()) return true;
    const int at=2*(info.yo*info.overlayp+info.xo);
    pieces[count++]={{0,info.fx,info.fy,info.w,info.h,at,MaskedBody,ink,0,true},
                     info.src,info.dst,info.pitch/4,2*info.overlayp,nullptr,info.xo};
    hasMatte=true;
    top=min(top,info.fy);
    bottom=max(bottom,info.fy+info.h);
    pixels+=int64_t(info.w)*info.h;
    return true;
}

template<bool Packed, bool Strip>
void PlainBatch::Rows(int first, int last, int from, int until, DWORD* strip) const
#else
void PlainBatch::Rows(int first, int last, int from, int until) const
#endif
{
    for(int i=0; i<count; ++i)
    {
        const auto& p = pieces[i];
#ifdef __EMSCRIPTEN__
        const int a = max(0,from-p.left), b = min(p.w,until-p.left);
        if(b<=a) continue;
#endif
        const int end = min(last-p.top,p.h);
        for(int y=max(first-p.top,0); y<end; ++y)
        {
            DWORD* dst = p.dst + ptrdiff_t(y)*p.pitch;
#ifdef VMOD_NATIVE_REGION
            if(!p.coverage)
            {
                std::fill_n(dst,p.w,p.first&0xffffff);
                continue;
            }
#elif defined(__EMSCRIPTEN__)
            if(Strip) dst=strip+ptrdiff_t(p.top+y-first)*p.pitch+p.left;
#endif
            const BYTE* s = p.coverage + ptrdiff_t(y)*p.step;
#ifdef __EMSCRIPTEN__
            if(p.split==MaskedBody)
            {
                // BeforeWrite, Tiles, a packet overflow or a later effect
                // must all replay the exact same ordered operation.
                const int sy=p.top+y;
                const auto row=MatteRow(sy);
                if(row.lo>=row.hi) continue;
                const auto* raw=matte->bits+size_t(sy)*matte->w+p.left;
                const DWORD c=p.first;
                const DWORD rgb=Packed ? ((c&255)<<16) | (c&0xff00) | ((c>>16)&255) : c;
                constexpr DWORD flip=Packed ? 0xff000000u : 0;
                row.paint(p.left,a,b,[&](int x,int z) {
                    for(;x<z;++x)
                    {
                        const int level=255-(raw[x]>>24);
                        const int alpha=((c>>24)*(level+(level==255)))>>8;
                        if(alpha) dst[x]=ColourOver(dst[x]^flip,rgb,Of255(s[2*x]*alpha))^flip;
                    }
                });
                const int lo=max(a,int(row.left)-p.left), hi=min(b,int(row.right)-p.left);
                if(lo<hi) PlainRow128<Packed>(dst,s,lo,hi,c,true);
                continue;
            }
            if(p.split<=-2)
            {
                const bool high=(p.offset&1)!=0;
                if(p.split==-2) LocalBlendRow128<Packed,BLEND_DIFFERENCE>(dst,s-high,a,b,p.first,p.body,high);
                else if(p.split==-3) LocalBlendRow128<Packed,BLEND_SCREEN>(dst,s-high,a,b,p.first,p.body,high);
                else LocalBlendRow128<Packed,BLEND_MULTIPLY>(dst,s-high,a,b,p.first,p.body,high);
                continue;
            }
            if(p.split<0)
            {
                // The packet can overflow, or a later mixer may force
                // pending rows to be consumed before the mask changes.
                PlainRow128<Packed>(dst,s,a,b,rowColors[p.first+y],true);
                continue;
            }
            auto draw = [&](int x, int z) {
                if(p.split>x) PlainRow128<Packed>(dst,s,x,min(z,p.split),p.first,p.body);
                if(p.split<z) PlainRow128<Packed>(dst,s,max(x,p.split),z,p.second,p.body);
            };
            if(p.rim) p.rim[y].paint(p.origin,a,b,draw);
            else draw(a,b);
#else
            if(p.rim)
                p.rim[y].paint(p.origin,0,p.w,[&](int x, int z) {
                    const int split = max(0,min(z,p.split)-x);
                    VideoRow(backup,p.top+y,p.left+x,z-x,dst+x,s+2*x,split,p.first,p.second,false);
                });
            else VideoRow(backup,p.top+y,p.left,p.w,dst,s,p.split,p.first,p.second,p.body);
#endif
        }
    }
}

#if defined(VMOD_NATIVE_REGION) || defined(__EMSCRIPTEN__)
static bool WaitingForGlow();

bool PlainBatch::Solids(const SubPicDesc& spd, CRect& box, const SolidBody* bodies, size_t n)
{
    // Leave medium runs in order beside the other pending masks. A
    // full background and the final region conversion can then share
    // the same pass over the private frame. Keep large runs in bins.
#ifdef __EMSCRIPTEN__
    // Each full queue flushes in order below. The native binning threshold
    // must not switch a packed frame to a full CPU upload for the next item.
    if(!packedTarget || !packedTarget->atlas || WaitingForGlow()) return false;
#else
#ifdef VSFM_DISABLE_MEDIUM_RUNS
    constexpr int SolidLimit = 32;
#else
    constexpr int SolidLimit = 1024;
#endif
    if(backup || surface!=spd.bits || WaitingForGlow()) return false;
    // Keep a large run in bins if it could force a flush.
    if(region ? n>SolidLimit : !deferredOverlay || !pristine || n>=size_t(capacity-count)) return false;
#endif
    for(size_t i=0; i<n; ++i)
    {
        const CRect& c=bodies[i].clip;
        if(c.left<0 || c.top<0 || c.right>spd.w || c.bottom>spd.h) return false;
    }
    // The masks stay borrowed until Finish or the next BeforeWrite.
    for(size_t i=0; i<n; ++i)
    {
        const auto& b=bodies[i];
        int x, y, w, h;
        const auto* mask=b.word->Coverage(b.at.x,b.at.y,w,h,x,y);
        if(!mask) continue;
        const CRect r=b.clip & CRect(x,y,x+w,y+h);
        if(r.IsRectEmpty()) continue;
        box |= r;
        if(!(b.color>>24)) continue;
        const int ox=r.left-x, oy=r.top-y;
#ifdef __EMSCRIPTEN__
        // The atlas and the phase cache require a real mask and a stable
        // identity, including for a solid background and for clipped words.
        uint64_t& id=b.word->CoverageID();
        if(!id) id=vsfm::WebMasks::NewId();
        const int offset=2*(oy*w+ox);
        auto* dst=static_cast<DWORD*>(spd.bits)+ptrdiff_t(r.top)*spd.w+r.left;
        pieces[count++]={{id,int(r.left),int(r.top),r.Width(),r.Height(),offset,r.Width(),b.color,0,true},
                         mask+offset,dst,spd.w,2*w,nullptr,ox};
#else
        const bool solid=(b.color>>24)==255 && b.word->FullBody(ox,oy,r.Width(),r.Height());
        const BYTE* src=solid ? nullptr : mask+2*(size_t(oy)*w+ox);
        auto* dst=static_cast<DWORD*>(spd.bits)+ptrdiff_t(r.top)*spd.w+r.left;
        pieces[count++]={{0,int(r.left),int(r.top),r.Width(),r.Height(),0,r.Width(),b.color,0,true},
                         src,dst,spd.w,2*w,nullptr,ox};
#endif
        top=min(top,int(r.top));
        bottom=max(bottom,int(r.bottom));
        pixels+=int64_t(r.Width())*r.Height();
        if(count==capacity) Flush();
    }
    return true;
}

#endif

#ifdef VMOD_NATIVE_REGION
void PlainBatch::StartOverlay(const SubPicDesc& spd, size_t lines)
{
    Start(spd,true);
    if(active!=this || !deferredOverlay || lines<Limit || lines>=Extended) return;
    overflow.reset(new(std::nothrow) Piece[Extended]);
    if(overflow)
    {
        pieces=overflow.get();
        capacity=Extended;
    }
}

// No destination is lent to the renderer. After all errors have been
// checked, a pristine opaque batch can produce the final overlay directly.
// An intervening flush or mask invalidation always consumes the batch on
// the original private surface and revokes this path.
bool PlainBatch::CommitOpaque(const SubPicDesc& spd, SubPicDesc::RegionPass& pass, void* output)
{
    if(active!=this || !deferredOverlay || !pristine || !count || region || backup ||
       !output || spd.overlayBatch!=this || spd.regionPass || spd.backup ||
       surface!=spd.bits || pass.frame!=surface || pass.width!=spd.w || pass.height!=spd.h)
        return false;
    const auto& first=pieces[0];
    if(first.coverage || first.left || first.top || first.w!=spd.w || first.h!=spd.h ||
       (first.first>>24)!=255) return false;
    const auto* src=static_cast<const DWORD*>(surface);
    int start=spd.h, end=0;
    for(int i=0;i<count;++i)
    {
        const auto& p=pieces[i];
        if(p.left<0 || p.top<0 || p.w<=0 || p.h<=0 || p.pitch!=spd.w ||
           p.w>spd.w-p.left || p.h>spd.h-p.top ||
           p.dst!=src+size_t(p.top)*spd.w+p.left) return false;
        if(i)
        {
            start=min(start,p.top);
            end=max(end,p.top+p.h);
        }
    }

    // The same non-allocating row operations as the video commit. Only
    // this point can redirect a piece. All masks are still borrowed.
    active=nullptr;
    pass.frame=static_cast<uint32_t*>(output);
    pass.straight=false; // source-over on an opaque base stays opaque
    for(int i=0;i<count;++i)
    {
        auto& p=pieces[i];
        p.dst=static_cast<DWORD*>(output)+size_t(p.top)*spd.w+p.left;
    }
    // Bands outside every foreground piece only need the final base colour.
    const DWORD c=first.first;
    const DWORD base=pass.rgba ? (c&0xff00ff00u) | ((c&255)<<16) | ((c>>16)&255) : c;
    vsfm::DrawingRows(spd.h,1,[&](int a,int b) {
        if(b<=start || a>=end)
        {
            std::fill_n(pass.frame+size_t(a)*spd.w,size_t(b-a)*spd.w,base);
            return;
        }
        Rows(a,b);
        pass.Convert(a,b);
    },16,0);
    Clear();
    return true;
}

// Only the last, complete private surface may be returned in caller
// format. Each band finishes all ordered blends before in-place conversion.
void PlainBatch::FinishRegion(const SubPicDesc& spd, const CRect& box)
{
    if(active!=this) return;
    if(!region || backup || !count || surface!=spd.bits || region->frame!=spd.bits ||
       region->width!=spd.w || region->height!=spd.h)
        return Finish();
    const int w=box.Width(), h=box.Height();
    if(box!=CRect(0,0,spd.w,spd.h))
    {
        // Never relocate an earlier blend or a borrowed video surface.
        // Only a single untouched batch with a proven final rectangle
        // can write its rows using the returned pitch from the outset.
        if(!pristine || !region->intervals.empty() || region->ready ||
           box.left<0 || box.top<0 || box.right>spd.w || box.bottom>spd.h ||
           w<=0 || h<=0 || size_t(w)*h<=1024*1024)
            return Finish();
        for(int i=0; i<count; ++i)
        {
            const auto& p=pieces[i];
            if(p.left<box.left || p.top<box.top || p.w<=0 || p.h<=0 ||
               p.w>box.right-p.left || p.h>box.bottom-p.top || p.pitch!=spd.w ||
               p.dst!=static_cast<DWORD*>(spd.bits)+size_t(p.top)*spd.w+p.left)
                return Finish();
        }
        for(int i=0; i<count; ++i)
        {
            auto& p=pieces[i];
            p.left-=box.left;
            p.top-=box.top;
            p.pitch=w;
            p.dst=static_cast<DWORD*>(spd.bits)+size_t(p.top)*w+p.left;
        }
        region->packed=box;
    }
    active=nullptr;
    const auto& first=pieces[0];
    const bool opaque=!first.coverage && !first.left && !first.top && first.w==w && first.h==h;
    const bool clear=region->dirty && !opaque;
    vsfm::DrawingRows(h,1,[&](int a,int b) {
        if(clear) std::fill_n(region->frame+size_t(a)*w,size_t(b-a)*w,0xff000000u);
        Rows(a,b);
        region->Convert(a,b,w);
    },16,0);
    region->dirty=false;
    region->ready=true;
    Clear();
}
#endif

void PlainBatch::Clear()
{
#ifdef __EMSCRIPTEN__
    colorCount = 0;
    hasMatte = false;
#endif
#if defined(__EMSCRIPTEN__) || defined(VMOD_NATIVE_REGION)
    pristine = false;
#endif
    count = bottom = 0;
    top = INT_MAX;
    pixels = 0;
}

// A second subpixel placement can reuse or replace the same mask between
// the shadow and its body. Consume pending masks synchronously before
// either a write or a free. This also works from a rasterizer destructor.
void PlainBatch::BeforeWrite()
{
#if defined(__EMSCRIPTEN__) && defined(VMOD_ACCEL)
    Rasterizer::WebBlurRun::Replay();
#endif
    if(active && active->count)
    {
#ifdef VMOD_NATIVE_REGION
        if(active->region) active->region->Clear(true);
#elif defined(__EMSCRIPTEN__)
        if(active->packedTarget) active->packedTarget->Clear(true);
#endif
        active->Rows(active->top,active->bottom);
        active->Clear();
    }
}

bool PlainBatch::Add(const RasterizerNfo& info, bool body, DWORD first, DWORD second, uint64_t* id, bool full,
                     const vsfm::RimRow* rim)
{
    uint64_t mask = 0;
#ifdef __EMSCRIPTEN__
    if(!id) return false;
    if(!*id) *id = vsfm::WebMasks::NewId();
    mask = *id;
#else
    // A transparent overlay has no caller-owned pixels to back up.
    // Restrict both paths to the original surface. For a video frame
    // prepare the rollback log before lending rows to the pool.
    if(surface!=info.fbits || info.mod_grad.maskOn || info.mod_grad.borders || shares(&info) ||
       info.fx<0 || info.fy<0 || info.w>info.fw-info.fx || info.h>info.fh-info.fy ||
       (backup && !backup->Prepare(info.fbits))) return false;
#endif
    const BYTE* src = body ? info.s : info.src;
    const int at = 2*(info.yo*info.overlayp+info.xo)+int(src-info.src);
    const int split=info.Sung();
#ifdef VMOD_NATIVE_REGION
    if(full && (region || deferredOverlay) && !backup && (split==0 || split==info.w || first==second))
    {
        const DWORD c=split ? first : second;
        if((c>>24)==255) { src=nullptr; first=c; }
    }
#endif
    pieces[count++] = {{mask,info.fx,info.fy,info.w,info.h,at,split,first,second,body},
                       src,info.dst,info.pitch/4,2*info.overlayp,rim,info.xo};
    top = min(top,info.fy);
    bottom = max(bottom,info.fy+info.h);
    pixels += int64_t(info.w)*info.h;
#ifdef __EMSCRIPTEN__
    // Flushing a full queue loses the direct RGBA and tile paths. Extend
    // pristine WebGPU overlays or batches with an opaque first mask.
    // The normal lifetime barriers still consume borrowed masks before use
    // of any other mixer or a write to their backing storage.
    if(count == 768 && (!packedTarget || !packedTarget->atlas)) Flush();
    if(count == 1536 && !(pristine && packedTarget && packedTarget->atlas &&
       packedTarget->layers && pixels <= int64_t(info.fw)*info.fh*2)) Flush();
    if(count == CacheLimit && !(pristine && packedTarget && BlendShare() &&
       size_t(info.fw)*info.fh>=128*1024 && (packedTarget->atlas || SolidBase(info.fw,info.fh)))) Flush();
#endif
    if(count == capacity) Flush();
    return true;
}

#ifdef __EMSCRIPTEN__
// A colour change (including a moving karaoke split) often changes a few
// columns of a long, otherwise identical run. Keep one private composite.
// Only reuse it over transparent black, and replay *all* overlapping pieces
// in order inside the changed interval. Nothing here retains borrowed data.
bool PlainBatch::Reuse(int packedHeight) const
{
    if(hasMatte) return false;
    if(PictureRead()) return false;
    if(colorCount) return false;
    if(!count || count>CacheLimit || pixels < 8192 || !BlendShare()) return false;
    struct Saved
    {
        Paint paint[CacheLimit];
        std::unique_ptr<DWORD[]> image;
        int count = 0, capacity = 0;
        bool valid = false, packed = false;
    };
    static thread_local Saved saved;
    int left = INT_MAX, right = 0, from = INT_MAX, until = 0;
    const bool packed = packedHeight>0;
    bool same = saved.count==count && saved.packed==packed;
    saved.packed = packed;
    const int pitch = pieces[0].pitch;
    DWORD* frame = pieces[0].dst - ptrdiff_t(pieces[0].top)*pitch - pieces[0].left;
    for(int i=0; i<count; ++i)
    {
        const auto& p = pieces[i];
        if(p.pitch!=pitch || p.dst!=frame+ptrdiff_t(p.top)*pitch+p.left) return false;
        left = min(left,p.left);
        right = max(right,p.left+p.w);
        const Paint& q = saved.paint[i];
        same = same && p.mask==q.mask && p.body==q.body && p.offset==q.offset &&
               p.left==q.left && p.top==q.top && p.w==q.w && p.h==q.h;
        if(!same) continue;
        auto change = [&](int a, int b, DWORD prior, DWORD current) {
            if(a<b && prior!=current)
            {
                from = min(from,p.left+a);
                until = max(until,p.left+b);
            }
        };
        change(0,min(q.split,p.split),q.first,p.first);
        change(q.split,p.split,q.second,p.first);
        change(p.split,q.split,q.first,p.second);
        change(max(q.split,p.split),p.w,q.second,p.second);
    }
    saved.count = count;
    for(int i=0; i<count; ++i) saved.paint[i] = pieces[i];
    const bool reuse = same && saved.valid;
    saved.valid = false;
    const int w = right-left, n = w*(bottom-top);
    if(!same || n>256*1024 || n>pixels || (from<=left && until>=right)) return false;
    if(packed)
    {
        if(left || top || right!=pitch || bottom!=packedHeight) return false;
    }
    else
    {
        // A partial flush or another drawing path may already have painted
        // underneath this run. Check the entire rectangle, including holes.
        v128_t all = wasm_i32x4_splat(0xff000000), any = all;
        for(int y=top; y<bottom; ++y)
        {
            const DWORD* row = frame+ptrdiff_t(y)*pitch;
            int x = left;
            for(; x+4<=right; x+=4)
            {
                const auto v = wasm_v128_load(row+x);
                all = wasm_v128_and(all,v);
                any = wasm_v128_or(any,v);
            }
            for(; x<right; ++x) if(row[x]!=0xff000000u) return false;
        }
        if(wasm_v128_any_true(wasm_v128_xor(all,any))) return false;
    }
    if(!reuse)
    {
        if(n>saved.capacity)
        {
            const int capacity = (n+16383)&~16383;
            auto* next = new(std::nothrow) DWORD[capacity];
            if(!next) return false;
            saved.image.reset(next);
            saved.capacity = capacity;
        }
        from = left;
        until = right;
    }
    else if(from>until) from = until = right;
    if(from<until)
    {
        if(packed)
        {
            for(int y=top; y<bottom; ++y)
                std::memset(frame+ptrdiff_t(y)*pitch+from,0,4*(until-from));
            Rows<true>(top,bottom,from,until);
        }
        else Rows(top,bottom,from,until);
    }
    for(int y=top; y<bottom; ++y)
    {
        DWORD* dst = frame+ptrdiff_t(y)*pitch+left;
        DWORD* src = saved.image.get()+(y-top)*w;
        if(from>left) memcpy(dst,src,4*(from-left));
        if(from<until) memcpy(src+(from-left),dst+(from-left),4*(until-from));
        if(until<right) memcpy(dst+(until-left),src+(until-left),4*(right-until));
    }
    saved.valid = true;
    return true;
}

#endif

#ifdef __EMSCRIPTEN__
// Gather each borrowed RG8 mask once, even when a later paint reuses
// it after other shadows or glyphs. A narrow clipped run need not have
// the pitch of the widest line. Keep the draw records in script order.
bool PlainBatch::Stream(DWORD* out, int w, int h, bool& stroke) const
{
    constexpr int Max=48, Bands=64, Ops=4+Bands*4;
    if(count>Max || !count || h>Bands*32 || w>4096 || w*h<8192 ||
       pixels<16384 || colorCount || hasMatte) return false;
    const int prefix=Ops+12*count;
    struct Group {
        uint64_t mask;
        int pitch,x,y,r,b;
        unsigned start;
    };
    struct History {
        Group group[Max];
        int count, paints;
        uint64_t serial;
    };
    static thread_local History last{};
    Group g[Max];
    const BYTE* data[Max];
    int index[Max], n=0;
    for(int i=0;i<count;++i)
    {
        const auto& p=pieces[i];
        if(!p.coverage || !p.mask || p.rim || p.step<=0 || (p.step&1) ||
           p.split<0 || p.offset<0 || p.w<=0 || p.h<=0) return false;
        const int x=(p.offset%p.step)/2, y=p.offset/p.step;
        if(x+p.w>p.step/2) return false;
        const BYTE* base=p.coverage-p.offset;
        int j=0;
        for(;j<n;++j) if(g[j].mask==p.mask && g[j].pitch==p.step && data[j]==base) break;
        index[i]=j;
        if(j==n)
        {
            g[n]={p.mask,p.step,x,y,x+p.w,y+p.h,0};
            data[n++]=base;
        }
        else
        {
            auto& a=g[j];
            a.x=min(a.x,x); a.r=max(a.r,x+p.w);
            a.y=min(a.y,y); a.b=max(a.b,y+p.h);
        }
    }
    size_t size=prefix;
#ifdef VSFM_WEB_STROKE
    const vsfm::WebStroke::Slot* jobs[Max]={};
    unsigned lines=0, extra=0;
    for(int i=0;i<n;++i)
        if((jobs[i]=vsfm::WebStroke::Find(data[i])))
        {
            const auto& a=g[i];
            const auto& job=*jobs[i];
            if(a.pitch!=2*job.w || a.r>job.w || a.b>job.h) return false;
            lines+=job.h;
            extra+=job.Pitch()*job.h/2;
            size+=job.data.size()+4*job.h;
        }
    if(lines>4096 || extra>4*1024*1024 || size>size_t(w)*h) return false;
    stroke=lines!=0;
#endif
    bool same=n==last.count && count==last.paints;
    for(int i=0;i<n;++i)
    {
        auto& a=g[i];
        const auto& b=last.group[i];
        same=same && a.mask==b.mask && a.pitch==b.pitch &&
             a.x==b.x && a.y==b.y && a.r==b.r && a.b==b.b;
#ifdef VSFM_WEB_STROKE
        if(jobs[i]) continue;
#endif
        a.start=unsigned(size*2);
        size+=(size_t(a.r-a.x)*(a.b-a.y)+1)/2;
        if(size>size_t(w)*h) return false;
    }
#ifdef VSFM_WEB_STROKE
    if(stroke)
    {
        unsigned at=prefix, base=prefix+4*lines, cursor=unsigned(size);
        // WGSL reads one row descriptor per workgroup. Scratch starts
        // beyond all immutable words and is disjoint for every row.
        for(int i=0;i<n;++i) if(jobs[i])
        {
            const auto& job=*jobs[i];
            auto& a=g[i];
            a.x=a.y=0; a.r=job.Pitch(); a.b=job.h;
            a.start=2*cursor;
            std::memcpy(out+base,job.data.data(),4*job.data.size());
            for(int y=0;y<job.h;++y)
            {
                out[at++]=base;
                out[at++]=cursor;
                out[at++]=job.Pitch()|(job.h<<16);
                out[at++]=unsigned(y)|(job.ry<<16);
                cursor+=job.Pitch()/2;
            }
            base+=unsigned(job.data.size());
        }
    }
#endif
    auto* info=reinterpret_cast<int32_t*>(out);
    for(int i=0;i<Bands;++i)
    {
        auto* band=info+4+i*4;
        band[0]=count; band[1]=0; band[2]=w; band[3]=0;
    }
    for(int i=0;i<count;++i)
    {
        const auto& p=pieces[i];
        const auto& a=g[index[i]];
        const int x=(p.offset%p.step)/2-a.x, y=p.offset/p.step-a.y;
        auto* op=info+Ops+12*i;
        op[0]=p.left; op[1]=p.top; op[2]=p.w; op[3]=p.h;
        op[4]=int(a.start)+y*(a.r-a.x)+x; op[5]=a.r-a.x;
        op[6]=p.body ? (p.offset&1) : 2; op[7]=p.split;
        op[8]=int32_t(p.first); op[9]=int32_t(p.second);
        op[10]=op[11]=0;
        for(int b=p.top/32;b<=(p.top+p.h-1)/32;++b)
        {
            auto* band=info+4+4*b;
            band[0]=min(band[0],i); band[1]=i+1;
            band[2]=min(band[2],p.left); band[3]=max(band[3],p.left+p.w);
        }
    }
    for(int i=0;i<n;++i)
    {
        const auto& a=g[i];
#ifdef VSFM_WEB_STROKE
        if(jobs[i]) continue;
#endif
        const auto* p=data[i]+size_t(a.y)*a.pitch+2*a.x;
        auto* dst=reinterpret_cast<BYTE*>(out)+2*a.start;
        const int width=2*(a.r-a.x);
        if(width==a.pitch) std::memcpy(dst,p,size_t(width)*(a.b-a.y));
        else for(int j=0;j<a.b-a.y;++j)
            std::memcpy(dst+j*width,p+size_t(j)*a.pitch,width);
        if(((a.r-a.x)*(a.b-a.y))&1) std::memset(dst+width*(a.b-a.y),0,2);
    }
#ifdef VSFM_WEB_STROKE
    if(stroke)
    {
        out[0]=DWORD(size); out[1]=prefix;
        out[2]=lines; out[3]=extra;
        return true;
    }
#endif
    if(!same)
    {
        last.serial=vsfm::WebMasks::NewId();
        last.count=n;
        last.paints=count;
        std::copy_n(g,n,last.group);
    }
    out[0]=DWORD(size); out[1]=prefix;
    out[2]=DWORD(last.serial); out[3]=DWORD(last.serial>>32);
    return true;
}
#endif

// An intervening direct draw or a full queue is a barrier. Preserve
// the ability to batch subsequent pieces after this one is consumed.
void PlainBatch::Flush()
{
#if defined(__EMSCRIPTEN__) && defined(VMOD_ACCEL)
    Rasterizer::WebBlurRun::Replay();
#endif
#ifdef VMOD_NATIVE_REGION
    pristine = false;
    if(region) region->Clear();
#endif
#ifdef __EMSCRIPTEN__
    pristine = false;
    if(packedTarget) packedTarget->Clear();
#endif
    if(active!=this || !count) return;
    Finish();
    active=this;
}

#ifdef __EMSCRIPTEN__
// A presentation-only region can carry the two coverage bytes once per
// mask. The fragment program replays the same ordered integer blends.
// Divide the target into 32-row intervals to limit the per-pixel loop.
bool PlainBatch::Masks(DWORD* out, int w, int h) const
{
    if(colorCount) return false;
    constexpr int Bands=64, Max=48;
    if(count>Max || h>Bands*32 || w>4096 || w*h<16384 || pixels<49152) return false;
    constexpr unsigned Prefix=4+4*Bands+12*Max;
    auto* info = reinterpret_cast<int32_t*>(out);
    auto* bands=info+4;
    auto* ops=bands+4*Bands;
    for(int b=0;b<Bands;++b)
    {
        bands[4*b]=count;
        bands[4*b+1]=0;
        bands[4*b+2]=w;
        bands[4*b+3]=0;
    }
    struct Group
    {
        const BYTE* start;
        int pitch, x, y, width, height;
    } groups[Max];
    int n=0, width=0, height=0;
    for(int i=0; i<count;)
    {
        const auto& p=pieces[i];
        if(p.offset<0 || !p.step || !p.mask) return false;
        int l=p.step/2, t=INT_MAX, r=0, b=0;
        int j=i;
        for(;j<count && pieces[j].mask==p.mask;++j)
        {
            const auto& q=pieces[j];
            // A rim may omit the full and empty parts of its mask.
            // Only Rows can consume these strips without materializing
            // both planes. Never copy their unspecified bytes to GL.
            if(q.rim || q.step!=p.step || q.offset<0 || q.coverage-q.offset!=p.coverage-p.offset) return false;
            const int x=(q.offset%p.step)/2, y=q.offset/p.step;
            if(q.w>p.step/2-x) return false;
            l=min(l,x); r=max(r,x+q.w);
            t=min(t,y); b=max(b,y+q.h);
        }
        for(;i<j;++i)
        {
            const auto& q=pieces[i];
            auto* op=ops+12*i;
            op[0]=q.left; op[1]=q.top; op[2]=q.w; op[3]=q.h;
            op[4]=(q.offset%q.step)/2-l-q.left;
            op[5]=q.offset/q.step-t+height-q.top;
            op[6]=q.body ? (q.offset&1) : 2;
            op[7]=q.split;
            op[8]=int32_t(q.first); op[9]=int32_t(q.second);
            op[10]=op[11]=0;
            for(int k=q.top/32;k<=(q.top+q.h-1)/32;++k)
            {
                int32_t* band=bands+4*k;
                band[0]=min(band[0],i); band[1]=i+1;
                band[2]=min(band[2],q.left); band[3]=max(band[3],q.left+q.w);
            }
        }
        groups[n++]={p.coverage-p.offset,p.step,l,t,r-l,b-t};
        width=max(width,(r-l+1)&~1);
        height+=b-t;
        if(width>4096 || height>4096) return false;
    }
    if(Prefix*4+size_t(width)*height*2>size_t(w)*h*4) return false;
    for(int b=0;b<(h+31)/32;++b)
        if(bands[4*b+1]-bands[4*b]>12) return false;
    info[0]=count; info[1]=width; info[2]=height; info[3]=Prefix;
    BYTE* dst=reinterpret_cast<BYTE*>(out+Prefix);
    for(int i=0;i<n;++i)
    {
        const auto& g=groups[i];
        const auto* s=g.start+size_t(g.y)*g.pitch+2*g.x;
        for(int y=0;y<g.height;++y)
        {
            std::memcpy(dst,s+size_t(y)*g.pitch,2*g.width);
            if(g.width<width) std::memset(dst+2*g.width,0,2*(width-g.width));
            dst+=2*width;
        }
    }
    return true;
}

// The first piece can replace the transparent base if every sampled
// byte is fully covered. Keep only the result for the last immutable
// mask and crop. The same mask may be placed or coloured differently.
bool PlainBatch::SolidBase(int w, int h) const
{
    const auto& p = pieces[0];
#ifdef VMOD_ACCEL
#ifdef VSFM_WEB_TEXT_MASK
    if(vsfm::WebTextMask::Kind(p)) return false;
#endif
    if(auto* run=Rasterizer::WebBlurRun::display; run && run->Find(p.coverage-p.offset)>=0) return false;
#endif
    if(p.split<0 || !p.body || !p.mask || p.w!=w || p.h!=h || (p.split>0 && p.split<w && p.first!=p.second) ||
       ((p.split ? p.first : p.second)>>24)!=255) return false;
    struct Check
    {
        uint64_t id;
        int offset, step, w, h;
        bool solid;
    };
    static thread_local Check last{};
    if(last.id==p.mask && last.offset==p.offset && last.step==p.step && last.w==w && last.h==h)
        return last.solid;
    last={p.mask,p.offset,p.step,w,h,false};
    const auto full = wasm_i16x8_splat(255);
    for(int y=0; y<h; ++y)
    {
        const BYTE* s=p.coverage+ptrdiff_t(y)*p.step;
        int x=0;
        auto all=full;
        // An outline used as a body starts on the second byte. Keep
        // the last sample scalar to avoid reading past the row.
        for(; x+8<w; x+=8) all=wasm_v128_and(all,wasm_v128_load(s+2*x));
        if(!wasm_i16x8_all_true(wasm_i16x8_eq(all,full))) return false;
        for(; x<w; ++x) if(s[2*x]!=255) return false;
    }
    return last.solid=true;
}

// Negative split values -2/-3/-4 select difference, screen and multiply.
// Prove the complete base before borrowing any such paint, so all
// earlier exits (including BeforeWrite) can replay the same operation.
bool PlainBatch::AddLocalBlend(const RasterizerNfo& info, DWORD ink, bool body)
{
    if(!pristine || !packedTarget || !packedTarget->atlas || !packedTarget->layers ||
       !BlendShare() || !OnlyLocalBlendRead() || !(info.hdrK<0) || !count ||
       count>=Limit-1 || !SolidBase(info.fw,info.fh)) return false;
    if(!(ink>>24)) return true;
    const int mode=info.mod_blendMode==BLEND_DIFFERENCE ? -2 :
                   info.mod_blendMode==BLEND_SCREEN ? -3 : -4;
    const auto* src=body ? info.s : info.src;
    const int at=2*(info.yo*info.overlayp+info.xo)+int(src-info.src);
    pieces[count++]={{0,info.fx,info.fy,info.w,info.h,at,mode,ink,0,body},
                     src,info.dst,info.pitch/4,2*info.overlayp,nullptr,info.xo};
    top=min(top,info.fy);
    bottom=max(bottom,info.fy+info.h);
    pixels+=int64_t(info.w)*info.h;
    return true;
}

#ifdef VMOD_ACCEL
// A Gaussian run borrows its masks up to the last presenter barrier.
// The flags 11 in op[4] select a cropped view of a packed job plane.
// Every offset is in 32-bit words except the byte offset and stride
// inside a view. frame[1] carries the job count above the tile pitch.
struct GaussianAtlas
{
    Rasterizer::WebBlurRun* run=Rasterizer::WebBlurRun::display;
    unsigned used=0;

    template<class Piece>
    static bool Redirect(Piece* pieces, int count)
    {
        // Redirect a proven identical pair before packing either lane.
        // Replay also materializes the aliases on CPU, so this is safe on
        // overflow as long as every pointer is borrowed from the same run.
        if(auto* run=Rasterizer::WebBlurRun::display)
            for(int i=0;i<count;++i)
            {
                auto& p=pieces[i];
                if(!p.coverage || p.offset<0) return false;
                const int j=run->Find(p.coverage-p.offset);
                if(j<0) continue;
                const auto& q=run->pending[j];
                if(!p.body || p.rim || p.step!=2*q.w || p.w>q.w-(p.offset/2)%q.w ||
                   p.h>q.h-p.offset/2/q.w) return false;
                p.coverage=q.pixels+p.offset;
            }
        return true;
    }

    template<class Piece>
    int Job(const Piece& p, int64_t& area)
    {
        const int j=run->Find(p.coverage-p.offset);
        if(j<0) return -1;
        const auto& q=run->pending[j];
        if((p.offset&1)!=q.plane) return -1;
        if(!(used&(1u<<j))) area+=int64_t(q.w)*q.h;
        used|=1u<<j;
        return j;
    }

    template<class Piece>
    bool Publish(DWORD* frame, int limit, const Piece* pieces, const int* start,
                 int first, int count, int records)
    {
        // Each job owns one byte plane followed by its taps. Two-word
        // views point into that plane. Multiple colours can crop it
        // independently. The trailing job list stays inside the cap.
        unsigned pos=frame[0], view[16]={}, n=0;
        for(unsigned j=0;j<run->pending.size();++j)
        {
            if(!(used&(1u<<j))) continue;
            const auto& p=run->pending[j];
            const unsigned length=((p.w+3)/4)*p.h+p.taps.size();
            if(pos+length>unsigned(limit)) return false;
            const vmod::Job job{p.pixels,nullptr,p.plane,p.w,p.h,p.taps.data(),int(p.taps.size())-1,
                                p.divisor,0,0,0,p.from.data(),p.to.data()};
            if(!vmod::packCanvasGaussian(job,frame+pos)) return false;
            view[j]=pos;
            pos+=length;
            ++n;
        }
        for(int i=first;i<count;++i)
        {
            if(start[i]>=0) continue;
            if(pos+2>unsigned(limit)) return false;
            const int j=-start[i]-1, pixel=pieces[i].offset/2;
            const int pitch=((run->pending[j].w+3)/4)*4;
            const int dx=pixel%run->pending[j].w, dy=pixel/run->pending[j].w;
            frame[records+8*(i-first)+4]=0xc0000000u | pos;
            frame[pos++]=4*view[j]+dy*pitch+dx;
            frame[pos++]=pitch;
        }
        if(pos+5*n>unsigned(limit)) return false;
        const bool gaps=vmod::webGaussianCanvas()>=2;
        for(unsigned j=0;j<run->pending.size();++j)
        {
            if(!view[j]) continue;
            const auto& p=run->pending[j];
            // gaussianBytes has zeroed every row outside these bounds.
            // Carry the first/last in the spare upper halves only when
            // the presenter can skip transfers of complete blank rows.
            int top=0, bottom=p.h;
            if(gaps && size_t(p.w)*p.h>=192*1024 && p.from.size()>=size_t(p.h) && p.to.size()>=size_t(p.h))
            {
                while(top<bottom && p.from[top]>=p.to[top]) ++top;
                while(bottom>top && p.from[bottom-1]>=p.to[bottom-1]) --bottom;
            }
            frame[pos++]=p.w | (top<<16);
            frame[pos++]=p.h | ((p.h-bottom)<<16);
            frame[pos++]=view[j];
            frame[pos++]=p.taps.size()-1;
            frame[pos++]=p.divisor;
        }
        frame[0]=pos;
        frame[1]|=n<<16;
        run->Discard();
        return true;
    }
};
#endif

// A private WebGPU packet for a solid or transparent base. Each 32x32 tile has
// an ordered range of paint indices. Small and partial masks are dense.
// Large masks have a 16x8 block map. A block is empty (0), solid (1)
// or an absolute byte offset into the same, frame-sized scratch buffer.
// At most 3/4 of the surface can be uploaded. On overflow discard the
// entire packet and replay the still-borrowed paints via Tiles or Rows.
bool PlainBatch::Atlas(DWORD* frame, int w, int h, DWORD base) const
{
    if((count < 2 && !colorCount
#ifdef VMOD_ACCEL
        && !Rasterizer::WebBlurRun::display
#endif
        ) || w>4096 || h>4096) return false;
    const int cols=(w+31)/32, rows=(h+31)/32, tiles=cols*rows;
    const bool tiled=vmod::tiles::supported(w,h);
    constexpr int MaxJobs=8192;
    unsigned jobs[MaxJobs];
    // Integer translations can expose different rows of an unchanged
    // mask. Store only the extents of constant runs. Mask identities
    // follow the same invalidation rules as the composite reuse path.
    struct RunIndex
    {
        uint64_t id;
        int pitch,x,w;
        struct Span { uint16_t lo, hi; } run[32];
        int count;
        void record(const Piece& p,int top)
        {
            count=0;
            auto same=[&](int a,int b) {
                const auto* s=p.coverage+size_t(a)*p.step;
                const auto* t=p.coverage+size_t(b)*p.step;
                int x=0;
                for(;x+16<=2*p.w;x+=16)
                    if(wasm_v128_any_true(wasm_v128_xor(wasm_v128_load(s+x),wasm_v128_load(t+x)))) return false;
                return x==2*p.w || std::memcmp(s+x,t+x,2*p.w-x)==0;
            };
            // Only an aligned 8-row strip can consume this proof. Probe
            // its far edge first to reject scattered and curved shapes.
            for(int a=0;a+16<=p.h && count<32;)
            {
                if(!same(a,a+15)) { ++a; continue; }
                int b=a+1;
                while(b<p.h && same(a,b)) ++b;
                if(b>=a+16) run[count++]={uint16_t(top+a),uint16_t(top+b)};
                a=b;
            }
        }
    };
    static thread_local RunIndex constant[128]{};
    int num=0, start[Limit], refs=0, cursor=0;
    bool sparse[Limit];
#ifdef VSFM_WEB_TEXT_MASK
    bool mono[Limit];
#ifdef VSFM_WEB_ROW_ATLAS
    vsfm::WebTextMask::RowAtlas rowAtlas;
#endif
#endif
#ifdef VMOD_ACCEL
    GaussianAtlas blur;
#endif
    // A shared immutable plane can be uploaded once. Hash collisions
    // just miss the reuse. Each draw keeps its own geometry and colour.
    uint16_t seen[256]={}, small[256]={};
    // Separate words can rasterize to the same small, dense body. Compare
    // every sampled byte. Placement, colours and karaoke stay per paint.
    auto sameBody=[](const Piece& p,const Piece& q) {
        if(p.w!=q.w || p.h!=q.h) return false;
        if(p.coverage==q.coverage && p.step==q.step) return true;
        if(p.step==2*p.w && q.step==p.step)
            return std::memcmp(p.coverage,q.coverage,size_t(p.step)*p.h)==0;
        const auto low=wasm_i16x8_splat(255);
        for(int y=0;y<p.h;++y)
        {
            const auto* a=p.coverage+size_t(y)*p.step;
            const auto* b=q.coverage+size_t(y)*q.step;
            int x=0;
            for(;x+8<=p.w;x+=8)
            {
                const auto d=wasm_v128_xor(wasm_v128_load(a+2*x),wasm_v128_load(b+2*x));
                if(wasm_v128_any_true(wasm_v128_and(d,low))) return false;
            }
            for(;x<p.w;++x) if(a[2*x]!=b[2*x]) return false;
        }
        return true;
    };
    int64_t area=0;
    // A solid first paint is already represented by the base word.
    const int first=base ? 1 : 0;
    for(int i=first;i<count;++i)
    {
        const auto& p=pieces[i];
        if(!p.coverage || p.w<=0 || p.h<=0 || p.w>w || p.h>h) return false;
#ifdef VSFM_WEB_TEXT_MASK
        vsfm::WebTextMask::Slot* source=nullptr;
        const int format=vsfm::WebTextMask::Kind(p,&source);
        if(format<0) return false;
        mono[i]=format!=0;
#ifdef VSFM_WEB_ROW_ATLAS
        if(source && source->rows)
        {
            if(!blur.run && rowAtlas.Add(*source,p,i))
            {
                area+=int64_t(p.w)*p.h;
                if(area>int64_t(w)*h*6) return false;
                start[i]=-1;
                sparse[i]=false;
                continue;
            }
            vsfm::WebTextMask::Resolve(*source);
        }
#endif
#endif
        // An outline can have an unmaterialized centre. Only its two
        // edge intervals contain samples, even after clipping. Send those
        // intervals instead of allocating and scanning the empty rectangle.
#ifdef VMOD_ACCEL
        if(blur.run)
        {
            const int job=blur.Job(p,area);
            if(job>=0)
            {
                if(area>int64_t(w)*h*6) return false;
                start[i]=-1-job;
                sparse[i]=false;
                continue;
            }
        }
#endif
        sparse[i]=p.w>=64 && p.h>=8 && !p.rim;
        if(p.rim)
        {
            if(p.body) return false;
            const int n=(p.h+7)/8;
            if(n>MaxJobs-num) return false;
            for(int y=0;y<n;++y) jobs[num++]=(i<<16)|y;
            start[i]=cursor;
            cursor+=3*p.h;
            continue;
        }
        if(sparse[i])
        {
            const auto key=uint32_t(reinterpret_cast<uintptr_t>(p.coverage));
            auto& entry=seen[(key*0x9e3779b9u)>>24];
            if(entry)
            {
                const int j=entry-1;
                const auto& q=pieces[j];
                if(p.coverage==q.coverage && p.step==q.step && p.offset==q.offset &&
                   p.w==q.w && p.h==q.h && p.body==q.body)
                {
                    start[i]=start[j];
                    continue;
                }
            }
            entry=uint16_t(i+1);
        }
#ifdef VSFM_WEB_TEXT_MASK
        else if(mono[i]) {} // no shared-pair probe for a private R8 word
#endif
        else if(p.body && !p.rim && !(p.offset&1) &&
                (p.w*p.h<=2048 || ((p.w<=8 || p.h<=8) && p.w*p.h<=8192)))
        {
            // Even offsets guarantee a complete pair for the final SIMD
            // lane. The four edge samples only select a candidate slot.
            const auto* mid=p.coverage+size_t(p.h/2)*p.step;
            const int x=2*(p.w/2);
            const uint32_t edges=mid[0] | (uint32_t(mid[2*(p.w-1)])<<8) |
                (uint32_t(p.coverage[x])<<16) | (uint32_t(p.coverage[size_t(p.h-1)*p.step+x])<<24);
            const uint32_t shape=(uint32_t(p.w)<<16) | uint32_t(p.h);
            auto& entry=small[((shape^edges)*0x9e3779b9u)>>24];
            if(entry && sameBody(p,pieces[entry-1]))
            {
                start[i]=start[entry-1];
                continue;
            }
            entry=uint16_t(i+1);
        }
        // Apply the work limit to the actual number of samples packed.
        // The independent per-cell draw limit still counts every layer.
        area+=int64_t(p.w)*p.h;
        if(area>int64_t(w)*h*6) return false;
        const int n=sparse[i] ? (p.h+7)/8 : 1;
        if(n>MaxJobs-num) return false;
        const RunIndex* runs=nullptr;
        int top=0, next=0;
        if(sparse[i] && p.body && p.mask && p.split>=0 && p.h>=32 &&
#ifdef VSFM_WEB_TEXT_MASK
           !mono[i] &&
#endif
           p.step>=2*p.w && p.offset>=0 && !(p.offset&1))
        {
            top=p.offset/p.step;
            const int x=p.offset%p.step;
            if(top+p.h<=65535 && x+2*p.w<=p.step)
            {
                auto& row=constant[p.mask&127];
                if(row.id!=p.mask || row.pitch!=p.step || row.x!=x || row.w!=p.w)
                {
                    row.id=p.mask; row.pitch=p.step; row.x=x; row.w=p.w; row.count=-1;
                }
                else
                {
                    if(row.count<0) row.record(p,top);
                    if(row.count>0) runs=&row;
                }
            }
        }
        for(int y=0;y<n;)
        {
            int repeat=1;
            if(runs)
            {
                const int first=top+8*y;
                while(next<runs->count && runs->run[next].hi<=first) ++next;
                if(next<runs->count && runs->run[next].lo<=first)
                {
                    const int end=min(int(runs->run[next].hi),top+p.h);
                    repeat=max(1,min(128,(end-first)/8));
                }
            }
            jobs[num++]=(i<<16)|((repeat-1)<<9)|y;
            y+=repeat;
        }
        start[i]=cursor;
        cursor+=sparse[i] ? n*((p.w+15)/16) : (p.w*p.h+3)/4;
    }
    const int records=4+tiles+1, lists=records+8*(count-first);
    if(lists+cursor>w*h*3/4) return false;
    frame[1]=cols; frame[2]=base; frame[3]=h;
    auto* index=frame+4;
    std::fill_n(index,tiles+1,0);
    // A single closed alpha group serves every masked draw. Only its two
    // antialiased margins per row need bytes. Omit cells known transparent.
    int edgeBytes=0;
    struct Span { int begin, end; } bands[128];
    if(hasMatte)
    {
        if(!base || !matte || w!=matte->w || h!=matte->h) return false;
        for(int b=0;b<rows;++b) bands[b]={cols,0};
        for(int y=0;y<h;++y)
        {
            const auto r=MatteRow(y);
            if(r.lo>=r.hi) continue;
            edgeBytes+=int(r.left)-r.lo+int(r.hi)-r.right;
            Span& b=bands[y>>5];
            b.begin=min(b.begin,int(r.lo)>>5);
            b.end=max(b.end,(int(r.hi)+31)>>5);
        }
    }
    // Both list passes visit the same clipped edge cells. Keep a
    // bitset per 32-row strip in unused job slots. The second pass
    // walks paints backwards but the strips in each paint forwards.
    const int room=(MaxJobs-num)/4;
    int saved=0;
    auto visit=[&](const Piece& p, bool writing, auto emit) {
        const int firstRow=p.top/32, endRow=(p.top+p.h-1)/32+1;
        if(p.rim && writing) saved-=endRow-firstRow;
        for(int y=firstRow; y<endRow; ++y)
        {
            if(!p.rim)
            {
                int a=p.left/32, b=(p.left+p.w+31)/32;
                if(p.split==MaskedBody)
                {
                    a=max(a,bands[y].begin);
                    b=min(b,bands[y].end);
                }
                for(int x=a;x<b;++x) emit(y*cols+x);
                continue;
            }
            // A 4096-pixel-wide packet spans at most 128 cells. One
            // operation per touched cell, even if both strips visit it.
            const int mark=saved+y-firstRow;
            unsigned scratch[4], *used=mark<room ? jobs+num+4*mark : scratch;
            if(!writing || mark>=room)
            {
                std::fill_n(used,4,0u);
                const int end=min(p.h,(y+1)*32-p.top);
                for(int row=max(0,y*32-p.top); row<end; ++row)
                    p.rim[row].paint(p.origin,0,p.w,[&](int a,int b) {
                        for(int x=(p.left+a)/32;x<=(p.left+b-1)/32;++x)
                            used[x>>5] |= 1u<<(x&31);
                    });
            }
            for(int j=0;j<4;++j)
                for(uint32_t bits=used[j];bits;bits&=bits-1)
                    emit(y*cols+j*32+__builtin_ctz(bits));
        }
        if(p.rim && !writing) saved+=endRow-firstRow;
    };
    for(int i=first;i<count;++i)
        visit(pieces[i],false,[&](int k) { ++index[k]; });
    // Avoid excessive fragment loops in small, densely stacked areas.
    int occupied=0;
    for(int k=0;k<tiles;++k)
    {
        if(index[k]>128) return false;
        if(index[k]) ++occupied;
        refs+=index[k];
    }
    const int colors=lists+refs, mask=colors+colorCount;
    const int data=mask+(hasMatte ? 3*h+(edgeBytes+3)/4 : 0);
    const int words=data+cursor;
    int limit=w*h*3/4;
    if(words>limit) return false;
    if(tiled)
    {
        // Each occupied cell can change at most four legacy 32x8
        // tiles. Do not upload more than their rounded upper bound.
        const vmod::tiles::Layout layout(w,h);
        const int pitch=vmod::tiles::Pitch;
        const int bound=layout.prefix+occupied*4*vmod::tiles::Size;
        if(bound<=layout.limit) limit=min(limit,((bound+pitch-1)/pitch)*pitch);
        if(words>limit) return false;
    }
    if(colorCount) std::memcpy(frame+colors,rowColors.get(),size_t(colorCount)*sizeof(DWORD));
    if(hasMatte)
    {
        int at=(mask+3*h)*4;
        auto* raw=reinterpret_cast<BYTE*>(frame);
        if(edgeBytes&3) frame[data-1]=0;
        for(int y=0;y<h;++y)
        {
            auto* line=frame+mask+3*y;
            const auto r=MatteRow(y);
            line[0]=unsigned(r.lo)|(unsigned(r.hi)<<16);
            line[1]=unsigned(r.left)|(unsigned(r.right)<<16);
            line[2]=at;
            const DWORD* src=matte->bits+size_t(y)*w;
            r.paint(0,0,w,[&](int a,int b) {
                for(int x=a;x<b;++x) raw[at++]=BYTE(255-(src[x]>>24));
            });
        }
    }
    int end=lists;
    for(int k=0;k<=tiles;++k) { end+=index[k]; index[k]=end; }
    // Fill from the end of each range to preserve ASS source order.
    for(int i=count-1;i>=first;--i)
    {
        const auto& p=pieces[i];
        const int at=records+8*(i-first);
        auto* op=frame+at;
        op[0]=p.left; op[1]=p.top; op[2]=p.w; op[3]=p.h;
        if(start[i]<0) op[4]=0; // The compute packet supplies the view.
        else op[4]=p.rim ? 0x40000000u | (data+start[i]) :
            sparse[i] ? 0x80000000u | (data+start[i]) : (data+start[i])*4;
        // A normal split never exceeds the canvas width. Bit 31
        // instead selects the exact CPU-generated colour for this row.
        op[5]=p.split<=-2 ? 0x40000000u | DWORD(-p.split-2) :
              p.split<0 ? 0x80000000u | (colors+p.first) : DWORD(p.split);
        op[6]=p.first; op[7]=p.second;
        if(p.split==MaskedBody)
        {
            // One flat colour was normalized on entry, including a fully
            // unsung word. The now unused second colour carries a row base.
            op[3]|=0x80000000u;
            op[5]=p.w;
            op[7]=mask;
        }
        visit(p,true,[&](int k){frame[--index[k]]=at;});
    }
    // Long runs sharing a sparse plane and an RGB colour only differ
    // in origin and opacity. Reuse their existing list entries. Reserve
    // the unused second colour of the first draw for its own coordinates.
    if(refs>=2048 && count-first>=8 && w<=4096 && h<=4096 && lists<=65536)
    {
        auto compatible=[](const DWORD* a, const DWORD* b) {
            return b[4]==a[4] && b[2]==a[2] && b[3]==a[3] &&
                b[5]==a[5] && ((b[6]^a[6])&0xffffffu)==0;
        };
        auto item=[](const DWORD* p) {
            return p[0] | (p[1]<<12) | (p[6]&0xff000000u);
        };
        for(int cell=0;cell<tiles;++cell)
        {
            const DWORD end=index[cell+1];
            for(DWORD j=index[cell];j+4<=end;)
            {
                const DWORD head=frame[j];
                auto* a=frame+head;
                if((a[4]>>30)!=2 || a[5]!=a[2] || (a[3]&0x80000000u))
                { ++j; continue; }
                DWORD r=j+1;
                while(r<end && compatible(a,frame+frame[r])) ++r;
                if(r>=j+4)
                {
                    a[7]=item(a);
                    frame[j]=0x80000000u | ((r-j)<<16) | head;
                    for(DWORD t=j+1;t<r;++t) frame[t]=item(frame+frame[t]);
                }
                j=r;
            }
        }
    }
    // Parallel strips may contain the same vertical edge, even in
    // different paints. Publish only complete immutable eight-row blocks.
    std::atomic<unsigned> bars[64]{};
    for(auto& slot : bars) slot.store(0,std::memory_order_relaxed);
    std::atomic<int> next{words};
    vsfm::DrawingJobs(num,[&](int j){
        if(next.load(std::memory_order_relaxed)>limit) return;
        const int i=jobs[j]>>16;
        const auto& p=pieces[i];
        if(p.rim)
        {
            const int y0=(jobs[j]&65535)*8, n=min(8,p.h-y0);
            auto* rows=frame+data+start[i]+3*y0;
            alignas(16) BYTE temp[4096*8];
            int used=0;
            for(int y=0;y<n;++y)
            {
                const auto* s=p.coverage+size_t(y0+y)*p.step;
                auto* line=rows+3*y;
                line[0]=line[1]=0;
                line[2]=used;
                p.rim[y0+y].paint(p.origin,0,p.w,[&](int a,int b) {
                    *line++=unsigned(a)|(unsigned(b)<<16);
                    int x=a;
                    for(;x+8<=b;x+=8)
                    {
                        const auto v=wasm_v128_load(s+2*x);
                        const auto d=wasm_u8x16_sub_sat(wasm_u16x8_shr(v,8),v);
                        const auto edge=wasm_i8x16_shuffle(d,d,0,2,4,6,8,10,12,14,0,2,4,6,8,10,12,14);
                        wasm_v128_store64_lane(temp+used,edge,0);
                        used+=8;
                    }
                    for(;x<b;++x)
                        temp[used++]=BYTE(max(0,int(s[2*x+1])-s[2*x]));
                });
            }
            if(!used) return;
            while(used&3) temp[used++]=0;
            const int pos=next.fetch_add(used/4,std::memory_order_relaxed);
            if(pos+used/4>limit) return;
            std::memcpy(frame+pos,temp,used);
            for(int y=0;y<n;++y) rows[3*y+2]+=pos*4;
            return;
        }
        if(sparse[i])
        {
            const int band=jobs[j]&511, y0=band*8, n=min(8,p.h-y0);
            const int copies=(jobs[j]>>9)&127;
            const int blocks=(p.w+15)/16;
            auto* map=frame+data+start[i]+band*blocks;
            // The same eight scanlines often contain repeated bars or
            // hard edges. All offsets stay local until this job publishes.
            uint16_t previous[16]={};
            uint32_t publish[256];
            int barCount=0;
            bool shared=false;
            alignas(16) BYTE temp[4096*8];
            int used=0;
            for(int x=0;x<p.w;x+=16)
            {
                auto* block=temp+used;
                v128_t any=wasm_i32x4_splat(0), all=wasm_i32x4_splat(-1);
                for(int k=0;k<n;++k)
                {
                    const auto* s=p.coverage+size_t(y0+k)*p.step+2*x;
                    v128_t v;
#ifdef VSFM_WEB_TEXT_MASK
                    if(mono[i])
                    {
                        const auto* line=p.coverage-p.offset/2+size_t(y0+k)*(p.step/2)+x;
                        if(x+16<=p.w) v=wasm_v128_load(line);
                        else
                        {
                            BYTE edge[16]={};
                            std::memcpy(edge,line,p.w-x);
                            v=wasm_v128_load(edge);
                        }
                    }
                    else
#endif
                    // An outer-plane body can start at an odd byte offset.
                    if(x+16<p.w || (x+16==p.w && !(p.offset&1)))
                    {
                        const auto a=wasm_v128_load(s), b=wasm_v128_load(s+16);
                        const auto r=wasm_i8x16_shuffle(a,b,0,2,4,6,8,10,12,14,16,18,20,22,24,26,28,30);
                        const auto g=wasm_i8x16_shuffle(a,b,1,3,5,7,9,11,13,15,17,19,21,23,25,27,29,31);
                        v=p.body ? r : wasm_u8x16_sub_sat(g,r);
                    }
                    else
                    {
                        BYTE edge[16]={};
                        for(int t=0;t<p.w-x;++t)
                            edge[t]=p.body ? s[2*t] : BYTE(max(0,int(s[2*t+1])-s[2*t]));
                        v=wasm_v128_load(edge);
                    }
                    wasm_v128_store(block+k*16,v);
                    any=wasm_v128_or(any,v);
                    all=wasm_v128_and(all,v);
                }
                if(!wasm_v128_any_true(any)) map[x/16]=0;
                else if(!wasm_v128_any_true(wasm_v128_not(all))) map[x/16]=1;
                else
                {
                    if(n==8 && blocks>=6)
                    {
                        const uint32_t shape=wasm_i8x16_bitmask(any) |
                            (uint32_t(wasm_i8x16_bitmask(all))<<16);
                        auto& last=previous[(shape*0x9e3779b9u)>>28];
                        // Hashing selects a candidate only. Reuse requires
                        // an exact match including every fractional edge.
                        if(last && !std::memcmp(temp+(last-2),block,128))
                        {
                            map[x/16]=last;
                            continue;
                        }
                        if(!wasm_v128_any_true(wasm_v128_xor(any,all)))
                        {
                            const unsigned index=(shape*0x9e3779b9u)>>26;
                            const unsigned off=bars[index].load(std::memory_order_acquire);
                            // Both are vertical repetitions. The eight input
                            // rows are identical by the OR/AND test above.
                            if(off && !std::memcmp(reinterpret_cast<const BYTE*>(frame)+off,block,16))
                            {
                                map[x/16]=0x80000000u|off;
                                shared=true;
                                continue;
                            }
                            publish[barCount++]=(index<<16)|used;
                        }
                        last=uint16_t(2+used);
                    }
                    map[x/16]=2+used;
                    used+=16*n;
                }
            }
            if(!used && !shared && !copies) return;
            const int pos=next.fetch_add(used/4,std::memory_order_relaxed);
            if(pos+used/4>limit) return;
            std::memcpy(frame+pos,temp,used);
            for(int j=0;j<barCount;++j)
            {
                const auto r=publish[j];
                bars[r>>16].store(pos*4+(r&65535u),std::memory_order_release);
            }
            for(int x=0;x<blocks;++x)
                if(map[x]>1) map[x]=(map[x]>>31) ? (map[x]&0x7fffffffu) : map[x]+pos*4-2;
            for(int r=1;r<=copies;++r)
                std::memcpy(map+r*blocks,map,blocks*sizeof(*map));
            return;
        }
        auto* dst=reinterpret_cast<BYTE*>(frame+data+start[i]);
        frame[data+start[i]+(p.w*p.h-1)/4]=0;
#ifdef VSFM_WEB_TEXT_MASK
        if(mono[i])
        {
            const auto* source=p.coverage-p.offset/2;
            if(p.step==2*p.w) std::memcpy(dst,source,size_t(p.w)*p.h);
            else for(int y=0;y<p.h;++y)
                std::memcpy(dst+size_t(y)*p.w,source+size_t(y)*(p.step/2),p.w);
            return;
        }
#endif
        for(int y=0;y<p.h;++y,dst+=p.w)
        {
            const auto* src=p.coverage+size_t(y)*p.step;
            const auto emit=[&](int x,int b){
                for(;x+16<b;x+=16)
                {
                    auto a=wasm_v128_load(src+2*x);
                    auto c=wasm_v128_load(src+2*x+16);
                    const auto r=wasm_i8x16_shuffle(a,c,0,2,4,6,8,10,12,14,16,18,20,22,24,26,28,30);
                    const auto g=wasm_i8x16_shuffle(a,c,1,3,5,7,9,11,13,15,17,19,21,23,25,27,29,31);
                    wasm_v128_store(dst+x,p.body ? r : wasm_u8x16_sub_sat(g,r));
                }
                for(;x<b;++x)
                    dst[x]=p.body ? src[2*x] : BYTE(max(0,int(src[2*x+1])-src[2*x]));
            };
            if(p.rim)
            {
                std::memset(dst,0,p.w);
                p.rim[y].paint(p.origin,0,p.w,emit);
            }
            else emit(0,p.w);
        }
    });
    frame[0]=next.load(std::memory_order_relaxed);
    if(frame[0]>unsigned(limit)) return false;
#ifdef VMOD_ACCEL
#ifdef VSFM_WEB_ROW_ATLAS
    if(!rowAtlas.Pack(frame,limit,first,records)) return false;
#endif
    if(blur.run) return blur.Publish(frame,limit,pieces,start,first,count,records);
#endif
    return true;
}

// Private offscreen presentation only. Assemble each eight-row strip
// in thread-local scratch and omit tiles equal to the known base colour.
// The output contains a 4-pixel header, one pixel offset per tile and
// 32x8 RGBA blocks. A zero offset selects the base. If every block is
// occupied there may be no space for the index. Replay normally then.
bool PlainBatch::Tiles(DWORD* frame, int w, int h, DWORD base) const
{
#if defined(__EMSCRIPTEN__) && defined(VMOD_ACCEL)
    Rasterizer::WebBlurRun::Replay();
#endif
    using namespace vmod::tiles;
    if(!supported(w,h)) return false;
    const Layout layout(w,h);
    const int limit=layout.limit;
    std::atomic<int> next{layout.prefix};
    vsfm::DrawingJobs(h/H,[&](int i) {
        if(next.load(std::memory_order_relaxed)>limit) return;
        DWORD strip[MaxWidth*H];
        std::fill_n(strip,H*w,base);
        Rows<true,true>(H*i,H*i+H,0,w,strip);
        DWORD* index=frame+4+i*(w/W);
        const auto solid=wasm_i32x4_splat(base);
        int slots[MaxWidth/W], n=0;
        for(int x=0; x<w; x+=W)
        {
            if(unchanged(strip+x,w,solid)) index[x/W]=0;
            else slots[n++]=x;
        }
        if(!n) return;
        int offset=next.fetch_add(n*Size,std::memory_order_relaxed);
        if(offset+n*Size>limit) return;
        for(int j=0; j<n; ++j,offset+=Size)
        {
            const int x=slots[j];
            index[x/W]=offset;
            for(int y=0; y<H; ++y)
                std::memcpy(frame+offset+W*y,strip+w*y+x,4*W);
        }
    });
    const int words=next.load(std::memory_order_relaxed);
    if(words>limit) return false;
    layout.finish(frame,words,base);
    return true;
}

// A complete plain batch has no preceding draws and never reads video.
// Draw into the packed result in final channel order, clearing each strip
// in the same job. The full-size surface remains transparent for reuse.
bool PlainBatch::Pack(const SubPicDesc& spd, CRect box)
{
    if(!pristine || !spd.packed || !BlendShare() ||
       (PictureRead() && !OnlyLocalBlendRead())) return false;
    box &= CRect(0,0,spd.w,spd.h);
    if(box.IsRectEmpty() || box.top>top || box.bottom<bottom) return false;
    const int w=box.Width(), h=box.Height();
    for(int i=0; i<count; ++i)
    {
        const auto& p = pieces[i];
        if(p.left<box.left || p.w>box.right-p.left || p.pitch!=spd.w ||
           p.dst!=static_cast<DWORD*>(spd.bits)+size_t(p.top)*spd.w+p.left) return false;
    }
#ifdef VMOD_ACCEL
#ifdef VSFM_WEB_STROKE
    if(vsfm::WebStroke::display && (Rasterizer::WebBlurRun::display || count>48 || colorCount ||
       (w==spd.w && h==spd.h) || !(spd.packed->maskCaps&2))) vsfm::WebStroke::Replay();
#endif
    if(!GaussianAtlas::Redirect(pieces,count)) return false;
#endif
    if(w==spd.w && h==spd.h && size_t(w)*h>=128*1024 && SolidBase(w,h))
    {
        // Every subsequent normal blend leaves alpha at 255. Both
        // straight and premultiplied RGBA therefore have the same bytes.
        auto* frame=static_cast<DWORD*>(spd.bits);
        const DWORD c=pieces[0].split ? pieces[0].first : pieces[0].second;
        const DWORD base=(c&0xff00ff00u) | ((c&255)<<16) | ((c>>16)&255);
        pieces[0].h=0;
        if(spd.packed->atlas && spd.packed->layers && Atlas(frame,w,h,base))
            *spd.packed->layers=UINT32_MAX-1;
        else if(spd.packed->layers && Tiles(frame,w,h,base))
            *spd.packed->layers=UINT32_MAX;
        else
            vsfm::DrawingRows(h,1,[&](int a, int b) {
                std::fill_n(frame+size_t(a)*w,size_t(b-a)*w,base);
                Rows<true>(a,b);
            },12,0);
        spd.packed->dirty=nullptr;
        spd.packed->result=SubPicDesc::Packed::InPlace;
        return true;
    }
    if(spd.packed->straight || PictureRead()) return false;
    // For large, sparse overlays write the private packet at the start
    // of the existing frame, just like a packed region. The paints only
    // read borrowed masks. On packet overflow repaint every row in place.
    const bool regionAtlas=spd.packed->atlas && spd.packed->layers &&
                           (count>48 || colorCount
#ifdef VMOD_ACCEL
                           || Rasterizer::WebBlurRun::display
#endif
                           ) && size_t(w)*h>256*1024 && w<=4096 && h<=4096;
#ifdef VMOD_ACCEL
    if(!regionAtlas && Rasterizer::WebBlurRun::display) Rasterizer::WebBlurRun::Replay();
#ifdef VSFM_WEB_TEXT_MASK
    if(!regionAtlas) vsfm::WebTextMask::Replay();
#endif
#endif
    auto* target = regionAtlas ? static_cast<DWORD*>(spd.bits) : spd.packed->Reserve(size_t(w)*h);
    if(!target) return false;
    top-=box.top;
    bottom-=box.top;
    for(int i=0; i<count; ++i)
    {
        auto& p=pieces[i];
        p.top-=box.top;
        p.left-=box.left;
        p.dst=target+size_t(p.top)*w+p.left;
        p.pitch=w;
    }
    bool stroke=false;
    if(!regionAtlas && spd.packed->maskCaps && spd.packed->layers && Stream(target,w,h,stroke))
    {
        *spd.packed->layers=stroke ? UINT32_MAX-3 : UINT32_MAX-2;
        spd.packed->result=SubPicDesc::Packed::Separate;
        return true;
    }
#ifdef VSFM_WEB_STROKE
    vsfm::WebStroke::Replay();
#endif
    if(regionAtlas || !Reuse(h))
    {
        if(regionAtlas && Atlas(target,w,h,0))
        {
            *spd.packed->layers=UINT32_MAX-1;
            spd.packed->dirty=nullptr;
            spd.packed->result=SubPicDesc::Packed::InPlace;
            return true;
        }
#ifdef VMOD_ACCEL
        Rasterizer::WebBlurRun::Replay();
#endif
        if(regionAtlas) spd.packed->Clear();
        else if(spd.packed->layers && Masks(target,w,h))
        {
            *spd.packed->layers=count;
            spd.packed->result=SubPicDesc::Packed::Separate;
            return true;
        }
        auto paint = [&](int a, int b) {
            std::memset(target+size_t(a)*w,0,4*size_t(b-a)*w);
            Rows<true>(a,b);
        };
        if(pixels>=128*1024) vsfm::DrawingRows(h,1,paint,12,0);
        else paint(0,h);
    }
    spd.packed->result=regionAtlas ? SubPicDesc::Packed::InPlace : SubPicDesc::Packed::Separate;
    return true;
}

void PlainBatch::Finish(const SubPicDesc* spd, const CRect* box)
#else
void PlainBatch::Finish()
#endif
{
    if(active != this) return;
    active = nullptr;
#ifdef VMOD_NATIVE_REGION
    if(region) region->Clear();
#elif defined(__EMSCRIPTEN__)
    if(count && spd && box && Pack(*spd,*box)) { Clear(); return; }
#if defined(__EMSCRIPTEN__) && defined(VMOD_ACCEL)
    Rasterizer::WebBlurRun::Replay();
#endif
    if(packedTarget) packedTarget->Clear();
#endif
    if(!count) return;
#ifdef __EMSCRIPTEN__
    if(Reuse()) { Clear(); return; }
#ifdef VMOD_WEB_HELPERS
    const int band = 12, minimum = 128*1024;
#endif
#else
    // Splitting one ordinary run once avoids waking the pool separately
    // for shadow, outline and body. Disjoint rows also protect SaveRow.
    const int band = pixels>=512*1024 ? 16 : 8;
    // One plain mask is usually cheaper than the same area spread over
    // several layers. Leave short single-piece runs on the calling thread.
    const int minimum = count == 1 ? 192 * 1024 : 128 * 1024;
#endif
#if defined(VMOD_WEB_HELPERS) || !defined(__EMSCRIPTEN__)
    if(pixels >= minimum)
        vsfm::DrawingRows(bottom-top,1,[&](int a,int b) { Rows(top+a,top+b); },band,0);
    else
#endif
        Rows(top,bottom);
    Clear();
}
#endif

// One normal, unshared colour. The two coverage bytes give the body and
// the full outline. Return false if the caller must use PixMix instead.
template<bool Masked = false, bool Padded = false>
static bool PlainRow(DWORD* dst, const byte* s, int x0, int x1, DWORD color, bool body,
                     const DWORD* matte = nullptr, const int* table = nullptr, int shift = 0)
{
#ifdef __wasm_simd128__
    if(!Masked)
    {
        PlainRow128(dst, s, x0, x1, color, body);
        return true;
    }
#endif
    if (!Padded && !vsfm::HasAVX2()) return false;
#ifdef _M_X64
    if(!Masked && x1-x0 >= (Padded ? 64 : 16))
        x0 += vsfm::SolidPixels((unsigned char*)(dst+x0),s+2*x0,x1-x0,color,body);
#endif
    const __m256i low = _mm256_set1_epi16(0x00ff), half = _mm256_set1_epi16(128);
    const __m256i opacity = _mm256_set1_epi16((short)(color >> 24)), zero = _mm256_setzero_si256();
    const __m256i c = _mm256_unpacklo_epi8(_mm256_set1_epi32((int)(color & 0xffffff)), zero);
    const __m256i lanes = _mm256_setr_epi32(0, 1, 2, 3, 4, 5, 6, 7);
    for (int x = x0; x < x1; x += 8)
    {
        const int n = x1 - x;
        const __m256i mask = _mm256_cmpgt_epi32(_mm256_set1_epi32(n), lanes); // the row's own pixels
        __m128i v;
        // Rasterize allocates 32 spare bytes. Only use this for its own
        // overlay, and still mask both destination accesses on the tail.
        if (Padded || n >= 8) v = _mm_loadu_si128((const __m128i*)(s + 2 * x));
        else
        {
            __declspec(align(16)) byte rest[16] = {0};
            memcpy(rest, s + 2 * x, 2 * n);
            v = _mm_load_si128((const __m128i*)rest);
        }
        const __m128i in = _mm_and_si128(v, _mm256_castsi256_si128(low));
        const __m128i k = body ? in : _mm_subs_epu16(_mm_srli_epi16(v, 8), in);
        if (_mm_movemask_epi8(_mm_cmpeq_epi16(k, _mm_setzero_si128())) == 0xffff) continue;
        // the opacity of each pixel, in all four of its channels
        __m128i alpha = _mm256_castsi256_si128(opacity);
        if(Masked)
        {
            const __m256i raw = n >= 8 ? _mm256_loadu_si256((const __m256i*)(matte+x)) :
                                            _mm256_maskload_epi32((const int*)(matte+x), mask);
            const __m256i index = _mm256_and_si256(_mm256_srl_epi32(raw, _mm_cvtsi32_si128(shift)), _mm256_set1_epi32(255));
            const __m256i op = _mm256_i32gather_epi32(table, index, 4);
            alpha = _mm_packus_epi32(_mm256_castsi256_si128(op), _mm256_extracti128_si256(op,1));
        }
        const __m128i t = _mm_add_epi16(_mm_mullo_epi16(k, alpha), _mm256_castsi256_si128(half));
        const __m128i a8 = _mm_srli_epi16(_mm_add_epi16(t, _mm_srli_epi16(t, 8)), 8);
        const __m256i a32 = _mm256_cvtepu16_epi32(a8);
        const __m256i a16 = _mm256_or_si256(a32, _mm256_slli_epi32(a32, 16));
        const __m256i lo = _mm256_unpacklo_epi32(a16, a16), hi = _mm256_unpackhi_epi32(a16, a16);
        const __m256i d = n >= 8 ? _mm256_loadu_si256((const __m256i*)(dst + x)) : _mm256_maskload_epi32((const int*)(dst + x), mask);
        const __m256i p = _mm256_add_epi16(_mm256_mullo_epi16(_mm256_unpacklo_epi8(d, zero), _mm256_sub_epi16(low, lo)), _mm256_mullo_epi16(c, lo));
        const __m256i q = _mm256_add_epi16(_mm256_mullo_epi16(_mm256_unpackhi_epi8(d, zero), _mm256_sub_epi16(low, hi)), _mm256_mullo_epi16(c, hi));
        const __m256i r = _mm256_packus_epi16(Over255(p), Over255(q));
        if (n >= 8) _mm256_storeu_si256((__m256i*)(dst + x), r);
        else _mm256_maskstore_epi32((int*)(dst + x), mask, r);
    }
    if(!Padded) _mm256_zeroupper();
    return true;
}

#ifdef VSFM_PLAIN_BATCH
thread_local PlainBatch* PlainBatch::active = nullptr;

PlainBatch::PlainBatch(const SubPicDesc& spd, bool enable) : frame(spd), top(spd.h)
{
    if(active) active->Finish();
    // Also accept bottom-up video. Bands must address disjoint whole rows.
    if(enable && spd.bits && spd.bpp == 32 && spd.w > 0 && spd.h > 0 && !(spd.pitch % 4) &&
       (spd.pitch / 4 >= spd.w || spd.pitch / 4 <= -spd.w) && vsfm::HasAVX2())
        active = this;
}

PlainBatch::~PlainBatch()
{
    // Unwinding discards the frame. No borrowed pointers may survive it.
    if(active == this) active = nullptr;
}

PlainBatch::Piece& PlainBatch::Append()
{
    if(count == capacity)
    {
        // Flush in order on allocation failure or at the hard limit.
        if(capacity < Limit && !overflow)
        {
            overflow.reset(new(std::nothrow) Piece[Limit]);
            if(overflow)
            {
                std::copy_n(pieces, count, overflow.get());
                pieces = overflow.get();
                capacity = Limit;
            }
        }
        if(count == capacity) Flush();
    }
    return pieces[count++];
}

bool PlainBatch::Add(const RasterizerNfo& info, const BYTE* mask, bool body, DWORD first, DWORD second,
                     const vsfm::RimRow* rim, bool full)
{
    if(info.mod_grad.maskOn || info.mod_grad.borders || shares(&info) ||
       info.fbits != frame.bits || info.pitch != frame.pitch || info.fw != frame.w || info.fh != frame.h ||
       info.fx < 0 || info.fy < 0 || info.w <= 0 || info.h <= 0 ||
       info.w > frame.w - info.fx || info.h > frame.h - info.fy ||
       info.dst != info.fbits + ptrdiff_t(info.fy) * (frame.pitch / 4) + info.fx)
        return false;

    const int split = info.Sung();
    const DWORD color = split ? first : second;
    const bool solid = full && (color >> 24) == 255 && (!split || split == info.w || first == second);
    Append() = {mask, solid ? nullptr : body ? info.s : info.src, info.dst, info.fy, info.w, info.h,
                       2 * info.overlayp, split, color, second, body, rim, info.xo};
    top = min(top, info.fy);
    bottom = max(bottom, info.fy + info.h);
    pixels += (long long)info.w * info.h;
    return true;
}

static bool WaitingForGlow();

// Borrow short solid runs in the same order as other plain pieces.
// No intermediate framebuffer read may cross a pending glow.
bool PlainBatch::Solids(const SubPicDesc& spd, CRect& box, const SolidBody* bodies, size_t n)
{
    if(&spd != &frame || n > SolidLimit || WaitingForGlow()) return false;
    for(size_t i = 0; i < n; ++i)
    {
        const auto& b = bodies[i];
        if(b.clip.left < 0 || b.clip.top < 0 || b.clip.right > frame.w || b.clip.bottom > frame.h) return false;
    }
    for(size_t i = 0; i < n; ++i)
    {
        const auto& b = bodies[i];
        int x, y, w, h;
        const auto* mask = b.word->Coverage(b.at.x, b.at.y, w, h, x, y);
        if(!mask) continue;
        const CRect r = b.clip & CRect(x,y,x+w,y+h);
        if(r.IsRectEmpty()) continue;
        box |= r;
        if(!(b.color >> 24)) continue;
        const int ox = r.left - x, oy = r.top - y;
        const bool solid = (b.color >> 24) == 255 && b.word->FullBody(ox,oy,r.Width(),r.Height());
        const BYTE* src = solid ? nullptr : mask + 2 * (size_t(oy) * w + ox);
        auto* dst = (DWORD*)frame.bits + ptrdiff_t(r.top) * (frame.pitch/4) + r.left;
        Append() = {mask,src,dst,r.top,r.Width(),r.Height(),2*w,r.Width(),b.color,0,true,nullptr,ox};
        top = min(top,int(r.top));
        bottom = max(bottom,int(r.bottom));
        pixels += int64_t(r.Width()) * r.Height();
    }
    return true;
}

void PlainBatch::Rows(int first, int last) const
{
    // Keep the original layer order, karaoke split and rounding at each pixel.
    for(int i = 0; i < count; ++i)
    {
        const Piece& p = pieces[i];
        const int end = min(last - p.top, p.h);
#ifndef VSFM_DISABLE_NARROW_ROWS
        // A very narrow body has no complete AVX2 group. Avoid a temporary
        // tail, a masked write and a lane reset for every scanline. Only
        // read individual coverage bytes, even for a clipped full outline.
        if(p.w < 8 && p.body && p.coverage && !p.rim && p.split == p.w)
        {
            const DWORD alpha = p.first >> 24;
            if(!alpha) continue;
            for(int y = max(first - p.top, 0); y < end; ++y)
            {
                DWORD* dst = p.dst + ptrdiff_t(y) * (frame.pitch / 4);
                const BYTE* s = p.coverage + ptrdiff_t(y) * p.step;
                for(int x = 0; x < p.w; ++x)
                {
                    const DWORD k = s[2*x];
                    if(!k) continue;
                    const DWORD a = alpha == 255 ? k : Of255(k * alpha);
                    dst[x] = a == 255 ? p.first & 0xffffff : ColourOver(dst[x], p.first, a);
                }
            }
            continue;
        }
#endif
        for(int y = max(first - p.top, 0); y < end; ++y)
        {
            DWORD* dst = p.dst + ptrdiff_t(y) * (frame.pitch / 4);
            if(!p.coverage)
            {
                std::fill_n(dst, p.w, p.first & 0xffffff);
                continue;
            }
            const BYTE* s = p.coverage + ptrdiff_t(y) * p.step;
            auto draw = [&](int x, int z) {
                if(x < p.split && (p.first >> 24)) PlainRow(dst, s, x, min(z,p.split), p.first, p.body);
                if(p.split < z && (p.second >> 24)) PlainRow(dst, s, max(x,p.split), z, p.second, p.body);
            };
            if(p.rim) p.rim[y].paint(p.origin,0,p.w,draw);
            else draw(0,p.w);
        }
    }
}

void PlainBatch::Flush(bool parallel)
{
    if(!count) return;
    // One plain mask is usually cheaper than the same area spread over
    // several layers. Leave short single-piece runs on the calling thread.
    const int minimum = count == 1 ? 192 * 1024 : 128 * 1024;
    long long work = pixels;
#ifndef VSFM_DISABLE_TALL_BATCH
    // A narrow row still requires a destination and a coverage lookup.
    // Charge at most one vector for those short tails, only when the
    // regular policy would otherwise leave a long stack on one worker.
    if(parallel && count >= 32 && bottom - top >= 128 && pixels < minimum)
        for(int i = 0; i < count && work < minimum; ++i)
        {
            const Piece& p = pieces[i];
            if(p.coverage && p.body && !p.rim && p.split == p.w && p.w < 8)
                work += (8 - p.w) * int64_t(p.h);
        }
#endif
    if(parallel && work >= minimum)
        vsfm::ParallelRows(bottom - top, 1, [&](int a, int b) { Rows(top + a, top + b); },
                           pixels < minimum ? 32 : pixels >= 512 * 1024 ? 16 : 8, 0);
    else Rows(top, bottom);
    count = bottom = 0;
    top = frame.h;
    pixels = 0;
}

void PlainBatch::Finish()
{
    if(active != this) return;
    active = nullptr;
    Flush();
}

// A shadow and its body can use different subpixel positions. Drain the
// queue before that word reuses or frees its buffer, even in a destructor.
void PlainBatch::BeforeWrite(const BYTE* mask, bool parallel)
{
    if(!active || !mask) return;
    for(int i = active->count; i-- > 0;)
        if(active->pieces[i].mask == mask)
        {
            active->Flush(parallel);
            break;
        }
}
#endif

// Karaoke may use a pattern only before (or after) a word is sung.
// Ask the actual getter for the plain side's colour. Its fade and HDR
// rounding need not match the original switch colours.
static bool PlainFillActive(COverlayGetter* color, int split, int width)
{
    if(color->plain()) return true;
#ifdef _VSMOD
    if(split==0 || split==width)
    {
        int slot=0;
        auto* g=color->gradient(slot);
        return g && g->mode[split ? slot : 1]==0;
    }
#endif
    return false;
}

#if defined(_VSMOD) && (defined(_M_X64) || defined(__wasm_simd128__))
bool DrawFlatRim(const RasterizerNfo& info, COverlayGetter& color, bool body, const vsfm::RimRow* rows, bool flat, bool edgesOnly)
{
    if(shares(&info)) return false;
    const int split = info.Sung();
    const DWORD first = split ? color.getcolor1(0,0) : 0;
    const DWORD second = split < info.w ? color.getcolor2(0,0) : 0;
    // A transparent body commonly follows a visible outline. Preserve
    // its reported dirty box without making the interior readable.
    if(flat && (!body || split != info.w || first >> 24 != 255)) return false;
    if(!((first | second) >> 24)) return true;
    if(body != flat) return false;
#ifndef __wasm_simd128__
    if(!vsfm::HasAVX2()) return false;
#endif
    // A full centre contributes zero to a border, or an opaque fill
    // to a flat body. PlainRow reads only the two antialiased edges.
    auto draw = [&](int begin, int end) {
        for(int y = begin; y < end; ++y)
        {
            DWORD* dst = (DWORD*)((char*)info.dst + ptrdiff_t(info.pitch)*y);
            const byte* src = info.src + ptrdiff_t(2)*info.overlayp*y;
            rows[y].paint(info.xo,0,info.w,[&](int x, int z) {
                if(x < split && (first >> 24)) PlainRow(dst,src,x,min(z,split),first,flat);
                if(z > split && (second >> 24)) PlainRow(dst,src,max(x,split),z,second,flat);
            });
            if(flat && !edgesOnly)
            {
                const int x = max(0,int(rows[y].left)-info.xo), z = min(info.w,int(rows[y].right)-info.xo);
                if(x < z) std::fill(dst+x,dst+z,first & 0xffffff);
            }
        }
    };
    if(flat && !edgesOnly) vsfm::DrawingRows(info.h,info.w,draw,32,131072);
    else draw(0,info.h);
    return true;
}
#endif

#if defined(VMOD_CSRI) && defined(_M_X64)
static void VideoRow(vmod::FrameBackup* backup, int y, int x, int w, DWORD* dst, const byte* s,
                     int split, DWORD a, DWORD b, bool body)
{
    int left = a>>24 ? 0 : split, right = b>>24 ? w : split;
    vsfm::TrimSolidRow(s,left,right,body);
    if(left == right) return;
    if(backup) backup->SaveRow(y,x+left,x+right);
    if(left < split) PlainRow(dst,s,left,min(split,right),a,body);
    if(right > split) PlainRow(dst,s,max(split,left),right,b,body);
}

// Keep the video row hot between the backup and a plain source-over draw.
// A successful return consumes the whole piece, including any karaoke split.
bool DrawPlainVideo(const RasterizerNfo& info, COverlayGetter* color, bool body, vmod::FrameBackup& backup)
{
    const int split = info.Sung();
    if(!PlainFillActive(color,split,info.w) || color->late() || info.dither || info.mod_grad.maskOn ||
       info.mod_grad.borders || shares(&info) || !vsfm::HasAVX2() ||
       info.fx<0 || info.fy<0 || info.w>info.fw-info.fx || info.h>info.fh-info.fy ||
       !backup.Prepare(info.fbits)) return false;
    const byte* base = body ? info.s : info.src;
    // A plain getter returns a constant on either side of the split.
    const DWORD a = split ? color->getcolor1(0,0) : 0;
    const DWORD b = split < info.w ? color->getcolor2(0,0) : 0;
    vsfm::ParallelRows(info.h,info.w,[&](int first,int last) {
        for(int r=first; r<last; ++r)
        {
            DWORD* dst = (DWORD*)((char*)info.dst + (ptrdiff_t)info.pitch*r);
            const byte* s = base + (ptrdiff_t)2*info.overlayp*r;
            VideoRow(&backup,info.fy+r,info.fx,info.w,dst,s,split,a,b,body);
        }
    },16,128*1024);
    return true;
}
#endif

#if defined(_VSMOD) && !defined(_LUA)
// A run of flat single-colour bodies has no inter-line dependencies except
// the order in which they reach the same pixel. Split by destination rows,
// retaining script order within each band. Coverage is owned by the word
// until the next render, and is read only after PaintNoted has joined.
static const BYTE* BodyPixels(const SolidBody& b, const CRect&, CRect& clip, int& w, int& h, int& x, int& y)
{
    clip = b.clip;
    return b.word->Coverage(b.at.x, b.at.y, w, h, x, y, true);
}

static const BYTE* BodyPixels(const ParticleImage& b, const CRect& screen, CRect& clip, int& w, int& h, int& x, int& y)
{
    clip = screen;
    w = b.w; h = b.h; x = b.x; y = b.y;
    return b.src;
}

static DWORD OutlinePaint(const SolidBody&) { return 0; }
static DWORD OutlinePaint(const ParticleImage& b) { return b.outline; }
static bool FullBorder(const SolidBody&) { return false; }
static bool FullBorder(const ParticleImage& b) { return b.fillOutline; }

static void TrimInk(const SolidBody&, int&, int&, int&, int, CRect&) {}
static void TrimInk(const ParticleImage& b, int& x, int& y, int& w, int h, CRect& rc)
{
    const auto& c = b.trim;
    rc &= CRect(x+c.left,y+c.top,x+w-c.right,y+h-c.bottom);
    x += c.left; y += c.top;
    w -= c.left+c.right;
}

// A short run of large shapes can touch more pixels than thousands
// of particles. Split that run by destination rows too. The first
// walk only borrows masks and never changes the reported bounds.
static bool LargeRun(const SolidBody* bodies, size_t count)
{
    int64_t work = 0;
    for(size_t i = 0; i < count; ++i)
    {
        const SolidBody& b = bodies[i];
        if(!(b.color >> 24)) continue;
        int w, h, x, y;
        if(!b.word->Coverage(b.at.x, b.at.y, w, h, x, y, true)) continue;
        const CRect box = b.clip & CRect(x, y, x+w, y+h);
        if(!box.IsRectEmpty()) work += int64_t(box.Width()) * box.Height();
        if(work >= 256 * 1024) return true;
    }
    return false;
}
static bool LargeRun(const ParticleImage*, size_t) { return false; }

#if (defined(VMOD_NATIVE_REGION) || defined(_M_X64)) && !defined(VSFM_DISABLE_FULL_RUN)
// The row proof is made during scan conversion. Use it only after
// clipping, for a completely opaque body with no separate outline.
static bool CoversRun(const ParticleImage&, int, int, int, int) { return false; }
static bool CoversRun(const SolidBody& b, int x, int y, int w, int h)
{
    return (b.color >> 24) == 255 && b.word->FullBody(x,y,w,h);
}
#endif

#if defined(_M_X64) && !defined(VSFM_DISABLE_FLAT_RANGE)
// A particle always uses its original, padded image. Keep its bin small.
struct ParticleRange
{
    template<class F> bool blit(int, DWORD*, int, unsigned, F) const { return false; }
};
static ParticleRange BodyRange(const ParticleImage&, int, int) { return {}; }
static vsfm::FlatRange BodyRange(const SolidBody& body, int x, int y)
{
    const auto* rows = body.word->FlatRows();
    return {rows ? rows + y : nullptr, x};
}
#endif

template<bool trimmed = false, class Body>
static void DrawBodies(SubPicDesc& spd, CRect& bbox, const Body* bodies, size_t count)
{
    struct Blit
    {
        const BYTE* src;
        int stride, x, y, w, h;
        DWORD color, outline;
        bool full;
#if defined(_M_X64) && !defined(VSFM_DISABLE_FLAT_RANGE)
        decltype(BodyRange(*bodies,0,0)) range;
#endif
    };
    const int band = trimmed ? 12 : 32;
    const bool parallel = spd.h >= 2*band && spd.h <= 16384 &&
                          (count >= 512 || LargeRun(bodies, count));
    // Build independent lists for consecutive chunks. Each destination
    // band consumes them in script order, even for translucent shadows.
    const int rows = parallel ? (spd.h + band - 1) / band : 1;
    const int parts = trimmed && parallel ? min(16,1+(int)(count/6144)) : 1;
    std::vector<std::vector<Blit>> bins(rows*parts);
    CRect areas[16];
    auto collect = [&](int part)
    {
        CRect bounds(0,0,0,0);
        const size_t end = count*(part+1)/parts;
        auto* local = &bins[rows*part];
        for(int j = 0; j < rows; ++j) local[j].reserve(count/bins.size());
        for(size_t i = count*part/parts; i < end; ++i)
        {
            const Body& b = bodies[i];
            int x, y, w, h;
            CRect clip;
            const BYTE* src = BodyPixels(b, CRect(0, 0, spd.w, spd.h), clip, w, h, x, y);
            if(!src) continue;
            CRect visible = clip & CRect(x, y, x+w, y+h);
            if(visible.IsRectEmpty()) continue;
            bounds |= visible;
            if(!((b.color | OutlinePaint(b)) >> 24)) continue;
            // Keep the full reported bounds, even when the padded rows are empty.
            if(trimmed)
            {
                TrimInk(b,x,y,w,h,visible);
                if(visible.IsRectEmpty()) continue;
            }
#if (defined(VMOD_NATIVE_REGION) || defined(_M_X64)) && !defined(VSFM_DISABLE_FULL_RUN)
            if(!trimmed && CoversRun(b,visible.left-x,visible.top-y,visible.Width(),visible.Height()))
                src = nullptr;
#endif
            const int first = parallel ? visible.top / band : 0;
            const int last = parallel ? (visible.bottom - 1) / band : 0;
            for(int j = first; j <= last; ++j)
            {
                const int top = parallel ? max(visible.top, j*band) : visible.top;
                const int bottom = parallel ? min(visible.bottom, (j+1)*band) : visible.bottom;
                const BYTE* firstRow = src ? src + 2*((size_t)(top-y)*w + visible.left-x) : nullptr;
                local[j].push_back({firstRow, 2*w,
                                   visible.left, top, visible.Width(), bottom-top, b.color, OutlinePaint(b), FullBorder(b)
#if defined(_M_X64) && !defined(VSFM_DISABLE_FLAT_RANGE)
                                   , BodyRange(b, visible.left-x, top-y)
#endif
                                 });
            }
        }
        areas[part] = bounds;
    };
    if(parts > 1) vsfm::DrawingJobs(parts,collect);
    else collect(0);
    CRect visible(0,0,0,0);
    for(int i = 0; i < parts; ++i) visible |= areas[i];
    if(visible.IsRectEmpty()) return;
    DrawGlows();
    bbox |= visible;
#ifdef VMOD_CSRI
    spd.Preserve(visible);
#endif

    vsfm::DrawingJobs(rows, [&](int index)
    {
        for(int part = 0; part < parts; ++part)
        for(const Blit& b : bins[part*rows+index])
        {
#ifdef _M_X64
            if(trimmed)
            {
                BYTE* dst = (BYTE*)spd.bits + (ptrdiff_t)b.y*spd.pitch + 4*b.x;
                vsfm::StampPixels(dst, spd.pitch, b.src, b.stride, b.w, b.h, b.color, b.outline, b.full);
                continue;
            }
#endif
#if (defined(VMOD_NATIVE_REGION) || defined(_M_X64)) && !defined(VSFM_DISABLE_FULL_RUN)
            if(!b.src)
            {
                for(int r = 0; r < b.h; ++r)
                {
                    DWORD* dst = (DWORD*)((char*)spd.bits + (ptrdiff_t)(b.y+r)*spd.pitch) + b.x;
                    std::fill_n(dst,b.w,b.color & 0xffffff);
                }
                continue;
            }
#endif
            for(int r = 0; r < b.h; ++r)
            {
                DWORD* dst = (DWORD*)((char*)spd.bits + (ptrdiff_t)(b.y+r)*spd.pitch) + b.x;
                const BYTE* src = b.src + (ptrdiff_t)r*b.stride;
#if defined(_M_X64) && !defined(VSFM_DISABLE_FLAT_RANGE)
                // Do not round a borrowed strip's last load up to eight
                // pixels. A full reader can still initialize its neighbours.
                if(b.range.blit(r,dst,b.w,b.color,[&](int x,int z) {
                    PlainRow(dst,src,x,z,b.color,true);
                })) continue;
#endif
                // As in PaintOutline: a fully opaque body covers the centre,
                // otherwise use widened coverage minus the body.
                if(b.outline >> 24) PlainRow<false,true>(dst, src + b.full, 0, b.w, b.outline, b.full);
                if(b.color >> 24) PlainRow<false,true>(dst, src, 0, b.w, b.color, true);
            }
        }
        _mm256_zeroupper();
    });
}

void DrawParticles(SubPicDesc& spd, CRect& bbox, const ParticleImage* images, size_t count, bool dynamic)
{
    // Small animated drawings can be packed into a very narrow strip.
    if(dynamic) DrawBodies<true>(spd, bbox, images, count);
    else DrawBodies(spd, bbox, images, count);
}

void DrawSolidRun(SubPicDesc& spd, CRect& bbox, const SolidBody* bodies, size_t count)
{
#ifdef VSFM_PLAIN_BATCH
    if(auto* batch = PlainBatch::Current())
    {
#ifndef VSFM_DISABLE_SOLID_JOIN
        if(batch->Solids(spd,bbox,bodies,count)) return;
#endif
        batch->Flush();
    }
#endif
    DrawBodies(spd, bbox, bodies, count);
}
#endif

#ifdef _VSMOD
// A pixel covered by a single ring needs only that ring's colour. For
// samples straddling two colours, retain the scalar, alpha-weighted mix.
bool COverlayBorders::DrawSolid(COverlayMixer& mixer)
{
    RasterizerNfo* const info = mixer.Info;
    if(!in->plain() || width < 24 || info->mod_blendMode!=BLEND_NORMAL || shares(info) ||
        (body && info->s!=src+1) || !vsfm::HasAVX2()) return false;
    const DWORD first = in->getcolor1(0,0);
#ifdef _M_X64
    const bool opaquePair = n == 1 && (first & color[0]) >= 0xff000000u;
#endif
    const bool isolated = s_isolated;
    vsfm::ParallelRows(height,width,[&](int a,int b)
    {
        s_isolated = isolated;
        const __m128i low = _mm_set1_epi16(255), none = _mm_setzero_si128();
        const __m256i zero = _mm256_setzero_si256();
        const __m256i rgb = _mm256_set1_epi32(0xffffff), whole = _mm256_set1_epi16(255);
        const __m256i half = _mm256_set1_epi32(128);
        for(int r=a; r<b; r++)
        {
            DWORD* dst = (DWORD*)((char*)info->dst + (ptrdiff_t)r * info->pitch);
            const size_t row = (size_t)r * pitch*2;
            const int y = height-1-r;
            int x=0;
            for(; x+8<=width; x+=8)
            {
                const size_t at = row+2*x;
                const __m128i pair = _mm_loadu_si128((const __m128i*)(src+at));
                const __m128i start = body ? none : _mm_and_si128(pair,low);
                const __m128i end = _mm_srli_epi16(pair,8);
                const __m128i coverage = _mm_subs_epu16(end,start);
                if(_mm_movemask_epi8(_mm_cmpeq_epi16(coverage,none))==0xffff) continue;
#ifdef _M_X64
                // With one opaque ring and full coverage, the two ink
                // weights are the inner mask and its complement. No video
                // contributes and the inverse coverage byte is zero.
                if(opaquePair && _mm_testc_si128(coverage,low))
                {
                    const __m128i z = _mm_loadu_si128((const __m128i*)(edge[0]+at));
                    const __m256i outer = _mm256_set1_epi32(color[0] & 0xffffff);
                    const __m256i fill = _mm_testz_si128(z,low) ? outer :
                        _mm_testc_si128(z,low) ? _mm256_set1_epi32(first & 0xffffff) :
                        vsfm::StampInk(first).Blend(outer,_mm_and_si128(z,low));
                    _mm256_storeu_si256((__m256i*)(dst+x),fill);
                    continue;
                }
#endif
                __m128i mixed = none;
                __m256i col = _mm256_set1_epi32((int)color[n-1]);
                for(int i=n-1; i>=0; i--)
                {
                    const __m128i z = _mm_loadu_si128((const __m128i*)(edge[i]+at-(i&1)));
                    const __m128i cut = (i&1) ? _mm_srli_epi16(z,8) : _mm_and_si128(z,low);
                    const __m128i beyond = _mm_cmpgt_epi16(end,cut);
                    mixed = _mm_or_si128(mixed,_mm_and_si128(beyond,_mm_cmpgt_epi16(cut,start)));
                    const __m256i inner = _mm256_set1_epi32((int)(i ? color[i-1] : first));
                    col = _mm256_blendv_epi8(inner,col,_mm256_cvtepi16_epi32(beyond));
                }
                const int bits = _mm_movemask_epi8(mixed);
                if(bits)
                {
                    __declspec(align(32)) DWORD pixel[8];
                    _mm256_store_si256((__m256i*)pixel,col);
                    for(int k=0; k<8; k++)
                        if(bits & (1<<(2*k))) pixel[k] = getcolor1(x+k,y);
                    col = _mm256_load_si256((const __m256i*)pixel);
                }
                const __m256i t = _mm256_add_epi32(half,_mm256_mullo_epi32(
                    _mm256_cvtepu16_epi32(coverage),_mm256_srli_epi32(col,24)));
                const __m256i opacity = _mm256_srli_epi32(_mm256_add_epi32(t,_mm256_srli_epi32(t,8)),8);
                const __m256i rep = _mm256_or_si256(opacity,_mm256_slli_epi32(opacity,16));
                const __m256i lo = _mm256_unpacklo_epi32(rep,rep), hi = _mm256_unpackhi_epi32(rep,rep);
                const __m256i d = _mm256_loadu_si256((const __m256i*)(dst+x));
                col = _mm256_and_si256(col,rgb);
                const __m256i u = _mm256_add_epi16(_mm256_mullo_epi16(_mm256_unpacklo_epi8(d,zero),_mm256_sub_epi16(whole,lo)),
                                                   _mm256_mullo_epi16(_mm256_unpacklo_epi8(col,zero),lo));
                const __m256i v = _mm256_add_epi16(_mm256_mullo_epi16(_mm256_unpackhi_epi8(d,zero),_mm256_sub_epi16(whole,hi)),
                                                   _mm256_mullo_epi16(_mm256_unpackhi_epi8(col,zero),hi));
                const __m256i out = _mm256_packus_epi16(Over255(u),Over255(v));
                _mm256_storeu_si256((__m256i*)(dst+x),out);
            }
            _mm256_zeroupper();
            for(; x<width; x++)
            {
                const size_t at = row+2*x;
                const int cover = src[at+1] - (body ? 0 : src[at]);
                if(cover>0) mixer.PixMix(dst+x,getcolor1(x,y),(BYTE)cover,BLEND_NORMAL);
            }
        }
    },4,4096);
    return true;
}

// an 8 x 8 ordered dither, thresholds in (0, 1): the pixel's place in the pattern, by the bits of x and of x ^ y, the
// lowest first
static inline float Threshold8(int x, int y)
{
    const int a = x ^ y;
    return (((a & 1) << 5 | (y & 1) << 4 | (a & 2) << 2 | (y & 2) << 1 | (a & 4) >> 1 | (y & 4) >> 2) + 0.5f) * (1 / 64.0f);
}

// a pixel with a of it covered by the colour p (blue, green, red, 0 to 255), by a blend mode, in floats and rounded up by t.
// iso: into a group's layer
static __forceinline void FineMix(DWORD& dst, const float* p, float a, float t, MOD_BLEND mode, bool iso, bool share, float light)
{
    const __m128 full = _mm_set_ps(0, 255, 255, 255);
    const __m128i zero = _mm_setzero_si128();
    __m128 s = _mm_and_ps(_mm_loadu_ps(p), _mm_castsi128_ps(_mm_set_epi32(0, -1, -1, -1)));
    const __m128 d = _mm_cvtepi32_ps(_mm_unpacklo_epi16(_mm_unpacklo_epi8(_mm_cvtsi32_si128(dst), zero), zero));
    if (mode == BLEND_ADD && !iso) s = _mm_min_ps(_mm_add_ps(s, d), full);
    else if (mode == BLEND_SCREEN && !iso)
        s = _mm_sub_ps(full, _mm_mul_ps(_mm_mul_ps(_mm_sub_ps(full, s), _mm_sub_ps(full, d)), _mm_set1_ps(1.0f / 255)));
    else if (mode != BLEND_NORMAL)
    {
        // the other modes count in whole levels
        const __m128i q = _mm_cvttps_epi32(_mm_add_ps(s, _mm_set1_ps(0.5f)));
        DWORD rgb = (DWORD)_mm_cvtsi128_si32(_mm_packus_epi16(_mm_packs_epi32(q, q), zero)) & 0xffffff;
        if (iso)
        {
            groupAtop(&dst, rgb, (DWORD)(min(a, 1.0f) * 255 + t), mode, light);
            return;
        }
        const DWORD lit = passLight(dst, blendMixColor(&dst, &rgb, mode), mode, light) & 0xffffff;
        s = _mm_cvtepi32_ps(_mm_unpacklo_epi16(_mm_unpacklo_epi8(_mm_cvtsi32_si128((int)lit), zero), zero));
    }
    // the alpha byte, the transparency left, goes to 0. It is rounded the other way: where the colour is
    // brighter by a part of a level, the video under it is let through by so much less
    const __m128 o = _mm_add_ps(_mm_add_ps(d, _mm_mul_ps(_mm_sub_ps(s, d), _mm_set1_ps(a))), _mm_set_ps(1 - t, t, t, t));
    const __m128i q = _mm_cvttps_epi32(o);
    const DWORD before = dst;
    dst = (DWORD)_mm_cvtsi128_si32(_mm_packus_epi16(_mm_packs_epi32(q, q), zero));
    if (share)
    {
        const __m128i sq = _mm_cvttps_epi32(_mm_add_ps(s, _mm_set1_ps(0.5f)));
        dst = (dst & 0xffffff) | shareAlpha(before, (DWORD)_mm_cvtsi128_si32(_mm_packus_epi16(_mm_packs_epi32(sq, sq), zero)),
                                            (DWORD)(min(a, 1.0f) * 255 + 0.5f));
    }
}

#if defined(_M_X64)
// Keep coverage times opacity rounded before the division by 255.
// Reassociating the two products moves some pixels across a dither threshold.
#pragma float_control(precise, on, push)
template<int Shift>
static __forceinline __m256i FineChannel8(__m256i old, float color, __m256 alpha, __m256 threshold)
{
    const __m256 d = _mm256_cvtepi32_ps(_mm256_and_si256(_mm256_srli_epi32(old,Shift),_mm256_set1_epi32(255)));
    const __m256 diff = _mm256_sub_ps(_mm256_set1_ps(color),d);
    const __m256 value = _mm256_add_ps(d,_mm256_mul_ps(diff,alpha));
    return _mm256_slli_epi32(_mm256_cvttps_epi32(_mm256_add_ps(value,threshold)),Shift);
}

// The threshold pattern repeats every eight pixels. Preserve FineMix's
// multiply and round order, including the complementary alpha threshold.
static __declspec(noinline) int FineRow8(const RasterizerNfo& I, DWORD* dst, int y,
                                         const float* color, bool body, int plane)
{
    float t[8];
    for(int i=0; i<8; ++i) t[i] = Threshold8(I.ditherX+i,I.ditherY+y);
    const auto threshold = _mm256_loadu_ps(t);
    const auto inverse = _mm256_sub_ps(_mm256_set1_ps(1),threshold);
    const auto opacity = _mm256_set1_ps(color[3]);
    const auto scale = _mm256_set1_ps(1/(255.0f*vsfm::kFineCovered));
    const ptrdiff_t row = ptrdiff_t(I.overlayp)*y;
    int x = 0;
    for(; x+8<=I.w; x+=8)
    {
        auto coverage = [&](int k) {
            if(I.fine[k]) return _mm_loadu_si128((const __m128i*)(I.fine[k]+row+x));
            const auto v = _mm_loadu_si128((const __m128i*)(I.src+2*(row+x)));
            return k ? _mm_and_si128(v,_mm_set1_epi16(-256)) : _mm_slli_epi16(v,8);
        };
        const auto cover = body ? coverage(plane) : _mm_subs_epu16(coverage(1),coverage(0));
        if(_mm_testz_si128(cover,cover)) continue;
        const auto amount = _mm256_cvtepi32_ps(_mm256_cvtepu16_epi32(cover));
        const auto alpha = _mm256_mul_ps(_mm256_mul_ps(amount,opacity),scale);
        const auto old = _mm256_loadu_si256((const __m256i*)(dst+x));
        const auto b = FineChannel8<0>(old,color[0],alpha,threshold);
        const auto g = FineChannel8<8>(old,color[1],alpha,threshold);
        const auto r = FineChannel8<16>(old,color[2],alpha,threshold);
        const auto a = FineChannel8<24>(old,0,alpha,inverse);
        _mm256_storeu_si256((__m256i*)(dst+x),_mm256_or_si256(_mm256_or_si256(b,g),_mm256_or_si256(r,a)));
    }
    _mm256_zeroupper();
    return x;
}
#pragma float_control(pop)
#endif

// \dither: a piece mixed in floats and rounded up or down by an even pattern, so that a soft edge, a gradient or a fade
// shows no steps where its levels are far apart. What comes out as a whole level is that level: the thresholds lie
// between 0 and 1. The mean over the pattern is what the mixing gave. Alpha: the clip mask, or NULL
static void DitherDraw(const RasterizerNfo* I, COverlayGetter* Color, COverlayGetter* Alpha, bool Body)
{
    const int H = I->h, W = I->w;
    const int gran = I->Sung();
    const int own = I->s != I->src ? 1 : 0; // the plane that is the body: with the border drawn at once, the border's
    const MOD_BLEND mode = I->mod_blendMode;
    const bool iso = s_isolated && mode != BLEND_NORMAL, was = s_isolated, plain = Color->plain();
    const bool share = shares(I);
    vsfm::ParallelRows(H, W, [&](int r0, int r1)
    {
        s_isolated = was;
        __declspec(align(16)) float one[4], two[4], c[4];
        if (plain)
        {
            Color->fine1(0, 0, one);
            Color->fine2(0, 0, two);
        }
#if defined(_M_X64)
        const float* solid = gran==W ? one : two;
        bool fast = plain && !Alpha && !share && mode==BLEND_NORMAL && W>=8 &&
                    (!gran || gran==W) && vsfm::HasAVX2();
        for(int i=0; fast && i<4; ++i)
            fast = solid[i]>=0 && solid[i]<=255;
#endif
        for (int r = r0; r < r1; r++)
        {
            const int h = H - 1 - r;
            DWORD* const dst = (DWORD*)((char*)I->dst + (ptrdiff_t)I->pitch * r);
            I->SaveVideoRow(r);
            int x = 0;
#if defined(_M_X64)
            if(fast) x = FineRow8(*I,dst,r,solid,Body,own);
#endif
            for (; x < W; x++)
            {
                const int cover = Body ? I->cover(own, x, r) : I->cover(1, x, r) - I->cover(0, x, r);
                if (cover <= 0) continue;
                const float* p = x < gran ? one : two;
                if (!plain)
                {
                    if (x < gran) Color->fine1(x, h, c);
                    else Color->fine2(x, h, c);
                    p = c;
                }
                float a = cover * p[3] * (1 / (255.0f * vsfm::kFineCovered));
                if (Alpha) a *= (x < gran ? Alpha->getcolor1(x, h) : Alpha->getcolor2(x, h)) * (1 / 255.0f);
                if (!(a > 0)) continue;
                FineMix(dst[x], p, a, Threshold8(I->ditherX + x, I->ditherY + r), mode, iso, share, I->hdrK);
            }
        }
    }, 4, Color->costly() ? 2048 : 16384);
}

void DrawHeld(RasterizerNfo* I, COverlayGetter* Color, COverlayGetter* Alpha, bool Body, MatteDepth* deep, int id)
{
    const int H = I->h, W = I->w;
    const int gran = I->Sung();
    const int own = I->s != I->src ? 1 : 0;
    const MOD_GRADIENT& g = I->mod_grad;
    const MOD_BLEND mode = I->mod_blendMode;
    const bool iso = s_isolated && mode != BLEND_NORMAL, share = shares(I), laid = mode == BLEND_NORMAL && !share;
    vsfm::ParallelRows(H, W, [&](int r0, int r1)
    {
        float c[4];
        for (int r = r0; r < r1; r++)
        {
            const int h = H - 1 - r, y = g.scrBottom - (h + g.clipDiff);
            DWORD* const dst = (DWORD*)((char*)I->dst + (ptrdiff_t)I->pitch * r);
            for (int x = 0; x < W; x++)
            {
                const int cover = Body ? I->cover(own, x, r) : I->cover(1, x, r) - I->cover(0, x, r);
                if (cover <= 0) continue;
                if (x < gran) Color->fine1(x, h, c);
                else Color->fine2(x, h, c);
                float a = cover * c[3] * (1 / (255.0f * vsfm::kFineCovered));
                if (Alpha) a *= (x < gran ? Alpha->getcolor1(x, h) : Alpha->getcolor2(x, h)) * (1 / 255.0f);
                if (!(a > 0)) continue;
                const int X = g.scrLeft + g.xoffset + x;
                const float up = I->dither ? Threshold8(I->ditherX + x, I->ditherY + r) : 0.5f;
                if (g.matteChan != MOD_GRADIENT::Front)
                {
                    MatteOnto onto;
                    if (!g.matteOnto(X, y, onto)) continue;
                    if (laid) dst[x] = onto.Laid(dst[x], a, c, up);
                    else
                    {
                        float beside[4], on[2][4];
                        onto.Part(dst[x], beside, on);
                        for (int k = 0; k < 2; k++)
                        {
                            if (!(onto.share[k] > 0) || !(onto.level[k] > 0)) continue;
                            DWORD card = onto.Card(on[k], k);
                            FineMix(card, c, a * onto.level[k], up, mode, iso, share, I->hdrK);
                            onto.Set(on[k], k, card);
                        }
                        dst[x] = MatteOnto::Whole(beside, on);
                    }
                    if (deep) deep->Put(X, y, id, a * onto.Seen(), a, c, dst[x]);
                    continue;
                }
                MatteHold hold;
                g.matteHold(X, y, hold);
                if (laid) dst[x] = hold.Under(dst[x], a, c, up);
                else if (hold.left >= 1) FineMix(dst[x], c, a, up, mode, iso, share, I->hdrK);
                else if (hold.left > 0)
                {
                    DWORD behind = hold.Behind(dst[x]);
                    FineMix(behind, c, a, up, mode, iso, share, I->hdrK);
                    dst[x] = hold.Join(behind);
                }
                if (deep) deep->Put(X, y, id, a * hold.left, a, c, dst[x]);
            }
        }
    }, 4, 2048);
}

void NoteDepth(RasterizerNfo* I, COverlayGetter* Color, COverlayGetter* Alpha, bool Body, MatteDepth& deep, int id)
{
    const int H = I->h, W = I->w;
    const int gran = I->Sung();
    const int own = I->s != I->src ? 1 : 0;
    const MOD_GRADIENT& g = I->mod_grad;
    vsfm::ParallelRows(H, W, [&](int r0, int r1)
    {
        float c[4];
        for (int r = r0; r < r1; r++)
        {
            const int h = H - 1 - r, y = g.scrBottom - (h + g.clipDiff);
            const DWORD* const dst = (const DWORD*)((const char*)I->dst + (ptrdiff_t)I->pitch * r);
            for (int x = 0; x < W; x++)
            {
                const int cover = Body ? I->cover(own, x, r) : I->cover(1, x, r) - I->cover(0, x, r);
                if (cover <= 0) continue;
                const int X = g.scrLeft + g.xoffset + x;
                if (deep.Alone(X, y, id))
                {
                    deep.Put(X, y, id, 0, 0, NULL, dst[x]);
                    continue;
                }
                float a = cover * (1.0f / vsfm::kFineCovered);
                if (Color->late())
                {
                    float takes[3];
                    Color->over(x, h, x >= gran, c, takes);
                    for (int k = 0; k < 3; k++) c[k] = c[3] > 0 ? c[k] / c[3] * 255 : 0;
                    a *= c[3];
                }
                else
                {
                    if (x < gran) Color->fine1(x, h, c);
                    else Color->fine2(x, h, c);
                    a *= c[3] * (1 / 255.0f);
                }
                if (Alpha) a *= (x < gran ? Alpha->getcolor1(x, h) : Alpha->getcolor2(x, h)) * (1 / 255.0f);
                deep.Put(X, y, id, a, a, c, dst[x]);
            }
        }
    }, 4, 8192);
}

// a piece whose colours are late. Alpha: the clip mask, or NULL
static void LateDraw(const RasterizerNfo* I, COverlayGetter* Color, COverlayGetter* Alpha, bool Body)
{
    const int H = I->h, W = I->w;
    const int gran = I->Sung();
    const int own = I->s != I->src ? 1 : 0;
    const bool iso = s_isolated;
    vsfm::ParallelRows(H, W, [&](int r0, int r1)
    {
        for (int r = r0; r < r1; r++)
        {
            const int h = H - 1 - r;
            DWORD* const dst = (DWORD*)((char*)I->dst + (ptrdiff_t)I->pitch * r);
            for (int x = 0; x < W; x++)
            {
                const int cover = Body ? I->cover(own, x, r) : I->cover(1, x, r) - I->cover(0, x, r);
                if (cover <= 0) continue;
                float a = cover * (1.0f / vsfm::kFineCovered), add[4], takes[3];
                if (Alpha) a *= (x < gran ? Alpha->getcolor1(x, h) : Alpha->getcolor2(x, h)) * (1 / 255.0f);
                if (!(a > 0)) continue;
                Color->over(x, h, x >= gran, add, takes);
                dst[x] = overLate(dst[x], Color->under(x, h), add, takes, a, iso, I->dither ? Threshold8(I->ditherX + x, I->ditherY + r) : 0.5f);
            }
        }
    }, 4, 8192);
}
#endif

#ifdef _VSMOD
// Keep the original double precision levels and truncation before applying
// the piece's coverage. A screen matte has only 256 possible inputs.
bool COverlayMasked::DrawPlainMask(RasterizerNfo* info, bool body, bool rangesOnly)
{
    const MOD_GRADIENT& g = mod_grad;
    const int w = info->w, h = info->h;
    if(!in->plain() || g.maskOn != 2 || g.matteChan == 1 || unsigned(g.matteChan) > 4 ||
       w < 32 || (size_t)w*h < 4096 || info->mod_blendMode != BLEND_NORMAL || shares(info)) return false;
    const bool projected = g.matteCard && g.matteOwn;
    if(rangesOnly && (projected || !g.matteBits)) return false;
    // A missing screen group samples transparent black. Keep the original
    // draw for inverted or shifted levels that give this sample any opacity.
    if(!g.matteBits) return !projected && g.maskLevel(0.0) == 0.0;
#ifndef VMOD_PORTABLE
    if(projected || !vsfm::HasAVX2()) return false;
#endif
    const __int64 x0 = (__int64)g.scrLeft + g.xoffset;
    const __int64 y0 = (__int64)g.scrBottom - g.clipDiff - (h-1);
    if(!projected && (x0 < 0 || y0 < 0 || x0+w > g.matteW || y0+h > g.matteH)) return false;
    const uintptr_t dst = (uintptr_t)info->dst, src = (uintptr_t)g.matteBits;
    if(dst >= src && dst-src < (size_t)g.matteW*g.matteH*sizeof(DWORD)) return false;
    const DWORD c1 = in->getcolor1(0,0), c2 = in->getcolor2(0,0);
    const int split = info->Sung();
    const byte* base = body ? info->s : info->src;
#ifdef VMOD_PORTABLE
    if(projected)
    {
        if(x0<INT_MIN || x0+w>INT_MAX || y0<INT_MIN || y0+h>INT_MAX) return false;
        auto draw = [&](int begin, int end) {
            for(int r=begin; r<end; ++r)
            {
                DWORD* out = (DWORD*)((char*)info->dst + (ptrdiff_t)info->pitch*r);
                const byte* s = base + (ptrdiff_t)2*info->overlayp*r;
                for(int x=0; x<w; ++x)
                {
                    const int k = body ? s[2*x] : s[2*x+1]-s[2*x];
                    const DWORD color = x<split ? c1 : c2;
                    if(k<=0 || !(color>>24)) continue;
                    double level[3];
                    g.groupMatte((int)x0+x,(int)y0+r,level);
                    const DWORD a = ((color>>24)*(DWORD)(level[0]*256))>>8;
                    out[x] = ColourOver(out[x],color,Of255(k*a));
                }
            }
        };
#ifdef VMOD_WEB_HELPERS
        vsfm::WebRows(h,w,draw,8,8192);
#else
        vsfm::ParallelRows(h,w,draw,8,8192);
#endif
        return true;
    }
#endif
    int table[2][256];
    for(int k=0; k<256; k++)
    {
        const double t = (g.matteChan ? k : 255-k) / 255.0;
        const DWORD a = (DWORD)(g.maskLevel(t)*256);
        table[0][k] = ((c1 >> 24)*a) >> 8;
        table[1][k] = ((c2 >> 24)*a) >> 8;
    }
    const int shift = g.matteChan ? 8*(4-g.matteChan) : 24;
    const DWORD* screen = g.matteBits + (size_t)y0*g.matteW + (size_t)x0;
#if (defined(_M_X64) || defined(__wasm_simd128__)) && !defined(VSFM_DISABLE_FLAT_RANGE)
    // An opaque single-interval writer proves the two constant regions
    // without sampling the group. The strips still read the exact stored
    // alpha and use the ordinary levels table, including its truncation.
    if(body && info->s == info->src && !projected && !g.matteChan &&
#ifndef __wasm_simd128__
       vsfm::HasAVX2() &&
#endif
       (!split || split == w) && size_t(w)*h >= 32768)
    {
        const DWORD ink = split ? c1 : c2;
        const int* lut = table[split ? 0 : 1];
        const int64_t first = int64_t(dst), last = first + int64_t(h-1)*info->pitch;
        const int64_t bytes = int64_t(w)*4;
        const int64_t maskEnd = int64_t(src) + int64_t(g.matteW)*g.matteH*4;
        const bool separate = (first >= maskEnd && last >= maskEnd) ||
                              (first+bytes <= int64_t(src) && last+bytes <= int64_t(src));
        if(separate && (info->pitch >= bytes || info->pitch <= -bytes) &&
           lut[255] == 0 && lut[0] == int(ink >> 24))
        for(int i = 0; i < Rasterizer::s_groupLayerCount; ++i)
        {
            const auto& layer = Rasterizer::s_groupLayers[i];
            if(layer.bits != g.matteBits || !layer.ranges ||
               layer.w != g.matteW || layer.h != g.matteH) continue;
            const int ox = int(x0)-layer.x, oy = int(y0)-layer.y;
            vsfm::DrawingRows(h,w,[&](int begin, int end) {
                for(int r = begin; r < end; ++r)
                {
                    if(unsigned(oy+r) >= unsigned(layer.ranges->h)) continue;
                    const auto& row = layer.ranges->rows[oy+r];
                    if(row.lo >= row.hi) continue;
                    DWORD* out = (DWORD*)((char*)info->dst + ptrdiff_t(info->pitch)*r);
                    const byte* s = base + ptrdiff_t(2)*info->overlayp*r;
                    const DWORD* matte = screen + size_t(g.matteW)*r;
                    row.paint(ox,0,w,[&](int x, int z) {
                        for(; x < z; ++x)
                        {
                            const int k = s[2*x];
                            if(k) out[x] = ColourOver(out[x],ink,Of255(k*lut[matte[x] >> 24]));
                        }
                    });
                    const int a = max(0,int(row.left)-ox), b = min(w,int(row.right)-ox);
                    if(a < b) PlainRow(out,s,a,b,ink,true);
                }
            },16,131072);
            return true;
        }
    }
#endif
    if(rangesOnly) return false;
#if defined(__wasm_simd128__) && !defined(VSFM_DISABLE_MASK_RAMP)
    // Only use a direct alpha ramp after checking every possible table
    // result. Keep projected, channel, split and overlapping reads unchanged.
    if(shift == 24 && (!split || split == w) && (!body || info->s == info->src) &&
       size_t(w)*h >= 32768)
    {
        const int64_t first = int64_t(dst), last = first + int64_t(h-1)*info->pitch;
        const int64_t bytes = int64_t(w)*4;
        const int64_t maskEnd = int64_t(src) + int64_t(g.matteW)*g.matteH*4;
        const bool separate = (first >= maskEnd && last >= maskEnd) ||
                              (first+bytes <= int64_t(src) && last+bytes <= int64_t(src));
        const DWORD ink = split ? c1 : c2;
        const int* lut = table[split ? 0 : 1];
        if(separate && (info->pitch >= bytes || info->pitch <= -bytes) &&
           vsfm::IsMaskRamp(lut,ink,shift))
        {
            if(!(ink>>24)) return true;
            vsfm::DrawingRows(h,w,[&](int begin, int end) {
                const auto low = wasm_i16x8_splat(255);
                const auto solid = wasm_i32x4_splat(ink&0xffffff);
                const auto opacity = wasm_i16x8_splat(ink>>24);
                for(int r=begin; r<end; ++r)
                {
                    DWORD* out = (DWORD*)((char*)info->dst + ptrdiff_t(info->pitch)*r);
                    const byte* row = base + ptrdiff_t(2)*info->overlayp*r;
                    const DWORD* m = screen + size_t(g.matteW)*r;
                    int x = 0;
                    for(; x+8<=w; x+=8)
                    {
                        const auto pair = wasm_v128_load(row+2*x);
                        const auto in = wasm_v128_and(pair,low);
                        const auto k = body ? in : wasm_u16x8_sub_sat(wasm_u16x8_shr(pair,8),in);
                        if(!wasm_v128_any_true(k)) continue;
                        const auto a = wasm_v128_load(m+x), b = wasm_v128_load(m+x+4);
                        // Stored alpha is inverted. Duplicate each alpha byte
                        // and keep its complemented low byte in a 16-bit lane.
                        const auto raw = wasm_i8x16_shuffle(a,b,3,3,7,7,11,11,15,15,
                                                              19,19,23,23,27,27,31,31);
                        const auto level = wasm_v128_andnot(low,raw);
                        if(!wasm_v128_any_true(level)) continue;
                        if((ink>>24)==255 && wasm_i16x8_all_true(
                                wasm_i16x8_eq(wasm_v128_and(level,k),low)))
                        {
                            wasm_v128_store(out+x,solid);
                            wasm_v128_store(out+x+4,solid);
                            continue;
                        }
                        // floor(level*256/255) equals level + (level==255).
                        const auto scale = wasm_i16x8_sub(level,wasm_i16x8_eq(level,low));
                        const auto alpha = wasm_u16x8_shr(wasm_i16x8_mul(opacity,scale),8);
                        const auto weight = Rounded255(wasm_i16x8_mul(k,alpha));
                        const auto left = wasm_i16x8_shuffle(weight,weight,0,0,1,1,2,2,3,3);
                        const auto right = wasm_i16x8_shuffle(weight,weight,4,4,5,5,6,6,7,7);
                        wasm_v128_store(out+x,MixFour(wasm_v128_load(out+x),solid,left));
                        wasm_v128_store(out+x+4,MixFour(wasm_v128_load(out+x+4),solid,right));
                    }
                    for(; x<w; ++x)
                    {
                        const int k = body ? row[2*x] : row[2*x+1]-row[2*x];
                        if(k>0) out[x] = ColourOver(out[x],ink,Of255(k*lut[m[x]>>24]));
                    }
                }
            },16,131072);
            return true;
        }
    }
#endif
    const bool packed = vsfm::HasAVX2();
#if defined(_M_X64) && !defined(VSFM_DISABLE_MASK_RAMP)
    // Exclude overlap in either direction, including a bottom-up destination.
    const int64_t offset = int64_t(h-1) * info->pitch;
    const bool separate = dst < src ? src - dst >= 4*size_t(w) + size_t(offset > 0 ? offset : 0)
                                   : dst - src >= 4*size_t(g.matteW)*g.matteH + size_t(offset < 0 ? -offset : 0);
    const bool ramp = packed && separate && w >= 48 && size_t(w)*h >= 32768 &&
        (!split || vsfm::IsMaskRamp(table[0],c1,shift)) &&
        (split == w || vsfm::IsMaskRamp(table[1],c2,shift));
#endif
    vsfm::ParallelRows(h, w, [&](int begin, int end) {
        for(int r=begin; r<end; r++)
        {
            DWORD* out = (DWORD*)((char*)info->dst + (ptrdiff_t)info->pitch*r);
            const byte* coverage = base + (ptrdiff_t)2*info->overlayp*r;
            const DWORD* matte = screen + (size_t)g.matteW*r;
            if(!packed)
            {
                for(int x=0; x<w; ++x)
                {
                    const int k = body ? coverage[2*x] : coverage[2*x+1]-coverage[2*x];
                    if(k<=0) continue;
                    const int a = table[x>=split][(matte[x]>>shift)&255];
                    out[x] = ColourOver(out[x],x<split ? c1 : c2,Of255(k*a));
                }
                continue;
            }
#if defined(_M_X64) && !defined(VSFM_DISABLE_MASK_RAMP)
            if(ramp)
            {
                auto slice = [&](int x, int last, DWORD color, const int* levels)
                {
                    BYTE* const d = (BYTE*)(out+x);
                    const BYTE* const m = (const BYTE*)(matte+x);
                    x += body ? vsfm::MaskRampPixels<true>(d,coverage+2*x,m,last-x,color,shift)
                              : vsfm::MaskRampPixels<false>(d,coverage+2*x,m,last-x,color,shift);
                    if(x < last) PlainRow<true>(out,coverage,x,last,color,body,matte,levels,shift);
                };
                if(split) slice(0,split,c1,table[0]);
                if(split < w) slice(split,w,c2,table[1]);
                continue;
            }
#endif
            if(split) PlainRow<true>(out, coverage, 0, split, c1, body, matte, table[0], shift);
            if(split < w) PlainRow<true>(out, coverage, split, w, c2, body, matte, table[1], shift);
        }
    }, 12, 65536);
    return true;
}
#endif

#ifdef _VSMOD
// Whether a gradient or a noise that fills all of a piece is worked out by the row (gradientRow, noiseRow).
// Perspective coordinates and wrapped colours stay on the scalar path, and so do small scales (MinSpanScale) where
// four pixels of different lattice cells cannot be worked out together.
static bool FillsRows(const MOD_GRADIENT* g, int slot, int gran, int W, int H, bool Body)
{
    if(!g || !Body || (!gran && g->mode[slot] != 1) || !vsfm::HasAVX2()) return false;
    if(g->mode[slot] != 3) return g->packedGradient(slot, W, H);
    const MOD_NOISE& n = g->noise[slot];
    return n.screen != 2 && n.scale >= MinSpanScale && n.octaves >= 1 && n.octaves <= 6;
}

static inline bool VerticalGradient(const MOD_GRADIENT* g, int slot, const RasterizerNfo* info)
{
    return g && g->mode[slot]==1 && g->width>0 && g->height>0 &&
        info->mod_blendMode==BLEND_NORMAL && !shares(info) &&
        g->color[slot][0]==g->color[slot][1] && g->color[slot][2]==g->color[slot][3] &&
        g->alpha[slot][0]==g->alpha[slot][1] && g->alpha[slot][2]==g->alpha[slot][3];
}

#ifdef __EMSCRIPTEN__
bool PlainBatch::AddVertical(const RasterizerNfo& info, COverlayGetter& getter)
{
    if(!pristine || !packedTarget || !packedTarget->atlas || !packedTarget->layers ||
       !BlendShare() || (PictureRead() && !OnlyLocalBlendRead()) || info.w<32 || info.h<=0 ||
       info.h>MaxRowColors-colorCount || count>=Limit-1) return false;
    const int split=info.Sung();
    if(split && split!=info.w) return false;
    int slot=0;
    const auto* g=getter.gradient(slot);
    if(!VerticalGradient(g,split ? slot : 1,&info)) return false;

    if(!rowColors)
    {
        rowColors.reset(new(std::nothrow) DWORD[MaxRowColors]);
        if(!rowColors) return false;
    }
    // Sample the ordinary getter while it is alive. It already knows
    // the clipped origin, corner alpha, rounding and interpolated fade.
    // Rows are stored in top-down screen order just like the mask.
    for(int y=0;y<info.h;++y)
    {
        const int h=info.h-1-y;
        rowColors[colorCount+y]=split ? getter.getcolor1(0,h) : getter.getcolor2(0,h);
    }
    // This coverage cannot enter Reuse or SolidBase. Leave the
    // phase cache dormant, exactly as on an ordinary gradient draw.
    const int at=2*(info.yo*info.overlayp+info.xo);
    pieces[count++]={{0,info.fx,info.fy,info.w,info.h,at,-1,DWORD(colorCount),0,true},
                     info.src,info.dst,info.pitch/4,2*info.overlayp,nullptr,info.xo};
    colorCount+=info.h;
    top=min(top,info.fy);
    bottom=max(bottom,info.fy+info.h);
    pixels+=int64_t(info.w)*info.h;
    return true;
}
#endif

// An in-progress karaoke split can have independent paints even
// when both sides are constant across the current scanline. Short
// clipped strips can also miss the general gradient threshold. Preserve
// the exact Sung() boundary and query the actual getter on each side.
static bool SplitVerticalGradient(COverlayGetter* color, const RasterizerNfo* info)
{
    if(info->mod_blendMode!=BLEND_NORMAL || shares(info)) return false;
    int first = 0;
    const auto* g = color->gradient(first);
    if(!g) return false;
    auto row = [&](int slot) { return g->mode[slot]==0 || VerticalGradient(g,slot,info); };
    const int split = info->Sung();
    return (!split || row(first)) && (split==info->w || row(1));
}
#endif

#if defined(_VSMOD) && (defined(_M_X64) || defined(__wasm_simd128__)) && !defined(VSFM_DISABLE_GRADIENT_RUNS)
#define VSFM_GRADIENT_RUNS
// With equal lower corners, each CornerMix channel is monotone in x:
// top = tl + (tr-tl)*x, result = bottom + (top-bottom)*y. The actual
// getter's truncation and alpha/fade rounding preserve this property.
// The directions may differ. A colour that changes cannot return.
static bool ShortGradient(const MOD_GRADIENT* g, int slot, const RasterizerNfo* info)
{
    if(!g || !g->packedGradient(slot,info->w,info->h) ||
       info->mod_blendMode!=BLEND_NORMAL || shares(info) || info->s!=info->src)
        return false;
#ifdef _M_X64
    if(!vsfm::HasAVX2()) return false;
#endif
    const auto* c = g->color[slot];
    const auto* a = g->alpha[slot];
    if(c[2]!=c[3] || a[2]!=a[3]) return false;
    int changes = abs(int(a[0])-int(a[1]));
    for(int shift=0; shift<24; shift+=8)
        changes += abs(int((c[0]>>shift)&255)-int((c[1]>>shift)&255));
    return changes<=8;
}

static void DrawGradientRuns(DWORD* dst, const byte* s, int w, int y,
                             COverlayGetter* color, bool first)
{
    int left=0, right=w;
#ifdef _M_X64
    vsfm::TrimSolidRow(s,left,right,true);
#else
    const auto low = wasm_i16x8_splat(255);
    auto empty = [&](int x) {
        const auto pair = wasm_v128_or(wasm_v128_load(s+2*x),wasm_v128_load(s+2*x+16));
        return !wasm_v128_any_true(wasm_v128_and(pair,low));
    };
    while(left+16<=right && empty(left)) left+=16;
    while(left+16<=right && empty(right-16)) right-=16;
#endif
    while(left<right && !s[2*left]) ++left;
    while(left<right && !s[2*(right-1)]) --right;
    if(left==right) return;

    auto sample = [&](int x) { return first ? color->getcolor1(x,y) : color->getcolor2(x,y); };
    const DWORD last = sample(right-1);
    DWORD current = sample(left);
    for(;;)
    {
        if(current==last)
        {
            if(current>>24) PlainRow(dst,s,left,right,current,true);
            return;
        }
        // Both ends have been sampled. Locate the first changed pixel
        // with the original getter, including the exact boundary case.
        int lo=left, hi=right-1;
        DWORD next=last;
        while(hi-lo>1)
        {
            const int x = lo+(hi-lo)/2;
            const DWORD c = sample(x);
            if(c==current) lo=x;
            else { hi=x; next=c; }
        }
        if(current>>24) PlainRow(dst,s,left,hi,current,true);
        left=hi;
        current=next;
    }
}
#endif

#ifdef VMOD_NATIVE_REGION
// Combine an untouched opaque underlay and a vertical gradient without
// first clearing the entire bounding box of a slanted or clipped shape.
bool DrawUnderlayGradient(const RasterizerNfo& info, COverlayGetter& color, SubPicDesc::RegionPass& pass)
{
    if(info.w<96 || size_t(info.w)*info.h<128*1024 || info.Sung()!=info.w ||
       info.fine[0] || !vsfm::HasAVX2()) return false;
    int slot=0;
    const auto* g=color.gradient(slot);
    if(!VerticalGradient(g,slot,&info)) return false;
    for(int r=0; r<info.h; ++r)
    {
        const auto& e=pass.intervals[info.fy+r];
        if(e.left!=e.right) return false;
    }

    vsfm::DrawingRows(info.h,info.w,[&](int lo,int hi) {
        const auto low=_mm256_set1_epi16(255);
        const auto base=_mm256_set1_epi32((int)pass.underlay);
        for(int r=lo; r<hi; ++r)
        {
            const DWORD c=color.getcolor1(0,info.h-1-r);
            if(!(c>>24)) continue;
            const BYTE* s=info.s+2*ptrdiff_t(r)*info.overlayp;
            int x=0, end=info.w;
            vsfm::TrimSolidRow(s,x,end,true);
            if(x==end) continue;
            // Claim only what we initialize. Interior holes still receive
            // raw underlay so Touch can keep a single interval per row.
            pass.intervals[info.fy+r]={info.fx+x,info.fx+end};
            DWORD* dst=(DWORD*)((BYTE*)info.dst+ptrdiff_t(r)*info.pitch);
            const auto full=_mm256_set1_epi32((int)ColourOver(pass.underlay,c,c>>24));
            const vsfm::StampInk ink(c);
            for(; x+16<=end; x+=16)
            {
                const auto k=_mm256_and_si256(_mm256_loadu_si256((const __m256i*)(s+2*x)),low);
                __m256i a=full,b=full;
                if(!_mm256_testc_si256(k,low))
                {
                    a=ink.Over(base,_mm256_castsi256_si128(k));
                    b=ink.Over(base,_mm256_extracti128_si256(k,1));
                }
                _mm256_storeu_si256((__m256i*)(dst+x),a);
                _mm256_storeu_si256((__m256i*)(dst+x+8),b);
            }
            for(; x<end; ++x) dst[x]=ColourOver(pass.underlay,c,Of255(s[2*x]*(c>>24)));
        }
        _mm256_zeroupper();
    },32,128*1024);
    pass.gradient=true;
    return true;
}
#endif

#if defined(_VSMOD) && (defined(_M_X64) || defined(__wasm_simd128__)) && !defined(VSFM_DISABLE_ALPHA_PLANE)
#define VSFM_ALPHA_PLANE
// The colour is fixed, but the four opacity corners can be unrelated.
// Cache the exact two x-dependent operands of CornerMix for this draw.
// A full table of colours would cost 4*w*h bytes, these need only 16*w.
#ifdef _MSC_VER
#pragma float_control(precise, on, push)
#endif
static bool DrawAlphaPlane(RasterizerNfo* info, COverlayGetter* color, MOD_GRADIENT& g, int slot)
{
    const int w=info->w, h=info->h;
    if(w>8192 || h<16 || size_t(w)*h<16384 || info->s!=info->src ||
       info->mod_blendMode!=BLEND_NORMAL || shares(info) || !g.packedGradient(slot,w,h)) return false;
    const auto* c=g.color[slot];
    if(c[0]!=c[1] || c[0]!=c[2] || c[0]!=c[3]) return false;
#ifdef _M_X64
    // Prefer the existing colour cache for smaller unfaded gradients.
    if(!vsfm::HasAVX2() || (!g.fadalpha && size_t(w)*h<=512*1024)) return false;
#endif
    std::unique_ptr<double[]> scratch(new(std::nothrow) double[2*w]);
    if(!scratch) return false;
    double* const bottom=scratch.get();
    double* const delta=bottom+w;
    const auto* a=g.alpha[slot];
    for(int i=0; i<w; ++i)
    {
        const double x=double(g.xoffset+i)/g.width;
        const double top=a[0]+(a[1]-a[0])*x;
        bottom[i]=a[2]+(a[3]-a[2])*x;
        delta[i]=top-bottom[i];
    }
    const DWORD rgb=c[0]&0xffffff;
    const int fade=255-g.fadalpha;
    const bool first=info->Sung()==w;
    vsfm::DrawingRows(h,w,[&](int begin,int end) {
        for(int r=begin; r<end; ++r)
        {
            info->SaveVideoRow(r);
            const byte* s=info->s+2*ptrdiff_t(r)*info->overlayp;
            DWORD* dst=(DWORD*)((char*)info->dst+ptrdiff_t(r)*info->pitch);
            const int y=h-1-r;
            int x=0, last=w;
#ifdef _M_X64
            vsfm::TrimSolidRow(s,x,last,true);
            const vsfm::StampInk ink(rgb);
            const auto f=_mm256_set1_pd(double(y)/g.height);
            const auto ff=_mm_set1_epi16(255);
            auto sample=[&](int q) {
                const auto v=_mm256_mul_pd(_mm256_loadu_pd(delta+q),f);
                return _mm256_cvttpd_epi32(_mm256_add_pd(_mm256_loadu_pd(bottom+q),v));
            };
            auto rounded=[](__m128i v) {
                return _mm_mulhi_epu16(_mm_add_epi16(v,_mm_set1_epi16(128)),_mm_set1_epi16(257));
            };
            for(; x+8<=last; x+=8)
            {
                const auto k=_mm_and_si128(_mm_loadu_si128((const __m128i*)(s+2*x)),ff);
                if(_mm_testz_si128(k,k)) continue;
                const auto alpha=_mm_packus_epi32(sample(x),sample(x+4));
                const auto raw=_mm_sub_epi16(ff,alpha);
                const auto opacity=fade==255 ? raw : rounded(_mm_mullo_epi16(raw,_mm_set1_epi16((short)fade)));
                const auto mix=rounded(_mm_mullo_epi16(k,opacity));
                if(_mm_testz_si128(mix,mix)) continue;
                auto* ptr=(__m256i*)(dst+x);
                _mm256_storeu_si256(ptr,ink.Blend(_mm256_loadu_si256(ptr),mix));
            }
#else
            const auto ff=wasm_i16x8_splat(255);
            const auto f=wasm_f64x2_splat(double(y)/g.height);
            const auto solid=wasm_i32x4_splat(rgb);
            auto pair=[&](int q) {
                const auto v=wasm_f64x2_mul(wasm_v128_load(delta+q),f);
                return wasm_i32x4_trunc_sat_f64x2_zero(wasm_f64x2_add(wasm_v128_load(bottom+q),v));
            };
            auto sample=[&](int q) {
                const auto a0=pair(q), a1=pair(q+2);
                return wasm_i32x4_shuffle(a0,a1,0,1,4,5);
            };
            for(; x+8<=last; x+=8)
            {
                const auto k=wasm_v128_and(wasm_v128_load(s+2*x),ff);
                if(!wasm_v128_any_true(k)) continue;
                const auto alpha=wasm_i16x8_narrow_i32x4(sample(x),sample(x+4));
                const auto raw=wasm_i16x8_sub(ff,alpha);
                const auto opacity=fade==255 ? raw : Rounded255(wasm_i16x8_mul(raw,wasm_i16x8_splat(fade)));
                const auto mix=Rounded255(wasm_i16x8_mul(k,opacity));
                if(!wasm_v128_any_true(mix)) continue;
                const auto p=MixFour(wasm_v128_load(dst+x),solid,wasm_i16x8_shuffle(mix,mix,0,0,1,1,2,2,3,3));
                const auto q=MixFour(wasm_v128_load(dst+x+4),solid,wasm_i16x8_shuffle(mix,mix,4,4,5,5,6,6,7,7));
                wasm_v128_store(dst+x,p);
                wasm_v128_store(dst+x+4,q);
            }
#endif
            for(; x<last; ++x)
                if(s[2*x])
                {
                    const DWORD v=first ? color->getcolor1(x,y) : color->getcolor2(x,y);
                    dst[x]=ColourOver(dst[x],v,Of255(s[2*x]*(v>>24)));
                }
        }
#ifdef _M_X64
        _mm256_zeroupper();
#endif
    },16,64*1024);
    return true;
}
#ifdef _MSC_VER
#pragma float_control(pop)
#endif
#endif

// Draw
#if defined(_VSMOD) && (defined(_M_X64) || defined(__wasm_simd128__)) && !defined(VSFM_DISABLE_SCREEN_ROWS)
// Screen and multiply truncate the channel product. Difference needs
// only unsigned distances. Opacity and ColourOver round separately.
// A shared overlay with zero inverse alpha stays opaque under shareAlpha.
template<MOD_BLEND Mode>
static bool DrawFlatBlend(RasterizerNfo* info, COverlayGetter* color, bool body)
{
    const int w=info->w, h=info->h, split=info->Sung();
    // In the HDR passes, difference has an additional light factor.
    if(Mode==BLEND_DIFFERENCE && !(info->hdrK < 0)) return false;
    if(s_isolated || w<16 || (split && split!=w) || !color->plain() ||
       (body && info->s!=info->src && info->s!=info->src+1)) return false;
#ifdef _M_X64
    if(!vsfm::HasAVX2()) return false;
#endif
    const bool shared=shares(info), high=body && info->s!=info->src;
    const DWORD ink=split ? color->getcolor1(0,0) : color->getcolor2(0,0);
    const unsigned opacity=ink>>24;
    if(!opacity) return true;
    vsfm::DrawingRows(h,w,[&](int first,int last) {
        for(int r=first;r<last;++r)
        {
            info->SaveVideoRow(r);
            // Load pairs from the even byte even when the full outline
            // is selected, so the final lane stays inside the allocation.
            const byte* s=info->src+ptrdiff_t(2)*info->overlayp*r;
            auto* out=(DWORD*)((char*)info->dst+ptrdiff_t(info->pitch)*r);
            auto scalar=[&](int x,int end) {
                for(;x<end;++x)
                {
                    const int k=body ? s[2*x+int(high)] : int(s[2*x+1])-s[2*x];
                    if(k<=0) continue;
                    DWORD c=ink, d=out[x];
                    const DWORD a=Of255(k*opacity), b=blendMixColor(&d,&c,Mode);
                    const DWORD mixed=ColourOver(d,b,a);
                    out[x]=shared && (d>>24) ? (mixed&0xffffff)|shareAlpha(d,b,a) : mixed;
                }
            };
            int x=0;
            for(;x+8<=w;x+=8)
            {
#ifdef _M_X64
                const auto m=_mm_set1_epi16(255);
                const auto pair=_mm_loadu_si128((const __m128i*)(s+2*x));
                const auto l=_mm_and_si128(pair,m), u=_mm_srli_epi16(pair,8);
                const auto k=body ? (high ? u : l) : _mm_subs_epu16(u,l);
                if(_mm_testz_si128(k,k)) continue;
                const auto d=_mm256_loadu_si256((const __m256i*)(out+x));
                if(shared && !_mm256_testz_si256(d,_mm256_set1_epi32(int(0xff000000u))))
                {
                    scalar(x,x+8);
                    continue;
                }
#ifndef VSFM_DISABLE_FULL_DIFFERENCE
                // A fully covered difference replaces RGB by abs(d-c).
                // Alpha is then zero in the inverse-alpha surface. The
                // shared case with any remaining video took scalar above.
                if(Mode==BLEND_DIFFERENCE && opacity==255 && _mm_testc_si128(k,m))
                {
                    const auto src=_mm256_set1_epi32(int(ink));
                    const auto diff=_mm256_or_si256(_mm256_subs_epu8(d,src),_mm256_subs_epu8(src,d));
                    _mm256_storeu_si256((__m256i*)(out+x),_mm256_and_si256(diff,_mm256_set1_epi32(0xffffff)));
                    continue;
                }
#endif
                const auto zero=_mm256_setzero_si256(), all=_mm256_set1_epi16(255);
                const auto solid=_mm256_unpacklo_epi8(_mm256_set1_epi32(int(Mode==BLEND_SCREEN ? ~ink : ink)),zero);
                const auto a=_mm256_cvtepu16_epi32(opacity==255 ? k : _mm_mulhi_epu16(
                    _mm_add_epi16(_mm_mullo_epi16(k,_mm_set1_epi16((short)opacity)),_mm_set1_epi16(128)),
                    _mm_set1_epi16(257)));
                const auto rep=_mm256_or_si256(a,_mm256_slli_epi32(a,16));
                auto mix=[&](__m256i p,__m256i alpha) {
                    __m256i result;
                    if(Mode==BLEND_DIFFERENCE)
                        result=_mm256_abs_epi16(_mm256_sub_epi16(p,solid));
                    else
                    {
                        const auto t=_mm256_mullo_epi16(solid,Mode==BLEND_SCREEN ? _mm256_sub_epi16(all,p) : p);
                        const auto q=_mm256_mulhi_epu16(_mm256_add_epi16(t,_mm256_set1_epi16(1)),_mm256_set1_epi16(257));
                        result=Mode==BLEND_SCREEN ? _mm256_sub_epi16(all,q) : q;
                    }
                    const auto c=_mm256_and_si256(result,_mm256_set1_epi64x(0x000000ff00ff00ffLL));
                    return Over255(_mm256_add_epi16(_mm256_mullo_epi16(p,_mm256_sub_epi16(all,alpha)),
                                                     _mm256_mullo_epi16(c,alpha)));
                };
                const auto lo=mix(_mm256_unpacklo_epi8(d,zero),_mm256_unpacklo_epi32(rep,rep));
                const auto hi=mix(_mm256_unpackhi_epi8(d,zero),_mm256_unpackhi_epi32(rep,rep));
                _mm256_storeu_si256((__m256i*)(out+x),_mm256_packus_epi16(lo,hi));
#else
                const auto m=wasm_i16x8_splat(255);
                const auto pair=wasm_v128_load(s+2*x);
                const auto l=wasm_v128_and(pair,m), u=wasm_u16x8_shr(pair,8);
                const auto k=body ? (high ? u : l) : wasm_u16x8_sub_sat(u,l);
                if(!wasm_v128_any_true(k)) continue;
                const auto d=wasm_v128_load(out+x), e=wasm_v128_load(out+x+4);
                if(shared && wasm_v128_any_true(wasm_u32x4_shr(wasm_v128_or(d,e),24)))
                {
                    scalar(x,x+8);
                    continue;
                }
#ifndef VSFM_DISABLE_FULL_DIFFERENCE
                if(Mode==BLEND_DIFFERENCE && opacity==255 && wasm_i16x8_all_true(wasm_i16x8_eq(k,m)))
                {
                    const auto src=wasm_i32x4_splat(ink);
                    auto absolute=[&](v128_t p) {
                        const auto diff=wasm_v128_or(wasm_u8x16_sub_sat(p,src),wasm_u8x16_sub_sat(src,p));
                        return wasm_v128_and(diff,wasm_i32x4_splat(0xffffff));
                    };
                    wasm_v128_store(out+x,absolute(d));
                    wasm_v128_store(out+x+4,absolute(e));
                    continue;
                }
#endif
                const auto a=opacity==255 ? k : Rounded255(wasm_i16x8_mul(k,wasm_i16x8_splat(opacity)));
                const auto solid=wasm_i32x4_splat(Mode==BLEND_SCREEN ? ~ink : ink);
                auto mix=[&](v128_t p,v128_t alpha) { return MixFlatFour<Mode>(p,alpha,solid); };
                wasm_v128_store(out+x,mix(d,wasm_i16x8_shuffle(a,a,0,0,1,1,2,2,3,3)));
                wasm_v128_store(out+x+4,mix(e,wasm_i16x8_shuffle(a,a,4,4,5,5,6,6,7,7)));
#endif
            }
#ifdef _M_X64
            _mm256_zeroupper();
#endif
            scalar(x,w);
        }
    },8,16384);
    return true;
}
#endif

void COverlayMixer::Draw(bool Body)
{
#ifdef _VSMOD
    if (Color->late())
    {
        LateDraw(Info, Color, NULL, Body);
        return;
    }
    if (!Info->dither && Info->mod_grad.maskOn == 2)
        if (COverlayMasked* masked = dynamic_cast<COverlayMasked*>(Color))
            if (masked->DrawPlainMask(Info, Body)) return;
    if (Info->dither)
    {
        DitherDraw(Info, Color, NULL, Body);
        return;
    }
    if(Info->mod_grad.borders)
        if(COverlayBorders* borders = dynamic_cast<COverlayBorders*>(Color))
            if(borders->DrawSolid(*this)) return;
#if (defined(_M_X64) || defined(__wasm_simd128__)) && !defined(VSFM_DISABLE_SCREEN_ROWS)
    if(Info->mod_blendMode==BLEND_SCREEN && DrawFlatBlend<BLEND_SCREEN>(Info,Color,Body)) return;
    if(Info->mod_blendMode==BLEND_MULTIPLY && DrawFlatBlend<BLEND_MULTIPLY>(Info,Color,Body)) return;
    if(Info->mod_blendMode==BLEND_DIFFERENCE && DrawFlatBlend<BLEND_DIFFERENCE>(Info,Color,Body)) return;
#endif
#endif
    // a pixel with no coverage leaves dst as it is, so its colour (a noise field can be costly) is not asked for.
    // Rows are independent: with a costly colour they are drawn by several threads.
    const int H = Info->h, W = Info->w;
    const int gran = Info->Sung();
    const byte* base = Body ? Info->s : Info->src;
    const bool iso = s_isolated;
    const bool normal = Info->mod_blendMode == BLEND_NORMAL && PlainFillActive(Color,gran,W);
#ifdef _VSMOD
    bool plain = normal && !shares(Info);
#else
    const bool plain = normal;
#endif
#ifdef _VSMOD
    int slot = 0;
    MOD_GRADIENT* g = (gran==W || !gran) && W >= 96 ? Color->gradient(slot) : NULL;
    if(g && !gran) slot = 1;
    if(g && g->mode[slot] == 3)
        if(vsfm::StillNoise* memo = vsfm::CurrentStillNoise())
            if(memo->Draw(*this,*g,slot,Body)) return;
    if(!Body || (g && !gran && g->mode[slot]!=1)) g = NULL;
    // Equal horizontal endpoints make both x terms in CornerMix zero.
    // Keep the exact original y interpolation and fade, once per row.
    const bool vertical = VerticalGradient(g,slot,Info) ||
        (Body && !plain && W>=32 && (W<96 || (gran>0 && gran<W)) &&
         SplitVerticalGradient(Color,Info));
    plain |= vertical;
#ifdef VSFM_GRADIENT_RUNS
    // g exists only for a single active slot over the complete row.
    const bool runs = !vertical && ShortGradient(g,slot,Info);
#else
    constexpr bool runs = false;
#endif
#ifdef VSFM_ALPHA_PLANE
    if(g && !vertical && !runs && DrawAlphaPlane(Info,Color,*g,slot)) return;
#endif
    const bool corners = g && !vertical && !runs && g->packedGradient(slot,W,H) && vsfm::HasAVX2();
#if defined(_M_X64)
    const DWORD* const sheet = corners && Info->mod_blendMode==BLEND_NORMAL && !shares(Info)
                                ? CornerColors(*g,slot,W,H) : nullptr;
#endif
    bool span = g && g->mode[slot] == 3 && g->noise[slot].screen != 2 &&
        g->noise[slot].scale >= MinSpanScale &&
        g->noise[slot].octaves >= 1 && g->noise[slot].octaves <= 6 && vsfm::HasAVX2();
#ifdef VMOD_VULKAN
    vmod::NoisePixels field;
    const uint32_t* colors = nullptr;
    if(g && g->mode[slot] == 3 && vmod::currentGpu())
    {
        const MOD_NOISE& n = g->noise[slot];
        if(n.screen != 2 && n.type != 2 && n.nstops >= 2 && n.nstops <= 8)
        {
            vmod::NoiseJob job = {};
            job.w = W;
            job.h = H;
            job.octaves = n.octaves;
            job.kind = n.type;
            job.stops = n.nstops;
            job.screen = n.screen;
            job.opacity = 255 - (g->alphas[slot] & 255);
            job.fade = 255 - g->fadalpha;
            memcpy(job.colors, n.stops, n.nstops * sizeof(DWORD));
            g->basecoords(g->xoffset, H-1, n.screen, job.x, job.y);
            job.cosine = n.cosa;
            job.sine = n.sina;
            job.stretch = fabs(n.stretch) > .01 ? n.stretch/100.0 : .0001;
            job.offset = n.offset;
            job.scale = n.scale > .5 ? n.scale : .5;
            job.seedX = n.seed*17.137;
            job.seedY = n.seed*7.913;
            job.z = n.z + n.seed*3.271;
            job.warp = n.warp;
            job.contrast = n.contrast;
            colors = field.draw(job, base, (ptrdiff_t)2 * Info->overlayp, span);
            if(colors) span = true;
        }
    }
#endif
#if VSFM_NATIVE_GPU
    vsfm::gpu::Fill device;
    const DWORD* gpu =
#ifdef VMOD_VULKAN
        !colors &&
#endif
        span ? device.Get(*g, slot, W, H, base, (ptrdiff_t)2 * Info->overlayp) : nullptr;
    if (gpu)
    {
        vsfm::ParallelRows(H, W, [&](int r0, int r1) {
            s_isolated = iso;
            for (int r=r0; r<r1; r++)
            {
                const DWORD* row = gpu + (size_t)r * W;
                const byte* s = base + (ptrdiff_t)2 * Info->overlayp * r;
                DWORD* dst = (DWORD*)((char*)Info->dst + (ptrdiff_t)Info->pitch * r);
                const int done = Info->mod_blendMode == BLEND_NORMAL && !shares(Info)
                    ? MixNoisePixels(dst, s, row, W) : 0;
                for (int x=done; x<W; x++)
                    if (s[2*x]) PixMix(&dst[x], row[x], s[2*x], Info->mod_blendMode);
            }
        }, 4, 2048);
        return;
    }
#endif
#endif
    auto rows = [&](int r0, int r1)
    {
        s_isolated = iso;
        for (int r = r0; r < r1; r++)
        {
            const int h = H - 1 - r;
            const byte* s = base + (ptrdiff_t)2 * Info->overlayp * r;
            DWORD* dst = (DWORD*)((char*)Info->dst + (ptrdiff_t)Info->pitch * r);
            Info->SaveVideoRow(r);
#ifdef VSFM_GRADIENT_RUNS
            if(runs)
            {
                DrawGradientRuns(dst,s,W,h,Color,gran==W);
                continue;
            }
#endif
            if (plain && (!gran || PlainRow(dst, s, 0, gran, Color->getcolor1(0, h), Body))
                && (gran==W || PlainRow(dst, s, gran, W, Color->getcolor2(0, h), Body)))
                continue;
#ifdef _VSMOD
#ifdef VMOD_VULKAN
            if(colors)
            {
                // NoisePixels holds the mapping until every row has joined.
                const uint32_t* row = colors + (size_t)r*W;
                const bool packed = Info->mod_blendMode == BLEND_NORMAL && !shares(Info) && vsfm::HasAVX2();
                const int done = packed ? MixNoisePixels(dst,s,row,W) : 0;
                for(int j=done; j<W; ++j)
                    if(s[2*j]) PixMix(dst+j,row[j],s[2*j],Info->mod_blendMode);
                continue;
            }
#endif
#if defined(_M_X64)
            if(sheet)
            {
                const DWORD* row = sheet+size_t(r)*W;
                const int done = MixNoisePixels(dst,s,row,W);
                for(int x=done; x<W; ++x)
                    if(s[2*x]) PixMix(dst+x,row[x],s[2*x],Info->mod_blendMode);
                continue;
            }
#endif
            if (span || corners)
            {
                // The kernel may leave uncovered outputs untouched. Initialize
                // once since the packed mixer reads those lanes with weight 0.
                DWORD pixels[256] = {};
                const bool packed = Info->mod_blendMode == BLEND_NORMAL && !shares(Info);
                for (int x = 0; x < W; x += 256)
                {
                    const int n = min(W - x, 256);
                    if (corners) g->gradientRow(x, h, slot, n, s + 2*x, pixels);
                    else g->noiseRow(x, h, slot, n, s + 2*x, pixels);
                    const int done = packed ? MixNoisePixels(dst+x, s+2*x, pixels, n) : 0;
                    for (int j = done; j < n; j++)
                        if (s[2*(x+j)]) PixMix(&dst[x+j], pixels[j], s[2*(x+j)], Info->mod_blendMode);
                }
                continue;
            }
#endif
            for (int wt = 0; wt < W; ++wt)
            {
                const BYTE a = Body ? s[wt * 2] : (s[wt * 2 + 1] > s[wt * 2] ? s[wt * 2 + 1] - s[wt * 2] : 0);
                if (a)
                    PixMix(&dst[wt], wt < gran ? Color->getcolor1(wt, h) : Color->getcolor2(wt, h), a, Info->mod_blendMode);
            }
        }
    };
#if defined(_VSMOD) && defined(VMOD_WEB_HELPERS)
    if(vertical || runs)
        vsfm::DrawingRows(H,W,rows,16,64*1024);
    else
#endif
    if (Color->costly())
        vsfm::ParallelRows(H, W, rows, 4, 2048);
#if defined(VMOD_PORTABLE)
    // A flat source can still need a mode (including colour-space
    // conversions) at every covered pixel. Each band owns its video rows.
    else if(Info->mod_blendMode != BLEND_NORMAL && Color->plain())
        vsfm::DrawingRows(H,W,rows,8,16384);
#endif
#ifdef _M_X64
    else if(plain)
        vsfm::ParallelRows(H, W, rows, 32, 128*1024);
#endif
    else
        rows(0, H);
}

void COverlayMixerSSE2::PixMix(DWORD* dst, DWORD color, BYTE alpha, MOD_BLEND mod_blendMode = BLEND_NORMAL)
{
    BYTE palpha = (BYTE)Of255(alpha * (color >> 24));
    color &= 0xffffff;
    if (mod_blendMode != BLEND_NORMAL && s_isolated)
    {
        groupAtop(dst, color, palpha, mod_blendMode, Info->hdrK);
        return;
    }

    // TODO: use sse2
    DWORD blendColor = passLight(*dst, blendMixColor(dst, &color, mod_blendMode), mod_blendMode, Info->hdrK);
#ifdef _VSMOD
    const bool share = shares(Info);
#else
    const bool share = false;
#endif
    const DWORD left = share ? shareAlpha(*dst, blendColor, palpha) : 0;

    *dst = ColourOver(*dst, blendColor, palpha);
    if (share) *dst = (*dst & 0xffffff) | left;
}

DWORD COverlayMixerSSE2::SafeSubstract(DWORD a, DWORD b)
{
    __m128i ap = _mm_cvtsi32_si128(a);
    __m128i bp = _mm_cvtsi32_si128(b);
    __m128i rp = _mm_subs_epu16(ap, bp);

    return (DWORD)_mm_cvtsi128_si32(rp);
}


#if defined(_VSMOD) && defined(_M_X64)
// A translated vector mask is a contiguous run inside its canvas.
// A feathered rectangle instead has two separable coverage tables.
// At a canvas crossing leave the partial block to GetAlphaValue.
static __declspec(noinline) int ClipCoverage16(const MOD_MOVEVC& c, const byte* row, bool body,
                                               int x0, int r, int count, unsigned short* out, unsigned& active)
{
    const __m256i full = _mm256_set1_epi16(255);
    int64_t u = int64_t(c.curpos.x)+x0, v = int64_t(c.curpos.y)+r;
    if(!c.feather && c.enable)
    {
        u -= c.pos.x;
        v -= c.pos.y;
    }
    const bool inside = v>=0 && v<c.spd.cy;
    const auto* const feather = c.feather;
    __m256i any = _mm256_setzero_si256();
    int j = 0;
    for(; j+16<=count; j+=16)
    {
        const auto pair = _mm256_loadu_si256((const __m256i*)(row+2*j));
        const auto a = _mm256_and_si256(pair,full);
        const auto k = body ? a : _mm256_subs_epu16(_mm256_srli_epi16(pair,8),a);
        __m256i m;
        if(feather)
        {
            const float* weights = feather->x.data()+u+j;
            const auto vertical = _mm256_set1_ps(feather->y[v]);
            auto factor = [&](const float* p) {
                auto w = _mm256_mul_ps(_mm256_set1_ps(255),_mm256_loadu_ps(p));
                w = _mm256_add_ps(_mm256_mul_ps(w,vertical),_mm256_set1_ps(0.5f));
                return _mm256_cvttps_epi32(w);
            };
            m = _mm256_permute4x64_epi64(_mm256_packs_epi32(factor(weights),factor(weights+8)),0xd8);
            if(feather->inverse) m = _mm256_sub_epi16(full,m);
        }
        else if(!inside || u+j>=c.spd.cx || u+j+16<=0)
            m = c.isInverse ? full : _mm256_setzero_si256();
        else if(u+j<0 || u+j+16>c.spd.cx)
            break;
        else
        {
            const ptrdiff_t at = (v-c.curpos.y)*c.spd.cx + u+j-c.curpos.x;
            m = _mm256_cvtepu8_epi16(_mm_loadu_si128((const __m128i*)(c.alphamask+at)));
        }
        const auto result = Over255(_mm256_mullo_epi16(k,m));
        any = _mm256_or_si256(any,result);
        _mm256_storeu_si256((__m256i*)(out+j),result);
    }
    active = !_mm256_testz_si256(any,any);
    _mm256_zeroupper();
    return j;
}
#endif

#if VSFM_CANVAS
static __forceinline DWORD CoverAt(const byte* s, bool body)
{
    return body ? s[0] : s[1] > s[0] ? s[1] - s[0] : 0;
}

bool PlainColours(const RasterizerNfo& I, COverlayGetter& Color, bool clipped, DWORD two[2])
{
    const int gran = I.Sung();
    two[0] = two[1] = 0;
    if(!(clipped ? Color.plain() : PlainFillActive(&Color, gran, I.w))) return false;
    if(gran) two[0] = Color.getcolor1(0, 0);
    if(gran < I.w) two[1] = Color.getcolor2(0, 0);
    return true;
}

void PieceColours(const RasterizerNfo& I, COverlayGetter& Color, bool clipped, bool Body, DWORD* out)
{
    const int H = I.h, W = I.w, gran = I.Sung();
    const byte* const base = Body ? I.s : I.src;
    int slot = 0;
    MOD_GRADIENT* g = !clipped && (gran == W || !gran) && W >= 96 ? Color.gradient(slot) : NULL;
    if(g && !gran) slot = 1;
    const bool row = FillsRows(g, slot, gran, W, H, Body), corners = row && g->mode[slot] != 3;
    // (much noise has a GPU way of its own, here as in Mix)
#if VSFM_WEB_CANVAS
    const DWORD* const noise = NULL;
#else
    vsfm::gpu::Fill device;
    const DWORD* const noise = row && !corners ? device.Get(*g, slot, W, H, base, (ptrdiff_t)2 * I.overlayp) : NULL;
#endif
    auto rows = [&](int r0, int r1)
    {
        for(int r = r0; r < r1; r++)
        {
            const int h = H - 1 - r;
            const byte* s = base + (ptrdiff_t)2 * I.overlayp * r;
            DWORD* const to = out + (size_t)W * r;
            if(noise)
            {
                for(int x = 0; x < W; x++) to[x] = CoverAt(s + 2 * x, Body) ? noise[(size_t)W * r + x] : 0;
                continue;
            }
            if(row)
            {
                memset(to, 0, 4 * (size_t)W);
                for(int x = 0; x < W; x += 256)
                {
                    if(corners) g->gradientRow(x, h, slot, min(W - x, 256), s + 2 * x, to + x);
                    else g->noiseRow(x, h, slot, min(W - x, 256), s + 2 * x, to + x);
                }
                continue;
            }
            for(int x = 0; x < W; x++) to[x] = !CoverAt(s + 2 * x, Body) ? 0 : x < gran ? Color.getcolor1(x, h) : Color.getcolor2(x, h);
        }
    };
    if(Color.costly()) vsfm::ParallelRows(H, W, rows, 4, 2048);
    else rows(0, H);
}

void PieceClip(const RasterizerNfo& I, COverlayGetter& Clip, bool Body, BYTE* out)
{
    const int H = I.h, W = I.w, gran = I.Sung();
    const byte* const base = Body ? I.s : I.src;
    vsfm::ParallelRows(H, W, [&](int r0, int r1)
    {
        for(int r = r0; r < r1; r++)
        {
            const byte* s = base + (ptrdiff_t)2 * I.overlayp * r;
            BYTE* const to = out + (size_t)W * r;
            for(int x = 0; x < W; x++)
                to[x] = !CoverAt(s + 2 * x, Body) ? 0 : (BYTE)(x < gran ? Clip.getcolor1(x, H - 1 - r) : Clip.getcolor2(x, H - 1 - r));
        }
    }, 8, 16384);
}

bool PieceBox(const RasterizerNfo& I, COverlayGetter* Clip, bool Body, RECT& box)
{
    const byte* const base = Body ? I.s : I.src;
    int x0 = I.w, y0 = I.h, x1 = 0, y1 = 0;
    for(int r = 0; r < I.h; r++)
    {
        const byte* s = base + (ptrdiff_t)2 * I.overlayp * r;
        for(int x = 0; x < I.w; x++)
        {
            const int a = CoverAt(s + 2 * x, Body);
            if(!a || (Clip && !Of255(a * Clip->getcolor1(x, I.h - 1 - r)))) continue;
            x0 = min(x0, x); x1 = max(x1, x + 1); y0 = min(y0, r); y1 = r + 1;
        }
    }
    const RECT got = { x0, y0, x1, y1 };
    box = got;
    return x1 > x0;
}

bool PieceLights(const RasterizerNfo& I, COverlayGetter& Color, COverlayGetter* Clip, bool Body)
{
    const byte* const base = Body ? I.s : I.src;
    const int gran = I.Sung();
    for(int r = 0; r < I.h; r++)
    {
        const byte* s = base + (ptrdiff_t)2 * I.overlayp * r;
        for(int x = 0; x < I.w; x++)
        {
            int a = CoverAt(s + 2 * x, Body);
            if(a && Clip) a = (int)Of255(a * Clip->getcolor1(x, I.h - 1 - r));
            if(a && (x < gran ? Color.getcolor1(x, I.h - 1 - r) : Color.getcolor2(x, I.h - 1 - r)) >> 24) return true;
        }
    }
    return false;
}

void ModeTables(BYTE* out)
{
    static const MOD_BLEND modes[] = { BLEND_SOFTLIGHT, BLEND_HARDLIGHT, BLEND_DODGE, BLEND_BURN };
    for(MOD_BLEND mode : modes)
        for(DWORD below = 0; below < 256; below++)
            for(DWORD colour = 0; colour < 256; colour++) *out++ = (BYTE)blendMixColor(&below, &colour, mode);
}
#endif

template<class T> void COverlayAlphaMixer<T>::Draw(bool Body)
{
#ifdef _VSMOD
    if (Color->late())
    {
        LateDraw(Info, Color, Alpha, Body);
        return;
    }
    if (Info->dither)
    {
        DitherDraw(Info, Color, Alpha, Body);
        return;
    }
#endif
    // as COverlayMixer::Draw, with the clip mask
    const int H = Info->h, W = Info->w;
    const int gran = Info->Sung();
    const bool iso = s_isolated;
    auto rows = [&](int r0, int r1)
    {
        s_isolated = iso;
        for (int r = r0; r < r1; r++)
        {
            const int h = H - 1 - r;
            const byte* s = (Body ? Info->s : Info->src) + (ptrdiff_t)2 * Info->overlayp * r;
            DWORD* dst = (DWORD*)((char*)Info->dst + (ptrdiff_t)Info->pitch * r);
            Info->SaveVideoRow(r);
            for (int wt = 0; wt < W; ++wt)
            {
                const DWORD c = Body ? s[wt * 2] : (s[wt * 2 + 1] > s[wt * 2] ? s[wt * 2 + 1] - s[wt * 2] : 0);
                if (!c)
                    continue;
                const BYTE a = (BYTE)Of255(c * (wt < gran ? Alpha->getcolor1(wt, h) : Alpha->getcolor2(wt, h)));
                if (a)
                    PixMix(&dst[wt], wt < gran ? Color->getcolor1(wt, h) : Color->getcolor2(wt, h), a, Info->mod_blendMode);
            }
        }
    };
#ifdef _VSMOD
    // A plain colour can still need an expensive vector clip or a matte.
    // Resolve its coverage once into a short row and reuse PlainRow's exact
    // alpha rounding. No clipped row or mask is retained between draws.
    if (Color->plain() && Info->mod_blendMode == BLEND_NORMAL && !shares(Info) &&
        W >= 32 && (size_t)W*H >= 16384 && vsfm::HasAVX2())
    {
        const DWORD a = Color->getcolor1(0,0), b = Color->getcolor2(0,0);
        const byte* base = Body ? Info->s : Info->src;
#if defined(_M_X64)
        const auto* simple = dynamic_cast<const COverlayAlpha*>(Alpha);
        const bool fast = simple && simple->Simple();
#endif
        vsfm::ParallelRows(H, W, [&](int lo, int hi) {
            unsigned short cover[256];
            for(int r=lo; r<hi; r++)
            {
                const int h = H-1-r;
                const byte* row = base + (ptrdiff_t)2 * Info->overlayp * r;
                DWORD* dst = (DWORD*)((char*)Info->dst + (ptrdiff_t)Info->pitch * r);
                Info->SaveVideoRow(r);
                for(int x=0; x<W; x+=256)
                {
                    const int count = min(256, W-x);
                    const int split = max(0, min(gran-x, count));
                    unsigned active = 0;
                    int j = 0;
#if defined(_M_X64)
                    if(fast) j = ClipCoverage16(Info->mod_vc,row+2*x,Body,x,r,count,cover,active);
#endif
                    for(; j<count; j++)
                    {
                        const byte* p = row + 2*(x+j);
                        const DWORD k = Body ? *p : (p[1] > *p ? p[1]-*p : 0);
                        const DWORD m = !k ? 0 : j < split ? Alpha->getcolor1(x+j,h) : Alpha->getcolor2(x+j,h);
                        cover[j] = (unsigned short)Of255(k*m);
                        active |= cover[j];
                    }
                    if(!active) continue;
                    const byte* s = (const byte*)cover;
                    if(split) PlainRow(dst+x, s, 0, split, a, true);
                    if(split<count) PlainRow(dst+x, s, split, count, b, true);
                }
            }
        }, 8, 16384);
        return;
    }
#endif
    if (Color->costly())
        vsfm::ParallelRows(H, W, rows, 4, 2048);
    else
        rows(0, H);
}

template void COverlayAlphaMixer<COverlayMixer>::Draw(bool Body);
template void COverlayAlphaMixer<COverlayMixerSSE2>::Draw(bool Body);

#ifdef _VSMOD
#if defined(VMOD_PORTABLE) && defined(_MSC_VER) && !defined(__clang__)
// Match the Windows Release floating-point model for light buffers and
// refraction. Reassociation affects the final conversion to 8-bit video.
#pragma float_control(precise, off, push)
#endif
// Three separable box passes for the glass bevel. Reuse the two slope
// planes before writing slopes. Keep a double accumulator and round to
// float after each pass, exactly as in the scalar version.
// In the order it is written, as the compiler may not change here: the GPU (tools/glass) does the same and gives the same
// picture, and so does every build of the filter
#pragma float_control(precise, on, push)
static void GlassBox(float* line, float* scratch, float* next, int n, int step, int radius)
{
    float* plane[] = {line, scratch, next, line};
    for(int q=0; q<3; q++)
    {
        const float* t = plane[q];
        float* out = plane[q+1];
        double sum = 0;
        for(int i=0; i<=radius && i<n; i++) sum += t[(size_t)i*step];
        for(int i=0; i<n; i++)
        {
            out[(size_t)i*step] = (float)(sum / (2*radius+1));
            if(i+radius+1<n) sum += t[(size_t)(i+radius+1)*step];
            if(i>=radius) sum -= t[(size_t)(i-radius)*step];
        }
    }
}

static __declspec(noinline) void GlassColumns(float* line, float* scratch, float* next, int n, int step, int radius)
{
    const __m256d divisor = _mm256_set1_pd(2*radius+1);
    float* plane[] = {line, scratch, next, line};
    for(int q=0; q<3; q++)
    {
        const float* t = plane[q];
        float* out = plane[q+1];
        __m256d a = _mm256_setzero_pd(), b = _mm256_setzero_pd();
        for(int i=0; i<=radius && i<n; i++)
        {
            const float* p = t + (size_t)i*step;
            a = _mm256_add_pd(a, _mm256_cvtps_pd(_mm_loadu_ps(p)));
            b = _mm256_add_pd(b, _mm256_cvtps_pd(_mm_loadu_ps(p+4)));
        }
        for(int i=0; i<n; i++)
        {
            float* v = out + (size_t)i*step;
            _mm_storeu_ps(v, _mm256_cvtpd_ps(_mm256_div_pd(a,divisor)));
            _mm_storeu_ps(v+4, _mm256_cvtpd_ps(_mm256_div_pd(b,divisor)));
            if(i+radius+1<n)
            {
                const float* p = t + (size_t)(i+radius+1)*step;
                a = _mm256_add_pd(a, _mm256_cvtps_pd(_mm_loadu_ps(p)));
                b = _mm256_add_pd(b, _mm256_cvtps_pd(_mm_loadu_ps(p+4)));
            }
            if(i>=radius)
            {
                const float* p = t + (size_t)(i-radius)*step;
                a = _mm256_sub_pd(a, _mm256_cvtps_pd(_mm_loadu_ps(p)));
                b = _mm256_sub_pd(b, _mm256_cvtps_pd(_mm_loadu_ps(p+4)));
            }
        }
    }
    _mm256_zeroupper();
}

// \blend(glass): the line's coverage is a height map. Its slope moves the point the video is read from (refraction),
// the fill colour tints what is seen, and slopes facing the top left catch a highlight. The video is read from a copy
// of the area around the line, so the line never reads its own output.
// With a bevel (\glass's third value) the height map is the coverage blurred over the bevel's width: a rounded edge
// rising from the outline to a flat face. The body (fourth value) lays the glass's own colour over what is seen
// through it. On a lit \3d card the lights take the highlight's place (see COverlayLit::glassLight).
// The edges stay soft. An edge pixel is covered in part: that part shows the glass over the picture, as opaque as the
// glass is inside the edge and held to what the screen shows, and the rest shows the picture (light brighter than
// white, mixed by the coverage and held to white only then, would fill the pixel whole). Where the coverage changes
// gently, as on a blurred or a faded line, there is no edge: the whole pixel shows the glass at its own opacity and
// keeps its light. A pixel across which the slope changes, as on a narrow bevel, is worked out at several places and
// takes their mean.
int GlassPiece::box() const
{
    // (the width of a pass, twice this and one, fits in 32 bits, here and on the GPU)
    const double sg = max(0.5, bevel / 2.0), most = (1 << 30) - 1;
    return max(1, (int)min(sqrt(sg * sg + 0.25) - 0.5 + 0.5, most));
}

float GlassPiece::rise() const
{
    const double rb = box();
    return (float)(2.5066282746 * sqrt(rb * (rb + 1)) / 2 * 64);
}

typedef std::unique_ptr<void, decltype(&vsfm::BigFree)> GlassBuffer;
static GlassBuffer NewGlassBuffer(size_t bytes)
{
    GlassBuffer p(vsfm::BigAlloc(bytes), &vsfm::BigFree);
    if(!p) throw std::bad_alloc();
    return p;
}

void DrawGlassPiece(const GlassPiece& g, COverlayGetter& Color, int gran, const COverlayLit* Lit)
{
    const int w = g.w, h = g.h;
    const float S = g.bend, HI = g.light, BV = g.bevel, BODY = g.body, HK = g.hdr;
    const double TILT = g.tilt;
    const bool own = g.own;
    const CRect seen = g.reads();
    const int x0 = seen.left, y0 = seen.top, bw = seen.Width(), bh = seen.Height();
    const byte* const cvp = g.cover;
    // Each plane is fully overwritten. The shared pool also bounds the
    // idle storage when an animated card repeatedly changes its extents.
    const size_t count = (size_t)w*h;
    GlassBuffer image = NewGlassBuffer((size_t)bw*bh*sizeof(DWORD));
    // Without a bevel the four subpixel samples can only reach one
    // row either side. Each parallel band owns a three-row ring and
    // reads its halo from immutable coverage. A bevel still needs the
    // full scratch planes for the horizontal and vertical filters.
    const int band = 16;
    const bool rolling = BV <= 0 && h >= 4 && h < 1048576;
    const size_t slopes = rolling ? size_t((h+band-1)/band)*3*w : count;
    GlassBuffer slopeX = NewGlassBuffer(slopes*sizeof(float)), slopeY = NewGlassBuffer(slopes*sizeof(float));
    GlassBuffer height(nullptr, &vsfm::BigFree);
    if(BV > 0) height = NewGlassBuffer(count*sizeof(float));
    DWORD* const buf = static_cast<DWORD*>(image.get());
    float* const hm = static_cast<float*>(height.get());
    float* const slx = static_cast<float*>(slopeX.get());
    float* const sly = static_cast<float*>(slopeY.get());
    for (int y = 0; y < bh; y++)
        memcpy(&buf[(size_t)y * bw], (const char*)g.bits + (ptrdiff_t)(y0 + y) * g.pitch + (ptrdiff_t)x0 * 4, (size_t)bw * 4);

    auto cov = [&](int c, int r) -> int
    {
        if (c < 0) c = 0; else if (c >= w) c = w - 1;
        if (r < 0) r = 0; else if (r >= h) r = h - 1;
        return cvp[(size_t)r * w + c];
    };

    // the bevel: the coverage blurred by three box passes each way (about a Gaussian of half the bevel's width, zero
    // outside the box); its slope is scaled so that a straight edge's steepest is that of a hard edge (64 over two
    // pixels), and it takes the place of the coverage's own
    float hk = 0;
    if (BV > 0)
    {
        const int rb = g.box();
        hk = g.rise();
        vsfm::ParallelRows(h, w * 6, [&](int r0, int r1)
        {
            for(int r=r0; r<r1; r++)
            {
                const size_t start = (size_t)r*w;
                for(int x=0; x<w; x++) hm[start+x] = cvp[start+x] / (float)kCovered;
                GlassBox(hm+start, slx+start, sly+start, w, 1, rb);
            }
        });
        const bool packed = vsfm::HasAVX2();
        vsfm::ParallelRows(w, h * 6, [&](int c0, int c1)
        {
            int x = c0;
            if(packed)
                for(; x+8<=c1; x+=8) GlassColumns(hm+x, slx+x, sly+x, h, w, rb);
            for(; x<c1; x++) GlassBox(hm+x, slx+x, sly+x, h, w, rb);
        }, 32, 16384);
    }
    auto hgt = [&](int c, int r) -> float
    {
        if (c < 0) c = 0; else if (c >= w) c = w - 1;
        if (r < 0) r = 0; else if (r >= h) r = h - 1;
        return hm[(size_t)r * w + c];
    };

    auto slopeRow = [&](int r, size_t start)
    {
        if(BV > 0)
        {
            for(int c = 0; c < w; ++c)
            {
                slx[start+c] = (hgt(c + 1, r) - hgt(c - 1, r)) * hk;
                sly[start+c] = (hgt(c, r + 1) - hgt(c, r - 1)) * hk;
            }
            return;
        }
        const byte* row = cvp + size_t(r)*w;
        const byte* above = r ? row-w : row;
        const byte* below = r+1 < h ? row+w : row;
        for(int c = 0; c < w; ++c)
        {
            const int l = c ? c-1 : c, u = c+1 < w ? c+1 : c;
            slx[start+c] = (row[u] - row[l]) * (64.0f / kCovered);
            sly[start+c] = (below[c] - above[c]) * (64.0f / kCovered);
        }
    };
    if(!rolling)
        vsfm::ParallelRows(h, w * 2, [&](int r0, int r1)
        {
            for(int r = r0; r < r1; ++r) slopeRow(r, size_t(r)*w);
        });
    auto offset = [&](int bank, int row) -> size_t
    {
        return size_t(rolling ? bank + row % 3 : row) * w;
    };
    // between the pixels' middles
    auto slopeAt = [&](int bank, float x, float y, float& gx, float& gy)
    {
        const float xf = floorf(x), yf = floorf(y);
        const float fx = x - xf, fy = y - yf;
        int c0 = (int)xf, r0 = (int)yf, c1 = c0 + 1, r1 = r0 + 1;
        c0 = c0 < 0 ? 0 : c0 >= w ? w - 1 : c0;
        c1 = c1 < 0 ? 0 : c1 >= w ? w - 1 : c1;
        r0 = r0 < 0 ? 0 : r0 >= h ? h - 1 : r0;
        r1 = r1 < 0 ? 0 : r1 >= h ? h - 1 : r1;
        const size_t a = offset(bank,r0), b = offset(bank,r1);
        const size_t i00 = a+c0, i01 = a+c1, i10 = b+c0, i11 = b+c1;
        gx = (slx[i00] * (1 - fx) + slx[i01] * fx) * (1 - fy) + (slx[i10] * (1 - fx) + slx[i11] * fx) * fy;
        gy = (sly[i00] * (1 - fx) + sly[i01] * fx) * (1 - fy) + (sly[i10] * (1 - fx) + sly[i11] * fx) * fy;
    };
    // the places in a pixel, from its middle: four, no two in one row or column (eight change 85 pixels of a lit
    // test line by more than 4 levels, and take a millisecond more for a frame of lit glass letters)
    static const float spots[4][2] = {{-0.375f, -0.125f}, {0.125f, -0.375f}, {0.375f, 0.125f}, {-0.125f, 0.375f}};
    const int NS = 4;

    vsfm::ParallelRows(h, (own || BV > 0 || Color.costly()) ? w * 8 : w, [&](int r0, int r1)
    {
    const int bank = (r0/band)*3;
    if(rolling)
    {
        if(r0) slopeRow(r0-1,offset(bank,r0-1));
        slopeRow(r0,offset(bank,r0));
    }
    COverlayLit::GlassPoint gp;
    if(Lit && w >= 16 && w <= 16384 && r1-r0 > 1) gp.hits.resize(w+1);
    for (int r = r0; r < r1; r++)
    {
        DWORD* dst = (DWORD*)((char*)g.bits + (ptrdiff_t)(g.fy + r) * g.pitch) + g.fx;
        const size_t mid = offset(bank,r);
        const size_t prev = r ? offset(bank,r-1) : mid;
        const size_t next = r+1 < h ? offset(bank,r+1) : mid;
        if(rolling && r+1 < h) slopeRow(r+1,next);
        const int hh = h - 1 - r;
        for (int c = 0; c < w; c++)
        {
            const int a = cov(c, r);
            if (a == 0) continue;
            const DWORD col = c < gran ? Color.getcolor1(c, hh) : Color.getcolor2(c, hh);
            const int op = (int)Of255(a * (col >> 24)); // 0..255
            if (op <= 0) continue;
            const size_t at = mid + c;
            const float gx0 = slx[at], gy0 = sly[at]; // -64..64
            // does the slope change across this pixel?
            bool vary = false;
            {
                const size_t n[4] = {c > 0 ? at - 1 : at, c + 1 < w ? at + 1 : at, prev + c, next + c};
                for (int q = 0; q < 4 && !vary; q++)
                    vary = fabsf(slx[n[q]] - gx0) > 0.75f || fabsf(sly[n[q]] - gy0) > 0.75f;
            }
            // A flat, untinted sample at its own video pixel leaves
            // all four bytes alone. The last row/column can clamp to a
            // fractional coordinate, and shared layers update alpha.
            if(!vary && gx0 == 0 && gy0 == 0 && !own && !g.group && !g.share &&
               (col & 0xffffffu) == 0xffffffu)
            {
                const int x = g.fx + c - x0, y = g.fy + r - y0;
                if(x >= 0 && y >= 0 && x+1 < bw && y+1 < bh && buf[size_t(y)*bw+x] == dst[c])
                    continue;
            }
            const int ns = vary ? NS : 1;
            // An edge or not? Beside an edge the pixels about this one go from open to covered: then cover is how
            // much of this pixel the glass covers, and opq how opaque the glass is there, by the most covered of them.
            // Where they differ little (a blurred or a faded line) the pixel is covered whole, at its own opacity
            float opq = 0, cover = 1;
            bool edge = false;
            if (a < kCovered)
            {
                int lo = a, hi = a;
                for (int q = 0; q < 9; q++)
                {
                    // nothing is covered beyond the line's box
                    const int cc = c + q % 3 - 1, rr = r + q / 3 - 1;
                    const int v = cc < 0 || cc >= w || rr < 0 || rr >= h ? 0 : cvp[(size_t)rr * w + cc];
                    if (v < lo) lo = v;
                    if (v > hi) hi = v;
                }
                const float swing = (float)(hi - lo) / hi; // hi >= a > 0
                const float hard = swing <= 0.5f ? 0.0f : (swing >= 0.9f ? 1.0f : (swing - 0.5f) / 0.4f);
                if (hard > 0 && hi > a)
                {
                    const float top = a + (hi - a) * hard;
                    edge = true;
                    opq = top * (float)(col >> 24) / (kCovered * 255.0f);
                    cover = a / top;
                }
            }
            if (Lit) Lit->glassPoint(c, hh, gp);
            float acc[3] = {0, 0, 0};
            for (int j = 0; j < ns; j++)
            {
                float dx = 0, dy = 0, gx = gx0, gy = gy0;
                if (ns > 1)
                {
                    dx = spots[j][0];
                    dy = spots[j][1];
                    slopeAt(bank, c + dx, r + dy, gx, gy);
                }
                float sx = (float)(g.fx + c - x0) + dx + S * gx / 64.0f;
                float sy = (float)(g.fy + r - y0) + dy + S * gy / 64.0f;
                if (sx < 0) sx = 0; else if (sx > bw - 1.001f) sx = bw - 1.001f;
                if (sy < 0) sy = 0; else if (sy > bh - 1.001f) sy = bh - 1.001f;
                const int ix = (int)sx, iy = (int)sy;
                const int jx = ix + 1 < bw ? ix + 1 : ix, jy = iy + 1 < bh ? iy + 1 : iy;
                const float fx = sx - ix, fy = sy - iy;
                const DWORD p00 = buf[(size_t)iy * bw + ix], p01 = buf[(size_t)iy * bw + jx];
                const DWORD p10 = buf[(size_t)jy * bw + ix], p11 = buf[(size_t)jy * bw + jx];
                float hl = HK * HI * max(0.0f, gx + gy) / 64.0f * 255.0f;
                COverlayLit::GlassLight gl;
                if (Lit)
                {
                    Lit->glassLight(gp, TILT * gx / 64, TILT * gy / 64, HI, gl);
                    hl = 0;
                }
                for (int k = 0; k < 24; k += 8)
                {
                    const float v = (((p00 >> k) & 0xff) * (1 - fx) + ((p01 >> k) & 0xff) * fx) * (1 - fy)
                                    + (((p10 >> k) & 0xff) * (1 - fx) + ((p11 >> k) & 0xff) * fx) * fy;
                    float t;
                    if (!own)
                        t = v * ((col >> k) & 0xff) / 255.0f + hl;
                    else
                    {
                        const int ch = 2 - k / 8; // red, green, blue in GlassLight
                        const float b = ((col >> k) & 0xff) / 255.0f;
                        const float mine = 255.0f * b * (Lit ? (float)gl.body[ch] : 1.0f);
                        t = (1 - BODY) * v * b + HK * BODY * mine + hl;
                        if (Lit)
                            t += HK * 255.0f * (float)(gl.spec[ch] * ((1 - gl.metal) + gl.metal * b) + gl.rim[ch]
                                                       + gl.through[ch] * (0.35 + 0.65 * b));
                    }
                    const float d = (float)((dst[c] >> k) & 0xff);
                    const float u = edge ? d + (t - d) * opq : d + (t - d) * op / 255.0f;
                    acc[k / 8] += u < 0 ? 0 : (u > 255 ? 255 : u);
                }
            }
            DWORD out = 0;
            for (int k = 0; k < 24; k += 8)
            {
                const float d = (float)((dst[c] >> k) & 0xff);
                const float m = acc[k / 8] / ns;
                const float t = edge ? d + (m - d) * cover : m;
                const int ti = (int)(t + 0.5f);
                out |= (DWORD)(ti < 0 ? 0 : (ti > 255 ? 255 : ti)) << k;
            }
            if (g.group)
            {
                // inside a \group the coverage is refracted along with the colour, and the highlight covers too
                float sx = (float)(g.fx + c - x0) + S * gx0 / 64.0f;
                float sy = (float)(g.fy + r - y0) + S * gy0 / 64.0f;
                if (sx < 0) sx = 0; else if (sx > bw - 1.001f) sx = bw - 1.001f;
                if (sy < 0) sy = 0; else if (sy > bh - 1.001f) sy = bh - 1.001f;
                const int ix = (int)sx, iy = (int)sy;
                const int jx = ix + 1 < bw ? ix + 1 : ix, jy = iy + 1 < bh ? iy + 1 : iy;
                const float fx = sx - ix, fy = sy - iy;
                const DWORD p00 = buf[(size_t)iy * bw + ix], p01 = buf[(size_t)iy * bw + jx];
                const DWORD p10 = buf[(size_t)jy * bw + ix], p11 = buf[(size_t)jy * bw + jx];
                const float hl = Lit ? 0 : HK * HI * max(0.0f, gx0 + gy0) / 64.0f * 255.0f;
                const float va = ((255 - (p00 >> 24)) * (1 - fx) + (255 - (p01 >> 24)) * fx) * (1 - fy)
                                 + ((255 - (p10 >> 24)) * (1 - fx) + (255 - (p11 >> 24)) * fx) * fy;
                const float da = (float)(255 - (dst[c] >> 24));
                float ta = own ? (1 - BODY) * va + BODY * 255 : va;
                ta = ta + hl > 255 ? 255 : ta + hl;
                ta = da + (ta - da) * op / 255.0f;
                const int ti = (int)(ta + 0.5f);
                dst[c] = (DWORD)(255 - (ti < 0 ? 0 : (ti > 255 ? 255 : ti))) << 24 | out;
            }
            else if (g.share) // what is seen through it is a picture bent, not the one at this place
                dst[c] = (DWORD)((dst[c] >> 24) * (1 - (edge ? cover * min(1.0f, opq) : op / 255.0f)) + 0.5f) << 24 | out;
            else
                dst[c] = (dst[c] & 0xff000000) | out;
        }
    }
    }, rolling ? band : Lit ? 4 : 8);
}
#pragma float_control(pop)

#if VSFM_NATIVE_GPU
static bool GlassWaits(const GlassPiece& g, GlassBuffer& cover, COverlayGetter& Color, int sung, const COverlayLit* Lit);
#endif

bool GlassOf(const RasterizerNfo& Info, const COverlayLit* Lit, GlassPiece& g)
{
    if (Info.w <= 0 || Info.h <= 0 || !Info.fbits) return false;
    g.bits = Info.fbits;
    g.pitch = Info.pitch;
    g.fw = Info.fw;
    g.fh = Info.fh;
    g.fx = Info.fx;
    g.fy = Info.fy;
    g.w = Info.w;
    g.h = Info.h;
    g.bend = Info.mod_grad.glass;
    g.light = Info.mod_grad.glassHi;
    g.bevel = Info.mod_grad.glassBevel;
    g.body = min(1.0f, max(0.0f, Info.mod_grad.glassBody));
    g.hdr = Info.hdrK < 0 ? 1.0f : Info.hdrK; // the HDR pass: on the glass's own light only
    g.tilt = tan(min(85.0, max(0.0, (double)Info.mod_grad.glassAngle)) * 3.14159265358979 / 180);
    g.own = Lit || g.body > 0;
    g.group = s_isolated;
    g.share = Info.share;
    g.cover = nullptr;
    const CRect seen = g.reads();
    return seen.Width() > 0 && seen.Height() > 0;
}

void DrawGlass(RasterizerNfo* Info, COverlayGetter* Color, COverlayGetter* Alpha, bool Body, const COverlayLit* Lit, bool now)
{
    GlassPiece g;
    if (!GlassOf(*Info, Lit, g)) return;
    const int w = g.w, h = g.h;
    const CRect seen = g.reads();
    // every pixel's coverage, 0..255, worked out once: it is read many times
    GlassBuffer coverage = NewGlassBuffer((size_t)w * h);
    byte* const cvp = static_cast<byte*>(coverage.get());
    const byte* base = Body ? Info->s : Info->src;
    vsfm::ParallelRows(h, Alpha ? w * 2 : w, [&](int r0, int r1)
    {
        for (int r = r0; r < r1; r++)
        {
            const byte* row = base + 2 * Info->overlayp * r;
            for (int c = 0; c < w; c++)
            {
                int a = Body ? row[c * 2] : (row[c * 2 + 1] > row[c * 2] ? row[c * 2 + 1] - row[c * 2] : 0);
                if (Alpha) a = (int)Of255(a * Alpha->getcolor1(c, h - 1 - r));
                cvp[(size_t)r * w + c] = (byte)a;
            }
        }
    });
    g.cover = cvp;
    const int sung = Info->Sung();
#if VSFM_NATIVE_GPU
    if (GlassWaits(g, coverage, *Color, sung, Lit))
    {
        if (now) DrawGlass();
        return;
    }
#endif
    DrawGlass(g.bits, &seen);
    DrawGlassPiece(g, *Color, sung, Lit);
}
#endif
#ifdef _VSMOD
// \blend(bloom): the line's own light. Its coverage times its colour (gradients, images, noise and \mask included)
// is blurred over a pyramid of halving resolutions with one Gaussian of radius r per level (r, 2r, 4r, ... on
// screen); the levels are summed with weights falloff^k and 1 - exp(-strength * sum) is screened onto the video,
// so a strong core burns towards white and the wide levels leave a long soft tail. It draws outside the line's box,
// within lim, and returns the area it touched.
// o[i] = the sum over k of rows[k][i] * w[k], k from 0 up, for i < n: 32 floats in registers through all the taps
// (AVX2), then 8, then one by one; each product added in turn to a sum that starts at 0, as o[i] += did
static void bloomSumRows(float* o, const float* const* rows, const float* w, int nk, int n, bool avx2)
{
    int i = 0;
    if (avx2)
    {
        for (; i + 32 <= n; i += 32)
        {
            __m256 a0 = _mm256_setzero_ps(), a1 = a0, a2 = a0, a3 = a0;
            for (int k = 0; k < nk; k++)
            {
                const __m256 wk = _mm256_set1_ps(w[k]);
                const float* q = rows[k] + i;
                a0 = _mm256_add_ps(a0, _mm256_mul_ps(_mm256_loadu_ps(q), wk));
                a1 = _mm256_add_ps(a1, _mm256_mul_ps(_mm256_loadu_ps(q + 8), wk));
                a2 = _mm256_add_ps(a2, _mm256_mul_ps(_mm256_loadu_ps(q + 16), wk));
                a3 = _mm256_add_ps(a3, _mm256_mul_ps(_mm256_loadu_ps(q + 24), wk));
            }
            _mm256_storeu_ps(o + i, a0);
            _mm256_storeu_ps(o + i + 8, a1);
            _mm256_storeu_ps(o + i + 16, a2);
            _mm256_storeu_ps(o + i + 24, a3);
        }
        for (; i + 8 <= n; i += 8)
        {
            __m256 a0 = _mm256_setzero_ps();
            for (int k = 0; k < nk; k++) a0 = _mm256_add_ps(a0, _mm256_mul_ps(_mm256_loadu_ps(rows[k] + i), _mm256_set1_ps(w[k])));
            _mm256_storeu_ps(o + i, a0);
        }
        _mm256_zeroupper();
    }
    for (; i < n; i++)
    {
        float a = 0;
        for (int k = 0; k < nk; k++) a += rows[k][i] * w[k];
        o[i] = a;
    }
}

#ifdef _M_X64
// Test the actual light. Colours, clips and blended pieces can vary per
// pixel even when the style uses a neutral colour.
static bool bloomNeutral(const float* img, int W, int x0, int y0, int x1, int y1)
{
    for (int y = y0; y < y1; ++y)
    {
        const float* p = img + (size_t(y)*W+x0)*3;
        for (int x = x0; x < x1; ++x, p += 3)
            if (p[0] != p[1] || p[0] != p[2]) return false;
    }
    return true;
}
#endif

static void bloomBlur(float* img, float* tmp, int W, int H, const std::vector<float>& kw,
                      int kr, int& bx0, int& by0, int& bx1, int& by1)
{
    // the data lies in [bx0,bx1) x [by0,by1); outside is zero, so only that box widened by kr is worked on.
    // Both passes run along rows, one tap at a time, adding the taps in the same order for every pixel;
    // rows are independent, so bands of them go to several threads.
    const int cx0 = max(0, bx0 - kr), cx1 = min(W, bx1 + kr), cy0 = max(0, by0 - kr), cy1 = min(H, by1 + kr);
    const int ry0 = by0, ry1 = by1;
    const bool avx2 = vsfm::HasAVX2();
    const bool wide = avx2 && cx1-cx0 >= 64 && bx1-bx0 >= 2*kr;
#ifdef _M_X64
    // Only the middle of a two-pass blur needs the packed plane. Keep
    // the same tap order and restore all three channels before resampling.
    const bool neutral = wide && kr >= 8 && bloomNeutral(img, W, bx0, by0, bx1, by1);
#else
    constexpr bool neutral = false;
#endif
    const int channels = neutral ? 1 : 3;
    const int n = (cx1 - cx0) * channels;
    vsfm::ParallelRows(ry1 - ry0, cx1 - cx0, [&](int r0, int r1)
    {
        // Give the horizontal pass the same ordered SIMD dot products as
        // the vertical one. A band reuses a single zero-padded scanline,
        // avoiding a read and a write of every destination for every tap.
        std::vector<float> line;
        std::vector<const float*> starts;
        if(wide)
        {
            line.resize((size_t)n + 2*channels*kr);
            starts.resize(2*kr + 1);
            for (int k = 0; k <= 2*kr; ++k) starts[k] = line.data() + channels*k;
        }
        for (int y = ry0 + r0; y < ry0 + r1; y++)
        {
            const float* row = &img[(size_t)y * W * 3];
            float* o = &tmp[((size_t)y * W + cx0) * 3];
            if(wide)
            {
                float* dst = line.data() + channels*(bx0-cx0+kr);
                if (neutral)
                    for (int x = bx0; x < bx1; ++x) dst[x-bx0] = row[3*x];
                else
                    memcpy(dst, row + 3*bx0, (size_t)(bx1-bx0)*3*sizeof(float));
                bloomSumRows(o, starts.data(), kw.data(), 2*kr+1, n, true);
                continue;
            }
            for (int i = 0; i < n; i++) o[i] = 0;
            for (int k = -kr; k <= kr; k++)
            {
                const int xa = max(cx0, bx0 - k), xb = min(cx1, bx1 - k);
                if (xa >= xb) continue;
                const float wgt = kw[k + kr];
                const float* p = row + (ptrdiff_t)(xa + k) * 3;
                float* q = &tmp[((size_t)y * W + xa) * 3];
                for (int i = 0, m = (xb - xa) * 3; i < m; i++) q[i] += p[i] * wgt;
            }
        }
    });
    vsfm::ParallelRows(cy1 - cy0, cx1 - cx0, [&](int r0, int r1)
    {
        std::vector<const float*> rows(2 * kr + 1);
        for (int y = cy0 + r0; y < cy0 + r1; y++)
        {
            float* o = &img[((size_t)y * W + cx0) * 3];
            const int k0 = max(-kr, ry0 - y), k1 = min(kr, ry1 - 1 - y);
            for (int k = k0; k <= k1; k++) rows[k - k0] = &tmp[((size_t)(y + k) * W + cx0) * 3];
            bloomSumRows(o, rows.data(), &kw[0] + (k0 + kr), max(0, k1 - k0 + 1), n, avx2);
            if (neutral)
            {
                // Expand in place from the right to protect unread samples.
                for (int i = n; i-- > 0;) o[3*i] = o[3*i+1] = o[3*i+2] = o[i];
            }
        }
    });
    bx0 = cx0; bx1 = cx1; by0 = cy0; by1 = cy1;
}

// 1 - exp(-u) for u >= 0, from a table with linear steps (off by less than 2e-7): bloomTone(bloomToneTable(), u)
enum { BLOOM_TN = 16384 };
static const float BLOOM_TMAX = 20.0f;

static const float* bloomToneTable()
{
    struct Table
    {
        float v[BLOOM_TN + 2];
        Table() { for (int i = 0; i <= BLOOM_TN + 1; i++) v[i] = 1.0f - (float)exp(-(double)i * BLOOM_TMAX / BLOOM_TN); }
    };
    static const Table t;
    return t.v;
}

static inline float bloomTone(const float* t, float u)
{
    if (!(u > 0)) return 0;
    if (u >= BLOOM_TMAX) return 1.0f - expf(-u);
    const float f = u * (BLOOM_TN / BLOOM_TMAX);
    const int i = (int)f;
    return t[i] + (t[i + 1] - t[i]) * (f - i);
}

// the box of what a band of rows touched; bands are merged afterwards
// a 4 x 4 ordered dither, thresholds in (0, 1)
static const float s_bayer4[4][4] = {{0.5f / 16, 8.5f / 16, 2.5f / 16, 10.5f / 16}, {12.5f / 16, 4.5f / 16, 14.5f / 16, 6.5f / 16},
                                     {3.5f / 16, 11.5f / 16, 1.5f / 16, 9.5f / 16}, {15.5f / 16, 7.5f / 16, 13.5f / 16, 5.5f / 16}};

struct BloomBox
{
    int x0, y0, x1, y1;
    BloomBox() : x0(INT_MAX), y0(INT_MAX), x1(INT_MIN), y1(INT_MIN) {}
    void add(int x, int y) { if (x < x0) x0 = x; if (x >= x1) x1 = x + 1; if (y < y0) y0 = y; if (y >= y1) y1 = y + 1; }
    void add(const BloomBox& b) { if (b.x0 < x0) x0 = b.x0; if (b.x1 > x1) x1 = b.x1; if (b.y0 < y0) y0 = b.y0; if (b.y1 > y1) y1 = b.y1; }
    bool empty() const { return x1 <= x0 || y1 <= y0; }
};

// bloomTone eight at a time (AVX2): the table read by gathers, past its end 1 - exp(-u) one by one. It has to be part of
// the loops that use it: Visual C++ 14.44 makes a function of it otherwise, and frames of glows take up to 4.5 times as long
static __forceinline __m256 bloomTone8(const float* t, __m256 u)
{
    const __m256 pos = _mm256_cmp_ps(u, _mm256_setzero_ps(), _CMP_GT_OQ);
    const __m256 big = _mm256_cmp_ps(u, _mm256_set1_ps(BLOOM_TMAX), _CMP_GE_OQ);
    const __m256 f = _mm256_mul_ps(u, _mm256_set1_ps(BLOOM_TN / BLOOM_TMAX));
    const __m256i i = _mm256_and_si256(_mm256_min_epi32(_mm256_cvttps_epi32(f), _mm256_set1_epi32(BLOOM_TN)),
                                       _mm256_castps_si256(_mm256_andnot_ps(big, pos)));
    const __m256 t0 = _mm256_i32gather_ps(t, i, 4), t1 = _mm256_i32gather_ps(t + 1, i, 4);
    __m256 r = _mm256_and_ps(_mm256_add_ps(t0, _mm256_mul_ps(_mm256_sub_ps(t1, t0), _mm256_sub_ps(f, _mm256_cvtepi32_ps(i)))), pos);
    if (_mm256_movemask_ps(big))
    {
        float rr[8], uu[8];
        _mm256_storeu_ps(rr, r);
        _mm256_storeu_ps(uu, u);
        for (int l = 0; l < 8; l++) if (uu[l] >= BLOOM_TMAX) rr[l] = 1.0f - expf(-uu[l]);
        r = _mm256_loadu_ps(rr);
    }
    return r;
}

// one colour of eight pixels px with g of what under has left to white, and the dither d: dv + (int)(g (255 - uv) + d), at
// most 255, in place; marks in any the pixels it changes. (Screened by g, where under is px)
template<int SH> static inline __m256i screenCh8(__m256i px, __m256i under, __m256 g, __m256 d, __m256i& any)
{
    const __m256i dv = _mm256_and_si256(_mm256_srli_epi32(px, SH), _mm256_set1_epi32(0xff));
    const __m256i uv = _mm256_and_si256(_mm256_srli_epi32(under, SH), _mm256_set1_epi32(0xff));
    const __m256 room = _mm256_cvtepi32_ps(_mm256_sub_epi32(_mm256_set1_epi32(255), uv));
    __m256i nv = _mm256_add_epi32(dv, _mm256_cvttps_epi32(_mm256_add_ps(_mm256_mul_ps(g, room), d)));
    nv = _mm256_min_epi32(nv, _mm256_set1_epi32(255));
    any = _mm256_or_si256(any, _mm256_andnot_si256(_mm256_cmpeq_epi32(nv, dv), _mm256_set1_epi32(-1)));
    return _mm256_slli_epi32(nv, SH);
}

// the lanes of a mask as the columns x .. x + 7: widens [lo, hi)
static inline void maskSpan(int m, int x, int& lo, int& hi)
{
    unsigned long b0, b1;
    _BitScanForward(&b0, (unsigned long)m);
    _BitScanReverse(&b1, (unsigned long)m);
    if (x + (int)b0 < lo) lo = x + (int)b0;
    if (x + (int)b1 + 1 > hi) hi = x + (int)b1 + 1;
}

// The least light, all three colours together, that can change a pixel. With the strength (and the HDR pass's factor) it has to
// come to 1/32 of a level, as the dither adds at most 31/32. So what lies below it is left out and nothing of the glow is lost
static inline float GlowLeast(float K, float HK) { return 1.0f / (8192.0f * K * HK); }

// DrawBloom's screen, eight pixels at a time (AVX2) from x0 while eight are left: dst[x] and the glow starting at a;
// returns where it stopped, and widens [lo, hi) by what it wrote
static int BloomScreenRow_AVX2(DWORD* dst, const float* a, int x0, int x1, int X0, float K, float HK, const float* tone,
                               const float* bay, int& lo, int& hi)
{
    const __m256i p0 = _mm256_setr_epi32(0, 3, 6, 1, 4, 7, 2, 5), p1 = _mm256_setr_epi32(1, 4, 7, 2, 5, 0, 3, 6);
    const __m256i p2 = _mm256_setr_epi32(2, 5, 0, 3, 6, 1, 4, 7);
    const __m256 vK = _mm256_set1_ps(K), vHK = _mm256_set1_ps(HK), least = _mm256_set1_ps(GlowLeast(K, HK));
    const int ph = X0 + x0;
    const __m256 d = _mm256_setr_ps(bay[ph & 3], bay[(ph + 1) & 3], bay[(ph + 2) & 3], bay[(ph + 3) & 3],
                                    bay[ph & 3], bay[(ph + 1) & 3], bay[(ph + 2) & 3], bay[(ph + 3) & 3]);
    int x = x0;
    for (; x + 8 <= x1; x += 8)
    {
        // eight pixels of three floats: c0 the first of each, c1 the second, c2 the third
        const float* p = a + (size_t)(x - x0) * 3;
        const __m256 v0 = _mm256_loadu_ps(p), v1 = _mm256_loadu_ps(p + 8), v2 = _mm256_loadu_ps(p + 16);
        const __m256 c0 = _mm256_permutevar8x32_ps(_mm256_blend_ps(_mm256_blend_ps(v0, v1, 0x92), v2, 0x24), p0);
        const __m256 c1 = _mm256_permutevar8x32_ps(_mm256_blend_ps(_mm256_blend_ps(v0, v1, 0x24), v2, 0x49), p1);
        const __m256 c2 = _mm256_permutevar8x32_ps(_mm256_blend_ps(_mm256_blend_ps(v0, v1, 0x49), v2, 0x92), p2);
        const __m256 act = _mm256_cmp_ps(_mm256_add_ps(_mm256_add_ps(c0, c1), c2), least, _CMP_NLT_UQ);
        const int am = _mm256_movemask_ps(act);
        if (!am) continue;
        DWORD* q = dst + x;
        const __m256i px = _mm256_loadu_si256((const __m256i*)q);
        __m256i any = _mm256_setzero_si256();
        __m256i o = _mm256_and_si256(px, _mm256_set1_epi32((int)0xff000000));
        const __m256 g0 = _mm256_mul_ps(vHK, bloomTone8(tone, _mm256_mul_ps(vK, c0)));
        __m256 g1 = g0, g2 = g0;
#ifdef _M_X64
        // A neutral glow needs just one pair of table gathers per pixel.
        const __m256 equal = _mm256_and_ps(_mm256_cmp_ps(c0, c1, _CMP_EQ_OQ), _mm256_cmp_ps(c0, c2, _CMP_EQ_OQ));
        if (_mm256_movemask_ps(equal) != 0xff)
#endif
        {
            g1 = _mm256_mul_ps(vHK, bloomTone8(tone, _mm256_mul_ps(vK, c1)));
            g2 = _mm256_mul_ps(vHK, bloomTone8(tone, _mm256_mul_ps(vK, c2)));
        }
        o = _mm256_or_si256(o, screenCh8<0>(px, px, g0, d, any));
        o = _mm256_or_si256(o, screenCh8<8>(px, px, g1, d, any));
        o = _mm256_or_si256(o, screenCh8<16>(px, px, g2, d, any));
        _mm256_maskstore_epi32((int*)q, _mm256_castps_si256(act), o);
        maskSpan(am, x, lo, hi);
    }
    _mm256_zeroupper();
    return x;
}

// DrawRays' screen, eight pixels at a time (AVX2) while eight are left: the frame row dst from the column X0, the
// rays' light a (four floats a pixel), each pixel's distance from the source (su, the row dy below it) times norm,
// hidden by the glyphs' coverage covRow at X - ox0 within [0, w) (no row: nothing hides). Where they hide some of it, it is
// the light that the pixel from before they were drawn takes (underRow, as covRow), which gets it whole (keep: for the
// next source). Writes only the pixels it changes, returns where it stopped and widens [lo, hi) (frame columns) by
// what it wrote
static int RaysScreenRow_AVX2(DWORD* dst, const float* a, int X0, int n, double su, double dy, float norm,
                              const float* covRow, DWORD* underRow, bool keep, int ox0, int w, float HK, const float* tone,
                              const float* bay, int& lo, int& hi)
{
    const __m256i perm = _mm256_setr_epi32(0, 4, 1, 5, 2, 6, 3, 7), lane = _mm256_setr_epi32(0, 1, 2, 3, 4, 5, 6, 7);
    const __m256 zero = _mm256_setzero_ps(), one = _mm256_set1_ps(1.0f), vHK = _mm256_set1_ps(HK), vnorm = _mm256_set1_ps(norm);
    const __m256d dy2 = _mm256_set1_pd(dy * dy), half = _mm256_set1_pd(0.5), vsu = _mm256_set1_pd(su);
    const __m256 d = _mm256_setr_ps(bay[X0 & 3], bay[(X0 + 1) & 3], bay[(X0 + 2) & 3], bay[(X0 + 3) & 3],
                                    bay[X0 & 3], bay[(X0 + 1) & 3], bay[(X0 + 2) & 3], bay[(X0 + 3) & 3]);
    const __m256i vw = _mm256_set1_epi32(w);
    int x = 0;
    for (; x + 8 <= n; x += 8)
    {
        // eight pixels of four floats to three rows of eight
        const float* p = a + (size_t)x * 4;
        const __m256 v0 = _mm256_loadu_ps(p), v1 = _mm256_loadu_ps(p + 8), v2 = _mm256_loadu_ps(p + 16), v3 = _mm256_loadu_ps(p + 24);
        const __m256 t0 = _mm256_unpacklo_ps(v0, v1), t1 = _mm256_unpackhi_ps(v0, v1);
        const __m256 t2 = _mm256_unpacklo_ps(v2, v3), t3 = _mm256_unpackhi_ps(v2, v3);
        const __m256 c0 = _mm256_permutevar8x32_ps(_mm256_shuffle_ps(t0, t2, _MM_SHUFFLE(1, 0, 1, 0)), perm);
        const __m256 c1 = _mm256_permutevar8x32_ps(_mm256_shuffle_ps(t0, t2, _MM_SHUFFLE(3, 2, 3, 2)), perm);
        const __m256 c2 = _mm256_permutevar8x32_ps(_mm256_shuffle_ps(t1, t3, _MM_SHUFFLE(1, 0, 1, 0)), perm);
        __m256 act = _mm256_cmp_ps(_mm256_add_ps(_mm256_add_ps(c0, c1), c2), zero, _CMP_NLE_UQ);
        if (!_mm256_movemask_ps(act)) continue;
        const int X = X0 + x;
        const __m256d dxa = _mm256_sub_pd(_mm256_add_pd(_mm256_cvtepi32_pd(_mm_add_epi32(_mm_set1_epi32(X), _mm_setr_epi32(0, 1, 2, 3))), half), vsu);
        const __m256d dxb = _mm256_sub_pd(_mm256_add_pd(_mm256_cvtepi32_pd(_mm_add_epi32(_mm_set1_epi32(X), _mm_setr_epi32(4, 5, 6, 7))), half), vsu);
        const __m128 la = _mm256_cvtpd_ps(_mm256_sqrt_pd(_mm256_add_pd(_mm256_mul_pd(dxa, dxa), dy2)));
        const __m128 lb = _mm256_cvtpd_ps(_mm256_sqrt_pd(_mm256_add_pd(_mm256_mul_pd(dxb, dxb), dy2)));
        const __m256 len = _mm256_mul_ps(_mm256_insertf128_ps(_mm256_castps128_ps256(la), lb, 1), vnorm);
        __m256 hide = one;
        __m256i part = _mm256_setzero_si256();
        if (covRow)
        {
            const __m256i ox = _mm256_add_epi32(_mm256_set1_epi32(X - ox0), lane);
            const __m256i in = _mm256_andnot_si256(_mm256_cmpgt_epi32(_mm256_setzero_si256(), ox), _mm256_cmpgt_epi32(vw, ox));
            hide = _mm256_sub_ps(one, _mm256_mask_i32gather_ps(zero, covRow, ox, _mm256_castsi256_ps(in), 4));
            part = _mm256_castps_si256(_mm256_cmp_ps(hide, one, _CMP_LT_OQ));
        }
        act = _mm256_and_ps(act, _mm256_cmp_ps(hide, zero, _CMP_NLE_UQ));
        if (!_mm256_movemask_ps(act)) continue;
        DWORD* q = dst + X;
        const __m256i px = _mm256_loadu_si256((const __m256i*)q);
        const __m256 g0 = _mm256_mul_ps(vHK, bloomTone8(tone, _mm256_mul_ps(c0, len)));
        const __m256 g1 = _mm256_mul_ps(vHK, bloomTone8(tone, _mm256_mul_ps(c1, len)));
        const __m256 g2 = _mm256_mul_ps(vHK, bloomTone8(tone, _mm256_mul_ps(c2, len)));
        __m256i up = px;
        if (_mm256_movemask_epi8(part))
        {
            int* const from = (int*)underRow + ((ptrdiff_t)X - ox0);
            up = _mm256_blendv_epi8(px, _mm256_maskload_epi32(from, part), part);
            if (keep)
            {
                __m256i none = _mm256_setzero_si256();
                const __m256i lit = _mm256_or_si256(screenCh8<0>(up, up, g0, d, none), _mm256_or_si256(screenCh8<8>(up, up, g1, d, none), screenCh8<16>(up, up, g2, d, none)));
                _mm256_maskstore_epi32(from, _mm256_and_si256(part, _mm256_castps_si256(act)), lit);
            }
        }
        __m256i any = _mm256_setzero_si256();
        __m256i o = _mm256_and_si256(px, _mm256_set1_epi32((int)0xff000000));
        o = _mm256_or_si256(o, screenCh8<0>(px, up, _mm256_mul_ps(hide, g0), d, any));
        o = _mm256_or_si256(o, screenCh8<8>(px, up, _mm256_mul_ps(hide, g1), d, any));
        o = _mm256_or_si256(o, screenCh8<16>(px, up, _mm256_mul_ps(hide, g2), d, any));
        const __m256i wr = _mm256_and_si256(_mm256_castps_si256(act), any);
        const int wm = _mm256_movemask_ps(_mm256_castsi256_ps(wr));
        if (!wm) continue;
        _mm256_maskstore_epi32((int*)q, wr, o);
        maskSpan(wm, X, lo, hi);
    }
    _mm256_zeroupper();
    return x;
}

// The same light into three planes (to, from the column X0 on) instead of the frame: each source's screened onto what is
// there, and hidden by the coverage. All of it is hidden alike, so what is there times (hide - it) is that too
static int RaysKeepRow_AVX2(float* const to[3], const float* a, int X0, int n, double su, double dy, float norm,
                            const float* covRow, int ox0, int w, const float* tone)
{
    const __m256i perm = _mm256_setr_epi32(0, 4, 1, 5, 2, 6, 3, 7), lane = _mm256_setr_epi32(0, 1, 2, 3, 4, 5, 6, 7);
    const __m256 zero = _mm256_setzero_ps(), one = _mm256_set1_ps(1.0f), vnorm = _mm256_set1_ps(norm);
    const __m256d dy2 = _mm256_set1_pd(dy * dy), half = _mm256_set1_pd(0.5), vsu = _mm256_set1_pd(su);
    const __m256i vw = _mm256_set1_epi32(w);
    int x = 0;
    for (; x + 8 <= n; x += 8)
    {
        const float* p = a + (size_t)x * 4;
        const __m256 v0 = _mm256_loadu_ps(p), v1 = _mm256_loadu_ps(p + 8), v2 = _mm256_loadu_ps(p + 16), v3 = _mm256_loadu_ps(p + 24);
        const __m256 t0 = _mm256_unpacklo_ps(v0, v1), t1 = _mm256_unpackhi_ps(v0, v1);
        const __m256 t2 = _mm256_unpacklo_ps(v2, v3), t3 = _mm256_unpackhi_ps(v2, v3);
        const __m256 c[3] = { _mm256_permutevar8x32_ps(_mm256_shuffle_ps(t0, t2, _MM_SHUFFLE(1, 0, 1, 0)), perm),
                              _mm256_permutevar8x32_ps(_mm256_shuffle_ps(t0, t2, _MM_SHUFFLE(3, 2, 3, 2)), perm),
                              _mm256_permutevar8x32_ps(_mm256_shuffle_ps(t1, t3, _MM_SHUFFLE(1, 0, 1, 0)), perm) };
        if (!_mm256_movemask_ps(_mm256_cmp_ps(_mm256_add_ps(_mm256_add_ps(c[0], c[1]), c[2]), zero, _CMP_NLE_UQ))) continue;
        const int X = X0 + x;
        const __m256d dxa = _mm256_sub_pd(_mm256_add_pd(_mm256_cvtepi32_pd(_mm_add_epi32(_mm_set1_epi32(X), _mm_setr_epi32(0, 1, 2, 3))), half), vsu);
        const __m256d dxb = _mm256_sub_pd(_mm256_add_pd(_mm256_cvtepi32_pd(_mm_add_epi32(_mm_set1_epi32(X), _mm_setr_epi32(4, 5, 6, 7))), half), vsu);
        const __m128 la = _mm256_cvtpd_ps(_mm256_sqrt_pd(_mm256_add_pd(_mm256_mul_pd(dxa, dxa), dy2)));
        const __m128 lb = _mm256_cvtpd_ps(_mm256_sqrt_pd(_mm256_add_pd(_mm256_mul_pd(dxb, dxb), dy2)));
        const __m256 len = _mm256_mul_ps(_mm256_insertf128_ps(_mm256_castps128_ps256(la), lb, 1), vnorm);
        __m256 hide = one;
        if (covRow)
        {
            const __m256i ox = _mm256_add_epi32(_mm256_set1_epi32(X - ox0), lane);
            const __m256i in = _mm256_andnot_si256(_mm256_cmpgt_epi32(_mm256_setzero_si256(), ox), _mm256_cmpgt_epi32(vw, ox));
            hide = _mm256_sub_ps(one, _mm256_mask_i32gather_ps(zero, covRow, ox, _mm256_castsi256_ps(in), 4));
        }
        for (int k = 0; k < 3; k++)
        {
            const __m256 was = _mm256_loadu_ps(to[k] + x);
            _mm256_storeu_ps(to[k] + x, _mm256_add_ps(was, _mm256_mul_ps(_mm256_sub_ps(hide, was), bloomTone8(tone, _mm256_mul_ps(c[k], len)))));
        }
    }
    _mm256_zeroupper();
    return x;
}

// LayRays' row, eight pixels at a time (AVX2) while eight are left: dst and the planes p from the frame's column X0 on, the
// frame from before (underRow, w pixels from the column ox0 on, or none). As RaysScreenRow_AVX2 otherwise
static int RaysLayRow_AVX2(DWORD* dst, const float* const p[3], int X0, int n, const DWORD* underRow, int ox0, int w, float HK,
                           float gain, const float* bay, int& lo, int& hi)
{
    const __m256i lane = _mm256_setr_epi32(0, 1, 2, 3, 4, 5, 6, 7), vw = _mm256_set1_epi32(w);
    const __m256 zero = _mm256_setzero_ps(), one = _mm256_set1_ps(1.0f), vHK = _mm256_set1_ps(HK), vgain = _mm256_set1_ps(gain);
    const __m256 d = _mm256_setr_ps(bay[X0 & 3], bay[(X0 + 1) & 3], bay[(X0 + 2) & 3], bay[(X0 + 3) & 3],
                                    bay[X0 & 3], bay[(X0 + 1) & 3], bay[(X0 + 2) & 3], bay[(X0 + 3) & 3]);
    int x = 0;
    for (; x + 8 <= n; x += 8)
    {
        const __m256 c0 = _mm256_loadu_ps(p[0] + x), c1 = _mm256_loadu_ps(p[1] + x), c2 = _mm256_loadu_ps(p[2] + x);
        const __m256 act = _mm256_cmp_ps(_mm256_add_ps(_mm256_add_ps(c0, c1), c2), zero, _CMP_GT_OQ);
        if (!_mm256_movemask_ps(act)) continue;
        const __m256i px = _mm256_loadu_si256((const __m256i*)(dst + x));
        __m256i up = px;
        if (underRow)
        {
            const __m256i ox = _mm256_add_epi32(_mm256_set1_epi32(X0 + x - ox0), lane);
            const __m256i in = _mm256_andnot_si256(_mm256_cmpgt_epi32(_mm256_setzero_si256(), ox), _mm256_cmpgt_epi32(vw, ox));
            up = _mm256_blendv_epi8(px, _mm256_maskload_epi32((const int*)underRow + ((ptrdiff_t)X0 + x - ox0), in), in);
        }
        const auto share = [&](__m256 c) { return _mm256_mul_ps(vHK, _mm256_max_ps(zero, _mm256_min_ps(one, _mm256_mul_ps(c, vgain)))); };
        __m256i any = _mm256_setzero_si256();
        __m256i o = _mm256_and_si256(px, _mm256_set1_epi32((int)0xff000000));
        o = _mm256_or_si256(o, screenCh8<0>(px, up, share(c0), d, any));
        o = _mm256_or_si256(o, screenCh8<8>(px, up, share(c1), d, any));
        o = _mm256_or_si256(o, screenCh8<16>(px, up, share(c2), d, any));
        const __m256i wr = _mm256_and_si256(_mm256_castps_si256(act), any);
        const int wm = _mm256_movemask_ps(_mm256_castsi256_ps(wr));
        if (!wm) continue;
        _mm256_maskstore_epi32((int*)(dst + x), wr, o);
        maskSpan(wm, X0 + x, lo, hi);
    }
    _mm256_zeroupper();
    return x;
}

// DrawBloom's stretch across, eight fine pixels at a time (AVX2) from fine pixel i (column x0 + i, even) while
// x0 + i + 8 <= xe, into o (three floats a pixel) from the coarse row src: fine 2m is coarse m - 1 times a quarter plus
// m times three quarters, 2m + 1 is m times three quarters plus m + 1 times a quarter (a * (1 - fx) + b * fx with fx
// 0.75 and 0.25: what the bilinear weights are there). Coarse m - 1 .. m + 4 are read. Returns where it stopped.
static int BloomStretch8_AVX2(const float* src, float* o, int x0, int i, int xe)
{
    // the left and right coarse values of 24 fine floats, as lanes of loads at P - 3 | P, P + 2 | P + 5, P + 4 | P + 7
    const __m256i pa = _mm256_setr_epi32(0, 1, 2, 3, 4, 5, 3, 4), pb = _mm256_setr_epi32(0, 1, 2, 3, 1, 2, 3, 4);
    const __m256i pc = _mm256_setr_epi32(3, 4, 2, 3, 4, 5, 6, 7);
    const __m256 la = _mm256_setr_ps(0.25f, 0.25f, 0.25f, 0.75f, 0.75f, 0.75f, 0.25f, 0.25f);
    const __m256 lb = _mm256_setr_ps(0.25f, 0.75f, 0.75f, 0.75f, 0.25f, 0.25f, 0.25f, 0.75f);
    const __m256 lc = _mm256_setr_ps(0.75f, 0.75f, 0.25f, 0.25f, 0.25f, 0.75f, 0.75f, 0.75f);
    const __m256 one = _mm256_set1_ps(1.0f);
    const __m256 ra = _mm256_sub_ps(one, la), rb = _mm256_sub_ps(one, lb), rc = _mm256_sub_ps(one, lc);
    for (int x = x0 + i; x + 8 <= xe; x += 8, i += 8)
    {
        const float* P = src + (size_t)(x >> 1) * 3;
        float* q = o + (size_t)i * 3;
        _mm256_storeu_ps(q, _mm256_add_ps(_mm256_mul_ps(_mm256_permutevar8x32_ps(_mm256_loadu_ps(P - 3), pa), la),
                                          _mm256_mul_ps(_mm256_permutevar8x32_ps(_mm256_loadu_ps(P), pa), ra)));
        _mm256_storeu_ps(q + 8, _mm256_add_ps(_mm256_mul_ps(_mm256_permutevar8x32_ps(_mm256_loadu_ps(P + 2), pb), lb),
                                              _mm256_mul_ps(_mm256_permutevar8x32_ps(_mm256_loadu_ps(P + 5), pb), rb)));
        _mm256_storeu_ps(q + 16, _mm256_add_ps(_mm256_mul_ps(_mm256_permutevar8x32_ps(_mm256_loadu_ps(P + 4), pc), lc),
                                               _mm256_mul_ps(_mm256_permutevar8x32_ps(_mm256_loadu_ps(P + 7), pc), rc)));
    }
    _mm256_zeroupper();
    return i;
}

// DrawBloom's fine row: o[i] = t[i] gy + b[i] fy, plus s[i] wk for i0 <= i < i1, for i < n (AVX2, then one by one)
static void BloomMixRow_AVX2(float* o, const float* t, const float* b, const float* s, int i0, int i1, int n,
                             float gy, float fy, float wk)
{
    const __m256 vgy = _mm256_set1_ps(gy), vfy = _mm256_set1_ps(fy), vwk = _mm256_set1_ps(wk);
    auto two = [&](int a, int e)
    {
        int i = a;
        for (; i + 8 <= e; i += 8)
            _mm256_storeu_ps(o + i, _mm256_add_ps(_mm256_mul_ps(_mm256_loadu_ps(t + i), vgy), _mm256_mul_ps(_mm256_loadu_ps(b + i), vfy)));
        for (; i < e; i++) o[i] = t[i] * gy + b[i] * fy;
    };
    two(0, i0);
    int i = i0;
    for (; i + 8 <= i1; i += 8)
        _mm256_storeu_ps(o + i, _mm256_add_ps(_mm256_add_ps(_mm256_mul_ps(_mm256_loadu_ps(t + i), vgy), _mm256_mul_ps(_mm256_loadu_ps(b + i), vfy)),
                                              _mm256_mul_ps(_mm256_loadu_ps(s + i), vwk)));
    for (; i < i1; i++) o[i] = t[i] * gy + b[i] * fy + s[i] * wk;
    two(i1, n);
    _mm256_zeroupper();
}

// a buffer of floats that only grows, its old contents let go (nothing in it is read before it is written), from
// the big-block pool: a fresh buffer of a megabyte or more from the system faults in page by page
struct BloomBuf
{
    float* p;
    size_t cap;
    BloomBuf() : p(nullptr), cap(0) {}
    ~BloomBuf() { drop(); }
    float* need(size_t n)
    {
        if (n > cap)
        {
            vsfm::BigFree(p);
            p = (float*)vsfm::BigAlloc(n * sizeof(float));
            cap = p ? n : 0;
        }
        return p;
    }
    void drop() { vsfm::BigFree(p); p = nullptr; cap = 0; }
    void swap(BloomBuf& o) { std::swap(p, o.p); std::swap(cap, o.cap); }
    float& operator[](size_t i) { return p[i]; }
    const float& operator[](size_t i) const { return p[i]; }
private:
    BloomBuf(const BloomBuf&);
    BloomBuf& operator=(const BloomBuf&);
};


// Retain the last filtered light, independent of the frame it is
// screened onto. The finest rows fit in the filter scratch after the
// last blur. Only the exact, tightly packed input needs extra storage.
struct BloomField
{
    std::unique_ptr<float[]> input;
    size_t capacity = 0;
    int width = 0, height = 0, levels = 0;
    float radius = 0, falloff = 0;
    BloomBox lit;
    RECT result = {};
    bool valid = false;
#ifdef _M_X64
    // After a miss, watch a component that changed. During a fade it
    // can keep changing each frame. This only defers storage. A cache
    // hit always requires an exact comparison of every input row.
    ptrdiff_t sample = -1;
    float previous = 0;
#endif

    bool match(const float* light, int w, int h, const BloomBox& b, int n, float r, float f)
    {
        if(!valid || width!=w || height!=h || levels!=n || radius!=r || falloff!=f ||
           b.x0!=lit.x0 || b.x1!=lit.x1 || b.y0!=lit.y0 || b.y1!=lit.y1) return false;
        const size_t row = size_t(b.x1-b.x0)*3;
        for(int y=b.y0; y<b.y1; ++y)
        {
            const float* src = light+(size_t(y)*w+b.x0)*3;
            const float* cached = input.get()+(y-b.y0)*row;
            if(!memcmp(cached,src,row*sizeof(float))) continue;
#ifdef _M_X64
            for(size_t i=0; i<row; ++i)
                if(src[i]!=cached[i])
                {
                    sample = src+i-light;
                    previous = cached[i];
                    break;
                }
#endif
            return false;
        }
        return true;
    }

    bool begin(const float* light, int w, int h, const BloomBox& b, int n, float r, float f)
    {
        valid = false; // any failure during filtering invalidates the previous result
        const size_t row = size_t(b.x1-b.x0)*3, count = row*(b.y1-b.y0);
        if(count>(1u<<20) || size_t(w)*h*3>(1u<<23)) return false;
#ifdef _M_X64
        if(sample>=0 && w==width && h==height && b.x0==lit.x0 && b.x1==lit.x1 &&
           b.y0==lit.y0 && b.y1==lit.y1)
        {
            const float now = light[sample];
            if(now!=previous)
            {
                previous = now;
                return false;
            }
        }
        sample = -1;
#endif
        if(count>capacity)
        {
            auto* next = new(std::nothrow) float[count];
            if(!next) return false;
            input.reset(next);
            capacity = count;
        }
        for(int y=b.y0; y<b.y1; ++y)
            memcpy(input.get()+(y-b.y0)*row,light+(size_t(y)*w+b.x0)*3,row*sizeof(float));
        width = w; height = h; lit = b; levels = n; radius = r; falloff = f;
        return true;
    }
};

// the buffers of DrawBloom, kept between calls (one set per thread)
struct BloomScratch
{
    BloomBuf lv[8], tmp, acc, up;
    BloomField field;
    void trim()
    {
        // a very large bloom (most of a big frame) gives its buffers back to the pool
        const size_t big = (size_t)1 << 23;
        for (int i = 0; i < 8; i++) if (lv[i].cap > big) lv[i].drop();
        if (tmp.cap > big) tmp.drop();
        if (acc.cap > big) acc.drop();
        if (up.cap > big) up.drop();
        if (field.levels==1 ? !acc.p : !tmp.p) field.valid = false;
    }
};
static thread_local BloomScratch s_bloom;
// on each thread that sums the levels: two coarse rows stretched across, and a row of the finest level's sum
static thread_local std::vector<float> s_bloomRows;

// \bloom in two steps: the light of a piece (DrawBloom), and the glow of one piece's light or of several (DrawGlow). The
// glow is 1 - exp(-strength x light) screened onto the picture. So glows drawn one after another are the glow of their
// light added up: 1 - (1 - a)(1 - b) = 1 - exp(-(u + v)) for a = 1 - exp(-u), b = 1 - exp(-v). While a frame is drawn the
// pieces wait (GlowsWait) until something else is drawn or the picture is read, and those of the same radius, levels and
// falloff, close enough for it to pay, are drawn as one.
namespace
{
    struct BloomPiece
    {
        BloomBuf light;     // three floats a pixel: the premultiplied colour, 0 where nothing is covered
        int x, y, w, h;     // on the picture
        BloomBox lit;       // where the light is not 0, in the piece
        float K;
    };
    struct BloomGlow : GlowShape
    {
        DWORD* bits;        // the picture
#ifdef VMOD_CSRI
        vmod::FrameBackup* backup;
#endif
        ptrdiff_t pitch;
        bool shares;
        CRect* got;         // takes in what the glow touches
        float HK;
        std::vector<std::unique_ptr<BloomPiece> > pieces;

        explicit BloomGlow(const GlowShape& shape) : GlowShape(shape) {}
        bool like(const BloomGlow& g) const
        {
#ifdef VMOD_CSRI
            if (backup != g.backup) return false;
#endif
            return bits == g.bits && got == g.got && shares == g.shares && HK == 1 && g.HK == 1 && GlowShape::like(g);
        }
    };
    struct WaitingGlows
    {
        std::vector<BloomGlow> glows;
        size_t held;        // floats
        CRect* got;
#if VSFM_NATIVE_GPU
        vsfm::gpu::GlassQueue glass; // all of it is older than the glows
#endif
        WaitingGlows() : held(0), got(NULL) {}
    };
    thread_local WaitingGlows* s_waiting = NULL;
}

static void DrawGlow(const BloomGlow& g, RECT& out);

GlowShape::GlowShape(const MOD_GRADIENT& paint, const RECT& within, const RECT& piece) : lim(within), box(piece)
{
    R = min(400.0f, max(0.5f, paint.bloomR));
    F = max(0.0f, paint.bloomFall);
    N = max(1, min(8, paint.bloomLv));
}
// 3.5 radii to either side. At 2.5 the sum of what is left out is 1/80 of the light, and a strong glow ended with a step of
// some levels; now it is 1/2000
int GlowShape::kernel() const { return max(1, (int)ceil(R * 3.5f)); }
RECT GlowShape::region(const RECT& b, bool several) const
{
    // the glow reaches no more than 1024 pixels past the letters: a radius of 400 already fills that, and a
    // larger one would only make the kernel longer
    const int M = min(1024, kernel() * (1 << (N - 1)) + 2), whole = several ? ~((1 << (N - 1)) - 1) : ~0;
    const RECT r = { max(lim.left, (LONG)((b.left - M) & whole)), max(lim.top, (LONG)((b.top - M) & whole)),
                     min(lim.right, b.right + M), min(lim.bottom, b.bottom + M) };
    return r;
}
bool GlowShape::like(const GlowShape& g) const
{
    return R >= 1 && R == g.R && F == g.F && N == g.N && lim.left == g.lim.left && lim.top == g.lim.top
           && lim.right == g.lim.right && lim.bottom == g.lim.bottom;
}
// How the blur and the levels are rounded is written out in the next two, and not left to the fast arithmetic of the rest. There
// it was the compiler that chose, by what else is in this file, where to divide and where to multiply by 1/x. The two may round
// to neighbouring numbers, and with the dither a pixel of the glow to another level
#pragma float_control(precise, on, push)
__declspec(noinline) std::vector<float> GlowShape::weights() const
{
    const int kr = kernel();
    std::vector<float> kw(2 * kr + 1);
    float sum = 0;
#if defined(__EMSCRIPTEN__) || defined(_MSC_VER) && !defined(__clang__)
    // The common coefficient is rounded once.
    const float scale = -1.0f / (2 * R * R);
    for (int k = -kr; k <= kr; k++) sum += kw[k + kr] = expf((k * k) * scale);
    const float exact = 1.f / sum;
    // Blocks of 16 are normalized with one Newton step after RCPPS,
    // the scalar tail with a correctly rounded reciprocal.
#ifdef __EMSCRIPTEN__
    const float r = vsfm::ReciprocalEstimate(sum);
#else
    const float r = _mm_cvtss_f32(_mm_rcp_ss(_mm_set_ss(sum)));
#endif
    const float refined = (r + r) - (r * r) * sum;
    const int packed = (2 * kr + 1) & ~15;
    for (int k = 0; k < packed; ++k) kw[k] *= refined;
    for (int k = packed; k <= 2 * kr; ++k) kw[k] *= exact;
#else
    for (int k = -kr; k <= kr; k++) sum += kw[k + kr] = expf(-(float)(k * k) / (2 * R * R));
    for (int k = 0; k <= 2 * kr; k++) kw[k] /= sum;
#endif
    return kw;
}
__declspec(noinline) float GlowShape::share(int level) const
{
    float tot = 0;
    int k = 0;
#if defined(_MSC_VER) && !defined(__clang__)
    // four at a time, as the compiler had it
    __m128 four = _mm_setzero_ps();
    for (; k + 4 <= N; k += 4)
        four = _mm_add_ps(four, _mm_pow_ps(_mm_set1_ps(F), _mm_set_ps(k + 3.0f, k + 2.0f, k + 1.0f, (float)k)));
    four = _mm_add_ps(_mm_movehl_ps(four, four), four);
    tot = _mm_cvtss_f32(_mm_add_ss(four, _mm_shuffle_ps(four, four, 0xf5)));
#endif
    for (; k < N; k++) tot += powf(F, (float)k);
    const float own = powf(F, (float)level), one = 1.0f / tot;
    return level == N - 1 ? own / tot : own * one;
}
#pragma float_control(pop)

GlowsWait::GlowsWait() : was(s_waiting) { s_waiting = new WaitingGlows; }
GlowsWait::~GlowsWait()
{
    delete s_waiting;
    s_waiting = (WaitingGlows*)was;
}
void SetGlowBox(CRect* got) { if (s_waiting) s_waiting->got = got; }
CRect* GlowBox() { return s_waiting ? s_waiting->got : NULL; }
void DropGlows()
{
    if (!s_waiting) return;
    s_waiting->glows.clear();
    s_waiting->held = 0;
#if VSFM_NATIVE_GPU
    s_waiting->glass.Drop();
#endif
}
#if VSFM_NATIVE_GPU
static bool GlassWaits(const GlassPiece& g, GlassBuffer& cover, COverlayGetter& Color, int sung, const COverlayLit* Lit)
{
    return s_waiting && s_waiting->glass.Take(g, cover, Color, sung, Lit);
}
#endif
void DrawGlass(const void* bits, const RECT* area)
{
#if VSFM_NATIVE_GPU
    if (s_waiting && s_waiting->glass.Touches((const DWORD*)bits, area)) s_waiting->glass.Draw();
#endif
}
#if defined(VMOD_NATIVE_REGION) || defined(VSFM_PLAIN_BATCH) || defined(__EMSCRIPTEN__)
static bool WaitingForGlow() { return s_waiting && !s_waiting->glows.empty(); }
#endif
void DrawGlows()
{
    DrawGlass();
    DrawGlowsAlone();
}
void DrawGlowsAlone()
{
    if (!s_waiting || s_waiting->glows.empty()) return;
#if defined(VMOD_PLAIN_BATCH) || defined(VSFM_PLAIN_BATCH)
    if(auto* batch = PlainBatch::Current()) batch->Finish();
#endif
    std::vector<BloomGlow> glows;
    glows.swap(s_waiting->glows);
    s_waiting->held = 0;
    for (size_t i = 0; i < glows.size(); i++)
    {
        RECT got;
        DrawGlow(glows[i], got);
        *glows[i].got |= CRect(got);
    }
}

void DrawBloom(RasterizerNfo* Info, COverlayGetter* Color, COverlayGetter* Alpha, bool Body, const RECT& lim, RECT& out)
{
    out.left = out.top = out.right = out.bottom = 0;
    const int w = Info->w, h = Info->h;
    if (w <= 0 || h <= 0 || !Info->fbits) return;
    const RECT box = { Info->fx, Info->fy, Info->fx + w, Info->fy + h };
    BloomGlow g(GlowShape(Info->mod_grad, lim, box));
    g.bits = (DWORD*)Info->fbits;
#ifdef VMOD_CSRI
    g.backup = Info->backup;
#endif
    g.pitch = Info->pitch;
    g.shares = Info->share;
    g.got = s_waiting ? s_waiting->got : NULL;
    g.HK = Info->hdrK < 0 ? 1.0f : Info->hdrK; // the HDR pass: on the finished glow
    const float K = Info->mod_grad.bloomK;
    if (!(K > 0)) return;
    const int BAND = 8;

    // the light: premultiplied colour of every covered pixel
    std::unique_ptr<BloomPiece> piece(new BloomPiece);
    BloomPiece& P = *piece;
    P.x = Info->fx; P.y = Info->fy; P.w = w; P.h = h; P.K = K;
    if (!P.light.need((size_t)w * h * 3)) return;
    const byte* base = Body ? Info->s : Info->src;
    const int gran = Info->Sung();
    std::vector<BloomBox> lit((h + BAND - 1) / BAND);
    vsfm::ParallelRows(h, Color->costly() ? w * 8 : w, [&](int r0, int r1)
    {
        BloomBox& bb = lit[r0 / BAND];
        for (int r = r0; r < r1; r++)
        {
            const byte* row = base + 2 * Info->overlayp * r;
            float* const o = &P.light[(size_t)r * w * 3];
            memset(o, 0, (size_t)w * 3 * sizeof(float));
            for (int c = 0; c < w; c++)
            {
                int a = Body ? row[c * 2] : (row[c * 2 + 1] > row[c * 2] ? row[c * 2 + 1] - row[c * 2] : 0);
                if (a && Alpha) a = (int)Of255(a * Alpha->getcolor1(c, h - 1 - r));
                if (!a) continue;
                const DWORD col = c < gran ? Color->getcolor1(c, h - 1 - r) : Color->getcolor2(c, h - 1 - r);
#ifdef VMOD_PORTABLE
                // Match the x64 renderer's reciprocal before ordered dithering.
                const float op = a * (float)(col >> 24) * (1.0f / (kCovered * 255.0f * 255.0f));
#else
                const float op = a * (float)(col >> 24) / (kCovered * 255.0f * 255.0f);
#endif
                if (op <= 0) continue;
                float* p = o + c * 3;
                p[0] = op * (col & 0xff); p[1] = op * ((col >> 8) & 0xff); p[2] = op * ((col >> 16) & 0xff);
                bb.add(c, r);
            }
        }
    }, BAND);
    for (size_t i = 0; i < lit.size(); i++) P.lit.add(lit[i]);
    if (P.lit.empty()) return;

    if (!s_waiting || !g.got || g.HK != 1)
    {
        g.pieces.push_back(std::move(piece));
        DrawGlow(g, out);
        return;
    }
    // to the glow it adds the least work to, if that is less than one of its own
    const size_t floats = (size_t)w * h * 3;
    if (s_waiting->held + floats > kMostGlowHeld) DrawGlows();
    s_waiting->held += floats;
    std::vector<BloomGlow>& glows = s_waiting->glows;
    const size_t to = GlowFor(glows, g);
    if (to == glows.size()) glows.push_back(std::move(g));
    else glows[to].box = BloomGlow::both(glows[to].box, box);
    glows[to].pieces.push_back(std::move(piece));
}

#ifdef __EMSCRIPTEN__
// Light that the browser's GPU has worked out (libass-vmod/web/light.mjs): a word for each pixel, 1 - exp(-light) of its
// blue, green and red in 10, 11 and 11 bits
namespace
{
    struct LightPasses
    {
        std::vector<vmod::LightPass> list;
        int n = 20;
        LightPasses& next(uint32_t shader, uint32_t x, uint32_t y)
        {
            list.push_back(vmod::LightPass{ shader, x, y, 0, {} });
            n = 0;
            return *this;
        }
        LightPasses& over(uint32_t shader, int w, int h) { return next(shader, (w + 7) / 8, (h + 7) / 8); }
        LightPasses& operator<<(int v) { list.back().values[n++] = (uint32_t)v; return *this; }
        LightPasses& operator<<(float v) { memcpy(&list.back().values[n++], &v, 4); return *this; }
        LightPasses& operator<<(const BloomBox& b) { return *this << b.x0 << b.y0 << b.x1 << b.y1; }
    };
    enum LightStep : uint32_t { LightHalf, LightBlur, LightSum, LightGlow, LightRays, LightBack, LightShine };

    inline void LightOf(uint32_t w, float g[3])
    {
        g[0] = (w & 1023) * (1 / 1023.0f);
        g[1] = (w >> 10 & 2047) * (1 / 2047.0f);
        g[2] = (w >> 21) * (1 / 2047.0f);
    }
    template<int S> inline __m128i LightOver(__m128i px, __m128 g, __m128 d)
    {
        const __m128i v = _mm_and_si128(_mm_srli_epi32(px, S), _mm_set1_epi32(255));
        const __m128 rest = _mm_cvtepi32_ps(_mm_sub_epi32(_mm_set1_epi32(255), v));
        return _mm_slli_epi32(_mm_add_epi32(v, _mm_cvttps_epi32(_mm_add_ps(_mm_mul_ps(g, rest), d))), S);
    }
    // a[x0 .. x1) screened onto dst[x0 .. x1), which begins at column X0 of the picture; bay: the dither of its row
    void LayLight(DWORD* dst, const uint32_t* a, int x0, int x1, int X0, const float* bay, int& lo, int& hi)
    {
        int x = x0;
        const int ph = X0 + x0;
        const __m128 d = _mm_setr_ps(bay[ph & 3], bay[(ph + 1) & 3], bay[(ph + 2) & 3], bay[(ph + 3) & 3]);
        for (; x + 4 <= x1; x += 4)
        {
            const __m128i w = _mm_loadu_si128((const __m128i*)(a + x));
            const int am = ~_mm_movemask_ps(_mm_castsi128_ps(_mm_cmpeq_epi32(w, _mm_setzero_si128()))) & 15;
            if (!am) continue;
            const __m128i px = _mm_loadu_si128((const __m128i*)(dst + x));
            const __m128 g0 = _mm_mul_ps(_mm_cvtepi32_ps(_mm_and_si128(w, _mm_set1_epi32(1023))), _mm_set1_ps(1 / 1023.0f));
            const __m128 g1 = _mm_mul_ps(_mm_cvtepi32_ps(_mm_and_si128(_mm_srli_epi32(w, 10), _mm_set1_epi32(2047))), _mm_set1_ps(1 / 2047.0f));
            const __m128 g2 = _mm_mul_ps(_mm_cvtepi32_ps(_mm_srli_epi32(w, 21)), _mm_set1_ps(1 / 2047.0f));
            __m128i o = _mm_and_si128(px, _mm_set1_epi32((int)0xff000000));
            o = _mm_or_si128(o, LightOver<0>(px, g0, d));
            o = _mm_or_si128(o, LightOver<8>(px, g1, d));
            o = _mm_or_si128(o, LightOver<16>(px, g2, d));
            _mm_storeu_si128((__m128i*)(dst + x), o);
            if (x < lo) lo = x;
            if (x + 4 > hi) hi = x + 4;
        }
        for (; x < x1; x++)
        {
            if (!a[x]) continue;
            float g[3];
            LightOf(a[x], g);
            DWORD o = dst[x] & 0xff000000;
            for (int c = 0; c < 3; c++)
            {
                const int v = dst[x] >> (8 * c) & 0xff;
                o |= (DWORD)(v + (int)(g[c] * (255 - v) + bay[(X0 + x) & 3])) << (8 * c);
            }
            dst[x] = o;
            if (x < lo) lo = x;
            if (x + 1 > hi) hi = x + 1;
        }
    }

    // What was made last, with what it was made from: a word that stands still has the same glow in the next frame
    struct LightKept
    {
        std::vector<float> in;
        std::vector<uint32_t> out;
        double key[20] = {};
        bool valid = false;
        // rows of n floats, pitch floats apart
        bool same(const double (&k)[20], const float* from, size_t pitch, size_t n, int rows) const
        {
            if (!valid || memcmp(k, key, sizeof(key))) return false;
            for (int y = 0; y < rows; y++) if (memcmp(&in[y * n], from + y * pitch, n * sizeof(float))) return false;
            return true;
        }
        void take(const double (&k)[20], const float* from, size_t pitch, size_t n, int rows)
        {
            valid = false;
            memcpy(key, k, sizeof(key));
            in.resize(n * rows);
            for (int y = 0; y < rows; y++) memcpy(&in[y * n], from + y * pitch, n * sizeof(float));
        }
        void done(bool ok)
        {
            valid = ok;
            if (in.size() > (1u << 21)) { std::vector<float>().swap(in); valid = false; }
        }
    };
    thread_local LightKept s_glowKept, s_raysKept;

    // The light of a glow as DrawGlow makes it. light: w x h pixels, not 0 in the box lit. seen: which part of these the result is
    const uint32_t* WebGlow(const BloomGlow& g, const float* light, int w0, int h0, const BloomBox& lit, float least, RECT& seen)
    {
        const int N = g.N, kr = g.kernel(), lw = lit.x1 - lit.x0, lh = lit.y1 - lit.y0;
        int w[8], h[8];
        BloomBox has[8], from[8];
        w[0] = w0; h[0] = h0;
        for (int k = 0; k < N; k++)
        {
            BloomBox b = lit;
            if (k)
            {
                w[k] = (w[k - 1] + 1) / 2; h[k] = (h[k - 1] + 1) / 2;
                const BloomBox& p = has[k - 1];
                b.x0 = p.x0 / 2; b.y0 = p.y0 / 2; b.x1 = min(w[k], (p.x1 + 1) / 2); b.y1 = min(h[k], (p.y1 + 1) / 2);
            }
            from[k] = b;
            has[k].x0 = max(0, b.x0 - kr); has[k].y0 = max(0, b.y0 - kr);
            has[k].x1 = min(w[k], b.x1 + kr); has[k].y1 = min(h[k], b.y1 + kr);
        }
        BloomBox sums[8];
        sums[N - 1] = has[N - 1];
        for (int k = N - 2; k >= 0; k--)
        {
            const BloomBox& c = sums[k + 1];
            sums[k].x0 = max(0, min(2 * c.x0 - 2, has[k].x0)); sums[k].y0 = max(0, min(2 * c.y0 - 2, has[k].y0));
            sums[k].x1 = min(w[k], max(2 * c.x1 + 2, has[k].x1)); sums[k].y1 = min(h[k], max(2 * c.y1 + 2, has[k].y1));
        }
        const BloomBox& all = sums[0];
        seen.left = all.x0; seen.top = all.y0; seen.right = all.x1; seen.bottom = all.y1;
        const int sw = all.x1 - all.x0, sh = all.y1 - all.y0;
        const float K = g.pieces[0]->K;
        const double key[20] = { (double)w0, (double)h0, (double)lit.x0, (double)lit.y0, (double)lit.x1, (double)lit.y1, (double)N, g.R, g.F, K, least };
        const float* const first = light + ((size_t)lit.y0 * w0 + lit.x0) * 3;
        LightKept& kept = s_glowKept;
        if (kept.same(key, first, (size_t)w0 * 3, (size_t)lw * 3, lh)) return kept.out.data();
        double products = 0;
        for (int k = 0; k < N; k++)
            products += 3.0 * (2 * kr + 1) * ((double)(has[k].x1 - has[k].x0) * (from[k].y1 - from[k].y0) + (double)(has[k].x1 - has[k].x0) * (has[k].y1 - has[k].y0));
        if (!vmod::webLightAvailable(products / 3000 + 0.012 * sw * sh)) return NULL;

        // where things are in the device's storage: the light, the weights, the levels, one half of a blur, and what comes back
        const std::vector<float> kw = g.weights();
        double words = 3.0 * lw * lh + kw.size() + 3.0 * w0 * h0 + (double)sw * sh;
        for (int k = 0; k < N; k++) words += 3.0 * w[k] * h[k];
        if (words > (1 << 28)) return NULL;
        const int weights = 3 * lw * lh;
        int at[8], end = weights + (int)kw.size();
        for (int k = 0; k < N; k++) { at[k] = end; end += 3 * w[k] * h[k]; }
        const int between = end, out = between + 3 * w0 * h0;
        LightPasses p;
        for (int k = 0; k < N; k++)
        {
            const BloomBox& b = from[k];
            BloomBox along = b;
            along.x0 = has[k].x0; along.x1 = has[k].x1;
            if (k) p.over(LightHalf, b.x1 - b.x0, b.y1 - b.y0) << at[k - 1] << w[k - 1] << h[k - 1] << has[k - 1] << at[k] << w[k] << b;
            p.over(LightBlur, along.x1 - along.x0, along.y1 - along.y0) << (k ? at[k] : -3 * (lit.y0 * lw + lit.x0)) << (k ? w[k] : lw) << b
                << between << w[k] << along << kr << weights << 0;
            p.over(LightBlur, has[k].x1 - has[k].x0, has[k].y1 - has[k].y0) << between << w[k] << along << at[k] << w[k] << has[k] << kr << weights << 1;
        }
        for (int k = N - 2; k >= 0; k--)
            p.over(LightSum, sums[k].x1 - sums[k].x0, sums[k].y1 - sums[k].y0) << at[k + 1] << w[k + 1] << h[k + 1] << sums[k + 1] << at[k] << w[k]
                << has[k] << sums[k] << (k == N - 2 ? g.share(N - 1) : 1.0f) << g.share(k);
        const float one = N == 1 ? g.share(0) : 1.0f;
        p.over(LightGlow, sw, sh) << at[0] << w0 << all << out << K * one << least / one;

        kept.take(key, first, (size_t)w0 * 3, (size_t)lw * 3, lh);
        kept.out.resize((size_t)sw * sh);
        const vmod::LightJob job = { { kept.in.data(), kw.data() }, { (uint32_t)weights, (uint32_t)kw.size() }, { 0, (uint32_t)weights },
                                     (uint32_t)(out + sw * sh), p.list.data(), (uint32_t)p.list.size(), (uint32_t)out, (uint32_t)(sw * sh), kept.out.data() };
        const bool ok = vmod::runWebLight(job);
        kept.done(ok);
        return ok ? kept.out.data() : NULL;
    }
}
#endif

static void DrawGlow(const BloomGlow& g, RECT& out)
{
    out.left = out.top = out.right = out.bottom = 0;
    const float R = g.R, F = g.F, HK = g.HK, K = g.pieces[0]->K;
    const int N = g.N, kr = g.kernel(), BAND = 8;
    const RECT at = g.region(g.box, g.pieces.size() > 1);
    const int X0 = at.left, X1 = at.right, Y0 = at.top, Y1 = at.bottom, bw = X1 - X0, bh = Y1 - Y0;
    if (bw <= 0 || bh <= 0) return;
    DrawGlass(g.bits, &at);
    const float* const tone = bloomToneTable(); // made now, before the threads share it

    BloomScratch& S = s_bloom;
    struct Trim { BloomScratch& s; ~Trim() { s.trim(); } } trimAtEnd = { S };

    // the light of all pieces, those of another strength brought to that of the first. Of each level's buffer only what
    // is read is ever made zero: here the box around the light; the blur, the halving and the sums write all of what they
    // read after it, and take what lies outside a level's box as zero
    BloomBuf& L0 = S.lv[0];
    if (!L0.need((size_t)bw * bh * 3)) return;
    BloomBox litBox;
    for (size_t i = 0; i < g.pieces.size(); i++)
    {
        const BloomPiece& P = *g.pieces[i];
        const int x0 = max(P.x + P.lit.x0, X0), y0 = max(P.y + P.lit.y0, Y0), x1 = min(P.x + P.lit.x1, X1), y1 = min(P.y + P.lit.y1, Y1);
        if (x0 >= x1 || y0 >= y1) continue;
        litBox.add(x0 - X0, y0 - Y0);
        litBox.add(x1 - 1 - X0, y1 - 1 - Y0);
    }
    if (litBox.empty()) return;
    vsfm::ParallelRows(litBox.y1 - litBox.y0, litBox.x1 - litBox.x0, [&](int r0, int r1)
    {
        for (int y = litBox.y0 + r0; y < litBox.y0 + r1; y++)
        {
            float* const row = &L0[(size_t)y * bw * 3];
            memset(row + litBox.x0 * 3, 0, (size_t)(litBox.x1 - litBox.x0) * 3 * sizeof(float));
            for (size_t i = 0; i < g.pieces.size(); i++)
            {
                const BloomPiece& P = *g.pieces[i];
                const int r = y + Y0 - P.y, a = max(P.lit.x0, X0 - P.x), b = min(P.lit.x1, X1 - P.x);
                if (r < P.lit.y0 || r >= P.lit.y1 || a >= b) continue;
                const float* const s = &P.light[((size_t)r * P.w + a) * 3];
                float* const d = row + (P.x + a - X0) * 3;
                const int n = (b - a) * 3;
                if (P.K == K) for (int q = 0; q < n; q++) d[q] += s[q];
                else for (int q = 0; q < n; q++) d[q] += s[q] * (P.K / K);
            }
        }
    });

    // The first pixel in a is column xa, even for a scratch row
    // whose allocation starts there instead of column zero.
    const bool avx2 = vsfm::HasAVX2();
    const float least = GlowLeast(K, HK);
    auto screenRow = [&](int y, const float* a, int xa, int xb, BloomBox& bb)
    {
#ifdef VMOD_CSRI
        if (g.backup && xb > xa) g.backup->SaveRow(Y0+y,X0+xa,X0+xb);
#endif
        DWORD* dst = (DWORD*)((char*)g.bits + (ptrdiff_t)(Y0 + y) * g.pitch) + X0;
        std::vector<DWORD> was;
        if (g.shares && xb > xa) was.assign(dst + xa, dst + xb);
        int x = xa;
        if (avx2)
        {
            int lo = INT_MAX, hi = INT_MIN;
            x = BloomScreenRow_AVX2(dst, a, xa, xb, X0, K, HK, tone, s_bayer4[(Y0 + y) & 3], lo, hi);
            if (lo < hi) { bb.add(lo, y); bb.add(hi - 1, y); }
        }
        for (; x < xb; x++)
        {
            const float* p = a + (x - xa) * 3;
            if (p[0] + p[1] + p[2] < least) continue;
            DWORD o = dst[x] & 0xff000000;
            for (int ch = 0; ch < 3; ch++)
            {
                const float v = HK * bloomTone(tone, K * p[ch]);
                const int dv = (dst[x] >> (8 * ch)) & 0xff;
                // ordered dither, not rounding: the HDR pass multiplies the glow, and its steps with it
                const int nv = dv + (int)(v * (255 - dv) + s_bayer4[(Y0 + y) & 3][(X0 + x) & 3]);
                o |= (DWORD)(nv > 255 ? 255 : nv) << (8 * ch);
            }
            dst[x] = o;
            bb.add(x, y);
        }
        if (!was.empty()) shareRow(was.data(), dst + xa, xb - xa);
    };
    std::vector<BloomBox> hit;
    auto screenImage = [&](const BloomBuf& image, const RECT& ab)
    {
        hit.resize((ab.bottom - ab.top + BAND - 1) / BAND + 1);
        vsfm::ParallelRows(ab.bottom - ab.top, ab.right - ab.left, [&](int r0, int r1)
        {
            for (int y = ab.top + r0; y < ab.top + r1; y++)
                screenRow(y, &image[((size_t)y * bw + ab.left) * 3], ab.left, ab.right, hit[r0 / BAND]);
        }, BAND);
    };
    auto bounds = [&]()
    {
        BloomBox hitBox;
        for (size_t i = 0; i < hit.size(); i++) hitBox.add(hit[i]);
        if (!hitBox.empty())
        {
            out.left = X0 + hitBox.x0; out.top = Y0 + hitBox.y0; out.right = X0 + hitBox.x1; out.bottom = Y0 + hitBox.y1;
        }
    };
#ifdef __EMSCRIPTEN__
    if (HK == 1)
    {
        RECT seen;
        if (const uint32_t* const light = WebGlow(g, L0.p, bw, bh, litBox, least, seen))
        {
            const int sw = seen.right - seen.left;
            hit.assign((seen.bottom - seen.top + BAND - 1) / BAND + 1, BloomBox());
            vsfm::ParallelRows(seen.bottom - seen.top, sw, [&](int r0, int r1)
            {
                std::vector<DWORD> was;
                for (int r = r0; r < r1; r++)
                {
                    const int y = seen.top + r;
                    DWORD* const dst = (DWORD*)((char*)g.bits + (ptrdiff_t)(Y0 + y) * g.pitch) + X0 + seen.left;
                    if (g.shares) was.assign(dst, dst + sw);
                    int lo = INT_MAX, hi = INT_MIN;
                    LayLight(dst, light + (size_t)r * sw, 0, sw, X0 + seen.left, s_bayer4[(Y0 + y) & 3], lo, hi);
                    if (lo < hi) { hit[r0 / BAND].add(seen.left + lo, y); hit[r0 / BAND].add(seen.left + hi - 1, y); }
                    if (g.shares) shareRow(was.data(), dst, sw);
                }
            }, BAND);
            bounds();
            return;
        }
    }
#endif
    if(S.field.match(L0.p,bw,bh,litBox,N,R,F))
    {
        screenImage(N==1 ? S.acc : S.tmp,S.field.result);
        bounds();
        return;
    }
    const bool save = S.field.begin(L0.p,bw,bh,litBox,N,R,F);

    const std::vector<float> kw = g.weights();

    // pyramid: each level halves the one above it (2x2 average), then gets its own blur.
    // box[k] is where level k is not zero.
    BloomBuf* const lv = S.lv;
    std::vector<int> LW(N), LH(N);
    std::vector<RECT> box(N);
    LW[0] = bw; LH[0] = bh;
    BloomBuf& tmp = S.tmp;
    if (!tmp.need((size_t)bw * bh * 3)) return;
    int ex0 = litBox.x0, ey0 = litBox.y0, ex1 = litBox.x1, ey1 = litBox.y1;
    for (int k = 0; k < N; k++)
    {
        if (k > 0)
        {
            const int pw = LW[k - 1], ph = LH[k - 1];
            const int W = LW[k] = (pw + 1) / 2, H = LH[k] = (ph + 1) / 2;
            if (!lv[k].need((size_t)W * H * 3)) return;
            const BloomBuf& P = lv[k - 1];
            const int px0 = ex0, py0 = ey0, px1 = ex1, py1 = ey1; // where the level above is not zero
            ex0 = ex0 / 2; ey0 = ey0 / 2; ex1 = min(W, (ex1 + 1) / 2); ey1 = min(H, (ey1 + 1) / 2);
            const int hx0 = ex0, hx1 = ex1, hy0 = ey0;
            BloomBuf& L = lv[k];
            vsfm::ParallelRows(ey1 - ey0, ex1 - ex0, [&](int r0, int r1)
            {
                static const float zero[3] = {0, 0, 0};
                for (int y = hy0 + r0; y < hy0 + r1; y++)
                {
                    const int ya = 2 * y, yb = min(ph - 1, ya + 1);
                    const bool ina = ya >= py0 && ya < py1, inb = yb >= py0 && yb < py1;
                    for (int x = hx0; x < hx1; x++)
                    {
                        const int xa = 2 * x, xb = min(pw - 1, xa + 1);
                        const bool xia = xa >= px0 && xa < px1, xib = xb >= px0 && xb < px1;
                        const float* aa = ina && xia ? &P[((size_t)ya * pw + xa) * 3] : zero;
                        const float* ab2 = ina && xib ? &P[((size_t)ya * pw + xb) * 3] : zero;
                        const float* ba = inb && xia ? &P[((size_t)yb * pw + xa) * 3] : zero;
                        const float* bb2 = inb && xib ? &P[((size_t)yb * pw + xb) * 3] : zero;
                        float* o = &L[((size_t)y * W + x) * 3];
#ifdef __EMSCRIPTEN__
                        for (int ch = 0; ch < 3; ch++) o[ch] = 0.25f * ((aa[ch] + ab2[ch]) + (ba[ch] + bb2[ch]));
#else
                        for (int ch = 0; ch < 3; ch++) o[ch] = 0.25f * (aa[ch] + ab2[ch] + ba[ch] + bb2[ch]);
#endif
                    }
                }
            });
        }
        bloomBlur(lv[k].p, tmp.p, LW[k], LH[k], kw, kr, ex0, ey0, ex1, ey1);
        box[k].left = ex0; box[k].top = ey0; box[k].right = ex1; box[k].bottom = ey1;
    }

    // sum the levels from the coarsest up, each upsampled bilinearly; only where a level or what is
    // upsampled into it can be non-zero
    BloomBuf& acc = S.acc;
    RECT ab = box[N - 1];
    {
        const int W = LW[N - 1];
        if (!acc.need((size_t)W * LH[N - 1] * 3)) return;
        const float wN = g.share(N - 1);
        for (int y = ab.top; y < ab.bottom; y++)
        {
            const float* a = &lv[N - 1][((size_t)y * W + ab.left) * 3];
            float* o = &acc[((size_t)y * W + ab.left) * 3];
            for (int i = 0, n = (ab.right - ab.left) * 3; i < n; i++) o[i] = a[i] * wN;
        }
    }
    bool screened = false;

    for (int k = N - 2; k >= 0; k--)
    {
        const int W = LW[k], H = LH[k], cw = LW[k + 1], chh = LH[k + 1];
        const float wk = g.share(k);
        RECT ub;
        ub.left = max(0L, min(2 * ab.left - 2, box[k].left));
        ub.top = max(0L, min(2 * ab.top - 2, box[k].top));
        ub.right = min((LONG)W, max(2 * ab.right + 2, box[k].right));
        ub.bottom = min((LONG)H, max(2 * ab.bottom + 2, box[k].bottom));
        BloomBuf& up = S.up;
        if (k > 0 && !up.need((size_t)W * H * 3)) return;
        // bilinear: each coarse row is first stretched across once (hr), then pairs of those rows are mixed
        // for every fine row; the same sums as mixing four samples per pixel
        const int x0 = ub.left, nx = ub.right - ub.left;
        std::vector<int> ixs(nx), jxs(nx);
        std::vector<float> fxs(nx);
        for (int x = x0; x < ub.right; x++)
        {
            float sx = (x + 0.5f) * 0.5f - 0.5f;
            if (sx < 0) sx = 0; else if (sx > cw - 1) sx = (float)(cw - 1);
            const int ix = (int)sx;
            ixs[x - x0] = ix; jxs[x - x0] = min(cw - 1, ix + 1); fxs[x - x0] = sx - ix;
        }
        auto rowOf = [&](int y, int& iy, int& jy, float& fy)
        {
            float sy = (y + 0.5f) * 0.5f - 0.5f;
            if (sy < 0) sy = 0; else if (sy > chh - 1) sy = (float)(chh - 1);
            iy = (int)sy; jy = min(chh - 1, iy + 1); fy = sy - iy;
        };
        const RECT cb = ab; // where acc is not zero
        // eight fine pixels at a time from even columns x = 2m where coarse m - 1 .. m + 4 lie in cb (so inside the
        // level and away from its clamped ends), while x + 8 <= xvEnd
        int xv0 = max(x0, 2 * ((int)cb.left + 1));
        if (xv0 & 1) xv0++;
        const int xvEnd = avx2 ? min(x0 + nx, 2 * (int)cb.right - 2) : 0;
        // coarse row j stretched across into o
        auto stretch = [&](int j, float* o)
        {
            static const float zero[3] = {0, 0, 0};
            if (j < cb.top || j >= cb.bottom)
            {
                for (int i = 0; i < nx * 3; i++) o[i] = 0;
                return;
            }
            const float* src = &acc[(size_t)j * cw * 3];
            auto one = [&](int i)
            {
                const float fx = fxs[i];
                const float* a = ixs[i] >= cb.left && ixs[i] < cb.right ? src + ixs[i] * 3 : zero;
                const float* bb = jxs[i] >= cb.left && jxs[i] < cb.right ? src + jxs[i] * 3 : zero;
                for (int ch = 0; ch < 3; ch++)
                    o[i * 3 + ch] = a[ch] * (1 - fx) + bb[ch] * fx;
            };
            int i = 0;
            if (xv0 + 8 <= xvEnd)
            {
                for (; i < xv0 - x0; i++) one(i);
                i = BloomStretch8_AVX2(src, o, x0, i, xvEnd);
            }
            for (; i < nx; i++) one(i);
        };
        // Screen the finest rows immediately, retaining only bounded fields.
        const bool last = k == 0;
        if (last)
        {
            hit.resize((ub.bottom - ub.top + BAND - 1) / BAND + 1);
            screened = true;
        }
        vsfm::ParallelRows(ub.bottom - ub.top, nx, [&](int r0, int r1)
        {
            // the fine rows go down in order and each needs coarse rows iy and iy + 1 (or iy alone): two kept, by
            // parity, each stretched once in the band
            std::vector<float>& rows = s_bloomRows;
            const size_t rn = (size_t)nx * 3;
            if (rows.size() < rn * 3) rows.resize(rn * 3);
            float* const slot[2] = {rows.data(), rows.data() + rn};
            int have[2] = {INT_MIN, INT_MIN};
            auto coarse = [&](int j) -> const float*
            {
                const int q = j & 1;
                if (have[q] != j)
                {
                    stretch(j, slot[q]);
                    have[q] = j;
                }
                return slot[q];
            };
            for (int y = ub.top + r0; y < ub.top + r1; y++)
            {
                int iy, jy; float fy;
                rowOf(y, iy, jy, fy);
                const float* t = coarse(iy);
                const float* b2 = coarse(jy);
                const float* s0 = &lv[k][((size_t)y * W + x0) * 3];
                float* o = !last ? &up[((size_t)y * W + x0) * 3] :
                           save ? &tmp[((size_t)y * W + x0) * 3] : rows.data() + 2 * rn;
                const float gy = 1 - fy;
                // level k is not zero only inside box[k]
                const RECT& lb = box[k];
                int i0 = 0, i1 = 0;
                if (y >= lb.top && y < lb.bottom)
                {
                    i0 = (max((int)lb.left, x0) - x0) * 3;
                    i1 = max(i0, (min((int)lb.right, x0 + nx) - x0) * 3);
                }
                if (avx2)
                    BloomMixRow_AVX2(o, t, b2, s0, i0, i1, nx * 3, gy, fy, wk);
                else
                {
                    for (int i = 0; i < i0; i++) o[i] = t[i] * gy + b2[i] * fy;
                    for (int i = i0; i < i1; i++) o[i] = t[i] * gy + b2[i] * fy + s0[i] * wk;
                    for (int i = i1, n = nx * 3; i < n; i++) o[i] = t[i] * gy + b2[i] * fy;
                }
                if (last) screenRow(y, o, x0, x0 + nx, hit[r0 / BAND]);
            }
        }, last ? BAND : 8);
        if (!last) acc.swap(up);
        ab = ub;
    }

    if (!screened) screenImage(acc, ab);
    bounds();
    if (save)
    {
        S.field.result = ab;
        S.field.valid = true;
    }
}

// \rays: light rays from the rim of the line's glyphs, as After Effects' Shine or CC Light Rays. From each source (a
// light behind a lit \3d card, where it is seen on the frame, in its colour times how much of it reaches the rim from
// behind; else the point \rays gives, or the line's middle, in the line's colour) the rim's light is drawn outward:
// every pixel at distance r from the source takes the light on its way back towards the source, from r / Z to r
// (Z = 1 + length), each bit of it by (u / r)^K du / u, K = 1 + 4 / ln Z, so that the rays fade to 2% at their ends,
// times r (rays from a thin rim are as bright as from a thick one: divided by the rim's width). It is worked out on a
// polar grid about the source: along each ray, with the light taken as linear between the grid's points, the sum
// from r / Z to r is one running sum exact for any length, and the rays are independent of each other. The glyphs
// hide the rays behind them; 1 - exp(-strength x light) is screened onto the video, times HK (the HDR pass), with
// ordered dither. They are drawn already, but the rays are worked out on the frame from before (Under): a pixel that they
// cover in part gets the uncovered part of the light that this pixel would have got without them. (Screened onto the
// letters, it would lose light twice, once for their coverage and once for their brightness: a dark line round them.)
// Letters that a lens or a move smears (Card) are taken as they are without it: the rays that are seen beside them go
// through the lens and the moves as one picture (RaysLight), and that is what is laid onto the frame (LayRays). So a line's
// rays look as they do on the line at rest, smeared; compositors work in this order too, effects first and then the move.
namespace
{
    struct RaysScratch
    {
        std::vector<float> cov, rim, t1, A, B, G, co;
        double projection[9];
        bool retained = false;
        std::vector<int> ci;
    };
    thread_local RaysScratch s_rays;

    // Eight adjacent centres share a horizontal or vertical erosion.
    // Coverage is finite and in [0,1]. A zero lane can never become lit
    // again, so empty spans terminate without scanning a large radius.
    static int RaysMin_AVX2(const float* src, const float* face, float* dst,
                            int n, int stride, int radius)
    {
        int x = 0;
        for(; x+8<=n; x+=8)
        {
            __m256 m = _mm256_loadu_ps(src+x);
            for(int k=1; k<=radius && !_mm256_testz_si256(_mm256_castps_si256(m),_mm256_castps_si256(m)); ++k)
            {
                const ptrdiff_t d = (ptrdiff_t)k*stride;
                m = _mm256_min_ps(m,_mm256_loadu_ps(src+x-d));
                m = _mm256_min_ps(m,_mm256_loadu_ps(src+x+d));
            }
            if(face) m = _mm256_max_ps(_mm256_setzero_ps(),_mm256_sub_ps(_mm256_loadu_ps(face+x),m));
            _mm256_storeu_ps(dst+x,m);
        }
        _mm256_zeroupper();
        return x;
    }

    static void RaysMin(const float* src, const float* face, float* dst, int n,
                        int stride, int radius, bool avx2)
    {
        int x = avx2 ? RaysMin_AVX2(src,face,dst,n,stride,radius) : 0;
        for(; x<n; ++x)
        {
            float m = src[x];
            for(int k=1; k<=radius && m>0; ++k)
            {
                const ptrdiff_t d = (ptrdiff_t)k*stride;
                m = min(m,src[x-d]);
                m = min(m,src[x+d]);
            }
            dst[x] = face ? max(0.f,face[x]-m) : m;
        }
    }

    // The rim of the coverage cov, w x h, none of which is outside the box: what a square of R pixels to each side takes off
    // it (rows, then columns). It is put into rim, in the box. False: the square is wider than the box, and all of it is rim
    static bool RaysRim(const float* cov, int w, int h, int bx0, int by0, int bx1, int by1, int R,
                        std::vector<float>& t1, std::vector<float>& rim)
    {
        if (R < 1 || R > (bx1-bx0-1)/2 || R > (by1-by0-1)/2) return false;
        t1.resize((size_t)w * h);
        rim.resize((size_t)w * h);
        const int left = bx0+R, right = bx1-R;
        const int work = (right-left)*min(R+1,16);
        const bool avx2 = vsfm::HasAVX2();
        vsfm::ParallelRows(by1-by0, work, [&](int r0, int r1)
        {
            for(int r=by0+r0; r<by0+r1; ++r)
            {
                const size_t i = (size_t)r*w+left;
                RaysMin(cov+i,nullptr,t1.data()+i,right-left,1,R,avx2);
            }
        });
        vsfm::ParallelRows(by1-by0, work, [&](int r0, int r1)
        {
            for(int r=by0+r0; r<by0+r1; ++r)
            {
                const size_t i = (size_t)r*w;
                const float* src = cov+i;
                float* dst = rim.data()+i;
                if(r<by0+R || r>=by1-R)
                {
                    memcpy(dst+bx0,src+bx0,(bx1-bx0)*sizeof(float));
                    continue;
                }
                memcpy(dst+bx0,src+bx0,R*sizeof(float));
                memcpy(dst+right,src+right,R*sizeof(float));
                RaysMin(t1.data()+i+left,src+left,dst+left,right-left,w,R,avx2);
            }
        });
        return true;
    }

    // the integral of (u / rho)^(K-1) A(u) du / rho over [ua, ub], with A linear on the grid's segment that starts at
    // ri: A(u) = a(i) + (a(i+1) - a(i)) (u - ri). Adds the weights of a(i) and a(i+1) to wi, wi1.
    inline void RaysPiece(double ua, double ub, double ri, double rho, double K, double& wi, double& wi1)
    {
        if (!(ub > ua)) return;
        const double va = ua / rho, vb = ub / rho;
        const double pa = pow(va, K), pb = pow(vb, K);
        const double J0 = (pb - pa) / K, J1 = (pb * vb - pa * va) / (K + 1);
        const double up = rho * J1 - ri * J0; // the weight of the slope
        wi += J0 - up;
        wi1 += up;
    }

    // The rays' fields hold four floats to a cell or step: blue, green, red and a fourth kept at 0, so that the three
    // colours are summed together in one SSE register.

    // atan2(y, x) four at a time: Cephes' atan (a rational function) of min(|x|, |y|) / max(|x|, |y|), the angle then
    // taken from the larger side and put in its quadrant; within 2 units in the last place of the CRT's atan2, and 0
    // at (0, 0) as it is
    const double kAtP[5] = {-8.750608600031904122785E-1, -1.615753718733365076637E1, -7.500855792314704667340E1,
                            -1.228866684490136173410E2, -6.485021904942025371773E1};
    const double kAtQ[5] = {2.485846490142306297962E1, 1.650270098316988542046E2, 4.328810604912902668951E2,
                            4.853903996359136964868E2, 1.945506571482613964425E2};
    const double kAtMore = 6.123233995736765886130E-17; // pi / 4 less its double

    inline __m256d RaysAtan2_AVX2(__m256d y, __m256d x)
    {
        const __m256d sgn = _mm256_set1_pd(-0.0), zero = _mm256_setzero_pd();
        const __m256d ax = _mm256_andnot_pd(sgn, x), ay = _mm256_andnot_pd(sgn, y);
        const __m256d mx = _mm256_max_pd(ax, ay), mn = _mm256_min_pd(ax, ay);
        // past 0.66, atan(t) = pi / 4 + atan((t - 1) / (t + 1))
        const __m256d big = _mm256_cmp_pd(mn, _mm256_mul_pd(_mm256_set1_pd(0.66), mx), _CMP_GT_OQ);
        __m256d t = _mm256_div_pd(_mm256_blendv_pd(mn, _mm256_sub_pd(mn, mx), big), _mm256_blendv_pd(mx, _mm256_add_pd(mn, mx), big));
        t = _mm256_andnot_pd(_mm256_cmp_pd(mx, zero, _CMP_EQ_OQ), t);
        const __m256d z = _mm256_mul_pd(t, t);
        __m256d pp = _mm256_set1_pd(kAtP[0]);
        for (int i = 1; i < 5; i++) pp = _mm256_add_pd(_mm256_mul_pd(pp, z), _mm256_set1_pd(kAtP[i]));
        __m256d qq = _mm256_add_pd(z, _mm256_set1_pd(kAtQ[0]));
        for (int i = 1; i < 5; i++) qq = _mm256_add_pd(_mm256_mul_pd(qq, z), _mm256_set1_pd(kAtQ[i]));
        __m256d r = _mm256_div_pd(_mm256_mul_pd(z, pp), qq);
        r = _mm256_add_pd(_mm256_mul_pd(t, r), t);
        r = _mm256_blendv_pd(r, _mm256_add_pd(_mm256_set1_pd(7.85398163397448309616E-1), _mm256_add_pd(r, _mm256_set1_pd(0.5 * kAtMore))), big);
        r = _mm256_blendv_pd(r, _mm256_add_pd(_mm256_sub_pd(_mm256_set1_pd(1.57079632679489661923), r), _mm256_set1_pd(kAtMore)),
                             _mm256_cmp_pd(ay, ax, _CMP_GT_OQ));
        r = _mm256_blendv_pd(r, _mm256_add_pd(_mm256_sub_pd(_mm256_set1_pd(3.14159265358979323846), r), _mm256_set1_pd(2 * kAtMore)),
                             _mm256_cmp_pd(x, zero, _CMP_LT_OQ));
        return _mm256_xor_pd(r, _mm256_and_pd(_mm256_cmp_pd(y, zero, _CMP_LT_OQ), sgn));
    }

    // the polar grid of one source, in cells: the source at (U, V), steps from R0, nr steps and nt rays from th0 dth
    // apart (all round if inside)
    struct RaysGrid
    {
        double U, R0, th0, dth;
        int nr, nt;
        bool inside;
    };

    // where the cells of a row dy below the source read the grid: i0 / i1 the offsets in G of the rays j and j + 1 at
    // the step k (i0 = -1: off the grid), fj / fk how far between them; room for cw rounded up to 4
    void RaysRowMap(const RaysGrid& g, int cw, double dy, int* i0, int* i1, float* fj, float* fk)
    {
        const double kPi = 3.14159265358979323846;
        for (int xx = 0; xx < cw; xx++)
        {
            i0[xx] = -1;
            const double dx = xx + 0.5 - g.U;
            const double r = sqrt(dx * dx + dy * dy);
            const double tk = r - g.R0;
            if (tk < 0 || tk > g.nr - 1) continue;
            double d = atan2(dy, dx) - g.th0;
            int j, jn;
            float f;
            if (g.inside)
            {
                if (d < 0) d += 2 * kPi;
                double tj = d / g.dth;
                if (tj >= g.nt) tj -= g.nt;
                j = (int)tj;
                if (j >= g.nt) j = g.nt - 1;
                f = (float)(tj - j);
                jn = j + 1 < g.nt ? j + 1 : 0;
            }
            else
            {
                while (d >= kPi) d -= 2 * kPi;
                while (d < -kPi) d += 2 * kPi;
                const double tj = d / g.dth;
                if (tj < 0 || tj > g.nt - 1) continue;
                j = (int)tj;
                if (j > g.nt - 2) j = g.nt - 2;
                f = (float)(tj - j);
                jn = j + 1;
            }
            int k = (int)tk;
            if (k > g.nr - 2) k = g.nr - 2;
            i0[xx] = (j * g.nr + k) * 4;
            i1[xx] = (jn * g.nr + k) * 4;
            fj[xx] = f;
            fk[xx] = (float)(tk - k);
        }
    }

    void RaysRowMap_AVX2(const RaysGrid& g, int cw, double dy, int* i0, int* i1, float* fj, float* fk)
    {
        const double kPi = 3.14159265358979323846;
        const __m256d vU = _mm256_set1_pd(g.U), vdy = _mm256_set1_pd(dy), vR0 = _mm256_set1_pd(g.R0), half = _mm256_set1_pd(0.5);
        const __m256d vth0 = _mm256_set1_pd(g.th0), vdth = _mm256_set1_pd(g.dth), zero = _mm256_setzero_pd();
        const __m256d kmax = _mm256_set1_pd(g.nr - 1), vnt = _mm256_set1_pd(g.nt), jmax = _mm256_set1_pd(g.nt - 1);
        const __m256d pi = _mm256_set1_pd(kPi), mpi = _mm256_set1_pd(-kPi), twopi = _mm256_set1_pd(2 * kPi);
        const __m256d dy2 = _mm256_mul_pd(vdy, vdy);
        const __m128i nr = _mm_set1_epi32(g.nr), nt = _mm_set1_epi32(g.nt), one = _mm_set1_epi32(1), none = _mm_set1_epi32(-1);
        const __m128i kcap = _mm_set1_epi32(g.nr - 2), jcap = _mm_set1_epi32(g.inside ? g.nt - 1 : g.nt - 2);
        const __m256i low = _mm256_setr_epi32(0, 2, 4, 6, 0, 2, 4, 6);
        for (int xx = 0; xx < cw; xx += 4)
        {
            const __m256d xc = _mm256_cvtepi32_pd(_mm_add_epi32(_mm_set1_epi32(xx), _mm_setr_epi32(0, 1, 2, 3)));
            const __m256d dx = _mm256_sub_pd(_mm256_add_pd(xc, half), vU);
            const __m256d tk = _mm256_sub_pd(_mm256_sqrt_pd(_mm256_add_pd(_mm256_mul_pd(dx, dx), dy2)), vR0);
            __m256d ok = _mm256_and_pd(_mm256_cmp_pd(tk, zero, _CMP_GE_OQ), _mm256_cmp_pd(tk, kmax, _CMP_LE_OQ));
            if (_mm256_movemask_pd(ok) == 0)
            {
                _mm_storeu_si128((__m128i*)(i0 + xx), none);
                continue;
            }
            __m256d d = _mm256_sub_pd(RaysAtan2_AVX2(vdy, dx), vth0), tj;
            if (g.inside)
            {
                d = _mm256_blendv_pd(d, _mm256_add_pd(d, twopi), _mm256_cmp_pd(d, zero, _CMP_LT_OQ));
                tj = _mm256_div_pd(d, vdth);
                tj = _mm256_blendv_pd(tj, _mm256_sub_pd(tj, vnt), _mm256_cmp_pd(tj, vnt, _CMP_GE_OQ));
            }
            else
            {
                // d is within -2 pi .. 3 pi
                for (int i = 0; i < 2; i++) d = _mm256_blendv_pd(d, _mm256_sub_pd(d, twopi), _mm256_cmp_pd(d, pi, _CMP_GE_OQ));
                for (int i = 0; i < 2; i++) d = _mm256_blendv_pd(d, _mm256_add_pd(d, twopi), _mm256_cmp_pd(d, mpi, _CMP_LT_OQ));
                tj = _mm256_div_pd(d, vdth);
                ok = _mm256_and_pd(ok, _mm256_and_pd(_mm256_cmp_pd(tj, zero, _CMP_GE_OQ), _mm256_cmp_pd(tj, jmax, _CMP_LE_OQ)));
            }
            // off the grid, tj and tk may be anything: those lanes are dropped below
            const __m128i j = _mm_min_epi32(_mm256_cvttpd_epi32(tj), jcap), k = _mm_min_epi32(_mm256_cvttpd_epi32(tk), kcap);
            __m128i jn = _mm_add_epi32(j, one);
            if (g.inside) jn = _mm_andnot_si128(_mm_cmpeq_epi32(jn, nt), jn);
            const __m128i okm = _mm256_castsi256_si128(_mm256_permutevar8x32_epi32(_mm256_castpd_si256(ok), low));
            const __m128i a = _mm_slli_epi32(_mm_add_epi32(_mm_mullo_epi32(j, nr), k), 2);
            const __m128i b = _mm_slli_epi32(_mm_add_epi32(_mm_mullo_epi32(jn, nr), k), 2);
            _mm_storeu_si128((__m128i*)(i0 + xx), _mm_or_si128(a, _mm_andnot_si128(okm, none)));
            _mm_storeu_si128((__m128i*)(i1 + xx), b);
            _mm_storeu_ps(fj + xx, _mm256_cvtpd_ps(_mm256_sub_pd(tj, _mm256_cvtepi32_pd(j))));
            _mm_storeu_ps(fk + xx, _mm256_cvtpd_ps(_mm256_sub_pd(tk, _mm256_cvtepi32_pd(k))));
        }
        _mm256_zeroupper();
    }

    // one ray of a source: where its steps read A (a cell of zeros all round, rows of cwp cells): the offset of the top
    // left of each step's four cells and their weights (w: four arrays of n), all 0 where the step is off A's support
    struct RaysRay
    {
        float U, V, ct, st, xlo, ylo, xhi, yhi;
        int R0, cwp;
    };

    void RaysSamples(const RaysRay& g, int nr, int n, int* at, float* w)
    {
        for (int k = 0; k < nr; k++)
        {
            at[k] = 0;
            w[k] = w[n + k] = w[2 * n + k] = w[3 * n + k] = 0;
            const float r = (float)(g.R0 + k);
            const float qx = g.U + r * g.ct - 0.5f, qy = g.V + r * g.st - 0.5f;
            if (qx <= g.xlo || qy <= g.ylo || qx >= g.xhi || qy >= g.yhi) continue;
            const int ix = (int)floorf(qx), iy = (int)floorf(qy);
            const float fx = qx - ix, fy = qy - iy;
            w[k] = (1 - fx) * (1 - fy);
            w[n + k] = fx * (1 - fy);
            w[2 * n + k] = (1 - fx) * fy;
            w[3 * n + k] = fx * fy;
            at[k] = ((iy + 1) * g.cwp + ix + 1) * 4;
        }
    }

    // the same eight steps at a time (n a multiple of 8)
    void RaysSamples_AVX2(const RaysRay& g, int nr, int n, int* at, float* w)
    {
        const __m256 U = _mm256_set1_ps(g.U), V = _mm256_set1_ps(g.V), ct = _mm256_set1_ps(g.ct), st = _mm256_set1_ps(g.st);
        const __m256 xlo = _mm256_set1_ps(g.xlo), ylo = _mm256_set1_ps(g.ylo), xhi = _mm256_set1_ps(g.xhi), yhi = _mm256_set1_ps(g.yhi);
        const __m256 half = _mm256_set1_ps(0.5f), one = _mm256_set1_ps(1.0f);
        const __m256i step = _mm256_setr_epi32(0, 1, 2, 3, 4, 5, 6, 7), cwp = _mm256_set1_epi32(g.cwp), onei = _mm256_set1_epi32(1);
        for (int k = 0; k < nr; k += 8)
        {
            const __m256 r = _mm256_cvtepi32_ps(_mm256_add_epi32(_mm256_set1_epi32(g.R0 + k), step));
            const __m256 qx = _mm256_sub_ps(_mm256_add_ps(U, _mm256_mul_ps(r, ct)), half);
            const __m256 qy = _mm256_sub_ps(_mm256_add_ps(V, _mm256_mul_ps(r, st)), half);
            const __m256 ok = _mm256_and_ps(_mm256_and_ps(_mm256_cmp_ps(qx, xlo, _CMP_GT_OQ), _mm256_cmp_ps(qy, ylo, _CMP_GT_OQ)),
                                            _mm256_and_ps(_mm256_cmp_ps(qx, xhi, _CMP_LT_OQ), _mm256_cmp_ps(qy, yhi, _CMP_LT_OQ)));
            const __m256 x0 = _mm256_floor_ps(qx), y0 = _mm256_floor_ps(qy);
            const __m256 fx = _mm256_sub_ps(qx, x0), fy = _mm256_sub_ps(qy, y0);
            const __m256 gx = _mm256_sub_ps(one, fx), gy = _mm256_sub_ps(one, fy);
            _mm256_storeu_ps(w + k, _mm256_and_ps(_mm256_mul_ps(gx, gy), ok));
            _mm256_storeu_ps(w + n + k, _mm256_and_ps(_mm256_mul_ps(fx, gy), ok));
            _mm256_storeu_ps(w + 2 * n + k, _mm256_and_ps(_mm256_mul_ps(gx, fy), ok));
            _mm256_storeu_ps(w + 3 * n + k, _mm256_and_ps(_mm256_mul_ps(fx, fy), ok));
            const __m256i cell = _mm256_add_epi32(_mm256_mullo_epi32(_mm256_add_epi32(_mm256_cvttps_epi32(y0), onei), cwp),
                                                  _mm256_add_epi32(_mm256_cvttps_epi32(x0), onei));
            _mm256_storeu_si256((__m256i*)(at + k), _mm256_and_si256(_mm256_slli_epi32(cell, 2), _mm256_castps_si256(ok)));
        }
        _mm256_zeroupper();
    }

}

bool RaysPath::make(int cw, int ch, int ax0, int ay0, int ax1, int ay1, double U, double V, double length)
{
    const double kPi = 3.14159265358979323846;
    K = 1 + 4.0 / log(length);
    Z = length;
    inside = U >= ax0 && U <= ax1 && V >= ay0 && V <= ay1;
    double rmin = 0;
    if (!inside)
    {
        const double ddx = U < ax0 ? ax0 - U : (U > ax1 ? U - ax1 : 0);
        const double ddy = V < ay0 ? ay0 - V : (V > ay1 ? V - ay1 : 0);
        rmin = sqrt(ddx * ddx + ddy * ddy);
    }
    double rmax = 0;
    for (int k = 0; k < 4; k++)
    {
        const double cxk = (k & 1) ? cw : 0, cyk = (k & 2) ? ch : 0;
        rmax = max(rmax, sqrt((cxk - U) * (cxk - U) + (cyk - V) * (cyk - V)));
    }
    if (!(rmax > rmin)) return false;
    double th1 = kPi;
    th0 = -kPi;
    if (!inside)
    {
        const double tc = atan2((ay0 + ay1) / 2.0 - V, (ax0 + ax1) / 2.0 - U);
        double lo = 0, hi = 0;
        for (int k = 0; k < 4; k++)
        {
            const double cxk = (k & 1) ? ax1 : ax0, cyk = (k & 2) ? ay1 : ay0;
            double d = atan2(cyk - V, cxk - U) - tc;
            while (d > kPi) d -= 2 * kPi;
            while (d < -kPi) d += 2 * kPi;
            lo = min(lo, d);
            hi = max(hi, d);
        }
        th0 = tc + lo;
        th1 = tc + hi;
    }
    R0 = floor(rmin);
    nr = (int)ceil(rmax - R0) + 2;
    nt = inside ? max(8, (int)ceil(2 * kPi * rmax)) : max(2, (int)ceil((th1 - th0) * rmax) + 2);
    dth = inside ? 2 * kPi / nt : (th1 - th0) / (nt - 1);
    L0 = R0 == 0 ? (float)((1 - pow(Z, -K)) / K) : 0.0f;
    return true;
}
void RaysPath::steps(float* E, float* T0, float* T1, float* W0, float* W1, float* W2, int* I3) const
{
    for (int k = 0; k + 1 < nr; k++)
    {
        const double rk = R0 + k, rho = rk + 1;
        E[k] = (float)pow(rk / rho, K);
        double t0 = 0, t1 = 0;
        RaysPiece(rk, rho, rk, rho, K, t0, t1);
        T0[k] = (float)t0;
        T1[k] = (float)t1;
        double w3[3] = {0, 0, 0};
        const double qa = max(rk / Z, R0), qb = rho / Z;
        int i0 = 0;
        if (qb > qa)
        {
            i0 = (int)floor(qa - R0);
            for (int s = 0; s < 2; s++)
            {
                const double ri = R0 + i0 + s;
                const double ua = max(qa, ri), ub = min(qb, ri + 1);
                double wi = 0, wi1 = 0;
                RaysPiece(ua, ub, ri, rho, K, wi, wi1);
                w3[s] += wi;
                w3[s + 1] += wi1;
            }
        }
        I3[k] = i0;
        W0[k] = (float)w3[0];
        W1[k] = (float)w3[1];
        W2[k] = (float)w3[2];
    }
}
CRect RaysPlace::reach(const RECT& room, const RECT& lit, int fx, int fy, double u, double v, double Z)
{
    const double ex0 = fx + lit.left, ex1 = fx + lit.right, ey0 = fy + lit.top, ey1 = fy + lit.bottom;
    double rx0 = ex0, rx1 = ex1, ry0 = ey0, ry1 = ey1;
    for (int k = 0; k < 4; k++)
    {
        const double cx = (k & 1) ? ex1 : ex0, cy = (k & 2) ? ey1 : ey0;
        const double sx = u + (cx - u) * Z, sy = v + (cy - v) * Z;
        rx0 = min(rx0, sx); rx1 = max(rx1, sx); ry0 = min(ry0, sy); ry1 = max(ry1, sy);
    }
    return CRect(max((int)room.left, vsfm::ToInt(floor(rx0))), max((int)room.top, vsfm::ToInt(floor(ry0))),
                 min((int)room.right, vsfm::ToInt(ceil(rx1))), min((int)room.bottom, vsfm::ToInt(ceil(ry1))));
}
bool RaysPlace::make(const RECT& whole, const RECT& lit, int fx, int fy, double u, double v)
{
    X0 = whole.left; Y0 = whole.top;
    bw = whole.right - X0; bh = whole.bottom - Y0;
    if (bw <= 0 || bh <= 0) return false;
    // a wide box is worked on shrunk, f by f pixels to a cell (the rays are soft)
    f = max(1, min(4, (int)ceil(sqrt((double)bw * bh / 250000.0))));
    cw = (bw + f - 1) / f; ch = (bh + f - 1) / f;
    U = (u - X0) / f; V = (v - Y0) / f;
    ry0 = max((int)lit.top, Y0 - fy); ry1 = min((int)lit.bottom, Y0 - fy + bh);
    cx0 = max((int)lit.left, X0 - fx); cx1 = min((int)lit.right, X0 - fx + bw);
    if (ry1 <= ry0 || cx1 <= cx0) return false;
    cr0 = (fy + ry0 - Y0) / f; cr1 = (fy + ry1 - 1 - Y0) / f + 1;
    // the light's support (cell edges, a cell wider all round for the reads between centres)
    ax0 = max(0, (fx + cx0 - X0) / f - 1); ax1 = min(cw, (fx + cx1 - 1 - X0) / f + 2);
    ay0 = max(0, cr0 - 1); ay1 = min(ch, cr1 + 1);
    return true;
}
namespace
{
    // The polar scratch is no longer needed after the light has been
    // projected back to B. Use it to remember the exact nonzero support
    // of A. A hit still samples the current glyph coverage and video.
    static bool ProjectRays(RaysScratch& sc, int cw, int ch, int ax0, int ay0, int ax1, int ay1,
                            double U, double V, double Z, bool avx2)
    {
        const std::vector<float>& A = sc.A;
        std::vector<float>& B = sc.B;
        std::vector<float>& G = sc.G;
        const int cwp = cw+2;
        const double key[] = {U,V,Z,double(cw),double(ch),double(ax0),double(ay0),double(ax1),double(ay1)};
        const size_t row = size_t(ax1-ax0)*4;
        const auto input = [&](int y) { return &A[(size_t(y+1)*cwp+ax0+1)*4]; };
        if(sc.retained && !memcmp(key,sc.projection,sizeof(key)))
        {
            int y = ay0;
            while(y<ay1 && !memcmp(G.data()+(y-ay0)*row,input(y),row*sizeof(float))) ++y;
            if(y==ay1) return true;
        }
        sc.retained = false;
        RaysPath path;
        if (!path.make(cw, ch, ax0, ay0, ax1, ay1, U, V, Z)) return false;
        const int nr = path.nr, nt = path.nt;
        const bool inside = path.inside;
        const double R0 = path.R0, th0 = path.th0, dth = path.dth;
        const float L0 = path.L0;
        sc.co.resize((size_t)nr * 6);
        sc.ci.resize(nr);
        float* E = &sc.co[0];
        float* T0 = E + nr;
        float* T1 = T0 + nr;
        float* W0 = T1 + nr;
        float* W1 = W0 + nr;
        float* W2 = W1 + nr;
        int* I3 = sc.ci.data();
        path.steps(E, T0, T1, W0, W1, W2, I3);

        G.resize((size_t)nt * nr * 4);
        const RaysRay ray = { (float)U, (float)V, 0, 0, ax0 - 1.0f, ay0 - 1.0f, (float)ax1, (float)ay1, (int)R0, cwp };
        const float* const Ap = A.data();
        const size_t down = (size_t)cwp * 4;
        vsfm::ParallelRows(nt, nr * 4, [&](int j0, int j1)
        {
            const int n8 = (nr + 7) & ~7;
            std::vector<float> a((size_t)(nr + 2) * 4), ws((size_t)n8 * 4);
            std::vector<int> at(n8);
            const float* const w00 = ws.data(), * const w10 = w00 + n8, * const w01 = w10 + n8, * const w11 = w01 + n8;
            RaysRay g = ray;
            for (int j = j0; j < j1; j++)
            {
                const double th = th0 + j * dth;
                g.ct = (float)cos(th);
                g.st = (float)sin(th);
                // the rim's light along the ray, read between the cells' centres
                if (avx2) RaysSamples_AVX2(g, nr, n8, at.data(), ws.data());
                else RaysSamples(g, nr, n8, at.data(), ws.data());
                for (int k = 0; k < nr; k++)
                {
                    const float* q = Ap + at[k];
                    __m128 o = _mm_mul_ps(_mm_loadu_ps(q), _mm_set1_ps(w00[k]));
                    o = _mm_add_ps(o, _mm_mul_ps(_mm_loadu_ps(q + 4), _mm_set1_ps(w10[k])));
                    o = _mm_add_ps(o, _mm_mul_ps(_mm_loadu_ps(q + down), _mm_set1_ps(w01[k])));
                    o = _mm_add_ps(o, _mm_mul_ps(_mm_loadu_ps(q + down + 4), _mm_set1_ps(w11[k])));
                    _mm_storeu_ps(&a[(size_t)k * 4], o);
                }
                for (size_t i = (size_t)nr * 4; i < a.size(); i++) a[i] = 0;
                float* L = &G[(size_t)j * nr * 4];
                __m128 l = _mm_mul_ps(_mm_set1_ps(L0), _mm_loadu_ps(&a[0]));
                _mm_storeu_ps(L, l);
                for (int k = 0; k + 1 < nr; k++)
                {
                    const float* ak = &a[(size_t)k * 4];
                    const float* ai = &a[(size_t)I3[k] * 4];
                    const __m128 up = _mm_add_ps(_mm_add_ps(_mm_mul_ps(_mm_set1_ps(E[k]), l), _mm_mul_ps(_mm_set1_ps(T0[k]), _mm_loadu_ps(ak))),
                                                 _mm_mul_ps(_mm_set1_ps(T1[k]), _mm_loadu_ps(ak + 4)));
                    const __m128 dn = _mm_add_ps(_mm_add_ps(_mm_mul_ps(_mm_set1_ps(W0[k]), _mm_loadu_ps(ai)), _mm_mul_ps(_mm_set1_ps(W1[k]), _mm_loadu_ps(ai + 4))),
                                                 _mm_mul_ps(_mm_set1_ps(W2[k]), _mm_loadu_ps(ai + 8)));
                    l = _mm_sub_ps(up, dn);
                    _mm_storeu_ps(L + (size_t)(k + 1) * 4, l);
                }
            }
        }, 4);

        // back onto the cells
        B.resize((size_t)cw * ch * 4);
        const RaysGrid grid = { U, R0, th0, dth, nr, nt, inside };
        vsfm::ParallelRows(ch, cw * 6, [&](int y0, int y1)
        {
            const int n4 = (cw + 3) & ~3;
            std::vector<int> ii((size_t)n4 * 2);
            std::vector<float> ff((size_t)n4 * 2);
            int* const i0 = ii.data(), * const i1 = i0 + n4;
            float* const fj = ff.data(), * const fk = fj + n4;
            for (int yy = y0; yy < y1; yy++)
            {
                const double dy = yy + 0.5 - V;
                if (avx2) RaysRowMap_AVX2(grid, cw, dy, i0, i1, fj, fk);
                else RaysRowMap(grid, cw, dy, i0, i1, fj, fk);
                float* o = &B[(size_t)yy * cw * 4];
                for (int xx = 0; xx < cw; xx++)
                {
                    if (i0[xx] < 0)
                    {
                        _mm_storeu_ps(o + (size_t)xx * 4, _mm_setzero_ps());
                        continue;
                    }
                    const float* g0 = &G[i0[xx]];
                    const float* g1 = &G[i1[xx]];
                    const __m128 vk = _mm_set1_ps(fk[xx]), uk = _mm_set1_ps(1 - fk[xx]);
                    const __m128 vj = _mm_set1_ps(fj[xx]), uj = _mm_set1_ps(1 - fj[xx]);
                    const __m128 v = _mm_add_ps(_mm_mul_ps(_mm_add_ps(_mm_mul_ps(_mm_loadu_ps(g0), uk), _mm_mul_ps(_mm_loadu_ps(g0 + 4), vk)), uj),
                                                _mm_mul_ps(_mm_add_ps(_mm_mul_ps(_mm_loadu_ps(g1), uk), _mm_mul_ps(_mm_loadu_ps(g1 + 4), vk)), vj));
                    _mm_storeu_ps(o + (size_t)xx * 4, _mm_max_ps(v, _mm_setzero_ps()));
                }
            }
        });
        if(row*(ay1-ay0)<=G.size())
        {
            for(int y=ay0; y<ay1; ++y)
                memcpy(G.data()+(y-ay0)*row,input(y),row*sizeof(float));
            memcpy(sc.projection,key,sizeof(key));
            sc.retained = true;
        }
        return true;
    }
#ifdef __EMSCRIPTEN__
    // The same light by the browser's GPU, laid on by LayLight: sc.A to a word for each of the bw x bh pixels. su, sv: the source from
    // the first of these
    static const uint32_t* WebRays(RaysScratch& sc, const RaysPlace& at, double Z, float norm, double su, double sv)
    {
        const int cw = at.cw, ch = at.ch, cwp = cw + 2, aw = at.ax1 - at.ax0, ah = at.ay1 - at.ay0;
        if (aw <= 0 || ah <= 0 || fabs(at.U) > 20000 || fabs(at.V) > 20000) return NULL;
        const double key[20] = { at.U, at.V, Z, (double)cw, (double)ch, (double)at.ax0, (double)at.ay0, (double)at.ax1, (double)at.ay1,
                                 (double)at.bw, (double)at.bh, (double)at.f, norm, su, sv };
        const float* const first = &sc.A[((size_t)(at.ay0 + 1) * cwp + at.ax0 + 1) * 4];
        LightKept& kept = s_raysKept;
        if (kept.same(key, first, (size_t)cwp * 4, (size_t)aw * 4, ah)) return kept.out.data();
        RaysPath path;
        if (!path.make(cw, ch, at.ax0, at.ay0, at.ax1, at.ay1, at.U, at.V, Z)) return NULL;
        const int nr = path.nr, nt = path.nt;
        if (!vmod::webLightAvailable(0.008 * nr * nt + 0.03 * cw * ch + 0.006 * at.bw * at.bh)) return NULL;
        const double words = 4.0 * aw * ah + 7.0 * nr + 3.0 * nr * nt + 3.0 * cw * ch + (double)at.bw * at.bh;
        if (words > (1 << 28)) return NULL;
        sc.co.resize((size_t)nr * 13);
        sc.ci.assign(nr, 0);
        float* const E = sc.co.data(), * const steps = E + 6 * (size_t)nr;
        for (size_t i = 0; i < (size_t)nr * 13; i++) E[i] = 0;
        path.steps(E, E + nr, E + 2 * nr, E + 3 * nr, E + 4 * nr, E + 5 * nr, sc.ci.data());
        for (int k = 0; k < nr; k++)
        {
            for (int i = 0; i < 6; i++) steps[7 * k + i] = E[(size_t)i * nr + k];
            memcpy(steps + 7 * k + 6, &sc.ci[k], 4);
        }
        const int in = 4 * aw * ah, rays = in + 7 * nr, back = rays + 3 * nr * nt, out = back + 3 * cw * ch;
        BloomBox cells;
        cells.x0 = at.ax0; cells.y0 = at.ay0; cells.x1 = at.ax1; cells.y1 = at.ay1;
        LightPasses p;
        p.next(LightRays, (nt + 63) / 64, 1) << 0 << aw << cells << (float)at.U << (float)at.V << (int)path.R0 << nr << nt
            << (float)path.th0 << (float)path.dth << in << path.L0 << rays;
        p.over(LightBack, cw, ch) << rays << back << cw << ch << (float)at.U << (float)at.V << (int)path.R0 << nr << nt
            << (float)path.th0 << (float)path.dth << (path.inside ? 1 : 0);
        p.over(LightShine, at.bw, at.bh) << back << cw << ch << at.f << at.bw << at.bh << (float)su << (float)sv << norm << out;
        kept.take(key, first, (size_t)cwp * 4, (size_t)aw * 4, ah);
        kept.out.resize((size_t)at.bw * at.bh);
        const vmod::LightJob job = { { kept.in.data(), steps }, { (uint32_t)in, (uint32_t)(7 * nr) }, { 0, (uint32_t)in }, (uint32_t)(out + at.bw * at.bh),
                                     p.list.data(), (uint32_t)p.list.size(), (uint32_t)out, (uint32_t)(at.bw * at.bh), kept.out.data() };
        const bool ok = vmod::runWebLight(job);
        kept.done(ok);
        return ok ? kept.out.data() : NULL;
    }
#endif
}

void DrawRays(RasterizerNfo* Info, COverlayGetter* Color, COverlayGetter* Alpha, bool Body, const RECT& lim,
              const COverlayLit* Lit, DWORD* Under, float HK, RECT& out, const SharpCard* Card, RaysLight* To)
{
    out.left = out.top = out.right = out.bottom = 0;
    const MOD_GRADIENT& m = Info->mod_grad;
    const double Lr = m.raysL, Kr = m.raysK;
    const int w = Info->w, h = Info->h;
    if (!(Lr > 0) || !(Kr > 0) || w <= 0 || h <= 0 || !Info->fbits || !(HK > 0)) return;
    RaysScratch& sc = s_rays;

    // the glyphs' coverage, 0..1, and its box (bands of rows in parallel, each band its own box)
    std::vector<float>& cov = sc.cov;
    cov.resize((size_t)w * h);
    const byte* base = Body ? Info->s : Info->src;
    struct Box { int x0, y0, x1, y1; };
    const int BAND = 8;
    std::vector<Box> boxes((h + BAND - 1) / BAND);
    for (size_t i = 0; i < boxes.size(); i++) { boxes[i].x0 = w; boxes[i].y0 = h; boxes[i].x1 = 0; boxes[i].y1 = 0; }
    vsfm::ParallelRows(h, Alpha ? w * 4 : w, [&](int r0, int r1)
    {
        Box& b = boxes[r0 / BAND];
        for (int r = r0; r < r1; r++)
        {
            const byte* row = base + 2 * Info->overlayp * r;
            float* o = &cov[(size_t)r * w];
            int c0 = 0, c1 = w;
            if (Card)
            {
                const int y = Info->yo + r - Card->box.top;
                c0 = min(w, max(0, (int)Card->box.left - Info->xo));
                c1 = y >= 0 && y < Card->box.Height() ? max(c0, min(w, (int)Card->box.right - Info->xo)) : c0;
                row = Card->bits + 2 * ((ptrdiff_t)Card->box.Width() * y + Info->xo - Card->box.left);
                memset(o, 0, c0 * sizeof(float));
                memset(o + c1, 0, (w - c1) * sizeof(float));
            }
            for (int c = c0; c < c1; c++)
            {
                int a = Body ? row[c * 2] : (row[c * 2 + 1] > row[c * 2] ? row[c * 2 + 1] - row[c * 2] : 0);
                if (a && Alpha) a = (int)Of255(a * Alpha->getcolor1(c, h - 1 - r));
                if (!a) { o[c] = 0; continue; }
#ifdef __EMSCRIPTEN__
                o[c] = a * (1.f / kCovered);
#else
                o[c] = a / (float)kCovered;
#endif
                if (c < b.x0) b.x0 = c;
                if (c + 1 > b.x1) b.x1 = c + 1;
                if (r < b.y0) b.y0 = r;
                if (r + 1 > b.y1) b.y1 = r + 1;
            }
        }
    }, BAND);
    int bx0 = w, by0 = h, bx1 = 0, by1 = 0;
    for (size_t i = 0; i < boxes.size(); i++)
    {
        bx0 = min(bx0, boxes[i].x0); by0 = min(by0, boxes[i].y0);
        bx1 = max(bx1, boxes[i].x1); by1 = max(by1, boxes[i].y1);
    }
    if (bx1 <= bx0) return;

    // the rim: the coverage less its erosion by the rim's width (a square, rows then columns)
    const int R = vsfm::ToInt(m.raysEdge + 0.5f);
    const float* rim = cov.data();
    if (RaysRim(cov.data(), w, h, bx0, by0, bx1, by1, R, sc.t1, sc.rim)) rim = sc.rim.data();
    const float norm = (float)(Kr / (R >= 1 ? R : 4));

    // the sources
    struct Src { double u, v; float rgb[3]; int light; };
    std::vector<Src> srcs;
    if (m.raysPt)
    {
        Src s = { m.raysX, m.raysY, {1, 1, 1}, -1 };
        srcs.push_back(s);
    }
    else if (Lit)
    {
        for (size_t i = 0; i < Lit->lightCount(); i++)
        {
            double u, v, rgb[3];
            if (!Lit->raySource(i, u, v, rgb)) continue;
            Src s = { u, v, {(float)rgb[0], (float)rgb[1], (float)rgb[2]}, (int)i };
            srcs.push_back(s);
        }
    }
    else
    {
        Src s = { Info->fx + (bx0 + bx1) / 2.0, Info->fy + (by0 + by1) / 2.0, {1, 1, 1}, -1 };
        srcs.push_back(s);
    }

    const float* const tone = bloomToneTable();
    const int gran = Info->Sung();
    const double Z = 1 + Lr;
    // from 1e7 pixels on the rays are side by side
    for (size_t i = 0; i < srcs.size(); i++)
    {
        srcs[i].u = max(-1e7, min(1e7, srcs[i].u));
        srcs[i].v = max(-1e7, min(1e7, srcs[i].v));
    }
    // where the rays of a source can be, of what is inside lim: the rim's box and that box stretched from the source by
    // 1 + length
    CRect room(lim);
    const RECT covered = { bx0, by0, bx1, by1 };
    const auto reaches = [&](const Src& S) { return RaysPlace::reach(room, covered, Info->fx, Info->fy, S.u, S.v, Z); };
    // the bitmap's first pixel on the frame
    const int atx = Info->fx - Info->xo, aty = Info->fy - Info->yo;
    if (Card)
    {
        // the light, that outside lim too where it is smeared into it, and where it then is inside lim
        int across, down;
        Card->word->SoftReach(room.Width(), room.Height(), room.left - atx, room.top - aty, across, down);
        room.InflateRect(across, down);
        CRect all(0, 0, 0, 0);
        for (size_t i = 0; i < srcs.size(); i++)
        {
            const CRect one = reaches(srcs[i]);
            if (one.left < one.right && one.top < one.bottom) all |= one;
        }
        if (all.IsRectEmpty()) return;
        CRect smeared(all);
        smeared.InflateRect(across, down);
        smeared &= CRect(lim);
        if (smeared.IsRectEmpty()) return;
        all |= smeared;
        const size_t n = (size_t)all.Width() * all.Height();
        To->store = vsfm::BigAlloc(3 * n * sizeof(float));
        if (!To->store) throw std::bad_alloc();
        memset(To->store, 0, 3 * n * sizeof(float));
        for (int k = 0; k < 3; k++) To->plane[k] = (float*)To->store + n * k;
        To->box = all;
    }
    std::vector<float>& A = sc.A;
    std::vector<float>& B = sc.B;
    for (size_t si = 0; si < srcs.size(); si++)
    {
        const Src& S = srcs[si];
        const bool more = si + 1 < srcs.size();
        RaysPlace at;
        if (!at.make(reaches(S), covered, Info->fx, Info->fy, S.u, S.v)) continue;
        const int X0 = at.X0, Y0 = at.Y0, bw = at.bw, bh = at.bh, f = at.f, cw = at.cw, ch = at.ch;
        const float cell = 1.0f / (f * f);

        // the rim's light for this source (blue, green, red, as the frame's bytes), each cell the mean of its pixels;
        // the rim's rows and columns inside the box, cell rows in parallel
        const int ry0i = at.ry0, ry1i = at.ry1, cx0i = at.cx0, cx1i = at.cx1, cr0 = at.cr0, cr1 = at.cr1;
        // A has a cell of zeros all round, for the reads between centres at its edges
        const int cwp = cw + 2;
        A.assign((size_t)cwp * (ch + 2) * 4, 0.0f);
        vsfm::ParallelRows(cr1 - cr0, (cx1i - cx0i) * f * (S.light >= 0 ? 8 : 2), [&](int q0, int q1)
        {
            for (int q = cr0 + q0; q < cr0 + q1; q++)
            {
                float* p0 = &A[((size_t)(q + 1) * cwp + 1) * 4];
                for (int Yf = q * f; Yf < q * f + f; Yf++)
                {
                    const int r = Yf - Info->fy + Y0;
                    if (r < ry0i || r >= ry1i) continue;
                    for (int c = cx0i; c < cx1i; c++)
                    {
                        const float e = rim[(size_t)r * w + c];
                        if (e <= 0) continue;
                        float* p = p0 + (size_t)((Info->fx + c - X0) / f) * 4;
                        if (S.light >= 0)
                        {
                            const float k = (float)Lit->rayLight((size_t)S.light, c, h - 1 - r) * e * cell;
                            if (k <= 0) continue;
                            p[0] += S.rgb[2] * k; p[1] += S.rgb[1] * k; p[2] += S.rgb[0] * k;
                        }
                        else
                        {
                            const DWORD col = c < gran ? Color->getcolor1(c, h - 1 - r) : Color->getcolor2(c, h - 1 - r);
#ifdef __EMSCRIPTEN__
                            // The x64 build folds the cell scale before ordered dithering.
                            const float op = e * ((float)(col >> 24) * (cell / (255.0f * 255.0f)));
#elif defined(VMOD_PORTABLE)
                            const float op = e * cell * (float)(col >> 24) * (1.0f / (255.0f * 255.0f));
#else
                            const float op = e * cell * (float)(col >> 24) / (255.0f * 255.0f);
#endif
                            p[0] += op * (col & 0xff); p[1] += op * ((col >> 8) & 0xff); p[2] += op * ((col >> 16) & 0xff);
                        }
                    }
                }
            }
        }, 1);
        float peak = 0;
        for (size_t i = (size_t)(cr0 + 1) * cwp * 4; i < (size_t)(cr1 + 1) * cwp * 4; i++) peak = max(peak, A[i]);
        if (peak < 1e-5f) continue;

        // the polar grid: the distances from the source that reach the box, and the angles of the light's support (all
        // round if the source is in it); a cell apart at the far end both ways
        const bool avx2 = vsfm::HasAVX2();
#ifdef __EMSCRIPTEN__
        if (const uint32_t* const light = HK == 1 ? WebRays(sc, at, Z, norm, S.u - X0, S.v - Y0) : NULL)
        {
            std::vector<DWORD> was;
            for (int yy = 0; yy < bh; yy++)
            {
                const int Yfr = Y0 + yy, oy = Yfr - Info->fy;
                const uint32_t* const a = light + (size_t)yy * bw;
                const float* const covRow = oy >= 0 && oy < h ? &cov[(size_t)oy * w] : NULL;
                // the columns that the letters may hide
                const int l0 = covRow ? max(0, min(bw, Info->fx - X0)) : bw, l1 = covRow ? max(l0, min(bw, Info->fx + w - X0)) : bw;
                if (To)
                {
                    const size_t to = (size_t)To->box.Width() * (Yfr - To->box.top) + X0 - To->box.left;
                    for (int x = 0; x < bw; x++)
                    {
                        if (!a[x]) continue;
                        const float hide = x >= l0 && x < l1 ? 1 - covRow[X0 + x - Info->fx] : 1.0f;
                        if (hide <= 0) continue;
                        float g[3];
                        LightOf(a[x], g);
                        for (int c = 0; c < 3; c++) { float& v = To->plane[c][to + x]; v += (hide - v) * g[c]; }
                    }
                    continue;
                }
                DWORD* const dst = (DWORD*)((char*)Info->fbits + (ptrdiff_t)Yfr * Info->pitch) + X0;
                DWORD* const underRow = covRow && Under ? Under + (size_t)oy * w : NULL;
                if (Info->share) was.assign(dst, dst + bw);
                int lo = INT_MAX, hi = INT_MIN;
                const float* const bay = s_bayer4[Yfr & 3];
                LayLight(dst, a, 0, l0, X0, bay, lo, hi);
                for (int x = l0; x < l1; x++)
                {
                    const int ox = X0 + x - Info->fx;
                    const float hide = 1 - covRow[ox];
                    if (!a[x] || hide <= 0) continue;
                    float g[3];
                    LightOf(a[x], g);
                    const float d = bay[(X0 + x) & 3];
                    const DWORD up = hide < 1 ? underRow[ox] : dst[x];
                    DWORD o = dst[x] & 0xff000000, lit = 0;
                    for (int c = 0; c < 3; c++)
                    {
                        const int dv = dst[x] >> (8 * c) & 0xff, uv = up >> (8 * c) & 0xff;
                        o |= (DWORD)min(255, dv + (int)(hide * g[c] * (255 - uv) + d)) << (8 * c);
                        lit |= (DWORD)min(255, uv + (int)(g[c] * (255 - uv) + d)) << (8 * c);
                    }
                    if (more && hide < 1) underRow[ox] = lit;
                    if (o == dst[x]) continue;
                    dst[x] = o;
                    lo = min(lo, x);
                    hi = max(hi, x + 1);
                }
                LayLight(dst, a, l1, bw, X0, bay, lo, hi);
                if (Info->share) shareRow(was.data(), dst, bw);
                if (lo >= hi) continue;
                if (out.right <= out.left) { out.left = X0 + lo; out.top = Yfr; out.right = X0 + hi; out.bottom = Yfr + 1; }
                else { out.left = min(out.left, (LONG)(X0 + lo)); out.top = min(out.top, (LONG)Yfr); out.right = max(out.right, (LONG)(X0 + hi)); out.bottom = max(out.bottom, (LONG)(Yfr + 1)); }
            }
            continue;
        }
#endif
        if(!ProjectRays(sc,cw,ch,at.ax0,at.ay0,at.ax1,at.ay1,at.U,at.V,Z,avx2)) continue;

        // Every full-resolution line uses the same pairs of light cells
        // across the picture. Keep their exact float sampling positions.
        struct Tap { int a, b; float t; };
        std::vector<Tap> taps(f == 1 ? 0 : bw);
        if(f>1) for(int x=0; x<bw; ++x)
        {
            const float gx = (x + 0.5f) / f - 0.5f;
            const int g0 = (int)floorf(gx);
            taps[x] = {4*max(0,min(cw-1,g0)),4*max(0,min(cw-1,g0+1)),gx-g0};
        }
        // screened onto the video, where the glyphs do not hide them
        std::vector<BloomBox> hit((bh + 7) / 8 + 1);
        vsfm::ParallelRows(bh, bw, [&](int r0, int r1)
        {
            BloomBox& bb = hit[r0 / 8];
            std::vector<float> row(f == 1 ? 0 : (size_t)bw * 12);
            // The two live source rows are neighbours or identical. Each
            // band owns its own pair and reuses a row up to 2*f times.
            int cached[2] = {-1,-1};
            auto stretch = [&](int y) -> const float*
            {
                const int slot = y & 1;
                float* dst = row.data() + (size_t)(slot+1)*bw*4;
                if(cached[slot] == y) return dst;
                const float* in = B.data() + (size_t)y*cw*4;
                for(int x=0; x<bw; ++x)
                {
                    const Tap& tap = taps[x];
                    const __m128 a = _mm_loadu_ps(in+tap.a), b = _mm_loadu_ps(in+tap.b);
                    const __m128 tx = _mm_set1_ps(tap.t), ux = _mm_set1_ps(1-tap.t);
                    _mm_storeu_ps(dst+(size_t)x*4,_mm_add_ps(_mm_mul_ps(a,ux),_mm_mul_ps(b,tx)));
                }
                cached[slot] = y;
                return dst;
            };
            for (int yy = r0; yy < r1; yy++)
            {
                const int Yfr = Y0 + yy;
                DWORD* dst = (DWORD*)((char*)Info->fbits + (ptrdiff_t)Yfr * Info->pitch); // (not for To, which may be off it)
                const double dy = Yfr + 0.5 - S.v;
                const int oy = Yfr - Info->fy;
                const float* covRow = oy >= 0 && oy < h ? &cov[(size_t)oy * w] : NULL;
                DWORD* const underRow = covRow && Under ? Under + (size_t)oy * w : NULL;
                // the light of the row's pixels: the shrunk box read back between its cells' centres
                const float* ar = f == 1 ? B.data() + (size_t)yy*cw*4 : row.data();
                if (f > 1)
                {
                    const float gy = (yy + 0.5f) / f - 0.5f;
                    const int gy0 = (int)floorf(gy);
                    const float ty = gy - gy0;
                    const float* a = stretch(max(0,min(ch-1,gy0)));
                    const float* b = stretch(max(0,min(ch-1,gy0+1)));
                    const __m128 vy = _mm_set1_ps(ty), uy = _mm_set1_ps(1-ty);
                    for(int x=0; x<4*bw; x+=4)
                    {
                        const __m128 u = _mm_mul_ps(_mm_loadu_ps(a+x),uy);
                        const __m128 v = _mm_mul_ps(_mm_loadu_ps(b+x),vy);
                        _mm_storeu_ps(row.data()+x,_mm_add_ps(u,v));
                    }
                }
                if (To)
                {
                    const size_t at = (size_t)To->box.Width() * (Yfr - To->box.top) + X0 - To->box.left;
                    float* const to[3] = { To->plane[0] + at, To->plane[1] + at, To->plane[2] + at };
                    int x = avx2 ? RaysKeepRow_AVX2(to, ar, X0, bw, S.u, dy, norm, covRow, Info->fx, w, tone) : 0;
                    for (; x < bw; x++)
                    {
                        const float* a = ar + (size_t)x * 4;
                        const int ox = X0 + x - Info->fx;
                        const float hide = (covRow && ox >= 0 && ox < w) ? 1 - covRow[ox] : 1.0f;
                        if (a[0] + a[1] + a[2] <= 0 || hide <= 0) continue;
                        const double dx = X0 + x + 0.5 - S.u;
                        const float len = (float)sqrt(dx * dx + dy * dy) * norm;
                        for (int c = 0; c < 3; c++) to[c][x] += (hide - to[c][x]) * bloomTone(tone, a[c] * len);
                    }
                    continue;
                }
#ifdef VMOD_CSRI
                if (Info->backup) Info->backup->SaveRow(Yfr,X0,X0+bw);
#endif
                std::vector<DWORD> was;
                if (Info->share) was.assign(dst + X0, dst + X0 + bw);
                int xx = 0;
                if (avx2)
                {
                    int lo = INT_MAX, hi = INT_MIN;
                    xx = RaysScreenRow_AVX2(dst, ar, X0, bw, S.u, dy, norm, covRow, underRow, more, Info->fx, w, HK, tone, s_bayer4[Yfr & 3], lo, hi);
                    if (lo < hi) { bb.add(lo, Yfr); bb.add(hi - 1, Yfr); }
                }
                for (; xx < bw; xx++)
                {
                    const float* a = ar + (size_t)xx * 4;
                    if (a[0] + a[1] + a[2] <= 0) continue;
                    const int Xfr = X0 + xx;
                    const double dx = Xfr + 0.5 - S.u;
                    const float len = (float)sqrt(dx * dx + dy * dy) * norm;
                    const int ox = Xfr - Info->fx;
                    const float hide = (covRow && ox >= 0 && ox < w) ? 1 - covRow[ox] : 1.0f;
                    if (hide <= 0) continue;
                    const float d = s_bayer4[Yfr & 3][Xfr & 3];
                    DWORD o = dst[Xfr] & 0xff000000, lit = 0;
                    const DWORD up = hide < 1 ? underRow[ox] : dst[Xfr];
                    bool any = false;
                    for (int c = 0; c < 3; c++)
                    {
                        const float g = HK * bloomTone(tone, a[c] * len);
                        const int dv = (dst[Xfr] >> (8 * c)) & 0xff, uv = (up >> (8 * c)) & 0xff;
                        const int nv = min(255, dv + (int)(hide * g * (255 - uv) + d));
                        any = any || nv != dv;
                        o |= (DWORD)nv << (8 * c);
                        lit |= (DWORD)min(255, uv + (int)(g * (255 - uv) + d)) << (8 * c);
                    }
                    if (more && hide < 1) underRow[ox] = lit;
                    if (!any) continue;
                    dst[Xfr] = o;
                    bb.add(Xfr, Yfr);
                }
                if (!was.empty()) shareRow(was.data(), dst + X0, bw);
            }
        }, 8);
        for (size_t i = 0; i < hit.size(); i++)
        {
            const BloomBox& b = hit[i];
            if (b.empty()) continue;
            if (out.right <= out.left) { out.left = b.x0; out.top = b.y0; out.right = b.x1; out.bottom = b.y1; }
            else { out.left = min(out.left, (LONG)b.x0); out.top = min(out.top, (LONG)b.y0); out.right = max(out.right, (LONG)b.x1); out.bottom = max(out.bottom, (LONG)b.y1); }
        }
    }
    if (!To) return;
    To->gain = Card->word->SoftGain();
    if (!Card->word->Soften(To->plane, 3, To->box.Width(), To->box.Height(), To->box.left - atx, To->box.top - aty)) throw std::bad_alloc();
}

#if defined(VMOD_PORTABLE) && defined(_MSC_VER) && !defined(__clang__)
#pragma float_control(pop)
#endif

RaysLight::~RaysLight() { vsfm::BigFree(store); }

// The light of rays that went through a lens or moves, onto the frame inside lim: as much of what the frame from before the
// piece (Under) had left to white. The light that the letters hide is not in it any more
void LayRays(const RasterizerNfo* Info, const RaysLight& of, const RECT& lim, const DWORD* Under, float HK, RECT& out)
{
    out.left = out.top = out.right = out.bottom = 0;
    const CRect r = of.box & CRect(lim);
    if (!of.store || r.IsRectEmpty()) return;
    const float gain = of.gain;
    const bool avx2 = vsfm::HasAVX2();
    std::vector<BloomBox> hit((r.Height() + 7) / 8);
    vsfm::ParallelRows(r.Height(), r.Width(), [&](int r0, int r1)
    {
        BloomBox& bb = hit[r0 / 8];
        std::vector<DWORD> was;
        for (int y = r.top + r0; y < r.top + r1; y++)
        {
#ifdef VMOD_CSRI
            if (Info->backup) Info->backup->SaveRow(y,r.left,r.right);
#endif
            DWORD* const dst = (DWORD*)((char*)Info->fbits + (ptrdiff_t)y * Info->pitch) + r.left;
            const size_t at = (size_t)of.box.Width() * (y - of.box.top) + r.left - of.box.left;
            const float* const p[3] = { of.plane[0] + at, of.plane[1] + at, of.plane[2] + at };
            const DWORD* const under = y >= Info->fy && y < Info->fy + Info->h ? Under + (size_t)Info->w * (y - Info->fy) : NULL;
            if (Info->share) was.assign(dst, dst + r.Width());
            int lo = INT_MAX, hi = INT_MIN;
            int x = avx2 ? RaysLayRow_AVX2(dst, p, r.left, r.Width(), under, Info->fx, Info->w, HK, gain, s_bayer4[y & 3], lo, hi) : 0;
            for (; x < r.Width(); x++)
            {
                if (!(p[0][x] + p[1][x] + p[2][x] > 0)) continue;
                const int ox = r.left + x - Info->fx;
                const DWORD up = under && ox >= 0 && ox < Info->w ? under[ox] : dst[x];
                const float d = s_bayer4[y & 3][(r.left + x) & 3];
                DWORD o = dst[x] & 0xff000000;
                for (int c = 0; c < 3; c++)
                {
                    const float g = HK * max(0.0f, min(1.0f, p[c][x] * gain));
                    o |= (DWORD)min(255, (int)((dst[x] >> (8 * c)) & 0xff) + (int)(g * (int)(255 - ((up >> (8 * c)) & 0xff)) + d)) << (8 * c);
                }
                if (o == dst[x]) continue;
                dst[x] = o;
                lo = min(lo, r.left + x);
                hi = max(hi, r.left + x + 1);
            }
            if (lo < hi) { bb.add(lo, y); bb.add(hi - 1, y); }
            if (!was.empty()) shareRow(was.data(), dst, r.Width());
        }
    }, 8);
    CRect got(0, 0, 0, 0);
    for (size_t i = 0; i < hit.size(); i++) if (!hit[i].empty()) got |= CRect(hit[i].x0, hit[i].y0, hit[i].x1, hit[i].y1);
    out = got;
}
#endif
#ifdef _VSMOD
// \group: puts a finished group onto dst within r. Normal is premultiplied "over" (light added without coverage
// adds); the other modes blend the group's own colour with dst as far as the group covers. Glass and bloom act as
// normal here: they work on what is drawn inside the group. hdrPass: dst is a picture of the HDR passes.
bool BlendRecolours(MOD_BLEND mode)
{
    return !(mode == BLEND_NORMAL || mode == BLEND_GLASS || mode == BLEND_BLOOM || mode == BLEND_ADD || mode == BLEND_SCREEN);
}

void CompositeGroup(void* dst, int dpitch, const DWORD* src, int spitch, const RECT& r, MOD_BLEND mode, bool hdrPass)
{
    const bool over = mode == BLEND_NORMAL || mode == BLEND_GLASS || mode == BLEND_BLOOM;
    const bool share = s_share;
    auto composite = [&](int y)
    {
        DWORD* d = (DWORD*)((char*)dst + (ptrdiff_t)y * dpitch);
        const DWORD* s = (const DWORD*)((const char*)src + (ptrdiff_t)y * spitch);
        for (int x = r.left; x < r.right; x++)
        {
            const DWORD g = s[x];
            if (g == 0xFF000000)
                continue;
            DWORD o = 0, T;
            if (over)
            {
                T = g >> 24;
                for (int k = 0; k < 24; k += 8)
                {
                    const DWORD v = ((d[x] >> k) & 0xff) * T / 255 + ((g >> k) & 0xff);
                    o |= (v > 255 ? 255 : v) << k;
                }
            }
            else
            {
                const DWORD a = groupCover(g);
                if (a == 0)
                    continue;
                DWORD cs = groupUnpremultiply(g, a);
                const DWORD b = passLight(d[x], blendMixColor(&d[x], &cs, mode), mode, hdrPass ? 0.0f : -1.0f);
                for (int k = 0; k < 24; k += 8)
                    o |= ((((d[x] >> k) & 0xff) * (255 - a) + ((b >> k) & 0xff) * a) / 255) << k;
                T = share ? 255 - a * (255 - shareLeft(d[x], b)) / 255 : 255 - a;
            }
            d[x] = o | (((d[x] >> 24) * T / 255) << 24);
        }
    };
#ifdef VMOD_PORTABLE
    vsfm::DrawingRows(r.bottom-r.top, r.right-r.left, [&](int begin, int end) {
        for(int y = r.top+begin; y < r.top+end; ++y) composite(y);
    }, 8, over ? 32768 : 16384);
#else
    for(int y = r.top; y < r.bottom; ++y) composite(y);
#endif
}
#endif

#ifdef _VSMOD
// \light: a lit \3d card's colour at a pixel, as After Effects lights a 3D layer. The pixel's ray from the camera
// meets the card's plane at P; every light of the card's scene adds to the ambient light, to the diffuse light by
// N.L (from behind, through the card by its transmission) and to the specular by (N.H)^shine; falloff and a spot's
// cone weaken it. colour = base x (ambient x ambient light + 2 x diffuse x diffuse light) + specular x specular light
// x (the light's colour, or with metal the base's): a card facing a 100% light at the default diffuse of 50% looks
// as it does unlit.
COverlayLit::COverlayLit(Colours inner, const Lit3D& l, const MOD_GRADIENT& m, const Rasterizer* self)
    : in(std::move(inner))
{
    lit = l;
    for (size_t k = 0; k < SceneLights().size(); k++)
        if (SceneLights()[k].space == l.space)
            lights.push_back(SceneLights()[k]);
    // \cast: for each light that casts shadows, the casting cards whose spheres come near the way from the light to
    // this card's sphere
    casters.resize(lights.size());
    for (size_t i = 0; i < lights.size() && l.mat.catches; i++)
    {
        const Light3D& li = lights[i];
        if (li.type == 3 || li.shadowDark <= 0) continue;
        for (size_t k = 0; k < SceneCasters().size(); k++)
        {
            const Caster3D& c = SceneCasters()[k];
            if (c.w == self || c.space != l.space || c.opacity <= 0) continue;
            // the segment from the light (far along -dir for a parallel one) to this card's centre
            double A[3], B[3] = {l.sc[0], l.sc[1], l.sc[2]};
            for (int q = 0; q < 3; q++) A[q] = li.type == 2 ? B[q] - li.dir[q] * 1e5 : li.pos[q];
            double AB[3], AC[3], ab = 0, t = 0;
            for (int q = 0; q < 3; q++)
            {
                AB[q] = B[q] - A[q];
                AC[q] = c.sc[q] - A[q];
                ab += AB[q] * AB[q];
                t += AB[q] * AC[q];
            }
            t = ab > 0 ? max(0.0, min(1.0, t / ab)) : 0;
            double d2 = 0;
            for (int q = 0; q < 3; q++)
            {
                const double e = A[q] + t * AB[q] - c.sc[q];
                d2 += e * e;
            }
            const double reach = c.sr + l.sr + li.shadowDiff * (li.type == 2 ? 5 : 1);
            if (d2 < reach * reach)
                casters[i].push_back(&c);
        }
    }
    // as in basecoords: column tx is at scrLeft + xoffset + tx, row ty at scrBottom - clipDiff - ty
    left = m.scrLeft + m.xoffset + 0.5;
    bottom = m.scrBottom - m.clipDiff + 0.5;
    shine = pow(2.0, 1 + 9 * max(0.0, min(1.0, (double)l.mat.shininess)));
}

// where a point of the scene is seen on the frame (\lens distortion left out); false behind the camera
bool COverlayLit::project(const double Q[3], double& u, double& v, double& zc) const
{
    const Lit3D& L = lit;
    double xc = 0, yc = 0;
    zc = 0;
    for (int k = 0; k < 3; k++)
    {
        const double e = Q[k] - L.c[k];
        xc += e * L.r[k];
        yc += e * L.d[k];
        zc += e * L.f[k];
    }
    if (L.lens == 4)
    {
        u = L.cx + xc * L.ortho;
        v = L.cy + yc * L.ortho;
        return true;
    }
    if (L.lens == 0)
    {
        if (zc < 1) return false;
        u = L.cx + L.zoom * xc / zc;
        v = L.cy + L.zoom * yc / zc;
        return true;
    }
    const double rho = sqrt(xc * xc + yc * yc), th = atan2(rho, zc);
    const double rr = L.zoom * (L.lens == 1 ? th : L.lens == 2 ? 2 * sin(th / 2) : 2 * tan(min(th, 3.0) / 2));
    u = L.cx + (rho > 0 ? rr * xc / rho : 0);
    v = L.cy + (rho > 0 ? rr * yc / rho : 0);
    return true;
}

// how much of light i reaches P past the casting cards: the way from P to the light Lp crosses a card's plane at Q,
// and the card's coverage there hides it by the light's darkness. With diffusion, the coverage is averaged over the
// disc of the card's plane that hides a light that size (its radius grows with the way from P to Q).
double COverlayLit::shadow(size_t i, const double P[3], const double Lp[3]) const
{
    const std::vector<const Caster3D*>& cs = casters[i];
    if (cs.empty()) return 1;
    const Light3D& l = lights[i];
    double D[3];
    for (int k = 0; k < 3; k++) D[k] = Lp[k] - P[k];
    static const double ring[12][2] = {
        {0.4, 0}, {0, 0.4}, {-0.4, 0}, {0, -0.4},
        {1, 0}, {0.707, 0.707}, {0, 1}, {-0.707, 0.707}, {-1, 0}, {-0.707, -0.707}, {0, -1}, {0.707, -0.707}};
    double vis = 1;
    for (size_t k = 0; k < cs.size(); k++)
    {
        const Caster3D& c = *cs[k];
        const double den = D[0] * c.n[0] + D[1] * c.n[1] + D[2] * c.n[2];
        if (fabs(den) < 1e-9) continue;
        const double t = ((c.p0[0] - P[0]) * c.n[0] + (c.p0[1] - P[1]) * c.n[1] + (c.p0[2] - P[2]) * c.n[2]) / den;
        if (t <= 1e-4 || t >= 1 - 1e-4) continue;
        const double Q[3] = {P[0] + t * D[0], P[1] + t * D[1], P[2] + t * D[2]};
        double u, v, zc;
        if (!project(Q, u, v, zc)) continue;
        double cov = c.w->CoverageAt(u, v, c.ax, c.ay, c.border != 0);
        if (l.shadowDiff > 0)
        {
            // the light's size seen from P, on the card's plane; parallel light counts as 1000 pixels away
            const double rw = l.shadowDiff * t * (l.type == 2 ? 100.0 : 1.0);
            const double rp = rw * (lit.lens == 4 ? lit.ortho : lit.zoom / max(zc, 1.0));
            if (rp > 0.75)
            {
                double sum = cov;
                for (int q = 0; q < 12; q++)
                    sum += c.w->CoverageAt(u + ring[q][0] * rp, v + ring[q][1] * rp, c.ax, c.ay, c.border != 0);
                cov = sum / 13;
            }
        }
        vis *= 1 - l.shadowDark * cov * c.opacity;
        if (vis < 0.002) return 0;
    }
    return vis;
}

// The way to a light and the place on a card, in the order they are written: the glass on the GPU does the same
#pragma float_control(precise, on, push)
static double LightFalloff(const Light3D& l, double dist)
{
    switch (l.fall)
    {
    case 1:
    {
        if (dist <= l.radius) return 1;
        if (l.distance <= 0 || dist >= l.radius + l.distance) return 0;
        const double s = (dist - l.radius) / l.distance;
        return 1 - s * s * (3 - 2 * s);
    }
    case 2:
    {
        const double r = max((double)l.radius, 1.0);
        return dist <= r ? 1 : r * r / (dist * dist);
    }
    default:
        return 1;
    }
}

// the way from P to light l (unit length) and how much of the light gets there by its falloff and a spot's cone;
// false when none does
static bool LightReach(const Light3D& l, const double P[3], double Ld[3], double& att)
{
    att = 1;
    if (l.type == 2)
    {
        for (int k = 0; k < 3; k++) Ld[k] = -l.dir[k];
        return true;
    }
    for (int k = 0; k < 3; k++) Ld[k] = l.pos[k] - P[k];
    const double dist = sqrt(Ld[0] * Ld[0] + Ld[1] * Ld[1] + Ld[2] * Ld[2]);
    if (dist < 1e-6) return false;
    for (int k = 0; k < 3; k++) Ld[k] /= dist;
    att = LightFalloff(l, dist);
    if (l.type == 1)
    {
        const double cs = -(Ld[0] * l.dir[0] + Ld[1] * l.dir[1] + Ld[2] * l.dir[2]);
        if (cs <= l.cosOut) return false;
        if (cs < l.cosIn)
        {
            const double s = (cs - l.cosOut) / (l.cosIn - l.cosOut);
            att *= s * s * (3 - 2 * s);
        }
    }
    return att > 0;
}

// the point of the card seen at (u, v) on the frame, the way from it towards the eye, and the card's normal on the
// side seen
void COverlayLit::at(double u, double v, double P[3], double V[3], double N[3]) const
{
    const Lit3D& L = lit;
    // the ray through the pixel, as the lens bends it (\lens distortion left out)
    double o[3], dir[3];
    if (L.lens == 4)
    {
        const double a = (u - L.cx) / L.ortho, b = (v - L.cy) / L.ortho;
        for (int k = 0; k < 3; k++)
        {
            o[k] = L.c[k] + L.r[k] * a + L.d[k] * b;
            dir[k] = L.f[k];
        }
    }
    else
    {
        const double a = (u - L.cx) / L.zoom, b = (v - L.cy) / L.zoom;
        double ff = 1, ss = 1;
        if (L.lens >= 1 && L.lens <= 3)
        {
            const double rho = sqrt(a * a + b * b);
            const double th = L.lens == 1 ? rho : L.lens == 2 ? 2 * asin(min(1.0, rho / 2)) : 2 * atan(rho / 2);
            ff = cos(th);
            ss = rho > 1e-12 ? sin(th) / rho : 1;
        }
        for (int k = 0; k < 3; k++)
        {
            o[k] = L.c[k];
            dir[k] = L.f[k] * ff + (L.r[k] * a + L.d[k] * b) * ss;
        }
    }
    // where it meets the card
    const double dn = dir[0] * L.n[0] + dir[1] * L.n[1] + dir[2] * L.n[2];
    if (fabs(dn) < 1e-9)
        for (int k = 0; k < 3; k++) P[k] = L.p0[k];
    else
    {
        const double t = ((L.p0[0] - o[0]) * L.n[0] + (L.p0[1] - o[1]) * L.n[1] + (L.p0[2] - o[2]) * L.n[2]) / dn;
        for (int k = 0; k < 3; k++) P[k] = o[k] + t * dir[k];
    }
    if(V) facing(P,V,N);
}

// Towards the eye, and the normal of the side it sees. Only the centre
// ray needs these, not the two neighbours used to compute the slope.
void COverlayLit::facing(const double P[3], double V[3], double N[3]) const
{
    const Lit3D& L = lit;
    for (int k = 0; k < 3; k++) V[k] = L.lens == 4 ? -L.f[k] : L.c[k] - P[k];
    double vl = sqrt(V[0] * V[0] + V[1] * V[1] + V[2] * V[2]);
    if (vl < 1e-9) vl = 1;
    for (int k = 0; k < 3; k++) V[k] /= vl;
    for (int k = 0; k < 3; k++) N[k] = L.n[k];
    if (N[0] * V[0] + N[1] * V[1] + N[2] * V[2] < 0)
        for (int k = 0; k < 3; k++) N[k] = -N[k];
}

#pragma float_control(pop)

void COverlayLit::light(const double base[3], int x, int y, double q[3]) const
{
    const Lit3D& L = lit;
    const double u = left + x, v = bottom - y;
    double P[3], V[3], N[3];
    at(u, v, P, V, N);

    double amb[3] = {0, 0, 0}, dif[3] = {0, 0, 0}, spe[3] = {0, 0, 0};
    for (size_t i = 0; i < lights.size(); i++)
    {
        const Light3D& l = lights[i];
        if (l.type == 3)
        {
            for (int k = 0; k < 3; k++) amb[k] += l.rgb[k];
            continue;
        }
        double Ld[3], att;
        if (!LightReach(l, P, Ld, att)) continue;
        const double nl = N[0] * Ld[0] + N[1] * Ld[1] + N[2] * Ld[2];
        if (!casters[i].empty() && (nl > 0 || L.mat.transmission > 0))
        {
            double Lp[3];
            for (int k = 0; k < 3; k++) Lp[k] = l.type == 2 ? P[k] - l.dir[k] * 1e5 : l.pos[k];
            att *= shadow(i, P, Lp);
            if (att <= 0) continue;
        }
        if (nl <= 0)
        {
            if (L.mat.transmission > 0)
                for (int k = 0; k < 3; k++) dif[k] += l.rgb[k] * -nl * att * L.mat.transmission;
            continue;
        }
        for (int k = 0; k < 3; k++) dif[k] += l.rgb[k] * nl * att;
        if (L.mat.specular > 0)
        {
            double H[3] = {Ld[0] + V[0], Ld[1] + V[1], Ld[2] + V[2]};
            const double hl = sqrt(H[0] * H[0] + H[1] * H[1] + H[2] * H[2]);
            if (hl > 1e-9)
            {
                const double nh = (N[0] * H[0] + N[1] * H[1] + N[2] * H[2]) / hl;
                if (nh > 0)
                {
                    const double s = pow(nh, shine) * att;
                    for (int k = 0; k < 3; k++) spe[k] += l.rgb[k] * s;
                }
            }
        }
    }
    for (int k = 0; k < 3; k++)
        q[k] = base[k] * (L.mat.ambient * amb[k] + 2 * L.mat.diffuse * dif[k])
               + L.mat.specular * spe[k] * ((1 - L.mat.metal) + L.mat.metal * base[k]);
}

DWORD COverlayLit::light(DWORD c, int x, int y) const
{
    if (!(c >> 24)) return c;
    double base[3], q[3];
    // Match the desktop reciprocal before applying light intensity.
    // Division rounds differently for half-integer channel values.
    for (int k = 0; k < 3; k++) base[k] = ((c >> (8 * (2 - k))) & 0xFF) * (1.0 / 255);
    light(base, x, y, q);
    DWORD out = c & 0xFF000000;
    for (int k = 0; k < 3; k++)
    {
        const int qi = (int)(q[k] * 255 + 0.5);
        out |= (DWORD)(qi < 0 ? 0 : qi > 255 ? 255 : qi) << (8 * (2 - k));
    }
    return out;
}

void COverlayLit::lightFine(float c[4], int x, int y) const
{
    if (!(c[3] > 0)) return;
    double base[3], q[3];
    for (int k = 0; k < 3; k++) base[k] = c[2 - k] * (1.0 / 255);
    light(base, x, y, q);
    for (int k = 0; k < 3; k++) c[2 - k] = (float)(q[k] > 0 ? q[k] < 1 ? q[k] * 255 : 255 : 0);
}

#pragma float_control(precise, on, push)
// \blend(glass) on a lit card: the light on the glass's bevel. Across a pixel to the right the bevel rises hu times
// that pixel's width towards the eye, across one down hv; its normal takes the diffuse and specular light. The
// highlight (rim) reflects the lights' colour on the bevel's slopes, more the steeper they are. Light from behind
// the card passes through it by the transmission, and more at the edges whose slope leans towards the light.
// glassPoint: the card at the getter's column x, row y, and the lights that reach it
void COverlayLit::glassPoint(int x, int y, GlassPoint& q) const
{
    const Lit3D& L = lit;
    const double u = left + x, v = bottom - y;
    double Px[3], Py[3];
    if(q.hits.empty())
    {
        at(u, v, q.P, q.V, q.N0);
        at(u+1, v, Px, nullptr, nullptr);
        at(u, v+1, Py, nullptr, nullptr);
    }
    else
    {
        // The same point serves up to three neighbouring samples. A band
        // owns its own cache. Row numbers distinguish holes and skipped
        // pixels. y counts upwards, so the next scan line is y-1.
        auto& here = q.hits[x];
        auto& right = q.hits[x+1];
        if(here.y == y)
        {
            memcpy(q.P, here.p, sizeof(q.P));
            facing(q.P, q.V, q.N0);
        }
        else at(u, v, q.P, q.V, q.N0);
        if(right.y != y)
        {
            at(u+1, v, right.p, nullptr, nullptr);
            right.y = y;
        }
        memcpy(Px, right.p, sizeof(Px));
        at(u, v+1, here.p, nullptr, nullptr);
        here.y = y-1;
        memcpy(Py, here.p, sizeof(Py));
    }
    q.la = q.lb = 0;
    for (int k = 0; k < 3; k++)
    {
        q.A[k] = Px[k] - q.P[k];
        q.B[k] = Py[k] - q.P[k];
        q.la += q.A[k] * q.A[k];
        q.lb += q.B[k] * q.B[k];
        q.amb[k] = 0;
    }
    q.la = sqrt(q.la);
    q.lb = sqrt(q.lb);
    q.reach.clear();
    for (size_t i = 0; i < lights.size(); i++)
    {
        const Light3D& l = lights[i];
        if (l.type == 3)
        {
            for (int k = 0; k < 3; k++) q.amb[k] += l.rgb[k];
            continue;
        }
        GlassPoint::Reach r;
        if (!LightReach(l, q.P, r.Ld, r.att)) continue;
        r.i = i;
        r.back = L.mat.transmission > 0 ? -(q.N0[0] * r.Ld[0] + q.N0[1] * r.Ld[1] + q.N0[2] * r.Ld[2]) : 0;
        r.thru = r.back > 0;
        r.shadow = casters[i].empty() ? 0 : 1; // 1: the shadow on the point is still to be looked for
        q.reach.push_back(r);
    }
}

// glassLight: the light on the bevel at that point where its slope is hu, hv
void COverlayLit::glassLight(GlassPoint& q, double hu, double hv, double rim, GlassLight& g) const
{
    const Lit3D& L = lit;
    const double* V = q.V;
    const double* N0 = q.N0;
    double A[3], B[3];
    for (int k = 0; k < 3; k++)
    {
        A[k] = q.A[k] + hu * q.la * N0[k];
        B[k] = q.B[k] + hv * q.lb * N0[k];
    }
    double N[3] = {A[1] * B[2] - A[2] * B[1], A[2] * B[0] - A[0] * B[2], A[0] * B[1] - A[1] * B[0]};
    const double nn = sqrt(N[0] * N[0] + N[1] * N[1] + N[2] * N[2]);
    for (int k = 0; k < 3; k++) N[k] = nn > 1e-12 ? N[k] / nn : N0[k];
    if (N[0] * V[0] + N[1] * V[1] + N[2] * V[2] < 0)
        for (int k = 0; k < 3; k++) N[k] = -N[k];
    // how far the bevel leans, and which way along the card
    const double tn = N[0] * N0[0] + N[1] * N0[1] + N[2] * N0[2];
    const double tilt = sqrt(max(0.0, 1 - tn * tn));
    double Nt[3], ntl = 0;
    if (L.mat.transmission > 0)
    {
        for (int k = 0; k < 3; k++) Nt[k] = N[k] - tn * N0[k];
        ntl = sqrt(Nt[0] * Nt[0] + Nt[1] * Nt[1] + Nt[2] * Nt[2]);
    }

    double dif[3] = {0, 0, 0}, spe[3] = {0, 0, 0}, th[3] = {0, 0, 0};
    for (size_t j = 0; j < q.reach.size(); j++)
    {
        GlassPoint::Reach& r = q.reach[j];
        const Light3D& l = lights[r.i];
        const double* Ld = r.Ld;
        const double nl = N[0] * Ld[0] + N[1] * Ld[1] + N[2] * Ld[2];
        if (nl <= 0 && !r.thru) continue;
        if (r.shadow == 1)
        {
            double Lp[3];
            for (int k = 0; k < 3; k++) Lp[k] = l.type == 2 ? q.P[k] - l.dir[k] * 1e5 : l.pos[k];
            r.att *= shadow(r.i, q.P, Lp);
            r.shadow = 2;
        }
        const double att = r.att;
        if (att <= 0) continue;
        if (nl > 0)
        {
            for (int k = 0; k < 3; k++) dif[k] += l.rgb[k] * nl * att;
            if (L.mat.specular > 0)
            {
                double H[3] = {Ld[0] + V[0], Ld[1] + V[1], Ld[2] + V[2]};
                const double hl = sqrt(H[0] * H[0] + H[1] * H[1] + H[2] * H[2]);
                if (hl > 1e-9)
                {
                    const double nh = (N[0] * H[0] + N[1] * H[1] + N[2] * H[2]) / hl;
                    if (nh > 0)
                    {
                        const double sp = pow(nh, shine) * att;
                        for (int k = 0; k < 3; k++) spe[k] += l.rgb[k] * sp;
                    }
                }
            }
        }
        if (r.thru)
        {
            // the light's way along the card, against the way the bevel leans there
            double lt[3];
            for (int k = 0; k < 3; k++) lt[k] = Ld[k] + r.back * N0[k];
            const double ltl = sqrt(lt[0] * lt[0] + lt[1] * lt[1] + lt[2] * lt[2]);
            const double cf = ltl > 1e-9 && ntl > 1e-9 ? (Nt[0] * lt[0] + Nt[1] * lt[1] + Nt[2] * lt[2]) / (ltl * ntl) : 0;
            const double kk = r.back * (0.6 + 2.5 * tilt * (0.5 + 0.5 * cf)) * att * L.mat.transmission;
            for (int k = 0; k < 3; k++) th[k] += l.rgb[k] * kk;
        }
    }
    const double t2r = rim * tilt * tilt;
    for (int k = 0; k < 3; k++)
    {
        g.body[k] = L.mat.ambient * q.amb[k] + 2 * L.mat.diffuse * dif[k];
        g.spec[k] = L.mat.specular * spe[k];
        g.rim[k] = t2r * (q.amb[k] + dif[k]);
        g.through[k] = th[k];
    }
    g.metal = L.mat.metal;
}
#pragma float_control(pop)

COverlayLit::COverlayLit(const COverlayLit& of)
    : lit(of.lit), lights(of.lights), casters(of.casters), left(of.left), bottom(of.bottom), shine(of.shine)
{
}

bool COverlayLit::shaded() const
{
    for (size_t i = 0; i < casters.size(); i++) if (!casters[i].empty()) return true;
    return false;
}

void COverlayLit::numbers(double card[30], std::vector<double>& lamps) const
{
    const Lit3D& L = lit;
    double* to = card;
    *to++ = left;
    *to++ = bottom;
    *to++ = shine;
    *to++ = L.cx;
    *to++ = L.cy;
    *to++ = L.zoom;
    *to++ = L.ortho;
    for (const float* v : { L.c, L.r, L.d, L.f, L.p0, L.n })
        for (int k = 0; k < 3; k++) *to++ = v[k];
    *to++ = L.mat.ambient;
    *to++ = L.mat.diffuse;
    *to++ = L.mat.specular;
    *to++ = L.mat.metal;
    *to++ = L.mat.transmission;
    lamps.assign(lights.size() * 16, 0);
    for (size_t i = 0; i < lights.size(); i++)
    {
        const Light3D& l = lights[i];
        const double v[] = { (double)l.type, (double)l.fall, l.pos[0], l.pos[1], l.pos[2], l.dir[0], l.dir[1], l.dir[2],
                             l.rgb[0], l.rgb[1], l.rgb[2], l.radius, l.distance, l.cosIn, l.cosOut };
        std::copy(v, v + 15, &lamps[i * 16]);
    }
}

bool COverlayLit::raySource(size_t i, double& u, double& v, double rgb[3]) const
{
    if (i >= lights.size()) return false;
    const Light3D& l = lights[i];
    if (l.type == 3) return false;
    double Q[3], zc;
    for (int k = 0; k < 3; k++) Q[k] = l.type == 2 ? lit.sc[k] - l.dir[k] * 1e5 : l.pos[k];
    if (!project(Q, u, v, zc)) return false;
    if (lit.lens != 4 && zc < 1) return false;
    for (int k = 0; k < 3; k++) rgb[k] = l.rgb[k];
    return true;
}

bool COverlayLit::rayNumbers(size_t i, int rows, float to[RayNumbers]) const
{
    if (lit.lens != 0 && lit.lens != 4) return false;
    const Lit3D& L = lit;
    const Light3D& l = lights[i];
    const double wide = L.lens == 4 ? L.ortho : L.zoom;
    const float* const n = L.n;
    double v[RayNumbers] = { (left - L.cx) / wide, (bottom - (rows - 1) - L.cy) / wide, 1 / wide, L.lens == 4 ? 1.0 : 0.0,
                             // the card's distance from the eye, along its normal
                             ((double)L.p0[0] - L.c[0]) * n[0] + ((double)L.p0[1] - L.c[1]) * n[1] + ((double)L.p0[2] - L.c[2]) * n[2],
                             (double)l.type, (double)l.fall, 0 };
    for (int k = 0; k < 3; k++)
    {
        v[8 + k] = L.f[k];
        v[11 + k] = L.r[k];
        v[14 + k] = L.d[k];
        v[17 + k] = n[k];
        v[20 + k] = (double)l.pos[k] - L.c[k];
        v[23 + k] = l.dir[k];
        v[26 + k] = l.rgb[2 - k]; // blue first
    }
    v[29] = l.rayRadius;
    v[30] = l.rayDistance;
    // (both in one, which is what a cone of light asks for)
    v[7] = l.cosIn;
    v[31] = l.cosOut;
    for (int k = 0; k < RayNumbers; k++) to[k] = (float)v[k];
    return true;
}
double COverlayLit::rayLight(size_t i, int x, int y) const
{
    if (i >= lights.size()) return 0;
    double P[3], V[3], N[3], Ld[3], att;
    at(left + x, bottom - y, P, V, N);
    Light3D l = lights[i]; // with the reach of its rays (\lfall's 4th and 5th values)
    l.radius = l.rayRadius;
    l.distance = l.rayDistance;
    if (!LightReach(l, P, Ld, att)) return 0;
    const double back = -(N[0] * Ld[0] + N[1] * Ld[1] + N[2] * Ld[2]);
    return back > 0 ? back * att : 0;
}

// The ordinary layer path, eight pixels at a time. Keep the order of the
// float operations in Part, including conversion after the Bayer offset.
template<int Shift>
static inline __m256i LayerChannel8(__m256i old, __m256 src, __m256 alpha, __m256 dither)
{
    const __m256i channel = _mm256_and_si256(_mm256_srli_epi32(old, Shift), _mm256_set1_epi32(255));
    const __m256 d = _mm256_cvtepi32_ps(channel);
    const __m256 s = _mm256_mul_ps(_mm256_min_ps(_mm256_max_ps(src, _mm256_setzero_ps()), _mm256_set1_ps(1)),
                                   _mm256_set1_ps(255));
    const __m256 o = _mm256_add_ps(d, _mm256_mul_ps(_mm256_sub_ps(s, d), alpha));
    return _mm256_slli_epi32(_mm256_cvttps_epi32(_mm256_add_ps(o, dither)), Shift);
}

static __declspec(noinline) int LayerPlain8(DWORD* dst, int x, int y, int i, int count,
                                          const float* const c[4], float opacity)
{
    const float* b = s_bayer4[y & 3];
    const __m128 pattern = _mm_setr_ps(b[x & 3], b[(x+1) & 3], b[(x+2) & 3], b[(x+3) & 3]);
    const __m256 dither = _mm256_insertf128_ps(_mm256_castps128_ps256(pattern), pattern, 1);
    const __m256 zero = _mm256_setzero_ps(), one = _mm256_set1_ps(1), fade = _mm256_set1_ps(opacity);
    const int n = count & ~7;
    for (int j = i; j < i+n; j += 8)
    {
        const __m256 a = _mm256_loadu_ps(c[3]+j);
        const __m256 live = _mm256_cmp_ps(a, zero, _CMP_GT_OQ);
        const int bits = _mm256_movemask_ps(live);
        if (!bits) continue;
        const __m256 alpha = _mm256_and_ps(live, _mm256_mul_ps(_mm256_min_ps(a, one), fade));
        const __m256i old = _mm256_loadu_si256((const __m256i*)(dst+j));
        // Native presets may leave RGB unspecified on transparent pixels.
        const __m256i m = _mm256_castps_si256(live);
        const __m256 r = bits == 255 ? _mm256_loadu_ps(c[0]+j) : _mm256_maskload_ps(c[0]+j, m);
        const __m256 g = bits == 255 ? _mm256_loadu_ps(c[1]+j) : _mm256_maskload_ps(c[1]+j, m);
        const __m256 u = bits == 255 ? _mm256_loadu_ps(c[2]+j) : _mm256_maskload_ps(c[2]+j, m);
        const __m256i rgb = _mm256_or_si256(LayerChannel8<16>(old,r,alpha,dither),
            _mm256_or_si256(LayerChannel8<8>(old,g,alpha,dither),LayerChannel8<0>(old,u,alpha,dither)));
        const __m256i left = LayerChannel8<24>(old,zero,alpha,dither);
        _mm256_storeu_si256((__m256i*)(dst+j), _mm256_or_si256(rgb,left));
    }
    _mm256_zeroupper();
    return n;
}

// takes the layer's pixels from the engine, on several threads
class LayerRows : public vsfm::made::Rows
{
public:
    SubPicDesc& spd;
#ifdef VMOD_CSRI
    vmod::FrameBackup* backup = nullptr;
#endif
    DWORD* staged = NULL;
    const CRect* clips;
    int nclips;
    BYTE* mask;
    MOD_MOVEVC mod_vc;
    CRect at;            // the pixels asked for
    MOD_BLEND mode;
    float opacity, light;
    bool isolated, share, film; // film: its colours are made from the picture's own
    // the HDR passes, with colours made from the video's: the same over a black video (KeptRows, of `at`), or NULL. The
    // rest of them is the video's light, which stays as it is
    const unsigned short* bare;
    const MOD_GRADIENT* matte; // with the line's \mask(name), or NULL
    bool held;                 // which goes over what is behind it (DrawHeld)
    MatteDepth* deep;          // as in NoteDepth, or NULL
    int id;

    LayerRows(SubPicDesc& s, const MOD_MOVEVC& m) : spd(s), mod_vc(m), bare(NULL), matte(NULL), held(false), deep(NULL), id(0) {}
#ifdef MADE_NATIVE_GRID
    float dither[4][4];
    // Where the GPU can do all that Part() does (tools/formulas/formula.comp): the layer lies on the picture or adds
    // light to it, and nothing else has a say in it
    bool Plain(int x, int y, int w, int h, vsfm::made::Under& under) override
    {
        const bool plain = mode == BLEND_NORMAL || (!isolated && (mode == BLEND_ADD || mode == BLEND_SCREEN));
        if (!plain || mask || mod_vc.feather || matte || held || deep || bare || (share && (film || mode != BLEND_NORMAL)) || nclips != 1
            || x < 0 || y < 0 || x + w > spd.w || y + h > spd.h || spd.pitch % 4) return false;
        const CRect clip = CRect(x, y, x + w, y + h) & clips[0];
        if (clip.IsRectEmpty()) return false;
        under.bits = (const unsigned int*)((const char*)spd.bits + (ptrdiff_t)spd.pitch * y) + x;
        under.pitch = spd.pitch / 4;
        under.opacity = opacity;
        under.light = light < 0 ? 1.0f : light;
        under.mix = mode == BLEND_NORMAL ? 0 : mode == BLEND_ADD ? 1 : 2;
        under.clip[0] = clip.left - x;
        under.clip[1] = clip.top - y;
        under.clip[2] = clip.right - x;
        under.clip[3] = clip.bottom - y;
        for (int r = 0; r < 4; r++) for (int c = 0; c < 4; c++) dither[r][c] = s_bayer4[(y + r) & 3][(x + c) & 3];
        under.dither = dither;
        return true;
    }
    unsigned int* Row(int x, int y) override
    {
#ifdef VMOD_CSRI
        if (backup) backup->SaveRow(y, x, at.right);
#endif
        if (staged) return (unsigned int*)staged + (size_t)(y - at.top) * at.Width() + (x - at.left);
        return (unsigned int*)((char*)spd.bits + (ptrdiff_t)spd.pitch * y) + x;
    }
#endif
#if defined(__EMSCRIPTEN__) && defined(VMOD_ACCEL)
    // Only the plain source-over branch has a complete description in
    // the WebGPU grid shader. Keep clipping, mattes and HDR on this path.
    bool Target(int x, int y, int w, int h, vsfm::made::WebTarget& target) override
    {
        if(staged || mode != BLEND_NORMAL || mask || mod_vc.feather || matte || held || deep ||
           bare || film || (light >= 0 && light != 1) || nclips != 1 ||
           clips[0].left > x || clips[0].right < x + w || clips[0].top > y || clips[0].bottom < y + h ||
           x < 0 || y < 0 || x + w > spd.w || y + h > spd.h || spd.pitch < 4 * spd.w || spd.pitch % 4) return false;
        target.pixels = (unsigned int*)((BYTE*)spd.bits + (size_t)y * spd.pitch) + x;
        target.pitch = (unsigned)spd.pitch / 4;
        target.opacity = opacity;
        target.dither = s_bayer4;
        return true;
    }
    void Blank(int x, int y, int n) override
    {
        if(!staged) return;
        const DWORD* src = (const DWORD*)((const char*)spd.bits + (ptrdiff_t)spd.pitch * y) + x;
        memcpy(staged + (size_t)(y - at.top) * at.Width() + (x - at.left), src, (size_t)n * sizeof(DWORD));
    }
#endif
    void Run(int x, int y, int n, const float* const c[4]) override
    {
        DWORD* dst = (DWORD*)((char*)spd.bits + (ptrdiff_t)spd.pitch * y) + x;
#ifdef VMOD_CSRI
        if(backup) backup->SaveRow(y,x,x+n);
#endif
        if(staged)
        {
            // PaintLayer visits each run exactly once. Keep even the pixels which
            // a clip excludes, so the complete rectangle can be written back.
            DWORD* const out = staged + (size_t)(y - at.top) * at.Width() + (x - at.left);
            memcpy(out, dst, (size_t)n * sizeof(DWORD));
            dst = out;
        }
        for (int k = 0; k < nclips; k++)
            if (y >= clips[k].top && y < clips[k].bottom)
                Part(dst, max(x, clips[k].left), min(x + n, clips[k].right), x, y, c);
    }

private:
    void Part(DWORD* dst, int x0, int x1, int x, int y, const float* const c[4])
    {
        // what lies on the picture or adds light to it: in floats, with a dither, as a faint glow has more steps than 8 bits
        const bool plain = mode == BLEND_NORMAL || (!isolated && (mode == BLEND_ADD || mode == BLEND_SCREEN));
        const bool laid = mode == BLEND_NORMAL && !(share && film); // over the picture as it is
        const float k = light < 0 ? 1.0f : light;
        const __m128 none = _mm_setzero_ps(), one = _mm_set1_ps(1), full = _mm_set_ps(0, 255, 255, 255);
        const __m128i zero = _mm_setzero_si128();
        for (int X = x0; X < x1; X++)
        {
            const int i = X - x;
            float a = c[3][i];
            if (!(a > 0)) continue;
            a = (a < 1 ? a : 1) * opacity;
            int cover = kCovered;
            if (mask || mod_vc.feather)
            {
                cover = mod_vc.GetAlphaValue(X - at.left, at.bottom - y);
                if (!cover) continue;
            }
            else if (x1-X >= 8 && mode == BLEND_NORMAL && !matte && !deep && !bare && !(share && film)
                     && k == 1 && vsfm::HasAVX2())
            {
                X += LayerPlain8(dst, X, y, i, x1-X, c, opacity) - 1;
                continue;
            }
            // held: with what is behind the matte, and the matte's own pixels over that again; or onto the matte's cards
            DWORD* px = &dst[i];
            DWORD behind;
            MatteHold hold;
            hold.left = 1;
            if (held && matte->matteChan != MOD_GRADIENT::Front)
            {
                a *= cover * (1.0f / kCovered);
                Onto(dst[i], X, y, a, _mm_set_ps(0, c[0][i], c[1][i], c[2][i]), laid, bare ? &bare[((size_t)at.Width() * (y - at.top) + (X - at.left)) * 4] : NULL, c[3][i], k);
                continue;
            }
            if (held)
            {
                matte->matteHold(X, y, hold);
                if (!(hold.left > 0)) continue;
                if (hold.left < 1 && !laid)
                {
                    behind = hold.Behind(dst[i]);
                    px = &behind;
                }
            }
            __m128 tint = one; // what the matte leaves of the colours
            if (matte && !held)
            {
                double t[3];
                if (matte->groupMatte(X, y, t)) tint = _mm_set_ps(0, (float)t[0], (float)t[1], (float)t[2]);
                else if (!((a *= (float)t[0]) > 0)) continue;
            }
            __m128 s = _mm_min_ps(_mm_max_ps(_mm_set_ps(0, c[0][i], c[1][i], c[2][i]), none), one);
            if (!plain)
            {
                s = _mm_mul_ps(s, tint);
                const __m128i q = _mm_cvttps_epi32(_mm_add_ps(_mm_mul_ps(s, full), _mm_set1_ps(0.5f)));
                const DWORD rgb = (DWORD)_mm_cvtsi128_si32(_mm_packus_epi16(_mm_packs_epi32(q, q), zero));
                Mix(px, (rgb & 0xffffff) | (DWORD)(a * 255 + 0.5f) << 24, (BYTE)cover);
                if (px != &dst[i]) dst[i] = hold.Join(*px);
                if (deep) Note(X, y, a * cover * (1.0f / kCovered), hold.left, _mm_mul_ps(s, full), dst[i]);
                continue;
            }
            a *= cover * (1.0f / kCovered);
            // the channels blue, green, red and the transparency left, which goes to 0
            const __m128 d = _mm_cvtepi32_ps(_mm_unpacklo_epi16(_mm_unpacklo_epi8(_mm_cvtsi32_si128(*px), zero), zero));
            if (bare)
            {
                const unsigned short* const b = &bare[((size_t)at.Width() * (y - at.top) + (X - at.left)) * 4];
                const float q = (1 - k) / (65535 * min(c[3][i], 1.0f));
                s = _mm_max_ps(_mm_sub_ps(s, _mm_mul_ps(_mm_set_ps(0, b[0], b[1], b[2]), _mm_set1_ps(q))), none);
                s = _mm_mul_ps(_mm_min_ps(s, one), full);
            }
            else s = _mm_mul_ps(_mm_mul_ps(s, full), _mm_set1_ps(k));
            s = _mm_mul_ps(s, tint);
            if (held && laid)
            {
                float c[4];
                _mm_storeu_ps(c, s);
                dst[i] = hold.Under(dst[i], a, c, s_bayer4[y & 3][X & 3]);
                if (deep) Note(X, y, a, hold.left, s, dst[i]);
                continue;
            }
            const __m128 light = s;
            if (mode == BLEND_ADD) s = _mm_min_ps(_mm_add_ps(s, d), full);
            else if (mode == BLEND_SCREEN)
                s = _mm_sub_ps(full, _mm_mul_ps(_mm_mul_ps(_mm_sub_ps(full, s), _mm_sub_ps(full, d)), _mm_set_ps(0, 1.0f / 255, 1.0f / 255, 1.0f / 255)));
            const __m128 o = _mm_add_ps(_mm_add_ps(d, _mm_mul_ps(_mm_sub_ps(s, d), _mm_set1_ps(a))), _mm_set1_ps(s_bayer4[y & 3][X & 3]));
            const __m128i q = _mm_cvttps_epi32(o);
            const DWORD was = *px;
            *px = (DWORD)_mm_cvtsi128_si32(_mm_packus_epi16(_mm_packs_epi32(q, q), zero));
            if (share && (mode != BLEND_NORMAL || film))
            {
                const __m128i sq = _mm_cvttps_epi32(_mm_add_ps(s, _mm_set1_ps(0.5f)));
                *px = (*px & 0xffffff)
                    | shareAlpha(was, (DWORD)_mm_cvtsi128_si32(_mm_packus_epi16(_mm_packs_epi32(sq, sq), zero)), (DWORD)(a * 255 + 0.5f));
            }
            if (px != &dst[i]) dst[i] = hold.Join(*px);
            if (deep) Note(X, y, a, hold.left, light, dst[i]);
        }
    }
    // a pixel of a layer that goes onto the cards of its matte (behind, z)
    void Onto(DWORD& d, int X, int y, float a, __m128 colour, bool laid, const unsigned short* video, float own, float k)
    {
        MatteOnto onto;
        if (!matte->matteOnto(X, y, onto)) return;
        const __m128 none = _mm_setzero_ps(), one = _mm_set1_ps(1), full = _mm_set_ps(0, 255, 255, 255);
        __m128 s = _mm_min_ps(_mm_max_ps(colour, none), one);
        if (video)
        {
            const float q = (1 - k) / (65535 * min(own, 1.0f));
            s = _mm_min_ps(_mm_max_ps(_mm_sub_ps(s, _mm_mul_ps(_mm_set_ps(0, video[0], video[1], video[2]), _mm_set1_ps(q))), none), one);
        }
        else if (mode == BLEND_NORMAL || mode == BLEND_ADD || mode == BLEND_SCREEN) s = _mm_mul_ps(s, _mm_set1_ps(k));
        float c[4];
        _mm_storeu_ps(c, _mm_mul_ps(s, full));
        const float up = s_bayer4[y & 3][X & 3];
        if (laid) d = onto.Laid(d, a, c, up);
        else
        {
            float beside[4], on[2][4];
            onto.Part(d, beside, on);
            for (int n = 0; n < 2; n++)
            {
                if (!(onto.share[n] > 0) || !(onto.level[n] > 0)) continue;
                DWORD card = onto.Card(on[n], n);
                FineMix(card, c, a * onto.level[n], up, mode, isolated && mode != BLEND_NORMAL, share && (mode != BLEND_NORMAL || film), light);
                onto.Set(on[n], n, card);
            }
            d = MatteOnto::Whole(beside, on);
        }
        if (deep) deep->Put(X, y, id, a * onto.Seen(), a, c, d);
    }
    // left: how much of it a matte in front has left
    void Note(int X, int y, float a, float left, __m128 colour, DWORD now)
    {
        float c[4];
        _mm_storeu_ps(c, colour);
        deep->Put(X, y, id, a * left, a, c, now);
    }
    void Mix(DWORD* d, DWORD colour, BYTE cover)
    {
        const DWORD a = Of255(cover * (colour >> 24));
        if (isolated) groupAtop(d, colour & 0xffffff, a, mode, light);
        else
        {
            const DWORD b = passLight(*d, blendMixColor(d, &colour, mode), mode, light);
            const DWORD left = share && modeOnly(mode) ? shareAlpha(*d, b, a) : 0;
            *d = ColourOver(*d, b, a);
            if (share && modeOnly(mode)) *d = (*d & 0xffffff) | left;
        }
    }
};

// keeps the layer's pixels: red, green and blue times the opacity, and the opacity, 65535 the most
class KeptRows : public vsfm::made::Rows
{
public:
    std::vector<unsigned short> to;
    CRect at;
    KeptRows(const CRect& r) : to((size_t)4 * r.Width() * r.Height()), at(r) {}
    void Run(int x, int y, int n, const float* const c[4])
    {
        unsigned short* const d = &to[((size_t)at.Width() * (y - at.top) + (x - at.left)) * 4];
        for (int i = 0; i < n; i++)
        {
            const float a = c[3][i] > 0 ? min(c[3][i], 1.0f) : 0;
            for (int k = 0; k < 3; k++) d[4 * i + k] = (unsigned short)(min(max(c[k][i], 0.0f), 1.0f) * a * 65535 + 0.5f);
            d[4 * i + 3] = (unsigned short)(a * 65535 + 0.5f);
        }
    }
};

// a layer's pixels in four planes of floats, its colours times its opacity
class PlaneRows : public vsfm::made::Rows
{
public:
    float* plane[4];
    int left, top, width;
    void Run(int x, int y, int n, const float* const c[4])
    {
        const size_t at = (size_t)width * (y - top) + (x - left);
        for (int i = 0; i < n; i++)
        {
            const float a = c[3][i] > 0 ? min(c[3][i], 1.0f) : 0;
            for (int k = 0; k < 3; k++) plane[k][at + i] = min(max(c[k][i], 0.0f), 1.0f) * a;
            plane[3][at + i] = a;
        }
    }
};

// \dof and \shutter: the layer as it comes through the lens and the moves of the word `lens`, painted at `at`, into `to`.
// onCard: a matte that lies on the card, or NULL. False: the tag has a mistake
static bool KeepSoft(const vsfm::made::Use& use, const vsfm::made::Scene& scene, const vsfm::made::Word& word, const Rasterizer& lens,
                     CPoint at, KeptRows& to, const MOD_GRADIENT* onCard)
{
    int w, h, X, Y, box[4], across, down;
    lens.Coverage(at.x, at.y, w, h, X, Y);
    vsfm::made::LayerArea(use, scene, word, box);
    const CRect& r = to.at;
    lens.SoftReach(r.Width(), r.Height(), r.left - X, r.top - Y, across, down);
    const CRect t(r.left - across, r.top - down, r.right + across, r.bottom + down);
    const CRect s = t & CRect(box[0], box[1], box[2], box[3]);
    const int W = t.Width(), H = t.Height();
    const size_t n = (size_t)W * H;
    if ((double)W * H > vsfm::kMostPixels) return false;
    const vsfm::BigHeld store = { vsfm::BigAlloc(n * 4 * sizeof(float)) };
    if (!store.p) throw std::bad_alloc();
    PlaneRows rows;
    rows.left = t.left;
    rows.top = t.top;
    rows.width = W;
    for (int k = 0; k < 4; k++) rows.plane[k] = (float*)store.p + n * k;
    vsfm::ParallelRows(H, W, [&](int r0, int r1)
    {
        for (int k = 0; k < 4; k++) memset(rows.plane[k] + (size_t)W * r0, 0, (size_t)W * (r1 - r0) * sizeof(float));
    }, 32, 65536);
    if (s.IsRectEmpty()) return true;
    if (!vsfm::made::PaintLayer(use, scene, word, s.left, s.top, s.Width(), s.Height(), rows)) return false;
    if (onCard)
        vsfm::ParallelRows(s.Height(), s.Width(), [&](int r0, int r1)
        {
            for (int y = s.top + r0; y < s.top + r1; y++)
                for (int x = s.left; x < s.right; x++)
                {
                    const size_t p = (size_t)W * (y - t.top) + (x - t.left);
                    if (!(rows.plane[3][p] > 0)) continue;
                    double m[3];
                    const bool each = onCard->groupMatte(x, y, m);
                    for (int k = 0; k < (each ? 3 : 4); k++) rows.plane[k][p] *= (float)m[each ? k : 0];
                }
        }, 4, 2048);
    if (!lens.Soften(rows.plane, 4, W, H, t.left - X, t.top - Y)) throw std::bad_alloc();
    const float gain = lens.SoftGain();
    vsfm::ParallelRows(r.Height(), r.Width(), [&](int r0, int r1)
    {
        for (int y = r0; y < r1; y++)
        {
            const size_t row = (size_t)W * (y + r.top - t.top) + (r.left - t.left);
            unsigned short* const d = &to.to[(size_t)4 * r.Width() * y];
            for (int x = 0; x < r.Width(); x++)
            {
                const float a = rows.plane[3][row + x], g = a * gain > 1 ? 1 / a : gain; // (not more than whole)
                for (int k = 0; k < 4; k++)
                    d[4 * x + k] = a > 0.00001f ? (unsigned short)(min(max(rows.plane[k][row + x] * g, 0.0f), 1.0f) * 65535 + 0.5f) : 0;
            }
        }
    }, 16, 16384);
    return true;
}

// a layer that reads a video that is not at hand (Scene::late), from what it makes of a black and of a white one
static void LateLayer(SubPicDesc& spd, const vsfm::made::Use& use, const vsfm::made::Scene& scene, const vsfm::made::Word& word,
                      const LayerRows& to, const Rasterizer* lens, CPoint at, const MOD_GRADIENT* onCard)
{
    const CRect r = to.at;
    const unsigned int dark = 0xff000000, light = 0xffffffff;
    KeptRows black(r), white(r);
    if (lens)
    {
        if (!KeepSoft(use, scene.Over(dark), word, *lens, at, black, onCard) || !KeepSoft(use, scene.Over(light), word, *lens, at, white, onCard)) return;
    }
    else if (!vsfm::made::PaintLayer(use, scene.Over(dark), word, r.left, r.top, r.Width(), r.Height(), black)
        || !vsfm::made::PaintLayer(use, scene.Over(light), word, r.left, r.top, r.Width(), r.Height(), white))
        return;
    volatile LONG shown = 0;
    const float unit = 1 / 65535.0f, lit = to.light < 0 ? 1.0f : to.light;
    vsfm::ParallelRows(r.Height(), r.Width(), [&](int r0, int r1)
    {
        MOD_MOVEVC vc = to.mod_vc;
        int s = 0;
        for (int y = r.top + r0; y < r.top + r1; y++)
        {
            DWORD* const dst = (DWORD*)((char*)spd.bits + (ptrdiff_t)spd.pitch * y);
            for (int q = 0; q < to.nclips; q++)
            {
                if (y < to.clips[q].top || y >= to.clips[q].bottom) continue;
                for (int x = to.clips[q].left; x < to.clips[q].right; x++)
                {
                    const size_t i = ((size_t)r.Width() * (y - r.top) + (x - r.left)) * 4;
                    const unsigned short* const d = &black.to[i];
                    const unsigned short* const l = &white.to[i];
                    if (!(d[3] | l[3])) continue;
                    float a = to.opacity, add[4], takes[3];
                    if (to.mask || vc.feather) a *= vc.GetAlphaValue(x - r.left, r.bottom - y) * (1.0f / kCovered);
                    if (!(a > 0)) continue;
                    const int most = max(d[3], l[3]);
                    add[3] = most * unit;
                    for (int k = 0; k < 3; k++)
                    {
                        add[k] = d[2 - k] * unit * lit;
                        takes[k] = (most - l[3] + l[2 - k] - d[2 - k]) * unit;
                    }
                    s |= lateShows(takes);
                    if (to.matte)
                    {
                        double t[3];
                        if (to.matte->groupMatte(x, y, t))
                            for (int k = 0; k < 3; k++)
                            {
                                add[k] *= (float)t[2 - k];
                                takes[k] *= (float)t[2 - k];
                            }
                        else if (!((a *= (float)t[0]) > 0)) continue;
                    }
                    dst[x] = overLate(dst[x], dst[x], add, takes, a, to.isolated, 0.5f); // (nothing of the line is under it that it does not show)
                    if (to.deep && add[3] > 0)
                    {
                        float c[3];
                        for (int k = 0; k < 3; k++) c[k] = add[k] / add[3] * 255;
                        to.deep->Put(x, y, to.id, a * add[3], a * add[3], c, dst[x]);
                    }
                }
            }
        }
        if (s) InterlockedOr(&shown, s);
    }, 4, 8192);
    if (shown)
    {
        use.tag->NoteOnFilm(shown);
        NotePictureRead(true);
    }
}

// the pixels that were kept, onto what `to` draws on
static void GiveKept(const KeptRows& kept, LayerRows& to)
{
    const CRect r = kept.at;
    vsfm::ParallelRows(r.Height(), r.Width(), [&](int r0, int r1)
    {
        float c[4][256];
        const float* const all[4] = { c[0], c[1], c[2], c[3] };
        for (int y = r0; y < r1; y++)
            for (int x = 0; x < r.Width(); x += 256)
            {
                const int n = min(256, r.Width() - x);
                const unsigned short* const d = &kept.to[((size_t)r.Width() * y + x) * 4];
                for (int i = 0; i < n; i++)
                {
                    const float by = d[4 * i + 3] ? 1.0f / d[4 * i + 3] : 0;
                    for (int k = 0; k < 3; k++) c[k][i] = d[4 * i + k] * by;
                    c[3][i] = d[4 * i + 3] * (1 / 65535.0f);
                }
                to.Run(r.left + x, r.top + y, n, all);
            }
    }, 8, 16384);
}

CRect DrawMadeLayer(SubPicDesc& spd, const vsfm::made::Use& use, const vsfm::made::Scene& scene, const vsfm::made::Word& word,
                    const CRect* clips, int nclips, BYTE* pAlphaMask, const MOD_MOVEVC& mod_vc, MOD_BLEND mode, int fade, float light,
                    const MOD_GRADIENT* matte, const Rasterizer* lens, CPoint at)
{
#if VSFM_WEB_CANVAS
    // (what reads or knows more of the picture than where it lies on it is drawn at once, after what waits)
    DrawList* wait = DrawList::Current();
    if (wait && ((matte && matte->matteChan >= MOD_GRADIENT::Front) || light >= 0 || scene.late || use.tag->Reads(vsfm::made::pVideo) || Rasterizer::DepthOf(spd.bits) || mod_vc.tiles))
    {
        wait->WorkOff(DrawList::Layers);
        wait = NULL;
    }
    if (!wait)
#endif
    DrawGlows();
    if (light == 0 && (mode == BLEND_ADD || mode == BLEND_SCREEN)) return CRect(0, 0, 0, 0); // adds nothing
    int box[4];
    vsfm::made::LayerArea(use, scene, word, box);
    CRect seen(0, 0, 0, 0);
    for (int k = 0; k < nclips; k++) seen |= clips[k] & CRect(0, 0, spd.w, spd.h);
    CRect r(box[0], box[1], box[2], box[3]);
    const Lit3D* const lens3d = lens && lens->mLit.geo ? &lens->mLit : NULL; // the card the line is
    if (lens && !lens->Softens()) lens = NULL;
#if VSFM_WEB_CANVAS
    // Its pixels wait in the list for the pieces before them, and go to the GPU with those
    if (wait)
    {
        if (lens)
        {
            int w, h, x, y, across, down;
            lens->Coverage(at.x, at.y, w, h, x, y);
            lens->SoftReach(r.Width(), r.Height(), r.left - x, r.top - y, across, down);
            r.InflateRect(across, down);
        }
        r &= seen;
        if (r.IsRectEmpty() || fade >= 255) return CRect(0, 0, 0, 0);
        const std::shared_ptr<KeptRows> kept = std::make_shared<KeptRows>(r);
        const MOD_GRADIENT* const onCard = lens && matte && matte->matteCard && matte->matteOwn && matte->matteChan <= 5 ? matte : NULL;
        if (lens ? !KeepSoft(use, scene, word, *lens, at, *kept, onCard)
                 : !vsfm::made::PaintLayer(use, scene, word, r.left, r.top, r.Width(), r.Height(), *kept)) return CRect(0, 0, 0, 0);
        if (matte && !onCard)
            vsfm::ParallelRows(r.Height(), r.Width(), [&](int r0, int r1)
            {
                for (int y = r0; y < r1; y++)
                    for (int x = 0; x < r.Width(); x++)
                    {
                        unsigned short* const d = &kept->to[4 * ((size_t)r.Width() * y + x)];
                        if (!d[3]) continue;
                        double t[3];
                        const bool each = matte->groupMatte(r.left + x, r.top + y, t);
                        for (int k = 0; k < 4; k++)
                        {
                            const double by = !each ? t[0] : k < 3 ? t[k] : 1;
                            if (by < 1) d[k] = by > 0 ? (unsigned short)(d[k] * by + 0.5) : 0;
                        }
                    }
            }, 4, 4096);
        const bool one = nclips == 1 && (clips[0] & r) == r;
        if (!one || pAlphaMask || mod_vc.feather)
        {
            MOD_MOVEVC vc = mod_vc;
            vc.hfull = r.Height();
            vc.curpos = r.TopLeft();
            vc.alphamask = pAlphaMask ? pAlphaMask + (ptrdiff_t)spd.w * r.top + r.left : NULL;
            for (int y = r.top; y < r.bottom; y++)
                for (int x = r.left; x < r.right; x++)
                {
                    unsigned short* const d = &kept->to[4 * ((size_t)r.Width() * (y - r.top) + x - r.left)];
                    if (!d[3]) continue;
                    bool in = false;
                    for (int k = 0; k < nclips && !in; k++) in = x >= clips[k].left && x < clips[k].right && y >= clips[k].top && y < clips[k].bottom;
                    const int cover = !in ? 0 : pAlphaMask || vc.feather ? vc.GetAlphaValue(x - r.left, r.bottom - y) : kCovered;
                    if (cover < kCovered) for (int k = 0; k < 4; k++) d[k] = (unsigned short)(d[k] * (cover * (1.0f / kCovered)) + 0.5f);
                }
        }
        const float opacity = (255 - fade) * (1.0f / 255);
        const bool share = BlendShare();
        const SubPicDesc onto = spd;
        wait->Then([=]()
        {
            SubPicDesc back = onto;
            LayerRows to(back, MOD_MOVEVC());
            to.clips = &kept->at;
            to.nclips = 1;
            to.mask = NULL;
            to.at = r;
            to.mode = mode;
            to.opacity = opacity;
            to.light = -1;
            to.isolated = s_isolated;
            to.share = share;
            to.film = false;
            if (mode != BLEND_NORMAL) NotePictureRead();
            GiveKept(*kept, to);
        }, [=](vsfm::gpu::CanvasHost& canvas) { return canvas.AddPainted(onto, r, kept->to.data(), mode, opacity, share); }, &onto);
        return r;
    }
#endif
    if (lens)
    {
        int w, h, x, y, across, down;
        lens->Coverage(at.x, at.y, w, h, x, y);
        lens->SoftReach(r.Width(), r.Height(), r.left - x, r.top - y, across, down);
        r.InflateRect(across, down);
    }
    r &= seen;
    if (r.IsRectEmpty() || fade >= 255) return CRect(0, 0, 0, 0);
    if (mod_vc.tiles) mod_vc.tiles->Save(r);
    if (mode != BLEND_NORMAL) NotePictureRead();
    LayerRows to(spd, mod_vc);
    std::vector<CRect> inside(nclips);
    for (int k = 0; k < nclips; k++) inside[k] = clips[k] & r;
    to.clips = inside.data();
    to.nclips = nclips;
    to.mask = pAlphaMask;
    to.at = r;
    to.mod_vc.hfull = r.Height();
    to.mod_vc.curpos = r.TopLeft();
    to.mod_vc.alphamask = pAlphaMask ? pAlphaMask + (ptrdiff_t)spd.w * r.top + r.left : NULL;
    to.mode = mode;
    to.opacity = (255 - fade) * (1.0f / 255);
    to.light = light;
    to.isolated = s_isolated;
    to.share = BlendShare();
    to.film = use.tag->Reads(vsfm::made::pVideo);
    // the matte that is on the card goes through the lens with the layer
    const MOD_GRADIENT* const onCard = lens && matte && matte->matteCard && matte->matteOwn && matte->matteChan <= 5 ? matte : NULL;
    to.matte = onCard ? NULL : matte;
    to.held = matte && matte->matteChan >= MOD_GRADIENT::Front && matte->matteUnder && matte->matteDepth
              && !(scene.late && to.film && mode == BLEND_NORMAL);
    to.deep = Rasterizer::DepthOf(spd.bits);
    if (to.deep) to.id = to.deep->Add(lens3d ? CardPlane(*lens3d) : CardPlane());
    if (scene.late && to.film && mode == BLEND_NORMAL)
    {
#ifdef VMOD_CSRI
        spd.Preserve(r);
#endif
        LateLayer(spd, use, scene, word, to, lens, at, onCard);
        return r;
    }
#ifdef VMOD_CSRI
    // PaintLayer owns complete rows. Native presets such as a caption
    // plate can leave most of their bounding box untouched. Staged video
    // reads still copy the entire result back after painting.
    if(!lens && to.film && scene.video == (const unsigned int*)spd.bits) spd.Preserve(r);
    else if(spd.backup && spd.backup->Prepare(spd.bits)) to.backup = spd.backup;
#endif
    const bool passed = light >= 0 && to.film && scene.video && mode == BLEND_NORMAL;
    KeptRows bare(passed ? r : CRect(0, 0, 0, 0));
    const unsigned int dark = 0xff000000;
    if (passed && (lens ? KeepSoft(use, scene.Over(dark), word, *lens, at, bare, onCard)
                        : vsfm::made::PaintLayer(use, scene.Over(dark), word, r.left, r.top, r.Width(), r.Height(), bare)))
        to.bare = &bare.to[0];
    if (lens)
    {
        KeptRows kept(r);
        if (!KeepSoft(use, scene, word, *lens, at, kept, onCard)) return CRect(0, 0, 0, 0);
        GiveKept(kept, to);
        return r;
    }
    // If video() reads the actual destination, keep it immutable until every
    // worker has finished. Coordinates and samples still span the entire frame.
    std::unique_ptr<DWORD, decltype(&vsfm::BigFree)> stage(nullptr, &vsfm::BigFree);
    if(to.film && scene.video == (const unsigned int*)spd.bits)
    {
        const size_t count = (size_t)r.Width() * r.Height();
        if(count > (size_t)-1 / sizeof(DWORD)) throw std::bad_alloc();
        stage.reset((DWORD*)vsfm::BigAlloc(count * sizeof(DWORD)));
        if(!stage) throw std::bad_alloc();
        to.staged = stage.get();
    }
    if(vsfm::made::PaintLayer(use, scene, word, r.left, r.top, r.Width(), r.Height(), to) && stage)
        vsfm::ParallelRows(r.Height(), r.Width(), [&](int y0, int y1)
        {
            for(int y = y0; y < y1; y++)
                memcpy((DWORD*)((BYTE*)spd.bits + (ptrdiff_t)(y + r.top) * spd.pitch) + r.left,
                       stage.get() + (size_t)y * r.Width(), (size_t)r.Width() * sizeof(DWORD));
        }, 32, 131072);
    return r;
}
#endif
