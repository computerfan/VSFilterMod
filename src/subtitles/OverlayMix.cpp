
#include "stdafx.h"
#include "OverlayMix.h"
#include <math.h>
#include <vector>

// \group: set while the lines of a group are drawn into the group's own buffer (see groupAtop)
static __declspec(thread) bool s_isolated = false;
void SetBlendIsolated(bool on) { s_isolated = on; }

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
static __forceinline void groupAtop(DWORD* dst, DWORD color, DWORD alpha, MOD_BLEND mode)
{
    const DWORD ab = groupCover(*dst);
    if (ab == 0 || alpha == 0)
        return;
    DWORD cb = groupUnpremultiply(*dst, ab);
    const DWORD b = blendMixColor(&cb, &color, mode);
    DWORD out = *dst & 0xff000000;
    for (int k = 0; k < 24; k += 8)
    {
        const int d = (*dst >> k) & 0xff, x = (int)(((b >> k) & 0xff) * ab / 255);
        out |= (DWORD)(d + (x - d) * (int)alpha / 255) << k;
    }
    *dst = out;
}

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
        groupAtop(dst, color, ((alpha * (color >> 24)) >> 6) & 0xff, mod_blendMode);
        return;
    }
    DWORD a = ((alpha * (color >> 24)) >> 6) & 0xff;
    DWORD ia = 256 - a;
    a += 1;

    DWORD blendColor = blendMixColor(dst, &color, mod_blendMode);

    *dst = ((((*dst & 0x00ff00ff) * ia + (blendColor & 0x00ff00ff) * a) & 0xff00ff00) >> 8)
        | ((((*dst & 0x0000ff00) * ia + (blendColor & 0x0000ff00) * a) & 0x00ff0000) >> 8)
        | ((((*dst >> 8) & 0x00ff0000) * ia) & 0xff000000);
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

// Draw
void COverlayMixer::Draw(bool Body)
{
    int h = Info->h;

    byte* s = Info->s;
    DWORD* dst = Info->dst;
    int gran = (Info->sw[1] == 0xffffffff) ? Info->w : min(Info->sw[3] + 1 - Info->xo, Info->w);

    // a pixel with no coverage leaves dst as it is, so its colour (a noise field can be costly) is not asked for
    if (Body)
    {
        while (h--)
        {
            for (int wt = 0; wt < Info->w; ++wt)
            {
                const BYTE a = s[wt * 2];
                if (a)
                    PixMix(&dst[wt], wt < gran ? Color->getcolor1(wt, h) : Color->getcolor2(wt, h), a, Info->mod_blendMode);
            }

            s += 2 * Info->overlayp;
            dst = (DWORD*)((char*)dst + Info->pitch);
        }
    }
    else
    {
        s = Info->src;
        while (h--)
        {
            for (int wt = 0; wt < Info->w; ++wt)
            {
                const BYTE a = s[wt * 2 + 1] > s[wt * 2] ? s[wt * 2 + 1] - s[wt * 2] : 0;
                if (a)
                    PixMix(&dst[wt], wt < gran ? Color->getcolor1(wt, h) : Color->getcolor2(wt, h), a, Info->mod_blendMode);
            }

            s += 2 * Info->overlayp;
            dst = (DWORD*)((char*)dst + Info->pitch);
        }
    }
}

void COverlayMixerSSE2::PixMix(DWORD* dst, DWORD color, BYTE alpha, MOD_BLEND mod_blendMode = BLEND_NORMAL)
{
    BYTE palpha = ((alpha * (color >> 24)) >> 6) & 0xff;
    color &= 0xffffff;
    if (mod_blendMode != BLEND_NORMAL && s_isolated)
    {
        groupAtop(dst, color, palpha, mod_blendMode);
        return;
    }

    DWORD blendColor = blendMixColor(dst, &color, mod_blendMode); // TODO: use sse2

    __m128i zero = _mm_setzero_si128();
    __m128i a = _mm_set1_epi32(((palpha + 1) << 16) | (0x100 - palpha));
    __m128i d = _mm_unpacklo_epi8(_mm_cvtsi32_si128(*dst), zero);
    __m128i s = _mm_unpacklo_epi8(_mm_cvtsi32_si128(blendColor), zero);
    __m128i r = _mm_unpacklo_epi16(d, s);

    r = _mm_madd_epi16(r, a);
    r = _mm_srli_epi32(r, 8);
    r = _mm_packs_epi32(r, r);
    r = _mm_packus_epi16(r, r);

    *dst = (DWORD)_mm_cvtsi128_si32(r);
}

