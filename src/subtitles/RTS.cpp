/*
 *	Copyright (C) 2003-2006 Gabest
 *	http://www.gabest.org
 *
 *  This Program is free software; you can redistribute it and/or modify
 *  it under the terms of the GNU General Public License as published by
 *  the Free Software Foundation; either version 2, or (at your option)
 *  any later version.
 *
 *  This Program is distributed in the hope that it will be useful,
 *  but WITHOUT ANY WARRANTY; without even the implied warranty of
 *  MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the
 *  GNU General Public License for more details.
 *
 *  You should have received a copy of the GNU General Public License
 *  along with GNU Make; see the file COPYING.  If not, write to
 *  the Free Software Foundation, 675 Mass Ave, Cambridge, MA 02139, USA.
 *  http://www.gnu.org/copyleft/gpl.html
 *
 */

#include "stdafx.h"
#include <cmath>
#include <math.h>
#include <time.h>
#include "RTS.h"
#include "Stagger.h"
#include "OverlayMix.h"
#include "StillNoise.h"
#include "Parallel.h"
#include "SeparableFilter.h"
#include "BigBlocks.h"
#include "Limits.h"
#include "LibassRenderer.h"
#include "Refused.h"
#ifdef _VSMOD
#include "LayerPresets.h"
#endif
#include <vector>
#include <algorithm>
#include <string>
#include <unordered_map>
#include <memory>
#include <new>

#ifdef _VSMOD
// \camera and \3d: the frame's cameras, in video pixels, made by Render from the \camera lines on screen
static const double CAM_PI = 3.14159265358979323846;

// how far from the centre a ray th radians off the axis lands, in units of the zoom, by lens: 0 perspective,
// 1 fisheye (equidistant), 2 equisolid fisheye, 3 stereographic; 4 (parallel) takes perspective's for its angle of view
static double LensRadius(int lens, double th)
{
    switch(lens)
    {
    case 1: return th;
    case 2: return 2 * sin(th / 2);
    case 3: return 2 * tan(min(th, 3.0) / 2);
    default: return tan(min(th, 1.55));
    }
}

struct Cam3D
{
    double c[3], r[3], d[3], f[3]; // where it is; its right, down and forward
    double cx, cy;                 // where its axis meets the frame
    double zoom, ortho, r0;        // pixels per unit of LensRadius; the parallel lens's scale; distortion's unit radius
    double k1, k2, focus, aperture;
    float bladeAngle, gain;
    int lens, blades;
    double sh0, sh1;               // \shutter: when it opens and closes, frames from the frame's time (equal: none)
    bool sizes;                    // \3dsbas1 on its line

    bool bends() const { return (lens >= 1 && lens <= 3) || k1 != 0 || k2 != 0; }
    void view(double x, double y, double z, double& xc, double& yc, double& zc) const
    {
        x -= c[0];
        y -= c[1];
        z -= c[2];
        xc = x * r[0] + y * r[1] + z * r[2];
        yc = x * d[0] + y * d[1] + z * d[2];
        zc = x * f[0] + y * f[1] + z * f[2];
    }
    void project(double xc, double yc, double zc, double& u, double& v) const
    {
        if(lens == 4)
        {
            u = xc * ortho;
            v = yc * ortho;
        }
        else if(lens == 0)
        {
            const double z = max(zc, 1.0);
            u = zoom * xc / z;
            v = zoom * yc / z;
        }
        else
        {
            const double rho = sqrt(xc * xc + yc * yc);
            const double rr = zoom * LensRadius(lens, atan2(rho, zc));
            u = rho > 0 ? rr * xc / rho : 0;
            v = rho > 0 ? rr * yc / rho : 0;
        }
        if(k1 != 0 || k2 != 0)
        {
            const double q = (u * u + v * v) / (r0 * r0), m = 1 + k1 * q + k2 * q * q;
            u *= m;
            v *= m;
        }
        u += cx;
        v += cy;
    }
    // the lens blur's radius in pixels for a point zc in front of the camera
    double blur(double zc) const
    {
        return aperture > 0 ? 0.5 * aperture * fabs(zc - focus) / max(zc, 1.0) : 0;
    }
};
// what a \camera line says at a time, with where its \jitter has shaken it then
static Cam3DParams CamAt(CSubtitle* s, REFERENCE_TIME rt)
{
    Cam3DParams q = s->m_cam;
    const CPoint j = s->m_camJitter.getOffset(rt, s->m_scalex, s->m_scaley); // eighths of a frame pixel, as for a word
    q.jit[0] = j.x / 8.0f;
    q.jit[1] = j.y / 8.0f;
    return q;
}

// \3dsbas1: how many times larger or smaller the camera draws a short step across its view where a card stands. The
// card's place is its \pos point (pos, eighths of a frame pixel, shaken as its words are) at its depth, turned about
// \org (org) as its first word is. 1 for a card at z 0 under the default camera, 0.5 twice as far away
static double CardScale(const Cam3D& cam, const CWord* w, CPoint pos, CPoint org)
{
    const STSStyle& st = w->m_style;
    const double caz = cos(CAM_PI / 180 * st.fontAngleZ), saz = sin(CAM_PI / 180 * st.fontAngleZ);
    const double cax = cos(CAM_PI / 180 * st.fontAngleX), sax = sin(CAM_PI / 180 * st.fontAngleX);
    const double cay = cos(CAM_PI / 180 * st.fontAngleY), say = sin(CAM_PI / 180 * st.fontAngleY);
    // as CWord::Transform3D turns a point of the card, in 1/64 pixels about \org
    const double x = (pos.x - org.x) * 8.0, y = (pos.y - org.y) * 8.0;
    const double xx = x * caz + y * saz, yy = -(x * saz - y * caz);
    const double y2 = yy * cax, z2 = yy * sax;
    const double x3 = xx * cay + z2 * say, z3 = st.mod_ortho ? 0 : xx * say - z2 * cay;
    const double z0 = w->SceneDepth();
    double q[3], u0, v0, u1, v1, u2, v2;
    cam.view(x3 / 64 + org.x / 8.0, y2 / 64 + org.y / 8.0, z3 / 64 + z0, q[0], q[1], q[2]);
    if(cam.lens == 0 && q[2] < 1) return 1; // behind the camera: not drawn
    cam.project(q[0], q[1], q[2], u0, v0);
    cam.project(q[0] + 1, q[1], q[2], u1, v1);
    cam.project(q[0], q[1] + 1, q[2], u2, v2);
    const double m = (sqrt((u1 - u0) * (u1 - u0) + (v1 - v0) * (v1 - v0)) + sqrt((u2 - u0) * (u2 - u0) + (v2 - v0) * (v2 - v0))) / 2;
    return m > 1e-6 && m < 1e30 ? min(m, 1000.0) : 1; // (very close to the camera the lengths stop growing)
}

// ... and the lengths of the card's dressing multiplied by it: borders, shadows, blur, the patches of pictures and
// patterns, the bend and bevel of glass, the glow's radius and the rim that sends rays. \be counts passes and stays
static void CardSizes(CSubtitle* s, double m)
{
    for(POSITION lp = s->GetHeadPosition(); lp; )
    {
        CLine* l = s->GetNext(lp);
        for(POSITION wp = l->GetHeadPosition(); wp; )
        {
            CWord* w = l->GetNext(wp);
            STSStyle& st = w->m_style;
            st.outlineWidthX *= m;
            st.outlineWidthY *= m;
            st.shadowDepthX *= m;
            st.shadowDepthY *= m;
            st.fGaussianBlurX *= m;
            st.fGaussianBlurY *= m;
            MOD_GRADIENT& g = st.mod_grad;
            for(int k = 0; k < 4; k++)
            {
                g.b_images[k].xscale = (float)(g.b_images[k].xscale * m);
                g.b_images[k].yscale = (float)(g.b_images[k].yscale * m);
                g.b_images[k].xoffset = vsfm::ToInt(g.b_images[k].xoffset * m);
                g.b_images[k].yoffset = vsfm::ToInt(g.b_images[k].yoffset * m);
                if(g.noise[k].screen == 2) continue; // printed on the card: in the scene with it already
                g.noise[k].scale = (float)(g.noise[k].scale * m);
                g.noise[k].offset = (float)(g.noise[k].offset * m);
            }
            if(g.mask.screen != 2)
            {
                g.mask.scale = (float)(g.mask.scale * m);
                g.mask.offset = (float)(g.mask.offset * m);
            }
            g.glass = (float)(g.glass * m);
            g.glassBevel = (float)(g.glassBevel * m);
            g.bloomR = (float)(g.bloomR * m);
            g.raysEdge = (float)(g.raysEdge * m);
            w->m_sizes = m;
        }
    }
}

// \shutter: the frame's cameras as their lines put them one frame before (p) and one after (n), in cams' order
struct CamMotion { int prev, next; Cam3D p, n; };

// what a render puts together for its frame, which the words read as they are painted (on several threads): the
// cameras, their moves, the lights and the shadow casters. Each script has its own, made the thread's scene while
// it renders (vsfm::CurrentScene, which ParallelFor hands on to its helpers), so several scripts render at once.
struct RenderScene
{
    vsfm::StillNoise stillNoise;
    std::vector<Cam3D> cams;
    std::vector<int> camHashes;
    std::vector<CamMotion> camMotion;
    std::vector<Light3D> lights;
    std::vector<Caster3D> casters;
};

static RenderScene& Scene()
{
    RenderScene* s = (RenderScene*)vsfm::CurrentScene();
    if(s) return *s;
    static thread_local RenderScene none; // outside a render: empty
    return none;
}

vsfm::StillNoise* vsfm::CurrentStillNoise()
{
    RenderScene* s = (RenderScene*)vsfm::CurrentScene();
    return s ? &s->stillNoise : nullptr;
}

std::vector<Light3D>& SceneLights() { return Scene().lights; }
std::vector<Caster3D>& SceneCasters() { return Scene().casters; }

static int CamHash(CStringW name)
{
    name.Trim();
    if(name.IsEmpty()) return 0;
    unsigned h = 2166136261u;
    for(int i = 0; i < name.GetLength(); i++) h = (h ^ name[i]) * 16777619u;
    return (int)(h | 1);
}

// how far the camera is from what it shows at its own size, for its angle of view (script pixels)
static double CamZoom(const Cam3DParams& p, double halfW)
{
    const double fov = max(1.0, min((double)p.fov, p.lens >= 1 && p.lens <= 3 ? 359.0 : 179.0));
    return halfW / LensRadius(p.lens == 4 ? 0 : p.lens, fov * CAM_PI / 360);
}

// where the camera is, or looks, when its line does not say: on the axis through the frame's centre, at the distance
// that shows the plane z = 0 at its own size
static void CamDefaults(Cam3DParams& p, bool pos, CSize playRes)
{
    float* v = pos ? p.pos : p.tgt;
    v[0] = playRes.cx / 2.0f;
    v[1] = playRes.cy / 2.0f;
    v[2] = pos ? (float)-CamZoom(p, playRes.cx / 2.0) : 0.0f;
}

// where a light is, or shines at, when its line does not say: where the camera is when nothing says, and the middle
// of the plane z = 0
static void LightDefaults(Light3DParams& p, bool pos, CSize playRes)
{
    float* v = pos ? p.pos : p.tgt;
    if(pos)
    {
        Cam3DParams c;
        c.clear();
        CamDefaults(c, true, playRes);
        for(int k = 0; k < 3; k++) v[k] = c.pos[k];
    }
    else
    {
        v[0] = playRes.cx / 2.0f;
        v[1] = playRes.cy / 2.0f;
        v[2] = 0;
    }
}

// \ltype: a light type by name, or by number
static int LightTypeByName(CStringW p)
{
    p.Trim();
    p.MakeLower();
    if(p == L"point") return 0;
    if(p == L"spot") return 1;
    if(p == L"parallel") return 2;
    if(p == L"ambient") return 3;
    return max(0, min(3, (int)wcstol(p, NULL, 10)));
}

static Light3D MakeLight3D(const Light3DParams& p, int space, double sx, double sy, CSize playRes)
{
    Light3DParams q = p;
    if(!q.hasPos) LightDefaults(q, true, playRes);
    if(!q.hasTgt) LightDefaults(q, false, playRes);
    const double sz = (sx + sy) / 2;
    Light3D l;
    l.space = space;
    l.type = q.type;
    l.fall = q.fall;
    const double P[3] = {q.pos[0] * sx, q.pos[1] * sy, q.pos[2] * sz};
    double D[3] = {q.tgt[0] * sx - P[0], q.tgt[1] * sy - P[1], q.tgt[2] * sz - P[2]};
    double dl = sqrt(D[0] * D[0] + D[1] * D[1] + D[2] * D[2]);
    if(dl < 1e-6)
    {
        D[0] = D[1] = 0;
        D[2] = dl = 1;
    }
    for(int k = 0; k < 3; k++)
    {
        l.pos[k] = (float)P[k];
        l.dir[k] = (float)(D[k] / dl);
    }
    const double i = q.intensity / 100.0; // COLORREF: red in the low byte
    l.rgb[0] = (float)((q.color & 0xFF) / 255.0 * i);
    l.rgb[1] = (float)((q.color >> 8 & 0xFF) / 255.0 * i);
    l.rgb[2] = (float)((q.color >> 16 & 0xFF) / 255.0 * i);
    l.radius = (float)(max(0.0f, q.radius) * sz);
    l.distance = (float)(max(0.0f, q.distance) * sz);
    l.rayRadius = q.rayRadius < 0 ? l.radius : (float)(q.rayRadius * sz);
    l.rayDistance = q.rayDistance < 0 ? l.distance : (float)(q.rayDistance * sz);
    const double half = max(0.0, min(180.0, (double)q.cone)) / 2 * CAM_PI / 180;
    const double inner = half * (1 - max(0.0, min(100.0, (double)q.feather)) / 100);
    l.cosOut = (float)cos(half);
    l.cosIn = (float)cos(inner);
    if(l.cosIn <= l.cosOut) l.cosIn = l.cosOut + 1e-6f;
    l.shadowDark = (float)(max(0.0f, min(100.0f, q.shadowDark)) / 100);
    l.shadowDiff = (float)(max(0.0f, q.shadowDiff) * sz);
    return l;
}

static Cam3D MakeCam3D(const Cam3DParams& p, double sx, double sy, CSize playRes)
{
    Cam3D c;
    const double sz = (sx + sy) / 2, halfW = playRes.cx / 2.0;
    Cam3DParams q = p;
    if(q.ortho) q.lens = 4; // \ortho1 on the \camera line: the parallel lens by its old name
    c.sizes = q.sizes;
    if(!q.hasPos) CamDefaults(q, true, playRes);
    if(!q.hasTgt) CamDefaults(q, false, playRes);
    c.c[0] = q.pos[0] * sx;
    c.c[1] = q.pos[1] * sy;
    c.c[2] = q.pos[2] * sz;
    double t[3] = {q.tgt[0] * sx - c.c[0], q.tgt[1] * sy - c.c[1], q.tgt[2] * sz - c.c[2]};
    double dist = sqrt(t[0] * t[0] + t[1] * t[1] + t[2] * t[2]);
    if(dist < 1e-6)
    {
        t[0] = t[1] = 0;
        t[2] = dist = 1;
    }
    for(int k = 0; k < 3; k++) c.f[k] = t[k] / dist;
    // right = the frame's down x forward; down = forward x right
    double r[3] = {c.f[2], 0, -c.f[0]};
    double rl = sqrt(r[0] * r[0] + r[2] * r[2]);
    if(rl < 1e-9) // looking straight up or down
    {
        r[0] = 1;
        r[2] = 0;
        rl = 1;
    }
    for(int k = 0; k < 3; k++) r[k] /= rl;
    double d[3] = {c.f[1] * r[2] - c.f[2] * r[1], c.f[2] * r[0] - c.f[0] * r[2], c.f[0] * r[1] - c.f[1] * r[0]};
    // \croll turns the picture as \frz turns a line
    const double ca = cos(q.roll * CAM_PI / 180), sa = sin(q.roll * CAM_PI / 180);
    for(int k = 0; k < 3; k++)
    {
        c.r[k] = r[k] * ca + d[k] * sa;
        c.d[k] = -r[k] * sa + d[k] * ca;
    }
    // \jitter on the \camera line: the camera and its target are carried together across its view, against what a
    // flat line with that \jitter is moved, so that the picture goes where that line goes
    for(int k = 0; k < 3; k++) c.c[k] -= q.jit[0] * c.r[k] + q.jit[1] * c.d[k];
    c.cx = playRes.cx * sx / 2;
    c.cy = playRes.cy * sy / 2;
    c.zoom = CamZoom(q, halfW) * sx;
    c.ortho = c.zoom / dist;
    c.r0 = halfW * sx;
    c.lens = q.lens;
    c.k1 = q.k1;
    c.k2 = q.k2;
    c.focus = q.focus > 0 ? q.focus * sz : dist;
    c.aperture = q.aperture * sx;
    c.blades = q.blades;
    c.sh0 = c.sh1 = 0;
    if(q.shutter > 0)
    {
        c.sh0 = (q.hasPhase ? q.phase : -q.shutter / 2) / 360.0;
        c.sh1 = c.sh0 + q.shutter / 360.0;
    }
    c.bladeAngle = q.bladeAngle;
    c.gain = q.gain;
    return c;
}
#endif

#if defined (_VSMOD) && defined(_LUA)
// path m012. Lua animation
#endif

// WARNING: this isn't very thread safe, use only one RTS a time.
#ifdef _VSMOD
// \blend and \group: a blend mode by name or by number; def for unknown names, the normal mode for a number
// that is no mode
static MOD_BLEND BlendByName(const CStringW& p, MOD_BLEND def)
{
    if(p.GetLength() <= 2 || p.SpanIncluding(L"0123456789") == p)
    {
        const long n = wcstol(p, NULL, 10);
        return (n >= BLEND_NORMAL && n <= BLEND_BURN) || n == BLEND_GLASS || n == BLEND_BLOOM ? (MOD_BLEND)n : BLEND_NORMAL;
    }
    static const struct { const wchar_t* name; MOD_BLEND mode; } names[] = {
        {L"normal", BLEND_NORMAL},
        {L"over", BLEND_OVERLAY},
        {L"add", BLEND_ADD},
        {L"sub", BLEND_SUBSTRACT},
        {L"mult", BLEND_MULTIPLY},
        {L"scr", BLEND_SCREEN},
        {L"diff", BLEND_DIFFERENCE},
        {L"rsub", BLEND_SUBSTRACT_REVERSE},
        {L"isub", BLEND_SUBSTRACT_INVERSE},
        {L"soft", BLEND_SOFTLIGHT},
        {L"hard", BLEND_HARDLIGHT},
        {L"color", BLEND_COLOR},
        {L"lum", BLEND_LUMINOSITY},
        {L"dodge", BLEND_DODGE},
        {L"burn", BLEND_BURN},
        {L"glass", BLEND_GLASS},
        {L"bloom", BLEND_BLOOM},
    };
    for(int k = 0; k < _countof(names); k++)
        if(p == names[k].name)
            return names[k].mode;
    return def;
}

// whether a line's text has the tag, in short or in full (\~vmoe~tag), or another that begins as it does
bool HasVmoeTag(const CStringW& s, LPCWSTR tag)
{
    const size_t n = wcslen(tag);
    for(LPCWSTR p = s; p = wcschr(p, L'\\'); )
    {
        p++;
        if(!wcsncmp(p, L"~vmoe~", 6)) p += 6;
        if(!wcsncmp(p, tag, n)) return true;
    }
    return false;
}

// a group's name as a number, by which \mask(name) finds the group's layer
static DWORD GroupNameHash(const CStringW& name)
{
    DWORD h = 2166136261u;
    for(int i = 0; i < name.GetLength(); i++) h = (h ^ (WORD)name[i]) * 16777619u;
    return h ? h : 1;
}

// \mask: whether its first value is a group's name and not a number
static bool IsGroupName(const CStringW& s)
{
    CStringW t = s;
    t.Trim();
    return !t.IsEmpty() && (iswalpha(t[0]) || t[0] == L'_' || t[0] > 127);
}

// \group(name[,blend]) in an override block of a line's text: its name and the blend mode it goes onto the frame
// with. hide in the mode's place: it does not go there at all, and is drawn for \mask(name) to read
static bool FindGroupTag(const CStringW& s, CStringW& name, MOD_BLEND& mode, bool& hide)
{
    if(s.Find(L"group(") < 0) return false;
    bool inTags = false;
    for(int i = 0, n = s.GetLength(); i < n; i++)
    {
        const wchar_t c = s[i];
        if(c == L'{') inTags = true;
        else if(c == L'}') inTags = false;
        else if(inTags && c == L'\\')
        {
            LPCWSTR q = (LPCWSTR)s + i + 1;
            if(!wcsncmp(q, L"~vmoe~", 6)) q += 6;
            if(wcsncmp(q, L"group(", 6)) continue;
            const int b = (int)(q - (LPCWSTR)s) + 6;
            int e = s.Find(L')', b);
            if(e < 0) e = n;
            const CStringW args = s.Mid(b, e - b);
            const int comma = args.Find(L',');
            name = comma < 0 ? args : args.Left(comma);
            name.Trim();
            mode = BLEND_NORMAL;
            hide = false;
            if(comma >= 0)
            {
                CStringW m = args.Mid(comma + 1);
                m.Trim();
                if(!m.CompareNoCase(L"hide")) hide = true;
                else mode = BlendByName(m, BLEND_NORMAL);
            }
            return !name.IsEmpty();
        }
    }
    return false;
}
#endif

// the GDI context text is measured and drawn into: one per thread, as renders of several scripts may run at once
static HDC TextDC()
{
    struct DC
    {
        HDC h;
        DC() : h(NULL) { Make(); }
        void Make()
        {
            if(!(h = CreateCompatibleDC(NULL))) return;
#ifdef _VSMOD // patch m007. symbol rotating
            SetGraphicsMode(h, GM_ADVANCED); // patch for lfOrientation
#endif
            SetBkMode(h, TRANSPARENT);
            SetTextColor(h, 0xffffff);
            SetMapMode(h, MM_TEXT);
        }
        ~DC() { if(h) DeleteDC(h); }
    };
    static thread_local DC dc;
    if(!dc.h) dc.Make(); // (there was no memory for it)
    return dc.h;
}

// GDI has not measured the font in TextDC(), or a text in it. That tells of memory, unless the text is longer than it
// takes, or the letters are too large for it (Arial from about 120000 units, \fs1900): then it never does
static void NoteUnmeasured(size_t letters = 1)
{
    if(letters > 8192) return;
    const HDC dc = TextDC();
    const HFONT font = (HFONT)GetCurrentObject(dc, OBJ_FONT);
    LOGFONT lf;
    TEXTMETRIC tm;
    if(font && GetObject(font, sizeof(lf), &lf))
    {
        lf.lfHeight = 1000;
        lf.lfWidth = 0;
        if(const HFONT modest = CreateFontIndirect(&lf))
        {
            SelectObject(dc, modest);
            const bool measured = !!GetTextMetrics(dc, &tm);
            SelectObject(dc, font);
            DeleteObject(modest);
            if(measured && !GetTextMetrics(dc, &tm)) return;
        }
    }
    vsfm::NoteRefused();
}

static long revcolor(long c)
{
    return ((c & 0xff0000) >> 16) + (c & 0xff00) + ((c & 0xff) << 16);
}

//////////////////////////////////////////////////////////////////////////////////////////////

// CMyFont

// Making a font (the system maps it to a face) costs far more than finding it again, and every word makes its
// font at least twice a frame, so fonts are kept once made, keyed by their whole LOGFONT. When there are too many,
// all are let go as a generation: its fonts are deleted when no CMyFont holds one of them any more (renders of
// other scripts may be using them on other threads).
namespace
{
    struct CachedFont
    {
        LOGFONT lf;
        DWORD hash;
        HFONT h;
        int ascent, descent;
    };

    struct FontGen
    {
        std::vector<HFONT> fonts;
        LONG users; // CMyFonts holding one of them
        bool retired;
        FontGen() : users(0), retired(false) {}
        ~FontGen() { for(size_t i = 0; i < fonts.size(); i++) DeleteObject(fonts[i]); }
    };

    struct FontCache
    {
        CRITICAL_SECTION cs;
        std::vector<CachedFont> fonts;
        FontGen* gen; // the generation of the fonts in `fonts`
        FontCache() : gen(new FontGen()) { InitializeCriticalSection(&cs); }
        ~FontCache()
        {
            delete gen;
            DeleteCriticalSection(&cs);
        }
    };

    FontCache& GetFontCache()
    {
        static FontCache cache;
        return cache;
    }

    DWORD HashLogFont(const LOGFONT& lf)
    {
        DWORD h = 2166136261u;
        const BYTE* p = (const BYTE*)&lf;
        for(size_t i = 0; i < sizeof(lf); i++) h = (h ^ p[i]) * 16777619u;
        return h;
    }
}

CMyFont::CMyFont(STSStyle& style)
{
    LOGFONT lf;
    memset(&lf, 0, sizeof(lf));
    lf <<= style;
    lf.lfHeight = (LONG)(style.fontSize + 0.5);
    lf.lfOutPrecision = OUT_TT_PRECIS;
    lf.lfClipPrecision = CLIP_DEFAULT_PRECIS;
    lf.lfQuality = ANTIALIASED_QUALITY;
    lf.lfPitchAndFamily = DEFAULT_PITCH | FF_DONTCARE;
#ifdef _VSMOD // patch m007. symbol rotating
    lf.lfOrientation = (LONG)style.mod_fontOrient;
    // \vert: the letters are turned here, and the font is the upright one
    if(style.mod_vert && lf.lfFaceName[0] == '@')
    {
        memmove(lf.lfFaceName, lf.lfFaceName + 1, sizeof(lf.lfFaceName) - sizeof(lf.lfFaceName[0]));
        lf.lfFaceName[LF_FACESIZE - 1] = 0;
    }
#endif

    m_lf = lf;
    FontCache& cache = GetFontCache();
    const DWORD hash = HashLogFont(lf);
    EnterCriticalSection(&cache.cs);
    struct Leave { CRITICAL_SECTION& cs; ~Leave() { LeaveCriticalSection(&cs); } } leaveAtEnd = { cache.cs };
    for(size_t i = 0; i < cache.fonts.size(); i++)
    {
        const CachedFont& f = cache.fonts[i];
        if(f.hash == hash && !memcmp(&f.lf, &lf, sizeof(lf)))
        {
            m_hObject = f.h;
            m_ascent = f.ascent;
            m_descent = f.descent;
            m_gen = cache.gen;
            cache.gen->users++;
            return;
        }
    }

    CachedFont f;
    f.lf = lf;
    f.hash = hash;
    f.h = ::CreateFontIndirect(&lf);
    if(!f.h)
    {
        _tcscpy(lf.lfFaceName, _T("Arial"));
        f.h = ::CreateFontIndirect(&lf);
        vsfm::NoteRefused();
    }

    HFONT hOldFont = SelectFont(TextDC(), f.h);
    TEXTMETRIC tm;
    memset(&tm, 0, sizeof(tm));
    if(!GetTextMetrics(TextDC(), &tm)) NoteUnmeasured();
    f.ascent = m_ascent = ((tm.tmAscent + 4) >> 3);
    f.descent = m_descent = ((tm.tmDescent + 4) >> 3);
    SelectFont(TextDC(), hOldFont);

    m_hObject = f.h;
    m_gen = NULL;
    if(f.h)
    {
        if(cache.fonts.size() >= 256)
        {
            cache.gen->retired = true;
            if(cache.gen->users == 0) delete cache.gen;
            cache.gen = new FontGen();
            cache.fonts.clear();
        }
        cache.fonts.push_back(f);
        cache.gen->fonts.push_back(f.h);
        m_gen = cache.gen;
        cache.gen->users++;
    }
}

CMyFont::~CMyFont()
{
    m_hObject = NULL; // the cache's
    if(m_gen)
    {
        FontCache& cache = GetFontCache();
        EnterCriticalSection(&cache.cs);
        FontGen* g = (FontGen*)m_gen;
        if(--g->users == 0 && g->retired) delete g;
        LeaveCriticalSection(&cache.cs);
    }
}

static void ForgetFonts()
{
    FontCache& cache = GetFontCache();
    EnterCriticalSection(&cache.cs);
    struct Leave { CRITICAL_SECTION& cs; ~Leave() { LeaveCriticalSection(&cs); } } leaveAtEnd = { cache.cs };
    FontGen* const next = new FontGen();
    cache.gen->retired = true;
    if(cache.gen->users == 0) delete cache.gen;
    cache.gen = next;
    cache.fonts.clear();
}

// the widths and outlines GDI gives text, by font, spacing and text: animated lines make their words afresh every
// frame, and GDI is slow to measure and draw the same text again. Shared by every script being rendered.
namespace
{
    struct TextKey
    {
        LOGFONT lf;
        double spacing;
        std::wstring str;
        int vert; // \vert
        bool operator==(const TextKey& o) const
        {
            return spacing == o.spacing && vert == o.vert && str == o.str && !memcmp(&lf, &o.lf, sizeof(lf));
        }
    };

    struct TextKeyHash
    {
        size_t operator()(const TextKey& k) const
        {
            unsigned long long h = 14695981039346656037ull;
            const BYTE* p = (const BYTE*)&k.lf;
            for(size_t i = 0; i < sizeof(k.lf); i++) h = (h ^ p[i]) * 1099511628211ull;
            p = (const BYTE*)&k.spacing;
            for(size_t i = 0; i < sizeof(k.spacing); i++) h = (h ^ p[i]) * 1099511628211ull;
            for(size_t i = 0; i < k.str.size(); i++) h = (h ^ k.str[i]) * 1099511628211ull;
            h = (h ^ k.vert) * 1099511628211ull;
            return (size_t)(h ^ (h >> 32));
        }
    };

    struct TextShape
    {
        bool hasWidth, hasPath;
        int width;
        std::vector<BYTE> types;
        std::vector<POINT> points;
        TextShape() : hasWidth(false), hasPath(false), width(0) {}
    };

    struct TextCache
    {
        SRWLOCK lock;
        std::unordered_map<TextKey, TextShape, TextKeyHash> map;
        size_t bytes;
        TextCache() : bytes(0) { InitializeSRWLock(&lock); }
    };

    TextCache& GetTextCache()
    {
        static TextCache cache;
        return cache;
    }

#ifdef _WIN64
    const size_t kTextCacheBytes = 256u << 20;
#else
    const size_t kTextCacheBytes = 64u << 20;
#endif

    bool TextCacheWidth(const TextKey& key, int& width)
    {
        TextCache& c = GetTextCache();
        vsfm::HeldShared held(c.lock);
        auto it = c.map.find(key);
        const bool ok = it != c.map.end() && it->second.hasWidth;
        if(ok) width = it->second.width;
        return ok;
    }

    // calls f(types, points, n) with the cached outline, if there is one
    template<class F> bool TextCachePath(const TextKey& key, F f)
    {
        TextCache& c = GetTextCache();
        vsfm::HeldShared held(c.lock);
        auto it = c.map.find(key);
        const bool ok = it != c.map.end() && it->second.hasPath;
        if(ok) f(it->second.types.data(), it->second.points.data(), it->second.points.size());
        return ok;
    }

    // adds a width (types == NULL) or an outline; starts afresh when the cache is full
    void TextCachePut(const TextKey& key, int width, const BYTE* types, const POINT* points, size_t n)
    {
        TextCache& c = GetTextCache();
        vsfm::Held held(c.lock);
        if(c.bytes > kTextCacheBytes)
        {
            c.map.clear();
            c.bytes = 0;
        }
        auto ins = c.map.emplace(key, TextShape());
        TextShape& t = ins.first->second;
        if(ins.second) c.bytes += sizeof(TextKey) + key.str.size() * 2 + sizeof(TextShape) + 64;
        if(!types)
        {
            t.hasWidth = true;
            t.width = width;
        }
        else if(!t.hasPath)
        {
            t.hasPath = true;
            t.types.assign(types, types + n);
            t.points.assign(points, points + n);
            c.bytes += n * (sizeof(BYTE) + sizeof(POINT));
        }
    }
}

static void ForgetTexts()
{
    TextCache& c = GetTextCache();
    vsfm::Held held(c.lock);
    c.map.clear();
    c.bytes = 0;
}

// a word's first paint in a frame, noted while the frame is walked (see CRenderedTextSubtitle::Render)
struct WordPaint
{
    CWord* w;
    CPoint p, org;
    bool full; // the whole paint, or the outline already made drawn again at another subpixel offset
    bool ok;
};

static thread_local std::vector<WordPaint>* s_paintNotes = NULL;

// CWord

CWord::CWord(STSStyle& style, CStringW str, int ktype, int kstart, int kend, double scalex, double scaley)
    : m_style(style), m_str(str)
    , m_width(0), m_ascent(0), m_descent(0)
    , m_ktype(ktype), m_kstart(kstart), m_kend(kend)
    , m_scalex(scalex), m_scaley(scaley), m_layout(0), m_par(1)
    , m_fDrawn(false), m_p(INT_MAX, INT_MAX), m_fNoted(false)
    , m_fLineBreak(false), m_fWhiteSpaceChar(false)
    , m_pOpaqueBox(NULL), isOpaqueBox(false)
{
    if(str.IsEmpty())
    {
        m_fWhiteSpaceChar = m_fLineBreak = true;
    }

    CMyFont font(m_style);
    m_ascent = (int)(m_style.fontScaleY / 100 * font.m_ascent);
    m_descent = (int)(m_style.fontScaleY / 100 * font.m_descent);
    m_width = 0;
#ifdef _VSMOD
    m_cam3d = -1;
    m_sizes = 1;
    m_anchor = m_tp = CPoint(0, 0);
    m_mat.clear();
    m_litSpace = 0;
    m_fShaped = false;
    m_wantsFace = false;
    m_layered = 0;
    memset(m_flat, 0, sizeof(m_flat));
#endif
}

CWord::~CWord()
{
    if(m_pOpaqueBox) delete m_pOpaqueBox;
}

bool CWord::Append(CWord* w)
{
    if(!(m_style == w->m_style)
       || m_fLineBreak || w->m_fLineBreak
       || w->m_kstart != w->m_kend || m_ktype != w->m_ktype) return(false);

    m_fWhiteSpaceChar = m_fWhiteSpaceChar && w->m_fWhiteSpaceChar;
    m_str += w->m_str;
    m_width += w->m_width;

    m_fDrawn = false;
    m_p = CPoint(INT_MAX, INT_MAX);

    return(true);
}

bool CWord::CreateBorders()
{
#ifdef _VSMOD
    if(m_style.mod_grad.borders)
        return CreateBorderRegions(*m_style.mod_grad.borders, m_style.outlineWidthX, m_style.outlineWidthY, m_sizes);
#endif
    return CreateWidenedRegion((int)(m_style.outlineWidthX + 0.5), (int)(m_style.outlineWidthY + 0.5));
}

#if defined (_VSMOD) && defined(_LUA)
void CWord::Paint(CPoint p, CPoint org, int Layer)
#else
void CWord::Paint(CPoint p, CPoint org)
#endif
{
    if(s_paintNotes)
    {
        if(!m_fNoted)
        {
            m_fNoted = true;
            WordPaint n = { this, p, org, !m_fDrawn, false };
            s_paintNotes->push_back(n);
        }
        return;
    }

#if defined (_VSMOD) && defined(_LUA)
    m_layer = Layer;
#endif
    if(!m_str) return;

    if(!m_fDrawn)
    {
        if(!CreatePath()) return;

#ifdef _VSMOD
        m_tp = p;
#endif
        CPoint morg = CPoint((org.x - p.x) * 8, (org.y - p.y) * 8);
#if defined (_VSMOD) && defined(_LUA)
        if(m_style.LuaBeforeTransformHandler.GetLength() > 0) CustomTransform(morg, m_style.LuaBeforeTransformHandler, Layer);
        if(m_style.LuaCustomTransformHandler.GetLength() > 0)
            CustomTransform(morg, m_style.LuaCustomTransformHandler, Layer);
        else
            Transform(morg);
        if(m_style.LuaAfterTransformHandler.GetLength() > 0) CustomTransform(morg, m_style.LuaAfterTransformHandler, Layer);
#else
        Transform(CPoint((org.x - p.x) * 8, (org.y - p.y) * 8));
#endif
#ifdef _VSMOD
        mPathChanged = false;
        if(m_fShaped) UseShapedPath(p);
#endif

        if(!ScanConvert()) return;

        if(m_style.borderStyle == 0 && (m_style.outlineWidthX + m_style.outlineWidthY > 0))
        {
            if(!CreateBorders()) return;
        }
        else if(m_style.borderStyle == 1)
        {
            if(!CreateOpaqueBox()) return;
        }

        m_fDrawn = true;

        if(!Rasterize(p.x & 7, p.y & 7, m_style.fBlur, m_style.fGaussianBlurX, m_style.fGaussianBlurY, FineEdges())) return;
    }
    else if((m_p.x & 7) != (p.x & 7) || (m_p.y & 7) != (p.y & 7))
    {
        Rasterize(p.x & 7, p.y & 7, m_style.fBlur, m_style.fGaussianBlurX, m_style.fGaussianBlurY, FineEdges());
    }

    m_p = p;

#ifdef _VSMOD
    if(m_pOpaqueBox)
    {
        // on a \3d card the box is in the scene with its text, and takes light as it does
        m_pOpaqueBox->m_cam3d = m_cam3d;
        m_pOpaqueBox->m_anchor = m_anchor;
        m_pOpaqueBox->m_mat = m_mat;
        m_pOpaqueBox->m_litSpace = m_litSpace;
    }
#endif
    if(m_pOpaqueBox)
#if defined (_VSMOD) && defined(_LUA)
        m_pOpaqueBox->Paint(p, org, 5);
#else
        m_pOpaqueBox->Paint(p, org);
#endif
}

bool CWord::PaintPath(bool full)
{
    if(!m_str) return false;
    // a box behind the text is left to Paint, and so are transforms in Lua (there is one Lua state)
    if(m_style.borderStyle == 1) return false;
#if defined (_VSMOD) && defined(_LUA)
    if(m_style.LuaBeforeTransformHandler.GetLength() > 0 || m_style.LuaCustomTransformHandler.GetLength() > 0
       || m_style.LuaAfterTransformHandler.GetLength() > 0)
        return false;
#endif
    return !full || CreatePath();
}

void CWord::PaintApart(CPoint p, CPoint org, bool full)
{
    // what Paint does once the outline is made
    if(full)
    {
#ifdef _VSMOD
        m_tp = p;
#endif
        Transform(CPoint((org.x - p.x) * 8, (org.y - p.y) * 8));
#ifdef _VSMOD
        mPathChanged = false;
        if(m_fShaped) UseShapedPath(p);
#endif

        if(!ScanConvert()) return;

        if(m_style.borderStyle == 0 && (m_style.outlineWidthX + m_style.outlineWidthY > 0))
        {
            if(!CreateBorders()) return;
        }

        m_fDrawn = true;

        if(!Rasterize(p.x & 7, p.y & 7, m_style.fBlur, m_style.fGaussianBlurX, m_style.fGaussianBlurY, FineEdges())) return;
    }
    else if((m_p.x & 7) != (p.x & 7) || (m_p.y & 7) != (p.y & 7))
    {
        Rasterize(p.x & 7, p.y & 7, m_style.fBlur, m_style.fGaussianBlurX, m_style.fGaussianBlurY, FineEdges());
    }

    m_p = p;
}

#ifdef _VSMOD
// the outline a tag of the script's own gave the word in place of its glyphs', made relative to where it is painted (p, in
// eighths of a pixel, as Transform leaves the glyphs' in 64ths); nothing left of it, a point that draws nothing
void CWord::UseShapedPath(CPoint p)
{
    m_fShaped = false;
    mPathChanged = true;
    for(int i = 0; i < 4; i++) mPathBox[i] = 0;
    for(int i = 0; i < mPathPoints; i++)
    {
        const double x = mpPathPoints[i].x / 64.0, y = mpPathPoints[i].y / 64.0;
        if(!i || x < mPathBox[0]) mPathBox[0] = x;
        if(!i || y < mPathBox[1]) mPathBox[1] = y;
        if(!i || x > mPathBox[2]) mPathBox[2] = x;
        if(!i || y > mPathBox[3]) mPathBox[3] = y;
    }
    free(mpPathTypes);
    free(mpPathPoints);
    mpPathTypes = NULL;
    mpPathPoints = NULL;
    mPathPoints = 0;
    const size_t n = m_shapedPts.size(), m = n ? n : 2;
    mpPathTypes = (BYTE*)malloc(m);
    mpPathPoints = (POINT*)malloc(m * sizeof(POINT));
    if(!mpPathTypes || !mpPathPoints)
    {
        free(mpPathTypes);
        free(mpPathPoints);
        mpPathTypes = NULL;
        mpPathPoints = NULL;
        return;
    }
    if(n)
    {
        for(size_t k = 0; k < n; k++)
        {
            mpPathTypes[k] = m_shapedTypes[k];
            mpPathPoints[k].x = m_shapedPts[k].x - p.x * 8;
            mpPathPoints[k].y = m_shapedPts[k].y - p.y * 8;
        }
    }
    else
    {
        mpPathTypes[0] = PT_MOVETO;
        mpPathTypes[1] = PT_LINETO;
        mpPathPoints[0].x = mpPathPoints[1].x = 0;
        mpPathPoints[0].y = mpPathPoints[1].y = 0;
    }
    mPathPoints = m;
}
#endif

// paints the words noted in a frame: the outlines one at a time, the rest on all cores
static void PaintNoted(std::vector<WordPaint>& notes)
{
    for(size_t i = 0; i < notes.size(); i++)
    {
        notes[i].w->m_fNoted = false;
        notes[i].ok = notes[i].w->PaintPath(notes[i].full);
    }
    vsfm::ParallelFor((int)notes.size(), [&](int i)
    {
        const WordPaint& n = notes[i];
        if(n.ok) n.w->PaintApart(n.p, n.org, n.full);
    });
    notes.clear();
}

#ifdef _VSMOD
#include <emmintrin.h>

#ifdef _LUA
void CWord::CustomTransform(CPoint org, CString F, int Layer)
{
    CStringA Func(F);
    // Calculate size:
    int minx = INT_MAX, miny = INT_MAX, maxx = -INT_MAX, maxy = -INT_MAX;

    for(int i = 0; i < mPathPoints; i++)
    {
        if(minx > mpPathPoints[i].x) minx = mpPathPoints[i].x;
        if(miny > mpPathPoints[i].y) miny = mpPathPoints[i].y;
        if(maxx < mpPathPoints[i].x) maxx = mpPathPoints[i].x;
        if(maxy < mpPathPoints[i].y) maxy = mpPathPoints[i].y;
    }

    int xsz = max(maxx - minx, 0);
    int ysz = max(maxy - miny, 0);

    for(ptrdiff_t i = 0; i < mPathPoints; i++)
    {
        double x, y, z, xx, yy, zz;

        x = mpPathPoints[i].x;
        y = mpPathPoints[i].y;

        // Find function =D
        lua_getglobal(L, Func);

        // Create line table
        lua_newtable(L);

        // 1 - text, 3 - outline, 4 - shadow, 5 - opaque box, 6 - clip
        LuaAddNumberField(L, "layer", Layer);
        // ID
        LuaAddNumberField(L, "id", m_entry);

        // Geometry
        LuaAddNumberField(L, "minx", minx);
        LuaAddNumberField(L, "maxx", maxx);
        LuaAddNumberField(L, "miny", miny);
        LuaAddNumberField(L, "maxy", maxy);

        // Style
        LuaAddNumberField(L, "frx", m_style.fontAngleX);
        LuaAddNumberField(L, "fry", m_style.fontAngleY);
        LuaAddNumberField(L, "frz", m_style.fontAngleZ);

        LuaAddNumberField(L, "fscx", m_style.fontScaleX);
        LuaAddNumberField(L, "fscy", m_style.fontScaleY);

        LuaAddNumberField(L, "fax", m_style.fontShiftX);
        LuaAddNumberField(L, "fay", m_style.fontShiftY);

        // Size
        lua_newtable(L);
        LuaAddNumberField(L, "w", xsz);
        LuaAddNumberField(L, "h", ysz);
        lua_setfield(L, -2, "size");

        // Pos
        lua_newtable(L);
        LuaAddNumberField(L, "x", x);
        LuaAddNumberField(L, "y", y);
        LuaAddNumberField(L, "z", m_style.mod_z);
        lua_setfield(L, -2, "pos");

        // Org table
        lua_newtable(L);
        LuaAddNumberField(L, "x", org.x);
        LuaAddNumberField(L, "y", org.y);
        lua_setfield(L, -2, "org");

        // User table
        {
            CStringA index;
            index.Format("sub_%d", m_entry);
            lua_getglobal(L, index);
            if(lua_istable(L, -1))
                lua_setfield(L, -2, "user");
            else
                lua_pop(L, 1);
        }

        if (lua_pcall(L, 1, 1, 0) != 0)
        {
	        // error
	        CString ErrorText = L"Error: ";
	        CString LuaErrorText(lua_tostring(L, -1));
            lua_pop(L, 1);
	        LuaError(ErrorText + LuaErrorText);
        }
        else
        {
	        // Retrieve result
	        if (!lua_istable(L, -1))
		        LuaError(L"Line function must return a table");
	        else
	        {
                if(LuaIsNumber(L, L"x")) mpPathPoints[i].x = LuaGetFloat(L, L"x");
                if(LuaIsNumber(L, L"y")) mpPathPoints[i].y = LuaGetFloat(L, L"y");
	        }
            lua_pop(L, 1);
        }
    }
}
#endif
#endif

#ifdef _VSMOD
// solves the 3 x 3 system A x = b; false when it is (nearly) singular
static bool Solve3(const double A0[3][3], const double b0[3], double x[3])
{
    double A[3][4];
    for(int i = 0; i < 3; i++)
    {
        for(int j = 0; j < 3; j++) A[i][j] = A0[i][j];
        A[i][3] = b0[i];
    }
    double scale = 0;
    for(int i = 0; i < 3; i++) for(int j = 0; j < 3; j++) scale = max(scale, fabs(A[i][j]));
    if(scale <= 0) return false;
    for(int c = 0; c < 3; c++)
    {
        int p = c;
        for(int i = c + 1; i < 3; i++) if(fabs(A[i][c]) > fabs(A[p][c])) p = i;
        if(fabs(A[p][c]) < 1e-12 * scale) return false;
        if(p != c) for(int j = 0; j < 4; j++) std::swap(A[p][j], A[c][j]);
        for(int i = 0; i < 3; i++)
        {
            if(i == c) continue;
            const double f = A[i][c] / A[c][c];
            for(int j = c; j < 4; j++) A[i][j] -= f * A[c][j];
        }
    }
    for(int i = 0; i < 3; i++) x[i] = A[i][3] / A[i][i];
    return true;
}

// \3d: the word is a flat card in the scene, turned by \frx \fry \frz about \org, at the depth \pos(x,y,z) or \z gives
// it (script pixels), seen through the frame's camera Scene().cams[m_cam3d]. Its points end up relative to m_anchor, where
// its line puts the word's body.
void CWord::Transform3D(CPoint org)
{
    const Cam3D& cam = Scene().cams[m_cam3d];
    if(cam.bends())
        SubdividePath(64 * 6); // straight edges get a point every 6 pixels to bend at

    const double scalex = isOpaqueBox ? 1 : m_style.fontScaleX / 100;
    const double scaley = isOpaqueBox ? 1 : m_style.fontScaleY / 100;
    const double caz = cos(CAM_PI / 180 * m_style.fontAngleZ), saz = sin(CAM_PI / 180 * m_style.fontAngleZ);
    const double cax = cos(CAM_PI / 180 * m_style.fontAngleX), sax = sin(CAM_PI / 180 * m_style.fontAngleX);
    const double cay = cos(CAM_PI / 180 * m_style.fontAngleY), say = sin(CAM_PI / 180 * m_style.fontAngleY);
    // in 1/64 pixels on the frame: \org, and the word's place
    const double ox = m_tp.x * 8.0 + org.x, oy = m_tp.y * 8.0 + org.y;
    const double ax = m_anchor.x * 8.0, ay = m_anchor.y * 8.0;
    const double z0 = m_style.mod_z / 80 * (m_scalex + m_scaley) / 2; // \z and \pos(x,y,z) keep it times 80
    // \distort moves the corners of the word's box, \rnd each point by chance, \ortho turns without depth: all three
    // as Transform does them for a flat line, and in its order, so that a card seen straight on is that line
    const bool ortho = m_style.mod_ortho;
    const bool distort = m_style.mod_distort.enabled;
    double dminx = 0, dminy = 0, dxsz = 0, dysz = 0;
    if(distort)
    {
        LONG lox = LONG_MAX, loy = LONG_MAX, hix = LONG_MIN, hiy = LONG_MIN;
        for(int i = 0; i < mPathPoints; i++)
        {
            lox = min(lox, mpPathPoints[i].x);
            loy = min(loy, mpPathPoints[i].y);
            hix = max(hix, mpPathPoints[i].x);
            hiy = max(hiy, mpPathPoints[i].y);
        }
        if(mPathPoints > 0)
        {
            dminx = lox;
            dminy = loy;
            dxsz = max((double)hix - lox, 0.0);
            dysz = max((double)hiy - loy, 0.0);
        }
    }
    const double d1x = m_style.mod_distort.pointsx[0], d1y = m_style.mod_distort.pointsy[0];
    const double d2x = m_style.mod_distort.pointsx[1], d2y = m_style.mod_distort.pointsy[1];
    const double d3x = m_style.mod_distort.pointsx[2], d3y = m_style.mod_distort.pointsy[2];
    auto most = [](double r) { return r > 0 ? min(r, 64000.0) : 0.0; };
    const double xrnd = most(m_style.mod_rand.X) * m_scalex;
    const double yrnd = most(m_style.mod_rand.Y) * m_scaley;
    const double zrnd = most(m_style.mod_rand.Z) * (m_scalex + m_scaley) / 2;
    auto chance = [](double r) { return r > 0 ? r * (1 - 2.0 * rand() / RAND_MAX) : 0.0; };
    srand(m_style.mod_rand.Seed);

    const size_t n = mPathPoints;
    std::vector<double> pc(n * 3); // the points as the camera sees them
    std::vector<double> wps(n * 3), un(n), vn(n); // \shutter: the points in the scene, and where they are seen
    double mx = 0, my = 0, mz = 0;
    double wlo[3] = {1e300, 1e300, 1e300}, whi[3] = {-1e300, -1e300, -1e300}; // the card's box in the scene
    for(size_t i = 0; i < n; i++)
    {
        double x = mpPathPoints[i].x, y = mpPathPoints[i].y;
        if(distort && dxsz > 0 && dysz > 0)
        {
            const double u = (x - dminx) / dxsz, v = (y - dminy) / dysz;
            x = dminx + (d1x * u + d3x * v + (d2x - d1x - d3x) * u * v) * dxsz;
            y = dminy + (d1y * u + d3y * v + (d2y - d1y - d3y) * u * v) * dysz;
        }
        x += chance(xrnd);
        y += chance(yrnd);
        const double zr = chance(zrnd); // out of the card's plane, before it is turned
        const double _x = x;
        x = scalex * (x + m_style.fontShiftX * y) + ax - ox;
        y = scaley * (y + m_style.fontShiftY * _x) + ay - oy;
        // \frz, \frx, \fry, as for a flat line, the card's own depth starting at 0
        const double xx = x * caz + y * saz;
        const double yy = -(x * saz - y * caz);
        const double y2 = yy * cax + zr * sax, z2 = yy * sax - zr * cax;
        // \ortho: the turned card is pressed flat again, to the depth it stands at
        const double x3 = xx * cay + z2 * say, z3 = ortho ? 0 : xx * say - z2 * cay;
        double* q = &pc[3 * i];
        const double wp[3] = {(x3 + ox) / 64, (y2 + oy) / 64, z3 / 64 + z0};
        for(int k = 0; k < 3; k++) wps[3 * i + k] = wp[k];
        for(int k = 0; k < 3; k++)
        {
            wlo[k] = min(wlo[k], wp[k]);
            whi[k] = max(whi[k], wp[k]);
        }
        cam.view(wp[0], wp[1], wp[2], q[0], q[1], q[2]);
        mx += q[0];
        my += q[1];
        mz += q[2];
    }
    mLensR = 0;
    mMotionOn = 0;
    mKeepSharp = 0;
    mLit.on = mLit.geo = 0;
    mLit.castOnly = m_mat.cast == 2;
    if(n == 0) return;
    mx /= n;
    my /= n;
    mz /= n;

    // behind a perspective camera, or so close that it would cover the frame many times over: not drawn
    bool hide = cam.lens == 0 && mz < 1;
    if(!hide)
    {
        LONG x0 = LONG_MAX, y0 = LONG_MAX, x1 = LONG_MIN, y1 = LONG_MIN;
        for(size_t i = 0; i < n; i++)
        {
            double u, v;
            cam.project(pc[3 * i], pc[3 * i + 1], pc[3 * i + 2], u, v);
            un[i] = u;
            vn[i] = v;
            u = u * 64 - ax;
            v = v * 64 - ay;
            u = max(-1e8, min(1e8, u));
            v = max(-1e8, min(1e8, v));
            const LONG lx = (LONG)floor(u + 0.5), ly = (LONG)floor(v + 0.5);
            mpPathPoints[i].x = lx;
            mpPathPoints[i].y = ly;
            x0 = min(x0, lx);
            y0 = min(y0, ly);
            x1 = max(x1, lx);
            y1 = max(y1, ly);
        }
        hide = (x1 - x0) > cam.cx * 2 * 64 * 4 || (y1 - y0) > cam.cy * 2 * 64 * 4;
    }
    if(hide)
    {
        for(size_t i = 0; i < n; i++) mpPathPoints[i].x = mpPathPoints[i].y = 0;
        return;
    }
    mLensR = (float)min(cam.blur(mz), 200.0);
    mLensBlades = cam.blades;
    mLensAngle = cam.bladeAngle;
    mLensGain = cam.gain;

    // \shutter: where the cameras of the frames before and after see the word's points, as moves on the frame fitted
    // over the word as d = a + b x + c y (pixels; x, y its points as the rasterizer has them, relative to its anchor)
    if(cam.sh1 > cam.sh0 && m_cam3d < (int)Scene().camMotion.size())
    {
        const CamMotion& mo = Scene().camMotion[m_cam3d];
        double fit[2][6] = {{0}};
        int got[2] = {0, 0};
        for(int side = 0; side < 2; side++)
        {
            if(!(side ? mo.next : mo.prev)) continue;
            const Cam3D& c2 = side ? mo.n : mo.p;
            double S[3][3] = {{0}}, Bx[3] = {0}, By[3] = {0};
            int cnt = 0;
            for(size_t i = 0; i < n; i++)
            {
                double xc, yc, zc, u2, v2;
                c2.view(wps[3 * i], wps[3 * i + 1], wps[3 * i + 2], xc, yc, zc);
                if(c2.lens == 0 && zc < 1) continue;
                c2.project(xc, yc, zc, u2, v2);
                const double f[3] = {1, mpPathPoints[i].x / 64.0, mpPathPoints[i].y / 64.0};
                const double dx = u2 - un[i], dy = v2 - vn[i];
                for(int a = 0; a < 3; a++)
                {
                    for(int b = 0; b < 3; b++) S[a][b] += f[a] * f[b];
                    Bx[a] += f[a] * dx;
                    By[a] += f[a] * dy;
                }
                cnt++;
            }
            if(cnt == 0) continue;
            double cx[3], cy[3];
            if(!Solve3(S, Bx, cx) || !Solve3(S, By, cy))
            {
                // too few points apart: the mean move
                cx[0] = Bx[0] / cnt;
                cy[0] = By[0] / cnt;
                cx[1] = cx[2] = cy[1] = cy[2] = 0;
            }
            for(int k = 0; k < 3; k++)
            {
                fit[side][k] = cx[k];
                fit[side][3 + k] = cy[k];
            }
            got[side] = 1;
        }
        if(got[0] || got[1])
        {
            // a camera only on one side: it goes on as it went
            for(int k = 0; k < 6; k++)
            {
                if(!got[0]) fit[0][k] = -fit[1][k];
                if(!got[1]) fit[1][k] = -fit[0][k];
            }
            for(int s2 = 0; s2 < 2; s2++) for(int k = 0; k < 6; k++) mMo[s2][k] = (float)fit[s2][k];
            mSh0 = (float)cam.sh0;
            mSh1 = (float)cam.sh1;
            mMotionOn = 1;
        }
    }

    // \light: a scene with lights lights the card, at the point of its plane under each pixel; the card's place
    // in the scene is kept for every seen card, as \cast needs it too
    bool lights = false;
    for(size_t k = 0; k < SceneLights().size() && !lights; k++)
        lights = SceneLights()[k].space == m_litSpace;
    {
        Lit3D& L = mLit;
        L.on = lights && m_mat.accepts;
        L.geo = 1;
        L.space = m_litSpace;
        L.lens = cam.lens;
        for(int k = 0; k < 3; k++)
        {
            L.c[k] = (float)cam.c[k];
            L.r[k] = (float)cam.r[k];
            L.d[k] = (float)cam.d[k];
            L.f[k] = (float)cam.f[k];
        }
        L.cx = (float)cam.cx;
        L.cy = (float)cam.cy;
        L.zoom = (float)cam.zoom;
        L.ortho = (float)cam.ortho;
        // the card's right and down as \frz \frx \fry turn them; its normal is their cross product
        // (\ortho leaves them no depth: the card faces along z)
        const double ux[3] = {caz * cay - saz * sax * say, -saz * cax, ortho ? 0 : caz * say + saz * sax * cay};
        const double uy[3] = {saz * cay + caz * sax * say, caz * cax, ortho ? 0 : saz * say - caz * sax * cay};
        double nn[3] = {ux[1] * uy[2] - ux[2] * uy[1], ux[2] * uy[0] - ux[0] * uy[2], ux[0] * uy[1] - ux[1] * uy[0]};
        const double nl = sqrt(nn[0] * nn[0] + nn[1] * nn[1] + nn[2] * nn[2]);
        for(int k = 0; k < 3; k++) L.n[k] = (float)(nn[k] / (nl > 0 ? nl : 1));
        L.p0[0] = (float)(ox / 64);
        L.p0[1] = (float)(oy / 64);
        L.p0[2] = (float)z0;
        L.mat = m_mat;
        // a sphere around the card's box, widened by what its border, blur and lens spread
        const double grow = (m_style.outlineWidthX + m_style.outlineWidthY) / 16 + 3 * max(m_style.fGaussianBlurX, m_style.fGaussianBlurY)
                            + m_style.fBlur * 2 + mLensR + 4;
        double r2 = 0;
        for(int k = 0; k < 3; k++)
        {
            L.sc[k] = (float)((wlo[k] + whi[k]) / 2);
            r2 += (whi[k] - wlo[k]) * (whi[k] - wlo[k]) / 4;
        }
        L.sr = (float)(sqrt(r2) + grow);
    }
    mKeepSharp = Patterned();
}

int CWord::Patterned() const
{
    const MOD_GRADIENT& g = m_style.mod_grad;
    int most = mLit.on || m_ktype == 1 || (g.borders && g.borders->count) ? 2 : m_layered;
    for(int i = 0; i < 4; i++) if(g.mode[i]) most = max(most, g.mode[i] == 3 && g.noise[i].screen == 1 ? 1 : 2);
    if(g.maskOn == 1) most = max(most, g.mask.screen == 1 ? 1 : 2);
    for(size_t k = 0; g.made && k < g.made->uses.size(); k++) most = max(most, g.made->uses[k].tag->OnWord() ? 2 : 1);
    return most;
}
#endif

#ifdef _VSMOD
// where Transform or Transform3D takes the point (x, y) of the glyphs, but for \rnd and \distort: all in 64ths of a
// pixel, (u, v) from the word's anchor. False: it is behind the camera
bool CWord::SeenAt(double x, double y, CPoint org, double& u, double& v) const
{
    const double scalex = isOpaqueBox ? 1 : m_style.fontScaleX / 100, scaley = isOpaqueBox ? 1 : m_style.fontScaleY / 100;
    return SeenFrom(scalex * (x + m_style.fontShiftX * y), scaley * (y + m_style.fontShiftY * x), org, u, v);
}

bool CWord::Turned() const
{
    return (m_cam3d >= 0 && m_cam3d < (int)Scene().cams.size()) || m_style.fontAngleX != 0 || m_style.fontAngleY != 0
           || m_style.fontAngleZ != 0 || m_style.mod_z != 0;
}

// the same from where the point would be if the word were not turned (64ths of a pixel from its anchor)
bool CWord::SeenFrom(double x, double y, CPoint org, double& u, double& v) const
{
    const double caz = cos(CAM_PI / 180 * m_style.fontAngleZ), saz = sin(CAM_PI / 180 * m_style.fontAngleZ);
    const double cax = cos(CAM_PI / 180 * m_style.fontAngleX), sax = sin(CAM_PI / 180 * m_style.fontAngleX);
    const double cay = cos(CAM_PI / 180 * m_style.fontAngleY), say = sin(CAM_PI / 180 * m_style.fontAngleY);
    const bool card = m_cam3d >= 0 && m_cam3d < (int)Scene().cams.size();
    const double ox = m_tp.x * 8.0 + org.x, oy = m_tp.y * 8.0 + org.y, ax = m_anchor.x * 8.0, ay = m_anchor.y * 8.0;
    const double z = card ? 0 : m_style.mod_z * (m_scalex + m_scaley) / 2;
    const double px = (x + (card ? ax - ox : -org.x)) / (card ? 1 : m_par);
    const double py = y + (card ? ay - oy : -org.y);
    const double xx = px * caz + py * saz, yy = py * caz - px * saz;
    const double y2 = yy * cax + z * sax, z2 = yy * sax - z * cax;
    const double x3 = xx * cay + z2 * say, z3 = m_style.mod_ortho ? 0 : xx * say - z2 * cay;
    if(card)
    {
        const Cam3D& cam = Scene().cams[m_cam3d];
        double xc, yc, zc;
        cam.view((x3 + ox) / 64, (y2 + oy) / 64, z3 / 64 + m_style.mod_z / 80 * (m_scalex + m_scaley) / 2, xc, yc, zc);
        if(cam.lens == 0 && zc < 1) return false;
        cam.project(xc, yc, zc, u, v);
        u = u * 64 - ax;
        v = v * 64 - ay;
        return true;
    }
    const double zoomx = EyeX(), zoomy = EyeY();
    if(z3 + zoomx < 1000 || z3 + zoomy < 1000) return false;
    u = x3 * zoomx / (z3 + zoomx) * m_par + org.x;
    v = y2 * zoomy / (z3 + zoomy) + org.y;
    return true;
}

// the unit square to four points (top left, top right, bottom right, bottom left; Heckbert 1989), and back by its
// adjugate, whose third row is more than 0 at the middle of the square. False: they lie on a line
static bool SquareTo(const double q[4][2], double to[9], double back[9])
{
    const double dx1 = q[1][0] - q[2][0], dx2 = q[3][0] - q[2][0], sx = q[0][0] - q[1][0] + q[2][0] - q[3][0];
    const double dy1 = q[1][1] - q[2][1], dy2 = q[3][1] - q[2][1], sy = q[0][1] - q[1][1] + q[2][1] - q[3][1];
    const double den = dx1 * dy2 - dx2 * dy1;
    if(!(fabs(den) > 1e-9 * (dx1 * dx1 + dy1 * dy1 + dx2 * dx2 + dy2 * dy2))) return false;
    const double g = (sx * dy2 - dx2 * sy) / den, h = (dx1 * sy - sx * dy1) / den;
    const double a = q[1][0] - q[0][0] + g * q[1][0], b = q[3][0] - q[0][0] + h * q[3][0], c = q[0][0];
    const double d = q[1][1] - q[0][1] + g * q[1][1], e = q[3][1] - q[0][1] + h * q[3][1], f = q[0][1];
    const double there[9] = {a, b, c, d, e, f, g, h, 1};
    const double way[9] = {e - f * h, c * h - b, b * f - c * e, f * g - d, a - c * g, c * d - a * f, d * h - e * g, b * g - a * h, a * e - b * d};
    const double w = g / 2 + h / 2 + 1, mx = (a / 2 + b / 2 + c) / w, my = (d / 2 + e / 2 + f) / w;
    const double s = way[6] * mx + way[7] * my + way[8];
    if(!(s != 0) || !(fabs(s) < 1e300)) return false;
    for(int k = 0; k < 9; k++)
    {
        to[k] = there[k];
        back[k] = way[k] / s;
    }
    return true;
}

bool CWord::PlaneOf(CPoint p, CPoint org, const double box[4], double to[9], double from[9]) const
{
    const CPoint morg((org.x - p.x) * 8, (org.y - p.y) * 8);
    const double mid[2] = {(box[0] + box[2]) / 2, (box[1] + box[3]) / 2};
    const double half[2] = {max((box[2] - box[0]) / 2, 0.5), max((box[3] - box[1]) / 2, 0.5)};
    // (as in FindFace: a corner behind the camera takes a smaller box)
    for(double part = 1; part > 0.01; part /= 2)
    {
        const double wide = 2 * part * half[0], high = 2 * part * half[1], x0 = mid[0] - wide / 2, y0 = mid[1] - high / 2;
        double q[4][2], unit[9], back[9];
        bool all = true;
        for(int k = 0; k < 4 && all; k++)
        {
            const double x = x0 + (k == 1 || k == 2 ? wide : 0), y = y0 + (k >= 2 ? high : 0);
            all = SeenFrom(x * 64 - p.x * 8.0, y * 64 - p.y * 8.0, morg, q[k][0], q[k][1]);
            q[k][0] = (q[k][0] + p.x * 8.0) / 64;
            q[k][1] = (q[k][1] + p.y * 8.0) / 64;
        }
        if(!all) continue;
        if(!SquareTo(q, unit, back)) return false;
        for(int k = 0; k < 3; k++)
        {
            to[k] = back[k] * wide + back[6 + k] * x0;
            to[3 + k] = back[3 + k] * high + back[6 + k] * y0;
            to[6 + k] = back[6 + k];
            from[3 * k] = unit[3 * k] / wide;
            from[3 * k + 1] = unit[3 * k + 1] / high;
            from[3 * k + 2] = unit[3 * k + 2] - from[3 * k] * x0 - from[3 * k + 1] * y0;
        }
        return true;
    }
    return false;
}

// the way back from the picture to the glyphs, from where the four corners of their box are seen (before Transform
// changes their points). Exact for a flat word and a card under a lens that keeps lines straight
void CWord::FindFace(CPoint org)
{
    mFaceOn = false;
    if(mPathPoints == 0) return;
    double lo[2] = {1e300, 1e300}, hi[2] = {-1e300, -1e300};
    const double flatx = (isOpaqueBox ? 1 : m_style.fontScaleX / 100) / 64, flaty = (isOpaqueBox ? 1 : m_style.fontScaleY / 100) / 64;
    for(int k = 0; k < 4; k++) m_flat[k] = k < 2 ? 1e300 : -1e300;
    for(size_t i = 0; i < mPathPoints; i++)
    {
        const double x = mpPathPoints[i].x, y = mpPathPoints[i].y;
        lo[0] = min(lo[0], x);
        lo[1] = min(lo[1], y);
        hi[0] = max(hi[0], x);
        hi[1] = max(hi[1], y);
        const double fx = flatx * (x + m_style.fontShiftX * y), fy = flaty * (y + m_style.fontShiftY * x);
        m_flat[0] = min(m_flat[0], fx);
        m_flat[1] = min(m_flat[1], fy);
        m_flat[2] = max(m_flat[2], fx);
        m_flat[3] = max(m_flat[3], fy);
    }
    // the box behind text is drawn with the text's scale in it
    const double bx = isOpaqueBox && m_style.fontScaleX > 0 ? m_style.fontScaleX / 100 : 1;
    const double by = isOpaqueBox && m_style.fontScaleY > 0 ? m_style.fontScaleY / 100 : 1;
    mFaceSize[0] = (hi[0] - lo[0]) / 64 / bx;
    mFaceSize[1] = (hi[1] - lo[1]) / 64 / by;
    const double mid[2] = {(lo[0] + hi[0]) / 2, (lo[1] + hi[1]) / 2};
    const double half[2] = {max((hi[0] - lo[0]) / 2, 32.0), max((hi[1] - lo[1]) / 2, 32.0)};
    const MOD_DISTORT& ds = m_style.mod_distort;
    const bool distort = ds.enabled && hi[0] > lo[0] && hi[1] > lo[1];
    // a corner behind the camera: the same plane by a smaller box
    for(double part = 1; part > 0.01; part /= 2)
    {
        double q[4][2]; // seen: top left, top right, bottom right, bottom left; pixels
        bool all = true;
        for(int k = 0; k < 4 && all; k++)
        {
            const double sx = k == 1 || k == 2 ? part : -part, sy = k >= 2 ? part : -part;
            double x = mid[0] + sx * half[0], y = mid[1] + sy * half[1];
            if(distort)
            {
                const double s = (sx + 1) / 2, t = (sy + 1) / 2;
                x = lo[0] + (ds.pointsx[0] * s + ds.pointsx[2] * t + (ds.pointsx[1] - ds.pointsx[0] - ds.pointsx[2]) * s * t) * 2 * half[0];
                y = lo[1] + (ds.pointsy[0] * s + ds.pointsy[2] * t + (ds.pointsy[1] - ds.pointsy[0] - ds.pointsy[2]) * s * t) * 2 * half[1];
            }
            all = SeenAt(x, y, org, q[k][0], q[k][1]);
            q[k][0] /= 64;
            q[k][1] /= 64;
        }
        if(!all) continue;
        double unit[9], back[9];
        if(!SquareTo(q, unit, back)) return; // seen from its edge: no way back
        // from the unit square to the glyphs, from the middle of their box, at 100 percent
        const double wide = 2 * part * half[0] / 64 / bx, high = 2 * part * half[1] / 64 / by;
        const double x0 = -wide / 2, y0 = -high / 2;
        for(int k = 0; k < 3; k++)
        {
            mFace[k] = back[k] * wide + back[6 + k] * x0;
            mFace[3 + k] = back[3 + k] * high + back[6 + k] * y0;
            mFace[6 + k] = back[6 + k];
        }
        mFaceOn = true;
        return;
    }
}
#endif

void CWord::Transform(CPoint org)
{
#ifdef _VSMOD
    mFaceOn = false;
    if(m_wantsFace || m_style.mod_grad.wantsFace()) FindFace(org);
    if(m_cam3d >= 0 && m_cam3d < (int)Scene().cams.size())
    {
        Transform3D(org);
        return;
    }
#endif
    double scalex = isOpaqueBox ? 1 : m_style.fontScaleX / 100;
    double scaley = isOpaqueBox ? 1 : m_style.fontScaleY / 100;
    const double xzoomf = EyeX();
    const double yzoomf = EyeY();

    double caz = cos((3.1415 / 180) * m_style.fontAngleZ);
    double saz = sin((3.1415 / 180) * m_style.fontAngleZ);
    double cax = cos((3.1415 / 180) * m_style.fontAngleX);
    double sax = sin((3.1415 / 180) * m_style.fontAngleX);
    double cay = cos((3.1415 / 180) * m_style.fontAngleY);
    double say = sin((3.1415 / 180) * m_style.fontAngleY);

#ifdef _VSMOD
    // \rnd: how far each point of the outline may go, in 64ths of a pixel of the frame; 1000 script pixels at most
    const double scalez = (m_scalex + m_scaley) / 2;
    auto most = [](double r) { return r > 0 ? min(r, 64000.0) : 0.0; };
    double xrnd = most(m_style.mod_rand.X) * m_scalex;
    double yrnd = most(m_style.mod_rand.Y) * m_scaley;
    double zrnd = most(m_style.mod_rand.Z) * scalez;
    auto chance = [](double r) { return r > 0 ? r * (1 - 2.0 * rand() / RAND_MAX) : 0.0; };
    const double depth = m_style.mod_z * scalez;

    bool ortho = m_style.mod_ortho;

    srand(m_style.mod_rand.Seed);
    // CPUID from VDub
    bool fSSE2 = !!(g_cpuid.m_flags & CCpuID::sse2);

    // SSE code
    // speed up ~1.5-1.7x
    if(fSSE2)
    {
        __m128 __xshift = _mm_set_ps1(m_style.fontShiftX);
        __m128 __yshift = _mm_set_ps1(m_style.fontShiftY);

        __m128 __xorg = _mm_set_ps1(org.x);
        __m128 __yorg = _mm_set_ps1(org.y);

        const __m128 __par = _mm_set_ps1((float)m_par), __unpar = _mm_set_ps1((float)(1 / m_par));
        __m128 __xscale = _mm_set_ps1(scalex);
        __m128 __yscale = _mm_set_ps1(scaley);
        const __m128 __xzoomf = _mm_set_ps1((float)xzoomf);
        const __m128 __yzoomf = _mm_set_ps1((float)yzoomf);
        const __m128 __1000 = _mm_set_ps1(1000.0f);

        __m128 __xsz = _mm_setzero_ps();
        __m128 __ysz = _mm_setzero_ps();

        __m128 __dst1x, __dst1y, __dst213x, __dst213y, __dst3x, __dst3y;

        __m128 __miny;
        __m128 __minx = _mm_set_ps(INT_MAX, INT_MAX, 0, 0);
        __m128 __max = _mm_set_ps(-INT_MAX, -INT_MAX, 1, 1);

        bool is_dist = m_style.mod_distort.enabled;
        if(is_dist)
        {
            for(int i = 0; i < mPathPoints; i++)
            {
                __m128 __point = _mm_set_ps(mpPathPoints[i].x, mpPathPoints[i].y, 0, 0);
                __minx = _mm_min_ps(__minx, __point);
                __max = _mm_max_ps(__max, __point);
            }

            __m128 __zero = _mm_setzero_ps();
            __max = _mm_sub_ps(__max, __minx); // xsz, ysz, 1, 1
            __max = _mm_max_ps(__max, __zero);

            __xsz = _mm_shuffle_ps(__max, __max, _MM_SHUFFLE(3,3,3,3));
            __ysz = _mm_shuffle_ps(__max, __max, _MM_SHUFFLE(2,2,2,2));

            __miny = _mm_shuffle_ps(__minx, __minx, _MM_SHUFFLE(2,2,2,2));
            __minx = _mm_shuffle_ps(__minx, __minx, _MM_SHUFFLE(3,3,3,3));

            __dst1x = _mm_set_ps1(m_style.mod_distort.pointsx[0]);
            __dst1y = _mm_set_ps1(m_style.mod_distort.pointsy[0]);
            __dst3x = _mm_set_ps1(m_style.mod_distort.pointsx[2]);
            __dst3y = _mm_set_ps1(m_style.mod_distort.pointsy[2]);
            __dst213x = _mm_set_ps1(m_style.mod_distort.pointsx[1]); // 2 - 1 - 3
            __dst213x = _mm_sub_ps(__dst213x, __dst1x);
            __dst213x = _mm_sub_ps(__dst213x, __dst3x);

            __dst213y = _mm_set_ps1(m_style.mod_distort.pointsy[1]);
            __dst213y = _mm_sub_ps(__dst213y, __dst1y);
            __dst213y = _mm_sub_ps(__dst213y, __dst3y); 
        }

        __m128 __caz = _mm_set_ps1(caz);
        __m128 __saz = _mm_set_ps1(saz);
        __m128 __cax = _mm_set_ps1(cax);
        __m128 __sax = _mm_set_ps1(sax);
        __m128 __cay = _mm_set_ps1(cay);
        __m128 __say = _mm_set_ps1(say);

        // this can be paralleled for openmp
        int mPathPointsD4 = mPathPoints / 4;
        int mPathPointsM4 = mPathPoints % 4;

        for(ptrdiff_t i = 0; i < mPathPointsD4 + 1; i++)
        {
            __m128 __pointx, __pointy;
            // we cann't use load .-.
            if(i == mPathPointsD4) // last cycle
            {
                switch(mPathPointsM4)
                {
                case 0: continue;
                case 1:
                    __pointx = _mm_set_ps(mpPathPoints[4 * i + 0].x, 0, 0, 0);
                    __pointy = _mm_set_ps(mpPathPoints[4 * i + 0].y, 0, 0, 0);
                    break;
                case 2:
                    __pointx = _mm_set_ps(mpPathPoints[4 * i + 0].x, mpPathPoints[4 * i + 1].x, 0, 0);
                    __pointy = _mm_set_ps(mpPathPoints[4 * i + 0].y, mpPathPoints[4 * i + 1].y, 0, 0);
                    break;
                case 3:
                    __pointx = _mm_set_ps(mpPathPoints[4 * i + 0].x, mpPathPoints[4 * i + 1].x, mpPathPoints[4 * i + 2].x, 0);
                    __pointy = _mm_set_ps(mpPathPoints[4 * i + 0].y, mpPathPoints[4 * i + 1].y, mpPathPoints[4 * i + 2].y, 0);
                    break;
                }
            }
            else
            {
                // 
                __pointx = _mm_set_ps(mpPathPoints[4 * i + 0].x, mpPathPoints[4 * i + 1].x, mpPathPoints[4 * i + 2].x, mpPathPoints[4 * i + 3].x);
                __pointy = _mm_set_ps(mpPathPoints[4 * i + 0].y, mpPathPoints[4 * i + 1].y, mpPathPoints[4 * i + 2].y, mpPathPoints[4 * i + 3].y);
            }
            __m128 __pointz = _mm_set_ps1(depth);

            // distort
            if(is_dist)
            {
                //P = P0 + (P1 - P0)u + (P3 - P0)v + (P0 + P2 - P1 - P3)uv
                __m128 __u = _mm_sub_ps(__pointx, __minx);
                __m128 __v = _mm_sub_ps(__pointy, __miny);
                __m128 __1_xsz = _mm_rcp_ps(__xsz);
                __m128 __1_ysz = _mm_rcp_ps(__ysz);
                __u = _mm_mul_ps(__u, __1_xsz);
                __v = _mm_mul_ps(__v, __1_ysz);

                // x
                __pointx = _mm_mul_ps(__dst213x, __u);
                __pointx = _mm_mul_ps(__pointx, __v);

                __m128 __tmpx = _mm_mul_ps(__dst3x, __v);
                __pointx = _mm_add_ps(__pointx, __tmpx);
                __tmpx = _mm_mul_ps(__dst1x, __u);
                __pointx = _mm_add_ps(__pointx, __tmpx);

                __pointx = _mm_mul_ps(__pointx, __xsz);
                __pointx = _mm_add_ps(__pointx, __minx);

                // y
                __pointy = _mm_mul_ps(__dst213y, __u);
                __pointy = _mm_mul_ps(__pointy, __v);

                __m128 __tmpy = _mm_mul_ps(__dst3y, __v);
                __pointy = _mm_add_ps(__pointy, __tmpy);
                __tmpy = _mm_mul_ps(__dst1y, __u);
                __pointy = _mm_add_ps(__pointy, __tmpy);

                __pointy = _mm_mul_ps(__pointy, __ysz);
                __pointy = _mm_add_ps(__pointy, __miny);
            }

            // randomize
            if(xrnd!=0 || yrnd!=0 || zrnd!=0)
            {
                __declspec(align(16)) float rx[4], ry[4], rz[4]; 
                for(int k = 3; k >= 0; k--) // the first point lies in the highest place
                {
                    rx[k] = chance(xrnd);
                    ry[k] = chance(yrnd);
                    rz[k] = chance(zrnd);
                }

                if(xrnd!=0)
                {
                    __m128 __rx = _mm_load_ps(rx);
                    __pointx = _mm_add_ps(__pointx, __rx);
                }

                if(yrnd!=0)
                {
                    __m128 __ry = _mm_load_ps(ry);
                    __pointy = _mm_add_ps(__pointy, __ry);
                }

                if(zrnd!=0)
                {
                    __m128 __rz = _mm_load_ps(rz);
                    __pointz = _mm_add_ps(__pointz, __rz);
                }
            }

            // scale and shift
            __m128 __tmpx;
            if(m_style.fontShiftX!=0)
            {
                __tmpx = _mm_mul_ps(__xshift, __pointy);
                __tmpx = _mm_add_ps(__tmpx, __pointx);
            }
            else
            {
                __tmpx = __pointx;
            }
            __tmpx = _mm_mul_ps(__tmpx, __xscale);
            __tmpx = _mm_mul_ps(_mm_sub_ps(__tmpx, __xorg), __unpar);

            __m128 __tmpy;
            if(m_style.fontShiftY!=0)
            {
                __tmpy = _mm_mul_ps(__yshift, __pointx);
                __tmpy = _mm_add_ps(__tmpy, __pointy);
            }
            else
            {
                __tmpy = __pointy;
            }
            __tmpy = _mm_mul_ps(__tmpy, __yscale);
            __tmpy = _mm_sub_ps(__tmpy, __yorg);

            // rotate
            __m128 __xx = _mm_mul_ps(__tmpx, __caz);
            __m128 __yy = _mm_mul_ps(__tmpy, __saz);
            __pointx = _mm_add_ps(__xx, __yy);
            __xx = _mm_mul_ps(__tmpx, __saz);
            __yy = _mm_mul_ps(__tmpy, __caz);
            __pointy = _mm_sub_ps(__yy, __xx);

            __m128 __zz = _mm_mul_ps(__pointz, __sax);
            __yy = _mm_mul_ps(__pointy, __cax);
            __tmpy = __pointy;
            __pointy = _mm_add_ps(__yy, __zz);
            __zz = _mm_mul_ps(__pointz, __cax);
            __yy = _mm_mul_ps(__tmpy, __sax);
            __pointz = _mm_sub_ps(__yy, __zz);

            __xx = _mm_mul_ps(__pointx, __cay);
            __zz = _mm_mul_ps(__pointz, __say);
            __tmpx = __pointx;
            __pointx = _mm_add_ps(__xx, __zz);
            if (ortho)
            {// vpatch v001. Orthogonal 2D projection
                __pointz = _mm_set_ps1(0);
            }
            else
            {
                __xx = _mm_mul_ps(__tmpx, __say);
                __zz = _mm_mul_ps(__pointz, __cay);
                __pointz = _mm_sub_ps(__xx, __zz);
            }

            __m128 __tmpzz = _mm_add_ps(__pointz, __xzoomf); // zz + xzoomf

            __xx = _mm_mul_ps(__pointx, __xzoomf);       // xx * xzoomf
            __pointx = _mm_div_ps(__xx, _mm_max_ps(__tmpzz, __1000)); // x = (xx * xzoomf) / std::max((zz + xzoomf), 1000.0)

            __tmpzz = _mm_add_ps(__pointz, __yzoomf);       // zz + yzoomf

            __yy = _mm_mul_ps(__pointy, __yzoomf);       // yy * yzoomf
            __pointy = _mm_div_ps(__yy, _mm_max_ps(__tmpzz, __1000)); // y = yy * yzoomf / std::max((zz + yzoomf), 1000.0);

            __pointx = _mm_add_ps(_mm_mul_ps(__pointx, __par), __xorg);
            __pointy = _mm_add_ps(__pointy, __yorg);

            __m128 __05 = _mm_set_ps1(0.5);

            __pointx = _mm_add_ps(__pointx, __05);
            __pointy = _mm_add_ps(__pointy, __05);

            if(i == mPathPointsD4) // last cycle
            {
                for(int k=0;k<mPathPointsM4;k++)
                {
                    mpPathPoints[i*4+k].x = static_cast<LONG>(__pointx.m128_f32[3-k]);
                    mpPathPoints[i*4+k].y = static_cast<LONG>(__pointy.m128_f32[3-k]);
                }
            }
            else
            {
                for(int k=0;k<4;k++)
                {
                    mpPathPoints[i*4+k].x = static_cast<LONG>(__pointx.m128_f32[3-k]);
                    mpPathPoints[i*4+k].y = static_cast<LONG>(__pointy.m128_f32[3-k]);
                }
            }
        }
    }
    else
    // C-code
    {
        // patch m008. distort
        int xsz, ysz;
        double dst1x, dst1y, dst2x, dst2y, dst3x, dst3y;
        int minx = INT_MAX, miny = INT_MAX, maxx = -INT_MAX, maxy = -INT_MAX;

        bool is_dist = m_style.mod_distort.enabled;
        if(is_dist)
        {
            for(int i = 0; i < mPathPoints; i++)
            {
                if(minx > mpPathPoints[i].x) minx = mpPathPoints[i].x;
                if(miny > mpPathPoints[i].y) miny = mpPathPoints[i].y;
                if(maxx < mpPathPoints[i].x) maxx = mpPathPoints[i].x;
                if(maxy < mpPathPoints[i].y) maxy = mpPathPoints[i].y;
            }

            xsz = max(maxx - minx, 0);
            ysz = max(maxy - miny, 0);

            dst1x = m_style.mod_distort.pointsx[0];
            dst1y = m_style.mod_distort.pointsy[0];
            dst2x = m_style.mod_distort.pointsx[1];
            dst2y = m_style.mod_distort.pointsy[1];
            dst3x = m_style.mod_distort.pointsx[2];
            dst3y = m_style.mod_distort.pointsy[2];
        }
#endif

        for(ptrdiff_t i = 0; i < mPathPoints; i++)
        {
            double x, y, z, xx, yy, zz;

            x = mpPathPoints[i].x;
            y = mpPathPoints[i].y;
#ifdef _VSMOD
            // patch m002. Z-coord
            z = depth;

            double u, v;
            if((is_dist) && (xsz) && (ysz))
            {
                u = (x - minx) / xsz;
                v = (y - miny) / ysz;

                x = minx + (0 + (dst1x - 0) * u + (dst3x - 0) * v + (0 + dst2x - dst1x - dst3x) * u * v) * xsz;
                y = miny + (0 + (dst1y - 0) * u + (dst3y - 0) * v + (0 + dst2y - dst1y - dst3y) * u * v) * ysz;
                //P = P0 + (P1 - P0)u + (P3 - P0)v + (P0 + P2 - P1 - P3)uv
            }

            // patch m003. random text points
            x += chance(xrnd);
            y += chance(yrnd);
            z += chance(zrnd);
#else
            z = 0;
#endif
            double _x = x;
            x = (scalex * (x + m_style.fontShiftX * y) - org.x) / m_par;
            y = scaley * (y + m_style.fontShiftY * _x) - org.y;

            xx = x * caz + y * saz;
            yy = -(x * saz - y * caz);
            zz = z;

            x = xx;
            y = yy * cax + zz * sax;
            z = yy * sax - zz * cax;

            xx = x * cay + z * say;
            yy = y;
            if (ortho) { // vpatch v001. Orthogonal 2D projection
                zz = 0;
            }
            else {
                zz = x * say - z * cay;
            }

            x = xx * xzoomf / max(zz + xzoomf, 1000.0) * m_par;
            y = yy * yzoomf / max(zz + yzoomf, 1000.0);

            mpPathPoints[i].x = (LONG)(x + org.x + 0.5);
            mpPathPoints[i].y = (LONG)(y + org.y + 0.5);
        }
    }
}

bool CWord::CreateOpaqueBox()
{
    if(m_pOpaqueBox) return(true);

    STSStyle style = m_style;
    style.borderStyle = 0;
    style.outlineWidthX = style.outlineWidthY = 0;
    style.colors[0] = m_style.colors[2];
    style.alpha[0] = m_style.alpha[2];

    // (the box is in the scene, where \3dsbas1 has nothing to bring it to: its margin is the border as written)
    int w = (int)(m_style.outlineWidthX / m_sizes + 0.5);
    int h = (int)(m_style.outlineWidthY / m_sizes + 0.5);

    CStringW str;
    str.Format(L"m %d %d l %d %d %d %d %d %d",
               -w, -h,
               m_width + w, -h,
               m_width + w, m_ascent + m_descent + h,
               -w, m_ascent + m_descent + h);

    m_pOpaqueBox = DNew CPolygon(style, str, 0, 0, 0, 1.0 / 8, 1.0 / 8, 0);
    m_pOpaqueBox->isOpaqueBox = true;
    // the drawing above is in eighths of a pixel; seen in perspective, the box goes by the scale of the word it backs
    static_cast<CWord*>(m_pOpaqueBox)->m_scalex = m_scalex;
    static_cast<CWord*>(m_pOpaqueBox)->m_scaley = m_scaley;
    m_pOpaqueBox->SetLayout(m_layout, m_par);

    return(!!m_pOpaqueBox);
}

// CText

// how wide a text is at the scale of its style, in eighths of a pixel, from its width at 100 percent. A function of its
// own, so that a width that is remembered and one that is measured are rounded by the same code
static __declspec(noinline) int ScaledWidth(const STSStyle& style, int width)
{
    return (int)(style.fontScaleX / 100 * width + 4) >> 3;
}

CText::CText(STSStyle& style, CStringW str, int ktype, int kstart, int kend, double scalex, double scaley)
    : CWord(style, str, ktype, kstart, kend, scalex, scaley)
{
    if(m_str == L" ")
    {
        m_fWhiteSpaceChar = true;
    }

    CMyFont font(m_style);

#ifdef _VSMOD
    const TextKey key = { font.m_lf, m_style.fontSpacing, std::wstring((LPCWSTR)m_str), m_style.mod_vert };
#else
    const TextKey key = { font.m_lf, m_style.fontSpacing, std::wstring((LPCWSTR)m_str), 0 };
#endif
    int cachedWidth;
    if(TextCacheWidth(key, cachedWidth))
    {
        m_width = ScaledWidth(m_style, cachedWidth);
        return;
    }

    HFONT hOldFont = SelectFont(TextDC(), font);

#ifdef _VSMOD
    if(m_style.mod_vert)
    {
        std::vector<vert::Part> parts;
        double width;
        if(vert::Place(TextDC(), m_style.mod_vert, m_str, m_str.GetLength(), m_style.fontSpacing, parts, width))
        {
            SelectFont(TextDC(), hOldFont);
            cachedWidth = (int)(width + 0.5);
            TextCachePut(key, cachedWidth, NULL, NULL, 0);
            m_width = ScaledWidth(m_style, cachedWidth);
            return;
        }
    }
#endif
#ifdef _VSMOD // patch m007. symbol rotating
    double t = (double)m_style.mod_fontOrient * 3.1415926 / 1800;
#endif
    if(m_style.fontSpacing || (long)GetVersion() < 0)
    {
        bool bFirstPath = true;

        for(LPCWSTR s = m_str; *s; s++)
        {
            CSize extent;
            if(!GetTextExtentPoint32W(TextDC(), s, 1, &extent))
            {
                NoteUnmeasured();
                SelectFont(TextDC(), hOldFont);
                ASSERT(0);
                return;
            }
#ifdef _VSMOD // patch m007. symbol rotating
            m_width += (int)(extent.cx * abs(cos(t)) + extent.cy * abs(sin(t)) + m_style.fontSpacing);
#else
            m_width += extent.cx + (int)m_style.fontSpacing;
#endif
        }
//			m_width -= (int)m_style.fontSpacing; // TODO: subtract only at the end of the line
    }
    else
    {
        CSize extent;
        if(!GetTextExtentPoint32W(TextDC(), m_str, wcslen(str), &extent))
        {
            NoteUnmeasured(wcslen(str));
            SelectFont(TextDC(), hOldFont);
            ASSERT(0);
            return;
        }
#ifdef _VSMOD // patch m007. symbol rotating
        m_width += (int)(extent.cx * abs(cos(t)) + extent.cy * abs(sin(t)));
#else
        m_width += extent.cx;
#endif
    }

    TextCachePut(key, m_width, NULL, NULL, 0);
    m_width = ScaledWidth(m_style, m_width);

    SelectFont(TextDC(), hOldFont);
}

CWord* CText::Copy()
{
    CWord* T = DNew CText(*this);
#if defined(_VSMOD) && defined(_LUA)
    T->L = L;
    T->LuaLog = LuaLog;
    T->m_entry = m_entry;
    T->LuaRendererHandler = LuaRendererHandler;
#endif
    return T;
}

bool CText::Append(CWord* w)
{
    return(dynamic_cast<CText*>(w) && CWord::Append(w));
}

#ifdef _VSMOD
bool CText::CreateVerticalPath(const std::vector<vert::Part>& parts)
{
    const HDC dc = TextDC();
    bool whole = true;
    // the lines under and through letters that stand run along the text, and are drawn here
    const bool lines = m_style.fUnderline || m_style.fStrikeOut;
    std::unique_ptr<CMyFont> bare;
    if(lines)
    {
        STSStyle style = m_style;
        style.fUnderline = style.fStrikeOut = false;
        bare.reset(new CMyFont(style));
    }

    PartialBeginPath(dc, true); // no outline yet
    whole = PartialEndPath(dc, 0, 0);
    for(size_t i = 0; i < parts.size(); i++)
    {
        const vert::Part& p = parts[i];
        const HGDIOBJ old = p.stands && lines ? SelectObject(dc, *bare) : NULL;
        const int from = mPathPoints;
        PartialBeginPath(dc, false);
        if(p.glyph >= 0)
        {
            const wchar_t g = (wchar_t)p.glyph;
            ExtTextOutW(dc, 0, 0, ETO_GLYPH_INDEX, NULL, &g, 1, NULL);
        }
        else
            TextOutW(dc, 0, 0, (LPCWSTR)m_str + p.at, (int)p.n);
        whole = PartialEndPath(dc, 0, 0) && whole;
        if(old) SelectObject(dc, old);

        const LONG x = (LONG)floor(p.x + 0.5), y = (LONG)floor(p.y + 0.5);
        for(int k = from; k < mPathPoints; k++)
        {
            const POINT q = mpPathPoints[k];
            mpPathPoints[k].x = x + (p.stands ? q.y : q.x);
            mpPathPoints[k].y = y + (p.stands ? -q.x : q.y);
        }
    }
    if(!lines) return whole;

    OUTLINETEXTMETRICW m;
    memset(&m, 0, sizeof(m));
    m.otmSize = sizeof(m);
    if(!GetOutlineTextMetricsW(dc, sizeof(m), &m)) return whole;
    // the same way round as the letters, so that nothing is cut out where they meet
    double area = 0;
    for(int k = 0; k + 1 < mPathPoints; k++)
        if(!(mpPathTypes[k] & PT_CLOSEFIGURE))
            area += (double)mpPathPoints[k].x * mpPathPoints[k + 1].y - (double)mpPathPoints[k + 1].x * mpPathPoints[k].y;
    for(size_t i = 0; i < parts.size(); i++)
    {
        if(!parts[i].stands) continue;
        const LONG x0 = (LONG)floor(parts[i].from + 0.5);
        while(i + 1 < parts.size() && parts[i + 1].stands) i++;
        const LONG x1 = (LONG)floor(parts[i].to + 0.5);
        for(int k = 0; k < 2; k++)
        {
            if(!(k ? m_style.fStrikeOut : m_style.fUnderline)) continue;
            const LONG y0 = m.otmTextMetrics.tmAscent - (k ? m.otmsStrikeoutPosition : m.otmsUnderscorePosition);
            const LONG y1 = y0 + (LONG)(k ? m.otmsStrikeoutSize : m.otmsUnderscoreSize);
            const POINT box[4] = { { x0, y0 }, { area < 0 ? x0 : x1, area < 0 ? y1 : y0 }, { x1, y1 },
                                   { area < 0 ? x1 : x0, area < 0 ? y0 : y1 } };
            BYTE* const types = (BYTE*)realloc(mpPathTypes, (mPathPoints + 4) * sizeof(BYTE));
            if(types) mpPathTypes = types;
            POINT* const points = (POINT*)realloc(mpPathPoints, (mPathPoints + 4) * sizeof(POINT));
            if(points) mpPathPoints = points;
            if(!types || !points) return false;
            for(int c = 0; c < 4; c++)
            {
                points[mPathPoints + c] = box[c];
                types[mPathPoints + c] = c == 0 ? PT_MOVETO : c < 3 ? PT_LINETO : PT_LINETO | PT_CLOSEFIGURE;
            }
            mPathPoints += 4;
        }
    }
    return whole;
}
#endif

bool CText::CreatePath()
{
    CMyFont font(m_style);

#ifdef _VSMOD
    if(m_motion && m_motion->Custom())
    {
        DiscardCoverage();
        if(!m_motion->Visible()) return false;
        if(!m_motion->Ready())
        {
            struct Selected
            {
                HFONT old;
                ~Selected() { SelectFont(TextDC(), old); }
            } selected = {SelectFont(TextDC(),font)};
            m_motion->Build(TextDC(),m_str,(int)m_style.fontSpacing);
        }
        if(m_motion->Custom())
            return m_motion->Path(mpPathTypes,mpPathPoints,mPathPoints,m_scalex,m_scaley);
    }
    const TextKey key = { font.m_lf, m_style.fontSpacing, std::wstring((LPCWSTR)m_str), m_style.mod_vert };
#else
    const TextKey key = { font.m_lf, m_style.fontSpacing, std::wstring((LPCWSTR)m_str), 0 };
#endif
    if(TextCachePath(key, [&](const BYTE* types, const POINT* points, size_t n)
    {
        free(mpPathTypes);
        free(mpPathPoints);
        mpPathTypes = NULL;
        mpPathPoints = NULL;
        mPathPoints = 0;
        if(!n) return;
        mpPathTypes = (BYTE*)malloc(n * sizeof(BYTE));
        mpPathPoints = (POINT*)malloc(n * sizeof(POINT));
        if(!mpPathTypes || !mpPathPoints)
        {
            free(mpPathTypes);
            free(mpPathPoints);
            mpPathTypes = NULL;
            mpPathPoints = NULL;
            return;
        }
        memcpy(mpPathTypes, types, n * sizeof(BYTE));
        memcpy(mpPathPoints, points, n * sizeof(POINT));
        mPathPoints = n;
    }))
        return true;

    HFONT hOldFont = SelectFont(TextDC(), font);

    int width = 0;
    bool whole = true; // every outline came: Windows may be out of memory for one

#ifdef _VSMOD
    std::vector<vert::Part> parts;
    double length;
    if(m_style.mod_vert && vert::Place(TextDC(), m_style.mod_vert, m_str, m_str.GetLength(), m_style.fontSpacing, parts, length))
        whole = CreateVerticalPath(parts);
    else
#endif
    if(m_style.fontSpacing || (long)GetVersion() < 0)
    {
        bool bFirstPath = true;

        for(LPCWSTR s = m_str; *s; s++)
        {
            CSize extent;
            if(!GetTextExtentPoint32W(TextDC(), s, 1, &extent))
            {
                NoteUnmeasured();
                SelectFont(TextDC(), hOldFont);
                ASSERT(0);
                return(false);
            }

            PartialBeginPath(TextDC(), bFirstPath);
            bFirstPath = false;
            TextOutW(TextDC(), 0, 0, s, 1);
            whole = PartialEndPath(TextDC(), width, 0) && whole;

            width += extent.cx + (int)m_style.fontSpacing;
        }
    }
    else
    {
        CSize extent;
        if(!GetTextExtentPoint32W(TextDC(), m_str, m_str.GetLength(), &extent))
        {
            NoteUnmeasured(m_str.GetLength());
            SelectFont(TextDC(), hOldFont);
            ASSERT(0);
            return(false);
        }

        BeginPath(TextDC());
        TextOutW(TextDC(), 0, 0, m_str, m_str.GetLength());
        whole = EndPath(TextDC());
    }

    SelectFont(TextDC(), hOldFont);

    if(whole) TextCachePut(key, 0, mpPathTypes ? mpPathTypes : (const BYTE*)"", mpPathPoints, mPathPoints);

    return(true);
}

// CPolygon

CPolygon::CPolygon(STSStyle& style, CStringW str, int ktype, int kstart, int kend, double scalex, double scaley, int baseline)
    : CWord(style, str, ktype, kstart, kend, scalex, scaley)
    , m_scalex(scalex), m_scaley(scaley), m_baseline(baseline)
{
    ParseStr();
}

CPolygon::~CPolygon()
{
}

CWord* CPolygon::Copy()
{
    CWord* T = DNew CPolygon(m_style, m_str, m_ktype, m_kstart, m_kend, m_scalex, m_scaley, m_baseline);
    T->SetLayout(m_layout, m_par);
#if defined(_VSMOD) && defined(_LUA)
    T->L = L;
    T->LuaLog = LuaLog;
    T->m_entry = m_entry;
    T->m_layer = m_layer;
    T->LuaRendererHandler = LuaRendererHandler;
#endif
    return T;
}

bool CPolygon::Append(CWord* w)
{
    int width = m_width;

    CPolygon* p = dynamic_cast<CPolygon*>(w);
    if(!p) return(false);

    // TODO
    return(false);

    return(true);
}

bool CPolygon::GetLONG(CStringW& str, LONG& ret)
{
    double dblVal = 0;
    LPWSTR s = (LPWSTR)(LPCWSTR)str, e = s;
    dblVal = wcstod(str, &e);
    ret = std::round(dblVal);
    str = str.Mid(e - s);
    return(e > s);
}
bool CPolygon::Get6BitFixedPoint(CStringW& str, LONG& ret)
{
    LPWSTR s = (LPWSTR)(LPCWSTR)str, e = s;
    ret = wcstod(str, &e) * 64;
    str.Delete(0, e - s);
    return(e > s);
}
bool CPolygon::GetPOINT(CStringW& str, POINT& ret)
{
    return(Get6BitFixedPoint(str, ret.x) && Get6BitFixedPoint(str, ret.y));
}

bool CPolygon::ParseStr()
{
    if(m_pathTypesOrg.GetCount() > 0) return(true);

    CPoint p;
    int i, j, lastsplinestart = -1, firstmoveto = -1, lastmoveto = -1;

    // The drawing is read in parts: each command letter (m n l b s p c) starts one, and a '*' ends one and is left
    // out. A part's letter and the spaces after it are passed over, and its numbers read with wcstod from a copy of the
    // rest that ends in a 0, each where the last one stopped: the same parts, and the same numbers, as putting a '*'
    // before every letter, splitting at the '*'s and reading each number off the front of the part did.
    static thread_local std::vector<WCHAR> part;
    const int len = m_str.GetLength();
    LPCWSTR const all = m_str;
    auto isCmd = [](WCHAR ch) { return ch == 'm' || ch == 'n' || ch == 'l' || ch == 'b' || ch == 's' || ch == 'p' || ch == 'c'; };
    // a number as wcstod reads it. A plain one (spaces or tabs, a sign, at most 15 digits with a point among them, and
    // no exponent or hex after) is made here: its digits as a whole number (exact in a double) divided by a power of
    // ten (exact too), one rounding to nearest, which is the double wcstod gives. Anything else goes to wcstod.
    auto readNum = [](LPCWSTR p, LPCWSTR& e) -> double
    {
        static const double tens[16] = {1e0, 1e1, 1e2, 1e3, 1e4, 1e5, 1e6, 1e7, 1e8, 1e9, 1e10, 1e11, 1e12, 1e13, 1e14, 1e15};
        LPCWSTR q = p;
        while(*q == ' ' || *q == '\t') q++;
        const bool neg = *q == '-';
        if(*q == '-' || *q == '+') q++;
        unsigned long long m = 0;
        int nd = 0, frac = 0;
        while(*q >= '0' && *q <= '9' && nd <= 15) { m = m * 10 + (unsigned)(*q - '0'); q++; nd++; }
        if(*q == '.' && nd <= 15)
        {
            q++;
            while(*q >= '0' && *q <= '9' && nd <= 15) { m = m * 10 + (unsigned)(*q - '0'); q++; nd++; frac++; }
        }
        const WCHAR c = *q;
        if(nd == 0 || nd > 15 || (c >= '0' && c <= '9') || c == 'e' || c == 'E' || c == 'x' || c == 'X' || c == '.')
        {
            LPWSTR ee = (LPWSTR)p;
            const double v = wcstod(p, &ee);
            e = ee;
            return v;
        }
        double v = (double)m;
        if(frac) v = v / tens[frac];
        e = q;
        return neg ? -v : v;
    };
    // a number times 64 (the part's 6-bit fixed point), as Get6BitFixedPoint
    auto get6 = [&](LPCWSTR& cur, LONG& ret) -> bool
    {
        LPCWSTR e = cur;
        ret = readNum(cur, e) * 64;
        const bool ok = e > cur;
        cur = e;
        return ok;
    };
    auto getPoint = [&](LPCWSTR& cur, POINT& ret) { return get6(cur, ret.x) && get6(cur, ret.y); };
    int pos = 0;
    while(true)
    {
        while(pos < len && all[pos] == '*') pos++;
        if(pos >= len || all[pos] == 0) break;
        int end = pos + 1;
        while(end < len && all[end] != '*' && all[end] != 0 && !isCmd(all[end])) end++;
        WCHAR c = all[pos];
        int q = pos;
        while(q < end && (isCmd(all[q]) || all[q] == ' ')) q++;
        part.assign(all + q, all + end);
        part.push_back(0);
        pos = end < len && all[end] == 0 ? end + 1 : end; // (a 0 ends a part and is passed over, as Tokenize did)
        LPCWSTR s = part.data();
        switch(c)
        {
        case 'm':
            lastmoveto = m_pathTypesOrg.GetCount();
            if(firstmoveto == -1) firstmoveto = lastmoveto;
            while(getPoint(s, p))
            {
                m_pathTypesOrg.Add(PT_MOVETO);
                m_pathPointsOrg.Add(p);
            }
            break;
        case 'n':
            while(getPoint(s, p))
            {
                m_pathTypesOrg.Add(PT_MOVETONC);
                m_pathPointsOrg.Add(p);
            }
            break;
        case 'l':
            if (m_pathPointsOrg.GetCount() < 1) break;
            while(getPoint(s, p))
            {
                m_pathTypesOrg.Add(PT_LINETO);
                m_pathPointsOrg.Add(p);
            }
            break;
        case 'b':
            j = m_pathTypesOrg.GetCount();
            if (j < 1) break;
            while(getPoint(s, p))
            {
                m_pathTypesOrg.Add(PT_BEZIERTO);
                m_pathPointsOrg.Add(p);
                j++;
            }
            j = m_pathTypesOrg.GetCount() - ((m_pathTypesOrg.GetCount() - j) % 3);
            m_pathTypesOrg.SetCount(j);
            m_pathPointsOrg.SetCount(j);
            break;
        case 's':
            if (m_pathPointsOrg.GetCount() < 1) break;
            j = lastsplinestart = m_pathTypesOrg.GetCount();
            i = 3;
            while(i-- && getPoint(s, p))
            {
                m_pathTypesOrg.Add(PT_BSPLINETO);
                m_pathPointsOrg.Add(p);
                j++;
            }
            if(m_pathTypesOrg.GetCount() - lastsplinestart < 3)
            {
                m_pathTypesOrg.SetCount(lastsplinestart);
                m_pathPointsOrg.SetCount(lastsplinestart);
                lastsplinestart = -1;
            }
            // no break here
        case 'p':
            if (m_pathPointsOrg.GetCount() < 3) break;
            while(getPoint(s, p))
            {
                m_pathTypesOrg.Add(PT_BSPLINEPATCHTO);
                m_pathPointsOrg.Add(p);
                j++;
            }
            break;
        case 'c':
            if(lastsplinestart > 0)
            {
                m_pathTypesOrg.Add(PT_BSPLINEPATCHTO);
                m_pathTypesOrg.Add(PT_BSPLINEPATCHTO);
                m_pathTypesOrg.Add(PT_BSPLINEPATCHTO);
                p = m_pathPointsOrg[lastsplinestart-1]; // we need p for temp storage, because operator [] will return a reference to CPoint and Add() may reallocate its internal buffer (this is true for MFC 7.0 but not for 6.0, hehe)
                m_pathPointsOrg.Add(p);
                p = m_pathPointsOrg[lastsplinestart];
                m_pathPointsOrg.Add(p);
                p = m_pathPointsOrg[lastsplinestart+1];
                m_pathPointsOrg.Add(p);
                lastsplinestart = -1;
            }
            break;
        default:
            break;
        }
    }

    if(lastmoveto == -1 || firstmoveto > 0)
    {
        m_pathTypesOrg.RemoveAll();
        m_pathPointsOrg.RemoveAll();
        return(false);
    }

    int minx = INT_MAX, miny = INT_MAX, maxx = -INT_MAX, maxy = -INT_MAX;

    for(i = 0; i < m_pathTypesOrg.GetCount(); i++)
    {
        m_pathPointsOrg[i].x = (int)(m_scalex * m_pathPointsOrg[i].x);
        m_pathPointsOrg[i].y = (int)(m_scaley * m_pathPointsOrg[i].y);
        if(minx > m_pathPointsOrg[i].x) minx = m_pathPointsOrg[i].x;
        if(miny > m_pathPointsOrg[i].y) miny = m_pathPointsOrg[i].y;
        if(maxx < m_pathPointsOrg[i].x) maxx = m_pathPointsOrg[i].x;
        if(maxy < m_pathPointsOrg[i].y) maxy = m_pathPointsOrg[i].y;
    }

    m_width = max(maxx - minx, 0);
    m_ascent = max(maxy - miny, 0);

    int baseline = (int)(64 * m_scaley * m_baseline);
    m_descent = baseline;
    m_ascent -= baseline;

    m_width = ((int)(m_style.fontScaleX / 100 * m_width) + 4) >> 3;
    m_ascent = ((int)(m_style.fontScaleY / 100 * m_ascent) + 4) >> 3;
    m_descent = ((int)(m_style.fontScaleY / 100 * m_descent) + 4) >> 3;

    return(true);
}

bool CPolygon::CreatePath()
{
    int len = m_pathTypesOrg.GetCount();
    if(len == 0) return(false);

    if(mPathPoints != len)
    {
        mpPathTypes = (BYTE*)realloc(mpPathTypes, len * sizeof(BYTE));
        mpPathPoints = (POINT*)realloc(mpPathPoints, len * sizeof(POINT));
        if(!mpPathTypes || !mpPathPoints) return(false);
        mPathPoints = len;
    }

    memcpy(mpPathTypes, m_pathTypesOrg.GetData(), len * sizeof(BYTE));
    memcpy(mpPathPoints, m_pathPointsOrg.GetData(), len * sizeof(POINT));

    return(true);
}

// CClipper
#ifdef _LUA
void CClipper::ParseLuaTable(STSStyle& style, CPoint & pos, CPoint & org)
{
    // Check "style" table:
    if(LuaIsTable(L, L"style"))
    {
        // Push table on top
        lua_getfield(L, -1, "style");
        
        // Blur
        if(LuaIsNumber(L, L"blur")) style.fGaussianBlurX = style.fGaussianBlurY = LuaGetFloat(L, L"blur");
        if(LuaIsNumber(L, L"be")) style.fBlur = LuaGetFloat(L, L"be");

        // Transformation
        if(LuaIsNumber(L, L"frx")) style.fontAngleX = LuaGetFloat(L, L"frx");
        if(LuaIsNumber(L, L"fry")) style.fontAngleY = LuaGetFloat(L, L"fry");
        if(LuaIsNumber(L, L"frz")) style.fontAngleZ = LuaGetFloat(L, L"frz");
        if(LuaIsNumber(L, L"fax")) style.fontShiftX = LuaGetFloat(L, L"fax");
        if(LuaIsNumber(L, L"fay")) style.fontShiftY = LuaGetFloat(L, L"fay");
        if(LuaIsNumber(L, L"fscx")) style.fontScaleX = LuaGetFloat(L, L"fscx");
        if(LuaIsNumber(L, L"fscy")) style.fontScaleY = LuaGetFloat(L, L"fscy");
        if(LuaIsNumber(L, L"fsc")) style.fontScaleX = style.fontScaleY = LuaGetFloat(L, L"fsc");

        // Alphas
        if(LuaIsNumber(L, L"a1")) style.alpha[0] = LuaGetInt(L, L"a1") & 0xFF;
        if(LuaIsNumber(L, L"a2")) style.alpha[1] = LuaGetInt(L, L"a2") & 0xFF;
        if(LuaIsNumber(L, L"a3")) style.alpha[2] = LuaGetInt(L, L"a3") & 0xFF;
        if(LuaIsNumber(L, L"a4")) style.alpha[3] = LuaGetInt(L, L"a4") & 0xFF;

        // Other
        if(LuaIsNumber(L, L"rndx")) style.mod_rand.X = LuaGetFloat(L, L"rndx");
        if(LuaIsNumber(L, L"rndy")) style.mod_rand.Y = LuaGetFloat(L, L"rndy");
        if(LuaIsNumber(L, L"rndz")) style.mod_rand.Z = LuaGetFloat(L, L"rndz");
        if(LuaIsNumber(L, L"rnds")) style.mod_rand.Seed = LuaGetFloat(L, L"rnds");
        if(LuaIsNumber(L, L"rnd"))
            style.mod_rand.X = style.mod_rand.Y = style.mod_rand.Z = LuaGetFloat(L, L"rnd");

        // Pop table
        lua_pop(L, 1);
    }

    //  User data
    // Check "user" table:
    if(LuaIsTable(L, L"user"))
    {
        CStringA index;
        index.Format("sub_%d", m_entry);

        // Push table on top
        lua_getfield(L, -1, "user");
        lua_setglobal(L, index);
    }

    // Check "pos" table:
    if(LuaIsTable(L, L"pos"))
    {
        // Push table on top
        lua_getfield(L, -1, "pos");
        if(LuaIsNumber(L, L"x") && LuaIsNumber(L, L"y"))
        {
            pos.x = LuaGetFloat(L, L"x") * 8;
            pos.y = LuaGetFloat(L, L"y") * 8;
        }
        // Pop table
        lua_pop(L, 1);
    }

    // Check "org" table:
    if(LuaIsTable(L, L"org"))
    {
        // Push table on top
        lua_getfield(L, -1, "org");
        if(LuaIsNumber(L, L"x") && LuaIsNumber(L, L"y"))
        {
            org.x = LuaGetFloat(L, L"x") * 8;
            org.y = LuaGetFloat(L, L"y") * 8;
        }
        // Pop table
        lua_pop(L, 1);
    }

    // Custom modify points before transform
    {
        CString LuaBeforeTransformHandler = CheckLuaHandler(L"beforetransform");
        CString LuaAfterTransformHandler = CheckLuaHandler(L"aftertransform");
        CString LuaCustomTransformHandler = CheckLuaHandler(L"customtransform");

        if(LuaBeforeTransformHandler.GetLength() > 0)
            style.LuaBeforeTransformHandler = LuaBeforeTransformHandler;
        if(LuaAfterTransformHandler.GetLength() > 0)
            style.LuaAfterTransformHandler = LuaAfterTransformHandler;
        if(LuaCustomTransformHandler.GetLength() > 0)
            style.LuaCustomTransformHandler = LuaCustomTransformHandler;
    }
}
#endif

#if defined (_VSMOD) && defined(_LUA)
    CClipper::CClipper(CStringW str, CSize size, double scalex, double scaley, bool inverse, CString LuaStyle, lua_State * L, std::wofstream * LuaLog, int entry)
#else
    CClipper::CClipper(CStringW str, CSize size, double scalex, double scaley, bool inverse)
#endif
    : CPolygon(STSStyle(), str, 0, 0, 0, scalex, scaley, 0)
{
    m_size = size;
    m_inverse = inverse;
    m_pAlphaMask = NULL;
#if defined (_VSMOD) && defined(_LUA)
    this->L = L;
    this->LuaLog = LuaLog;
    this->LuaStyle = LuaStyle;
    m_entry = entry;
#endif
}

// Wait for the rest of the line: \clipblur may come after the path, or in a \t.
void CClipper::MakeMask(double blur)
{
    const CSize size = m_size;
    if(m_pAlphaMask || size.cx <= 0 || size.cy <= 0 || (double)size.cx * size.cy > vsfm::kMostPixels) return;
    if(!(m_pAlphaMask = DNew BYTE[(size_t)size.cx * size.cy])) return;

#if defined (_VSMOD) && defined(_LUA)
    CPoint org(0, 0);
    CPoint pos(0, 0);

    if(LuaStyle.GetLength() > 0)
    {
        CStringA Func(LuaStyle);
        if(LuaHasFunction(L, LuaStyle))
        {
            // Find function =D
            lua_getglobal(L, Func);

            // Create line table
            lua_newtable(L);
            LuaAddIntegerField(L, "id", m_entry);

            // Saved user data
            {
                CStringA index;
                index.Format("sub_%d", m_entry);
                lua_getglobal(L, index);
                if(lua_istable(L, -1))
                    lua_setfield(L, -2, "user");
                else
                    lua_pop(L, 1);
            }
            if (lua_pcall(L, 1, 1, 0) != 0)
            {
                // error
                CString ErrorText = L"Error: ";
                CString LuaErrorText(lua_tostring(L, -1));

                LuaError(ErrorText + LuaErrorText);
                lua_pop(L, 1);
            }
            else
            {
                // Retrieve result
                if (!lua_istable(L, -1))
                    LuaError(L"Clip function must return a table");
                else
                {
                    ParseLuaTable(m_style, pos, org);
                }
                lua_pop(L, 1);
            }
        }
    }
#endif

    if(blur > 0)
    {
        // Blur the path's coverage in its own padded bitmap, before cropping or inverting it.
        m_style.outlineWidthX = m_style.outlineWidthY = 0;
        m_style.fGaussianBlurX = m_style.fGaussianBlurY = blur;
    }
    memset(m_pAlphaMask, 0, (size_t)size.cx * size.cy);

#if defined (_VSMOD) && defined(_LUA)
    Paint(pos, org, 6);
#else
    Paint(CPoint(0, 0), CPoint(0, 0));
#endif
    int w = mOverlayWidth, h = mOverlayHeight;

    int x = (mOffsetX + 4) >> 3, y = (mOffsetY + 4) >> 3;
    int xo = 0, yo = 0;

    if(x < 0)
    {
        xo = -x;
        w -= -x;
        x = 0;
    }
    if(y < 0)
    {
        yo = -y;
        h -= -y;
        y = 0;
    }
    if(x + w > m_size.cx) w = m_size.cx - x;
    if(y + h > m_size.cy) h = m_size.cy - y;

    if(w <= 0 || h <= 0)
    {
        if(blur > 0 && m_inverse) memset(m_pAlphaMask, kCovered, (size_t)size.cx * size.cy);
        return;
    }

    const BYTE* src = mpOverlayBuffer + 2 * (mOverlayWidth * yo + xo);
    BYTE* dst = m_pAlphaMask + m_size.cx * y + x;

    while(h--)
    {
        for(ptrdiff_t wt = 0; wt < w; ++wt)
            dst[wt] = src[wt*2];

        src += 2 * mOverlayWidth;
        dst += m_size.cx;
    }

    if(m_inverse)
    {
        BYTE* dst = m_pAlphaMask;
        for(ptrdiff_t i = size.cx * size.cy; i > 0; --i, ++dst)
            *dst = kCovered - *dst;
    }
}

CClipper::~CClipper()
{
    if(m_pAlphaMask) delete [] m_pAlphaMask;
    m_pAlphaMask = NULL;
}

CWord* CClipper::Copy()
{
#if defined (_VSMOD) && defined(_LUA)
    return(DNew CClipper(m_str, m_size, m_scalex, m_scaley, m_inverse, LuaStyle, L, LuaLog, m_entry));
#else
    return(DNew CClipper(m_str, m_size, m_scalex, m_scaley, m_inverse));
#endif
}

bool CClipper::Append(CWord* w)
{
    return(false);
}

// CLine

CLine::~CLine()
{
    POSITION pos = GetHeadPosition();
    while(pos) delete GetNext(pos);
}

void CLine::Compact()
{
    POSITION pos = GetHeadPosition();
    while(pos)
    {
        CWord* w = GetNext(pos);
        if(!w->m_fWhiteSpaceChar) break;

        m_width -= w->m_width;
        delete w;
        RemoveHead();
    }

    pos = GetTailPosition();
    while(pos)
    {
        CWord* w = GetPrev(pos);
        if(!w->m_fWhiteSpaceChar) break;

        m_width -= w->m_width;
        delete w;
        RemoveTail();
    }

    if(IsEmpty()) return;

    CLine l;
    l.AddTailList(this);
    RemoveAll();

    // the words move into this line: one that joins the word before it is not needed any more
    CWord* last = NULL;

    pos = l.GetHeadPosition();
    while(pos)
    {
        CWord* w = l.GetNext(pos);

        if(last && last->Append(w))
            delete w;
        else
            AddTail(last = w);
    }
    l.RemoveAll();

    m_ascent = m_descent = m_borderX = m_borderY = 0;

    pos = GetHeadPosition();
    while(pos)
    {
        CWord* w = GetNext(pos);

        if(m_ascent < w->m_ascent) m_ascent = w->m_ascent;
        if(m_descent < w->m_descent) m_descent = w->m_descent;
        if(m_borderX < w->m_style.outlineWidthX) m_borderX = (int)(w->m_style.outlineWidthX + 0.5);
        if(m_borderY < w->m_style.outlineWidthY) m_borderY = (int)(w->m_style.outlineWidthY + 0.5);
    }
}

#ifdef _VSMOD // patch m006. moveable vector clip
CRect CLine::PaintShadow(SubPicDesc& spd, CRect& clipRect, BYTE* pAlphaMask, CPoint p, CPoint org, int time, int alpha, MOD_MOVEVC& mod_vc, REFERENCE_TIME rt)
#else
CRect CLine::PaintShadow(SubPicDesc& spd, CRect& clipRect, BYTE* pAlphaMask, CPoint p, CPoint org, int time, int alpha)
#endif
{
    CRect bbox(0, 0, 0, 0);

    POSITION pos = GetHeadPosition();
    while(pos)
    {
        CWord* w = GetNext(pos);
#ifdef _VSMOD
        w->m_anchor = CPoint(p.x - w->m_style.mod_horizontalSpace, p.y - w->m_style.mod_verticalSpace + m_ascent - w->m_ascent) + w->JitterAt(rt);
#endif

        if(w->m_fLineBreak) return(bbox); // should not happen since this class is just a line of text without any breaks

        if(w->m_style.shadowDepthX != 0 || w->m_style.shadowDepthY != 0)
        {
#ifdef _VSMOD
            // vpatch v002. Horizontal fontspacing
            int x = p.x - w->m_style.mod_horizontalSpace + (int)(w->m_style.shadowDepthX + 0.5);
            // patch m001. Vertical fontspacing
            int y = p.y - w->m_style.mod_verticalSpace + m_ascent - w->m_ascent + (int)(w->m_style.shadowDepthY + 0.5);
#else
            int x = p.x + (int)(w->m_style.shadowDepthX + 0.5);
            int y = p.y + m_ascent - w->m_ascent + (int)(w->m_style.shadowDepthY + 0.5);
#endif
            DWORD a = 0xff - w->m_style.alpha[3];
            if(alpha > 0) a = MulDiv(a, 0xff - alpha, 0xff);
            COLORREF shadow = revcolor(w->m_style.colors[3]) | (a << 24);
            DWORD sw[6] = {shadow, -1};

#ifdef _VSMOD // patch m011. jitter
            CPoint mod_jitter = w->JitterAt(rt);
            x += mod_jitter.x;
            y += mod_jitter.y;
            // patch m010. png background
            // subpixel positioning
            w->m_style.mod_grad.subpixx = x & 7;
            w->m_style.mod_grad.subpixy = y & 7;
            w->m_style.mod_grad.fadalpha = alpha;
#endif
#if defined (_VSMOD) && defined(_LUA)
            w->Paint(CPoint(x, y), org, 4);
#else
            w->Paint(CPoint(x, y), org);
#endif
            if(w->m_style.borderStyle == 0)
            {
#ifdef _VSMOD // patch m004. gradient colors
                bbox |= w->Draw(spd, clipRect, pAlphaMask, x, y, sw,
                                w->m_ktype > 0 || w->m_style.alpha[0] < 0xff,
                                (w->m_style.outlineWidthX + w->m_style.outlineWidthY > 0) && !(w->m_ktype == 2 && time < w->m_kstart), 3, w->m_style.mod_grad, mod_vc, w->m_style.mod_blendMode);
#else
                bbox |= w->Draw(spd, clipRect, pAlphaMask, x, y, sw,
                                w->m_ktype > 0 || w->m_style.alpha[0] < 0xff,
                                (w->m_style.outlineWidthX + w->m_style.outlineWidthY > 0) && !(w->m_ktype == 2 && time < w->m_kstart));
#endif
            }
            else if(w->m_style.borderStyle == 1 && w->m_pOpaqueBox)
            {
#ifdef _VSMOD // patch m004. gradient colors
                bbox |= w->m_pOpaqueBox->Draw(spd, clipRect, pAlphaMask, x, y, sw, true, false, 3, w->m_style.mod_grad, mod_vc, w->m_style.mod_blendMode);
#else
                bbox |= w->m_pOpaqueBox->Draw(spd, clipRect, pAlphaMask, x, y, sw, true, false);
#endif
            }
        }

        p.x += w->m_width;
    }

    return(bbox);
}

#ifdef _VSMOD // patch m006. moveable vector clip
CRect CLine::PaintOutline(SubPicDesc& spd, CRect& clipRect, BYTE* pAlphaMask, CPoint p, CPoint org, int time, int alpha, MOD_MOVEVC& mod_vc, REFERENCE_TIME rt)
#else
CRect CLine::PaintOutline(SubPicDesc& spd, CRect& clipRect, BYTE* pAlphaMask, CPoint p, CPoint org, int time, int alpha)
#endif
{
    CRect bbox(0, 0, 0, 0);

    POSITION pos = GetHeadPosition();
    while(pos)
    {
        CWord* w = GetNext(pos);
#ifdef _VSMOD
        w->m_anchor = CPoint(p.x - w->m_style.mod_horizontalSpace, p.y - w->m_style.mod_verticalSpace + m_ascent - w->m_ascent) + w->JitterAt(rt);
#endif

        if(w->m_fLineBreak) return(bbox); // should not happen since this class is just a line of text without any breaks

        if(w->m_style.outlineWidthX + w->m_style.outlineWidthY > 0 && !(w->m_ktype == 2 && time < w->m_kstart))
        {
#ifdef _VSMOD // vpatch v002. Horizontal fontspacing
            int x = p.x - w->m_style.mod_horizontalSpace;
            // patch m001. Vertical fontspacing
            int y = p.y - w->m_style.mod_verticalSpace + m_ascent - w->m_ascent;
#else
            int x = p.x;
            int y = p.y + m_ascent - w->m_ascent;
#endif
            DWORD aoutline = w->m_style.alpha[2];
            if(alpha > 0) aoutline += MulDiv(alpha, 0xff - w->m_style.alpha[2], 0xff);
            COLORREF outline = revcolor(w->m_style.colors[2]) | ((0xff - aoutline) << 24);
            DWORD sw[6] = {outline, -1};

#ifdef _VSMOD // patch m011. jitter
            CPoint mod_jitter = w->JitterAt(rt);
            x += mod_jitter.x;
            y += mod_jitter.y;
            // patch m010. png background
            // subpixel positioning
            w->m_style.mod_grad.subpixx = x & 7;
            w->m_style.mod_grad.subpixy = y & 7;
            w->m_style.mod_grad.fadalpha = alpha;
#endif

#if defined (_VSMOD) && defined(_LUA)
            w->Paint(CPoint(x, y), org, 3);
#else
            w->Paint(CPoint(x, y), org);
#endif

            if(w->m_style.borderStyle == 0)
            {
#ifdef _VSMOD // patch m004. gradient colors
                const bool underBody = !w->m_style.alpha[0] && !w->m_style.alpha[1] && !alpha
                                    && !w->m_style.mod_grad.bodyIsGradAlpha && !w->m_style.mod_grad.madeHoles();
                bbox |= w->Draw(spd, clipRect, pAlphaMask, x, y, sw, underBody, true, 2, w->m_style.mod_grad, mod_vc, w->m_style.mod_blendMode);
#else
                bbox |= w->Draw(spd, clipRect, pAlphaMask, x, y, sw, !w->m_style.alpha[0] && !w->m_style.alpha[1] && !alpha, true);
#endif
            }
            else if(w->m_style.borderStyle == 1 && w->m_pOpaqueBox)
            {
#ifdef _VSMOD // patch m004. gradient colors
                bbox |= w->m_pOpaqueBox->Draw(spd, clipRect, pAlphaMask, x, y, sw, true, false, 2, w->m_style.mod_grad, mod_vc, w->m_style.mod_blendMode);
#else
                bbox |= w->m_pOpaqueBox->Draw(spd, clipRect, pAlphaMask, x, y, sw, true, false);
#endif
            }
        }

        p.x += w->m_width;
    }

    return(bbox);
}

#ifdef _VSMOD // patch m006. moveable vector clip
CRect CLine::PaintBody(SubPicDesc& spd, CRect& clipRect, BYTE* pAlphaMask, CPoint p, CPoint org, int time, int alpha, MOD_MOVEVC& mod_vc, REFERENCE_TIME rt)
#else
CRect CLine::PaintBody(SubPicDesc& spd, CRect& clipRect, BYTE* pAlphaMask, CPoint p, CPoint org, int time, int alpha)
#endif
{
    CRect bbox(0, 0, 0, 0);

    POSITION pos = GetHeadPosition();
    while(pos)
    {
        CWord* w = GetNext(pos);
#ifdef _VSMOD
        w->m_anchor = CPoint(p.x - w->m_style.mod_horizontalSpace, p.y - w->m_style.mod_verticalSpace + m_ascent - w->m_ascent) + w->JitterAt(rt);
#endif

        if(w->m_fLineBreak) return(bbox); // should not happen since this class is just a line of text without any breaks
#ifdef _VSMOD
        // vpatch v002. Horizontal fontspacing
        int x = p.x - w->m_style.mod_horizontalSpace;
        // patch m001. Vertical fontspacing
        int y = p.y - w->m_style.mod_verticalSpace + m_ascent - w->m_ascent;
#else
        int x = p.x;
        int y = p.y + m_ascent - w->m_ascent;
#endif
        // colors

        DWORD aprimary = w->m_style.alpha[0];
        if(alpha > 0) aprimary += MulDiv(alpha, 0xff - w->m_style.alpha[0], 0xff);
        COLORREF primary = revcolor(w->m_style.colors[0]) | ((0xff - aprimary) << 24);

        DWORD asecondary = w->m_style.alpha[1];
        if(alpha > 0) asecondary += MulDiv(alpha, 0xff - w->m_style.alpha[1], 0xff);
        COLORREF secondary = revcolor(w->m_style.colors[1]) | ((0xff - asecondary) << 24);

        DWORD sw[6] = {primary, 0, secondary};

        // karaoke

        double t;

        if(w->m_ktype == 0 || w->m_ktype == 2)
        {
            t = time < w->m_kstart ? 0 : 1;
        }
        else if(w->m_ktype == 1)
        {
            if(time < w->m_kstart) t = 0;
            else if(time < w->m_kend)
            {
                t = 1.0 * (time - w->m_kstart) / (w->m_kend - w->m_kstart);

                double angle = fmod(w->m_style.fontAngleZ, 360.0);
                if(angle > 90 && angle < 270)
                {
                    t = 1 - t;
                    COLORREF tmp = sw[0];
                    sw[0] = sw[2];
                    sw[2] = tmp;
                }
            }
            else t = 1.0;
        }

        if(t >= 1)
        {
            sw[1] = 0xffffffff; // the first colour everywhere
        }

        sw[4] = sw[2];
        sw[5] = 0x00ffffff;

#ifdef _VSMOD // patch m011. jitter
        CPoint mod_jitter = w->JitterAt(rt);
        x += mod_jitter.x;
        y += mod_jitter.y;
        // patch m010. png background
        // subpixel positioning
        w->m_style.mod_grad.subpixx = x & 7;
        w->m_style.mod_grad.subpixy = y & 7;
        w->m_style.mod_grad.fadalpha = alpha;
#endif

#if defined (_VSMOD) && defined(_LUA)
            w->Paint(CPoint(x, y), org, 1);
#else
            w->Paint(CPoint(x, y), org);
#endif

        // where the first colour ends and the second begins
        if(w->m_ktype == 1 && time >= w->m_kstart)
            sw[3] = w->SungTo(t);
        else
            sw[3] = ((int)w->m_style.outlineWidthX >> 3)
#ifdef _VSMOD
                    + w->CardLeft()
#endif
                    ;

#ifdef _VSMOD // patch m004. gradient colors
        bbox |= w->Draw(spd, clipRect, pAlphaMask, x, y, sw, true, false, 0, w->m_style.mod_grad, mod_vc, w->m_style.mod_blendMode);
#else
        bbox |= w->Draw(spd, clipRect, pAlphaMask, x, y, sw, true, false);
#endif
        p.x += w->m_width;
    }

    return(bbox);
}


// CSubtitle

CSubtitle::CSubtitle()
{
    memset(m_effects, 0, sizeof(Effect*)*EF_NUMBEROFEFFECTS);
    m_pClipper = NULL;
    m_clipInverse = false;
    m_scalex = m_scaley = 1;
    m_layoutx = m_layouty = 0;
    m_frame = -1;
#ifdef _VSMOD
    m_f3d = m_fCamera = false;
    m_size3d = -1;
    m_fSized = false;
    m_camHash = 0;
    m_cam.clear();
    m_deeper = m_deepened = 0;
    m_fLight = false;
    m_light.clear();
    m_mat.clear();
    m_fOccl = false;
    m_occl[0] = m_occl[1] = m_occl[2] = m_occl[3] = 0;
    m_occl[4] = 100;
    m_fMade = m_fMadeVideo = m_fMadeShape = false;
#endif
}

#ifdef _VSMOD
void CSubtitle::StaggerAt(int time)
{
    if(m_stagger->total < 0)
    {
        // Count after breaking lines and joining adjacent spans. The animated
        // outline never changes the advances or the placement of other words.
        int total = 0;
        for(POSITION p = GetHeadPosition(); p; )
        {
            CLine* l = GetNext(p);
            for(POSITION q = l->GetHeadPosition(); q; )
            {
                CText* t = dynamic_cast<CText*>(l->GetNext(q));
                if(!t || t->m_fWhiteSpaceChar || t->m_fLineBreak || t->m_style.mod_vert ||
                    t->m_style.mod_fontOrient || t->m_style.borderStyle == 1 || t->Text().GetLength()>4096) continue;
                t->m_motion = std::make_shared<vsfm::LetterMotion>(t->Text(), total);
            }
        }
        m_stagger->total = total;
    }
    for(POSITION p = GetHeadPosition(); p; )
    {
        CLine* l = GetNext(p);
        for(POSITION q = l->GetHeadPosition(); q; )
        {
            CText* t = dynamic_cast<CText*>(l->GetNext(q));
            if(t && t->m_motion && t->m_motion->Seek(*m_stagger, time)) t->Repath();
        }
    }
}
#endif

CSubtitle::~CSubtitle()
{
    Empty();
}

void CSubtitle::Empty()
{
    POSITION pos = GetHeadPosition();
    while(pos) delete GetNext(pos);

    pos = m_words.GetHeadPosition();
    while(pos) delete m_words.GetNext(pos);

    for(ptrdiff_t i = 0; i < EF_NUMBEROFEFFECTS; i++)
    {
        if(m_effects[i]) delete m_effects[i];
    }
    memset(m_effects, 0, sizeof(Effect*)*EF_NUMBEROFEFFECTS);

    if(m_pClipper) delete m_pClipper;
    m_pClipper = NULL;
}

int CSubtitle::GetFullWidth()
{
    int width = 0;

    POSITION pos = m_words.GetHeadPosition();
    while(pos) width += m_words.GetNext(pos)->m_width;

    return(width);
}

int CSubtitle::GetFullLineWidth(POSITION pos)
{
    int width = 0;

    while(pos)
    {
        CWord* w = m_words.GetNext(pos);
        if(w->m_fLineBreak) break;
        width += w->m_width;
    }

    return(width);
}

int CSubtitle::GetWrapWidth(POSITION pos, int maxwidth)
{
    if(m_wrapStyle == 0 || m_wrapStyle == 3)
    {
        if(maxwidth > 0)
        {
//			int fullwidth = GetFullWidth();
            int fullwidth = GetFullLineWidth(pos);

            int minwidth = (int)(fullwidth / (abs((__int64)fullwidth) / maxwidth + 1));

            int width = 0, wordwidth = 0;

            while(pos && width < minwidth)
            {
                CWord* w = m_words.GetNext(pos);
                wordwidth = w->m_width;
                if(abs(width + wordwidth) < abs(maxwidth)) width += wordwidth;
            }

            if(m_wrapStyle == 3 && width < fullwidth && fullwidth - width + wordwidth < maxwidth) width -= wordwidth;
            maxwidth = width;
        }
    }
    else if(m_wrapStyle == 1)
    {
//		maxwidth = maxwidth;
    }
    else if(m_wrapStyle == 2)
    {
        maxwidth = INT_MAX;
    }

    return(maxwidth);
}

CLine* CSubtitle::GetNextLine(POSITION& pos, int maxwidth)
{
    if(pos == NULL) return(NULL);

    CLine* ret = DNew CLine();
    if(!ret) return(NULL);

#if defined(_VSMOD) && defined(_LUA)

#endif

    ret->m_width = ret->m_ascent = ret->m_descent = ret->m_borderX = ret->m_borderY = 0;

    maxwidth = GetWrapWidth(pos, maxwidth);

    bool fEmptyLine = true;

    while(pos)
    {
        const POSITION wpos = pos;
        CWord* w = m_words.GetNext(pos);

        if(ret->m_ascent < w->m_ascent) ret->m_ascent = w->m_ascent;
        if(ret->m_descent < w->m_descent) ret->m_descent = w->m_descent;
        if(ret->m_borderX < w->m_style.outlineWidthX) ret->m_borderX = (int)(w->m_style.outlineWidthX + 0.5);
        if(ret->m_borderY < w->m_style.outlineWidthY) ret->m_borderY = (int)(w->m_style.outlineWidthY + 0.5);

        if(w->m_fLineBreak)
        {
            if(fEmptyLine)
            {
                ret->m_ascent /= 2;
                ret->m_descent /= 2;
                ret->m_borderX = ret->m_borderY = 0;
            }

            ret->Compact();

            return(ret);
        }

        fEmptyLine = false;

        bool fWSC = w->m_fWhiteSpaceChar;

        int width = w->m_width;
        POSITION pos2 = pos;
        while(pos2)
        {
            if(m_words.GetAt(pos2)->m_fWhiteSpaceChar != fWSC
               || m_words.GetAt(pos2)->m_fLineBreak) break;

            CWord* w2 = m_words.GetNext(pos2);
            width += w2->m_width;
        }

        if((ret->m_width += width) <= maxwidth || ret->IsEmpty())
        {
            // the line takes the words over; m_words is not read again once the lines are made
            ret->AddTail(w);
            m_words.SetAt(wpos, NULL);

            while(pos != pos2)
            {
                const POSITION p0 = pos;
                ret->AddTail(m_words.GetNext(pos));
                m_words.SetAt(p0, NULL);
            }

            pos = pos2;
        }
        else
        {
            if(pos) m_words.GetPrev(pos);
            else pos = m_words.GetTailPosition();

            ret->m_width -= width;

            break;
        }
    }

    ret->Compact();

    return(ret);
}

#ifdef _VSMOD
// Applying a fractional mask once per pass lets a shadow show through an
// opaque fill. Where several passes overlap, save just the tiles they draw on
// and apply the clip to the line's combined result. No video-sized scratch.
class FeatherLine final : public ClipTiles
{
    enum { Side = 32, PerBlock = 64 };
    typedef std::unique_ptr<DWORD, decltype(&vsfm::BigFree)> Block;
    struct Tile { int x, y; DWORD* pixels; };
    SubPicDesc& dst;
    MOD_MOVEVC mask;
    int cols;
    std::vector<BYTE> taken;
    std::vector<Tile> saved;
    std::vector<Block> blocks;

    DWORD* row(int y) const { return (DWORD*)((BYTE*)dst.bits + (ptrdiff_t)y * dst.pitch); }
    static DWORD pair(DWORD a, DWORD b, DWORD f)
    {
        const DWORD lanes = 0x00ff00ff;
        const DWORD q = (a & lanes) * (255 - f) + (b & lanes) * f + 0x00800080;
        return ((q + ((q >> 8) & lanes)) >> 8) & lanes;
    }

public:
    static bool Needed(CSubtitle* s, const SubPicDesc& dst, bool late)
    {
        if(dst.w <= 0 || dst.h <= 0 || (long long)dst.w * dst.h > vsfm::kMostLayers / 4) return false;
        // Deferred video, rays and glows have separate output buffers. Their
        // own coverage paths must clip the source of the effect as before.
        if(late && (s->m_fMadeVideo || s->m_layers)) return false;
        bool several = s->GetCount() > 1 || s->m_layers != NULL;
        for(POSITION lp = s->GetHeadPosition(); lp; )
        {
            CLine* l = s->GetNext(lp);
            several = several || l->GetCount() > 1;
            for(POSITION wp = l->GetHeadPosition(); wp; )
            {
                const STSStyle& st = l->GetNext(wp)->m_style;
                if(st.mod_blendMode != BLEND_NORMAL || st.mod_grad.raysK > 0) return false;
                if(st.shadowDepthX || st.shadowDepthY || st.borderStyle == 1) several = true;
            }
        }
        return several;
    }
    FeatherLine(SubPicDesc& spd, const MOD_MOVEVC& vc, BYTE* alpha)
        : dst(spd), mask(vc), cols((dst.w - 1) / Side + 1),
          taken((size_t)cols * ((dst.h - 1) / Side + 1), 0)
    {
        mask.curpos = CPoint(0, 0);
        mask.hfull = dst.h - 1;
        mask.alphamask = alpha;
    }
    void Save(const CRect& area) override
    {
        if(area.IsRectEmpty()) return;
        for(int y = area.top / Side; y <= (area.bottom - 1) / Side; y++)
            for(int x = area.left / Side; x <= (area.right - 1) / Side; x++)
            {
                BYTE& used = taken[(size_t)y * cols + x];
                if(used) continue;
                used = 1;
                const int i = (int)(saved.size() % PerBlock);
                if(!i)
                {
                    Block b((DWORD*)vsfm::BigAlloc(sizeof(DWORD) * Side * Side * PerBlock), &vsfm::BigFree);
                    if(!b) throw std::bad_alloc();
                    blocks.push_back(std::move(b));
                }
                Tile t = { x * Side, y * Side, blocks.back().get() + i * Side * Side };
                const int w = min((int)Side, dst.w - t.x), h = min((int)Side, dst.h - t.y);
                for(int r = 0; r < h; r++)
                    memcpy(t.pixels + r * Side, row(t.y+r) + t.x, w * sizeof(DWORD));
                saved.push_back(t);
            }
    }
    void Finish()
    {
        vsfm::ParallelRows((int)saved.size(), Side * Side, [&](int a, int b)
        {
            for(int i = a; i < b; i++)
            {
                const Tile& t = saved[i];
                const int w = min((int)Side, dst.w - t.x), h = min((int)Side, dst.h - t.y);
                for(int r = 0; r < h; r++)
                {
                    DWORD* to = row(t.y+r) + t.x;
                    const DWORD* from = t.pixels + r * Side;
                    for(int x = 0; x < w; x++)
                    {
                        if(to[x] == from[x]) continue;
                        const DWORD f = mask.GetAlphaValue(t.x+x, mask.hfull - t.y-r);
                        if(!f) to[x] = from[x];
                        else if(f < 255) to[x] = pair(from[x], to[x], f) | (pair(from[x] >> 8, to[x] >> 8, f) << 8);
                    }
                }
            }
        }, 4, 32768);
        saved.clear();
    }
    ~FeatherLine()
    {
        // On allocation failure, never leave the line drawn without its clip.
        for(const auto& t : saved)
            for(int r = 0; r < Side && t.y+r < dst.h; r++)
                memcpy(row(t.y+r) + t.x, t.pixels + r * Side, min((int)Side, dst.w - t.x) * sizeof(DWORD));
    }
};

// Convolving an interval with the same kernel as a vector clip only needs two
// lookups in its running sum. Edges outside the video still contribute.
static void FeatherAxis(std::vector<float>& axis, int length, int first, int last, const GaussianKernel& f)
{
    axis.assign(length, 0);
    if(first >= last) return;
    std::vector<int> sum(f.width + 1, 0);
    for(int i = 0; i < f.width; i++) sum[i + 1] = sum[i] + f.kernel[i];
    auto at = [&](int edge, int i)
    {
        const long long t = (long long)edge - i + f.width / 2;
        return sum[t < 0 ? 0 : t > f.width ? f.width : (int)t];
    };
    for(int i = 0; i < length; i++)
        axis[i] = (float)(at(last, i) - at(first, i)) / f.divisor;
}
#endif

void CSubtitle::CreateClippers(CSize size)
{
    size.cx >>= 3;
    size.cy >>= 3;
    double blur = 0;
#ifdef _VSMOD
    if(m_clipBlur > 0 && (m_rectClip || m_pClipper) && size.cx > 0 && size.cy > 0)
    {
        // Clip coordinates are in script pixels even with ScaledBorderAndShadow off.
        // Stay where the centre of the filter's integer Gaussian has nonzero weight.
        blur = max(0.25, min(100.0, m_clipBlur * max(m_scalex, m_scaley)));
        m_feather.reset(new ClipFeather);
        if(m_rectClip)
        {
            const GaussianKernel f(blur);
            FeatherAxis(m_feather->x, size.cx, m_clip.left, m_clip.right, f);
            FeatherAxis(m_feather->y, size.cy, m_clip.top, m_clip.bottom, f);
            m_feather->inverse = m_clipInverse;
            // A single soft mask replaces the hard rectangle (four rectangles for \iclip).
            m_clip.SetRect(0, 0, size.cx, size.cy);
            m_clipInverse = false;
        }
    }
#endif
    if(m_pClipper) m_pClipper->MakeMask(blur);

    if(m_effects[EF_BANNER] && m_effects[EF_BANNER]->param[2])
    {
        int width = m_effects[EF_BANNER]->param[2];

        int w = size.cx, h = size.cy;

        if(!m_pClipper)
        {
            CStringW str;
            str.Format(L"m %d %d l %d %d %d %d %d %d", 0, 0, w, 0, w, h, 0, h);
#if defined (_VSMOD) && defined(_LUA)
            m_pClipper = DNew CClipper(str, size, 1, 1, false, L"", L, LuaLog, 0);
#else
            m_pClipper = DNew CClipper(str, size, 1, 1, false);
#endif
            if(!m_pClipper) return;
            m_pClipper->MakeMask(0);
        }
        if(!m_pClipper->m_pAlphaMask) return;

        int da = (64 << 8) / width;
        BYTE* am = m_pClipper->m_pAlphaMask;

        for(ptrdiff_t j = 0; j < h; j++, am += w)
        {
            int a = 0;
            int k = min(width, w);

            for(ptrdiff_t i = 0; i < k; i++, a += da)
                am[i] = (am[i] * a) >> 14;

            a = 0x40 << 8;
            k = w - width;

            if(k < 0)
            {
                a -= -k * da;
                k = 0;
            }

            for(ptrdiff_t i = k; i < w; i++, a -= da)
                am[i] = (am[i] * a) >> 14;
        }
    }
    else if(m_effects[EF_SCROLL] && m_effects[EF_SCROLL]->param[4])
    {
        int height = m_effects[EF_SCROLL]->param[4];

        int w = size.cx, h = size.cy;

        if(!m_pClipper)
        {
            CStringW str;
            str.Format(L"m %d %d l %d %d %d %d %d %d", 0, 0, w, 0, w, h, 0, h);
#if defined (_VSMOD) && defined(_LUA)
            m_pClipper = DNew CClipper(str, size, 1, 1, false, L"", L, LuaLog, 0);
#else
            m_pClipper = DNew CClipper(str, size, 1, 1, false);
#endif
            if(!m_pClipper) return;
            m_pClipper->MakeMask(0);
        }
        if(!m_pClipper->m_pAlphaMask) return;

        int da = (64 << 8) / height;
        int a = 0;
        int k = m_effects[EF_SCROLL]->param[0] >> 3;
        int l = k + height;
        if(k < 0)
        {
            a += -k * da;
            k = 0;
        }
        if(l > h)
        {
            l = h;
        }

        if(k < h)
        {
            BYTE* am = &m_pClipper->m_pAlphaMask[k*w];

            memset(m_pClipper->m_pAlphaMask, 0, am - m_pClipper->m_pAlphaMask);

            for(ptrdiff_t j = k; j < l; j++, a += da)
            {
                for(ptrdiff_t i = 0; i < w; i++, am++)
                    *am = ((*am) * a) >> 14;
            }
        }

        da = -(64 << 8) / height;
        a = 0x40 << 8;
        l = m_effects[EF_SCROLL]->param[1] >> 3;
        k = l - height;
        if(k < 0)
        {
            a += -k * da;
            k = 0;
        }
        if(l > h)
        {
            l = h;
        }

        if(k < h)
        {
            BYTE* am = &m_pClipper->m_pAlphaMask[k*w];

            int j = k;
            for(; j < l; j++, a += da)
            {
                for(ptrdiff_t i = 0; i < w; i++, am++)
                    *am = ((*am) * a) >> 14;
            }

            memset(am, 0, (h - j)*w);
        }
    }
}

void CSubtitle::MakeLines(CSize size, CRect marginRect)
{
    CSize spaceNeeded(0, 0);

    bool fFirstLine = true;

    m_topborder = m_bottomborder = 0;

    CLine* l = NULL;

    POSITION pos = m_words.GetHeadPosition();
    while(pos)
    {
        l = GetNextLine(pos, size.cx - marginRect.left - marginRect.right);
        if(!l) break;

        if(fFirstLine)
        {
            m_topborder = l->m_borderY;
            fFirstLine = false;
        }

        spaceNeeded.cx = max(l->m_width + l->m_borderX, spaceNeeded.cx);
        spaceNeeded.cy += l->m_ascent + l->m_descent;

        AddTail(l);
    }

    if(l) m_bottomborder = l->m_borderY;

    m_rect = CRect(
                 CPoint((m_scrAlignment % 3) == 1 ? marginRect.left
                        : (m_scrAlignment % 3) == 2 ? (marginRect.left + (size.cx - marginRect.right) - spaceNeeded.cx + 1) / 2
                        : (size.cx - marginRect.right - spaceNeeded.cx),
                        m_scrAlignment <= 3 ? (size.cy - marginRect.bottom - spaceNeeded.cy)
                        : m_scrAlignment <= 6 ? (marginRect.top + (size.cy - marginRect.bottom) - spaceNeeded.cy + 1) / 2
                        : marginRect.top),
                 spaceNeeded);
}

// CScreenLayoutAllocator

void CScreenLayoutAllocator::Empty()
{
    m_subrects.RemoveAll();
    m_byEntry.clear();
}

void CScreenLayoutAllocator::AdvanceToSegment(int segment, const CAtlArray<int>& sa)
{
    m_byEntry.clear();
    if(m_subrects.IsEmpty()) return;

    std::unordered_set<int> shown(sa.GetData(), sa.GetData() + sa.GetCount());
    POSITION pos = m_subrects.GetHeadPosition();
    while(pos)
    {
        POSITION prev = pos;

        SubRect& sr = m_subrects.GetNext(pos);

        // using abs() makes it possible to play the subs backwards, too :)
        if(abs(sr.segment - segment) <= 1 && shown.count(sr.entry))
        {
            sr.segment = segment;
            m_byEntry.insert(std::make_pair(sr.entry, prev));
        }
        else m_subrects.RemoveAt(prev);
    }
}

// height: the frame's, in the unit of the lines' rectangles
CRect CScreenLayoutAllocator::AllocRect(CSubtitle* s, int segment, int entry, int layer, int collisions, int height)
{
    // TODO: handle collisions == 1 (reversed collisions)

    POSITION pos;
    const auto known = m_byEntry.find(entry);
    if(known != m_byEntry.end())
    {
        const SubRect& sr = m_subrects.GetAt(known->second);
        if(sr.segment == segment) return(sr.r + CRect(0, -s->m_topborder, 0, -s->m_bottomborder));
    }

    CRect r = s->m_rect + CRect(0, s->m_topborder, 0, s->m_bottomborder);

    bool fSearchDown = s->m_scrAlignment > 3;

    bool fOK;

    do
    {
        fOK = true;

        pos = m_subrects.GetHeadPosition();
        // (a line that has been moved a whole frame's height out of the frame is not seen wherever it goes on to)
        while(pos && r.top < 2 * height && r.bottom > -height)
        {
            SubRect& sr = m_subrects.GetNext(pos);

            if(layer == sr.layer && !(r & sr.r).IsRectEmpty())
            {
                if(fSearchDown)
                {
                    r.bottom = sr.r.bottom + r.Height();
                    r.top = sr.r.bottom;
                }
                else
                {
                    r.top = sr.r.top - r.Height();
                    r.bottom = sr.r.top;
                }

                fOK = false;
            }
        }
    }
    while(!fOK);

    SubRect sr;
    sr.r = r;
    sr.segment = segment;
    sr.entry = entry;
    sr.layer = layer;
    m_byEntry[entry] = m_subrects.AddTail(sr);

    return(sr.r + CRect(0, -s->m_topborder, 0, -s->m_bottomborder));
}

// CRenderedTextSubtitle

bool CRenderedTextSubtitle::s_useLibass = false;

CRenderedTextSubtitle::CRenderedTextSubtitle(CCritSec* pLock, STSStyle *styleOverride, bool doOverride)
    : ISubPicProviderImpl(pLock), m_doOverrideStyle(doOverride), m_pStyleOverride(styleOverride)
{
    m_libass = s_useLibass ? new CLibassRenderer() : NULL;
    m_size = CSize(0, 0);
    m_hdrPass = 0;
    m_share = false;
    m_late = false;
    m_read = false;
    m_blank = false;
    m_frames = 0;

    m_scene = new RenderScene();
    InitializeSRWLock(&m_renderLock);
}

CRenderedTextSubtitle::~CRenderedTextSubtitle()
{
    Deinit();

    delete m_libass;
    delete m_scene;
}

void CRenderedTextSubtitle::UseLibass(bool use)
{
    if(use == (m_libass != NULL)) return;
    delete m_libass;
    m_libass = use ? new CLibassRenderer() : NULL;
}

void CRenderedTextSubtitle::OnOpened()
{
    if(m_libass && m_exttype == EXTSSA && m_mode == TIME) m_libass->SetFile(m_path, GetCount());
}

void CRenderedTextSubtitle::Copy(CSimpleTextSubtitle& sts)
{
    __super::Copy(sts);

    m_size = CSize(0, 0);

    if(CRenderedTextSubtitle* pRTS = dynamic_cast<CRenderedTextSubtitle*>(&sts))
    {
        m_size = pRTS->m_size;
        UseLibass(pRTS->m_libass != NULL);
    }
    if(m_libass) m_libass->Clear(); // its styles and lines are the copied ones
}

void CRenderedTextSubtitle::CopyOpened(CRenderedTextSubtitle& from)
{
    Copy(from);
    m_size = CSize(0, 0);
    OnOpened(); // libass reads the file itself
}

void CRenderedTextSubtitle::Empty()
{
    Deinit();
    if(m_libass) m_libass->Clear();

    __super::Empty();
}

void CRenderedTextSubtitle::OnChanged()
{
    __super::OnChanged();
    if(m_libass) m_libass->Changed(GetCount());

    POSITION pos = m_subtitleCache.GetStartPosition();
    while(pos)
    {
        int i;
        CSubtitle* s;
        m_subtitleCache.GetNextAssoc(pos, i, s);
        delete s;
    }

    m_subtitleCache.RemoveAll();

    m_sla.Empty();
}

bool CRenderedTextSubtitle::Init(CSize size, CRect vidrect)
{
    Deinit();

    m_size = CSize(size.cx * 8, size.cy * 8);
    m_vidrect = CRect(vidrect.left * 8, vidrect.top * 8, vidrect.right * 8, vidrect.bottom * 8);

    m_sla.Empty();

    return(true);
}

void CRenderedTextSubtitle::Deinit()
{
    POSITION pos = m_subtitleCache.GetStartPosition();
    while(pos)
    {
        int i;
        CSubtitle* s;
        m_subtitleCache.GetNextAssoc(pos, i, s);
        delete s;
    }

    m_subtitleCache.RemoveAll();

    m_sla.Empty();

    m_size = CSize(0, 0);
    m_vidrect.SetRectEmpty();
}

// the milliseconds a pixel of the picture takes in a line that scrolls: at least one for a pixel of the video, or of
// LayoutRes where the script names it, and whole ones
static double ScrollPace(int delay, double scale, double layout)
{
    if(!(layout > 0)) return (int)(max(1.0 * delay / scale, 1));
    return (int)(max(1.0 * delay * layout / scale, 1)) / layout;
}

// how far it has come, in eighths of a pixel of the picture; far beyond any picture is far enough
static int Scrolled(int time, double pace)
{
    return (int)min(time * 8.0 / pace, 268435456.0);
}

void CRenderedTextSubtitle::ParseEffect(CSubtitle* sub, CString str)
{
    str.Trim();
    if(!sub || str.IsEmpty()) return;

    const TCHAR* s = _tcschr(str, ';');
    if(!s)
    {
        s = (LPTSTR)(LPCTSTR)str;
        s += str.GetLength() - 1;
    }
    s++;
    CString effect = str.Left(s - str);

    if(!effect.CompareNoCase(_T("Banner;")))
    {
        int delay, lefttoright = 0, fadeawaywidth = 0;
        if(_stscanf(s, _T("%d;%d;%d"), &delay, &lefttoright, &fadeawaywidth) < 1) return;

        Effect* e = DNew Effect;
        if(!e) return;

        sub->m_effects[e->type = EF_BANNER] = e;
        e->pace = ScrollPace(delay, sub->m_scalex, sub->m_layoutx);
        e->param[1] = lefttoright;
        e->param[2] = (int)(sub->m_scalex * fadeawaywidth);

        sub->m_wrapStyle = 2;
    }
    else if(!effect.CompareNoCase(_T("Scroll up;")) || !effect.CompareNoCase(_T("Scroll down;")))
    {
        int top, bottom, delay, fadeawayheight = 0;
        if(_stscanf(s, _T("%d;%d;%d;%d"), &top, &bottom, &delay, &fadeawayheight) < 3) return;

        if(top > bottom)
        {
            int tmp = top;
            top = bottom;
            bottom = tmp;
        }

        Effect* e = DNew Effect;
        if(!e) return;

        sub->m_effects[e->type = EF_SCROLL] = e;
        e->param[0] = (int)(sub->m_scaley * top * 8);
        e->param[1] = (int)(sub->m_scaley * bottom * 8);
        e->pace = ScrollPace(delay, sub->m_scaley, sub->m_layouty);
        e->param[3] = (effect.GetLength() == 12);
        e->param[4] = (int)(sub->m_scaley * fadeawayheight);
    }
}

void CRenderedTextSubtitle::ParseString(CSubtitle* sub, CStringW str, STSStyle& style)
{
    if(!sub) return;

    str.Replace(L"\\N", L"\n");
    str.Replace(L"\\n", (sub->m_wrapStyle < 2 || sub->m_wrapStyle == 3) ? L" " : L"\n");
    str.Replace(L"\\h", L"\x00A0");

    for(size_t i = 0, j = 0, len = str.GetLength(); j <= len; j++)
    {
        WCHAR c = str[j];

        if(c != '\n' && c != ' ' && c != '\x00A0' && c != 0)
            continue;

        if(i < j)
        {
            if(CWord* w = DNew CText(style, str.Mid(i, j - i), m_ktype, m_kstart, m_kend, sub->m_scalex, sub->m_scaley))
            {
#if defined (_VSMOD) && defined(_LUA)
                w->L = L;
                w->LuaLog = LuaLog;
                w->m_entry = m_entry;
                w->LuaRendererHandler = style.LuaRendererHandler;
#endif
                sub->m_words.AddTail(w);
                m_kstart = m_kend;
            }
        }

        if(c == '\n')
        {
            if(CWord* w = DNew CText(style, CStringW(), m_ktype, m_kstart, m_kend, sub->m_scalex, sub->m_scaley))
            {
#if defined (_VSMOD) && defined(_LUA)
                w->L = L;
                w->LuaLog = LuaLog;
                w->m_entry = m_entry;
                w->LuaRendererHandler = style.LuaRendererHandler;
#endif
                sub->m_words.AddTail(w);
                m_kstart = m_kend;
            }
        }
        else if(c == ' ' || c == '\x00A0')
        {
            if(CWord* w = DNew CText(style, CStringW(c), m_ktype, m_kstart, m_kend, sub->m_scalex, sub->m_scaley))
            {
#if defined (_VSMOD) && defined(_LUA)
                w->L = L;
                w->LuaLog = LuaLog;
                w->m_entry = m_entry;
                w->LuaRendererHandler = style.LuaRendererHandler;
#endif
                sub->m_words.AddTail(w);
                m_kstart = m_kend;
            }
        }

        i = j + 1;
    }

    return;
}

// what \p<n> and the scale of a \clip divide a drawing's sizes by: 2^(n-1), up to 2^30
static int DrawingScale(int n)
{
    return 1 << (min(max(n, 1), 31) - 1);
}

void CRenderedTextSubtitle::ParsePolygon(CSubtitle* sub, CStringW str, STSStyle& style)
{
    if(!sub || !str.GetLength() || !m_nPolygon) return;

    if(CWord* w = DNew CPolygon(style, str, m_ktype, m_kstart, m_kend, sub->m_scalex / DrawingScale(m_nPolygon), sub->m_scaley / DrawingScale(m_nPolygon), m_polygonBaselineOffset))
    {
#if defined (_VSMOD) && defined(_LUA)
        w->L = L;
        w->LuaLog = LuaLog;
        w->m_entry = m_entry;
        w->LuaRendererHandler = style.LuaRendererHandler;
#endif
        sub->m_words.AddTail(w);
        m_kstart = m_kend;
    }
}

#ifdef _LUA
void CRenderedTextSubtitle::ParseLuaTable(CSubtitle* sub, STSStyle& style)
{
    // Check "style" table:
    if(LuaIsTable(L, L"style"))
    {
        // Push table on top
        lua_getfield(L, -1, "style");
        
        // Font style
        if(LuaIsNumber(L, L"fs")) style.fontSize = LuaGetFloat(L, L"fs");
        if(LuaIsBool(L, L"bold")) style.fontWeight = (LuaGetBool(L, L"bold") ? FW_BOLD : FW_NORMAL);
        if(LuaIsBool(L, L"italic")) style.fItalic = LuaGetBool(L, L"italic");
        if(LuaIsBool(L, L"underline")) style.fUnderline = LuaGetBool(L, L"underline");
        if(LuaIsBool(L, L"strikeout")) style.fStrikeOut = LuaGetBool(L, L"strikeout");

        // Blur
        if(LuaIsNumber(L, L"blur")) style.fGaussianBlurX = style.fGaussianBlurY = LuaGetFloat(L, L"blur");
        if(LuaIsNumber(L, L"be")) style.fBlur = LuaGetFloat(L, L"be");

        // Transformation
        if(LuaIsNumber(L, L"frx")) style.fontAngleX = LuaGetFloat(L, L"frx");
        if(LuaIsNumber(L, L"fry")) style.fontAngleY = LuaGetFloat(L, L"fry");
        if(LuaIsNumber(L, L"frz")) style.fontAngleZ = LuaGetFloat(L, L"frz");
        if(LuaIsNumber(L, L"fax")) style.fontShiftX = LuaGetFloat(L, L"fax");
        if(LuaIsNumber(L, L"fay")) style.fontShiftY = LuaGetFloat(L, L"fay");
        if(LuaIsNumber(L, L"fscx")) style.fontScaleX = LuaGetFloat(L, L"fscx");
        if(LuaIsNumber(L, L"fscy")) style.fontScaleY = LuaGetFloat(L, L"fscy");
        if(LuaIsNumber(L, L"fsc")) style.fontScaleX = style.fontScaleY = LuaGetFloat(L, L"fsc");

        // Shadow and border
        if(LuaIsNumber(L, L"shadx")) style.shadowDepthX = LuaGetFloat(L, L"shadx");
        if(LuaIsNumber(L, L"shady")) style.shadowDepthY = LuaGetFloat(L, L"shady");
        if(LuaIsNumber(L, L"shad")) style.shadowDepthX = style.shadowDepthY = LuaGetFloat(L, L"shad");
        if(LuaIsNumber(L, L"bordx")) style.outlineWidthX = LuaGetFloat(L, L"bordx");
        if(LuaIsNumber(L, L"bordy")) style.outlineWidthY = LuaGetFloat(L, L"bordy");
        if(LuaIsNumber(L, L"bord")) style.outlineWidthX = style.outlineWidthY = LuaGetFloat(L, L"bord");

        // Alphas
        if(LuaIsNumber(L, L"a1")) style.alpha[0] = LuaGetInt(L, L"a1") & 0xFF;
        if(LuaIsNumber(L, L"a2")) style.alpha[1] = LuaGetInt(L, L"a2") & 0xFF;
        if(LuaIsNumber(L, L"a3")) style.alpha[2] = LuaGetInt(L, L"a3") & 0xFF;
        if(LuaIsNumber(L, L"a4")) style.alpha[3] = LuaGetInt(L, L"a4") & 0xFF;

        // Colors
        if(LuaIsNumber(L, L"c1")) style.colors[0] = LuaGetInt(L, L"c1") & 0xFFFFFF;
        if(LuaIsNumber(L, L"c2")) style.colors[1] = LuaGetInt(L, L"c2") & 0xFFFFFF;
        if(LuaIsNumber(L, L"c3")) style.colors[2] = LuaGetInt(L, L"c3") & 0xFFFFFF;
        if(LuaIsNumber(L, L"c4")) style.colors[3] = LuaGetInt(L, L"c4") & 0xFFFFFF;

        // Other
        if(LuaIsNumber(L, L"rndx")) style.mod_rand.X = LuaGetFloat(L, L"rndx");
        if(LuaIsNumber(L, L"rndy")) style.mod_rand.Y = LuaGetFloat(L, L"rndy");
        if(LuaIsNumber(L, L"rndz")) style.mod_rand.Z = LuaGetFloat(L, L"rndz");
        if(LuaIsNumber(L, L"rnds")) style.mod_rand.Seed = LuaGetFloat(L, L"rnds");
        if(LuaIsNumber(L, L"rnd"))
            style.mod_rand.X = style.mod_rand.Y = style.mod_rand.Z = LuaGetFloat(L, L"rnd");
        if(LuaIsNumber(L, L"fsp")) style.fontSpacing = LuaGetFloat(L, L"fsp");
        if(LuaIsNumber(L, L"fvsp")) style.mod_verticalSpace = LuaGetFloat(L, L"fvsp");
        if(LuaIsNumber(L, L"frs")) style.mod_fontOrient = LuaGetFloat(L, L"frs");

        // Pop table
        lua_pop(L, 1);
    }

    // Position
    // Check "pos" table:
    if(LuaIsTable(L, L"pos"))
    {
        // Push table on top
        lua_getfield(L, -1, "pos");
        if(LuaIsNumber(L, L"x") && LuaIsNumber(L, L"y"))
        {
            int X = LuaGetFloat(L, L"x") * sub->m_scalex * 8;
            int Y = LuaGetFloat(L, L"y") * sub->m_scaley * 8;

            if(Effect* e = DNew Effect)
            {
                e->param[0] = 0; // usual move
                e->param[1] = e->param[3] = X;
                e->param[2] = e->param[4] = Y;
                e->t[0] = e->t[1] = 0;

                sub->m_effects[EF_MOVE] = e;
            }
        }
        // Pop table
        lua_pop(L, 1);
    }
    // Check "org" table:
    if(LuaIsTable(L, L"org"))
    {
        // Push table on top
        lua_getfield(L, -1, "org");
        if(LuaIsNumber(L, L"x") && LuaIsNumber(L, L"y"))
        {
            int X = LuaGetFloat(L, L"x") * sub->m_scalex * 8;
            int Y = LuaGetFloat(L, L"y") * sub->m_scaley * 8;

            if(Effect* e = DNew Effect)
            {
                e->param[0] = 0; // usual move
                e->param[1] = e->param[3] = X;
                e->param[2] = e->param[4] = Y;
                e->t[0] = e->t[1] = 0;

                sub->m_effects[EF_ORG] = e;
            }
        }
        // Pop table
        lua_pop(L, 1);
    }
    // Vector clip position
    // Check "vcpos" table:
    if(LuaIsTable(L, L"vcpos"))
    {
        // Push table on top
        lua_getfield(L, -1, "vcpos");
        if(LuaIsNumber(L, L"x") && LuaIsNumber(L, L"y"))
        {
            int X = LuaGetFloat(L, L"x") * sub->m_scalex;
            int Y = LuaGetFloat(L, L"y") * sub->m_scaley;

            if(Effect* e = DNew Effect)
            {
                e->param[0] = 0; // usual move
                e->param[1] = e->param[3] = X;
                e->param[2] = e->param[4] = Y;
                e->t[0] = e->t[1] = 0;

                sub->m_effects[EF_VECTCLP] = e;
            }
        }
        // Pop table
        lua_pop(L, 1);
    }

    //  User data
    // Check "user" table:
    if(LuaIsTable(L, L"user"))
    {
        CStringA index;
        index.Format("sub_%d", m_entry);

        // Push table on top
        lua_getfield(L, -1, "user");
        lua_setglobal(L, index);
    }

    // Custom modify points before transform
    {
        CString LuaBeforeTransformHandler = CheckLuaHandler(L"beforetransform");
        CString LuaAfterTransformHandler = CheckLuaHandler(L"aftertransform");
        CString LuaCustomTransformHandler = CheckLuaHandler(L"customtransform");
        CString LuaClipStyleHandler = CheckLuaHandler(L"clipstyle");
        CString LuaRendererHandler = CheckLuaHandler(L"renderer");

        if(LuaBeforeTransformHandler.GetLength() > 0)
            style.LuaBeforeTransformHandler = LuaBeforeTransformHandler;
        if(LuaAfterTransformHandler.GetLength() > 0)
            style.LuaAfterTransformHandler = LuaAfterTransformHandler;
        if(LuaCustomTransformHandler.GetLength() > 0)
            style.LuaCustomTransformHandler = LuaCustomTransformHandler;
        if(LuaClipStyleHandler.GetLength() > 0)
            style.LuaClipStyleHandler = LuaClipStyleHandler;
        if(LuaRendererHandler.GetLength() > 0)
            style.LuaRendererHandler = LuaRendererHandler;
    }
}
#endif

// whether s begins with p: what !s.Find(p) asks, without searching the rest of s
static inline bool StartsWith(LPCWSTR s, LPCWSTR p)
{
    while(*p)
        if(*s++ != *p++) return false;
    return true;
}

// ---- an override block's tags, split once. ParseSSATag used to split the block's text into its tags (names and
// parameters, as strings) every time a line was made, and an animated line is made again for every frame; the split
// depends on the text alone, so it is kept, looked up by the text itself: a line edited (as in Aegisub, which opens
// the script again) is another text and is split afresh. What the tags do (their values, \t, Lua) is worked out
// each time as before. (The idea is from the parse caching in bLightZP's fork of xy-VSFilter.)
namespace
{
struct SSATagSplit
{
    CStringW name;                // as written, up to its bracket: a Lua function of this name is called instead
    CStringA nameA;               // ... in single bytes, when it is all ASCII
    bool ascii;
    CStringW cmd;                 // the tag it is read as
    std::vector<CStringW> params; // the bracket's parameters, then what was cut off the name
    size_t nBracket;              // how many came from the bracket
    bool made;                    // a tag of the script's own, \~name~tag(...); cmd is name~tag
    bool full;                    // written in full, \~vmoe~tag(...): a parameter left empty is there and not given
    bool tilde;                   // \t: a tag written \~name~tag(...) is among its tags, which may be its curve
    CStringA curve;               // \~vmoe~curve(formula): the formula; empty where it cannot be one
    const vsfm::made::Preset* preset = nullptr;
    bool tail = false;
};

const wchar_t kFullForm[] = L"~vmoe~";
const int kFullFormLen = _countof(kFullForm) - 1;

// the tags that have a full form: this filter's own, and \pos and \org for what it adds to them
bool HasFullForm(const CStringW& name)
{
    if(name == L"stagger") return true;
    static const wchar_t* const names[] =
    {
        L"3d", L"3dsbas", L"accept", L"blend", L"bloom", L"camera", L"cast", L"cpos", L"croll", L"ctarget", L"curve", L"distort", L"dither", L"dof",
        L"fov", L"frs", L"fsc", L"fshp", L"fsvp", L"glass", L"group", L"hdr", L"jitter", L"lcone", L"lens",
        L"lfall", L"light", L"lint", L"lit", L"lpos", L"lshadow", L"ltarget", L"ltype", L"mask", L"mat", L"mbord", L"mbsoft",
        L"mover", L"moves3", L"moves4", L"movevc", L"occl", L"org", L"ortho", L"pos", L"rays", L"rnd", L"rnds", L"rndx",
        L"rndy", L"rndz", L"shutter", L"vert", L"xblur", L"yblur", L"z",
    };
    if(name == L"clipblur") return true;
    LPCWSTR s = name;
    if(s[0] >= L'1' && s[0] <= L'4' && (!wcscmp(s + 1, L"vc") || !wcscmp(s + 1, L"va") || !wcscmp(s + 1, L"img")
                                        || !wcscmp(s + 1, L"noise")))
        return true;
    for(int k = 0; k < _countof(names); k++)
        if(!wcscmp(s, names[k])) return true;
    return false;
}

struct SSATagBlock
{
    CStringW text;
    std::vector<SSATagSplit> tags;
};

// a tag's number
static double TagNumber(LPCWSTR s)
{
    return vsfm::Bounded(wcstod(s, NULL));
}

// SDR white in cd/m2 (ITU-R BT.2408): the light of a colour that names none

// The light a value names in cd/m2, as the filter holds it: times SDR white, and never below white
static double TagLight(LPCWSTR s)
{
    const double g = TagNumber(s) / kSdrWhite;
    return g > 1 ? g : 1;
}

// where a colour's light begins in its value ("60C0FF&@800"), -1: it names none
static int LightAt(const CStringW& colour)
{
    return colour.Find(L'@');
}

// a split's parameters as ParseSSATag reads them (GetCount() and [] as the CAtlArray they were), the first n
class SSATagParams
{
    const CStringW* m_p;
    size_t m_n;
    bool m_full;
public:
    SSATagParams(const std::vector<CStringW>& v, size_t n, bool full = false) : m_p(v.empty() ? NULL : &v[0]), m_n(n), m_full(full) {}
    size_t GetCount() const { return m_n; }
    const CStringW& operator[](size_t i) const { return m_p[i]; }
    // whether parameter i is there and not left empty (only the full form keeps an empty one's place)
    bool Given(size_t i) const { return i < m_n && !m_p[i].IsEmpty(); }
    // for a tag of n values: whether to read it. The full form may give some of them; the others stay as they are
    bool Enough(size_t n) const { return m_n >= n || (m_full && m_n > 0); }
    // for a tag that moves something: whether its n values are given, with two times after them or none; the times
    // into t. In the full form one of the two may be missing: the line's start, or its end at ms
    bool Movement(size_t n, int* t, int end) const
    {
        for(size_t i = 0; i < n; i++)
            if(!Given(i)) return false;
        t[0] = t[1] = -1;
        if(m_n == n) return true;
        if(m_n != n + 2 && !(m_full && m_n == n + 1)) return false;
        t[0] = Given(n) ? wcstol(m_p[n], NULL, 10) : 0;
        t[1] = Given(n + 1) ? wcstol(m_p[n + 1], NULL, 10) : end;
        return true;
    }
};

#ifdef _VSMOD
// takes "@n" off the end of a colour in a list of values: its light, as TagLight has it, or 0 where it names none. False:
// what stands there is no number
static bool TakeLight(CStringW& colour, float& light)
{
    light = 0;
    const int at = LightAt(colour);
    if(at < 0) return true;
    const wchar_t* const from = (LPCWSTR)colour + at + 1;
    wchar_t* end;
    const double n = wcstod(from, &end);
    if(end == from || *end || !vsfm::IsNumber((float)n) || n < 0) return false;
    light = (float)TagLight(from);
    colour.Truncate(at);
    return true;
}

// Reject the whole list on a missing pair, so a typo cannot shift colours by a ring.
static bool ReadBorders(const SSATagParams& p, MOD_BORDERS& b)
{
    if(p.GetCount() % 2 || p.GetCount() > 2 * MOD_BORDERS::Max) return false;
    b.count = (int)p.GetCount() / 2;
    for(int i = 0; i < b.count; i++)
    {
        wchar_t* end;
        const wchar_t* w = p[2 * i];
        const double width = wcstod(w, &end);
        if(end == w || *end || !vsfm::IsNumber((float)width) || width < 0 || width > vsfm::kMostBorder) return false;
        CStringW s = p[2 * i + 1];
        if(!TakeLight(s, b.rings[i].light)) return false;
        if(s.Left(2).CompareNoCase(L"&H") == 0) s = s.Mid(2);
        if(s.Right(1) == L"&") s.Truncate(s.GetLength() - 1);
        const int n = s.GetLength();
        if((n != 6 && n != 8) || wcsspn(s, L"0123456789abcdefABCDEF") != n) return false;
        const DWORD c = wcstoul(s, NULL, 16);
        b.rings[i].width = width;
        b.rings[i].color = ((255 - (c >> 24)) << 24) | revcolor(c & 0xffffff);
    }
    return true;
}
#endif

void SplitSSATags(const CStringW& str, std::vector<SSATagSplit>& out)
{
    LPCWSTR src = str;

    for(int i = 0, j; (j = str.Find('\\', i)) >= 0; i = j)
    {
        // the tag's name, with a value written straight after it (\fscx120): up to a bracket or the next tag
        const int n0 = ++j;
        while(src[j] && src[j] != '(' && src[j] != '\\') j++;
        CStringW cmd(src + n0, j - n0);
        cmd.Trim();
        if(cmd.IsEmpty()) continue;

        // Presets have a fixed positional list and require brackets. Consume a
        // whole name before the rules for short legacy prefixes such as \p.
        if(const auto* preset = vsfm::made::FindPreset(cmd))
        {
            if(src[j] != '(') continue;
            const int first = ++j;
            while(src[j] && src[j] != ')' && src[j] != '\\') j++;
            if(src[j] != ')') continue;
            SSATagSplit t = {};
            t.preset = preset;
            t.cmd = t.name = cmd;
            if(j != first)
            {
                for(int at = first; at <= j; )
                {
                    int next = at;
                    while(next < j && src[next] != ',') next++;
                    t.params.push_back(CStringW(src + at, next - at).Trim());
                    if(t.params.size() > preset->tag.params.size()) break;
                    at = next + 1;
                }
            }
            if(cmd == L"tail" || cmd == L"~vmoe~tail")
            {
                // A shorthand that only updates the pointer on an existing plate.
                t.tail = true;
                if(t.params.empty())
                {
                    t.params.resize(3);
                    t.params[2] = L"0";
                }
                else
                {
                    if(t.params.size() < 2 || t.params.size() > 3 || t.params[0].IsEmpty() || t.params[1].IsEmpty()) continue;
                    if(t.params.size() == 2) t.params.push_back(L"24");
                }
                t.params.insert(t.params.begin(), 9, CStringW());
            }
            t.nBracket = t.params.size();
            if(t.params.size() <= preset->tag.params.size()) out.push_back(t);
            continue;
        }

        // \~vmoe~tag(...), the full form of this filter's tags: other renderers pass over it, where they may read the
        // short names as other tags (\rays as \r). Its name is compared whole, and it always has its brackets
        if(cmd == L"stagger") cmd = L"~vmoe~stagger"; // preserve optional empty arguments
        const bool full = StartsWith(cmd, kFullForm), brackets = src[j] == '(';
        // a tag of the script's own looks the same, with another name before the second tilde
        const bool made = !full && brackets && cmd[0] == L'~' && cmd.Find(L'~', 1) > 1;
        if(!brackets && (cmd == L"mbord" || cmd == L"mbsoft")) continue;

        CAtlArray<CStringW> params;

        if(src[j] == '(')
        {
            // complex tags search: up to the matching bracket
            const int p0 = ++j;
            for(int br = 1; src[j]; j++) // 1 bracket
            {
                if(src[j] == '(') br++;
                if(src[j] == ')') br--;
                if(br == 0) break;
            }
            if((cmd == L"clipblur" || (full && cmd.Mid(kFullFormLen).Trim() == L"clipblur")) &&
                (src[j] != ')' || wmemchr(src + p0, ',', j - p0))) continue;
            CStringW param(src + p0, j - p0);
            if(cmd == L"~vmoe~stagger" && src[j] != ')') continue;
            param.Trim();

            // Keep missing widths/colours: only an empty list resets the extra borders.
            const bool pairs = cmd == L"mbord" || cmd == L"mbsoft" ||
                (full && (cmd.Mid(kFullFormLen).Trim() == L"mbord" || cmd.Mid(kFullFormLen).Trim() == L"mbsoft"));
            if(pairs && src[j] != ')') continue;
            // split at commas until a backslash comes first: from there on it is one parameter (the tags of \t)
            const LPCWSTR e = (LPCWSTR)param + param.GetLength(), b = wmemchr((LPCWSTR)param, '\\', param.GetLength());
            for(LPCWSTR q = param; q < e; )
            {
                LPCWSTR c = wmemchr(q, ',', e - q);
                const bool comma = c && (!b || c < b);
                CStringW p(q, int((comma ? c : e) - q));
                p.Trim();
                if(!p.IsEmpty() || full || made || pairs) params.Add(p);
                q = comma ? c + 1 : e;
            }
            if(pairs && param.Right(1) == L",") params.Add(CStringW());
            // empty ones at the end are as if left out
            while(!pairs && params.GetCount() > 0 && params[params.GetCount() - 1].IsEmpty()) params.RemoveAt(params.GetCount() - 1);
        }

        SSATagSplit t;
        t.name = cmd;
        t.nBracket = params.GetCount();
        t.full = full;
        t.made = made;
        if(made) cmd = cmd.Mid(1);
        else if(full)
        {
            cmd = cmd.Mid(kFullFormLen).Trim();
            if(!brackets || !HasFullForm(cmd)) continue;
        }
        else if(StartsWith(cmd, L"1c") || StartsWith(cmd, L"2c") || StartsWith(cmd, L"3c") || StartsWith(cmd, L"4c"))
            params.Add(cmd.Mid(2).Trim(L"&H")), cmd = cmd.Left(2);
        else if(StartsWith(cmd, L"1a") || StartsWith(cmd, L"2a") || StartsWith(cmd, L"3a") || StartsWith(cmd, L"4a"))
            params.Add(cmd.Mid(2).Trim(L"&H")), cmd = cmd.Left(2);
#ifdef _VSMOD // patch m010. png background
        else if(StartsWith(cmd, L"1img") || StartsWith(cmd, L"2img") || StartsWith(cmd, L"3img") || StartsWith(cmd, L"4img"))
            ;//params.Add(cmd.Mid(4)), cmd = cmd.Left(4);
        else if(StartsWith(cmd, L"1noise") || StartsWith(cmd, L"2noise") || StartsWith(cmd, L"3noise") || StartsWith(cmd, L"4noise"))
            ;
        else if(StartsWith(cmd, L"glass") || StartsWith(cmd, L"bloom") || StartsWith(cmd, L"mask") || StartsWith(cmd, L"group")
                || StartsWith(cmd, L"rays"))
            ;
        // tags of builds before r5.3.1-vmod, samples now (docs/samples): passed over, and not read as \s and \i
        else if(StartsWith(cmd, L"smoke") || StartsWith(cmd, L"liquid") || StartsWith(cmd, L"ink"))
            continue;
        else if(StartsWith(cmd, L"hdr"))
        {
            if(cmd.GetLength() > 3) params.Add(cmd.Mid(3));
            cmd = cmd.Left(3);
        }
#endif
#ifdef _VSMOD // 3D camera
        else if(StartsWith(cmd, L"3dsbas"))
            params.Add(cmd.Mid(6)), cmd = cmd.Left(6);
        else if(StartsWith(cmd, L"camera") || StartsWith(cmd, L"cpos") || StartsWith(cmd, L"ctarget") || StartsWith(cmd, L"lens")
                || StartsWith(cmd, L"dof") || StartsWith(cmd, L"3d"))
            ;
        else if(StartsWith(cmd, L"light") || StartsWith(cmd, L"lpos") || StartsWith(cmd, L"ltarget") || StartsWith(cmd, L"ltype")
                || StartsWith(cmd, L"lfall") || StartsWith(cmd, L"lcone") || StartsWith(cmd, L"lshadow") || StartsWith(cmd, L"mat")
                || StartsWith(cmd, L"occl"))
            ;
        else if(StartsWith(cmd, L"cast"))
            params.Add(cmd.Mid(4)), cmd = cmd.Left(4);
        else if(StartsWith(cmd, L"accept"))
            params.Add(cmd.Mid(6)), cmd = cmd.Left(6);
        else if(StartsWith(cmd, L"lint"))
            params.Add(cmd.Mid(4)), cmd = cmd.Left(4);
        else if(StartsWith(cmd, L"lit"))
            params.Add(cmd.Mid(3)), cmd = cmd.Left(3);
        else if(StartsWith(cmd, L"shutter"))
        {
            if(cmd.GetLength() > 7) params.Add(cmd.Mid(7));
            cmd = cmd.Left(7);
        }
        else if(StartsWith(cmd, L"croll"))
            params.Add(cmd.Mid(5)), cmd = cmd.Left(5);
        else if(StartsWith(cmd, L"fov"))
            params.Add(cmd.Mid(3)), cmd = cmd.Left(3);
#endif
#ifdef _VSMOD // patch m004. gradient colors
        else if(StartsWith(cmd, L"1vc") || StartsWith(cmd, L"2vc") || StartsWith(cmd, L"3vc") || StartsWith(cmd, L"4vc"))
            ;//params.Add(cmd.Mid(3)), cmd = cmd.Left(3);
        else if(StartsWith(cmd, L"1va") || StartsWith(cmd, L"2va") || StartsWith(cmd, L"3va") || StartsWith(cmd, L"4va"))
            ;//params.Add(cmd.Mid(3)), cmd = cmd.Left(3);
#endif
        else if(StartsWith(cmd, L"alpha"))
            params.Add(cmd.Mid(5).Trim(L"&H")), cmd = cmd.Left(5);
        else if(StartsWith(cmd, L"an"))
            params.Add(cmd.Mid(2)), cmd = cmd.Left(2);
        else if(StartsWith(cmd, L"a"))
            params.Add(cmd.Mid(1)), cmd = cmd.Left(1);
        else if(StartsWith(cmd, L"blur"))
            params.Add(cmd.Mid(4)), cmd = cmd.Left(4);
        else if(StartsWith(cmd, L"bord"))
            params.Add(cmd.Mid(4)), cmd = cmd.Left(4);
        else if(StartsWith(cmd, L"be"))
            params.Add(cmd.Mid(2)), cmd = cmd.Left(2);
#ifdef _VSMOD
        else if (StartsWith(cmd, L"blend")) // vpatch v003. blending mode
            params.Add(cmd.Mid(5)), cmd = cmd.Left(5);
#endif
        else if(StartsWith(cmd, L"b"))
            params.Add(cmd.Mid(1)), cmd = cmd.Left(1);
        else if(StartsWith(cmd, L"clip"))
            ;
        else if(StartsWith(cmd, L"c"))
            params.Add(cmd.Mid(1).Trim(L"&H")), cmd = cmd.Left(1);
#ifdef _VSMOD // patch m008. distort
        else if(StartsWith(cmd, L"distort"))
            ;
        else if(StartsWith(cmd, L"dither"))
            params.Add(cmd.Mid(6)), cmd = cmd.Left(6);
#endif
        else if(StartsWith(cmd, L"fade"))
            ;
        else if(StartsWith(cmd, L"fe"))
            params.Add(cmd.Mid(2)), cmd = cmd.Left(2);
        else if(StartsWith(cmd, L"fn"))
            params.Add(cmd.Mid(2)), cmd = cmd.Left(2);
        else if(StartsWith(cmd, L"frx") || StartsWith(cmd, L"fry") || StartsWith(cmd, L"frz"))
            params.Add(cmd.Mid(3)), cmd = cmd.Left(3);
#ifdef _VSMOD // patch m007. symbol rotating
        else if(StartsWith(cmd, L"frs"))
            params.Add(cmd.Mid(3)), cmd = cmd.Left(3);
#endif
        else if(StartsWith(cmd, L"fax") || StartsWith(cmd, L"fay"))
            params.Add(cmd.Mid(3)), cmd = cmd.Left(3);
        else if(StartsWith(cmd, L"fr"))
            params.Add(cmd.Mid(2)), cmd = cmd.Left(2);
        else if(StartsWith(cmd, L"fscx") || StartsWith(cmd, L"fscy"))
            params.Add(cmd.Mid(4)), cmd = cmd.Left(4);
        else if(StartsWith(cmd, L"fsc"))
            params.Add(cmd.Mid(3)), cmd = cmd.Left(3);
        else if(StartsWith(cmd, L"fsp"))
            params.Add(cmd.Mid(3)), cmd = cmd.Left(3);
#ifdef _VSMOD// patch m001. Vertical fontspacing
        else if(StartsWith(cmd, L"fsvp"))
            params.Add(cmd.Mid(4)), cmd = cmd.Left(4);
        else if (StartsWith(cmd, L"fshp"))// vpatch v002. Horizontal fontspacing
            params.Add(cmd.Mid(4)), cmd = cmd.Left(4);
#endif
        else if(StartsWith(cmd, L"fs"))
            params.Add(cmd.Mid(2)), cmd = cmd.Left(2);
        else if(StartsWith(cmd, L"iclip"))
            ;
        else if(StartsWith(cmd, L"i"))
            params.Add(cmd.Mid(1)), cmd = cmd.Left(1);
#ifdef _VSMOD // patch m011. jitter
        else if(StartsWith(cmd, L"jitter"))
            ;
#endif
        else if(StartsWith(cmd, L"kt") || StartsWith(cmd, L"kf") || StartsWith(cmd, L"ko"))
            params.Add(cmd.Mid(2)), cmd = cmd.Left(2);
        else if(StartsWith(cmd, L"k") || StartsWith(cmd, L"K"))
            params.Add(cmd.Mid(1)), cmd = cmd.Left(1);
#ifdef _VSMOD // patch m012. add lua animation
        else if(StartsWith(cmd, L"lua"))
            ;
#endif
#ifdef _VSMOD // patch m005. add some move types
        else if(StartsWith(cmd, L"mover"))	// radial move
            ;
        else if(StartsWith(cmd, L"moves3"))	// square spline
            ;
        else if(StartsWith(cmd, L"moves4"))	// cubic spline
            ;
#endif
#ifdef _VSMOD // patch m006. moveable vector clip
        else if(StartsWith(cmd, L"movevc"))
            ;
#endif
        else if(StartsWith(cmd, L"move"))
            ;
        else if(StartsWith(cmd, L"org"))
            ;
        else if(StartsWith(cmd, L"pbo"))
            params.Add(cmd.Mid(3)), cmd = cmd.Left(3);
        else if(StartsWith(cmd, L"pos"))
            ;
        else if(StartsWith(cmd, L"p"))
            params.Add(cmd.Mid(1)), cmd = cmd.Left(1);
        else if(StartsWith(cmd, L"q"))
            params.Add(cmd.Mid(1)), cmd = cmd.Left(1);
#ifdef _VSMOD // patch m003. random text points
        else if(StartsWith(cmd, L"rndx") || StartsWith(cmd, L"rndy") || StartsWith(cmd, L"rndz") || StartsWith(cmd, L"rnds"))
            params.Add(cmd.Mid(4)), cmd = cmd.Left(4);
        else if(StartsWith(cmd, L"rnd"))
            params.Add(cmd.Mid(3)), cmd = cmd.Left(3);
#endif
        else if(StartsWith(cmd, L"r"))
            params.Add(cmd.Mid(1)), cmd = cmd.Left(1);
        else if(StartsWith(cmd, L"shad"))
            params.Add(cmd.Mid(4)), cmd = cmd.Left(4);
        else if(StartsWith(cmd, L"s"))
            params.Add(cmd.Mid(1)), cmd = cmd.Left(1);
        else if(StartsWith(cmd, L"t"))
            ;
        else if(StartsWith(cmd, L"u"))
            params.Add(cmd.Mid(1)), cmd = cmd.Left(1);
        else if(StartsWith(cmd, L"xbord"))
            params.Add(cmd.Mid(5)), cmd = cmd.Left(5);
        else if(StartsWith(cmd, L"xshad"))
            params.Add(cmd.Mid(5)), cmd = cmd.Left(5);
        else if(StartsWith(cmd, L"ybord"))
            params.Add(cmd.Mid(5)), cmd = cmd.Left(5);
        else if(StartsWith(cmd, L"yshad"))
            params.Add(cmd.Mid(5)), cmd = cmd.Left(5);
        else if (StartsWith(cmd, L"xblur"))
            params.Add(cmd.Mid(5)), cmd = cmd.Left(5);
        else if (StartsWith(cmd, L"yblur"))
            params.Add(cmd.Mid(5)), cmd = cmd.Left(5);
#ifdef _VSMOD // patch m002. Z-coord
        else if(StartsWith(cmd, L"vert"))
            params.Add(cmd.Mid(4)), cmd = cmd.Left(4);
        else if(StartsWith(cmd, L"z"))
            params.Add(cmd.Mid(1)), cmd = cmd.Left(1);
        else if(StartsWith(cmd, L"ortho")) // vpatch v001. ortho
            params.Add(cmd.Mid(5)), cmd = cmd.Left(5);
#endif
        else
            ;

        t.cmd = cmd;
        t.tilde = cmd == L"t" && params.GetCount() > 0 && params[params.GetCount() - 1].Find(L"\\~") >= 0;
        if(full && cmd == L"curve")
        {
            // the formula a \t goes by, which exists in this form alone. Its commas parted it
            CStringA f;
            bool plain = true;
            for(size_t k = 0; k < params.GetCount() && plain; k++)
            {
                if(k) f += ',';
                plain = (size_t)(f.GetLength() + params[k].GetLength()) <= vsfm::made::kMostInline;
                for(int q = 0; q < params[k].GetLength() && plain; q++)
                {
                    plain = params[k][q] >= 0x20 && params[k][q] < 0x7f;
                    f += (char)params[k][q];
                }
            }
            if(plain) t.curve = f;
        }
        for(size_t k = 0; k < params.GetCount(); k++) t.params.push_back(params[k]);
        t.ascii = true;
        for(int k = 0; k < t.name.GetLength() && t.ascii; k++) t.ascii = t.name[k] < 0x80;
        if(t.ascii)
        {
            const int n = t.name.GetLength();
            char* d = t.nameA.GetBuffer(n);
            for(int k = 0; k < n; k++) d[k] = (char)t.name[k];
            t.nameA.ReleaseBuffer(n);
        }
        out.push_back(t);
    }
}

const int kTagShards = 16;
#ifdef _M_X64
const size_t kTagShardBytes = ((size_t)64 << 20) / kTagShards;
#else
const size_t kTagShardBytes = ((size_t)16 << 20) / kTagShards;
#endif

struct SSATagShard
{
    SRWLOCK lock;
    std::unordered_map<unsigned __int64, std::vector<std::shared_ptr<const SSATagBlock>>> map;
    size_t bytes;
    SSATagShard() : bytes(0) { InitializeSRWLock(&lock); }
};

// made on first use (after the string manager its strings come from), shared by every script open in the process
SSATagShard* TagShards()
{
    static SSATagShard shards[kTagShards];
    return shards;
}

inline size_t StrBytes(int len) { return 32 + (size_t)(len + 1) * sizeof(wchar_t); }

std::shared_ptr<const SSATagBlock> GetSSATagBlock(const CStringW& str)
{
    const int n = str.GetLength();
    LPCWSTR q = str;
    unsigned __int64 h = 14695981039346656037ull;
    for(int i = 0; i < n; i++) h = (h ^ (unsigned short)q[i]) * 1099511628211ull;
    SSATagShard& s = TagShards()[h >> 60 & (kTagShards - 1)];
    auto same = [&](const SSATagBlock& b) { return b.text.GetLength() == n && !wmemcmp(b.text, q, n); };
    {
        vsfm::HeldShared held(s.lock);
        auto it = s.map.find(h);
        if(it != s.map.end())
            for(size_t k = 0; k < it->second.size(); k++)
                if(same(*it->second[k])) return it->second[k];
    }

    std::shared_ptr<SSATagBlock> b = std::make_shared<SSATagBlock>();
    b->text = str;
    SplitSSATags(str, b->tags);
    size_t bytes = sizeof(SSATagBlock) + 64 + StrBytes(n);
    for(size_t k = 0; k < b->tags.size(); k++)
    {
        const SSATagSplit& t = b->tags[k];
        bytes += sizeof(SSATagSplit) + StrBytes(t.name.GetLength()) + StrBytes(t.cmd.GetLength()) + 32 + t.nameA.GetLength();
        for(size_t m = 0; m < t.params.size(); m++) bytes += sizeof(CStringW) + StrBytes(t.params[m].GetLength());
        bytes += t.curve.GetLength();
    }
    vsfm::Held held(s.lock);
    // full: started afresh
    if(s.bytes + bytes > kTagShardBytes)
    {
        s.map.clear();
        s.bytes = 0;
    }
    std::vector<std::shared_ptr<const SSATagBlock>>& v = s.map[h];
    for(size_t k = 0; k < v.size(); k++)
        if(same(*v[k]))
        {
            // another thread put it in meanwhile
            return v[k];
        }
    v.push_back(b);
    s.bytes += bytes;
    return b;
}
}

// the line's \move, for the sims of its tags
static vsfm::made::Move MoveOf(CSubtitle* s, int delay, double start)
{
    vsfm::made::Move m = { false, 0, 0, 0, 0, 0, 0 };
    m.start = start;
    m.dur = delay;
    m.ux = 8 * s->m_scalex;
    m.uy = 8 * s->m_scaley;
    const Effect* const e = s->m_effects[EF_MOVE];
    if(!e || e->param[0] != 0) return m;
    m.t1 = min(e->t[0], e->t[1]);
    m.t2 = max(e->t[0], e->t[1]);
    if(m.t1 <= 0 && m.t2 <= 0) m.t1 = 0, m.t2 = delay;
    m.moving = true;
    m.x1 = e->param[1];
    m.y1 = e->param[2];
    m.x2 = e->param[3];
    m.y2 = e->param[4];
    if(e->curve)
    {
        m.curve = e->curve;
        m.curveValue.assign(e->curveValue, e->curveValue + e->curve->params.size() * 4);
    }
    return m;
}

// Whether a line whose tags on its letters read the video can be drawn for a frame that is not at hand (m_late). Tags on
// a blend mode, on lit cards and beside \rays go on what is known of the video, a few frames old
static bool LineCanBeLate(CSubtitle* s, bool grouped)
{
    if(s->m_f3d && !SceneLights().empty()) return false;
    for(POSITION lp = s->GetHeadPosition(); lp; )
    {
        CLine* const l = s->GetNext(lp);
        for(POSITION wp = l->GetHeadPosition(); wp; )
        {
            const STSStyle& style = l->GetNext(wp)->m_style;
            if(!style.mod_grad.made) continue;
            const std::vector<vsfm::made::Use>& uses = style.mod_grad.made->uses;
            for(size_t k = 0; k < uses.size(); k++)
                if(uses[k].tag->Reads(vsfm::made::pVideo)
                   && (uses[k].tag->on != vsfm::made::Tag::Fill || style.mod_blendMode != BLEND_NORMAL
                       || style.mod_grad.raysK > 0 || !CanBeLate(*uses[k].tag, grouped)))
                    return false;
        }
    }
    return true;
}

// A line and its layers may hold separate snapshots. Reuse the storage, taking a fresh copy at each read.
struct VideoScratch
{
    std::unique_ptr<unsigned int, decltype(&vsfm::BigFree)> pixels{nullptr, &vsfm::BigFree};
    size_t capacity = 0;
};

// COverlayMade evaluates the whole fill before the mixer writes any pixels. For a
// single such call the original picture is its own snapshot. A second word, a
// shadow, an outline or the four pieces of an inverse clip break that guarantee.
static bool OneFill(CSubtitle* s)
{
    if(s->m_clipInverse || s->GetCount() != 1 || s->GetHead()->GetCount() != 1) return false;
    const STSStyle& st = s->GetHead()->GetHead()->m_style;
    return st.borderStyle == 0 && !st.outlineWidthX && !st.outlineWidthY
        && !st.shadowDepthX && !st.shadowDepthY;
}

// Borrow only until the last read. A late colour may still need its original
// pixel in the mixer. The SIMD sampler uses signed 32-bit offsets in pixels.
static void ReadFrame(const SubPicDesc& spd, VideoScratch& to, vsfm::made::Scene& scene, bool borrow, bool late = false)
{
    DrawGlows();
    if(!late) NotePictureRead(true);
    if(!spd.bits || spd.bpp != 32 || spd.w <= 0 || spd.h <= 0) return;
    if(borrow && !late && !(spd.pitch & 3) && !((uintptr_t)spd.bits & 3)
       && spd.pitch / 4 >= spd.w && (long long)(spd.pitch / 4) * spd.h <= INT_MAX)
    {
        scene.video = (const unsigned int*)spd.bits;
        scene.videoPitch = spd.pitch / 4;
        scene.videoW = spd.w;
        scene.videoH = spd.h;
        return;
    }
    if((size_t)spd.w > (size_t)-1 / sizeof(unsigned int) / spd.h) throw std::bad_alloc();
    const size_t bytes = (size_t)spd.w * spd.h * sizeof(unsigned int);
    if(to.capacity < bytes)
    {
        unsigned int* const p = static_cast<unsigned int*>(vsfm::BigAlloc(bytes));
        if(!p) throw std::bad_alloc();
        to.pixels.reset(p);
        to.capacity = bytes;
    }
    unsigned int* const d = to.pixels.get();
    vsfm::ParallelRows(spd.h, spd.w, [&](int r0, int r1)
    {
        for(int r = r0; r < r1; r++) memcpy(d + (size_t)spd.w * r, (const BYTE*)spd.bits + (ptrdiff_t)spd.pitch * r, (size_t)spd.w * 4);
    }, 64, 262144);
    scene.video = d;
    scene.videoPitch = scene.videoW = spd.w;
    scene.videoH = spd.h;
}

// a tag that the script brings itself: its values onto the style. One that is not known or has a mistake is passed over
void CRenderedTextSubtitle::ParseMadeTag(CSubtitle* sub, const CStringA& name, const std::vector<CStringW>& params,
                                         STSStyle& style, bool fAnimate)
{
    using namespace vsfm::made;
    if(!m_made || name.IsEmpty()) return;
    const Tag* const tag = m_made->Find((LPCSTR)name + 1); // after its first tilde
    if(!tag || !tag->Error().empty()) return;
    if(tag->on == Tag::Curve) return; // the \t it stands in has read it; elsewhere it does nothing

    // a layer is the line's, a paint the words'
    const bool layer = tag->on == Tag::Behind || tag->on == Tag::Over;
    std::shared_ptr<const MOD_MADE>& to = layer ? sub->m_layers : style.mod_grad.made;
    std::shared_ptr<MOD_MADE> made = std::make_shared<MOD_MADE>();
    if(to) *made = *to;
    made->from = m_made;
    size_t at = 0;
    while(at < made->uses.size() && made->uses[at].tag != tag) at++;
    Use base;
    Defaults(*tag, base);
    if(at == made->uses.size())
    {
        if(at >= (size_t)kMostUses) return;
        made->uses.push_back(base);
    }
    else if(!fAnimate) made->uses[at] = base;
    Use& u = made->uses[at];
    for(size_t i = 0; i < tag->params.size() && i < params.size(); i++)
    {
        const Param& q = tag->params[i];
        const CStringW& s = params[i];
        if(s.IsEmpty() || (fAnimate && q.fixed)) continue;
        float* const v = u.value + i * 4;
        if(q.colour)
        {
            CStringW c = s;
            const DWORD bgr = wcstoul(c.Trim(L"&Hh"), NULL, 16);
            for(int k = 0; k < 3; k++) v[k] = (float)CalcAnimation((bgr >> (8 * k) & 0xff) / 255.0, v[k], fAnimate);
        }
        else v[0] = v[1] = v[2] = v[3] = (float)CalcAnimation(TagNumber(s), v[0], fAnimate);
        Bound(q, v);
    }
    if(tag->Sims())
    {
        // a sim goes through the line's time, so it needs the values on the way as well
        Change c;
        c.anim = fAnimate;
        c.t1 = m_animStart;
        c.t2 = m_animEnd;
        c.accel = m_animAccel;
        if(fAnimate && m_animCurve)
        {
            c.curve = m_animCurve;
            c.curveValue.assign(m_animCurveValue, m_animCurveValue + m_animCurve->params.size() * 4);
        }
        for(size_t i = 0; i < tag->params.size() && i < params.size(); i++)
        {
            const Param& q = tag->params[i];
            CStringW s = params[i];
            if(s.IsEmpty() || (fAnimate && q.fixed)) continue;
            const DWORD bgr = q.colour ? wcstoul(s.Trim(L"&Hh"), NULL, 16) : 0;
            for(int k = 0; k < (q.colour ? 3 : 4); k++)
                c.to.push_back(std::make_pair((int)i * 4 + k, q.colour ? (bgr >> (8 * k) & 0xff) / 255.0f : (float)TagNumber(params[i])));
        }
        if(!fAnimate) u.changes.clear();
        if(u.changes.size() < 256) u.changes.push_back(c);
    }
    to = made;
    if(layer) return;
    sub->m_fMade = true;
    if(tag->on == Tag::Shape) sub->m_fMadeShape = true;
    for(size_t i = 0; i <= tag->passes.size(); i++)
    {
        const Program* const p = tag->Code(i);
        if(p && p->Uses(pVideo)) sub->m_fMadeVideo = true;
    }
}

// the curve a tag is, with its values: \~vmoe~curve(formula), or a tag of the script's own that is declared on curve.
// One with a mistake is none
static bool CurveOf(const SSATagSplit& t, const std::shared_ptr<vsfm::made::Library>& made,
                    std::shared_ptr<const vsfm::made::Tag>& curve, float* values)
{
    using namespace vsfm::made;
    if(!t.curve.IsEmpty())
    {
        // written in the line: it has no values of its own
        const std::shared_ptr<const Tag> c = Library::Inline(std::string((LPCSTR)t.curve, t.curve.GetLength()));
        if(!c) return false;
        curve = c;
        memset(values, 0, sizeof(float) * kMostParams * 4);
        return true;
    }
    if(!t.made || !made || t.nameA.IsEmpty()) return false;
    const std::shared_ptr<const Tag> tag = made->Share((LPCSTR)t.nameA + 1); // after its first tilde
    if(!tag || !tag->Error().empty() || tag->on != Tag::Curve) return false;
    Use u;
    Defaults(*tag, u);
    for(size_t k = 0; k < tag->params.size() && k < t.params.size(); k++)
    {
        const Param& q = tag->params[k];
        if(t.params[k].IsEmpty()) continue;
        float* const v = u.value + k * 4;
        if(q.colour)
        {
            CStringW col = t.params[k];
            const DWORD bgr = wcstoul(col.Trim(L"&Hh"), NULL, 16);
            for(int j = 0; j < 3; j++) v[j] = (bgr >> (8 * j) & 0xff) / 255.0f;
        }
        else v[0] = v[1] = v[2] = v[3] = (float)TagNumber(t.params[k]);
        Bound(q, v);
    }
    curve = tag;
    memcpy(values, u.value, sizeof(float) * kMostParams * 4);
    return true;
}

// the tags that go from one place or value to another by themselves, which a curve right behind them bends
static bool GoesByItself(const CStringW& cmd)
{
    return cmd == L"move" || cmd == L"mover" || cmd == L"moves3" || cmd == L"moves4" || cmd == L"org" || cmd == L"movevc"
           || cmd == L"fad" || cmd == L"fade";
}

#ifdef _VSMOD
// @n behind the colour of \c or \1c to \4c: the light of colour i, in cd/m2. A colour that names none leaves the light as
// it is, and no value at all puts back the style's. The corners of a gradient that named a light of their own go with it.
void CRenderedTextSubtitle::SetColourLight(STSStyle& style, const STSStyle& org, int i, const CStringW& p, bool fAnimate)
{
    MOD_GRADIENT& m = style.mod_grad;
    if(p.IsEmpty())
    {
        if(fAnimate) return;
        m.hdr[i] = org.mod_grad.hdr[i];
        for(int j = 0; j < 4; j++) m.vhdr[i][j] = org.mod_grad.vhdr[i][j];
        return;
    }
    const int at = LightAt(p);
    if(at < 0)
    {
        // the colour ends a gradient, whose corners take it: they take its light as well
        for(int j = 0; j < 4 && !fAnimate; j++) m.vhdr[i][j] = 0;
        return;
    }
    const double g = TagLight((LPCWSTR)p + at + 1);
    for(int j = 0; j < 4; j++)
        if(m.vhdr[i][j] > 0) m.vhdr[i][j] = fAnimate ? (float)CalcAnimation(g, m.vhdr[i][j], fAnimate) : 0;
    m.hdr[i] = (float)CalcAnimation(g, m.hdr[i], fAnimate);
}
#endif

#if defined(_VSMOD) && !defined(_LUA)
// A transform may change these values after its field was declared. None
// affects glyph geometry. Keep all corner data, including gradient alpha.
static unsigned PaintField(const CStringW& s)
{
    if(s == L"bloom") return 1u<<8;
    if(s == L"rays") return 1u<<9;
    if(s.IsEmpty() || s[0] < '1' || s[0] > '4') return 0;
    if(s.GetLength() == 3 && s[1] == 'v' && (s[2] == 'a' || s[2] == 'c')) return 16u << (s[0]-'1');
    return s.GetLength() == 6 && s.Mid(1) == L"noise" ? 1u << (s[0]-'1') : 0;
}

// Be conservative: one override block, one finished word and no per-frame
// changes except to paint. A later static colour supersedes a
// transform, so only allow those before the first transform.
static bool Repaintable(const SSATagBlock& block)
{
    auto paint = [](const CStringW& s)
    {
        return s == L"c" || s == L"alpha" ||
            (s.GetLength() == 2 && s[0] >= '1' && s[0] <= '4' && (s[1] == 'c' || s[1] == 'a'));
    };
    unsigned fields = 0;
    bool vectorClip = false;
    bool animated = false;
    for(const SSATagSplit& tag : block.tags)
    {
        const CStringW& s = tag.cmd;
        if(!animated && !tag.made && (s == L"clip" || s == L"iclip"))
        {
            if(tag.params.size() != 4) vectorClip = true;
            continue;
        }
        // Built-in paint fields have the same normalized command name
        // in both spellings. The original parameters are replayed below.
        // A tilde on a transform can be just a long name. The inner
        // allowlist below still rules out curves and user-defined effects.
        if(tag.made || (tag.full && !PaintField(s))) return false;
        if(s == L"t")
        {
            if(tag.params.empty() || tag.params.size() > 4) return false;
            const auto inner = GetSSATagBlock(tag.params.back());
            if(inner->tags.empty()) return false;
            for(const SSATagSplit& t : inner->tags)
            {
                if(!vectorClip && !t.made &&
                   (t.cmd == L"clip" || t.cmd == L"iclip") && t.params.size() == 4) continue;
                if(t.made || t.tilde || (t.full && !PaintField(t.cmd))) return false;
                if((fields & PaintField(t.cmd)) && !t.params.empty()) continue;
                if(!paint(t.cmd) || t.params.size() != 1 ||
                   t.params[0].IsEmpty() || t.params[0].Find(L'@') >= 0) return false;
            }
            animated = true;
        }
        else if(!animated && PaintField(s) && !tag.params.empty()) fields |= PaintField(s);
        else if(!animated && paint(s)) continue;
        else if(s != L"pos" && s != L"move" && s != L"p" && s != L"an" && s != L"fs" &&
                s != L"fn" && s != L"b" && s != L"i" && s != L"fsp" && s != L"bord" &&
                s != L"shad" && s != L"blur" && s != L"be" && s != L"fad" && s != L"fade")
            return false;
    }
    return animated || fields != 0;
}
#endif

bool CRenderedTextSubtitle::ParseSSATag(CSubtitle* sub, CStringW str, STSStyle& style, STSStyle& org, bool fAnimate, int nested)
{
    if(!sub) return(false);

    const std::shared_ptr<const SSATagBlock> block = GetSSATagBlock(str);
#ifdef _VSMOD
    Effect* was[EF_NUMBEROFEFFECTS];
    memcpy(was, sub->m_effects, sizeof(was));
#endif

    for(size_t tagi = 0; tagi < block->tags.size(); tagi++)
    {
        const SSATagSplit& tag = block->tags[tagi];
        if(tag.preset)
        {
            using namespace vsfm::made;
            const Tag& spec = tag.preset->tag;
            auto list = std::make_shared<MOD_MADE>();
            if(sub->m_layers) *list = *sub->m_layers;
            size_t k = 0;
            while(k < list->uses.size() && list->uses[k].tag != &spec) k++;
            if(tag.params.empty())
            {
                if(!fAnimate && k < list->uses.size())
                {
                    list->uses.erase(list->uses.begin() + k);
                    if(list->uses.empty()) sub->m_layers.reset();
                    else sub->m_layers = list;
                }
                continue;
            }
            if(k >= kMostUses || ((fAnimate || tag.tail) && k == list->uses.size())) continue;
            Use u;
            if(fAnimate || tag.tail) u = list->uses[k];
            else Defaults(spec, u);
            bool ok = true;
            for(size_t i = 0; ok && i < tag.params.size(); i++)
            {
                if(tag.params[i].IsEmpty()) continue;
                float v[4], light = 0;
                const Param& rule = spec.params[i];
                CStringW text = tag.params[i];
                if(!(ok = (!rule.colour || TakeLight(text, light)) && tag.preset->Read(i, text, v))) break;
                // (a colour that has named no light has had the letters')
                if(light > 0)
                    u.light[i] = (float)CalcAnimation(light, u.light[i] > 0 ? u.light[i] : style.mod_grad.hdr[0], fAnimate);
                float* target = &u.value[i * 4];
                if(fAnimate && rule.fixed)
                {
                    if(v[0] != target[0]) ok = false;
                    continue;
                }
                for(int n = 0; n < 4; n++)
                {
                    const float q = (float)CalcAnimation(v[n], target[n], fAnimate);
                    target[n] = max(rule.lo, min(q, rule.hi));
                }
            }
            if(!ok) continue;
            if(k == list->uses.size()) list->uses.push_back(u);
            else list->uses[k] = u;
            sub->m_layers = list;
            continue;
        }
#ifdef _VSMOD
        // a curve right behind a move or a fade is the way that tag goes. The tag before this one has just made its
        // effect; one that did not count, because the line had one already, made none and takes its curve with it
        if(!fAnimate)
        {
            Effect* fresh = NULL;
            for(int k = 0; k < EF_NUMBEROFEFFECTS; k++)
                if(sub->m_effects[k] != was[k]) fresh = was[k] = sub->m_effects[k];
            if(fresh && tagi > 0 && (tag.made || !tag.curve.IsEmpty()) && GoesByItself(block->tags[tagi - 1].cmd))
            {
                std::shared_ptr<const vsfm::made::Tag> curve;
                float values[vsfm::made::kMostParams * 4];
                if(CurveOf(tag, m_made, curve, values))
                {
                    fresh->curve = curve;
                    memcpy(fresh->curveValue, values, sizeof(values));
                }
            }
        }
#endif
#ifdef _LUA
        // Direct function call!
        bool luaFunction;
        if(tag.ascii)
        {
            // as LuaHasFunction, without making the narrow name again
            lua_getglobal(L, tag.nameA);
            luaFunction = lua_isfunction(L, -1);
            lua_pop(L, 1);
        }
        else
            luaFunction = LuaHasFunction(L, tag.name);
        if(luaFunction)
        {
            const CStringW& cmd = tag.name;
            const SSATagParams params(tag.params, tag.nBracket);
            CStringA Func(cmd);
            // Find function =D
            lua_getglobal(L, Func);

            // Create line table
            lua_newtable(L);
            LuaAddIntegerField(L, "time", m_time);
            LuaAddIntegerField(L, "start", m_start);
            LuaAddIntegerField(L, "end", m_end);
            LuaAddIntegerField(L, "length", m_delay);
            LuaAddIntegerField(L, "id", m_entry);
            if(fAnimate)
                LuaAddNumberField(L, "animate", CalcAnimation(1.0, 0.0, true));

            // Saved user data
            {
                CStringA index;
                index.Format("sub_%d", m_entry);
                lua_getglobal(L, index);
                if(lua_istable(L, -1))
                    lua_setfield(L, -2, "user");
                else
                    lua_pop(L, 1);
            }
            // Push arguments
            for(int arg = 0; arg < params.GetCount(); arg++)
            {
                CStringA Param(params[arg]);
                lua_pushstring(L, Param); 
            }
            if (lua_pcall(L, params.GetCount() + 1, 1, 0) != 0)
            {
                // error
                CString ErrorText = L"Error: ";
                CString LuaErrorText(lua_tostring(L, -1));
                lua_pop(L, 1);
                LuaError(ErrorText + LuaErrorText);
            }
            else
            {
                // Retrieve result
                if (!lua_istable(L, -1))
                    LuaError(L"Line function must return a table");
                else
                {
                    sub->m_fAnimated = true;
                    ParseLuaTable(sub, style);
                }
                lua_pop(L, 1);
            }
            continue;
        }
#endif
        const CStringW& cmd = tag.cmd;
        const SSATagParams params(tag.params, tag.params.size(), tag.full);

        // TODO: call ParseStyleModifier(cmd, params, ..) and move the rest there

        CStringW p = params.GetCount() > 0 ? params[0] : L"";

        if(tag.made)
        {
            ParseMadeTag(sub, tag.nameA, tag.params, style, fAnimate);
            continue;
        }

        if(cmd == L"1c" || cmd == L"2c" || cmd == L"3c" || cmd == L"4c")
        {
            int i = cmd[0] - '1';

            DWORD c = wcstol(p, NULL, 16);
#ifdef _VSMOD
            SetColourLight(style, org, i, p, fAnimate);
#endif
            style.colors[i] = !p.IsEmpty()
                              ? (((int)CalcChannel(c & 0xff, style.colors[i] & 0xff, fAnimate)) & 0xff
                                 | ((int)CalcChannel(c & 0xff00, style.colors[i] & 0xff00, fAnimate, 0xff00)) & 0xff00
                                 | ((int)CalcChannel(c & 0xff0000, style.colors[i] & 0xff0000, fAnimate, 0xff0000)) & 0xff0000)
                              : org.colors[i];
#ifdef _VSMOD // patch m004. gradient colors
            style.mod_grad.colors[i] = style.colors[i];
            if(!fAnimate)
            {
                style.mod_grad.mode[i] = 0;
                for(int j = 0; j < 4; j++)
                {
                    style.mod_grad.color[i][j] = !p.IsEmpty()
                                                 ? revcolor(c & 0xffffff)
                                                 : org.mod_grad.color[i][j];
                }
            }
            else if(style.mod_grad.mode[i] != 0)
            {
                for(int j = 0; j < 4; j++)
                {
                    // the corners hold red and blue the other way round
                    const DWORD rc = revcolor(c & 0xffffff);
                    style.mod_grad.color[i][j] = !p.IsEmpty()
                                                 ? (((int)CalcChannel(rc & 0xff, style.mod_grad.color[i][j] & 0xff, fAnimate)) & 0xff
                                                    | ((int)CalcChannel(rc & 0xff00, style.mod_grad.color[i][j] & 0xff00, fAnimate, 0xff00)) & 0xff00
                                                    | ((int)CalcChannel(rc & 0xff0000, style.mod_grad.color[i][j] & 0xff0000, fAnimate, 0xff0000)) & 0xff0000)
                                                 : org.mod_grad.color[i][j];
                }
            }
#endif
        }
        else if(cmd == L"1a" || cmd == L"2a" || cmd == L"3a" || cmd == L"4a")
        {
            DWORD al = wcstol(p, NULL, 16) & 0xff;
            int i = cmd[0] - '1';

            style.alpha[i] = !p.IsEmpty()
                             ? (BYTE)CalcChannel(al, style.alpha[i], fAnimate)
                             : org.alpha[i];
#ifdef _VSMOD // patch m004. gradient colors
            style.mod_grad.alphas[i] = style.alpha[i];
            if(!fAnimate)
            {
                //style.mod_grad.mode[i] = 0;
                for(int j = 0; j < 4; j++)
                {
                    style.mod_grad.alpha[i][j] = !p.IsEmpty()
                                                 ? al
                                                 : org.mod_grad.alpha[i][j];
                }
            }
            else if(style.mod_grad.mode[i] != 0)
            {
                for(int j = 0; j < 4; j++)
                {
                    style.mod_grad.alpha[i][j] = !p.IsEmpty()
                                                 ? (((int)CalcChannel(al, style.mod_grad.alpha[i][j], fAnimate)))
                                                 : org.alpha[i];
                }
            }
#endif
        }
#ifdef _VSMOD // patch m010. png background
        else if(cmd == L"1img" || cmd == L"2img" || cmd == L"3img" || cmd == L"4img")
        {
            int i = cmd[0] - '1';

            if(params.GetCount() >= 1)// file[,xoffset,yoffset[,angle]]
            {
                if(!fAnimate && params.Given(0))
                {
                    if(LoadModImage(params[0], style.mod_grad.b_images[i]))
                        style.mod_grad.mode[i] = 2;
                }
                MOD_PNGIMAGE& im = style.mod_grad.b_images[i];
                if(params.Enough(3))
                {
                    if(params.Given(1)) im.xoffset = CalcAnimation(wcstol(params[1], NULL, 10), im.xoffset, fAnimate);
                    if(params.Given(2)) im.yoffset = CalcAnimation(wcstol(params[2], NULL, 10), im.yoffset, fAnimate);
                }
                if(params.GetCount() >= 4) // [,angle[,xscale[,yscale]]]: turns and scales the texture, animatable with \t
                {
                    const double na = params.Given(3) ? TagNumber(params[3]) : im.angle;
                    const double nsx = params.Given(4) ? TagNumber(params[4]) : 100.0;
                    const double nsy = params.Given(5) ? TagNumber(params[5]) : nsx;
                    im.setTransform(CalcAnimation(na, im.angle, fAnimate),
                                    CalcAnimation(nsx, im.xscale, fAnimate),
                                    CalcAnimation(nsy, im.yscale, fAnimate));
                }
            }
        }
        else if(cmd == L"hdr")
        {
            // the light of all four colours, in cd/m2; animatable. The
            // corners of a gradient that named a light of their own go with it.
            for(int i = 0; i < 4; i++)
            {
                if(params.Given(0))
                {
                    const double g = TagLight(params[0]);
                    for(int j = 0; j < 4; j++)
                    {
                        float& v = style.mod_grad.vhdr[i][j];
                        if(v > 0) v = fAnimate ? (float)CalcAnimation(g, v, fAnimate) : 0;
                    }
                    style.mod_grad.hdr[i] = (float)CalcAnimation(g, style.mod_grad.hdr[i], fAnimate);
                }
                else if(!fAnimate)
                {
                    style.mod_grad.hdr[i] = org.mod_grad.hdr[i];
                    for(int j = 0; j < 4; j++) style.mod_grad.vhdr[i][j] = org.mod_grad.vhdr[i][j];
                }
            }
        }
        else if(cmd == L"mbsoft")
        {
            // The settings may precede the rings. Discarded at layout time
            // if no ordinary border stack ever follows.
            const size_t n = params.GetCount();
            if(n > MOD_BORDERS::Max || (!n && fAnimate)) continue;
            MOD_BORDERS b = {};
            if(style.mod_grad.borders) b = *style.mod_grad.borders;
            bool valid = true;
            for(size_t i=0; i<MOD_BORDERS::Max; ++i)
            {
                double radius = 0;
                if(i<n)
                {
                    const wchar_t* s = params[i];
                    wchar_t* end;
                    radius = wcstod(s,&end);
                    if(end == s || *end || !(radius>=0 && radius<=64)) { valid = false; break; }
                }
                const double r = CalcAnimation(radius,b.softness[i],fAnimate);
                b.softness[i] = max(0.,min(64.,r));
            }
            if(valid) style.mod_grad.borders = std::make_shared<MOD_BORDERS>(b);
        }
        else if(cmd == L"mbord")
        {
            MOD_BORDERS b = {};
            if(!ReadBorders(params, b)) continue;
            const MOD_BORDERS* old = style.mod_grad.borders.get();
            if(old) std::copy(old->softness,old->softness+MOD_BORDERS::Max,b.softness);
            if(old && !old->count) old = nullptr;
            if(fAnimate && old && old->count != b.count) continue;
            if(!b.count)
            {
                if(!fAnimate) style.mod_grad.borders.reset();
                continue;
            }
            for(int k = 0; fAnimate && k < b.count; k++)
            {
                MOD_BORDERS::Ring& r = b.rings[k];
                const double width = CalcAnimation(r.width, old ? old->rings[k].width : 0, true);
                r.width = max(0.0, min(width, (double)vsfm::kMostBorder));
                if(!old) continue;
                DWORD c = 0;
                for(int sh = 0; sh < 32; sh += 8)
                    c |= ((DWORD)CalcChannel((r.color >> sh) & 255, (old->rings[k].color >> sh) & 255, true) & 255) << sh;
                r.color = c;
                const float had = old->rings[k].light;
                r.light = r.light > 0 ? (float)CalcAnimation(r.light, had > 0 ? had : style.mod_grad.hdr[2], true) : had;
            }
            style.mod_grad.borders = std::make_shared<MOD_BORDERS>(b);
        }
        else if(cmd == L"glass")
        {
            // strength[,highlight[,bevel[,body %[,angle]]]]; animatable. With values the tag makes the text glass
            // itself, as \blend(glass) does; alone it ends that and sets the values back
            if(params.GetCount() >= 1)
            {
                style.mod_blendMode = BLEND_GLASS;
                if(params.Given(0))
                    style.mod_grad.glass = (float)CalcAnimation(TagNumber(params[0]), style.mod_grad.glass, fAnimate);
                if(params.Given(1))
                    style.mod_grad.glassHi = (float)CalcAnimation(TagNumber(params[1]), style.mod_grad.glassHi, fAnimate);
                if(params.Given(2))
                {
                    const float bv = (float)CalcAnimation(TagNumber(params[2]), style.mod_grad.glassBevel, fAnimate);
                    style.mod_grad.glassBevel = bv > 0 ? bv : 0;
                }
                if(params.Given(3))
                    style.mod_grad.glassBody = (float)CalcAnimation(TagNumber(params[3]) / 100, style.mod_grad.glassBody, fAnimate);
                if(params.Given(4))
                    style.mod_grad.glassAngle = (float)CalcAnimation(TagNumber(params[4]), style.mod_grad.glassAngle, fAnimate);
            }
            else if(!fAnimate)
            {
                if(style.mod_blendMode == BLEND_GLASS)
                    style.mod_blendMode = org.mod_blendMode;
                style.mod_grad.glass = org.mod_grad.glass;
                style.mod_grad.glassHi = org.mod_grad.glassHi;
                style.mod_grad.glassBevel = org.mod_grad.glassBevel;
                style.mod_grad.glassBody = org.mod_grad.glassBody;
                style.mod_grad.glassAngle = org.mod_grad.glassAngle;
            }
        }
        else if(cmd == L"bloom")
        {
            // radius[,strength[,levels[,falloff]]]; radius, strength and falloff animate. With values the tag makes
            // the text a glow itself, as \blend(bloom) does; alone it ends that and sets the values back
            MOD_GRADIENT& g = style.mod_grad;
            if(params.GetCount() >= 1)
            {
                style.mod_blendMode = BLEND_BLOOM;
                if(params.Given(0))
                    g.bloomR = (float)CalcAnimation(TagNumber(params[0]), g.bloomR, fAnimate);
                if(params.Given(1))
                    g.bloomK = (float)CalcAnimation(TagNumber(params[1]), g.bloomK, fAnimate);
                if(params.Given(2) && !fAnimate)
                    g.bloomLv = max(1, min(8, (int)TagNumber(params[2])));
                if(params.Given(3))
                    g.bloomFall = (float)CalcAnimation(TagNumber(params[3]), g.bloomFall, fAnimate);
            }
            else if(!fAnimate)
            {
                if(style.mod_blendMode == BLEND_BLOOM)
                    style.mod_blendMode = org.mod_blendMode;
                g.bloomR = org.mod_grad.bloomR;
                g.bloomK = org.mod_grad.bloomK;
                g.bloomLv = org.mod_grad.bloomLv;
                g.bloomFall = org.mod_grad.bloomFall;
            }
        }
        else if(cmd == L"dither")
        {
            // \dither1 (or \dither): colours, soft edges and opacity are rounded by an even pattern; \dither0: to the
            // nearest level, as by default
            if(!fAnimate) style.mod_grad.dither = p.IsEmpty() || wcstol(p, NULL, 10) != 0;
        }
        else if(cmd == L"rays")
        {
            // \rays(length[,strength[,edge[,x,y]]]): light rays from the rim of the glyphs, away from each light behind
            // a lit \3d card in its colour, or from the point x,y (script pixels) in the line's colour, else from the
            // line's middle; they reach length times the rim's distance from their source beyond it; edge: the rim's
            // width in pixels (0: the whole glyph). The values animate, the point once the tag has given it one;
            // \rays alone turns them off.
            MOD_GRADIENT& g = style.mod_grad;
            const size_t n = params.GetCount();
            if(n >= 1)
            {
                if(params.Given(0))
                    g.raysL = (float)max(0.0, CalcAnimation(TagNumber(params[0]), g.raysL, fAnimate));
                if(params.Given(1))
                    g.raysK = (float)max(0.0, CalcAnimation(TagNumber(params[1]), g.raysK, fAnimate));
                else if(!fAnimate && g.raysK <= 0)
                    g.raysK = 1;
                if(params.Given(2))
                    g.raysEdge = (float)max(0.0, CalcAnimation(TagNumber(params[2]), g.raysEdge, fAnimate));
                if(params.Given(3) && params.Given(4) && (!fAnimate || g.raysPt))
                {
                    g.raysX = (float)CalcAnimation(TagNumber(params[3]), g.raysX, fAnimate);
                    g.raysY = (float)CalcAnimation(TagNumber(params[4]), g.raysY, fAnimate);
                    g.raysPt = 1;
                }
            }
            else if(!fAnimate)
            {
                g.raysK = 0;
                g.raysPt = 0;
            }
        }
        else if(cmd == L"mask")
        {
            MOD_GRADIENT& g = style.mod_grad;
            if(params.GetCount() >= 1 && IsGroupName(params[0]))
            {
                // name[,channel[,black[,white[,gamma]]]]: the layer of that group is the matte. Its channel: a (how
                // much it covers), l (how bright it is), r, g, b, or rgb (red, green and blue, each for the line's
                // own). \t animates black, white and gamma; \mask alone turns it off
                if(!fAnimate)
                {
                    CStringW name = params[0];
                    name.Trim();
                    g.maskOn = 2;
                    g.matteName = GroupNameHash(name);
                    g.matteChan = 0;
                    g.maskLo = 0;
                    g.maskHi = 1;
                    g.maskGamma = 1;
                    if(params.Given(1))
                    {
                        CStringW ch = params[1];
                        ch.Trim();
                        ch.MakeLower();
                        g.matteChan = ch == L"l" || ch == L"luma" ? 1 : ch == L"r" || ch == L"red" ? 2
                                      : ch == L"g" || ch == L"green" ? 3 : ch == L"b" || ch == L"blue" ? 4 : ch == L"rgb" ? 5 : 0;
                    }
                }
                if(g.maskOn == 2)
                {
                    if(params.Given(2)) g.maskLo = (float)CalcAnimation(TagNumber(params[2]), g.maskLo, fAnimate);
                    if(params.Given(3)) g.maskHi = (float)CalcAnimation(TagNumber(params[3]), g.maskHi, fAnimate);
                    if(params.Given(4)) g.maskGamma = (float)CalcAnimation(TagNumber(params[4]), g.maskGamma, fAnimate);
                    sub->m_fAnimated = true; // the matte's lines may move while this one stands
                }
            }
            // the form with numbers alone, a noise field of the tag's own:
            // black,white,gamma,scale,speed,octaves,seed,warp,type,angle,stretch,offset,chan,screen (any leading part)
            // \t animates black, white, gamma, scale, warp, angle, stretch and offset
            else if(params.GetCount() >= 1)
            {
                double num[14];
                bool has[14] = {};
                for(size_t k = 0; k < 14; k++)
                {
                    has[k] = params.Given(k);
                    if(has[k]) num[k] = TagNumber(params[k]);
                }
                MOD_NOISE& n = g.mask;
                if(!fAnimate)
                {
                    n = MOD_NOISE();
                    n.scale = 60;
                    n.speed = 0.6f;
                    n.octaves = 4;
                    n.warp = 0.8f;
                    n.screen = 1;
                    g.maskLo = 0.3f;
                    g.maskHi = 0.7f;
                    g.maskGamma = 1;
                    g.maskChan = 0;
                    g.maskOn = 1;
                    if(has[4]) n.speed = (float)num[4];
                    if(has[5]) n.octaves = max(1, min(6, (int)num[5]));
                    if(has[6]) n.seed = (int)num[6];
                    if(has[8]) n.type = max(0, min(2, (int)num[8]));
                    if(has[12]) g.maskChan = num[12] != 0 ? 1 : 0;
                    if(has[13]) n.screen = (int)num[13] == 2 ? 2 : num[13] != 0 ? 1 : 0;
                }
                if(has[0]) g.maskLo = (float)CalcAnimation(num[0], g.maskLo, fAnimate);
                if(has[1]) g.maskHi = (float)CalcAnimation(num[1], g.maskHi, fAnimate);
                if(has[2]) g.maskGamma = (float)CalcAnimation(num[2], g.maskGamma, fAnimate);
                if(has[3]) n.scale = (float)CalcAnimation(num[3], n.scale, fAnimate);
                if(has[7]) n.warp = (float)CalcAnimation(num[7], n.warp, fAnimate);
                if(has[9]) n.setAngle(CalcAnimation(num[9], n.angle, fAnimate));
                if(has[10]) n.stretch = (float)CalcAnimation(num[10], n.stretch, fAnimate);
                if(has[11]) n.offset = (float)CalcAnimation(num[11], n.offset, fAnimate);
                n.z = (float)(m_absTime / 1000.0 * n.speed);
                sub->m_fAnimated = true;
            }
            else if(!fAnimate)
                g.maskOn = 0;
        }
        else if(cmd == L"group")
            ; // read by Render before the line is drawn (FindGroupTag)
        else if(cmd == L"3d")
        {
            // a card in the 3D scene, seen through the camera named (none: the unnamed one); made again for every
            // frame, as the camera can move
            sub->m_f3d = true;
            sub->m_camHash = CamHash(p);
            sub->m_fAnimated = true;
        }
        else if(cmd == L"3dsbas")
        {
            // \3dsbas1: the lengths of a card's dressing are lengths in the scene (CardSizes). On a \camera line it
            // counts for every card the camera draws, and a card's own \3dsbas0 or \3dsbas1 comes first
            if(!fAnimate && !p.IsEmpty())
            {
                sub->m_size3d = wcstol(p, NULL, 10) != 0;
                sub->m_cam.sizes = sub->m_size3d != 0;
            }
        }
        else if(cmd == L"camera")
        {
            sub->m_fCamera = true;
            sub->m_camHash = CamHash(p);
        }
        else if(cmd == L"cpos" || cmd == L"ctarget")
        {
            if(params.Enough(3))
            {
                Cam3DParams& c = sub->m_cam;
                const bool isPos = cmd == L"cpos";
                bool& has = isPos ? c.hasPos : c.hasTgt;
                float* v = isPos ? c.pos : c.tgt;
                if(!has)
                {
                    CamDefaults(c, isPos, m_dstScreenSize);
                    has = true;
                }
                for(int k = 0; k < 3; k++)
                    if(params.Given(k)) v[k] = (float)CalcAnimation(TagNumber(params[k]), v[k], fAnimate);
            }
        }
        else if(cmd == L"croll")
        {
            if(!p.IsEmpty()) sub->m_cam.roll = (float)CalcAnimation(TagNumber(p), sub->m_cam.roll, fAnimate);
        }
        else if(cmd == L"fov")
        {
            if(!p.IsEmpty()) sub->m_cam.fov = (float)CalcAnimation(TagNumber(p), sub->m_cam.fov, fAnimate);
        }
        else if(cmd == L"shutter")
        {
            // \shutter(angle[,phase]): motion blur of the \3d cards this camera sees, as After Effects' shutter: open
            // for angle/360 of a frame from phase/360 of a frame on (phase by default -angle/2, about the frame's
            // time). The camera's moves are read from its lines one frame before and one after.
            Cam3DParams& c = sub->m_cam;
            if(params.Given(0)) c.shutter = (float)max(0.0, min(720.0, CalcAnimation(TagNumber(params[0]), c.shutter, fAnimate)));
            if(params.Given(1))
            {
                c.phase = (float)CalcAnimation(TagNumber(params[1]), c.phase, fAnimate);
                c.hasPhase = true;
            }
        }
        else if(cmd == L"lens")
        {
            // \lens(type[,k1[,k2]]): 0 perspective, 1 fisheye, 2 equisolid fisheye, 3 stereographic, 4 parallel; k1 and
            // k2 bend straight lines, outward below 0 (barrel) and inward above (pincushion)
            Cam3DParams& c = sub->m_cam;
            if(params.Given(0) && !fAnimate) c.lens = max(0, min(4, (int)wcstol(params[0], NULL, 10)));
            if(params.Given(1)) c.k1 = (float)CalcAnimation(TagNumber(params[1]), c.k1, fAnimate);
            if(params.Given(2)) c.k2 = (float)CalcAnimation(TagNumber(params[2]), c.k2, fAnimate);
        }
        else if(cmd == L"dof")
        {
            // \dof(focus,aperture[,blades[,angle[,gain]]]): the distance in focus (0: the target's), the blur in pixels
            // of what is far away, the iris (0 round, else its blades) and its turn, and a gain on what is blurred
            Cam3DParams& c = sub->m_cam;
            if(params.Given(0)) c.focus = (float)CalcAnimation(TagNumber(params[0]), c.focus, fAnimate);
            if(params.Given(1)) c.aperture = (float)CalcAnimation(TagNumber(params[1]), c.aperture, fAnimate);
            if(params.Given(2) && !fAnimate) c.blades = max(0, min(16, (int)wcstol(params[2], NULL, 10)));
            if(params.Given(3)) c.bladeAngle = (float)CalcAnimation(TagNumber(params[3]), c.bladeAngle, fAnimate);
            if(params.Given(4)) c.gain = (float)CalcAnimation(TagNumber(params[4]), c.gain, fAnimate);
        }
        else if(cmd == L"light")
        {
            // a light of the 3D scene, lighting the \3d cards seen through the camera of its name; it draws nothing,
            // and its \1c is its colour
            sub->m_fLight = true;
            sub->m_camHash = CamHash(p);
        }
        else if(cmd == L"ltype")
        {
            // \ltype(type): point (0), spot (1), parallel (2) or ambient (3), by name or number
            if(!p.IsEmpty() && !fAnimate) sub->m_light.type = LightTypeByName(p);
        }
        else if(cmd == L"lpos" || cmd == L"ltarget")
        {
            // \lpos(x,y,z): where the light is; \ltarget(x,y,z): where a spot or parallel light shines
            if(params.Enough(3))
            {
                Light3DParams& c = sub->m_light;
                const bool isPos = cmd == L"lpos";
                bool& has = isPos ? c.hasPos : c.hasTgt;
                float* v = isPos ? c.pos : c.tgt;
                if(!has)
                {
                    LightDefaults(c, isPos, m_dstScreenSize);
                    has = true;
                }
                for(int k = 0; k < 3; k++)
                    if(params.Given(k)) v[k] = (float)CalcAnimation(TagNumber(params[k]), v[k], fAnimate);
            }
        }
        else if(cmd == L"lint")
        {
            // \lint<percent>: the light's intensity; below 0 it takes light away
            if(!p.IsEmpty()) sub->m_light.intensity = (float)CalcAnimation(TagNumber(p), sub->m_light.intensity, fAnimate);
        }
        else if(cmd == L"lfall")
        {
            // \lfall(type[,radius[,distance[,ray radius[,ray distance]]]]): none (0); smooth (1), full up to radius
            // and none beyond radius + distance; inverse square (2), full up to radius and by the square of the
            // distance beyond. The ray radius and distance are the same for the light's \rays (left out: the light's)
            Light3DParams& c = sub->m_light;
            if(params.Given(0) && !fAnimate) c.fall = max(0, min(2, (int)wcstol(params[0], NULL, 10)));
            if(params.Given(1)) c.radius = (float)CalcAnimation(TagNumber(params[1]), c.radius, fAnimate);
            if(params.Given(2)) c.distance = (float)CalcAnimation(TagNumber(params[2]), c.distance, fAnimate);
            if(params.Given(3)) c.rayRadius = (float)CalcAnimation(TagNumber(params[3]), c.rayRadius, fAnimate);
            if(params.Given(4)) c.rayDistance = (float)CalcAnimation(TagNumber(params[4]), c.rayDistance, fAnimate);
        }
        else if(cmd == L"lcone")
        {
            // \lcone(angle[,feather]): a spot light's cone, in degrees across, and how much of it fades to its edge, in
            // percent
            Light3DParams& c = sub->m_light;
            if(params.Given(0)) c.cone = (float)CalcAnimation(TagNumber(params[0]), c.cone, fAnimate);
            if(params.Given(1)) c.feather = (float)CalcAnimation(TagNumber(params[1]), c.feather, fAnimate);
        }
        else if(cmd == L"mat")
        {
            // \mat(ambient,diffuse,specular,shininess,metal[,transmission]): how a \3d card takes light, in percent, as
            // After Effects' material options (100,50,50,5,100,0); any leading part
            Mat3D& m = sub->m_mat;
            float* v[6] = {&m.ambient, &m.diffuse, &m.specular, &m.shininess, &m.metal, &m.transmission};
            for(size_t k = 0, n = min((size_t)6, params.GetCount()); k < n; k++)
                if(params.Given(k)) *v[k] = (float)CalcAnimation(TagNumber(params[k]) / 100, *v[k], fAnimate);
        }
        else if(cmd == L"lshadow")
        {
            // \lshadow(darkness[,diffusion]): the light casts shadows of \cast cards, darkness in percent (0: none), and
            // is this many pixels across, softening them
            Light3DParams& c = sub->m_light;
            if(params.Given(0)) c.shadowDark = (float)CalcAnimation(TagNumber(params[0]), c.shadowDark, fAnimate);
            if(params.Given(1)) c.shadowDiff = (float)CalcAnimation(TagNumber(params[1]), c.shadowDiff, fAnimate);
        }
        else if(cmd == L"occl")
        {
            // \occl(x,y,z[,radius[,strength]]): a light's glare, hidden by what lies between the light and the camera:
            // the line is drawn only as far as the \cast cards nearer the camera than z (along its view) leave the
            // point (x, y) of the frame uncovered, averaged over a disc of that radius; strength (percent, 100: a card
            // hides what it covers) times their opacity. \occl alone: off
            if(params.Enough(3))
            {
                for(size_t q = 0; q < 5; q++)
                    if(params.Given(q)) sub->m_occl[q] = (float)CalcAnimation(TagNumber(params[q]), sub->m_occl[q], fAnimate);
                sub->m_fOccl = true;
            }
            else if(!fAnimate) sub->m_fOccl = false;
        }
        else if(cmd == L"cast")
        {
            // \cast1: the card casts shadows from lights that cast them; \cast2: only its shadows are seen; \cast0: none
            if(!fAnimate) sub->m_mat.cast = p.IsEmpty() ? 1 : max(0, min(2, (int)wcstol(p, NULL, 10)));
        }
        else if(cmd == L"accept")
        {
            // \accept0: the card takes no shadows; \accept1 (or \accept): it does, as by default
            if(!fAnimate) sub->m_mat.catches = p.IsEmpty() || wcstol(p, NULL, 10) != 0;
        }
        else if(cmd == L"lit")
        {
            // \lit0: the card takes no light and is drawn as it is; \lit1 (or \lit): it takes light, as by default
            if(!fAnimate) sub->m_mat.accepts = p.IsEmpty() || wcstol(p, NULL, 10) != 0;
        }
        else if(cmd == L"1noise" || cmd == L"2noise" || cmd == L"3noise" || cmd == L"4noise")
        {
            // numbers: scale,speed,octaves,seed,warp,contrast,screen,type,angle,stretch,offset (any leading part)
            // colours: &HAABBGGRR& stops anywhere in the list, two to eight, evenly spaced
            // \t animates scale, warp, contrast, angle, stretch, offset, and the colours when their count stays the same
            int i = cmd[0] - '1';
            if(params.GetCount() >= 1)
            {
                MOD_NOISE& n = style.mod_grad.noise[i];
                double num[11];
                bool has[11] = {};
                int nn = 0;
                DWORD cols[8];
                int nc = 0;
                for(ptrdiff_t k = 0, j = params.GetCount(); k < j; k++)
                {
                    CStringW q = params[k];
                    q.Trim();
                    if(q.GetLength() >= 2 && q[0] == L'&')
                    {
                        if(nc < 8)
                        {
                            q.Trim(L"&Hh");
                            const DWORD c = wcstoul(q, NULL, 16);
                            // ASS order is AABBGGRR with AA = transparency
                            cols[nc++] = (0xFF - (c >> 24)) << 24 | (c & 0xFF) << 16 | (c & 0xFF00) | (c >> 16 & 0xFF);
                        }
                    }
                    else if(nn < 11)
                    {
                        // one left empty keeps its place among the numbers
                        has[nn] = !q.IsEmpty();
                        num[nn++] = TagNumber(q);
                    }
                }
                if(!fAnimate)
                {
                    n = MOD_NOISE();
                    style.mod_grad.mode[i] = 3;
                    if(has[1]) n.speed = (float)num[1];
                    if(has[2]) n.octaves = max(1, min(6, (int)num[2]));
                    if(has[3]) n.seed = (int)num[3];
                    if(has[6]) n.screen = (int)num[6] == 2 ? 2 : num[6] != 0 ? 1 : 0;
                    if(has[7]) n.type = max(0, min(2, (int)num[7]));
                    if(nc >= 1)
                    {
                        n.nstops = nc;
                        for(int k = 0; k < nc; k++) n.stops[k] = cols[k];
                    }
                }
                else if(nc == n.nstops)
                {
                    for(int k = 0; k < nc; k++)
                    {
                        DWORD c = 0;
                        for(int sh = 0; sh < 32; sh += 8)
                            c |= ((DWORD)CalcChannel((cols[k] >> sh) & 0xFF, (n.stops[k] >> sh) & 0xFF, fAnimate) & 0xFF) << sh;
                        n.stops[k] = c;
                    }
                }
                if(has[0]) n.scale = (float)CalcAnimation(num[0], n.scale, fAnimate);
                if(has[4]) n.warp = (float)CalcAnimation(num[4], n.warp, fAnimate);
                if(has[5]) n.contrast = (float)CalcAnimation(num[5], n.contrast, fAnimate);
                if(has[8]) n.setAngle(CalcAnimation(num[8], n.angle, fAnimate));
                if(has[9]) n.stretch = (float)CalcAnimation(num[9], n.stretch, fAnimate);
                if(has[10]) n.offset = (float)CalcAnimation(num[10], n.offset, fAnimate);
                n.z = (float)(m_absTime / 1000.0 * n.speed);
#ifndef _LUA
                if(!nested && !sub->m_fAnimated && sub->m_words.IsEmpty() && Repaintable(*block))
                    sub->m_repaint.reset(new CSubtitle::Repaint());
#endif
                // Preserve animation timing and collision policy. Only the
                // need to reconstruct the glyphs is decided independently.
                sub->m_fAnimated = true;
            }
        }
#endif
#ifdef _VSMOD // patch m004. gradient colors
        else if(cmd == L"1vc" || cmd == L"2vc" || cmd == L"3vc" || cmd == L"4vc")
        {
            int i = cmd[0] - '1';

            if(params.Enough(4))
            {
                DWORD c;
                for(int j = 0; j < 4; j++)
                {
                    if(!params.Given(j)) continue;
                    c = wcstol(CStringW(params[j]).Trim(L"&H"), NULL, 16);
                    // @n behind a corner's colour: the light of that corner
                    const int at = LightAt(params[j]);
                    if(at >= 0)
                        style.mod_grad.vhdr[i][j] = (float)CalcAnimation(TagLight((LPCWSTR)params[j] + at + 1), style.mod_grad.light(i, j), fAnimate);
                    else if(!fAnimate)
                        style.mod_grad.vhdr[i][j] = 0;
                    style.mod_grad.color[i][j] = ((int)CalcChannel((c & 0xff0000) >> 16, style.mod_grad.color[i][j] & 0xff, fAnimate)) & 0xff
                                                 | ((int)CalcChannel(c & 0xff00, style.mod_grad.color[i][j] & 0xff00, fAnimate, 0xff00)) & 0xff00
                                                 | ((int)CalcChannel((c & 0xff) << 16, style.mod_grad.color[i][j] & 0xff0000, fAnimate, 0xff0000)) & 0xff0000;
                }
                if (style.mod_grad.mode[i] == 0)
                {
                    for (int j = 0; j < 4; j++)
                    {
                        style.mod_grad.alpha[i][j] = style.alpha[i];
                    }
                }
                //if (!fAnimate)
                style.mod_grad.mode[i] = 1;

                if (i == 0 || i == 1)
                    style.mod_grad.mode[0] = style.mod_grad.mode[1] = 1;
            }
        }
        else if(cmd == L"1va" || cmd == L"2va" || cmd == L"3va" || cmd == L"4va")
        {
            int i = cmd[0] - '1';

            if(params.Enough(4))
            {
                int a;
                for(int j = 0; j < 4; j++)
                {
                    if(!params.Given(j)) continue;
                    a = wcstol(CStringW(params[j]).Trim(L"&H"), NULL, 16);
                    style.mod_grad.alpha[i][j] = (int)CalcChannel(a, style.mod_grad.alpha[i][j], fAnimate);
                }
                if(style.mod_grad.mode[i] == 0)
                {
                    for(int j = 0; j < 4; j++)
                    {
                        style.mod_grad.color[i][j] = revcolor(style.colors[i]);
                    }
                }
                //if (!fAnimate)
                style.mod_grad.mode[i] = 1;

                if (i == 0 || i == 1) {
                    style.mod_grad.mode[0] = style.mod_grad.mode[1] = 1;
                    style.mod_grad.bodyIsGradAlpha = true;
                }
            }
        }
#endif
        else if(cmd == L"alpha")
        {
#ifdef _VSMOD
            style.mod_grad.borderAlpha = p.IsEmpty() ? org.mod_grad.borderAlpha
                : (BYTE)CalcChannel(wcstol(p, NULL, 16) & 255, style.mod_grad.borderAlpha, fAnimate);
#endif
            for(ptrdiff_t i = 0; i < 4; i++)
            {
                DWORD al = wcstol(p, NULL, 16) & 0xff;
                style.alpha[i] = !p.IsEmpty()
                                 ? (BYTE)CalcChannel(al, style.alpha[i], fAnimate)
                                 : org.alpha[i];
#ifdef _VSMOD // patch m004. gradient colors
                style.mod_grad.alphas[i] = style.alpha[i];
                if(!fAnimate)
                {
                    //style.mod_grad.mode[i] = 0;
                    for(int j = 0; j < 4; j++)
                    {
                        style.mod_grad.alpha[i][j] = !p.IsEmpty()
                                                     ? al
                                                     : org.mod_grad.alpha[i][j];
                    }
                }
                else if(style.mod_grad.mode[i] != 0)
                {
                    for(int j = 0; j < 4; j++)
                    {
                        style.mod_grad.alpha[i][j] = !p.IsEmpty()
                                                     ? (((int)CalcChannel(al, style.mod_grad.alpha[i][j], fAnimate)))
                                                     : org.alpha[i];
                    }
                }
#endif
            }
#ifdef _VSMOD
            if(sub->m_words.IsEmpty())
                sub->m_layerAlpha = p.IsEmpty() ? 0 :
                    (BYTE)CalcChannel(wcstol(p, NULL, 16) & 255, sub->m_layerAlpha, fAnimate);
#endif
        }
        else if(cmd == L"an")
        {
            int n = wcstol(p, NULL, 10);
            if(sub->m_scrAlignment < 0)
                sub->m_scrAlignment = (n > 0 && n < 10) ? n : org.scrAlignment;
        }
        else if(cmd == L"a")
        {
            int n = wcstol(p, NULL, 10);
            if(sub->m_scrAlignment < 0)
                sub->m_scrAlignment = (n > 0 && n < 12) ? ((((n - 1) & 3) + 1) + ((n & 4) ? 6 : 0) + ((n & 8) ? 3 : 0)) : org.scrAlignment;
        }
        else if(cmd == L"blur")
        {
            double dst = TagNumber(p);
            double nx = CalcAnimation(dst, style.fGaussianBlurX, fAnimate);
            style.fGaussianBlurX = !p.IsEmpty()
                                  ? (nx < 0 ? 0 : nx)
                                      : org.fGaussianBlurX;
            double ny = CalcAnimation(dst, style.fGaussianBlurY, fAnimate);
            style.fGaussianBlurY = !p.IsEmpty()
                                    ? (ny < 0 ? 0 : ny)
                                      : org.fGaussianBlurY;
        }
        else if(cmd == L"bord")
        {
            double dst = TagNumber(p);
            double nx = CalcAnimation(dst, style.outlineWidthX, fAnimate);
            style.outlineWidthX = !p.IsEmpty()
                                  ? (nx < 0 ? 0 : nx)
                                      : org.outlineWidthX;
            double ny = CalcAnimation(dst, style.outlineWidthY, fAnimate);
            style.outlineWidthY = !p.IsEmpty()
                                  ? (ny < 0 ? 0 : ny)
                                      : org.outlineWidthY;
        }
        else if(cmd == L"be")
        {
            int n = (int)(CalcAnimation(wcstol(p, NULL, 10), style.fBlur, fAnimate) + 0.5);
            style.fBlur = !p.IsEmpty()
                          ? n
                          : org.fBlur;
        }
        else if(cmd == L"b")
        {
            int n = wcstol(p, NULL, 10);
            style.fontWeight = !p.IsEmpty()
                               ? (n == 0 ? FW_NORMAL : n == 1 ? FW_BOLD : n >= 100 ? n : org.fontWeight)
                                   : org.fontWeight;
        }
        else if(cmd == L"clipblur")
        {
            if(params.GetCount() != 1 || p.IsEmpty()) continue;
            wchar_t* end;
            const double x = wcstod(p, &end);
            if(*end || !vsfm::IsNumber((float)x) || x < 0) continue;
            sub->m_clipBlur = max(0.0, CalcAnimation(vsfm::Bounded(x), sub->m_clipBlur, fAnimate));
        }
        else if(cmd == L"clip" || cmd == L"iclip")
        {
            bool invert = (cmd == L"iclip");

            if(params.GetCount() == 1 && !sub->m_pClipper)
            {
#if defined (_VSMOD) && defined(_LUA)
                sub->m_pClipper = DNew CClipper(params[0], CSize(m_size.cx >> 3, m_size.cy >> 3), sub->m_scalex, sub->m_scaley, invert, style.LuaClipStyleHandler, L, LuaLog, m_entry);
#else
                sub->m_pClipper = DNew CClipper(params[0], CSize(m_size.cx >> 3, m_size.cy >> 3), sub->m_scalex, sub->m_scaley, invert);
#endif           
            }
            else if(params.GetCount() == 2 && !sub->m_pClipper)
            {
                int scale = max(wcstol(p, NULL, 10), 1);
#if defined (_VSMOD) && defined(_LUA)
                sub->m_pClipper = DNew CClipper(params[1], CSize(m_size.cx >> 3, m_size.cy >> 3), sub->m_scalex / DrawingScale(scale), sub->m_scaley / DrawingScale(scale), invert, style.LuaClipStyleHandler, L, LuaLog, m_entry);
#else
                sub->m_pClipper = DNew CClipper(params[1], CSize(m_size.cx >> 3, m_size.cy >> 3), sub->m_scalex / DrawingScale(scale), sub->m_scaley / DrawingScale(scale), invert);
#endif       
            }
            else if(params.GetCount() == 4)
            {
                CRect r;

                sub->m_clipInverse = invert;
#ifdef _VSMOD
                sub->m_rectClip = true;
#endif

                r.SetRect(
                    wcstol(params[0], NULL, 10),
                    wcstol(params[1], NULL, 10),
                    wcstol(params[2], NULL, 10),
                    wcstol(params[3], NULL, 10));

                CPoint o(0, 0);

                if(sub->m_relativeTo == 1) // TODO: this should also apply to the other two clippings above
                {
                    o.x = m_vidrect.left >> 3;
                    o.y = m_vidrect.top >> 3;
                }

                sub->m_clip.SetRect(
                    (int)CalcAnimation(sub->m_scalex * r.left + o.x, sub->m_clip.left, fAnimate),
                    (int)CalcAnimation(sub->m_scaley * r.top + o.y, sub->m_clip.top, fAnimate),
                    (int)CalcAnimation(sub->m_scalex * r.right + o.x, sub->m_clip.right, fAnimate),
                    (int)CalcAnimation(sub->m_scaley * r.bottom + o.y, sub->m_clip.bottom, fAnimate));
            }
        }
        else if(cmd == L"c")
        {
            DWORD c = wcstol(p, NULL, 16);
#ifdef _VSMOD
            SetColourLight(style, org, 0, p, fAnimate);
#endif
            style.colors[0] = !p.IsEmpty()
                              ? (((int)CalcChannel(c & 0xff, style.colors[0] & 0xff, fAnimate)) & 0xff
                                 | ((int)CalcChannel(c & 0xff00, style.colors[0] & 0xff00, fAnimate, 0xff00)) & 0xff00
                                 | ((int)CalcChannel(c & 0xff0000, style.colors[0] & 0xff0000, fAnimate, 0xff0000)) & 0xff0000)
                              : org.colors[0];
#ifdef _VSMOD // patch m004. gradient colors
            style.mod_grad.colors[0] = style.colors[0];
            if(!fAnimate)
            {
                style.mod_grad.mode[0] = 0;
                for(int j = 0; j < 4; j++)
                {
                    style.mod_grad.color[0][j] = !p.IsEmpty()
                                                 ? revcolor(c & 0xffffff)
                                                 : org.mod_grad.color[0][j];
                }
            }
            else if(style.mod_grad.mode[0] != 0)
            {
                for(int j = 0; j < 4; j++)
                {
                    // the corners hold red and blue the other way round
                    const DWORD rc = revcolor(c & 0xffffff);
                    style.mod_grad.color[0][j] = !p.IsEmpty()
                                                 ? (((int)CalcChannel(rc & 0xff, style.mod_grad.color[0][j] & 0xff, fAnimate)) & 0xff
                                                    | ((int)CalcChannel(rc & 0xff00, style.mod_grad.color[0][j] & 0xff00, fAnimate, 0xff00)) & 0xff00
                                                    | ((int)CalcChannel(rc & 0xff0000, style.mod_grad.color[0][j] & 0xff0000, fAnimate, 0xff0000)) & 0xff0000)
                                                 : org.mod_grad.color[0][j];
                }
            }
#endif
        }
#ifdef _VSMOD // patch m008. distort
        else if(cmd == L"distort")
        {
            if(params.Enough(6))
            {
                for(int j = 0; j < 3; j++)
                {
                    if(params.Given(j*2)) style.mod_distort.pointsx[j] = CalcAnimation(TagNumber(params[j*2]), style.mod_distort.pointsx[j], fAnimate);
                    if(params.Given(j*2+1)) style.mod_distort.pointsy[j] = CalcAnimation(TagNumber(params[j*2+1]), style.mod_distort.pointsy[j], fAnimate);
                }
                style.mod_distort.enabled = true;
            }
        }
#endif
        else if(cmd == L"fade" || cmd == L"fad")
        {
            if(params.GetCount() == 7 && !sub->m_effects[EF_FADE])// {\fade(a1=param[0], a2=param[1], a3=param[2], t1=t[0], t2=t[1], t3=t[2], t4=t[3])
            {
                if(Effect* e = DNew Effect)
                {
                    for(ptrdiff_t i = 0; i < 3; i++)
                        e->param[i] = wcstol(params[i], NULL, 10);
                    for(ptrdiff_t i = 0; i < 4; i++)
                        e->t[i] = wcstol(params[3+i], NULL, 10);

                    sub->m_effects[EF_FADE] = e;
                }
            }
            else if(params.GetCount() == 2 && !sub->m_effects[EF_FADE]) // {\fad(t1=t[1], t2=t[2])
            {
                if(Effect* e = DNew Effect)
                {
                    e->param[0] = e->param[2] = 0xff;
                    e->param[1] = 0x00;
                    for(ptrdiff_t i = 1; i < 3; i++)
                        e->t[i] = wcstol(params[i-1], NULL, 10);
                    e->t[0] = e->t[3] = -1; // will be substituted with "start" and "end"

                    sub->m_effects[EF_FADE] = e;
                }
            }
        }
        else if(cmd == L"fax")
        {
            style.fontShiftX = !p.IsEmpty()
                               ? CalcAnimation(TagNumber(p), style.fontShiftX, fAnimate)
                               : org.fontShiftX;
        }
        else if(cmd == L"fay")
        {
            style.fontShiftY = !p.IsEmpty()
                               ? CalcAnimation(TagNumber(p), style.fontShiftY, fAnimate)
                               : org.fontShiftY;
        }
        else if(cmd == L"fe")
        {
            int n = FontCharSet(wcstol(p, NULL, 10));
            style.charSet = !p.IsEmpty()
                            ? n
                            : org.charSet;
        }
        else if(cmd == L"fn")
        {
            style.fontName = (!p.IsEmpty() && p != '0')
                             ? CString(p).Trim()
                             : org.fontName;
        }
#ifdef _VSMOD // patch m007. symbol rotating
        else if(cmd == L"frs")
        {
            double dst = TagNumber(p) * 10;

            style.mod_fontOrient = !p.IsEmpty()
                                   ? CalcAnimation(dst, style.mod_fontOrient, fAnimate)
                                   : org.mod_fontOrient;
        }
#endif
        else if(cmd == L"frx")
        {
            style.fontAngleX = !p.IsEmpty()
                               ? CalcAnimation(TagNumber(p), style.fontAngleX, fAnimate)
                               : org.fontAngleX;
        }
        else if(cmd == L"fry")
        {
            style.fontAngleY = !p.IsEmpty()
                               ? CalcAnimation(TagNumber(p), style.fontAngleY, fAnimate)
                               : org.fontAngleY;
        }
        else if(cmd == L"frz" || cmd == L"fr")
        {
            style.fontAngleZ = !p.IsEmpty()
                               ? CalcAnimation(TagNumber(p), style.fontAngleZ, fAnimate)
                               : org.fontAngleZ;
        }
        else if(cmd == L"fscx")
        {
            double n = CalcAnimation(TagNumber(p), style.fontScaleX, fAnimate);
            style.fontScaleX = !p.IsEmpty()
                               ? ((n < 0) ? 0 : n)
                                   : org.fontScaleX;
        }
        else if(cmd == L"fscy")
        {
            double n = CalcAnimation(TagNumber(p), style.fontScaleY, fAnimate);
            style.fontScaleY = !p.IsEmpty()
                               ? ((n < 0) ? 0 : n)
                                   : org.fontScaleY;
        }
        else if(cmd == L"fsc")
        {
#ifdef _VSMOD // patch f004. \fsc(%f) is working
            double dst = TagNumber(p);
            double nx = CalcAnimation(dst, style.fontScaleX, fAnimate);
            style.fontScaleX = !p.IsEmpty()
                               ? (nx < 0 ? 0 : nx)
                                   : org.fontScaleX;
            double ny = CalcAnimation(dst, style.fontScaleY, fAnimate);
            style.fontScaleY = !p.IsEmpty()
                               ? (ny < 0 ? 0 : ny)
                                   : org.fontScaleY;
#else
            style.fontScaleX = org.fontScaleX;
            style.fontScaleY = org.fontScaleY;
#endif
        }
        else if(cmd == L"fsp")
        {
            style.fontSpacing = !p.IsEmpty()
                                ? CalcAnimation(TagNumber(p), style.fontSpacing, fAnimate)
                                : org.fontSpacing;
        }
#ifdef _VSMOD // patch m001. Vertical fontspacing
        else if(cmd == L"fsvp")
        {
            double dst = TagNumber(p) * 8;
            double nx = CalcAnimation(dst, style.mod_verticalSpace, fAnimate);
            style.mod_verticalSpace = !p.IsEmpty() ? nx : org.mod_verticalSpace;
        }
        // vpatch v002. Horizontal fontspacing
        else if (cmd == L"fshp")
        {
            double dst = TagNumber(p) * 8;
            double nx = CalcAnimation(dst, style.mod_horizontalSpace, fAnimate);
            style.mod_horizontalSpace = !p.IsEmpty() ? nx : org.mod_horizontalSpace;
        }
#endif
        else if(cmd == L"fs")
        {
            if(!p.IsEmpty())
            {
                if(p[0] == '-' || p[0] == '+')
                {
                    double n = CalcAnimation(style.fontSize + style.fontSize * wcstol(p, NULL, 10) / 10, style.fontSize, fAnimate);
                    style.fontSize = (n > 0) ? n : org.fontSize;
                }
                else
                {
                    double n = CalcAnimation(wcstol(p, NULL, 10), style.fontSize, fAnimate);
                    style.fontSize = (n > 0) ? n : org.fontSize;
                }
            }
            else
            {
                style.fontSize = org.fontSize;
            }
        }
        else if(cmd == L"i")
        {
            int n = wcstol(p, NULL, 10);
            style.fItalic = !p.IsEmpty()
                            ? (n == 0 ? false : n == 1 ? true : org.fItalic)
                                : org.fItalic;
        }
#ifdef _VSMOD // patch m011. jitter
        else if(cmd == L"jitter") // {\jitter(left,right,up,down,period,[seed])}
        {
            if(params.Enough(4))
            {
                CRect& o = style.mod_jitter.offset; // in eighths of a script pixel
                LONG* v[4] = {&o.left, &o.right, &o.top, &o.bottom};
                for(int k = 0; k < 4; k++)
                    if(params.Given(k)) *v[k] = CalcAnimation((int)abs(wcstol(params[k], NULL, 10)) * 8, *v[k], fAnimate);
                style.mod_jitter.enabled = true;

                if(params.Given(4))
                {
                    int period = wcstol(params[4], NULL, 10) * 10000;
                    style.mod_jitter.period = CalcAnimation(period, style.mod_jitter.period, fAnimate);
                }
                if(params.Given(5))
                    style.mod_jitter.seed = wcstol(params[5], NULL, 10);
                sub->m_camJitter = style.mod_jitter; // for a \camera line
            }
        }
#endif
        else if(cmd == L"kt")
        {
            m_kstart = !p.IsEmpty()
                       ? wcstol(p, NULL, 10) * 10
                       : 0;
            m_kend = m_kstart;
        }
        else if(cmd == L"kf" || cmd == L"K")
        {
            m_ktype = 1;
            m_kstart = m_kend;
            m_kend += !p.IsEmpty()
                      ? wcstol(p, NULL, 10) * 10
                      : 1000;
        }
        else if(cmd == L"ko")
        {
            m_ktype = 2;
            m_kstart = m_kend;
            m_kend += !p.IsEmpty()
                      ? wcstol(p, NULL, 10) * 10
                      : 1000;
        }
        else if(cmd == L"k")
        {
            m_ktype = 0;
            m_kstart = m_kend;
            m_kend += !p.IsEmpty()
                      ? wcstol(p, NULL, 10) * 10
                      : 1000;
        }
#ifdef _VSMOD // patch m012. add lua animation
#ifdef _LUA
        else if(cmd == L"lua")
        {
            if(params.GetCount() > 0)
            {
                CStringA Func(params[0]);
                if(LuaHasFunction(L, params[0]))
                {
                    CStringA Func(params[0]);
                    lua_getglobal(L, Func);
                    // Create line table
                    lua_newtable(L);
                    LuaAddIntegerField(L, "time", m_time);
                    LuaAddIntegerField(L, "start", m_start);
                    LuaAddIntegerField(L, "end", m_end);
                    LuaAddIntegerField(L, "length", m_delay);
                    LuaAddIntegerField(L, "id", m_entry);
                    if(fAnimate)
                        LuaAddNumberField(L, "animate", CalcAnimation(1.0, 0.0, true));
                    // Saved user data
                    {
                        CStringA index;
                        index.Format("sub_%d", m_entry);
                        lua_getglobal(L, index);
                        if(lua_istable(L, -1))
                            lua_setfield(L, -2, "user");
                        else
                            lua_pop(L, 1);
                    }
                    // Push arguments
                    for(int arg = 1; arg < params.GetCount(); arg++)
                    {
                        CStringA Param(params[arg]);
                        lua_pushstring(L, Param); 
                    }
                    if (lua_pcall(L, params.GetCount(), 1, 0) != 0)
                    {
                        // error
                        CString ErrorText = L"Error: ";
                        CString LuaErrorText(lua_tostring(L, -1));
                        lua_pop(L, 1);
                        LuaError(ErrorText + LuaErrorText);
                    }
                    else
                    {
                        // Retrieve result
                        if (!lua_istable(L, -1))
                            LuaError(L"Line function must return a table");
                        else
                        {
                            sub->m_fAnimated = true;
                            ParseLuaTable(sub, style);
                        }
                        lua_pop(L, 1);
                    }
                }
            }
        }
#endif
#endif
#ifdef _VSMOD // patch m005. add some move types
        else if(cmd == L"mover") // {\mover(x1,x2,x2,y2,alp1,alp2,r1,r2,t1,t2)}
        {
            int t[2];
            if(params.Movement(8, t, m_delay) && !sub->m_effects[EF_MOVE])
            {
                if(Effect* e = new Effect)
                {
                    e->param[0] = 1; // Radial move
                    e->param[1] = (int)(sub->m_scalex * TagNumber(params[0]) * 8); // x1
                    e->param[2] = (int)(sub->m_scaley * TagNumber(params[1]) * 8); // y1
                    e->param[3] = (int)(sub->m_scalex * TagNumber(params[2]) * 8); // x2
                    e->param[4] = (int)(sub->m_scaley * TagNumber(params[3]) * 8); // y2
                    e->param[5] = (int)(TagNumber(params[4]) * 10000); // alp1
                    e->param[6] = (int)(TagNumber(params[5]) * 10000); // alp2
                    e->param[7] = (int)(sub->m_scalex * TagNumber(params[6]) * 8); // r1
                    e->param[8] = (int)(sub->m_scaley * TagNumber(params[7]) * 8); // r2

                    e->t[0] = t[0];
                    e->t[1] = t[1];
                    sub->m_effects[EF_MOVE] = e;
                }
            }
        }
        else if(cmd == L"moves3") // {\moves3(x1,x2,x2,y2,x3,y3[,t1,t2])}
        {
            int t[2];
            if(params.Movement(6, t, m_delay) && !sub->m_effects[EF_MOVE])
            {
                if(Effect* e = new Effect)
                {
                    e->param[0] = 2; // square spline
                    e->param[1] = (int)(sub->m_scalex * TagNumber(params[0]) * 8); // x1
                    e->param[2] = (int)(sub->m_scaley * TagNumber(params[1]) * 8); // y1
                    e->param[3] = (int)(sub->m_scalex * TagNumber(params[2]) * 8); // x2
                    e->param[4] = (int)(sub->m_scaley * TagNumber(params[3]) * 8); // y2
                    e->param[5] = (int)(sub->m_scalex * TagNumber(params[4]) * 8); // x3
                    e->param[6] = (int)(sub->m_scaley * TagNumber(params[5]) * 8); // y3
                    e->t[0] = t[0];
                    e->t[1] = t[1];
                    sub->m_effects[EF_MOVE] = e;
                }
            }
        }
        else if(cmd == L"moves4") // {\moves4(x1,x2,x2,y2,x3,y3,x4,y4[,t1,t2])}
        {
            int t[2];
            if(params.Movement(8, t, m_delay) && !sub->m_effects[EF_MOVE])
            {
                if(Effect* e = new Effect)
                {
                    e->param[0] = 3; // cubic spline
                    e->param[1] = (int)(sub->m_scalex * TagNumber(params[0]) * 8); // x1
                    e->param[2] = (int)(sub->m_scaley * TagNumber(params[1]) * 8); // y1
                    e->param[3] = (int)(sub->m_scalex * TagNumber(params[2]) * 8); // x2
                    e->param[4] = (int)(sub->m_scaley * TagNumber(params[3]) * 8); // y2
                    e->param[5] = (int)(sub->m_scalex * TagNumber(params[4]) * 8); // x3
                    e->param[6] = (int)(sub->m_scaley * TagNumber(params[5]) * 8); // y3
                    e->param[7] = (int)(sub->m_scalex * TagNumber(params[6]) * 8); // x4
                    e->param[8] = (int)(sub->m_scaley * TagNumber(params[7]) * 8); // y4
                    e->t[0] = t[0];
                    e->t[1] = t[1];
                    sub->m_effects[EF_MOVE] = e;
                }
            }
        }
#endif
#ifdef _VSMOD // patch m006. moveable vector clip
        else if(cmd == L"movevc")
        {
            int t[2];
            const size_t n = params.GetCount() <= 2 ? 2 : 4;
            if(params.Movement(n, t, m_delay) && !sub->m_effects[EF_VECTCLP])
            {
                if(Effect* e = new Effect)
                {
                    e->param[0] = e->param[2] = (int)(sub->m_scalex * TagNumber(params[0]));
                    e->param[1] = e->param[3] = (int)(sub->m_scaley * TagNumber(params[1]));
                    e->t[0] = t[0];
                    e->t[1] = t[1];

                    if(n == 4)
                    {
                        e->param[2] = (int)(sub->m_scalex * TagNumber(params[2]));
                        e->param[3] = (int)(sub->m_scaley * TagNumber(params[3]));
                    }
                    sub->m_effects[EF_VECTCLP] = e;
                }
            }
        }
#endif
        else if(cmd == L"move") // {\move(x1=param[0], y1=param[1], x2=param[2], y2=param[3][, t1=t[0], t2=t[1]])}
        {
            if((params.GetCount() == 4 || params.GetCount() == 6) && !sub->m_effects[EF_MOVE])
            {
                if(Effect* e = DNew Effect)
                {
#ifdef _VSMOD // patch m005. add some move types
                    e->param[0] = 0; // обычный мов
                    e->param[1] = (int)(sub->m_scalex * TagNumber(params[0]) * 8);
                    e->param[2] = (int)(sub->m_scaley * TagNumber(params[1]) * 8);
                    e->param[3] = (int)(sub->m_scalex * TagNumber(params[2]) * 8);
                    e->param[4] = (int)(sub->m_scaley * TagNumber(params[3]) * 8);
#else
                    e->param[0] = (int)(sub->m_scalex * TagNumber(params[0]) * 8);
                    e->param[1] = (int)(sub->m_scaley * TagNumber(params[1]) * 8);
                    e->param[2] = (int)(sub->m_scalex * TagNumber(params[2]) * 8);
                    e->param[3] = (int)(sub->m_scaley * TagNumber(params[3]) * 8);
#endif
                    e->t[0] = e->t[1] = -1;

                    if(params.GetCount() == 6)
                    {
                        for(ptrdiff_t i = 0; i < 2; i++)
                            e->t[i] = wcstol(params[4+i], NULL, 10);
                    }

                    sub->m_effects[EF_MOVE] = e;
                }
            }
        }
        else if(cmd == L"org") // {\org(x=param[0], y=param[1])}
        {
#ifdef _VSMOD // patch f003. moving \org for some karaoke effects. part 1
            int t[2];
            const size_t n = params.GetCount() <= 2 ? 2 : 4;
            if(params.Movement(n, t, m_delay) && !sub->m_effects[EF_ORG])
            {
                if(Effect* e = new Effect)
                {
                    e->param[0] = e->param[2] = (int)(sub->m_scalex * TagNumber(params[0]) * 8);
                    e->param[1] = e->param[3] = (int)(sub->m_scaley * TagNumber(params[1]) * 8);
                    e->t[0] = t[0];
                    e->t[1] = t[1];

                    if(n == 4)
                    {
                        e->param[2] = (int)(sub->m_scalex * TagNumber(params[2]) * 8);
                        e->param[3] = (int)(sub->m_scaley * TagNumber(params[3]) * 8);
                    }
                    sub->m_effects[EF_ORG] = e;
                }
            }
#else
            if(params.GetCount() == 2 && !sub->m_effects[EF_ORG])
            {
                if(Effect* e = DNew Effect)
                {
                    e->param[0] = (int)(sub->m_scalex * TagNumber(params[0]) * 8);
                    e->param[1] = (int)(sub->m_scaley * TagNumber(params[1]) * 8);

                    sub->m_effects[EF_ORG] = e;
                }
            }
#endif
        }
        else if(cmd == L"pbo")
        {
            m_polygonBaselineOffset = wcstol(p, NULL, 10);
        }
        else if(cmd == L"pos")
        {
            if(params.GetCount() == 2 && params.Given(0) && !sub->m_effects[EF_MOVE])
            {
                if(Effect* e = DNew Effect)
                {
#ifdef _VSMOD // patch m005. add some move types
                    e->param[0] = 0; // usual move
                    e->param[1] = e->param[3] = (int)(sub->m_scalex * TagNumber(params[0]) * 8);
                    e->param[2] = e->param[4] = (int)(sub->m_scaley * TagNumber(params[1]) * 8);
#else
                    e->param[0] = e->param[2] = (int)(sub->m_scalex * TagNumber(params[0]) * 8);
                    e->param[1] = e->param[3] = (int)(sub->m_scaley * TagNumber(params[1]) * 8);
#endif
                    e->t[0] = e->t[1] = 0;

                    sub->m_effects[EF_MOVE] = e;
                }
            }
#ifdef _VSMOD // patch m002. Z-coord
            else if(params.GetCount() == 3 && params.Given(0) && params.Given(1) && !sub->m_effects[EF_MOVE])
            {
                if(Effect* e = DNew Effect)
                {
                    e->param[0] = 0; // usual move
                    e->param[1] = e->param[3] = (int)(sub->m_scalex * TagNumber(params[0]) * 8);
                    e->param[2] = e->param[4] = (int)(sub->m_scaley * TagNumber(params[1]) * 8);
                    e->t[0] = e->t[1] = 0;

                    sub->m_effects[EF_MOVE] = e;
                    style.mod_z = TagNumber(params[2]) * 80; // as \z does
                }
            }
#endif
        }
        else if(cmd == L"p")
        {
            int n = wcstol(p, NULL, 10);
            m_nPolygon = (n <= 0 ? 0 : n);
        }
        else if(cmd == L"q")
        {
            int n = wcstol(p, NULL, 10);
            sub->m_wrapStyle = !p.IsEmpty() && (0 <= n && n <= 3)
                               ? n
                               : m_defaultWrapStyle;
        }
#ifdef _VSMOD // patch m003. random text points
        else if(cmd == L"rnds")
        {
            double dst = wcstol(p, NULL, 16);
            double nx = CalcAnimation(dst, style.mod_rand.Seed, fAnimate);
            style.mod_rand.Seed = !p.IsEmpty() ? nx : org.mod_rand.Seed;
        }
        else if(cmd == L"rndx")
        {
            double dst = TagNumber(p) * 64;
            double nx = CalcAnimation(dst, style.mod_rand.X, fAnimate);
            style.mod_rand.X = !p.IsEmpty() ? nx : org.mod_rand.X;
        }
        else if(cmd == L"rndy")
        {
            double dst = TagNumber(p) * 64;
            double nx = CalcAnimation(dst, style.mod_rand.Y, fAnimate);
            style.mod_rand.Y = !p.IsEmpty() ? nx : org.mod_rand.Y;
        }
        else if(cmd == L"rndz")
        {
            double dst = TagNumber(p) * 64;
            double nx = CalcAnimation(dst, style.mod_rand.Z, fAnimate);
            style.mod_rand.Z = !p.IsEmpty() ? nx : org.mod_rand.Z;
        }
        else if(cmd == L"rnd")
        {
            double dst = TagNumber(p) * 64;
            style.mod_rand.X = !p.IsEmpty() ? CalcAnimation(dst, style.mod_rand.X, fAnimate) : org.mod_rand.X;
            style.mod_rand.Y = !p.IsEmpty() ? CalcAnimation(dst, style.mod_rand.Y, fAnimate) : org.mod_rand.Y;
            style.mod_rand.Z = !p.IsEmpty() ? CalcAnimation(dst, style.mod_rand.Z, fAnimate) : org.mod_rand.Z;
        }
#endif
        else if(cmd == L"r")
        {
            STSStyle* val;
            style = (!p.IsEmpty() && m_styles.Lookup(CString(p), val) && val) ? *val : org;
#ifdef _VSMOD
            if(sub->m_words.IsEmpty()) sub->m_layerAlpha = 0;
#endif
        }
        else if(cmd == L"shad")
        {
            double dst = TagNumber(p);
            double nx = CalcAnimation(dst, style.shadowDepthX, fAnimate);
            style.shadowDepthX = !p.IsEmpty()
                                 ? (nx < 0 ? 0 : nx)
                                     : org.shadowDepthX;
            double ny = CalcAnimation(dst, style.shadowDepthY, fAnimate);
            style.shadowDepthY = !p.IsEmpty()
                                 ? (ny < 0 ? 0 : ny)
                                     : org.shadowDepthY;
        }
        else if(cmd == L"s")
        {
            int n = wcstol(p, NULL, 10);
            style.fStrikeOut = !p.IsEmpty()
                               ? (n == 0 ? false : n == 1 ? true : org.fStrikeOut)
                                   : org.fStrikeOut;
        }
        else if(cmd == L"t") // \t([<t1>,<t2>,][<accel>,]<style modifiers>)
        {
            p.Empty();

            m_animStart = m_animEnd = 0;
            m_animAccel = 1;

            if(params.GetCount() == 1)
            {
                p = params[0];
            }
            else if(params.GetCount() == 2)
            {
                m_animAccel = TagNumber(params[0]);
                p = params[1];
            }
            else if(params.GetCount() == 3)
            {
                m_animStart = (int)TagNumber(params[0]);
                m_animEnd = (int)TagNumber(params[1]);
                p = params[2];
            }
            else if(params.GetCount() == 4)
            {
                m_animStart = wcstol(params[0], NULL, 10);
                m_animEnd = wcstol(params[1], NULL, 10);
                m_animAccel = TagNumber(params[2]);
                p = params[3];
            }

#if defined(_VSMOD) && !defined(_LUA)
            if(!nested && !sub->m_fAnimated && sub->m_words.IsEmpty() && Repaintable(*block))
                sub->m_repaint.reset(new CSubtitle::Repaint());
            if(!nested && sub->m_repaint)
            {
                CSubtitle::Repaint& r = *sub->m_repaint;
                if(r.steps.empty())
                {
                    memcpy(r.colors, style.colors, sizeof(style.colors));
                    memcpy(r.alpha, style.alpha, sizeof(style.alpha));
                    r.clip = sub->m_clip;
                    r.invert = sub->m_clipInverse;
                    for(const SSATagSplit& field : block->tags)
                        if(PaintField(field.cmd))
                        {
                            r.paint.reset(new MOD_GRADIENT(style.mod_grad));
                            break;
                        }
                }
                const auto inner = GetSSATagBlock(p);
                for(const SSATagSplit& t : inner->tags)
                    if(t.cmd == L"clip" || t.cmd == L"iclip") r.updateClip = true;
                r.steps.push_back({m_animStart, m_animEnd, m_animAccel, p});
            }
#endif
            if(tag.tilde) ReadCurve(p);
            else m_animCurve.reset();
            if(nested < vsfm::kMostNested) ParseSSATag(sub, p, style, org, true, nested + 1);
            m_animCurve.reset();

            sub->m_fAnimated = true;
        }
        else if(cmd == L"u")
        {
            int n = wcstol(p, NULL, 10);
            style.fUnderline = !p.IsEmpty()
                               ? (n == 0 ? false : n == 1 ? true : org.fUnderline)
                                   : org.fUnderline;
        }
        else if(cmd == L"xbord")
        {
            double dst = TagNumber(p);
            double nx = CalcAnimation(dst, style.outlineWidthX, fAnimate);
            style.outlineWidthX = !p.IsEmpty()
                                  ? (nx < 0 ? 0 : nx)
                                      : org.outlineWidthX;
        }
        else if(cmd == L"xshad")
        {
            double dst = TagNumber(p);
            double nx = CalcAnimation(dst, style.shadowDepthX, fAnimate);
            style.shadowDepthX = !p.IsEmpty()
                                 ? nx
                                 : org.shadowDepthX;
        }
        else if(cmd == L"ybord")
        {
            double dst = TagNumber(p);
            double ny = CalcAnimation(dst, style.outlineWidthY, fAnimate);
            style.outlineWidthY = !p.IsEmpty()
                                  ? (ny < 0 ? 0 : ny)
                                      : org.outlineWidthY;
        }
        else if(cmd == L"yshad")
        {
            double dst = TagNumber(p);
            double ny = CalcAnimation(dst, style.shadowDepthY, fAnimate);
            style.shadowDepthY = !p.IsEmpty()
                                 ? ny
                                 : org.shadowDepthY;
        }
        else if (cmd == L"xblur")
        {
        double dst = TagNumber(p);
        double nx = CalcAnimation(dst, style.fGaussianBlurX, fAnimate);
        style.fGaussianBlurX = !p.IsEmpty()
            ? (nx < 0 ? 0 : nx)
            : org.fGaussianBlurX;
        }
        else if (cmd == L"yblur")
        {
        double dst = TagNumber(p);
        double nx = CalcAnimation(dst, style.fGaussianBlurY, fAnimate);
        style.fGaussianBlurY = !p.IsEmpty()
            ? (nx < 0 ? 0 : nx)
            : org.fGaussianBlurY;
        }
#ifdef _VSMOD // patch m002. Z-coord
        else if(cmd == L"stagger")
        {
            if(fAnimate) continue;
            if(tag.params.empty()) sub->m_stagger.reset();
            else
            {
                vsfm::StaggerStep step;
                if(step.Parse(tag.params))
                {
                    if(!sub->m_stagger) sub->m_stagger = std::make_shared<vsfm::Stagger>();
                    sub->m_stagger->Set(step);
                }
            }
        }
        else if(cmd == L"vert")
        {
            // \vert1 (or \vert): the font's own vertical letters; \vert2: and Latin letters upright; \vert0: Windows' @
            const int n = p.IsEmpty() ? 1 : wcstol(p, NULL, 10);
            if(!fAnimate && n >= 0 && n <= 2) style.mod_vert = n;
        }
        else if(cmd == L"z")
        {
            double dst = TagNumber(p) * 80;
            double nx = CalcAnimation(dst, style.mod_z, fAnimate);
            style.mod_z = !p.IsEmpty() ? nx : org.mod_z;
        }
        else if (cmd == L"ortho")// vpatch v001. Orthogonal projection
        {
            int n = wcstol(p, NULL, 10);
            style.mod_ortho = !p.IsEmpty()
                ? (n == 0 ? false : n == 1 ? true : org.mod_ortho)
                : org.mod_ortho;
            if(!fAnimate) sub->m_cam.ortho = style.mod_ortho; // for a \camera line
        }
        else if (cmd == L"blend") // vpatch v003. blending mode
        {
            MOD_BLEND mode = BlendByName(p, org.mod_blendMode);
            style.mod_blendMode = !p.IsEmpty()
                ? mode
                : org.mod_blendMode;
        }
#endif
    }

//	return(nUnrecognizedTags < nTags);
    return(true); // there are ppl keeping coments inside {}, lets make them happy now
}

bool CRenderedTextSubtitle::ParseHtmlTag(CSubtitle* sub, CStringW str, STSStyle& style, STSStyle& org)
{
    if(str.Find(L"!--") == 0)
        return(true);

    bool fClosing = str[0] == '/';
    str.Trim(L" /");

    int i = str.Find(' ');
    if(i < 0) i = str.GetLength();

    CStringW tag = str.Left(i).MakeLower();
    str = str.Mid(i).Trim();

    CAtlArray<CStringW> attribs, params;
    while((i = str.Find('=')) > 0)
    {
        attribs.Add(str.Left(i).Trim().MakeLower());
        str = str.Mid(i + 1);
        for(i = 0; _istspace(str[i]); i++);
        str = str.Mid(i);
        if(str[0] == '\"')
        {
            str = str.Mid(1);
            i = str.Find('\"');
        }
        else i = str.Find(' ');
        if(i < 0) i = str.GetLength();
        params.Add(str.Left(i).Trim().MakeLower());
        str = str.Mid(i + 1);
    }

    if(tag == L"text")
        ;
    else if(tag == L"b" || tag == L"strong")
        style.fontWeight = !fClosing ? FW_BOLD : org.fontWeight;
    else if(tag == L"i" || tag == L"em")
        style.fItalic = !fClosing ? true : org.fItalic;
    else if(tag == L"u")
        style.fUnderline = !fClosing ? true : org.fUnderline;
    else if(tag == L"s" || tag == L"strike" || tag == L"del")
        style.fStrikeOut = !fClosing ? true : org.fStrikeOut;
    else if(tag == L"font")
    {
        if(!fClosing)
        {
            for(i = 0; i < attribs.GetCount(); i++)
            {
                if(params[i].IsEmpty()) continue;

                int nColor = -1;

                if(attribs[i] == L"face")
                {
                    style.fontName = params[i];
                }
                else if(attribs[i] == L"size")
                {
                    if(params[i][0] == '+' || params[i][0] == '-') // (the number has its sign)
                        style.fontSize += wcstol(params[i], NULL, 10);
                    else
                        style.fontSize = wcstol(params[i], NULL, 10);
                }
                else if(attribs[i] == L"color")
                {
                    nColor = 0;
                }
                else if(attribs[i] == L"outline-color")
                {
                    nColor = 2;
                }
                else if(attribs[i] == L"outline-level")
                {
                    style.outlineWidthX = style.outlineWidthY = wcstol(params[i], NULL, 10);
                }
                else if(attribs[i] == L"shadow-color")
                {
                    nColor = 3;
                }
                else if(attribs[i] == L"shadow-level")
                {
                    style.shadowDepthX = style.shadowDepthY = wcstol(params[i], NULL, 10);
                }

                if(nColor >= 0 && nColor < 4)
                {
                    CString key = WToT(params[i]).TrimLeft('#');
                    DWORD val;
                    if(g_colors.Lookup(key, val))
                        style.colors[nColor] = val;
                    else if((style.colors[nColor] = _tcstol(key, NULL, 16)) == 0)
                        style.colors[nColor] = 0x00ffffff;  // default is white
                    style.colors[nColor] = ((style.colors[nColor] >> 16) & 0xff) | ((style.colors[nColor] & 0xff) << 16) | (style.colors[nColor] & 0x00ff00);
                }
            }
        }
        else
        {
            style.fontName = org.fontName;
            style.fontSize = org.fontSize;
            memcpy(style.colors, org.colors, sizeof(style.colors));
        }
    }
    else if(tag == L"k" && attribs.GetCount() == 1 && attribs[0] == L"t")
    {
        m_ktype = 1;
        m_kstart = m_kend;
        m_kend += wcstol(params[0], NULL, 10);
    }
    else
        return(false);

    return(true);
}

#ifdef _VSMOD
// a name with a server or a device in front, as \\server\share, //server/share or \\?\ (Windows takes either slash)
static bool IsNetworkName(const CString& name)
{
    auto slash = [](TCHAR c) { return c == '\\' || c == '/'; };
    return name.GetLength() >= 2 && slash(name[0]) && (slash(name[1]) || name[1] == '?');
}

// finds an image already loaded (embedded [Graphics] or file) or loads it: absolute path or default directory, then next to the script
// (wherever the script is); a network path in the script is not opened
bool CRenderedTextSubtitle::LoadModImage(const CString& name, MOD_PNGIMAGE& out)
{
    // the folder the script names for its pictures (Update Details, in Aegisub), unless it is on a server: then the
    // script's own folder
    CString fpath = !m_resPath.IsEmpty() && !IsNetworkName(m_resPath) ? m_resPath : m_path.Left(m_path.ReverseFind('\\') + 1);
    for(ptrdiff_t k = 0, j = mod_images.GetCount(); k < j; k++)
    {
        if(mod_images[k].filename == name || mod_images[k].filename == fpath + name)
        {
            out = mod_images[k];
            return true;
        }
    }
    if(IsNetworkName(name)) return false;
    MOD_PNGIMAGE t_temp;
    if(t_temp.initImage(fpath + name, PictureRoom()) || t_temp.initImage(name, PictureRoom())) // beside the script, then as it is named
    {
        out = t_temp;
        mod_images.Add(t_temp);
        return true;
    }
    return false;
}
#endif

double CRenderedTextSubtitle::CalcAnimation(double dst, double src, bool fAnimate)
{
    int s = m_animStart ? m_animStart : 0;
    int e = m_animEnd ? m_animEnd : m_delay;

    if(fabs(dst - src) >= 0.0001 && fAnimate)
    {
        if(m_animCurve) dst = vsfm::Bounded((1 - m_animEased) * src + m_animEased * dst);
        else if(m_time < s) dst = src;
        else if(s <= m_time && m_time < e)
        {
            double t = pow(1.0 * (m_time - s) / (e - s), m_animAccel);
            dst = vsfm::Bounded((1 - t) * src + t * dst); // (t itself has no end where the acceleration is below 0)
        }
//		else dst = dst;
    }

    return(dst);
}

double CRenderedTextSubtitle::CalcChannel(double dst, double src, bool fAnimate, double top)
{
    const double v = CalcAnimation(dst, src, fAnimate);
    if(!fAnimate || !m_animCurve) return v; // as ever
    return v < 0 ? 0 : v > top ? top : v;
}

// where a curve has brought a place, in whole eighths of a pixel as the even way has them: cut off, but for the
// little by which a curve, whose p is a single-precision number, falls short of a whole one
static int Whole(double v) { return vsfm::ToInt(v + (v < 0 ? -0.004 : 0.004)); }

// a move or a fade with a curve behind it: how far the curve has brought it at the line's time, between t1 and t2
// (part: of a fade, 1 and 2; a move is still at its first place at t1, a fade's part is over when it has no length)
bool CRenderedTextSubtitle::Bent(const Effect* e, int t1, int t2, int part, double& out)
{
    if(!e->curve) return false;
    const double p = (part ? m_time < t1 : m_time <= t1) ? 0 : m_time < t2 ? 1.0 * (m_time - t1) / (t2 - t1) : 1;
    out = vsfm::Bounded(e->curve->Eased(e->curveValue, p, t2 - t1, m_time, m_absTime, m_delay, part)); // (not a number: 0)
    return true;
}

// a card's depth as \z counts it: that of its first word, without what a curve behind its move has added for this frame
static double CardDepth(const CSubtitle* s)
{
    if(s->IsEmpty() || s->GetHead()->IsEmpty()) return 0;
    return s->GetHead()->GetHead()->m_style.mod_z / 80 - s->m_deepened;
}

// a tag that goes from one place to another, with a curve behind it: where the curve has brought the place at the
// line's time. way(f, to): the tag's own way, where it has the place when f of it is done, not yet cut to whole
// numbers; unit: of that place, how many in a pixel of the frame. A curve that sets out goes along that way, as far as it says. One that sets a place lays
// the way itself: x and y, and where deep (a card's own move) z, by which the card then goes deeper (m_deeper)
bool CRenderedTextSubtitle::Curved(CSubtitle* s, const Effect* e, int t1, int t2, int unit, bool deep,
                                   const std::function<void(double, double*)>& way, CPoint& p)
{
    if(!e->curve) return false;
    const double f = m_time <= t1 ? 0 : m_time < t2 ? 1.0 * (m_time - t1) / (t2 - t1) : 1;
    double at[2], a[2], b[2];
    if(!e->curve->Places())
    {
        way(vsfm::Bounded(e->curve->Eased(e->curveValue, f, t2 - t1, m_time, m_absTime, m_delay)), at); // (not a number: 0)
        p.x = Whole(at[0]);
        p.y = Whole(at[1]);
        return true;
    }
    deep = deep && s->m_f3d;
    const double ux = unit * s->m_scalex, uy = unit * s->m_scaley, depth = deep ? CardDepth(s) : 0;
    way(f, at);
    way(0, a);
    way(1, b);
    double place[3] = { at[0] / ux, at[1] / uy, depth };
    const double ends[4] = { a[0] / ux, a[1] / uy, b[0] / ux, b[1] / uy };
    e->curve->Placed(e->curveValue, f, t2 - t1, m_time, m_absTime, m_delay, place, ends);
    p.x = Whole(place[0] * ux);
    p.y = Whole(place[1] * uy);
    if(deep) s->m_deeper = place[2] - depth;
    return true;
}

// a line's move with a curve behind it: where the line is at the frame's time, eighths of a frame's pixel. False: the
// move has no curve and goes its even way, as RenderFrame works it out
bool CRenderedTextSubtitle::CurvedMove(CSubtitle* s, CPoint& p)
{
    const Effect* const e = s->m_effects[EF_MOVE];
    if(!e || !e->curve) return false;
    int t1 = min(e->t[0], e->t[1]), t2 = max(e->t[0], e->t[1]);
    if(t1 <= 0 && t2 <= 0) t1 = 0, t2 = m_delay;
    const CPoint p1(e->param[1], e->param[2]), p2(e->param[3], e->param[4]), p3(e->param[5], e->param[6]), p4(e->param[7], e->param[8]);
    std::function<void(double, double*)> way;
    if(e->param[0] == 1) // \mover: the middle goes straight, and the line round it
    {
        const double alp1 = e->param[5] * PI / 1800000, alp2 = e->param[6] * PI / 1800000;
        way = [=](double f, double* to)
        {
            const double alp = (1 - f) * alp1 + f * alp2, rad = (1 - f) * p4.x + f * p4.y;
            // (the two are cut to whole eighths each, as the even way cuts them)
            to[0] = Whole((1 - f) * p1.x + f * p2.x) + Whole(cos(alp) * rad);
            to[1] = Whole((1 - f) * p1.y + f * p2.y) - Whole(sin(alp) * rad);
        };
    }
    else if(e->param[0] == 2) // \moves3
        way = [=](double t, double* to)
        {
            to[0] = (1 - t) * (1 - t) * p1.x + 2 * t * (1 - t) * p2.x + t * t * p3.x;
            to[1] = (1 - t) * (1 - t) * p1.y + 2 * t * (1 - t) * p2.y + t * t * p3.y;
        };
    else if(e->param[0] == 3) // \moves4
        way = [=](double t, double* to)
        {
            const double u = 1 - t;
            to[0] = u * u * u * p1.x + 3 * t * u * u * p2.x + 3 * t * t * u * p3.x + t * t * t * p4.x;
            to[1] = u * u * u * p1.y + 3 * t * u * u * p2.y + 3 * t * t * u * p3.y + t * t * t * p4.y;
        };
    else
        way = [=](double f, double* to) { to[0] = (1 - f) * p1.x + f * p2.x, to[1] = (1 - f) * p1.y + f * p2.y; };
    return Curved(s, e, t1, t2, 8, true, way, p);
}

void CRenderedTextSubtitle::ReadCurve(const CStringW& tags)
{
    using namespace vsfm::made;
    m_animCurve.reset();
    const std::shared_ptr<const SSATagBlock> block = GetSSATagBlock(tags);
    for(size_t i = 0; i < block->tags.size(); i++) // the last one counts
        CurveOf(block->tags[i], m_made, m_animCurve, m_animCurveValue);
    if(!m_animCurve) return;
    // as CalcAnimation has the \t's time; p stays 0 before it and 1 after it
    const int s = m_animStart ? m_animStart : 0;
    const int e = m_animEnd ? m_animEnd : m_delay;
    const double p = m_time < s ? 0 : m_time < e ? 1.0 * (m_time - s) / (e - s) : 1;
    m_animEased = m_animCurve->Eased(m_animCurveValue, p, e - s, m_time, m_absTime, m_delay);
}

#ifdef _VSMOD
// takes a field from the engine
class FieldRows : public vsfm::made::Rows
{
public:
    float* to;
    int x0, y0, pitch;
    void Run(int x, int y, int n, const float* const c[4])
    {
        float* const d = to + (ptrdiff_t)pitch * (y - y0) + (x - x0);
        for(int k = 0; k < n; k++) d[k] = c[0][k];
    }
};

void CRenderedTextSubtitle::ShapeMade(CSubtitle* s, SubPicDesc& spd, CPoint p2, CPoint org, CPoint org2)
{
    using namespace vsfm::made;
    const int kBeyond = 64; // how far beyond the frame an outline goes, so that its border there is not seen
    vsfm::made::Scene scene = { s->m_scalex, s->m_scaley, m_dstScreenSize.cx, m_dstScreenSize.cy, spd.w, spd.h, (float)m_time, (float)m_absTime,
                    (float)m_delay, NULL, 0, 0, 0, MoveOf(s, m_delay, (double)m_absTime - m_time) };
    int nowX, nowY, atX, atY;
    scene.move.At(m_time, nowX, nowY);
    scene.move.At(0, atX, atY);
    auto paint = [&](CWord* w, CPoint at)
    {
#ifdef _LUA
        w->Paint(at, org2, 1);
#else
        w->Paint(at, org2);
#endif
    };
    std::vector<BYTE> copy;
    std::vector<float> field;
    std::vector<std::pair<int, int> > points;
    std::vector<char> begins;
    CPoint p = p2;
    for(POSITION lp = s->GetHeadPosition(); lp; )
    {
        CLine* l = s->GetNext(lp);
        p.x = (s->m_scrAlignment % 3) == 1 ? org.x
              : (s->m_scrAlignment % 3) == 0 ? org.x - l->m_width
              :							   org.x - (l->m_width / 2);
        int x = p.x;
        for(POSITION wp = l->GetHeadPosition(); wp; )
        {
            CWord* w = l->GetNext(wp);
            if(w->m_fLineBreak) break;
            const CPoint at((int)(x - w->m_style.mod_horizontalSpace),
                            (int)(p.y - w->m_style.mod_verticalSpace + l->m_ascent - w->m_ascent));
            x += w->m_width;
            const std::shared_ptr<const MOD_MADE> made = w->m_style.mod_grad.made;
            if(w->m_fWhiteSpaceChar || w->m_style.borderStyle == 1 || !made) continue;
            bool begun = false;
            for(size_t k = 0; k < made->uses.size(); k++)
            {
                const Use& u = made->uses[k];
                if(u.tag->on != Tag::Shape) continue;
                if(!begun)
                {
                    // the word's own outline again, not the last frame's
                    w->m_fShaped = false;
                    w->Repath();
                }
                begun = true;

                Word word;
                memset(&word, 0, sizeof(word));
                Piece still;
                const bool shaped = w->m_fShaped; // by the tag before this one
                if(u.tag->Sims() && (scene.move.moving || shaped))
                {
                    // the same glyphs in every frame for the sims, as in DrawLayers
                    const CPoint whole = scene.move.moving ? CPoint(at.x & ~7, at.y & ~7) : at;
                    if(shaped)
                    {
                        w->m_fShaped = false;
                        w->Repath();
                    }
                    paint(w, whole);
                    int bw = 0, bh = 0, bx = 0, by = 0;
                    const BYTE* const b = w->CardCoverage(whole.x, whole.y, bw, bh, bx, by);
                    if(b) copy.assign(b, b + (size_t)2 * bw * bh);
                    if(shaped)
                    {
                        w->m_fShaped = true;
                        w->Repath();
                    }
                    if(!b) continue;
                    const Piece pc = { &copy[0], (ptrdiff_t)2 * bw, bw, bh, bx * 8 + at.x - whole.x - nowX + atX, by * 8 + at.y - whole.y - nowY + atY };
                    still = pc;
                    word.pieces = &still;
                    word.npieces = 1;
                }
                paint(w, at);
                word.cover = w->CardCoverage(at.x, at.y, word.w, word.h, word.x, word.y);
                if(!word.cover || word.w <= 0 || word.h <= 0) continue;
                word.pitch = (ptrdiff_t)2 * word.w;
                double q[4];
                w->OutlineBox(at.x, at.y, q);
                word.left = q[0];
                word.top = q[1];
                word.across = q[2] - q[0];
                word.down = q[3] - q[1];
                word.letters = w->FrameFace(at.x, at.y, word.face, word.faceSize);

                int box[4];
                LayerArea(u, scene, word, box);
                const int x0 = max(box[0], -kBeyond), y0 = max(box[1], -kBeyond), x1 = min(box[2], spd.w + kBeyond), y1 = min(box[3], spd.h + kBeyond);
                if(x1 <= x0 || y1 <= y0) continue;
                const int W = x1 - x0 + 2, H = y1 - y0 + 2; // with a pixel of nothing all round
                field.assign((size_t)W * H, 0.0f);
                FieldRows to;
                to.to = &field[0];
                to.x0 = x0 - 1;
                to.y0 = y0 - 1;
                to.pitch = W;
                if(!PaintLayer(u, scene, word, x0, y0, x1 - x0, y1 - y0, to)) continue;

                // the glyphs as they are: they keep their own outline, which is finer
                bool same = true;
                for(int r = 0; r < H && same; r++)
                    for(int c = 0; c < W && same; c++)
                    {
                        const int gx = x0 - 1 + c - word.x, gy = y0 - 1 + r - word.y;
                        const float g = gx >= 0 && gy >= 0 && gx < word.w && gy < word.h ? word.cover[word.pitch * gy + gx * 2] * (1.0f / kCovered) : 0.0f;
                        const float d = field[(size_t)W * r + c] - g;
                        same = d < 0.01f && d > -0.01f;
                    }
                if(same) continue;
                Trace(&field[0], x0 - 1, y0 - 1, W, H, points, begins);
                w->m_shapedPts.resize(points.size());
                w->m_shapedTypes.resize(points.size());
                for(size_t i = 0; i < points.size(); i++)
                {
                    w->m_shapedPts[i].x = points[i].first;
                    w->m_shapedPts[i].y = points[i].second;
                    w->m_shapedTypes[i] = begins[i] ? PT_MOVETO : PT_LINETO;
                }
                w->m_fShaped = true;
                w->Repath();
            }
        }
        p.y += l->m_ascent + l->m_descent;
    }
}

CRect CRenderedTextSubtitle::DrawLayers(CSubtitle* s, bool over, SubPicDesc& spd, const SubPicDesc& frame, CPoint p2, CPoint org,
                                        CPoint org2, int alpha, const CRect* clips, int nclips, BYTE* pAlphaMask, const MOD_MOVEVC& mod_vc)
{
    using namespace vsfm::made;
    const Tag::On on = over ? Tag::Over : Tag::Behind;
    bool boxes = false, pixels = false;
    for(const Use& u : s->m_layers->uses)
    {
        if(u.tag->on != on) continue;
        if(u.tag->native && u.tag->native->BoxesOnly()) boxes = true;
        else pixels = true;
    }
    if((!boxes && !pixels) || spd.bpp != 32) return CRect(0, 0, 0, 0);
    std::vector<Word::LineBox> lines;
    Word::Plane plane = {};
    bool turned = false;

    // the glyphs, where PaintBody puts them: one picture of the whole line
    struct Part { const BYTE* b; int x, y, w, h; };
    struct Place { CWord* w; CPoint at; };
    std::vector<Part> pieces;
    std::vector<Place> places;
    std::vector<Piece> still;
    std::vector<std::vector<BYTE> > copies;
    const STSStyle* first = NULL;
    double box[4] = { 0, 0, 0, 0 };
    CRect all(0, 0, 0, 0);
    CPoint p = p2;
    for(POSITION lp = s->GetHeadPosition(); lp; )
    {
        const size_t before = pieces.size();
        CLine* l = s->GetNext(lp);
        p.x = (s->m_scrAlignment % 3) == 1 ? org.x
              : (s->m_scrAlignment % 3) == 0 ? org.x - l->m_width
              :							   org.x - (l->m_width / 2);
        int x = p.x;
        for(POSITION wp = l->GetHeadPosition(); wp; )
        {
            CWord* w = l->GetNext(wp);
            if(w->m_fLineBreak) break;
            const CPoint at((int)(x - w->m_style.mod_horizontalSpace),
                            (int)(p.y - w->m_style.mod_verticalSpace + l->m_ascent - w->m_ascent));
            x += w->m_width;
            if(w->m_fWhiteSpaceChar) continue;
#ifdef _LUA
            w->Paint(at, org2, 1);
#else
            w->Paint(at, org2);
#endif
            if(!first) first = &w->m_style;
            Part pc;
            pc.b = w->CardCoverage(at.x, at.y, pc.w, pc.h, pc.x, pc.y);
            if(!pc.b) continue;
            const Place pl = { w, at };
            places.push_back(pl);
            double q[4];
            w->OutlineBox(at.x, at.y, q);
            if(boxes)
            {
                // on a line that is turned, by its first word: where they are in the plane of the letters
                if(pieces.empty()) turned = w->Turned();
                double o[4];
                if(turned) w->FlatBox(at, o);
                else memcpy(o, q, sizeof(o));
                if(before == pieces.size()) lines.push_back(Word::LineBox());
                double* b = lines.back().bounds;
                for(int k=0; k<4; k++)
                {
                    b[k] = before == pieces.size() ? o[k] : k < 2 ? min(b[k],o[k]) : max(b[k],o[k]);
                    plane.box[k] = pieces.empty() ? o[k] : k < 2 ? min(plane.box[k], o[k]) : max(plane.box[k], o[k]);
                }
            }
            for(int k = 0; k < 4; k++)
                box[k] = pieces.empty() ? q[k] : k < 2 ? min(box[k], q[k]) : max(box[k], q[k]);
            const CRect r(pc.x, pc.y, pc.x + pc.w, pc.y + pc.h);
            all = pieces.empty() ? r : all | r;
            pieces.push_back(pc);
        }
        p.y += l->m_ascent + l->m_descent;
    }
    if(pieces.empty()) return CRect(0, 0, 0, 0);
    Word word = { pieces[0].b, (ptrdiff_t)2 * pieces[0].w, all.left, all.top, all.Width(), all.Height(), box[0], box[1],
                  box[2] - box[0], box[3] - box[1] };
    word.lines = lines.data();
    word.nlines = lines.size();
    if(turned)
    {
        plane.seen = places[0].w->PlaneOf(places[0].at, org2, plane.box, plane.to, plane.from);
        word.plane = &plane;
    }
    if(!pixels) word.cover = NULL;
    // the place on the letters: that of the line's first word, and a box around all of them there
    word.letters = pixels && places[0].w->FrameFace(places[0].at.x, places[0].at.y, word.face, word.faceSize);
    if(word.letters && places.size() > 1)
    {
        double lo[2] = { 0, 0 }, hi[2] = { word.faceSize[0], word.faceSize[1] };
        for(size_t i = 1; i < places.size(); i++)
        {
            double m[9], size[2];
            if(!places[i].w->FrameFace(places[i].at.x, places[i].at.y, m, size)) continue;
            for(int k = 0; k < 4; k++)
            {
                // a corner of that word's box, on the frame and from there on the first word's letters
                const double u = k & 1 ? size[0] : 0, v = k & 2 ? size[1] : 0;
                const double a = m[0] - u * m[6], b = m[1] - u * m[7], c = u * m[8] - m[2];
                const double d = m[3] - v * m[6], e = m[4] - v * m[7], f = v * m[8] - m[5], den = a * e - b * d;
                if(den == 0) continue;
                const double x = (c * e - b * f) / den, y = (a * f - c * d) / den;
                const double* const q = word.face;
                const double w = q[6] * x + q[7] * y + q[8];
                if(!(w > 0)) continue;
                const double at[2] = { (q[0] * x + q[1] * y + q[2]) / w, (q[3] * x + q[4] * y + q[5]) / w };
                for(int n = 0; n < 2; n++)
                {
                    lo[n] = min(lo[n], at[n]);
                    hi[n] = max(hi[n], at[n]);
                }
            }
        }
        for(int k = 0; k < 3; k++)
        {
            word.face[k] -= lo[0] * word.face[6 + k];
            word.face[3 + k] -= lo[1] * word.face[6 + k];
        }
        word.faceSize[0] = hi[0] - lo[0];
        word.faceSize[1] = hi[1] - lo[1];
    }
    std::vector<BYTE> cover;
    if(pixels && pieces.size() > 1)
    {
        word.cover = NULL;
        word.pitch = (ptrdiff_t)2 * word.w;
        if((double)(word.w + 2) * (word.h + 2) <= kMostGlyphs)
        {
            cover.resize((size_t)word.pitch * word.h);
            for(size_t k = 0; k < pieces.size(); k++)
                for(int r = 0; r < pieces[k].h; r++)
                {
                    const BYTE* const a = pieces[k].b + (size_t)2 * pieces[k].w * r;
                    BYTE* const d = &cover[(size_t)word.pitch * (pieces[k].y - word.y + r) + (size_t)2 * (pieces[k].x - word.x)];
                    for(int i = 0; i < 2 * pieces[k].w; i++) d[i] = max(d[i], a[i]);
                }
            word.cover = &cover[0];
        }
    }

    vsfm::made::Scene scene = { s->m_scalex, s->m_scaley, m_dstScreenSize.cx, m_dstScreenSize.cy, spd.w, spd.h, (float)m_time, (float)m_absTime,
                    (float)m_delay, NULL, 0, 0, 0, MoveOf(s, m_delay, (double)m_absTime - m_time) };
    const float light = Rasterizer::s_hdrPass > 1 || Rasterizer::s_hdrPass < 0 ? Rasterizer::HdrFactor(first->mod_grad.hdr[0]) : -1.0f;
    // a \mask(name) covers the layers as well: that of the line's first word
    MOD_GRADIENT matte = first->mod_grad;
    Rasterizer::FindMatte(matte);
    CRect drawn(0, 0, 0, 0);
    VideoScratch video;
    for(size_t k = 0; k < s->m_layers->uses.size(); k++)
    {
        const Use& u = s->m_layers->uses[k];
        if(u.tag->on != on) continue;
        if(u.tag->Sims() && still.empty())
        {
            // the glyphs for the sims are the same in every frame. On a line that moves as well: painted at whole
            // pixels, and the eighths they were off by kept beside. And as the font has them: what a tag on shape
            // makes of them differs from frame to frame
            int nowX, nowY, atX, atY;
            scene.move.At(m_time, nowX, nowY);
            scene.move.At(0, atX, atY);
            still.resize(places.size());
            copies.resize(places.size());
            for(size_t i = 0; i < places.size(); i++)
            {
                CWord* const w = places[i].w;
                const CPoint at = scene.move.moving ? CPoint(places[i].at.x & ~7, places[i].at.y & ~7) : places[i].at;
                const bool shaped = w->PathChanged();
                if(shaped) w->Repath();
#ifdef _LUA
                w->Paint(at, org2, 1);
#else
                w->Paint(at, org2);
#endif
                int bw = 0, bh = 0, bx = 0, by = 0;
                const BYTE* const b = w->CardCoverage(at.x, at.y, bw, bh, bx, by);
                if(b) copies[i].assign(b, b + (size_t)2 * bw * bh);
                else bw = bh = 0;
                const Piece pc = { b ? &copies[i][0] : NULL, (ptrdiff_t)2 * bw, bw, bh, bx * 8 + places[i].at.x - at.x - nowX + atX,
                                   by * 8 + places[i].at.y - at.y - nowY + atY };
                still[i] = pc;
                if(shaped)
                {
                    w->m_fShaped = true;
                    w->Repath();
                }
#ifdef _LUA
                if(shaped || at != places[i].at) w->Paint(places[i].at, org2, 1);
#else
                if(shaped || at != places[i].at) w->Paint(places[i].at, org2);
#endif
            }
            word.pieces = &still[0];
            word.npieces = (int)still.size();
            // (painting may have moved the cover)
            if(pieces.size() == 1)
            {
                int q;
                for(size_t i = 0; i < places.size(); i++)
                    if(const BYTE* const b = places[i].w->CardCoverage(places[i].at.x, places[i].at.y, q, q, q, q)) word.cover = b;
            }
        }
        const int layerAlpha = u.tag->native ? 255 - ((255 - alpha) * (255 - s->m_layerAlpha) + 127) / 255 : alpha;
        const bool reads = u.tag->Reads(pVideo);
        scene.video = NULL;
        scene.late = m_late && reads && BlendByName(CStringW(u.tag->blend.c_str()), BLEND_NORMAL) == BLEND_NORMAL
                     && CanBeLate(*u.tag, spd.bits != frame.bits);
        if(reads && !scene.late)
        {
            // In a group the destination is already separate. Otherwise stage a
            // small layer instead of copying the usually much larger source.
            int area[4];
            LayerArea(u, scene, word, area);
            const CRect r = CRect(area[0], area[1], area[2], area[3]) & CRect(0, 0, frame.w, frame.h);
            const bool smallLayer = 4LL * r.Width() * r.Height() <= (long long)frame.w * frame.h;
            ReadFrame(frame, video, scene, spd.bits != frame.bits || smallLayer);
        }
        // the HDR passes: a built-in layer's colours may each name a light, and go against the brightest of them
        Use own;
        const Use* use = &u;
        float lit = light;
        if(u.tag->native && light >= 0)
        {
            float part[kMostParams];
            const std::vector<Param>& params = u.tag->params;
            lit = 0;
            for(size_t i = 0; i < params.size(); i++)
            {
                if(!params[i].colour) continue;
                part[i] = u.light[i] > 0 ? Rasterizer::HdrFactor(u.light[i]) : light;
                lit = max(lit, part[i]);
            }
            own = u;
            for(size_t i = 0; i < params.size() && lit > 0; i++)
                for(int c = 0; c < 3 && params[i].colour; c++) own.value[4 * i + c] *= part[i] / lit;
            use = &own;
        }
        drawn |= DrawMadeLayer(spd, *use, scene, word, clips, nclips, pAlphaMask, mod_vc, BlendByName(CStringW(u.tag->blend.c_str()), BLEND_NORMAL),
                               layerAlpha, lit, matte.maskOn == 2 ? &matte : NULL, places[places.size() / 2].w, places[places.size() / 2].at);
    }
    return drawn;
}

#endif

#ifdef _VSMOD
// The effects' sizes are written in script pixels; s is video pixels per script pixel. Glass moves the video by its
// strength times the slope of the coverage, and a slope per video pixel is 1/s of the same slope per script pixel:
// so the strength takes s twice (once for the slope, once for the distance) and the highlight once. A bevel's slope
// is measured across its own width, which takes s: then the strength takes s once and the highlight none.
static void ScaleEffectSizes(MOD_GRADIENT& g, double s)
{
    g.bloomR = (float)(g.bloomR * s);
    g.raysEdge = (float)(g.raysEdge * s);
    const double sb = g.glassBevel > 0 ? 1 : s;
    g.glass = (float)(g.glass * s * sb);
    g.glassHi = (float)(g.glassHi * sb);
    g.glassBevel = (float)(g.glassBevel * s);
    for(int i = 0; i < 4; i++)
    {
        g.noise[i].scale = (float)(g.noise[i].scale * s);
        g.noise[i].offset = (float)(g.noise[i].offset * s);
    }
    g.mask.scale = (float)(g.mask.scale * s);
    g.mask.offset = (float)(g.mask.offset * s);
}
#endif

CSubtitle* CRenderedTextSubtitle::GetSubtitle(int entry)
{
    CSubtitle* sub;
    if(m_subtitleCache.Lookup(entry, sub))
    {
#if defined(_VSMOD) && !defined(_LUA)
        if(sub->m_repaint && sub->m_frame != m_frames)
        {
            // Re-evaluate from the original channels even on backward seeks.
            // Every recorded target is explicit, so the parser never needs a
            // style fallback. Keep using its channel rounding and time rules.
            STSStyle& st = sub->GetHead()->GetHead()->m_style;
            const CSubtitle::Repaint& base = *sub->m_repaint;
            if(!base.steps.empty())
            {
                memcpy(st.colors, base.colors, sizeof(st.colors));
                memcpy(st.alpha, base.alpha, sizeof(st.alpha));
            }
            if(base.updateClip)
            {
                sub->m_clip = base.clip;
                sub->m_clipInverse = base.invert;
            }
            if(base.paint) st.mod_grad = *base.paint;
            m_animCurve.reset();
            for(const auto& step : base.steps)
            {
                m_animStart = step.start;
                m_animEnd = step.end;
                m_animAccel = step.accel;
                ParseSSATag(sub, step.tags, st, st, true, 1);
            }
            for(int i=0; i<4; ++i)
                if(st.mod_grad.mode[i] == 3)
                {
                    MOD_NOISE& n = st.mod_grad.noise[i];
                    n.z = (float)(m_absTime / 1000.0 * n.speed);
                }
            if(base.paint)
            {
                ScaleEffectSizes(st.mod_grad,sub->m_scaley);
                st.mod_grad.raysX = (float)(st.mod_grad.raysX * sub->m_scalex);
                st.mod_grad.raysY = (float)(st.mod_grad.raysY * sub->m_scaley);
            }
            sub->m_frame = m_frames;
        }
#endif
        if((sub->m_fAnimated || sub->m_fShaken) && sub->m_frame != m_frames)
        {
            m_subtitleCache.RemoveKey(entry);
            delete sub;
            sub = NULL;
        }
        else
        {
#if defined(_VSMOD) && defined(_LUA)
            if(sub->m_fAnimated) m_entry = entry; // as when it was made
#endif
#ifdef _VSMOD
            if(sub->m_stagger) sub->StaggerAt(m_time);
#endif
            return(sub);
        }
    }

    sub = DNew CSubtitle();
    if(!sub) return(NULL);
    std::unique_ptr<CSubtitle> made(sub); // until it is in the cache
    sub->m_frame = m_frames;

#if defined (_VSMOD) && defined(_LUA)
    sub->L = L;
    sub->LuaLog = LuaLog;
#endif

    CStringW str = GetStrW(entry, true);

    STSStyle stss, orgstss;
    if(m_doOverrideStyle && m_pStyleOverride != NULL)
    {
        // this RTS has been signaled to ignore embedded styles, use the built-in one
        stss = *m_pStyleOverride;
    }
    else
    {
        // find the appropriate embedded style
        GetStyle(entry, stss);
    }
    // (a script that names its LayoutRes has said how wide its letters are)
    const bool layout = m_layoutRes.cx > 0 && m_layoutRes.cy > 0;
    if(layout) {}
    else if(m_ePARCompensationType == EPCTUpscale)
    {
        if(stss.fontScaleX / stss.fontScaleY == 1.0 && m_dPARCompensation != 1.0)
        {
            if(m_dPARCompensation < 1.0)
                stss.fontScaleY /= m_dPARCompensation;
            else
                stss.fontScaleX *= m_dPARCompensation;
        }
    }
    else if(m_ePARCompensationType == EPCTDownscale)
    {
        if(stss.fontScaleX / stss.fontScaleY == 1.0 && m_dPARCompensation != 1.0)
        {
            if(m_dPARCompensation < 1.0)
                stss.fontScaleX *= m_dPARCompensation;
            else
                stss.fontScaleY /= m_dPARCompensation;
        }
    }
    else if(m_ePARCompensationType == EPCTAccurateSize)
    {
        if(stss.fontScaleX / stss.fontScaleY == 1.0 && m_dPARCompensation != 1.0)
        {
            stss.fontScaleX *= m_dPARCompensation;
        }
    }

    orgstss = stss;

    sub->m_clip.SetRect(0, 0, m_size.cx >> 3, m_size.cy >> 3);
    sub->m_scrAlignment = -stss.scrAlignment;
    sub->m_wrapStyle = m_defaultWrapStyle;
    sub->m_fAnimated = false;
#ifdef _VSMOD
    sub->m_fShaken = false;
#endif
    sub->m_relativeTo = stss.relativeTo;
    // this whole conditional is a work-around for what happens in STS.cpp:
    // in CSimpleTextSubtitle::Open, we have m_dstScreenSize = CSize(384, 288)
    // now, files containing embedded subtitles (and with styles) set m_dstScreenSize to a correct value
    // but where no style is given, those defaults are taken - 384, 288
    if(m_doOverrideStyle && m_pStyleOverride != NULL)
    {
        // so mind the default values, stated here to increase comprehension
        sub->m_scalex = (stss.relativeTo == 1 ? m_vidrect.Width() : m_size.cx) / (384 * 8);
        sub->m_scaley = (stss.relativeTo == 1 ? m_vidrect.Height() : m_size.cy) / (288 * 8);
    }
    else
    {
        sub->m_scalex = m_dstScreenSize.cx > 0 ? 1.0 * (stss.relativeTo == 1 ? m_vidrect.Width() : m_size.cx) / (m_dstScreenSize.cx * 8.0) : 1.0;
        sub->m_scaley = m_dstScreenSize.cy > 0 ? 1.0 * (stss.relativeTo == 1 ? m_vidrect.Height() : m_size.cy) / (m_dstScreenSize.cy * 8.0) : 1.0;
    }
    if(layout)
    {
        sub->m_layoutx = (stss.relativeTo == 1 ? m_vidrect.Width() : m_size.cx) / (m_layoutRes.cx * 8.0);
        sub->m_layouty = (stss.relativeTo == 1 ? m_vidrect.Height() : m_size.cy) / (m_layoutRes.cy * 8.0);
    }
    double par = sub->m_layouty > 0 ? sub->m_layoutx / sub->m_layouty : 1;
    const bool named = sub->m_layouty > 0 && par > 0.01 && par < 100; // (no picture is of such a shape)
    if(!named) par = 1, sub->m_layoutx = sub->m_layouty = 0;
    // what a border or a shadow counts in, and a blur
    const double borderx = m_fScaledBAS ? sub->m_scalex : named ? sub->m_layoutx : 1;
    const double bordery = m_fScaledBAS ? sub->m_scaley : named ? sub->m_layouty : 1;
    const double blurx = named ? sub->m_layoutx : borderx, blury = named ? sub->m_layouty : bordery;

#if defined(_VSMOD) && defined(_LUA)
    m_entry = entry;
#endif
    m_animStart = m_animEnd = 0;
    m_animAccel = 1;
    m_animCurve.reset();
    m_animEased = 0;
    m_ktype = m_kstart = m_kend = 0;
    m_nPolygon = 0;
    m_polygonBaselineOffset = 0;
#ifdef _VSMOD // patch m004. gradient colors
    // allow init gradient without \$vc \$va
    for (int i = 0; i < 4; i++)
    {
        COLORREF revClr = revcolor(stss.colors[i]);

        for (int j = 0; j < 4; j++)
        {
            stss.mod_grad.alpha[i][j] = stss.alpha[i];
            stss.mod_grad.color[i][j] = revClr;
        }
    }
#endif
    ParseEffect(sub, GetAt(entry).effect);

    // the text from at on. brace and angle are the next } and > from there on, found once for all that stand before them
    const LPCWSTR text = str;
    const int length = str.GetLength();
    const int kMostHtml = 4096; // letters: the longest <font face=...> there may be
    auto next = [&](int from, wchar_t c) { const wchar_t* p = wcschr(text + from, c); return p ? int(p - text) : INT_MAX; };
    int brace = -1, angle = -1;
    for(int at = 0, i; at < length; at = i)
    {
        bool fParsed = false;

        if(text[at] == '{')
        {
            if(brace < at) brace = next(at, L'}');
            if(brace < length && (fParsed = ParseSSATag(sub, str.Mid(at + 1, brace - at - 1), stss, orgstss)))
                at = brace + 1;
        }
        else if(text[at] == '<')
        {
            if(angle < at) angle = next(at, L'>');
            if(angle < length && angle - at <= kMostHtml && (fParsed = ParseHtmlTag(sub, str.Mid(at + 1, angle - at - 1), stss, orgstss)))
                at = angle + 1;
        }

        // the text up to the next of the two, or, where a tag was none, with its first letter
        const wchar_t* p = at < length ? wcspbrk(text + at + (fParsed ? 0 : 1), L"{<") : NULL;
        i = p ? int(p - text) : length;
        if(i == at) continue;

        STSStyle tmp;

        tmp = stss;

        tmp.fontSize = sub->m_scaley * tmp.fontSize * 64;
        tmp.fontSpacing = sub->m_scalex * tmp.fontSpacing * 64;
#ifdef _VSMOD
        // Layout, the shadow and a card's silhouette all use the final outside edge. Preserve
        // zero-width slots in stss for \t but ignore trailing empty ones when choosing the blurred edge.
        if(const MOD_BORDERS* b = tmp.mod_grad.borders.get())
        {
            int n = tmp.borderStyle == 0 ? b->count : 0;
            while(n && !b->rings[n - 1].width) n--;
            if(!n) tmp.mod_grad.borders.reset();
            else
            {
                tmp.outlineWidthX += b->total();
                tmp.outlineWidthY += b->total();
                auto used = std::make_shared<MOD_BORDERS>(*b);
                used->count = n;
                used->scaleX = borderx * 8; // the rings count as the border does
                used->scaleY = bordery * 8;
                tmp.mod_grad.borders = used;
            }
        }
#endif
        tmp.outlineWidthX *= borderx * 8;
        tmp.outlineWidthY *= bordery * 8;
        tmp.shadowDepthX *= borderx * 8;
        tmp.shadowDepthY *= bordery * 8;
        // blur follows ScaledBorderAndShadow as the border does, unless the script names its LayoutRes
        tmp.fGaussianBlurX *= blurx;
        tmp.fGaussianBlurY *= blury;
        if(par != 1 && !m_nPolygon)
        {
            // letters have the height the script gives them, and the width that goes with it on the video it was made
            // for. Their spacing is a width of the script, as every place is
            tmp.fontScaleX *= par;
            tmp.fontSpacing /= par;
        }
#ifdef _VSMOD
        ScaleEffectSizes(tmp.mod_grad, sub->m_scaley);
        tmp.mod_grad.raysX = (float)(tmp.mod_grad.raysX * sub->m_scalex);
        tmp.mod_grad.raysY = (float)(tmp.mod_grad.raysY * sub->m_scaley);
        for(int k = 0; k < 4; k++)
        {
            tmp.mod_grad.b_images[k].vidx = (float)sub->m_scalex;
            tmp.mod_grad.b_images[k].vidy = (float)sub->m_scaley;
        }
        tmp.mod_verticalSpace *= sub->m_scaley;
        tmp.mod_horizontalSpace *= sub->m_scalex;
#endif

        if(m_nPolygon)
        {
            ParsePolygon(sub, str.Mid(at, i - at), tmp);
        }
        else
        {
            ParseString(sub, str.Mid(at, i - at), tmp);
        }
    }

    if(named)
        for(POSITION wp = sub->m_words.GetHeadPosition(); wp; ) sub->m_words.GetNext(wp)->SetLayout(sub->m_layouty, par);

#ifdef _VSMOD
    if(sub->m_fLight) sub->m_light.color = stss.colors[0];
    // a word that is shaken (\jitter) is shaken before it is turned. Turned too, it is made anew for every frame:
    // kept from another frame it stood where that frame's shake had put it
    for(POSITION wp = sub->m_words.GetHeadPosition(); wp && !sub->m_fShaken; )
    {
        const STSStyle& ws = sub->m_words.GetNext(wp)->m_style;
        sub->m_fShaken = ws.mod_jitter.enabled
                         && (ws.fontAngleX != 0 || ws.fontAngleY != 0 || ws.fontAngleZ != 0 || ws.mod_z != 0 || ws.mod_rand.Z > 0);
    }
#endif

    // just a "work-around" solution... in most cases nobody will want to use \org together with moving but without rotating the subs
    if(sub->m_effects[EF_ORG] && (sub->m_effects[EF_MOVE] || sub->m_effects[EF_BANNER] || sub->m_effects[EF_SCROLL]))
        sub->m_fAnimated = true;

    sub->m_scrAlignment = abs(sub->m_scrAlignment);

    CRect marginRect = GetAt(entry).marginRect;
    if(marginRect.left == 0) marginRect.left = orgstss.marginRect.left;
    if(marginRect.top == 0) marginRect.top = orgstss.marginRect.top;
    if(marginRect.right == 0) marginRect.right = orgstss.marginRect.right;
    if(marginRect.bottom == 0) marginRect.bottom = orgstss.marginRect.bottom;
    marginRect.left = (int)(sub->m_scalex * marginRect.left * 8);
    marginRect.top = (int)(sub->m_scaley * marginRect.top * 8);
    marginRect.right = (int)(sub->m_scalex * marginRect.right * 8);
    marginRect.bottom = (int)(sub->m_scaley * marginRect.bottom * 8);

    if(stss.relativeTo == 1)
    {
        marginRect.left += m_vidrect.left;
        marginRect.top += m_vidrect.top;
        marginRect.right += m_size.cx - m_vidrect.right;
        marginRect.bottom += m_size.cy - m_vidrect.bottom;
    }

    sub->CreateClippers(m_size);

    sub->MakeLines(m_size, marginRect);
#if defined(_VSMOD) && !defined(_LUA)
    if(sub->m_repaint && (sub->m_fShaken || sub->GetCount() != 1 || sub->GetHead()->GetCount() != 1 ||
        sub->GetHead()->GetHead()->m_style.borderStyle != 0 || !GetAt(entry).effect.IsEmpty() ||
        str.IsEmpty() || str[0] != '{' || str.Find(L'{', 1) >= 0 || str.Find(L'<') >= 0))
        sub->m_repaint.reset();
#endif
#ifdef _VSMOD
    // a layer that reads the place on the letters asks its words for it
    bool letters = false, along = false;
    for(size_t k = 0; sub->m_layers && k < sub->m_layers->uses.size(); k++)
    {
        const vsfm::made::Tag& tag = *sub->m_layers->uses[k].tag;
        letters = letters || tag.OnLetters() || (tag.native && tag.native->BoxesOnly());
        along = along || sub->m_layers->uses[k].tag->OnWord();
    }
    if(sub->m_layers)
        for(POSITION lp = sub->GetHeadPosition(); lp; )
        {
            CLine* l = sub->GetNext(lp);
            for(POSITION wp = l->GetHeadPosition(); wp; )
            {
                CWord* const w = l->GetNext(wp);
                w->m_layered = along ? 2 : 1;
                if(letters) w->m_wantsFace = true;
            }
        }
#endif

#ifdef _VSMOD
    if(sub->m_stagger) sub->StaggerAt(m_time);
#endif
    m_subtitleCache[entry] = sub;
    made.release();

    return(sub);
}

//

STDMETHODIMP CRenderedTextSubtitle::NonDelegatingQueryInterface(REFIID riid, void** ppv)
{
    CheckPointer(ppv, E_POINTER);
    *ppv = NULL;

    return
        QI(IPersist)
        QI(ISubStream)
        QI(ISubPicProvider)
        __super::NonDelegatingQueryInterface(riid, ppv);
}

// ISubPicProvider

STDMETHODIMP_(POSITION) CRenderedTextSubtitle::GetStartPosition(REFERENCE_TIME rt, double fps)
{
    int iSegment = -1;
    SearchSubs((int)(rt / 10000), fps, &iSegment, NULL);

    if(iSegment < 0) iSegment = 0;

    return(GetNext((POSITION)iSegment));
}

STDMETHODIMP_(POSITION) CRenderedTextSubtitle::GetNext(POSITION pos)
{
    int iSegment = (int)pos;

    const STSSegment* stss;
    while((stss = GetSegment(iSegment)) && stss->subs.GetCount() == 0)
        iSegment++;

    return(stss ? (POSITION)(iSegment + 1) : NULL);
}

STDMETHODIMP_(REFERENCE_TIME) CRenderedTextSubtitle::GetStart(POSITION pos, double fps)
{
    return(10000i64 * TranslateSegmentStart((int)pos - 1, fps));
}

STDMETHODIMP_(REFERENCE_TIME) CRenderedTextSubtitle::GetStop(POSITION pos, double fps)
{
    return(10000i64 * TranslateSegmentEnd((int)pos - 1, fps));
}

STDMETHODIMP_(bool) CRenderedTextSubtitle::IsAnimated(POSITION pos)
{
    return(true);
}

enum SceneTag
{
    HasCamera = 1, HasLight = 2, HasCard = 4, HasGroup = 8, HasOcclusion = 16, HasCast = 32
};

// As in HasVmoeTag, these are hints. Leave parsing to the existing handlers.
// Keep them with the entry through the depth sort and the hidden group pass.
static unsigned SceneTags(const CStringW& str)
{
    unsigned tags = 0;
    for(LPCWSTR p = str; (p = wcschr(p, L'\\')) != NULL; )
    {
        ++p;
        if(*p == '~' && !wcsncmp(p, L"~vmoe~", 6)) p += 6;
        switch(*p)
        {
        case 'c':
            if(!wcsncmp(p, L"camera", 6)) tags |= HasCamera;
            if(!wcsncmp(p, L"cast", 4)) tags |= HasCast;
            break;
        case 'l': if(!wcsncmp(p, L"light", 5)) tags |= HasLight; break;
        case '3': if(p[1] == 'd') tags |= HasCard; break;
        case 'g': if(!wcsncmp(p, L"group(", 6)) tags |= HasGroup; break;
        case 'o': if(!wcsncmp(p, L"occl", 4)) tags |= HasOcclusion; break;
        }
    }
    return tags;
}

struct LSub
{
    int idx, layer, readorder;
    unsigned tags;
};

static int lscomp(const void* ls1, const void* ls2)
{
    int ret = ((LSub*)ls1)->layer - ((LSub*)ls2)->layer;
    if(!ret) ret = ((LSub*)ls1)->readorder - ((LSub*)ls2)->readorder;
    // (lines with the same place stand as they came: the lines of a packed line that gives them no numbers all
    // have its place)
    if(!ret) ret = ((LSub*)ls1)->idx - ((LSub*)ls2)->idx;
    return(ret);
}

// A frame that runs out of memory keeps what is drawn of it by then. vsfm::Refused() tells whoever needs it whole.
STDMETHODIMP CRenderedTextSubtitle::Render(SubPicDesc& spd, REFERENCE_TIME rt, double fps, RECT& bbox)
{
    m_read = false;
    const long was = vsfm::Refused();
    HRESULT hr = S_OK;
    bool cut = false; // left before its end
    try
    {
        if(m_libass)
        {
            vsfm::Held held(m_renderLock);
            hr = m_libass->Render(*this, spd, rt, fps, m_hdrPass != 0, bbox);
        }
        else hr = RenderFrame(spd, rt, fps, bbox);
    }
    catch(...) // (the program's own exceptions, new's among them; not a fault of the processor)
    {
        vsfm::NoteThrown();
        cut = true;
        hr = S_OK;
        bbox = CRect(0, 0, spd.w, spd.h);
    }
    if(!cut && vsfm::Refused() == was) return hr;

    // what it left half done goes, and what is kept from frame to frame and may lack something: a letter without its
    // outline, say. The next frame begins afresh
    try
    {
        ForgetTexts();
#ifdef _VSMOD
        vsfm::made::Forget();
        vert::Forget();
#endif
        ForgetFonts();
    }
    catch(...) {} // (no memory for a new list of fonts)
    {
        s_paintNotes = NULL;
        Rasterizer::s_noting = false;
#ifdef _VSMOD
        SetBlendIsolated(false);
#endif
        vsfm::Held held(m_renderLock);
        if(m_libass) m_libass->Forget();
        POSITION pos = m_subtitleCache.GetStartPosition();
        while(pos)
        {
            int i;
            CSubtitle* s;
            m_subtitleCache.GetNextAssoc(pos, i, s);
            delete s;
        }
        m_subtitleCache.RemoveAll();
#ifdef _VSMOD
        m_groupBufs.clear();
#endif
    }
    return hr;
}

HRESULT CRenderedTextSubtitle::RenderFrame(SubPicDesc& spd, REFERENCE_TIME rt, double fps, RECT& bbox)
{
    // one render of this script at a time (what it parses and paints is kept in it); renders of other scripts run
    // alongside, each in its own scene
    AcquireSRWLockExclusive(&m_renderLock);
    struct Unlock { SRWLOCK& l; ~Unlock() { ReleaseSRWLockExclusive(&l); } } unlockAtEnd = { m_renderLock };
    void*& sceneSlot = vsfm::CurrentScene();
    struct SceneAt { void*& slot; void* was; ~SceneAt() { slot = was; } } sceneAtEnd = { sceneSlot, sceneSlot };
    sceneSlot = m_scene;
    InterlockedIncrement(&vsfm::ActiveRenders());
    struct Active { ~Active() { InterlockedDecrement(&vsfm::ActiveRenders()); } } activeAtEnd;
    CRect bbox2(0, 0, 0, 0);
    struct HdrPass
    {
        HdrPass(float g) { Rasterizer::s_hdrPass = g; }
        ~HdrPass() { Rasterizer::s_hdrPass = 0; }
    } hdrPass(m_hdrPass);
    struct Share
    {
        Share(bool on) { SetBlendShare(on); }
        ~Share() { SetBlendShare(false); }
    } share(m_share);
#ifdef _VSMOD
    struct Read
    {
        bool& at;
        Read(bool& to) : at(to) { SetPictureRead(false); }
        ~Read() { at = PictureRead(); }
    } read(m_read);
#endif

    if(m_size != CSize(spd.w * 8, spd.h * 8) || m_vidrect != CRect(spd.vidrect.left * 8, spd.vidrect.top * 8, spd.vidrect.right * 8, spd.vidrect.bottom * 8))
        Init(CSize(spd.w, spd.h), spd.vidrect);

    int t = (int)(rt / 10000);

    m_frames++;

    int segment;
//    TRACE(_T("search started: %d"), t);
    const STSSegment* stss = SearchSubs(t, fps, &segment);
//    TRACE(_T("search complete: %d"), t);
    if(!stss) return S_FALSE;

    // clear any cached subs that current position is not in its bounds
    {
        // Removing a key can rehash the map. Finish the walk before removing
        // anything, rather than restarting for every expired entry on a seek.
        std::vector<int> expired;
        POSITION pos = m_subtitleCache.GetStartPosition();
        while(pos)
        {
            int key;
            CSubtitle* value;
            m_subtitleCache.GetNextAssoc(pos, key, value);

            const STSEntry& stse = GetAt(key);
            if(stse.end <= t || stse.start > t) expired.push_back(key);
        }
        for(int key : expired)
        {
            delete m_subtitleCache.Lookup(key)->m_value;
            m_subtitleCache.RemoveKey(key);
        }
    }

    m_sla.AdvanceToSegment(segment, stss->subs);

    CAtlArray<LSub> subs;
    subs.SetCount(stss->subs.GetCount());
    unsigned tags = 0;
    bool ordered = true;
    for(ptrdiff_t i = 0, j = stss->subs.GetCount(); i < j; i++)
    {
        LSub& ls = subs[i];
        ls.idx = stss->subs[i];
        const STSEntry& e = GetAt(ls.idx);
        ls.layer = e.layer;
        ls.readorder = e.readorder;
        ls.tags = SceneTags(e.str);
        tags |= ls.tags;
        if(i && ordered && lscomp(&subs[i-1], &ls) > 0) ordered = false;
    }

    if(!ordered) qsort(subs.GetData(), subs.GetCount(), sizeof(LSub), lscomp);

#ifdef _VSMOD
    // \camera lines: the frame's cameras, from their tags as they are now (the lines draw nothing). \3d lines are seen
    // through them.
    Scene().cams.clear();
    Scene().camHashes.clear();
    std::vector<char> isCam(subs.GetCount(), 0);
    for(ptrdiff_t i = 0, j = subs.GetCount(); (tags & HasCamera) && i < j; i++)
    {
        const int entry = subs[i].idx;
        if(!(subs[i].tags & HasCamera))
            continue;
        const int start = TranslateStart(entry, fps);
        m_time = t - start;
        m_absTime = t;
        m_delay = TranslateEnd(entry, fps) - start;
#ifdef _LUA
        m_start = start;
        m_end = start + m_delay;
#endif
        CSubtitle* s = GetSubtitle(entry);
        if(!s || !s->m_fCamera)
            continue;
        isCam[i] = 1;
        Scene().cams.push_back(MakeCam3D(CamAt(s, rt), s->m_scalex, s->m_scaley, m_dstScreenSize));
        Scene().camHashes.push_back(s->m_camHash);
    }
    // \shutter: the same cameras one frame before and one after, from their lines then (each line read afresh and
    // put back as it was, as the frame's own lines may be among them)
    Scene().camMotion.assign(Scene().cams.size(), CamMotion());
    {
        bool shutter = false;
        for(size_t c = 0; c < Scene().cams.size(); c++) shutter = shutter || Scene().cams[c].sh1 > Scene().cams[c].sh0;
        const int F = fps > 0 ? (int)(1000.0 / fps + 0.5) : 0;
        for(int side = 0; shutter && F > 0 && side < 2; side++)
        {
            const int t2 = side ? t + F : t - F;
            if(t2 < 0) continue;
            int seg2 = 0;
            const STSSegment* st2 = SearchSubs(t2, fps, &seg2);
            if(!st2) continue;
            for(size_t q = 0; q < st2->subs.GetCount(); q++)
            {
                const int entry = st2->subs[q];
                if(!HasVmoeTag(GetAt(entry).str, L"camera"))
                    continue;
                CSubtitle* old = NULL;
                const bool had = !!m_subtitleCache.Lookup(entry, old);
                if(had) m_subtitleCache.RemoveKey(entry);
                const int start = TranslateStart(entry, fps);
                m_time = t2 - start;
                m_absTime = t2;
                m_delay = TranslateEnd(entry, fps) - start;
#ifdef _LUA
                m_start = start;
                m_end = start + m_delay;
#endif
                CSubtitle* s = GetSubtitle(entry);
                if(s && s->m_fCamera)
                {
                    const Cam3D cm = MakeCam3D(CamAt(s, rt + (REFERENCE_TIME)(t2 - t) * 10000), s->m_scalex, s->m_scaley,
                                               m_dstScreenSize);
                    for(size_t c = 0; c < Scene().cams.size(); c++)
                    {
                        if(Scene().camHashes[c] != s->m_camHash) continue;
                        if(side) Scene().camMotion[c].next = 1, Scene().camMotion[c].n = cm;
                        else Scene().camMotion[c].prev = 1, Scene().camMotion[c].p = cm;
                    }
                }
                if(s)
                {
                    m_subtitleCache.RemoveKey(entry);
                    delete s;
                }
                if(had) m_subtitleCache[entry] = old;
            }
        }
    }
    // \light lines: the frame's lights, from their tags as they are now (the lines draw nothing)
    SceneLights().clear();
    SceneCasters().clear();
    for(ptrdiff_t i = 0, j = subs.GetCount(); (tags & HasLight) && i < j; i++)
    {
        const int entry = subs[i].idx;
        if(isCam[i] || !(subs[i].tags & HasLight))
            continue;
        const int start = TranslateStart(entry, fps);
        m_time = t - start;
        m_absTime = t;
        m_delay = TranslateEnd(entry, fps) - start;
#ifdef _LUA
        m_start = start;
        m_end = start + m_delay;
#endif
        CSubtitle* s = GetSubtitle(entry);
        if(!s || !s->m_fLight)
            continue;
        isCam[i] = 1;
        SceneLights().push_back(MakeLight3D(s->m_light, s->m_camHash, s->m_scalex, s->m_scaley, m_dstScreenSize));
    }
    // the camera a \3d line is seen through: the last \camera line of its name, else one where the camera is when
    // nothing says
    auto camFor = [&](CSubtitle* s) -> int
    {
        for(int c = (int)Scene().cams.size() - 1; c >= 0; c--)
            if(Scene().camHashes[c] == s->m_camHash) return c;
        Cam3DParams d;
        d.clear();
        Scene().cams.push_back(MakeCam3D(d, s->m_scalex, s->m_scaley, m_dstScreenSize));
        Scene().camHashes.push_back(s->m_camHash);
        Scene().camMotion.push_back(CamMotion());
        return (int)Scene().cams.size() - 1;
    };
    // the \3d lines of a layer are drawn from the farthest to the nearest, in the places among the layer's lines that
    // they hold; how far is told by where the line is placed (\pos, \move) and its depth
    for(ptrdiff_t a = 0, n = subs.GetCount(); (tags & HasCard) && a < n; )
    {
        ptrdiff_t b = a;
        while(b < n && subs[b].layer == subs[a].layer) b++;
        std::vector<ptrdiff_t> slots;
        std::vector<std::pair<double, LSub> > cards;
        for(ptrdiff_t i = a; i < b; i++)
        {
            const int entry = subs[i].idx;
            if(isCam[i] || !(subs[i].tags & HasCard))
                continue;
            const int start = TranslateStart(entry, fps);
            m_time = t - start;
            m_absTime = t;
            m_delay = TranslateEnd(entry, fps) - start;
#ifdef _LUA
            m_start = start;
            m_end = start + m_delay;
#endif
            CSubtitle* s = GetSubtitle(entry);
            if(!s || !s->m_f3d || s->IsEmpty() || s->GetHead()->IsEmpty())
                continue;
            const Cam3D& cam = Scene().cams[camFor(s)];
            double x = cam.cx, y = cam.cy; // video pixels
            if(const Effect* e = s->m_effects[EF_MOVE])
            {
                double f = 0;
                if(e->param[0] == 0)
                {
                    int t1 = min(e->t[0], e->t[1]), t2 = max(e->t[0], e->t[1]);
                    if(t1 <= 0 && t2 <= 0) t1 = 0, t2 = m_delay;
                    f = m_time <= t1 ? 0 : m_time >= t2 || t2 <= t1 ? 1 : 1.0 * (m_time - t1) / (t2 - t1);
                }
                x = ((1 - f) * e->param[1] + f * e->param[3]) / 8;
                y = ((1 - f) * e->param[2] + f * e->param[4]) / 8;
            }
            // a curve behind the move: the card is where the curve has it, and as deep
            CPoint curved;
            if(CurvedMove(s, curved)) x = curved.x / 8.0, y = curved.y / 8.0;
            const double z = (CardDepth(s) + s->m_deeper) * (s->m_scalex + s->m_scaley) / 2;
            double xc, yc, zc;
            cam.view(x, y, z, xc, yc, zc);
            const double depth = cam.lens == 0 || cam.lens == 4 ? zc : sqrt(xc * xc + yc * yc + zc * zc);
            slots.push_back(i);
            cards.push_back(std::make_pair(depth, subs[i]));
        }
        if(cards.size() > 1)
        {
            std::sort(cards.begin(), cards.end(), [](const std::pair<double, LSub>& p, const std::pair<double, LSub>& q)
            {
                return p.first > q.first || (p.first == q.first && (p.second.readorder < q.second.readorder
                    || (p.second.readorder == q.second.readorder && p.second.idx < q.second.idx)));
            });
            for(size_t k = 0; k < slots.size(); k++)
                subs[slots[k]] = cards[k].second;
        }
        a = b;
    }
#endif

#ifdef _VSMOD
    // \group(name,hide): a group that is not shown has no place among the lines. Its lines are drawn first, in their
    // order, so that its layer is whole when a line with \mask(name) reads it. The group's first line says whether
    // it is shown
    if(tags & HasGroup)
    {
        std::vector<std::pair<CStringW, bool> > named;
        std::vector<int> of(subs.GetCount(), -1);
        bool any = false;
        for(size_t i = 0; i < subs.GetCount(); i++)
        {
            CStringW name;
            MOD_BLEND mode;
            bool hide = false;
            if(!(subs[i].tags & HasGroup) || !FindGroupTag(GetAt(subs[i].idx).str, name, mode, hide))
                continue;
            size_t g = 0;
            while(g < named.size() && named[g].first != name) g++;
            if(g == named.size()) named.push_back(std::make_pair(name, hide));
            of[i] = (int)g;
            any = any || named[g].second;
        }
        if(any)
        {
            std::vector<LSub> order;
            std::vector<char> cam;
            for(int pass = 0; pass < 2; pass++)
                for(size_t i = 0; i < subs.GetCount(); i++)
                    if((of[i] >= 0 && named[of[i]].second) == (pass == 0))
                    {
                        order.push_back(subs[i]);
                        cam.push_back(isCam[i]);
                    }
            for(size_t i = 0; i < order.size(); i++) subs[i] = order[i];
            isCam.swap(cam);
        }
    }
#endif

#ifdef _VSMOD
    // \group(name[,blend]): a group's lines are drawn into a buffer of its own. There a line with a blend mode works
    // like an adjustment layer: it recolours only what the group holds below it and never reaches the video. The
    // finished group goes onto the frame in one piece, normally or with the blend mode its first line names, at the
    // place of its topmost line in the stacking order.
    // A group with hide in the mode's place never goes onto the frame. Every group's layer stays as it is until the
    // frame is done, so that a line with \mask(name) can take it as its matte.
    struct RenderGroup { CStringW name; MOD_BLEND mode; bool hide; ptrdiff_t last; CRect rc; bool done; };
    std::vector<RenderGroup> groups;
    std::vector<int> subGroup(subs.GetCount(), -1);
    std::vector<char> noLayer(subs.GetCount(), 0); // a line of a hidden group that no layer is left for: not drawn
    std::vector<std::pair<CStringW, bool> > refused;
    for(ptrdiff_t i = 0, j = subs.GetCount(); (tags & HasGroup) && i < j; i++)
    {
        RenderGroup rg;
        if(!(subs[i].tags & HasGroup) || !FindGroupTag(GetAt(subs[i].idx).str, rg.name, rg.mode, rg.hide))
            continue;
        size_t g = 0;
        while(g < groups.size() && groups[g].name != rg.name) g++;
        if(g == groups.size())
        {
            size_t r = 0;
            while(r < refused.size() && refused[r].first != rg.name) r++;
            if(r == refused.size() && (double)(groups.size() + 1) * spd.w * spd.h * 4 > (double)vsfm::kMostLayers)
                refused.push_back(std::make_pair(rg.name, rg.hide));
            if(r < refused.size())
            {
                noLayer[i] = refused[r].second;
                continue;
            }
            rg.rc = CRect(0, 0, 0, 0);
            rg.done = false;
            groups.push_back(rg);
        }
        groups[g].last = i;
        subGroup[i] = (int)g;
    }
    for(size_t g = 0; g < groups.size(); g++)
        if(!groups[g].hide && groups[g].mode != BLEND_NORMAL && groups[g].mode != BLEND_GLASS && groups[g].mode != BLEND_BLOOM)
            NotePictureRead(true);
    if(!groups.empty() && !m_groupBufs.empty() && m_groupBufs[0].size() != (size_t)spd.w * spd.h)
        m_groupBufs.clear();
    while(m_groupBufs.size() < groups.size())
        m_groupBufs.push_back(std::vector<DWORD>((size_t)spd.w * spd.h, 0xFF000000));
    std::vector<Rasterizer::GroupLayer> layers(groups.size());
    for(size_t g = 0; g < groups.size(); g++)
    {
        const Rasterizer::GroupLayer gl = { GroupNameHash(groups[g].name), m_groupBufs[g].data(), spd.w, spd.h };
        layers[g] = gl;
    }
    struct LayersShown // the layers are this frame's alone
    {
        LayersShown(const std::vector<Rasterizer::GroupLayer>& l)
        {
            Rasterizer::s_groupLayers = l.empty() ? NULL : &l[0];
            Rasterizer::s_groupLayerCount = (int)l.size();
        }
        ~LayersShown() { Rasterizer::s_groupLayers = NULL; Rasterizer::s_groupLayerCount = 0; }
    } layersShown(layers);
    auto flushGroups = [&](ptrdiff_t upto)
    {
        for(size_t g = 0; g < groups.size(); g++)
        {
            RenderGroup& rg = groups[g];
            if(rg.done || rg.last >= upto)
                continue;
            rg.done = true;
            DrawGlows();
            CRect rc = rg.rc & CRect(0, 0, spd.w, spd.h);
            if(rg.hide || rc.IsRectEmpty())
                continue;
            CompositeGroup(spd.bits, spd.pitch, m_groupBufs[g].data(), spd.w * 4, rc, rg.mode, m_hdrPass > 1 || m_hdrPass < 0);
            bbox2 |= rc;
        }
    };
    auto clearGroups = [&]()
    {
        for(size_t g = 0; g < groups.size(); g++)
        {
            const CRect rc = groups[g].rc & CRect(0, 0, spd.w, spd.h);
            DWORD* b = m_groupBufs[g].data();
            for(int y = rc.top; y < rc.bottom; y++)
                for(DWORD* q = b + (size_t)y * spd.w + rc.left, *qe = b + (size_t)y * spd.w + rc.right; q < qe; q++)
                    *q = 0xFF000000;
        }
    };
#endif

    // The frame is walked twice. The first walk draws nothing: it notes where each word is first painted, and those
    // words are then painted together on all cores. The second walk draws them, already painted.
    std::vector<WordPaint> notes;
    const ptrdiff_t nsubs = subs.GetCount();
#ifdef _VSMOD
    VideoScratch madeVideo; // the frame as it was before a line whose tags read it
    GlowsWait glowsWait;
#endif
    // \cast needs the words painted before any is drawn, so the first walk is made for it on one core too
    // \occl reads the same cards, with or without lights
    const bool occluding = (tags & HasOcclusion) != 0;
    const bool casting = (!SceneLights().empty() || occluding) && (tags & HasCast);
    for(ptrdiff_t ii = vsfm::CpuCount() > 1 || casting ? 0 : nsubs; ii < 2 * nsubs; ii++)
    {
        const bool noting = ii < nsubs;
        const ptrdiff_t i = noting ? ii : ii - nsubs;
        s_paintNotes = NULL;
        Rasterizer::s_noting = false;
#ifdef _VSMOD
        if(m_blank && !noting && PictureRead())
        {
            for(size_t k = 0; ii == nsubs && k < notes.size(); k++) notes[k].w->m_fNoted = false; // not painted after all
            DropGlows();
            break;
        }
#endif
        if(ii == nsubs)
        {
            PaintNoted(notes);
#ifdef _VSMOD
            // \cast: the cards that cast shadows, painted by now, for lit cards to look through on the way to a light
            SceneCasters().clear();
            for(ptrdiff_t k = 0; casting && k < nsubs; k++)
            {
                if(isCam[k] || !(subs[k].tags & HasCast))
                    continue;
                const int start = TranslateStart(subs[k].idx, fps);
                m_time = t - start;
                m_absTime = t;
                m_delay = TranslateEnd(subs[k].idx, fps) - start;
                CSubtitle* s = GetSubtitle(subs[k].idx);
                if(!s || !s->m_f3d || !s->m_mat.cast)
                    continue;
                for(POSITION lp = s->GetHeadPosition(); lp; )
                {
                    CLine* l = s->GetNext(lp);
                    for(POSITION wp = l->GetHeadPosition(); wp; )
                    {
                        CWord* w = l->GetNext(wp);
                        if(w->m_cam3d < 0 || !w->mLit.geo)
                            continue;
                        Caster3D c;
                        c.w = w;
                        c.ax = w->m_anchor.x;
                        c.ay = w->m_anchor.y;
                        c.space = w->m_litSpace;
                        c.border = w->m_style.borderStyle == 0 && w->m_style.outlineWidthX + w->m_style.outlineWidthY > 0;
                        c.opacity = (0xFF - w->m_style.alpha[0]) / 255.0f;
                        for(int q = 0; q < 3; q++)
                        {
                            c.p0[q] = w->mLit.p0[q];
                            c.n[q] = w->mLit.n[q];
                            c.sc[q] = w->mLit.sc[q];
                        }
                        c.sr = w->mLit.sr;
                        SceneCasters().push_back(c);
                    }
                }
            }
#endif
        }
#ifdef _VSMOD
        if(!noting) flushGroups(i);
#endif
        int entry = subs[i].idx;
#ifdef _VSMOD
        if(isCam[i] || noLayer[i]) continue;
#endif

        {
            int start = TranslateStart(entry, fps);
            m_time = t - start;
            m_absTime = t;
            m_delay = TranslateEnd(entry, fps) - start;

#if defined(_VSMOD) && defined(_LUA)
            m_start = start;
            m_end = start + m_delay;
#endif
        }

        CSubtitle* s = GetSubtitle(entry);
        if(!s) continue;

#ifdef _VSMOD
        if(s->m_f3d)
        {
            const int cam = camFor(s);
            for(POSITION lp = s->GetHeadPosition(); lp; )
            {
                CLine* l = s->GetNext(lp);
                for(POSITION wp = l->GetHeadPosition(); wp; )
                {
                    CWord* w = l->GetNext(wp);
                    w->m_cam3d = cam;
                    w->m_mat = s->m_mat;
                    w->m_litSpace = s->m_camHash;
                }
            }
        }
#endif

        CRect clipRect = s->m_clip;
        CRect r = s->m_rect;
        CSize spaceNeeded = r.Size();

        // apply the effects

        bool fPosOverride = false, fOrgOverride = false;

        int alpha = 0x00;

        CPoint org2;

        BYTE* pAlphaMask = s->m_pClipper ? s->m_pClipper->m_pAlphaMask : NULL;

#ifdef _VSMOD // patch m006. moveable vector clip
        MOD_MOVEVC mod_vc;
        mod_vc.spd = CSize(spd.w, spd.h);
        mod_vc.feather = s->m_feather.get();
        mod_vc.size = s->m_pClipper ? s->m_pClipper->m_size : CSize(0, 0);
#endif

        for(int k = 0; k < EF_NUMBEROFEFFECTS; k++)
        {
            if(!s->m_effects[k]) continue;

            switch(k)
            {
            case EF_MOVE: // {\move(x1=param[0], y1=param[1], x2=param[2], y2=param[3], t1=t[0], t2=t[1])}
            {
                CPoint p;
#ifdef _VSMOD // patch m005. add some move types
                if(CurvedMove(s, p)) {} // a curve behind the move says where the line is
                else if(s->m_effects[k]->param[0] == 0)
                {
                    CPoint p1(s->m_effects[k]->param[1], s->m_effects[k]->param[2]);
                    CPoint p2(s->m_effects[k]->param[3], s->m_effects[k]->param[4]);
#else
                CPoint p1(s->m_effects[k]->param[0], s->m_effects[k]->param[1]);
                CPoint p2(s->m_effects[k]->param[2], s->m_effects[k]->param[3]);
#endif
                    int t1 = s->m_effects[k]->t[0];
                    int t2 = s->m_effects[k]->t[1];

                    if(t2 < t1)
                    {
                        int t = t1;
                        t1 = t2;
                        t2 = t;
                    }

                    if(t1 <= 0 && t2 <= 0)
                    {
                        t1 = 0;
                        t2 = m_delay;
                    }

                    if(m_time <= t1) p = p1;
                    else if(p1 == p2) p = p1;
                    else if(t1 < m_time && m_time < t2)
                    {
                        double t = 1.0 * (m_time - t1) / (t2 - t1);
                        p.x = (int)((1 - t) * p1.x + t * p2.x);
                        p.y = (int)((1 - t) * p1.y + t * p2.y);
                    }
                    else p = p2;
#ifdef _VSMOD // patch m005. add some move types
                }
                else if(s->m_effects[k]->param[0] == 1) // radial move
                {
                    CPoint p1(s->m_effects[k]->param[1], s->m_effects[k]->param[2]); // p0
                    CPoint p2(s->m_effects[k]->param[3], s->m_effects[k]->param[4]); // p1
                    CPoint r0(s->m_effects[k]->param[7], s->m_effects[k]->param[8]);
                    double alp1 = s->m_effects[k]->param[5] * PI / 1800000; // alp1
                    double alp2 = s->m_effects[k]->param[6] * PI / 1800000; // alp2
                    int t1 = s->m_effects[k]->t[0];
                    int t2 = s->m_effects[k]->t[1];

                    CPoint pr1(p1.x + cos(alp1) * r0.x, p1.y - sin(alp1) * r0.x);
                    CPoint pr2(p2.x + cos(alp2) * r0.y, p2.y - sin(alp2) * r0.y);

                    if(t2 < t1)
                    {
                        int t = t1;
                        t1 = t2;
                        t2 = t;
                    }

                    if(t1 <= 0 && t2 <= 0)
                    {
                        t1 = 0;
                        t2 = m_delay;
                    }

                    if(m_time <= t1) p = pr1;
                    //else if (p1 == p2) p = pr1; // jfs: avoid rounding error problems sometimes causing subtitles with \pos to jump around a bit
                    else if((t1 < m_time) && (m_time < t2))
                    {
                        double t = (double)(m_time - t1) / (t2 - t1);
                        double alp = ((1 - t) * alp1 + t * alp2);
                        double rt = ((1 - t) * r0.x + t * r0.y);

                        p.x = (int)((1 - t) * p1.x + t * p2.x); // origin point
                        p.y = (int)((1 - t) * p1.y + t * p2.y);
                        p.x += (int)(cos(alp) * rt);
                        p.y -= (int)(sin(alp) * rt);
                    }
                    else p = pr2;
                }
                else if(s->m_effects[k]->param[0] == 2) // square spline
                {
                    CPoint p1(s->m_effects[k]->param[1], s->m_effects[k]->param[2]);
                    CPoint p2(s->m_effects[k]->param[3], s->m_effects[k]->param[4]);
                    CPoint p3(s->m_effects[k]->param[5], s->m_effects[k]->param[6]);

                    int t1 = s->m_effects[k]->t[0];
                    int t2 = s->m_effects[k]->t[1];

                    if(t2 < t1)
                    {
                        int t = t1;
                        t1 = t2;
                        t2 = t;
                    }

                    if(t1 <= 0 && t2 <= 0)
                    {
                        t1 = 0;
                        t2 = m_delay;
                    }

                    if(m_time <= t1) p = p1;
                    else if(t1 < m_time && m_time < t2)
                    {
                        double t = (double)(m_time - t1) / (t2 - t1);
                        p.x = (int)((1 - t) * (1 - t) * p1.x + 2 * t * (1 - t) * p2.x + t * t * p3.x);
                        p.y = (int)((1 - t) * (1 - t) * p1.y + 2 * t * (1 - t) * p2.y + t * t * p3.y);
                    }
                    else p = p3;
                }
                else if(s->m_effects[k]->param[0] == 3) // cubic spline
                {
                    CPoint p1(s->m_effects[k]->param[1], s->m_effects[k]->param[2]);
                    CPoint p2(s->m_effects[k]->param[3], s->m_effects[k]->param[4]);
                    CPoint p3(s->m_effects[k]->param[5], s->m_effects[k]->param[6]);
                    CPoint p4(s->m_effects[k]->param[7], s->m_effects[k]->param[8]);

                    int t1 = s->m_effects[k]->t[0];
                    int t2 = s->m_effects[k]->t[1];

                    if(t2 < t1)
                    {
                        int t = t1;
                        t1 = t2;
                        t2 = t;
                    }

                    if(t1 <= 0 && t2 <= 0)
                    {
                        t1 = 0;
                        t2 = m_delay;
                    }

                    if(m_time <= t1) p = p1;
                    else if(t1 < m_time && m_time < t2)
                    {
                        double t = (double)(m_time - t1) / (t2 - t1);
                        p.x = (int)((1 - t) * (1 - t) * (1 - t) * p1.x + 3 * t * (1 - t) * (1 - t) * p2.x + 3 * t * t * (1 - t) * p3.x + t * t * t * p4.x);
                        p.y = (int)((1 - t) * (1 - t) * (1 - t) * p1.y + 3 * t * (1 - t) * (1 - t) * p2.y + 3 * t * t * (1 - t) * p3.y + t * t * t * p4.y);
                    }
                    else p = p4;
                }
#endif
                r = CRect(
                        CPoint((s->m_scrAlignment % 3) == 1 ? p.x : (s->m_scrAlignment % 3) == 0 ? p.x - spaceNeeded.cx : p.x - (spaceNeeded.cx + 1) / 2,
                               s->m_scrAlignment <= 3 ? p.y - spaceNeeded.cy : s->m_scrAlignment <= 6 ? p.y - (spaceNeeded.cy + 1) / 2 : p.y),
                        spaceNeeded);

                if(s->m_relativeTo == 1)
                    r.OffsetRect(m_vidrect.TopLeft());
                fPosOverride = true;
            }
            break;
            case EF_ORG: // {\org(x=param[0], y=param[1])}
            {
#ifdef _VSMOD // patch f003. moving \org for some karaoke effects
                CPoint orgA(s->m_effects[k]->param[0], s->m_effects[k]->param[1]);
                CPoint orgB(s->m_effects[k]->param[2], s->m_effects[k]->param[3]);
                int to1 = s->m_effects[k]->t[0];
                int to2 = s->m_effects[k]->t[1];

                if(to2 < to1)
                {
                    int to = to1;
                    to1 = to2;
                    to2 = to;
                }

                if(to1 <= 0 && to2 <= 0)
                {
                    to1 = 0;
                    to2 = m_delay;
                }

                if(Curved(s, s->m_effects[k], to1, to2, 8, false, [&](double f, double* to)
                   { to[0] = (1 - f) * orgA.x + f * orgB.x, to[1] = (1 - f) * orgA.y + f * orgB.y; }, org2)) {}
                else if(m_time <= to1) org2 = orgA;
                else if(to1 == to2) org2 = orgA;  // jfs: avoid rounding error problems sometimes causing subtitles with \pos to jump around a bit
                else if(to1 < m_time && m_time < to2)
                {
                    double t = 1.0 * (m_time - to1) / (to2 - to1);
                    org2.x = (int)((1 - t) * orgA.x + t * orgB.x);
                    org2.y = (int)((1 - t) * orgA.y + t * orgB.y);
                }
                else org2 = orgB;
#else
                org2 = CPoint(s->m_effects[k]->param[0], s->m_effects[k]->param[1]);
#endif
                fOrgOverride = true;
            }
            break;
            case EF_FADE: // {\fade(a1=param[0], a2=param[1], a3=param[2], t1=t[0], t2=t[1], t3=t[2], t4=t[3]) or {\fad(t1=t[1], t2=t[2])
            {
                int t1 = s->m_effects[k]->t[0];
                int t2 = s->m_effects[k]->t[1];
                int t3 = s->m_effects[k]->t[2];
                int t4 = s->m_effects[k]->t[3];

                if(t1 == -1 && t4 == -1)
                {
                    t1 = 0;
                    t3 = m_delay - t3;
                    t4 = m_delay;
                }

#ifdef _VSMOD
                double wayIn, wayOut;
                if(Bent(s->m_effects[k], t1, t2, 1, wayIn) && Bent(s->m_effects[k], t3, t4, 2, wayOut))
                {
                    // each part has a p of its own, and the second starts from where the first has left the line
                    double a = s->m_effects[k]->param[0] * (1 - wayIn) + s->m_effects[k]->param[1] * wayIn;
                    a = a * (1 - wayOut) + s->m_effects[k]->param[2] * wayOut;
                    alpha = a <= 0 ? 0 : a >= 255 ? 255 : (int)a;
                }
                else
#endif
                if(m_time < t1) alpha = s->m_effects[k]->param[0];
                else if(m_time >= t1 && m_time < t2)
                {
                    double t = 1.0 * (m_time - t1) / (t2 - t1);
                    alpha = (int)(s->m_effects[k]->param[0] * (1 - t) + s->m_effects[k]->param[1] * t);
                }
                else if(m_time >= t2 && m_time < t3) alpha = s->m_effects[k]->param[1];
                else if(m_time >= t3 && m_time < t4)
                {
                    double t = 1.0 * (m_time - t3) / (t4 - t3);
                    alpha = (int)(s->m_effects[k]->param[1] * (1 - t) + s->m_effects[k]->param[2] * t);
                }
                else if(m_time >= t4) alpha = s->m_effects[k]->param[2];
            }
            break;
            case EF_BANNER: // Banner;delay=pace[;leftoright=param[1];fadeawaywidth=param[2]]
            {
                int left = s->m_relativeTo == 1 ? m_vidrect.left : 0,
                    right = s->m_relativeTo == 1 ? m_vidrect.right : m_size.cx;

                r.left = !!s->m_effects[k]->param[1]
                         ? (left/*marginRect.left*/ - spaceNeeded.cx) + Scrolled(m_time, s->m_effects[k]->pace)
                         : (right /*- marginRect.right*/) - Scrolled(m_time, s->m_effects[k]->pace);

                r.right = r.left + spaceNeeded.cx;

                clipRect &= CRect(left >> 3, clipRect.top, right >> 3, clipRect.bottom);

                fPosOverride = true;
            }
            break;
            case EF_SCROLL: // Scroll up/down(toptobottom=param[3]);top=param[0];bottom=param[1];delay=pace[;fadeawayheight=param[4]]
            {
                r.top = !!s->m_effects[k]->param[3]
                        ? s->m_effects[k]->param[0] + Scrolled(m_time, s->m_effects[k]->pace) - spaceNeeded.cy
                        : s->m_effects[k]->param[1] - Scrolled(m_time, s->m_effects[k]->pace);

                r.bottom = r.top + spaceNeeded.cy;

                CRect cr(0, (s->m_effects[k]->param[0] + 4) >> 3, spd.w, (s->m_effects[k]->param[1] + 4) >> 3);

                if(s->m_relativeTo == 1)
                    r.top += m_vidrect.top,
                             r.bottom += m_vidrect.top,
                                         cr.top += m_vidrect.top >> 3,
                                                   cr.bottom += m_vidrect.top >> 3;

                clipRect &= cr;

                fPosOverride = true;
            }
            break;
#ifdef _VSMOD // patch m006. moveable vector clip
            case EF_VECTCLP:
            {
                CPoint vcpos1(s->m_effects[k]->param[0], s->m_effects[k]->param[1]);
                CPoint vcpos2(s->m_effects[k]->param[2], s->m_effects[k]->param[3]);
                int to1 = s->m_effects[k]->t[0];
                int to2 = s->m_effects[k]->t[1];

                if(to2 < to1)
                {
                    int to = to1;
                    to1 = to2;
                    to2 = to;
                }

                if(to1 <= 0 && to2 <= 0)
                {
                    to1 = 0;
                    to2 = m_delay;
                }

                if(Curved(s, s->m_effects[k], to1, to2, 1, false, [&](double f, double* to)
                   { to[0] = (1 - f) * vcpos1.x + f * vcpos2.x, to[1] = (1 - f) * vcpos1.y + f * vcpos2.y; }, mod_vc.pos)) {}
                else if(m_time <= to1) mod_vc.pos = vcpos1;
                else if(to1 == to2) mod_vc.pos = vcpos1;  // jfs: avoid rounding error problems sometimes causing subtitles with \pos to jump around a bit
                else if(to1 < m_time && m_time < to2)
                {
                    double t = 1.0 * (m_time - to1) / (to2 - to1);
                    // (a coordinate that does not change is not worked out: 13.999 would be cut to 13. Masaiki's fork of VSFilterMod, 14ec2a76)
                    auto at = [t](int a, int b) { return a == b ? a : (int)((1 - t) * a + t * b); };
                    mod_vc.pos = CPoint(at(vcpos1.x, vcpos2.x), at(vcpos1.y, vcpos2.y));
                }
                else mod_vc.pos = vcpos2;
                mod_vc.enable = true;
                mod_vc.isInverse = s->m_pClipper ? s->m_pClipper->m_inverse : false;
            }
#endif
            break;
            default:
                break;
            }
        }

#ifdef _VSMOD
        // (a line of a hidden group stays where it is, and moves no line that is seen)
        const bool hidden = subGroup[i] >= 0 && groups[subGroup[i]].hide;
#else
        const bool hidden = false;
#endif
        if(!fPosOverride && !fOrgOverride && !s->m_fAnimated && !hidden)
            r = m_sla.AllocRect(s, segment, entry, subs[i].layer, m_collisions, m_size.cy);

        CPoint org;
        org.x = (s->m_scrAlignment % 3) == 1 ? r.left : (s->m_scrAlignment % 3) == 2 ? r.CenterPoint().x : r.right;
        org.y = s->m_scrAlignment <= 3 ? r.bottom : s->m_scrAlignment <= 6 ? r.CenterPoint().y : r.top;

#ifdef _VSMOD
        // a curve behind the card's move that gives a depth: every word goes that much deeper, before any is painted
        if(s->m_f3d && s->m_deeper != s->m_deepened)
        {
            const double more = (s->m_deeper - s->m_deepened) * 80; // (\z keeps it times 80)
            for(POSITION lp = s->GetHeadPosition(); lp; )
            {
                CLine* const l = s->GetNext(lp);
                for(POSITION wp = l->GetHeadPosition(); wp; ) l->GetNext(wp)->m_style.mod_z += more;
            }
            s->m_deepened = s->m_deeper;
        }
#endif
        if(!fOrgOverride) org2 = org;
#ifdef _VSMOD
        // \3dsbas1, on the card or on its camera's line: once for the frame, before the card is first painted
        if(s->m_f3d && !s->m_fSized)
        {
            s->m_fSized = true;
            CLine* const l0 = s->GetCount() > 0 ? s->GetHead() : NULL;
            CWord* const w0 = l0 && l0->GetCount() > 0 ? l0->GetHead() : NULL;
            if(w0 && w0->m_cam3d >= 0 && w0->m_cam3d < (int)Scene().cams.size())
            {
                const Cam3D& cam = Scene().cams[w0->m_cam3d];
                if(s->m_size3d >= 0 ? s->m_size3d != 0 : cam.sizes)
                    CardSizes(s, CardScale(cam, w0, org + w0->JitterAt(rt), org2));
            }
        }
#endif

        CPoint p, p2(0, r.top);

        POSITION pos;

        p = p2;

        // where this line is drawn: the frame, or its group's buffer
        SubPicDesc* lspdp = &spd;
        CRect* lboxp = &bbox2;
#ifdef _VSMOD
        SubPicDesc gspd;
        SetBlendIsolated(subGroup[i] >= 0);
        // the HDR passes: a group that recolours what is below it does so with its ordinary colours, not as black
        // nor does a group that is there as a matte: its colours are read as they are
        Rasterizer::s_hdrPass = subGroup[i] >= 0 && (groups[subGroup[i]].hide || BlendRecolours(groups[subGroup[i]].mode)) ? 0 : m_hdrPass;
        if(subGroup[i] >= 0)
        {
            gspd = spd;
            gspd.bits = m_groupBufs[subGroup[i]].data();
            gspd.pitch = spd.w * 4;
            lspdp = &gspd;
            lboxp = &groups[subGroup[i]].rc;
        }
        SetGlowBox(lboxp);
        // the script's own tags: those on a fill or on the outline that read the video, and the layers that do or have
        // a blend mode
        const bool grouped = subGroup[i] >= 0;
        const bool late = m_late && s->m_fMadeVideo && LineCanBeLate(s, grouped);
        if(s->m_fMadeVideo && !late) NotePictureRead(true);
        for(size_t k = 0; noting && s->m_layers && k < s->m_layers->uses.size(); k++)
        {
            const vsfm::made::Tag& tag = *s->m_layers->uses[k].tag;
            const bool mode = BlendByName(CStringW(tag.blend.c_str()), BLEND_NORMAL) != BLEND_NORMAL;
            if(mode) NotePictureRead();
            if(tag.Reads(vsfm::made::pVideo) && (mode || !m_late || !CanBeLate(tag, grouped))) NotePictureRead(true);
        }
#endif
        SubPicDesc& lspd = *lspdp;
        CRect& lbox = *lboxp;

#ifdef _VSMOD
        // \occl: the cards between the camera and the point hide the line as far as they cover it
        if(s->m_fOccl && !noting)
        {
            const double sz = (s->m_scalex + s->m_scaley) / 2;
            const double vis = Rasterizer::OcclusionAt(s->m_occl[0] * s->m_scalex, s->m_occl[1] * s->m_scaley,
                                                       s->m_occl[2] * sz, s->m_occl[3] * sz, s->m_occl[4] / 100.0);
            alpha = 255 - (int)((255 - alpha) * vis + 0.5);
        }
        // the words' outlines as the script's own tags have them in this frame
        if(s->m_fMadeShape && !noting) ShapeMade(s, lspd, p2, org, org2);
        std::unique_ptr<FeatherLine> featherLine;
        if(!noting && mod_vc.feather && FeatherLine::Needed(s, lspd, m_late))
        {
            featherLine.reset(new FeatherLine(lspd, mod_vc, pAlphaMask));
            mod_vc.tiles = featherLine.get();
            mod_vc.feather = NULL;
            pAlphaMask = NULL;
        }
#endif

        // Rectangles for inverse clip
        CRect iclipRect[4];
        iclipRect[0] = CRect(0, 0, spd.w, clipRect.top);
        iclipRect[1] = CRect(0, clipRect.top, clipRect.left, clipRect.bottom);
        iclipRect[2] = CRect(clipRect.right, clipRect.top, spd.w, clipRect.bottom);
        iclipRect[3] = CRect(0, clipRect.bottom, spd.w, spd.h);

        if(noting)
        {
            s_paintNotes = &notes;
            Rasterizer::s_noting = true;
        }

#ifdef _VSMOD
        if(s->m_layers && !noting)
            lbox |= DrawLayers(s, false, lspd, spd, p2, org, org2, alpha, s->m_clipInverse ? iclipRect : &clipRect,
                               s->m_clipInverse ? 4 : 1, pAlphaMask, mod_vc);
        vsfm::made::Scene madeScene = { s->m_scalex, s->m_scaley, m_dstScreenSize.cx, m_dstScreenSize.cy, spd.w, spd.h, (float)m_time,
                                        (float)m_absTime, (float)m_delay, NULL, 0, 0, 0, MoveOf(s, m_delay, (double)m_absTime - m_time) };
        madeScene.late = late;
        if(s->m_fMadeVideo && !noting) ReadFrame(spd, madeVideo, madeScene, grouped || OneFill(s), late);
        struct MadeScene // until the line is drawn, however that ends
        {
            MadeScene(const vsfm::made::Scene* m) { Rasterizer::s_madeScene = m; }
            ~MadeScene() { Rasterizer::s_madeScene = NULL; }
        } madeHere(s->m_fMade ? &madeScene : NULL);
        Rasterizer::s_ditherAt = (unsigned)entry * 5;
#endif

        pos = s->GetHeadPosition();
        while(pos)
        {
            CLine* l = s->GetNext(pos);

            p.x = (s->m_scrAlignment % 3) == 1 ? org.x
                  : (s->m_scrAlignment % 3) == 0 ? org.x - l->m_width
                  :							   org.x - (l->m_width / 2);

#ifdef _VSMOD // patch m006. moveable vector clip
            if(s->m_clipInverse)
            {
                lbox |= l->PaintShadow(lspd, iclipRect[0], pAlphaMask, p, org2, m_time, alpha, mod_vc, rt);
                lbox |= l->PaintShadow(lspd, iclipRect[1], pAlphaMask, p, org2, m_time, alpha, mod_vc, rt);
                lbox |= l->PaintShadow(lspd, iclipRect[2], pAlphaMask, p, org2, m_time, alpha, mod_vc, rt);
                lbox |= l->PaintShadow(lspd, iclipRect[3], pAlphaMask, p, org2, m_time, alpha, mod_vc, rt);
            }
            else
            {
                lbox |= l->PaintShadow(lspd, clipRect, pAlphaMask, p, org2, m_time, alpha, mod_vc, rt);
            }
#else
            if(s->m_clipInverse)
            {
                lbox |= l->PaintShadow(lspd, iclipRect[0], pAlphaMask, p, org2, m_time, alpha);
                lbox |= l->PaintShadow(lspd, iclipRect[1], pAlphaMask, p, org2, m_time, alpha);
                lbox |= l->PaintShadow(lspd, iclipRect[2], pAlphaMask, p, org2, m_time, alpha);
                lbox |= l->PaintShadow(lspd, iclipRect[3], pAlphaMask, p, org2, m_time, alpha);
            }
            else
            {
                lbox |= l->PaintShadow(lspd, clipRect, pAlphaMask, p, org2, m_time, alpha);
            }
#endif
            p.y += l->m_ascent + l->m_descent;
        }

        p = p2;

        pos = s->GetHeadPosition();
        while(pos)
        {
            CLine* l = s->GetNext(pos);

            p.x = (s->m_scrAlignment % 3) == 1 ? org.x
                  : (s->m_scrAlignment % 3) == 0 ? org.x - l->m_width
                  :							   org.x - (l->m_width / 2);

#ifdef _VSMOD // patch m006. moveable vector clip
            if(s->m_clipInverse)
            {
                lbox |= l->PaintOutline(lspd, iclipRect[0], pAlphaMask, p, org2, m_time, alpha, mod_vc, rt);
                lbox |= l->PaintOutline(lspd, iclipRect[1], pAlphaMask, p, org2, m_time, alpha, mod_vc, rt);
                lbox |= l->PaintOutline(lspd, iclipRect[2], pAlphaMask, p, org2, m_time, alpha, mod_vc, rt);
                lbox |= l->PaintOutline(lspd, iclipRect[3], pAlphaMask, p, org2, m_time, alpha, mod_vc, rt);
            }
            else
            {
                lbox |= l->PaintOutline(lspd, clipRect, pAlphaMask, p, org2, m_time, alpha, mod_vc, rt);
            }
#else
            if(s->m_clipInverse)
            {
                lbox |= l->PaintOutline(lspd, iclipRect[0], pAlphaMask, p, org2, m_time, alpha);
                lbox |= l->PaintOutline(lspd, iclipRect[1], pAlphaMask, p, org2, m_time, alpha);
                lbox |= l->PaintOutline(lspd, iclipRect[2], pAlphaMask, p, org2, m_time, alpha);
                lbox |= l->PaintOutline(lspd, iclipRect[3], pAlphaMask, p, org2, m_time, alpha);
            }
            else
            {
                lbox |= l->PaintOutline(lspd, clipRect, pAlphaMask, p, org2, m_time, alpha);
            }
#endif
            p.y += l->m_ascent + l->m_descent;
        }

        p = p2;

        pos = s->GetHeadPosition();
        while(pos)
        {
            CLine* l = s->GetNext(pos);

            p.x = (s->m_scrAlignment % 3) == 1 ? org.x
                  : (s->m_scrAlignment % 3) == 0 ? org.x - l->m_width
                  :							   org.x - (l->m_width / 2);

#ifdef _VSMOD // patch m006. moveable vector clip
            if(s->m_clipInverse)
            {
                lbox |= l->PaintBody(lspd, iclipRect[0], pAlphaMask, p, org2, m_time, alpha, mod_vc, rt);
                lbox |= l->PaintBody(lspd, iclipRect[1], pAlphaMask, p, org2, m_time, alpha, mod_vc, rt);
                lbox |= l->PaintBody(lspd, iclipRect[2], pAlphaMask, p, org2, m_time, alpha, mod_vc, rt);
                lbox |= l->PaintBody(lspd, iclipRect[3], pAlphaMask, p, org2, m_time, alpha, mod_vc, rt);
            }
            else
            {
                lbox |= l->PaintBody(lspd, clipRect, pAlphaMask, p, org2, m_time, alpha, mod_vc, rt);
            }
#else
            if(s->m_clipInverse)
            {
                lbox |= l->PaintBody(lspd, iclipRect[0], pAlphaMask, p, org2, m_time, alpha);
                lbox |= l->PaintBody(lspd, iclipRect[1], pAlphaMask, p, org2, m_time, alpha);
                lbox |= l->PaintBody(lspd, iclipRect[2], pAlphaMask, p, org2, m_time, alpha);
                lbox |= l->PaintBody(lspd, iclipRect[3], pAlphaMask, p, org2, m_time, alpha);
            }
            else
            {
                lbox |= l->PaintBody(lspd, clipRect, pAlphaMask, p, org2, m_time, alpha);
            }
#endif
            p.y += l->m_ascent + l->m_descent;
        }

        if(noting) continue;
#ifdef _VSMOD
        if(s->m_layers)
            lbox |= DrawLayers(s, true, lspd, spd, p2, org, org2, alpha, s->m_clipInverse ? iclipRect : &clipRect,
                               s->m_clipInverse ? 4 : 1, pAlphaMask, mod_vc);
        if(featherLine) featherLine->Finish();
#endif
#if defined (_VSMOD) && defined(_LUA)
        // Remove user data
        {
            CStringA index;
            index.Format("sub_%d", m_entry);
            lua_pushnil(L);
            lua_setglobal(L, index);
        }
#endif
    }

    s_paintNotes = NULL;
    Rasterizer::s_noting = false;

#ifdef _VSMOD
    flushGroups(subs.GetCount());
    DrawGlows();
    clearGroups();
    SetBlendIsolated(false);
#endif
    bbox = bbox2;

    return (subs.GetCount() && !bbox2.IsRectEmpty()) ? S_OK : S_FALSE;
}

// IPersist

STDMETHODIMP CRenderedTextSubtitle::GetClassID(CLSID* pClassID)
{
    return pClassID ? *pClassID = __uuidof(this), S_OK : E_POINTER;
}

// ISubStream

STDMETHODIMP_(int) CRenderedTextSubtitle::GetStreamCount()
{
    return(1);
}

STDMETHODIMP CRenderedTextSubtitle::GetStreamInfo(int iStream, WCHAR** ppName, LCID* pLCID)
{
    USES_CONVERSION;
    if(iStream != 0) return E_INVALIDARG;

    if(ppName)
    {
        if(!(*ppName = (WCHAR*)CoTaskMemAlloc((m_name.GetLength() + 1) * sizeof(WCHAR))))
            return E_OUTOFMEMORY;

        wcscpy(*ppName, CStringW(m_name));

        if(pLCID)
        {
            *pLCID = ISO6391ToLcid(W2A(*ppName));
            if(*pLCID == 0)
                *pLCID = ISO6392ToLcid(W2A(*ppName));
        }
    }

    return S_OK;
}

STDMETHODIMP_(int) CRenderedTextSubtitle::GetStream()
{
    return(0);
}

STDMETHODIMP CRenderedTextSubtitle::SetStream(int iStream)
{
    return iStream == 0 ? S_OK : E_FAIL;
}

STDMETHODIMP CRenderedTextSubtitle::Reload()
{
    CFileStatus s;
    if(!CFile::GetStatus(m_path, s)) return E_FAIL;
    return !m_path.IsEmpty() && Open(m_path, DEFAULT_CHARSET) ? S_OK : E_FAIL;
}