DWORD COverlayMixerSSE2::SafeSubstract(DWORD a, DWORD b)
{
    __m128i ap = _mm_cvtsi32_si128(a);
    __m128i bp = _mm_cvtsi32_si128(b);
    __m128i rp = _mm_subs_epu16(ap, bp);

    return (DWORD)_mm_cvtsi128_si32(rp);
}


template<class T> void COverlayAlphaMixer<T>::Draw(bool Body)
{
    int h = Info->h;

    byte* s = Info->s;
    DWORD* dst = Info->dst;
    int gran = (Info->sw[1] == 0xffffffff) ? Info->w : min(Info->sw[3] + 1 - Info->xo, Info->w);

    if (Body)
    {
        while (h--)
        {
            for (int wt = 0; wt < Info->w; ++wt)
            {
                if (!s[wt * 2])
                    continue;
                const BYTE a = s[wt * 2] * (wt < gran ? Alpha->getcolor1(wt, h) : Alpha->getcolor2(wt, h)) >> 6;
                if (a)
                    PixMix(&dst[wt], wt < gran ? Color->getcolor1(wt, h) : Color->getcolor2(wt, h), a, Info->mod_blendMode);
            }

            s += 2 * Info->overlayp;
            dst = (DWORD*)((char*)dst + Info->pitch);
        }
    }
    else
    {
        while (h--)
        {
            for (int wt = 0; wt < Info->w; ++wt)
            {
                const DWORD c = s[wt * 2 + 1] > s[wt * 2] ? s[wt * 2 + 1] - s[wt * 2] : 0;
                if (!c)
                    continue;
                const BYTE a = c * (wt < gran ? Alpha->getcolor1(wt, h) : Alpha->getcolor2(wt, h)) >> 6;
                if (a)
                    PixMix(&dst[wt], wt < gran ? Color->getcolor1(wt, h) : Color->getcolor2(wt, h), a, Info->mod_blendMode);
            }

            s += 2 * Info->overlayp;
            dst = (DWORD*)((char*)dst + Info->pitch);
        }
    }
}

template void COverlayAlphaMixer<COverlayMixer>::Draw(bool Body);
template void COverlayAlphaMixer<COverlayMixerSSE2>::Draw(bool Body);

#if defined(_VSMOD) && defined(_LUA)
int lua_Error(lua_State* L, CStringA Text)
{
    lua_pushstring(L, Text);
    lua_error(L);

    return 0;
}

// Check binding
void* l_CheckMix(lua_State* L)
{
    lua_getfield(L, 1, "link");
    void* mix = lua_islightuserdata(L, -1) ? lua_touserdata(L, -1) : NULL;
    lua_pop(L, 1);
    if (mix)
        return mix;
    else
        return (void*)lua_Error(L, "Argument #1 is invalid, no valid 'link' field (need table 'renderer')");
}

// Get pixel local pix, color = r:get(x, y)
// 1: renderer
// 2: x
// 3: y
template<class T> int lua_RendererGet(lua_State* L)
{
    if (!lua_istable(L, 1)) return lua_Error(L, "Argument #1 is invalid (need table 'renderer')");
    if (!lua_isnumber(L, 2)) return lua_Error(L, "Argument #2 is invalid (need number 'x')");
    if (!lua_isnumber(L, 3)) return lua_Error(L, "Argument #3 is invalid (need number 'y')");

    COverlayLuaMixer<T>* Mix = (COverlayLuaMixer<T> *)l_CheckMix(L);
    int x = lua_tointeger(L, 2);
    int y = lua_tointeger(L, 3);

    int Alpha = 0;
    int Color = 0xff000000;
    if (((x < Mix->Info->w) && (x >= 0)) &&
        ((y < Mix->Info->h) && (y >= 0)))
    {
        Alpha = Mix->Info->s[x * 2 + 2 * Mix->Info->overlayp * (Mix->Info->h - y - 1)];
        Color = *(DWORD*)((char*)&Mix->Info->dst[0] + Mix->Info->pitch * (Mix->Info->h - y - 1));
    }

    lua_pushinteger(L, Alpha);
    lua_pushinteger(L, Color);
    return 2;
}

// Mix pixel
// 1: renderer
// 2: x
// 3: y
// 4: color
template<class T> int lua_RendererMix(lua_State* L)
{
    if (!lua_istable(L, 1)) return lua_Error(L, "Argument #1 is invalid (need table 'renderer')");
    if (!lua_isnumber(L, 2)) return lua_Error(L, "Argument #2 is invalid (need number 'x')");
    if (!lua_isnumber(L, 3)) return lua_Error(L, "Argument #3 is invalid (need number 'y')");
    if (!lua_isnumber(L, 4)) return lua_Error(L, "Argument #4 is invalid (need number 'color')");
    if (!lua_isnumber(L, 5)) return lua_Error(L, "Argument #5 is invalid (need number 'alpha')");

    int x = lua_tointeger(L, 2);
    int y = lua_tointeger(L, 3);
    int color = lua_tointeger(L, 4) & 0xFFFFFF;
    int alpha = lua_tointeger(L, 5) & 0xFF;
    COverlayLuaMixer<T>* Mix = (COverlayLuaMixer<T> *)l_CheckMix(L);

    color |= (alpha << 24);

    if (((x < Mix->Info->w) && (x >= 0)) &&
        ((y < Mix->Info->h) && (y >= 0)))
    {
        DWORD* dst = (DWORD*)((char*)&Mix->Info->dst[0] + Mix->Info->pitch * (Mix->Info->h - y - 1));
        byte* src = &Mix->Info->s[2 * Mix->Info->overlayp * (Mix->Info->h - y - 1)];
        byte A = (Mix->m_body) ? src[x * 2] : Mix->SafeSubstract(src[x * 2 + 1], src[x * 2]);

        if (Mix->Alpha) A = (A * Mix->Alpha->getcolor1(x, y)) >> 6;

        if (Mix->m_body)
            Mix->PixMix(&dst[x], color, A, Mix->Info->mod_blendMode);
        else
            Mix->PixMix(&dst[x], color, A, Mix->Info->mod_blendMode);
    }
    return 0;
}

template int lua_RendererGet<COverlayMixer>(lua_State* L);
template int lua_RendererGet<COverlayMixerSSE2>(lua_State* L);

template int lua_RendererMix<COverlayMixer>(lua_State* L);
template int lua_RendererMix<COverlayMixerSSE2>(lua_State* L);

template<class T> void COverlayLuaMixer<T>::Draw(bool Body)
{
    m_body = Body;

    CStringA Func(Function);
    if (LuaHasFunction(L, Function))
    {
        // Find function =D
        lua_getglobal(L, Func);

        // Create line table
        lua_newtable(L);
        LuaAddIntegerField(L, "id", m_entry);
        LuaAddIntegerField(L, "layer", m_layer);
        LuaAddBoolField(L, "body", Body);
        LuaAddIntegerField(L, "height", Info->h);
        LuaAddIntegerField(L, "width", Info->w);
        LuaAddIntegerField(L, "gran", (Info->sw[1] == 0xffffffff) ? Info->w : min(Info->sw[3] + 1 - Info->xo, Info->w));

        // Colors
        LuaAddIntegerField(L, "c1", Info->sw[0] & 0xffffff);
        LuaAddIntegerField(L, "c2", Info->sw[2] & 0xffffff);
        LuaAddIntegerField(L, "a1", (Info->sw[0] >> 24) & 0xff);
        LuaAddIntegerField(L, "a2", (Info->sw[2] >> 24) & 0xff);

        // Saved user data
        {
            CStringA index;
            index.Format("sub_%d", m_entry);
            lua_getglobal(L, index);
            if (lua_istable(L, -1))
                lua_setfield(L, -2, "user");
            else
                lua_pop(L, 1);
        }

        // Create renderer
        lua_newtable(L);
        LuaAddUserField(L, "link", this);
        LuaAddFunctionField(L, "get", &lua_RendererGet<T>);
        LuaAddFunctionField(L, "mix", &lua_RendererMix<T>);

        // function(line, rend)
        if (lua_pcall(L, 2, 0, 0) != 0)
        {
            // error
            CString ErrorText = L"Error: ";
            CString LuaErrorText(lua_tostring(L, -1));

            LuaError(ErrorText + LuaErrorText);
        }
    }
}

template void COverlayLuaMixer<COverlayMixer>::Draw(bool Body);
template void COverlayLuaMixer<COverlayMixerSSE2>::Draw(bool Body);

#endif

#ifdef _VSMOD
// \blend(glass): the line's coverage is a height map. Its slope moves the point the video is read from (refraction),
// the fill colour tints what is seen, and slopes facing the top left catch a highlight. The video is read from a copy
// of the area around the line, so the line never reads its own output.
void DrawGlass(RasterizerNfo* Info, COverlayGetter* Color, COverlayGetter* Alpha, bool Body)
{
    const int w = Info->w, h = Info->h;
    if (w <= 0 || h <= 0 || !Info->fbits) return;
    const float S = Info->mod_grad.glass, HI = Info->mod_grad.glassHi;
    const int M = (int)min(256.0f, fabs(S) + 2.0f);
    const int x0 = max(0, Info->fx - M), x1 = min(Info->fw, Info->fx + w + M);
    const int y0 = max(0, Info->fy - M), y1 = min(Info->fh, Info->fy + h + M);
    const int bw = x1 - x0, bh = y1 - y0;
    if (bw <= 0 || bh <= 0) return;
    std::vector<DWORD> buf((size_t)bw * bh);
    for (int y = 0; y < bh; y++)
        memcpy(&buf[(size_t)y * bw], (const char*)Info->fbits + (ptrdiff_t)(y0 + y) * Info->pitch + (ptrdiff_t)x0 * 4, (size_t)bw * 4);

    const byte* base = Body ? Info->s : Info->src;
    const int gran = (Info->sw[1] == 0xffffffff) ? w : min(Info->sw[3] + 1 - Info->xo, w);
    auto cov = [&](int c, int r) -> int
    {
        if (c < 0) c = 0; else if (c >= w) c = w - 1;
        if (r < 0) r = 0; else if (r >= h) r = h - 1;
        const byte* row = base + 2 * Info->overlayp * r;
        int a = Body ? row[c * 2] : (row[c * 2 + 1] > row[c * 2] ? row[c * 2 + 1] - row[c * 2] : 0);
        if (Alpha) a = (a * (int)Alpha->getcolor1(c, h - 1 - r)) >> 6;
        return a; // 0..64
    };

    for (int r = 0; r < h; r++)
    {
        DWORD* dst = (DWORD*)((char*)Info->dst + (ptrdiff_t)r * Info->pitch);
        const int hh = h - 1 - r;
        for (int c = 0; c < w; c++)
        {
            const int a = cov(c, r);
            if (a == 0) continue;
            const DWORD col = c < gran ? Color->getcolor1(c, hh) : Color->getcolor2(c, hh);
            const int op = (a * (int)(col >> 24)) >> 6; // 0..255
            if (op <= 0) continue;
            const float gx = (float)(cov(c + 1, r) - cov(c - 1, r)); // -64..64
            const float gy = (float)(cov(c, r + 1) - cov(c, r - 1));
            float sx = (float)(Info->fx + c - x0) + S * gx / 64.0f;
            float sy = (float)(Info->fy + r - y0) + S * gy / 64.0f;
            if (sx < 0) sx = 0; else if (sx > bw - 1.001f) sx = bw - 1.001f;
            if (sy < 0) sy = 0; else if (sy > bh - 1.001f) sy = bh - 1.001f;
            const int ix = (int)sx, iy = (int)sy;
            const int jx = ix + 1 < bw ? ix + 1 : ix, jy = iy + 1 < bh ? iy + 1 : iy;
            const float fx = sx - ix, fy = sy - iy;
            const DWORD p00 = buf[(size_t)iy * bw + ix], p01 = buf[(size_t)iy * bw + jx];
            const DWORD p10 = buf[(size_t)jy * bw + ix], p11 = buf[(size_t)jy * bw + jx];
            const float hl = HI * max(0.0f, gx + gy) / 64.0f * 255.0f;
            DWORD out = 0;
            for (int k = 0; k < 24; k += 8)
            {
                const float v = (((p00 >> k) & 0xff) * (1 - fx) + ((p01 >> k) & 0xff) * fx) * (1 - fy)
                                + (((p10 >> k) & 0xff) * (1 - fx) + ((p11 >> k) & 0xff) * fx) * fy;
                float t = v * ((col >> k) & 0xff) / 255.0f + hl;
                const float d = (float)((dst[c] >> k) & 0xff);
                t = d + (t - d) * op / 255.0f;
                const int ti = (int)(t + 0.5f);
                out |= (DWORD)(ti < 0 ? 0 : (ti > 255 ? 255 : ti)) << k;
            }
            if (s_isolated)
            {
                // inside a \group the coverage is refracted along with the colour, and the highlight covers too
                const float va = ((255 - (p00 >> 24)) * (1 - fx) + (255 - (p01 >> 24)) * fx) * (1 - fy)
                                 + ((255 - (p10 >> 24)) * (1 - fx) + (255 - (p11 >> 24)) * fx) * fy;
                const float da = (float)(255 - (dst[c] >> 24));
                float ta = va + hl > 255 ? 255 : va + hl;
                ta = da + (ta - da) * op / 255.0f;
                const int ti = (int)(ta + 0.5f);
                dst[c] = (DWORD)(255 - (ti < 0 ? 0 : (ti > 255 ? 255 : ti))) << 24 | out;
            }
            else
                dst[c] = (dst[c] & 0xff000000) | out;
        }
    }
}
#endif
#ifdef _VSMOD
// \blend(bloom): the line's own light. Its coverage times its colour (gradients, images, noise and \mask included)
// is blurred over a pyramid of halving resolutions with one Gaussian of radius r per level (r, 2r, 4r, ... on
// screen); the levels are summed with weights falloff^k and 1 - exp(-strength * sum) is screened onto the video,
// so a strong core burns towards white and the wide levels leave a long soft tail. It draws outside the line's box,
// within lim, and returns the area it touched.
static void bloomBlur(std::vector<float>& img, std::vector<float>& tmp, int W, int H, const std::vector<float>& kw,
                      int kr, int& bx0, int& by0, int& bx1, int& by1)
{
    // the data lies in [bx0,bx1) x [by0,by1); outside is zero, so only that box widened by kr is worked on
    const int cx0 = max(0, bx0 - kr), cx1 = min(W, bx1 + kr), cy0 = max(0, by0 - kr), cy1 = min(H, by1 + kr);
    for (int y = by0; y < by1; y++)
    {
        const float* row = &img[(size_t)y * W * 3];
        float* o = &tmp[(size_t)y * W * 3];
        for (int x = cx0; x < cx1; x++)
        {
            float r = 0, g = 0, b = 0;
            const int k0 = max(-kr, bx0 - x), k1 = min(kr, bx1 - 1 - x);
            for (int k = k0; k <= k1; k++)
            {
                const float* p = row + (x + k) * 3;
                const float wgt = kw[k + kr];
                r += p[0] * wgt; g += p[1] * wgt; b += p[2] * wgt;
            }
            o[x * 3] = r; o[x * 3 + 1] = g; o[x * 3 + 2] = b;
        }
    }
    for (int y = cy0; y < cy1; y++)
    {
        float* o = &img[(size_t)y * W * 3];
        const int k0 = max(-kr, by0 - y), k1 = min(kr, by1 - 1 - y);
        for (int x = cx0; x < cx1; x++)
        {
            float r = 0, g = 0, b = 0;
            for (int k = k0; k <= k1; k++)
            {
                const float* p = &tmp[((size_t)(y + k) * W + x) * 3];
                const float wgt = kw[k + kr];
                r += p[0] * wgt; g += p[1] * wgt; b += p[2] * wgt;
            }
            o[x * 3] = r; o[x * 3 + 1] = g; o[x * 3 + 2] = b;
        }
    }
    bx0 = cx0; bx1 = cx1; by0 = cy0; by1 = cy1;
}

void DrawBloom(RasterizerNfo* Info, COverlayGetter* Color, COverlayGetter* Alpha, bool Body, const RECT& lim, RECT& out)
{
    out.left = out.top = out.right = out.bottom = 0;
    const int w = Info->w, h = Info->h;
    if (w <= 0 || h <= 0 || !Info->fbits) return;
    const float R = max(0.5f, Info->mod_grad.bloomR);
    const float K = Info->mod_grad.bloomK;
    const float F = max(0.0f, Info->mod_grad.bloomFall);
    const int N = max(1, min(8, Info->mod_grad.bloomLv));
    if (K <= 0) return;
    const int kr = max(1, (int)ceil(R * 2.5f));
    const int M = min(1024, kr * (1 << (N - 1)) + 2);
    const int X0 = max((int)lim.left, Info->fx - M), X1 = min((int)lim.right, Info->fx + w + M);
    const int Y0 = max((int)lim.top, Info->fy - M), Y1 = min((int)lim.bottom, Info->fy + h + M);
    const int bw = X1 - X0, bh = Y1 - Y0;
    if (bw <= 0 || bh <= 0) return;

    // the light: premultiplied colour of every covered pixel
    std::vector<float> L0((size_t)bw * bh * 3, 0.0f);
    const byte* base = Body ? Info->s : Info->src;
    const int gran = (Info->sw[1] == 0xffffffff) ? w : min(Info->sw[3] + 1 - Info->xo, w);
    int bx0 = bw, by0 = bh, bx1 = 0, by1 = 0;
    for (int r = 0; r < h; r++)
    {
        const byte* row = base + 2 * Info->overlayp * r;
        const int Y = Info->fy + r - Y0;
        if (Y < 0 || Y >= bh) continue;
        for (int c = 0; c < w; c++)
        {
            int a = Body ? row[c * 2] : (row[c * 2 + 1] > row[c * 2] ? row[c * 2 + 1] - row[c * 2] : 0);
            if (a && Alpha) a = (a * (int)Alpha->getcolor1(c, h - 1 - r)) >> 6;
            if (!a) continue;
            const int X = Info->fx + c - X0;
            if (X < 0 || X >= bw) continue;
            const DWORD col = c < gran ? Color->getcolor1(c, h - 1 - r) : Color->getcolor2(c, h - 1 - r);
            const float op = a * (float)(col >> 24) / (64.0f * 255.0f * 255.0f);
            if (op <= 0) continue;
            float* p = &L0[((size_t)Y * bw + X) * 3];
            p[0] = op * (col & 0xff); p[1] = op * ((col >> 8) & 0xff); p[2] = op * ((col >> 16) & 0xff);
            if (X < bx0) bx0 = X; if (X >= bx1) bx1 = X + 1;
            if (Y < by0) by0 = Y; if (Y >= by1) by1 = Y + 1;
        }
    }
    if (bx1 <= bx0 || by1 <= by0) return;

    std::vector<float> kw(2 * kr + 1);
    {
        float sum = 0;
        for (int k = -kr; k <= kr; k++) sum += kw[k + kr] = expf(-(float)(k * k) / (2 * R * R));
        for (int k = 0; k <= 2 * kr; k++) kw[k] /= sum;
    }

    // pyramid: each level halves the one above it (2x2 average), then gets its own blur
    std::vector<std::vector<float> > lv(N);
    std::vector<int> LW(N), LH(N);
    lv[0].swap(L0); LW[0] = bw; LH[0] = bh;
    std::vector<float> tmp((size_t)bw * bh * 3);
    int ex0 = bx0, ey0 = by0, ex1 = bx1, ey1 = by1;
    for (int k = 0; k < N; k++)
    {
        if (k > 0)
        {
            const int pw = LW[k - 1], ph = LH[k - 1];
            const int W = LW[k] = (pw + 1) / 2, H = LH[k] = (ph + 1) / 2;
            lv[k].assign((size_t)W * H * 3, 0.0f);
            const std::vector<float>& P = lv[k - 1];
            ex0 = ex0 / 2; ey0 = ey0 / 2; ex1 = min(W, (ex1 + 1) / 2); ey1 = min(H, (ey1 + 1) / 2);
            for (int y = ey0; y < ey1; y++)
                for (int x = ex0; x < ex1; x++)
                {
                    const int xa = 2 * x, ya = 2 * y, xb = min(pw - 1, xa + 1), yb = min(ph - 1, ya + 1);
                    float* o = &lv[k][((size_t)y * W + x) * 3];
                    for (int ch = 0; ch < 3; ch++)
                        o[ch] = 0.25f * (P[((size_t)ya * pw + xa) * 3 + ch] + P[((size_t)ya * pw + xb) * 3 + ch]
                                         + P[((size_t)yb * pw + xa) * 3 + ch] + P[((size_t)yb * pw + xb) * 3 + ch]);
                }
        }
        bloomBlur(lv[k], tmp, LW[k], LH[k], kw, kr, ex0, ey0, ex1, ey1);
    }

    // sum the levels from the coarsest up, each upsampled bilinearly
    float tot = 0;
    for (int k = 0; k < N; k++) tot += powf(F, (float)k);
    std::vector<float> acc = lv[N - 1];
    for (size_t i = 0; i < acc.size(); i++) acc[i] *= powf(F, (float)(N - 1)) / tot;
    for (int k = N - 2; k >= 0; k--)
    {
        const int W = LW[k], H = LH[k], cw = LW[k + 1], chh = LH[k + 1];
        const float wk = powf(F, (float)k) / tot;
        std::vector<float> up((size_t)W * H * 3);
        for (int y = 0; y < H; y++)
        {
            float sy = (y + 0.5f) * 0.5f - 0.5f;
            if (sy < 0) sy = 0; else if (sy > chh - 1) sy = (float)(chh - 1);
            const int iy = (int)sy, jy = min(chh - 1, iy + 1);
            const float fy = sy - iy;
            for (int x = 0; x < W; x++)
            {
                float sx = (x + 0.5f) * 0.5f - 0.5f;
                if (sx < 0) sx = 0; else if (sx > cw - 1) sx = (float)(cw - 1);
                const int ix = (int)sx, jx = min(cw - 1, ix + 1);
                const float fx = sx - ix;
                const float* a = &acc[((size_t)iy * cw + ix) * 3];
                const float* bb = &acc[((size_t)iy * cw + jx) * 3];
                const float* c2 = &acc[((size_t)jy * cw + ix) * 3];
                const float* d = &acc[((size_t)jy * cw + jx) * 3];
                const float* s0 = &lv[k][((size_t)y * W + x) * 3];
                float* o = &up[((size_t)y * W + x) * 3];
                for (int ch = 0; ch < 3; ch++)
                    o[ch] = (a[ch] * (1 - fx) + bb[ch] * fx) * (1 - fy) + (c2[ch] * (1 - fx) + d[ch] * fx) * fy + s0[ch] * wk;
            }
        }
        acc.swap(up);
    }

    // screen it onto the video
    int ox0 = bw, oy0 = bh, ox1 = 0, oy1 = 0;
    for (int y = 0; y < bh; y++)
    {
        DWORD* dst = (DWORD*)((char*)Info->fbits + (ptrdiff_t)(Y0 + y) * Info->pitch) + X0;
        const float* a = &acc[(size_t)y * bw * 3];
        for (int x = 0; x < bw; x++)
        {
            const float* p = a + x * 3;
            if (p[0] + p[1] + p[2] < 0.0005f) continue;
            DWORD o = dst[x] & 0xff000000;
            for (int ch = 0; ch < 3; ch++)
            {
                const float g = 1.0f - expf(-K * p[ch]);
                const int dv = (dst[x] >> (8 * ch)) & 0xff;
                const int nv = dv + (int)(g * (255 - dv) + 0.5f);
                o |= (DWORD)(nv > 255 ? 255 : nv) << (8 * ch);
            }
            dst[x] = o;
            if (x < ox0) ox0 = x; if (x >= ox1) ox1 = x + 1;
            if (y < oy0) oy0 = y; if (y >= oy1) oy1 = y + 1;
        }
    }
    if (ox1 > ox0 && oy1 > oy0)
    {
        out.left = X0 + ox0; out.top = Y0 + oy0; out.right = X0 + ox1; out.bottom = Y0 + oy1;
    }
}
#endif
#ifdef _VSMOD
// \group: puts a finished group onto dst within r. Normal is premultiplied "over" (light added without coverage
// adds); the other modes blend the group's own colour with dst as far as the group covers. Glass and bloom act as
// normal here: they work on what is drawn inside the group.
void CompositeGroup(void* dst, int dpitch, const DWORD* src, int spitch, const RECT& r, MOD_BLEND mode)
{
    const bool over = mode == BLEND_NORMAL || mode == BLEND_GLASS || mode == BLEND_BLOOM;
    for (int y = r.top; y < r.bottom; y++)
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
                const DWORD b = blendMixColor(&d[x], &cs, mode);
                for (int k = 0; k < 24; k += 8)
                    o |= ((((d[x] >> k) & 0xff) * (255 - a) + ((b >> k) & 0xff) * a) / 255) << k;
                T = 255 - a;
            }
            d[x] = o | (((d[x] >> 24) * T / 255) << 24);
        }
    }
}
#endif
