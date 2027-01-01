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
#include "WebStroke.h"
#include "DrawList.h"
#include "StillNoise.h"
#include "DrawingJobs.h"
#include "LayerClear.h"
#include "NoiseClient.h"
#include "GlassClient.h"
#include "FormulaClient.h"
#include "CanvasClient.h"
#include "ParticleClient.h"
#include "SeparableFilter.h"
#include "BigBlocks.h"
#include "WebTextMask.h"
#ifdef VSFM_WEB_ROW_ATLAS
#include <emscripten.h>
// Only a compatible presentation device can accept a compact row
// packet. A stale script, a failed pipeline or an unfinished setup
// keeps ordinary CPU coverage, including the first eligible paint.
EM_JS(int, web_text_rows_ready, (), {
    const p=Module['vmodPresenter'];
    if(!Module['vmodGpu'] || !p?.webgpu || p.error || !p.prepareRows) return 0;
    if(!p.rowsRequested) {
        p.rowsRequested=true;
        p.prepareRows().catch(() => {});
    }
    return p.rowPipeline ? 1 : 0;
});
#endif
#ifdef VSFM_FRAME_COVERAGE
#include "FrameCoverage.h"
#endif
#include "Limits.h"
#include "EffectRandom.h"
#ifndef VMOD_PORTABLE
#include "LibassRenderer.h"
#endif
#include "../libass-vmod/AssText.h"
#include "Refused.h"
#ifndef VMOD_PORTABLE
#include "LetterSize.h"
#endif
#ifdef _VSMOD
#include "LayerPresets.h"
#include "TagTable.h"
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
#include "LineMotion.inl"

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
    float bladeAngle, gain, soft;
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
    const CPoint j = s->m_camJitter.getOffset(rt); // eighths of a frame pixel, as for a word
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
    std::unique_ptr<vsfm::AssText> text;
#ifdef VMOD_ACCEL
    std::shared_ptr<vmod::Gpu> gpu;
#endif
    vsfm::StillNoise stillNoise;
    std::vector<Cam3D> cams;
    std::vector<int> camHashes;
    std::vector<CamMotion> camMotion;
    std::vector<Light3D> lights;
    std::vector<Caster3D> casters;
#if VSFM_NATIVE_GPU
    vsfm::gpu::Host nativeGpu;
    vsfm::gpu::GlassHost glass;
    vsfm::gpu::FormulaHost formulas;
#endif
#if VSFM_CANVAS
    vsfm::gpu::CanvasHost canvas;
#endif
};

#if VSFM_NATIVE_GPU
vsfm::gpu::Host* vsfm::gpu::CurrentHost()
{
    RenderScene* s = (RenderScene*)vsfm::CurrentScene();
    return s ? &s->nativeGpu : nullptr;
}

vsfm::gpu::GlassHost* vsfm::gpu::CurrentGlassHost()
{
    RenderScene* s = (RenderScene*)vsfm::CurrentScene();
    return s ? &s->glass : nullptr;
}

vsfm::gpu::FormulaHost* vsfm::gpu::CurrentFormulaHost()
{
    RenderScene* s = (RenderScene*)vsfm::CurrentScene();
    return s ? &s->formulas : nullptr;
}
#endif
#if VSFM_CANVAS

vsfm::gpu::CanvasHost* vsfm::gpu::CurrentCanvasHost()
{
    RenderScene* s = (RenderScene*)vsfm::CurrentScene();
    return s ? &s->canvas : nullptr;
}
#endif

static RenderScene& Scene()
{
    RenderScene* s = (RenderScene*)vsfm::CurrentScene();
    if(s) return *s;
    static thread_local RenderScene none; // outside a render: empty
    return none;
}

#ifdef VMOD_ACCEL
vmod::Gpu* vmod::currentGpu()
{
    RenderScene* scene = static_cast<RenderScene*>(vsfm::CurrentScene());
    return scene ? scene->gpu.get() : nullptr;
}
#endif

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
    c.soft = max(0.0f, min(1.0f, q.soft));
    return c;
}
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
bool HasVmoeTag(const CStringW& s, vsfm::tags::TagId tag)
{
    const vsfm::tags::TagRow& row = vsfm::tags::Table()[tag];
    for(LPCWSTR p = s; p = wcschr(p, L'\\'); )
    {
        p++;
        if(!wcsncmp(p, L"~vmoe~", 6)) p += 6;
        if(row.Begins(p)) return true;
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

// the channels of \mask(name,channel) that read how far away the matte is; 0 for another word
static int DepthChannel(const CStringW& ch)
{
    return ch == L"front" ? MOD_GRADIENT::Front : ch == L"behind" ? MOD_GRADIENT::Behind : ch == L"z" ? MOD_GRADIENT::Distance : 0;
}

// the groups (GroupNameHash) that the tags of a line read by one of these
static void FindDepthMattes(const CStringW& s, std::vector<DWORD>& names)
{
    for(int i = s.Find(L"mask("); i >= 0; i = s.Find(L"mask(", i + 1))
    {
        if(i < 1 || (s[i - 1] != L'\\' && (i < 7 || s.Mid(i - 7, 7) != L"\\~vmoe~"))) continue;
        const int from = i + 5, comma = s.Find(L',', from);
        if(comma < 0) return;
        int to = comma + 1;
        while(to < s.GetLength() && s[to] != L',' && s[to] != L')') to++;
        CStringW name = s.Mid(from, comma - from), ch = s.Mid(comma + 1, to - comma - 1);
        name.Trim();
        ch.Trim();
        ch.MakeLower();
        if(DepthChannel(ch)) names.push_back(GroupNameHash(name));
    }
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

#ifndef VMOD_PORTABLE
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

// GDI has not measured the font, or a text in it, in the smallest size it was asked for (LetterSize.h). That tells of
// memory, unless the text is longer than it takes, or the letters are too large even so: then it never does
static void NoteUnmeasured(HFONT font, LONG height, size_t letters = 1)
{
    if(letters > 8192 || height > vsfm::kMostHeight) return;
    const HDC dc = TextDC();
    LOGFONT lf;
    TEXTMETRIC tm;
    if(font && GetObject(font, sizeof(lf), &lf))
    {
        lf.lfHeight = 1000;
        lf.lfWidth = 0;
        if(const HFONT modest = CreateFontIndirect(&lf))
        {
            const HGDIOBJ old = SelectObject(dc, modest);
            const bool measured = !!GetTextMetrics(dc, &tm);
            SelectObject(dc, font);
            const bool refused = measured && !GetTextMetrics(dc, &tm);
            SelectObject(dc, old);
            DeleteObject(modest);
            if(refused) return;
        }
    }
    vsfm::NoteRefused();
}

#endif
static long revcolor(long c)
{
    return ((c & 0xff0000) >> 16) + (c & 0xff00) + ((c & 0xff) << 16);
}

//////////////////////////////////////////////////////////////////////////////////////////////

#ifndef VMOD_PORTABLE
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
        int asked; // the part of its size it was asked for in, and
        int part;  // the one it was made in
        double grow;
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

CMyFont::CMyFont(STSStyle& style, int part)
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
    while(part < vsfm::kMostParts && lf.lfHeight / part > (part == 1 ? vsfm::kMostTold : vsfm::kSureHeight)) part *= 2;
    FontCache& cache = GetFontCache();
    const DWORD hash = HashLogFont(lf);
    EnterCriticalSection(&cache.cs);
    struct Leave { CRITICAL_SECTION& cs; ~Leave() { LeaveCriticalSection(&cs); } } leaveAtEnd = { cache.cs };
    for(size_t i = 0; i < cache.fonts.size(); i++)
    {
        const CachedFont& f = cache.fonts[i];
        if(f.hash == hash && f.asked == part && !memcmp(&f.lf, &lf, sizeof(lf)))
        {
            m_hObject = f.h;
            m_part = f.part;
            m_grow = f.grow;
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
    f.asked = part;
    TEXTMETRIC tm;
    for(;; part *= 2)
    {
        LOGFONT made = lf;
        if(part > 1) made.lfHeight = (lf.lfHeight + part / 2) / part;
        f.h = ::CreateFontIndirect(&made);
        if(!f.h)
        {
            _tcscpy(made.lfFaceName, _T("Arial"));
            f.h = ::CreateFontIndirect(&made);
            vsfm::NoteRefused();
        }
        f.part = part;
        f.grow = part > 1 ? (double)lf.lfHeight / made.lfHeight : 1;

        memset(&tm, 0, sizeof(tm));
        HFONT hOldFont = SelectFont(TextDC(), f.h);
        const bool measured = !!GetTextMetrics(TextDC(), &tm);
        SelectFont(TextDC(), hOldFont);
        if(measured && tm.tmHeight - tm.tmInternalLeading <= vsfm::kMostTold) break;
        if(part >= vsfm::kMostParts || lf.lfHeight / part < 1000)
        {
            if(!measured) NoteUnmeasured(f.h, lf.lfHeight);
            break;
        }
        if(f.h) ::DeleteObject(f.h);
    }
    m_part = f.part;
    m_grow = f.grow;
    f.ascent = m_ascent = ((vsfm::Grown(tm.tmAscent, f.grow) + 4) >> 3);
    f.descent = m_descent = ((vsfm::Grown(tm.tmDescent, f.grow) + 4) >> 3);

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

#endif
// a word's first paint in a frame, noted while the frame is walked (see CRenderedTextSubtitle::Render)
struct WordPaint
{
    CWord* w;
    CPoint p, org;
    bool full; // the whole paint, or the outline already made drawn again at another subpixel offset
    bool flatGroup, viewport, textLayout;
    RECT clip;
    const RECT* Rows() const { return !viewport && clip.top < clip.bottom ? &clip : nullptr; }
};

static thread_local std::vector<WordPaint>* s_paintNotes = NULL;

// CWord

CWord::CWord(STSStyle& style, CStringW str, int ktype, int kstart, int kend, double scalex, double scaley)
    : m_style(style), m_str(str)
    , m_width(0), m_ascent(0), m_descent(0)
    , m_ktype(ktype), m_kstart(kstart), m_kend(kend), m_opensSyllable(false)
    , m_scalex(scalex), m_scaley(scaley), m_eyex(1), m_eyey(1), m_par(1)
    , m_fDrawn(false), m_p(INT_MAX, INT_MAX), m_fNoted(false)
    , m_fLineBreak(false), m_fWhiteSpaceChar(false)
    , m_pOpaqueBox(NULL), isOpaqueBox(false)
{
    if(str.IsEmpty())
    {
        m_fWhiteSpaceChar = m_fLineBreak = true;
    }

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
       || w->m_opensSyllable || w->m_kstart != w->m_kend || m_ktype != w->m_ktype) return(false);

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

bool CWord::HasBorder() const
{
    return (int)(m_style.outlineWidthX + 0.5) > 0 || (int)(m_style.outlineWidthY + 0.5) > 0;
}

void CWord::Paint(CPoint p, CPoint org)
{
#ifdef _VSMOD
    // Convert the line's affine displacement about \org into word-local
    // coordinates exactly once, at the first paint (possibly the shadow).
    if(mMotionOn == AboutOrigin)
    {
        CenterMotion(mMo,p,org);
        mMotionOn = FlatMotion;
    }
#endif
    if(s_paintNotes)
    {
        if(!m_fNoted)
        {
            m_fNoted = true;
            WordPaint n = { this, p, org, !m_fDrawn, false, false, false, {} };
            s_paintNotes->push_back(n);
        }
        return;
    }

    if(!m_str) return;

#ifdef _VSMOD
    // the shadow of a card is looked up in its bitmaps, also for pieces that wait
    if(m_mat.cast && mLit.geo && (!m_fDrawn || NeedsRasterize(p)))
        if(DrawList* const list = DrawList::Current()) list->WorkOff(DrawList::Caster);
#endif

    if(!m_fDrawn)
    {
        if(!CreatePath()) return;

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
        else if(m_style.borderStyle == 1)
        {
            if(!CreateOpaqueBox()) return;
        }

        m_fDrawn = true;

        if(!Rasterize(p.x & 7, p.y & 7, m_style.fBlur, m_style.beReach, m_style.fGaussianBlurX, m_style.fGaussianBlurY, FineEdges())) return;
    }
    else if(NeedsRasterize(p))
    {
        Rasterize(p.x & 7, p.y & 7, m_style.fBlur, m_style.beReach, m_style.fGaussianBlurX, m_style.fGaussianBlurY, FineEdges());
    }

    m_motionDirty = false;
    m_p = p;

#ifdef _VSMOD
    if(m_pOpaqueBox)
    {
        // on a \3d card the box is in the scene with its text, and takes light as it does
        if(mMotionOn == FlatMotion || m_pOpaqueBox->mMotionOn == FlatMotion)
            m_pOpaqueBox->SetLineBlur(mMo, mSh0, mSh1);
        m_pOpaqueBox->m_cam3d = m_cam3d;
        m_pOpaqueBox->m_anchor = m_anchor;
        m_pOpaqueBox->m_mat = m_mat;
        m_pOpaqueBox->m_litSpace = m_litSpace;
    }
#endif
    if(m_pOpaqueBox)
        m_pOpaqueBox->Paint(p, org);
}

bool CWord::PaintPath(bool full)
{
    if(!m_str) return false;
    // a box behind the text is left to Paint
    if(m_style.borderStyle == 1) return false;
    return !full || CreatePath();
}

void CWord::PaintApart(CPoint p, CPoint org, bool full, const RECT* rows, bool flatGroup, const RECT* viewport)
{
    // what Paint does once the outline is made
#ifdef VSFM_RIM_REPLAY
    RimKey key;
#endif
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
#ifdef VSFM_RIM_REPLAY
        if(viewport && !flatGroup && !rows && !m_fShaped && !FineEdges() &&
           m_style.alpha[0]==255 && !m_style.mod_grad.borders && !m_style.borderStyle &&
           m_style.outlineWidthX>=.5 && m_style.outlineWidthY>=.5 &&
           m_style.outlineWidthX<=256 && m_style.outlineWidthY<=256)
            KeyForRim(key,p,*viewport,int(m_style.outlineWidthX+.5),int(m_style.outlineWidthY+.5));
        if(!ScanConvert(key.n ? &key : nullptr)) return;
        if(mReplayY)
        {
            m_motionDirty=false;
            m_fDrawn=true;
            m_p=p;
            return;
        }
#else
        if(!ScanConvert()) return;
#endif

        if(m_style.borderStyle == 0 && (m_style.outlineWidthX + m_style.outlineWidthY > 0))
        {
#ifdef __EMSCRIPTEN__
            // A fresh, unfiltered word can reduce its outline bitmap
            // directly to coverage. Multi-contour borders need spans.
            mWebMask.pending = !m_style.mod_grad.borders && !FineEdges() &&
                               !m_style.fBlur && !m_style.fGaussianBlurX && !m_style.fGaussianBlurY;
#ifdef VSFM_RIM_REPLAY
            // A short animated border can also use sparse rows. Keep
            // its two sets of spans instead of resolving a dense plane.
            if(key.n && PriorSpans()<=4096) mWebMask.pending=false;
#endif
#endif
            if(!CreateBorders()) return;
        }

        m_fDrawn = true;
    }
    const bool fresh = full || NeedsRasterize(p);
    // A clip moving over a stationary word needs the rest of its bitmap
    // only once. A new phase can start with just the visible rows again.
    if(fresh || !CoversRows(p.y, rows))
    {
        const bool ok = Rasterize(p.x, p.y, m_style.fBlur, m_style.beReach, m_style.fGaussianBlurX,
                                  m_style.fGaussianBlurY, FineEdges(), 0, false, fresh ? rows : nullptr,
                                  m_style.alpha[0] == 255 && !m_style.shadowDepthX && !m_style.shadowDepthY, flatGroup, full ? viewport : nullptr);
        if(full && !ok) return;
#ifdef VSFM_RIM_REPLAY
        if(ok && (key.admit || key.eager)) RememberRim(key);
#endif
    }

    m_motionDirty = false;
#if defined(__EMSCRIPTEN__) && defined(VMOD_ACCEL)
#ifdef VSFM_WEB_STROKE
    if(auto* slot=vsfm::WebStroke::target; slot && slot->owner==this && slot->pixels && slot->pixels==mpOverlayBuffer)
    {
        slot->dirty=&m_motionDirty;
        m_motionDirty=true;
    }
#endif
#ifdef VSFM_WEB_TEXT_MASK
    if(auto* slot=vsfm::WebTextMask::target; slot && slot->owner==this && slot->pixels && slot->pixels==mpOverlayBuffer)
        m_motionDirty=true;
#endif
    // Interrupted renders must revisit an unfinished word on the next
    // frame, even when its fractional placement has not changed.
    if(auto* run=WebBlurRun::active; run && run->target==this && !run->pending.empty() &&
       run->pending.back().pixels==mpOverlayBuffer)
    {
        m_motionDirty=true;
        run->pending.back().dirty=&m_motionDirty;
    }
#endif
    m_p = p;
}

#ifdef _VSMOD
// the outline a tag of the script's own gave the word in place of its glyphs', made relative to where it is painted (p, in
// eighths of a pixel, as Transform leaves the glyphs' in 64ths); nothing left of it, a point that draws nothing
void CWord::UseShapedPath(CPoint p)
{
    m_fShaped = false;
    mPathChanged = true;
    mFill.way = 0; // it goes round what was drawn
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
static void PaintNoted(std::vector<WordPaint>& notes
#if defined(__EMSCRIPTEN__) && defined(VMOD_ACCEL)
                       , Rasterizer::WebBlurRun* display
#ifdef VSFM_WEB_STROKE
                       , vsfm::WebStroke* strokes
#endif
#ifdef VSFM_WEB_TEXT_MASK
                       , vsfm::WebTextMask* textMasks
#endif
#endif
                       )
{
#ifdef VMOD_WEB_HELPERS
    double edges = 0;
    int gaussians = 0;
#endif
    size_t count = 0;
    for(const WordPaint& n : notes)
    {
        n.w->m_fNoted = false;
#ifdef VMOD_WEB_HELPERS
        // Copy these independent paths on the workers that immediately
        // transform and free them. GDI always stays on its owner thread.
        if(!n.textLayout || !n.full)
#endif
            if(!n.w->PaintPath(n.full)) continue;
        // A cached word can move by whole pixels or only change colour.
        // Record its position here without waking a helper for it.
        if(!n.full && !n.w->NeedsPaint(n.p, n.Rows()))
        {
            n.w->PaintApart(n.p,n.org,false,n.Rows());
            continue;
        }
        notes[count++] = n;
#ifdef VMOD_WEB_HELPERS
        edges = (std::max)(edges,n.w->m_style.fBlur);
        gaussians += n.w->m_style.fGaussianBlurX>0 || n.w->m_style.fGaussianBlurY>0;
#endif
    }
#ifndef VSFM_DISABLE_TEXT_ORDER
    // Only full, independent unfiltered text. LayoutAgain releases the
    // old bitmap, but the previous scan's span count is still available
    // until ScanConvert. Start expensive glyphs first, leaving the actual
    // draw order and every device call untouched.
    if(count>=3 && count<=128 && notes[0].textLayout && notes[0].w->PriorSpans() &&
       std::all_of(notes.begin(),notes.begin()+count,[](const WordPaint& n) {
           return n.full && n.textLayout && !n.flatGroup && !n.viewport && !n.Rows();
       }))
        std::sort(notes.begin(),notes.begin()+count,[](const WordPaint& a,const WordPaint& b) {
            return a.w->PriorSpans()>b.w->PriorSpans();
        });
#endif
#if defined(VSFM_FRAME_COVERAGE) && defined(__EMSCRIPTEN__)
    vsfm::frame_coverage::Table table;
#endif
    auto paint = [&](int i)
    {
#if defined(VSFM_FRAME_COVERAGE) && defined(__EMSCRIPTEN__)
        vsfm::frame_coverage::Bind use(table);
#endif
        const WordPaint& n = notes[i];
#ifdef VSFM_WEB_STROKE
        vsfm::WebStroke::Bind stroke(strokes,i,n.full && !n.Rows() && !n.flatGroup && !n.viewport ?
            static_cast<Rasterizer*>(n.w) : nullptr);
#endif
#ifdef VSFM_WEB_TEXT_MASK
        vsfm::WebTextMask::Bind compact(textMasks,n.full && n.textLayout && !n.Rows() &&
            !n.flatGroup && !n.viewport ? static_cast<Rasterizer*>(n.w) : nullptr);
#endif
#ifdef VMOD_WEB_HELPERS
        if(n.textLayout && n.full && !static_cast<CText*>(n.w)->PaintMeasuredPath()) return;
#endif
        n.w->PaintApart(n.p, n.org, n.full, n.Rows(), n.flatGroup, n.viewport ? &n.clip : nullptr);
    };
#ifdef __EMSCRIPTEN__
    // CWord::Paint notes each word once. Only serial paints publish
    // completed masks. No reader is bound while helpers are active.
    Rasterizer::WebBlurRun blur;
    auto serial = [&](int i)
    {
        blur.target = notes[i].w;
        if(blur.source==blur.target) blur.source = nullptr;
        paint(i);
        blur.target = nullptr;
    };
#endif
#ifdef VMOD_WEB_HELPERS
    // Only the owner can suspend for a GPU job. Join each run of CPU
    // words before entering it, preserving the order of device calls.
    int first = 0;
    auto helpers = [&](int end)
    {
        if(end == first+1) paint(first);
        else if(end > first)
            vsfm::WebWorkers().For(end-first,[&](int i) { paint(first+i); });
    };
    // A scheduling hint only. Rasterize still compares both ordered
    // span lists, both padded offsets, dimensions and filter parameters.
    auto together = [&](int i) {
        const auto& a=notes[i];
        const auto& b=notes[i+1];
        if(a.Rows() || b.Rows() || a.viewport || b.viewport) return false;
        const auto& u=*a.w;
        const auto& v=*b.w;
        const auto& s=u.m_style;
        const auto& t=v.m_style;
        return (s.fGaussianBlurX>0 || s.fGaussianBlurY>0) && !s.fBlur && !t.fBlur &&
               s.fGaussianBlurX==t.fGaussianBlurX && s.fGaussianBlurY==t.fGaussianBlurY &&
               s.outlineWidthX==t.outlineWidthX && s.outlineWidthY==t.outlineWidthY &&
               !s.mod_grad.borders && !t.mod_grad.borders && !s.mod_grad.dither && !t.mod_grad.dither &&
               !((a.p.x^b.p.x)&7) && !((a.p.y^b.p.y)&7) &&
               u.m_width*(int64_t(u.m_ascent)+u.m_descent)>=64*64*1024 &&
               u.m_width==v.m_width && u.m_ascent==v.m_ascent && u.m_descent==v.m_descent &&
               u.Text()==v.Text();
    };
#ifdef VMOD_ACCEL
    // Helpers prepare independent words only. They collect final masks
    // locally, without entering JSPI or waiting for a device. The owner
    // then drains in script order, respecting the same staging bounds.
    auto collect = [&] {
        if(!display || gaussians<2 || count>32 || edges || vsfm::WebWorkers().Capacity()<2)
            return false;
        const bool automatic=vmod::webGaussianAuto();
        if(!automatic && !vmod::webGaussianCanvas()) return false;
        for(int i=0;i<int(count);++i)
        {
            const auto& n=notes[i];
            const auto& s=n.w->m_style;
            if(s.mod_grad.borders) return false;
            if(automatic && (s.mod_grad.maskOn || s.mod_grad.dither || s.mod_grad.made ||
               s.mod_grad.raysK || s.mod_grad.mode[0] || s.mod_grad.mode[1] || s.mod_grad.mode[2] ||
               s.shadowDepthX || s.shadowDepthY ||
               (s.mod_blendMode!=BLEND_NORMAL && s.mod_blendMode!=BLEND_SCREEN &&
                s.mod_blendMode!=BLEND_MULTIPLY && s.mod_blendMode!=BLEND_DIFFERENCE)))
                return false;
            if(!s.fGaussianBlurX && !s.fGaussianBlurY) continue;
            if(automatic && (!n.full || max(s.fGaussianBlurX,s.fGaussianBlurY)<16 ||
               (s.alpha[0] && (s.outlineWidthX || s.outlineWidthY)))) return false;
            if(s.fGaussianBlurX<=0 || s.fGaussianBlurY<=0 ||
               max(s.fGaussianBlurX,s.fGaussianBlurY)>84 || s.mod_grad.dither ||
               n.Rows() || n.viewport || !n.w->OrdinaryMask() ||
               n.w->m_width*(int64_t(n.w->m_ascent)+n.w->m_descent)<64*64*1024) return false;
        }
        int at[33], groups=0;
        for(int i=0;i<int(count);)
        {
            at[groups++]=i;
            i+=i+1<int(count) && together(i) ? 2 : 1;
        }
        if(groups<2) return false;
        at[groups]=int(count);
        if(automatic)
        {
            // Prefer the CPU for reusable phases, small or isolated
            // filters and sparse work. Only the owner can publish, and
            // it never uses a coverage readback in automatic mode.
            int pairs=0;
            int64_t area=0;
            for(int j=0;j<groups;++j)
            {
                const auto& word=*notes[at[j]].w;
                if(!word.m_style.fGaussianBlurX) continue;
                if(at[j+1]!=at[j]+2) return false;
                ++pairs;
                area+=word.m_width*(int64_t(word.m_ascent)+word.m_descent)/64;
            }
            if(pairs<2 || area<384*1024 || area>2*1024*1024 || !vmod::webGaussianCanvas())
                return false;
        }
        using Run=Rasterizer::WebBlurRun;
        std::vector<Run::Pending> ready[32];
        vsfm::WebWorkers().For(groups,[&](int j) {
            Run run;
            run.collect=true;
            if(automatic && at[j]+2==at[j+1])
            {
                run.pending.reserve(2);
                run.borrow=true;
            }
            for(int i=at[j];i<at[j+1];++i)
            {
                run.target=notes[i].w;
                paint(i);
            }
            ready[j].swap(run.pending);
        });
        for(int j=0;j<groups;++j)
            for(auto& p : ready[j])
            {
                if(!p.copyFrom)
                {
                    const unsigned plane=((p.w+3)/4)*p.h;
                    const unsigned words=plane+p.taps.size();
                    const unsigned budget=vmod::webGaussianBudget(max(blur.largest,plane));
                    if(blur.words+words>budget || blur.rows+p.h>8192 ||
                       !vmod::webGaussianExtent(p.w,p.h))
                        blur.Flush();
                    blur.largest=max(blur.largest,plane);
                    blur.words+=words;
                    blur.rows+=p.h;
                }
                blur.pending.push_back(std::move(p));
            }
        return true;
    };
    if(collect()) first=int(count);
#endif
    auto paintRun = [&](int end)
    {
        const int jobs=end-first;
        if(gaussians<2 || jobs<2 || jobs>512) return helpers(end);
        unsigned short at[513];
        int n=0;
        for(int i=first; i<end;)
        {
            at[n++]=static_cast<unsigned short>(i-first);
            i+=(i+1<end && together(i)) ? 2 : 1;
        }
        if(n==jobs) return helpers(end);
        at[n]=static_cast<unsigned short>(jobs);
        // The intervals are disjoint. Each helper lends only its own
        // completed first result to its second job, never a pending read.
        // Device-capable words were separated by the owner below.
        vsfm::WebWorkers().For(n,[&](int j) {
            const int a=first+at[j];
            if(at[j]+1==at[j+1]) return paint(a);
            Rasterizer::WebBlurRun pair;
            pair.target=notes[a].w;
            paint(a);
            pair.target=notes[a+1].w;
            paint(a+1);
        });
    };
    // Large edge jobs can use this same pool for their tiles. A
    // nested job would be serial, even with the GPU turned off.
    const bool tiles = edges>=24 && vsfm::WebWorkers().Capacity()>=4;
    if(count >= 2 && (tiles || !vmod::canPaintOnWorkers(edges)))
        for(int i = first; i < (int)count; ++i)
        {
            const auto& word = *notes[i].w;
            const auto& style = word.m_style;
            // In forced mode even a small Gaussian or a soft inner
            // border can dispatch. Unfiltered words always stay on CPU.
            if(!(style.fBlur || style.fGaussianBlurX || style.fGaussianBlurY || style.mod_grad.borders)) continue;
            // The layout extents, in eighths of a pixel, only decide
            // which thread calls PaintApart. It resolves the final size.
            const bool large = tiles && style.fBlur>=24 &&
                word.m_width*(int64_t(word.m_ascent)+word.m_descent)>=64*384*1024;
            if(!large && vmod::canPaintOnWorkers(style.fBlur)) continue;
            paintRun(i);
            serial(i);
            first = i+1;
        }
    paintRun((int)count);
#elif defined(__EMSCRIPTEN__)
    for(int i=0; i<(int)count; ++i) serial(i);
#else
#ifdef VSFM_FRAME_COVERAGE
    if(count >= 8)
    {
        vsfm::frame_coverage::Table table;
#ifndef VSFM_DISABLE_PHASE_TRANSFER
        // Repaint-only words keep their scan unchanged until the join.
        // A neighbour may be about to request their previous subpixel
        // phase. Match all endpoints before any word drops its old mask.
        if(count <= 4096)
        {
            bool wanted = false;
            for(size_t i = 0; i < count; ++i)
            {
                const WordPaint& n = notes[i];
                if(n.full || !n.w->HasSharedPhase() || n.Rows()) continue;
                n.w->RequestPhase(table,n.p);
                wanted = true;
            }
            for(size_t i = 0; wanted && i < count; ++i)
            {
                const WordPaint& n = notes[i];
                if(!n.full && n.w->HasSharedPhase()) n.w->OfferPhase(table);
            }
        }
#endif
        vsfm::ParallelFor((int)count,[&](int i) {
            vsfm::frame_coverage::Bind use(table);
            paint(i);
        });
    }
    else
#endif
        vsfm::ParallelFor((int)count,paint);
#endif
#if defined(__EMSCRIPTEN__) && defined(VMOD_ACCEL)
    if(display) display->Hold(blur);
    blur.Flush();
#endif
    notes.clear();
}

#ifdef _VSMOD
#ifdef VMOD_SIMDE
#include "../libass-vmod/platform/Simd.h"
#else
#include <immintrin.h>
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

// \rnd: how far each point of an outline goes, x, y and z in turn, in 64ths of a pixel of the picture; by 1000 pixels at
// most. The numbers are those that VSFilterMod has always had, so a seed gives the shape that it gave: hundredths of a
// 64th, by rand(). They are drawn for four points at a time, the last of the four first, and also for those that the last
// four don't have. rand() ends at 32767: above \rnd20.4 it does not reach the other side, and the points go one way more
// than the other, above \rnd41 that way alone
static std::vector<float> Scatter(const MOD_RANDOM& random, size_t points, double scalex, double scaley, double scalez)
{
    auto whole = [](double v) { return v > 0 ? floor(min(v, 64000.0)) : 0.0; };
    const double way[3] = {whole(random.X) * 100, whole(random.Y) * 100, whole(random.Z) * 100};
    const float scale[3] = {(float)scalex, (float)scaley, (float)scalez};
    std::vector<float> to;
    vsfm::EffectRandom chance(random.Seed);
    if(way[0] == 0 && way[1] == 0 && way[2] == 0) return to;
    to.resize((points + 3) / 4 * 12);
    for(size_t four = 0; four < to.size(); four += 12)
        for(int place = 9; place >= 0; place -= 3)
            for(int k = 0; k < 3; k++)
                if(way[k] > 0) to[four + place + k] = (float)(way[k] - chance.next() % (int)(way[k] * 2 + 1)) * 0.01f * scale[k];
    return to;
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
    const double z0 = SceneDepth();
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
    const std::vector<float> scatter = Scatter(m_style.mod_rand, mPathPoints, m_eyex, m_eyey, DepthScale());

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
        double zr = 0; // out of the card's plane, before it is turned
        if(!scatter.empty())
        {
            x += scatter[3 * i];
            y += scatter[3 * i + 1];
            zr = scatter[3 * i + 2];
        }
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
    mMotionOn = Still;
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
    mLensSoft = cam.soft;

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
            mMotionOn = CameraMotion;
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
        L.p0[0] = L.flat[0] = (float)(ox / 64);
        L.p0[1] = L.flat[1] = (float)(oy / 64);
        L.p0[2] = (float)z0;
        for(int k = 0; k < 3; k++)
        {
            L.ux[k] = (float)ux[k];
            L.uy[k] = (float)uy[k];
        }
        L.k1 = (float)cam.k1;
        L.k2 = (float)cam.k2;
        L.r0 = (float)cam.r0;
        L.mat = m_mat;
        // a sphere around the card's box, widened by what its border, blur and lens spread
        const double grow = (m_style.outlineWidthX + m_style.outlineWidthY) / 16 + 3 * max(m_style.fGaussianBlurX, m_style.fGaussianBlurY)
                            + m_style.beReach + mLensR + 4;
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
    if(g.maskOn == 2 && g.matteCard && g.matteChan <= 5 && m_cam3d >= 0) most = 2; // (it lies on the card)
    for(size_t k = 0; g.made && k < g.made->uses.size(); k++) most = max(most, g.made->uses[k].tag->OnWord() ? 2 : 1);
    // \rays shine from the rim of the letters as they are, and what shines is smeared (DrawRays)
    if(!most && g.raysK > 0 && g.raysL > 0) most = 2;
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
    const double z = card ? 0 : m_style.mod_z * DepthScale();
    const double px = (x + (card ? ax - ox : -org.x)) / (card ? 1 : m_par);
    const double py = y + (card ? ay - oy : -org.y);
    const double xx = px * caz + py * saz, yy = py * caz - px * saz;
    const double y2 = yy * cax + z * sax, z2 = yy * sax - z * cax;
    const double x3 = xx * cay + z2 * say, z3 = m_style.mod_ortho ? 0 : xx * say - z2 * cay;
    if(card)
    {
        const Cam3D& cam = Scene().cams[m_cam3d];
        double xc, yc, zc;
        cam.view((x3 + ox) / 64, (y2 + oy) / 64, z3 / 64 + SceneDepth(), xc, yc, zc);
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
    mFill.way = 0;
    if(!isOpaqueBox && (m_style.mod_emboldenX || m_style.mod_emboldenY))
        vsfm::Emboldened().Move(mpPathTypes, mpPathPoints, mPathPoints, m_style.fontScaleX / 100, m_style.fontScaleY / 100,
                                m_style.mod_emboldenX * 64, m_style.mod_emboldenY * 64, mFill);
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

    double caz = cos((CAM_PI / 180) * m_style.fontAngleZ);
    double saz = sin((CAM_PI / 180) * m_style.fontAngleZ);
    double cax = cos((CAM_PI / 180) * m_style.fontAngleX);
    double sax = sin((CAM_PI / 180) * m_style.fontAngleX);
    double cay = cos((CAM_PI / 180) * m_style.fontAngleY);
    double say = sin((CAM_PI / 180) * m_style.fontAngleY);

#ifdef _VSMOD
    const std::vector<float> scatter = Scatter(m_style.mod_rand, mPathPoints, m_eyex, m_eyey, DepthScale());
    const double depth = m_style.mod_z * DepthScale();

    bool ortho = m_style.mod_ortho;

    // CPUID from VDub
    bool fSSE2 = vsfm::HasSSE2();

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

        __m128 __miny, __1_xsz, __1_ysz;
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

#if defined(VMOD_SIMDE) && !defined(SIMDE_X86_SSE_NATIVE)
            __1_xsz = _mm_set_ps1(vsfm::ReciprocalEstimate(_mm_cvtss_f32(__xsz)));
            __1_ysz = _mm_set_ps1(vsfm::ReciprocalEstimate(_mm_cvtss_f32(__ysz)));
#else
            __1_xsz = _mm_rcp_ps(__xsz);
            __1_ysz = _mm_rcp_ps(__ysz);
#endif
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
                __u = _mm_mul_ps(__u, __1_xsz);
                __v = _mm_mul_ps(__v, __1_ysz);

                // Factor v before multiplying, as in the Windows release.
                // Rounding the two products separately can move a control
                // point by one 26.6 unit at the final integer conversion.
                __pointx = _mm_mul_ps(__dst213x, __u);
                __pointx = _mm_add_ps(__pointx, __dst3x);
                __pointx = _mm_mul_ps(__pointx, __v);
                __m128 __tmpx = _mm_mul_ps(__dst1x, __u);
                __pointx = _mm_add_ps(__pointx, __tmpx);

                __pointx = _mm_mul_ps(__pointx, __xsz);
                __pointx = _mm_add_ps(__pointx, __minx);

                // y
                __pointy = _mm_mul_ps(__dst213y, __u);
                __pointy = _mm_add_ps(__pointy, __dst3y);
                __pointy = _mm_mul_ps(__pointy, __v);
                __m128 __tmpy = _mm_mul_ps(__dst1y, __u);
                __pointy = _mm_add_ps(__pointy, __tmpy);

                __pointy = _mm_mul_ps(__pointy, __ysz);
                __pointy = _mm_add_ps(__pointy, __miny);
            }

            // randomize
            if(!scatter.empty())
            {
                const float* r = &scatter[12 * i]; // of the four points the first lies in the highest place
                __pointx = _mm_add_ps(__pointx, _mm_set_ps(r[0], r[3], r[6], r[9]));
                __pointy = _mm_add_ps(__pointy, _mm_set_ps(r[1], r[4], r[7], r[10]));
                __pointz = _mm_add_ps(__pointz, _mm_set_ps(r[2], r[5], r[8], r[11]));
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

            float xs[4], ys[4];
            _mm_storeu_ps(xs, __pointx);
            _mm_storeu_ps(ys, __pointy);
            const int count = i == mPathPointsD4 ? mPathPointsM4 : 4;
            for(int k = 0; k < count; ++k)
            {
                mpPathPoints[i*4+k].x = static_cast<LONG>(xs[3-k]);
                mpPathPoints[i*4+k].y = static_cast<LONG>(ys[3-k]);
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
            if(!scatter.empty())
            {
                x += scatter[3 * i];
                y += scatter[3 * i + 1];
                z += scatter[3 * i + 2];
            }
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
    m_pOpaqueBox->m_scalex = m_scalex;
    m_pOpaqueBox->m_scaley = m_scaley;
    m_pOpaqueBox->SetEye(m_eyex, m_eyey, m_par);

    return(!!m_pOpaqueBox);
}

// a size in eighths of a pixel, from the size at 100 percent. A function of its own, so that a width that is remembered, one
// that is measured and the size of a drawing are rounded by the same code wherever they are worked out
static __declspec(noinline) int ScaledSize(double percent, int size)
{
    return (int)(percent / 100 * size + 4) >> 3;
}

// CText

#ifndef VMOD_PORTABLE
// GDI can spend several milliseconds measuring a large CJK font for a
// Unicode width request, once for the safety probe and again at full size.
// Ask the selected font directly only for short, plain horizontal runs of
// BMP ideographs. Keep Unicode shaping and font linking for everything
// else, including a single missing glyph or a failed measurement.
namespace
{
    struct HanRun
    {
        WORD glyphs[64];

        // A fully covered Han string can still be reshaped by OpenType
        // (e.g. a private font's hani ligatures). Require readable 1.0
        // layout tables containing only vertical substitutions and no
        // positioning. Unknown, absent or larger tables use Unicode.
        static bool PlainLayout(HDC dc, DWORD table, bool substitutions)
        {
            BYTE header[10], count[2], records[6 * 16];
            if(GetFontData(dc, table, 0, header, sizeof(header)) != sizeof(header) ||
               memcmp(header, "\0\1\0\0", 4)) return false;
            const DWORD at = (header[6] << 8) | header[7]; // FeatureList
            if(at < sizeof(header) || GetFontData(dc, table, at, count, 2) != 2) return false;
            const DWORD n = (count[0] << 8) | count[1];
            if(!n) return true;
            if(!substitutions || n > sizeof(records) / 6 ||
               GetFontData(dc, table, at + 2, records, n * 6) != n * 6) return false;
            for(DWORD i = 0; i < n; ++i)
                if(memcmp(records + i * 6, "vert", 4)) return false;
            return true;
        }

        bool Map(HDC dc, const STSStyle& style, const CMyFont& font, const CStringW& text)
        {
            const int n = text.GetLength();
            if(!n || n > (int)_countof(glyphs) || style.fontSpacing ||
               font.m_lf.lfHeight / font.m_part <= vsfm::kPlainHeight ||
               font.m_lf.lfFaceName[0] == '@' || font.m_lf.lfCharSet == SYMBOL_CHARSET ||
               font.m_lf.lfOrientation || font.m_lf.lfEscapement ||
               font.m_lf.lfItalic || font.m_lf.lfUnderline || font.m_lf.lfStrikeOut)
                return false;
#ifdef _VSMOD
            if(style.mod_vert || style.mod_fontOrient) return false;
#endif
            for(int i = 0; i < n; ++i)
                if(text[i] < 0x4e00 || text[i] > 0x9fff) return false;
            if(!PlainLayout(dc, 'G' | ('S' << 8) | ('U' << 16) | ('B' << 24), true) ||
               !PlainLayout(dc, 'G' | ('P' << 8) | ('O' << 16) | ('S' << 24), false)) return false;
            if(GetGlyphIndicesW(dc, text, n, glyphs, GGI_MARK_NONEXISTING_GLYPHS) != (DWORD)n) return false;
            for(int i = 0; i < n; ++i)
                if(!glyphs[i] || glyphs[i] == 0xffff) return false;
            return true;
        }
    };
}

// whether the text has a letter wider than GDI can tell in the font's size. It then gives a folded width, and says nothing:
// a much smaller font knows
static bool HasTooWide(STSStyle& style, const CMyFont& font, const CStringW& s)
{
    const int n = s.GetLength();
    if(font.m_lf.lfHeight / font.m_part <= vsfm::kPlainHeight || !n || n > 8192) return false;
    CMyFont little(style, font.m_part * 8);
    std::vector<int> ends(n);
    int fit = 0;
    SIZE extent;
    const HFONT old = SelectFont(TextDC(), little);
    HanRun run;
    const bool measured = (run.Map(TextDC(), style, font, s) &&
                           GetTextExtentExPointI(TextDC(), run.glyphs, n, INT_MAX, &fit, ends.data(), &extent)) ||
                          GetTextExtentExPointW(TextDC(), s, n, INT_MAX, &fit, ends.data(), &extent);
    SelectFont(TextDC(), old);
    if(measured)
        for(int i = 0; i < n; i++)
            if((ends[i] - (i ? ends[i - 1] : 0)) * little.m_grow > vsfm::kMostTold * font.m_grow) return true;
    return false;
}

// Calls take(f) with the style's font selected into TextDC(), and where Windows does not give the text in that size, with a
// smaller one, whose letters are to be made larger by f.m_grow. False if the text never came
template<class F> static bool TakeText(STSStyle& style, const CMyFont& font, const CStringW& s, F take)
{
    if(font.m_lf.lfHeight > vsfm::kMostHeight) return false;
    std::unique_ptr<CMyFont> smaller;
    const CMyFont* f = &font;
    for(;;)
    {
        if(!HasTooWide(style, *f, s))
        {
            const HFONT old = SelectFont(TextDC(), (HFONT)f->m_hObject);
            const bool taken = take(*f);
            SelectFont(TextDC(), old);
            if(taken) return true;
        }
        if(f->m_part >= vsfm::kMostParts || f->m_lf.lfHeight / f->m_part < 1000 || s.GetLength() > 8192) break;
        smaller.reset(new CMyFont(style, f->m_part * 2));
        f = smaller.get();
    }
    NoteUnmeasured((HFONT)f->m_hObject, f->m_lf.lfHeight, s.GetLength());
    return false;
}

#endif

CText::CText(STSStyle& style, CStringW str, int ktype, int kstart, int kend, double scalex, double scaley,
             Measure* measure)
    : CWord(style, str, ktype, kstart, kend, scalex, scaley)
{
    if(m_str == L" ")
    {
        m_fWhiteSpaceChar = true;
    }

    if(Scene().text)
    {
        const auto run = Scene().text->Shape(m_style, m_str);
        const auto& path = *run;
        if(measure) *measure = {path.width, path.ascent, path.descent};
#ifdef VMOD_WEB_HELPERS
        if(measure) m_measuredPath=run;
#endif
        m_ascent = (int)(m_style.fontScaleY / 100 * path.ascent);
        m_descent = (int)(m_style.fontScaleY / 100 * path.descent);
        m_width = ScaledSize(m_style.fontScaleX, path.width);
        return;
    }
#ifndef VMOD_PORTABLE
    CMyFont font(m_style);
    m_ascent = (int)(m_style.fontScaleY / 100 * font.m_ascent);
    m_descent = (int)(m_style.fontScaleY / 100 * font.m_descent);

#ifdef _VSMOD
    const TextKey key = { font.m_lf, m_style.fontSpacing, std::wstring((LPCWSTR)m_str), m_style.mod_vert };
#else
    const TextKey key = { font.m_lf, m_style.fontSpacing, std::wstring((LPCWSTR)m_str), 0 };
#endif
    int cachedWidth;
    if(TextCacheWidth(key, cachedWidth))
    {
        if(measure) *measure = {cachedWidth, font.m_ascent, font.m_descent};
        m_width = ScaledSize(m_style.fontScaleX, cachedWidth);
        return;
    }

#ifdef _VSMOD // patch m007. symbol rotating
    double t = (double)m_style.mod_fontOrient * 3.1415926 / 1800;
#endif
    const bool taken = TakeText(m_style, font, m_str, [&](const CMyFont& f) -> bool
    {
        m_width = 0;
#ifdef _VSMOD
        if(m_style.mod_vert)
        {
            std::vector<vert::Part> parts;
            double width;
            if(vert::Place(TextDC(), m_style.mod_vert, m_str, m_str.GetLength(), m_style.fontSpacing, f.m_grow, parts, width))
            {
                m_width = (int)(width + 0.5);
                return true;
            }
        }
#endif
        if(m_style.fontSpacing || (long)GetVersion() < 0)
        {
            for(LPCWSTR s = m_str; *s; s++)
            {
                CSize extent;
                if(!GetTextExtentPoint32W(TextDC(), s, 1, &extent)) return false;
                extent.cx = vsfm::Grown(extent.cx, f.m_grow);
                extent.cy = vsfm::Grown(extent.cy, f.m_grow);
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
            HanRun run;
            const bool direct = run.Map(TextDC(), m_style, f, m_str) &&
                                GetTextExtentPointI(TextDC(), run.glyphs, m_str.GetLength(), &extent);
            if(!direct && !GetTextExtentPoint32W(TextDC(), m_str, wcslen(m_str), &extent)) return false;
            extent.cx = vsfm::Grown(extent.cx, f.m_grow);
            extent.cy = vsfm::Grown(extent.cy, f.m_grow);
#ifdef _VSMOD // patch m007. symbol rotating
            m_width += (int)(extent.cx * abs(cos(t)) + extent.cy * abs(sin(t)));
#else
            m_width += extent.cx;
#endif
        }
        return true;
    });
    if(!taken)
    {
        m_width = 0;
        return;
    }

    if(measure) *measure = {m_width, font.m_ascent, font.m_descent};
    TextCachePut(key, m_width, NULL, NULL, 0);
    m_width = ScaledSize(m_style.fontScaleX, m_width);
#endif
}

#ifdef _VSMOD
#ifdef VMOD_WEB_HELPERS
bool CText::PaintMeasuredPath()
{
    // Return the old allocation to this worker's two-slot pool, which
    // immediately services its own rasterization. No old pixel is used.
    m_retired.Reset();
    // TextLayout validated one complete run. Its changing scale and
    // rotation are applied after shaping. Never keep a purged font or
    // evicted shape alive. The shaper locks lookup on a cache miss.
    if(auto path=m_measuredPath.lock())
        return path->Copy(mpPathTypes,mpPathPoints,mPathPoints);
    return PaintPath(true);
}
#endif

#ifdef VMOD_WEB_HELPERS
void CText::Retired::Reset(void* block)
{
    if(p) vsfm::BigFree(p);
    p=block;
}
#endif

void CText::LayoutAgain(const Measure& size)
{
    // Preserve the original truncation and ScaledSize rounding. Even a
    // fixed scale can rotate about a moving origin. Never reuse an old
    // bitmap here, including after a failed path or interrupted render.
#ifdef VMOD_WEB_HELPERS
    m_retired.Reset(RetireTextBody());
#endif
    DiscardCoverage();
    Repath();
    m_fNoted = false;
    m_ascent = (int)(m_style.fontScaleY / 100 * size.ascent);
    m_descent = (int)(m_style.fontScaleY / 100 * size.descent);
    m_width = ScaledSize(m_style.fontScaleX, size.width);
}
#endif

CWord* CText::Copy()
{
    CWord* T = DNew CText(*this);
    return T;
}

bool CText::Append(CWord* w)
{
    return(dynamic_cast<CText*>(w) && CWord::Append(w));
}

#ifndef VMOD_PORTABLE
#ifdef _VSMOD
bool CText::CreateVerticalPath(const std::vector<vert::Part>& parts, const CMyFont& font)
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
        bare.reset(new CMyFont(style, font.m_part));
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
        whole = PartialEndPath(dc, 0, 0, p.stands && lines ? bare->m_grow : font.m_grow) && whole;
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
            const LONG y0 = vsfm::Grown(m.otmTextMetrics.tmAscent - (k ? m.otmsStrikeoutPosition : m.otmsUnderscorePosition), font.m_grow);
            const LONG y1 = y0 + vsfm::Grown((LONG)(k ? m.otmsStrikeoutSize : m.otmsUnderscoreSize), font.m_grow);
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

#endif
bool CText::CreatePath()
{
#ifdef VMOD_WEB_HELPERS
    m_retired.Reset();
#endif
    if(Scene().text)
    {
        const bool moving = m_motion && m_motion->Custom();
        const auto run = Scene().text->Shape(m_style, m_str, moving);
        const auto& path = *run;
        if(moving)
        {
            DiscardCoverage();
            if(!m_motion->Visible()) return false;
            if(!m_motion->Ready()) m_motion->Build(path);
            if(m_motion->Custom())
                return m_motion->Path(mpPathTypes,mpPathPoints,mPathPoints,m_scalex,m_scaley);
        }
        return path.Copy(mpPathTypes, mpPathPoints, mPathPoints);
    }
#ifdef VMOD_PORTABLE
    return false;
#else
    CMyFont font(m_style);

#ifdef _VSMOD
    if(m_motion && m_motion->Custom())
    {
        DiscardCoverage();
        if(!m_motion->Visible()) return false;
        if(!m_motion->Ready())
            TakeText(m_style, font, m_str, [&](const CMyFont& f)
            {
                return m_motion->Build(TextDC(),m_str,(int)m_style.fontSpacing,f.m_grow);
            });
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

    bool whole = true; // every outline came: Windows may be out of memory for one
    const bool taken = TakeText(m_style, font, m_str, [&](const CMyFont& f) -> bool
    {
        whole = true;
#ifdef _VSMOD
        std::vector<vert::Part> parts;
        double length;
        if(m_style.mod_vert && vert::Place(TextDC(), m_style.mod_vert, m_str, m_str.GetLength(), m_style.fontSpacing, f.m_grow, parts, length))
        {
            whole = CreateVerticalPath(parts, f);
            return true;
        }
#endif
        if(m_style.fontSpacing || (long)GetVersion() < 0)
        {
            bool bFirstPath = true;
            int width = 0;

            for(LPCWSTR s = m_str; *s; s++)
            {
                CSize extent;
                if(!GetTextExtentPoint32W(TextDC(), s, 1, &extent)) return false;

                PartialBeginPath(TextDC(), bFirstPath);
                bFirstPath = false;
                TextOutW(TextDC(), 0, 0, s, 1);
                whole = PartialEndPath(TextDC(), width, 0, f.m_grow) && whole;

                width += vsfm::Grown(extent.cx, f.m_grow) + (int)m_style.fontSpacing;
            }
        }
        else
        {
            CSize extent;
            HanRun run;
            const int n = m_str.GetLength();
            const bool direct = run.Map(TextDC(), m_style, f, m_str) &&
                                GetTextExtentPointI(TextDC(), run.glyphs, n, &extent);
            if(!direct && !GetTextExtentPoint32W(TextDC(), m_str, n, &extent)) return false;

            BeginPath(TextDC());
            if(!direct || !ExtTextOutW(TextDC(), 0, 0, ETO_GLYPH_INDEX, NULL, (LPCWSTR)run.glyphs, n, NULL))
                TextOutW(TextDC(), 0, 0, m_str, n);
            whole = EndPath(TextDC(), f.m_grow);
        }
        return true;
    });
    if(!taken) return(false);

    if(whole) TextCachePut(key, 0, mpPathTypes ? mpPathTypes : (const BYTE*)"", mpPathPoints, mPathPoints);

    return(true);
#endif
}

// CPolygon

CPolygon::CPolygon(STSStyle& style, CStringW str, int ktype, int kstart, int kend, double scalex, double scaley, int baseline, int divide)
    : CWord(style, str, ktype, kstart, kend, scalex, scaley)
    , m_divide(divide), m_baseline(baseline)
{
    // A valid polygon gets its metrics from the drawing, never from a
    // font. Preserve the old fallback height for an invalid path.
    if(!ParseStr())
    {
        if(Scene().text)
        {
            const auto run = Scene().text->Shape(m_style, CStringW());
            const auto& path = *run;
            m_ascent = (int)(m_style.fontScaleY / 100 * path.ascent);
            m_descent = (int)(m_style.fontScaleY / 100 * path.descent);
            return;
        }
#ifndef VMOD_PORTABLE
        CMyFont font(m_style);
        m_ascent = (int)(m_style.fontScaleY / 100 * font.m_ascent);
        m_descent = (int)(m_style.fontScaleY / 100 * font.m_descent);
#endif
    }
}

CPolygon::~CPolygon()
{
}

CWord* CPolygon::Copy()
{
    CWord* T = DNew CPolygon(m_style, m_str, m_ktype, m_kstart, m_kend, m_scalex, m_scaley, m_baseline, m_divide);
    T->SetEye(m_eyex, m_eyey, m_par);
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

    // A script pixel over the drawing divisor is only needed here.
    const double unitx=m_scalex/m_divide, unity=m_scaley/m_divide;
    for(i = 0; i < m_pathTypesOrg.GetCount(); i++)
    {
        m_pathPointsOrg[i].x = (int)(unitx * m_pathPointsOrg[i].x);
        m_pathPointsOrg[i].y = (int)(unity * m_pathPointsOrg[i].y);
        if(minx > m_pathPointsOrg[i].x) minx = m_pathPointsOrg[i].x;
        if(miny > m_pathPointsOrg[i].y) miny = m_pathPointsOrg[i].y;
        if(maxx < m_pathPointsOrg[i].x) maxx = m_pathPointsOrg[i].x;
        if(maxy < m_pathPointsOrg[i].y) maxy = m_pathPointsOrg[i].y;
    }

    m_width = max(maxx - minx, 0);
    m_ascent = max(maxy - miny, 0);

    int baseline = (int)(64 * unity * m_baseline);
    m_descent = baseline;
    m_ascent -= baseline;

    m_width = ScaledSize(m_style.fontScaleX, m_width);
    m_ascent = ScaledSize(m_style.fontScaleY, m_ascent);
    m_descent = ScaledSize(m_style.fontScaleY, m_descent);

    return(true);
}

#ifdef _VSMOD
void CPolygon::LayoutDrawing()
{
    // ParseStr already applied the script unit and the drawing divisor.
    // Reuse its exact integer bounds and the original final rounding.
    DiscardCoverage();
    Repath();
    m_fNoted=false;
    int x=INT_MAX,y=INT_MAX,r=-INT_MAX,b=-INT_MAX;
    for(size_t i=0;i<m_pathPointsOrg.GetCount();++i)
    {
        const auto& p=m_pathPointsOrg[i];
        if(x>p.x) x=p.x;
        if(y>p.y) y=p.y;
        if(r<p.x) r=p.x;
        if(b<p.y) b=p.y;
    }
    m_width=ScaledSize(m_style.fontScaleX,max(r-x,0));
    m_ascent=ScaledSize(m_style.fontScaleY,max(b-y,0));
    m_descent=0;
}
#endif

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

CClipper::CClipper(CStringW str, CSize size, double scalex, double scaley, bool inverse, int divide)
    : CPolygon(STSStyle(), str, 0, 0, 0, scalex, scaley, 0, divide)
{
    m_size = size;
    m_inverse = inverse;
    m_pAlphaMask = NULL;
}

// Wait for the rest of the line: \clipblur may come after the path, or in a \t.
void CClipper::MakeMask(double blur)
{
    const CSize size = m_size;
    if(m_pAlphaMask || size.cx <= 0 || size.cy <= 0 || (double)size.cx * size.cy > vsfm::kMostPixels) return;
    if(!(m_pAlphaMask = DNew BYTE[(size_t)size.cx * size.cy])) return;

    if(blur > 0)
    {
        // Blur the path's coverage in its own padded bitmap, before cropping or inverting it.
        m_style.outlineWidthX = m_style.outlineWidthY = 0;
        m_style.fGaussianBlurX = m_style.fGaussianBlurY = blur;
    }
    memset(m_pAlphaMask, 0, (size_t)size.cx * size.cy);

    Paint(CPoint(0, 0), CPoint(0, 0));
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

    CompleteRim();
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
    return(DNew CClipper(m_str, m_size, m_scalex, m_scaley, m_inverse, m_divide));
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

// where a word is painted without its shadow and its \jitter, for the line's corner at p: on the line's baseline, and by the
// spaces of \fsvp and \fshp (patch m001, vpatch v002)
CPoint CLine::PlaceOf(const CWord* w, CPoint p) const
{
    return CPoint((int)(p.x - w->m_style.mod_horizontalSpace), (int)(p.y - w->m_style.mod_verticalSpace + m_ascent - w->m_ascent));
}

CRect CLine::PaintShadow(SubPicDesc& spd, CRect& clipRect, BYTE* pAlphaMask, CPoint p, CPoint org, int time, int alpha, MOD_MOVEVC& mod_vc, REFERENCE_TIME rt)
{
    CRect bbox(0, 0, 0, 0);

    POSITION pos = GetHeadPosition();
    while(pos)
    {
        CWord* w = GetNext(pos);
        const CPoint jitter = w->JitterAt(rt); // patch m011. jitter
        w->m_anchor = PlaceOf(w, p) + jitter;

        if(w->m_fLineBreak) return(bbox); // should not happen since this class is just a line of text without any breaks

        if(w->m_style.shadowDepthX != 0 || w->m_style.shadowDepthY != 0)
        {
            // (the way of the shadow is added before the place is cut to whole eighths, so it is not PlaceOf's plus that way)
            const int x = (int)(p.x - w->m_style.mod_horizontalSpace + (int)(w->m_style.shadowDepthX + 0.5)) + jitter.x;
            const int y = (int)(p.y - w->m_style.mod_verticalSpace + m_ascent - w->m_ascent + (int)(w->m_style.shadowDepthY + 0.5)) + jitter.y;
            DWORD a = 0xff - w->m_style.alpha[3];
            if(alpha > 0) a = MulDiv(a, 0xff - alpha, 0xff);
            COLORREF shadow = revcolor(w->m_style.colors[3]) | (a << 24);
            DWORD sw[6] = {shadow, ~0u};

            // patch m010. png background
            // subpixel positioning
            w->m_style.mod_grad.subpixx = x & 7;
            w->m_style.mod_grad.subpixy = y & 7;
            w->m_style.mod_grad.fadalpha = alpha;
            w->Paint(CPoint(x, y), org);
            if(w->m_style.borderStyle == 0)
            {
                bbox |= w->Draw(spd, clipRect, pAlphaMask, x, y, sw,
                                w->m_ktype > 0 || !w->m_style.mod_grad.allAt(0, w->m_style.alpha[0], 0xff),
                                w->HasBorder(time), 3, w->m_style.mod_grad, mod_vc, w->m_style.mod_blendMode);
            }
            else if(w->m_style.borderStyle == 1 && w->m_pOpaqueBox)
            {
                bbox |= w->m_pOpaqueBox->Draw(spd, clipRect, pAlphaMask, x, y, sw, true, false, 3, w->m_style.mod_grad, mod_vc, w->m_style.mod_blendMode);
            }
        }

        p.x += w->m_width;
    }

    return(bbox);
}

CRect CLine::PaintOutline(SubPicDesc& spd, CRect& clipRect, BYTE* pAlphaMask, CPoint p, CPoint org, int time, int alpha, MOD_MOVEVC& mod_vc, REFERENCE_TIME rt)
{
    CRect bbox(0, 0, 0, 0);

    POSITION pos = GetHeadPosition();
    while(pos)
    {
        CWord* w = GetNext(pos);
        const CPoint jitter = w->JitterAt(rt); // patch m011. jitter
        w->m_anchor = PlaceOf(w, p) + jitter;

        if(w->m_fLineBreak) return(bbox); // should not happen since this class is just a line of text without any breaks

        if(w->HasBorder(time))
        {
            const int x = w->m_anchor.x, y = w->m_anchor.y;
            DWORD aoutline = w->m_style.alpha[2];
            if(alpha > 0) aoutline += MulDiv(alpha, 0xff - w->m_style.alpha[2], 0xff);
            COLORREF outline = revcolor(w->m_style.colors[2]) | ((0xff - aoutline) << 24);
            DWORD sw[6] = {outline, ~0u};

            // patch m010. png background
            // subpixel positioning
            w->m_style.mod_grad.subpixx = x & 7;
            w->m_style.mod_grad.subpixy = y & 7;
            w->m_style.mod_grad.fadalpha = alpha;

            w->Paint(CPoint(x, y), org);

            if(w->m_style.borderStyle == 0)
            {
                // what is see-through in a fill shows the video and not the border's colour
                const MOD_GRADIENT& g = w->m_style.mod_grad;
                const bool underBody = !alpha && g.allAt(0, w->m_style.alpha[0], 0) && g.allAt(1, w->m_style.alpha[1], 0) && !g.madeHoles();
                bbox |= w->Draw(spd, clipRect, pAlphaMask, x, y, sw, underBody, true, 2, w->m_style.mod_grad, mod_vc, w->m_style.mod_blendMode);
            }
            else if(w->m_style.borderStyle == 1 && w->m_pOpaqueBox)
            {
                bbox |= w->m_pOpaqueBox->Draw(spd, clipRect, pAlphaMask, x, y, sw, true, false, 2, w->m_style.mod_grad, mod_vc, w->m_style.mod_blendMode);
            }
        }

        p.x += w->m_width;
    }

    return(bbox);
}

CRect CLine::PaintBody(SubPicDesc& spd, CRect& clipRect, BYTE* pAlphaMask, CPoint p, CPoint org, int time, int alpha, MOD_MOVEVC& mod_vc, REFERENCE_TIME rt)
{
    CRect bbox(0, 0, 0, 0);

    POSITION pos = GetHeadPosition();
    while(pos)
    {
        CWord* w = GetNext(pos);
        const CPoint jitter = w->JitterAt(rt); // patch m011. jitter
        w->m_anchor = PlaceOf(w, p) + jitter;

        if(w->m_fLineBreak) return(bbox); // should not happen since this class is just a line of text without any breaks
        const int x = w->m_anchor.x, y = w->m_anchor.y;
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

        // patch m010. png background
        // subpixel positioning
        w->m_style.mod_grad.subpixx = x & 7;
        w->m_style.mod_grad.subpixy = y & 7;
        w->m_style.mod_grad.fadalpha = alpha;

        w->Paint(CPoint(x, y), org);

        // where the first colour ends and the second begins: left of everything until the syllable's time comes, so that
        // nothing of the first is seen (after Masaiki/xy-VSFilter@bf298eaa)
        sw[3] = time < w->m_kstart ? (DWORD)-0x1000000 : w->SungTo(t);

        bbox |= w->Draw(spd, clipRect, pAlphaMask, x, y, sw, true, false, 0, w->m_style.mod_grad, mod_vc, w->m_style.mod_blendMode);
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

// where one of its lines begins, for the place org that the alignment names
int CSubtitle::LeftOf(const CLine* l, CPoint org) const
{
    return (m_scrAlignment % 3) == 1 ? org.x
           : (m_scrAlignment % 3) == 0 ? org.x - l->m_width
           :                             org.x - (l->m_width / 2);
}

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
            const CRect clip = m_clip;
            FeatherAxis(m_feather->x, size.cx, clip.left, clip.right, f);
            FeatherAxis(m_feather->y, size.cy, clip.top, clip.bottom, f);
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
            m_pClipper = DNew CClipper(str, size, 1, 1, false);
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
            m_pClipper = DNew CClipper(str, size, 1, 1, false);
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
    PlaceBox(size, marginRect, spaceNeeded);
}

void CSubtitle::PlaceBox(CSize size, CRect marginRect, CSize spaceNeeded)
{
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

#ifdef VMOD_PORTABLE
CRenderedTextSubtitle::CRenderedTextSubtitle()
    : m_doOverrideStyle(false), m_pStyleOverride(nullptr)
#else
TextRenderer CRenderedTextSubtitle::s_renderer = TextRenderer::VSFilterMod;
bool CRenderedTextSubtitle::s_useGpu = false;

CRenderedTextSubtitle::CRenderedTextSubtitle(CCritSec* pLock, STSStyle *styleOverride, bool doOverride)
    : ISubPicProviderImpl(pLock), m_doOverrideStyle(doOverride), m_pStyleOverride(styleOverride)
#endif
{
    m_size = CSize(0, 0);
    m_videoSize = CSize(0, 0);
    m_hdrPass = 0;
    m_share = false;
    m_late = false;
    m_read = false;
    m_blank = false;
    m_frames = 0;

    m_scene = new RenderScene();
#ifdef VMOD_PORTABLE
    m_useAssText = true;
    m_scene->text.reset(new vsfm::AssText(*this));
#else
    m_gpu = false;
    SetRenderer(s_renderer);
    UseGpu(s_useGpu);
#endif
    InitializeSRWLock(&m_renderLock);
}

CRenderedTextSubtitle::~CRenderedTextSubtitle()
{
    Deinit();

#ifndef VMOD_PORTABLE
    delete m_libass;
#endif
    delete m_scene;
}

#ifdef VMOD_PORTABLE
void CRenderedTextSubtitle::SetGpu(const std::shared_ptr<vmod::Gpu>& gpu)
{
    m_scene->gpu=gpu;
    Deinit();
}

void CRenderedTextSubtitle::FontsChanged()
{
    m_scene->text->Clear();
    OnChanged();
}

bool CRenderedTextSubtitle::MissingFont() const { return m_scene->text->missing; }
#else
void CRenderedTextSubtitle::SetRenderer(TextRenderer renderer)
{
    m_useAssText = renderer == TextRenderer::LibassVmod;
    if(m_useAssText && !m_scene->text) m_scene->text.reset(new vsfm::AssText(*this));
    if(!m_useAssText) m_scene->text.reset();
#ifdef VMOD_ACCEL
    if(!m_useAssText) m_scene->gpu.reset();
    else if(!m_scene->gpu) m_scene->gpu=vmod::hostGpu();
#endif
    const bool plain = renderer == TextRenderer::Libass;
    if(plain == (m_libass != nullptr)) return;
    delete m_libass;
    m_libass = nullptr;
    if(plain) m_libass = new CLibassRenderer();
}

void CRenderedTextSubtitle::UseGpu(bool use, bool anew)
{
    if(m_gpu == use && !anew) return;
    m_gpu = use;
#if VSFM_NATIVE_GPU
    m_dynamic.reset(); // the device for particles is in it
    m_scene->nativeGpu.Allow(use);
    m_scene->glass.Allow(use);
    m_scene->formulas.Allow(use);
    m_scene->canvas.Allow(use);
#endif
}
#endif

void CRenderedTextSubtitle::OnOpened()
{
#ifndef VMOD_PORTABLE
    if(m_libass && m_exttype == EXTSSA && m_mode == TIME) m_libass->SetFile(m_path, GetCount());
#endif
}

void CRenderedTextSubtitle::Copy(CSimpleTextSubtitle& sts)
{
    CSimpleTextSubtitle::Copy(sts);

    m_size = CSize(0, 0);

    if(CRenderedTextSubtitle* pRTS = dynamic_cast<CRenderedTextSubtitle*>(&sts))
    {
        m_size = pRTS->m_size;
#ifndef VMOD_PORTABLE
        SetRenderer(pRTS->m_libass ? TextRenderer::Libass :
                    pRTS->m_useAssText ? TextRenderer::LibassVmod : TextRenderer::VSFilterMod);
        UseGpu(pRTS->m_gpu);
#endif
    }
#ifndef VMOD_PORTABLE
    if(m_libass) m_libass->Clear(); // its styles and lines are the copied ones
#endif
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
    if(m_scene->text) m_scene->text->Clear();
#ifndef VMOD_PORTABLE
    if(m_libass) m_libass->Clear();
#endif
    CSimpleTextSubtitle::Empty();
}

void CRenderedTextSubtitle::OnChanged()
{
    CSimpleTextSubtitle::OnChanged();
#ifndef VMOD_PORTABLE
    if(m_libass) m_libass->Changed(GetCount());
#endif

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
    m_particles.reset();
    m_dynamic.reset();
#endif

    m_sla.Empty();
}

void CRenderedTextSubtitle::SetVideoSize(CSize video)
{
    if(video.cx <= 0 || video.cy <= 0) video = CSize(0, 0);
    if(video == m_videoSize) return;
    m_videoSize = video;
    Deinit(); // lines laid out before have the old size in them
}

void CRenderedTextSubtitle::BlurScale(double& x, double& y) const
{
    x = m_videoSize.cx > 0 ? m_size.cx / (m_videoSize.cx * 8.0) : 1;
    y = m_videoSize.cy > 0 ? m_size.cy / (m_videoSize.cy * 8.0) : 1;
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
#ifdef _VSMOD
    m_particles.reset();
    m_dynamic.reset();
#endif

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

// A syllable may have no length, as with \k0 or behind a \kt. Its first word still changes at its own time, and not with the
// word before. (from Masaiki's VSFilterMod, df21ee52)
void CRenderedTextSubtitle::AddWord(CSubtitle* sub, CWord* w)
{
    if(!w) return;
    w->m_opensSyllable = m_syllableOpened;
    m_syllableOpened = false;
    sub->m_words.AddTail(w);
    m_kstart = m_kend;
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
            CText::Measure* size = nullptr;
#ifdef _VSMOD
            if(sub->m_textLayout && i == 0 && j == len) size = &sub->m_textLayout->size;
#endif
            AddWord(sub, DNew CText(style, str.Mid(i, j - i), m_ktype, m_kstart, m_kend,
                                    sub->m_scalex, sub->m_scaley, size));
        }

        if(c == '\n')
        {
            AddWord(sub, DNew CText(style, CStringW(), m_ktype, m_kstart, m_kend, sub->m_scalex, sub->m_scaley));
        }
        else if(c == ' ' || c == '\x00A0')
        {
            AddWord(sub, DNew CText(style, CStringW(c), m_ktype, m_kstart, m_kend, sub->m_scalex, sub->m_scaley));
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

    AddWord(sub, DNew CPolygon(style, str, m_ktype, m_kstart, m_kend, sub->m_scalex, sub->m_scaley, m_polygonBaselineOffset, DrawingScale(m_nPolygon)));
}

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
// the script again) is another text and is split afresh. What the tags do (their values, \t) is worked out
// each time as before. (The idea is from the parse caching in bLightZP's fork of xy-VSFilter.)
using namespace vsfm::tags;

namespace
{
struct SSATagSplit
{
    TagId id = Tag_none;
    std::vector<CStringW> params; // the bracket's parameters, then what was cut off the name
    bool made = false;            // a tag of the script's own, \~name~tag(...)
    bool full = false;            // written in full, \~vmoe~tag(...): a parameter left empty is there and not given
    bool tilde = false;           // \t: a tag written \~name~tag(...) is among its tags, which may be its curve
    CStringA own;                 // made: its name in single bytes, "~name~tag"; empty where it has other letters than ASCII
    CStringA curve;               // \~vmoe~curve(formula): the formula; empty where it cannot be one
    const vsfm::made::Preset* preset = nullptr;
};

const wchar_t kFullForm[] = L"~vmoe~";
const int kFullFormLen = _countof(kFullForm) - 1;

struct SSATagBlock
{
    CStringW text;
    std::vector<SSATagSplit> tags;
};

// a tag's number
static double TagNumber(LPCWSTR s)
{
    // Decimal integers of up to eight digits are exact and already
    // inside Bounded's limits. Keep signs (including -0), decimal
    // points, exponents and trailing syntax on the original parser.
    if(s && *s>=L'0' && *s<=L'9')
    {
        unsigned n=0;
        LPCWSTR q=s;
        do { n=10*n+unsigned(*q++-L'0'); }
        while(q-s<8 && *q>=L'0' && *q<=L'9');
        if(!*q) return double(n);
    }
    return vsfm::Bounded(wcstod(s, NULL));
}

// where an edge of a box \clip lies in the video. The product comes first: a division that is rounded before it can put an
// edge that lies on a pixel into the one before it (from Masaiki's VSFilterMod, ce542141 and 32e5327a)
#pragma float_control(precise, on, push)
static __declspec(noinline) double ScaledEdge(double n, int extent, int resolution)
{
    return n * extent / resolution;
}
#pragma float_control(pop)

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

        // \~vmoe~tag(...), the full form of this filter's tags: other renderers pass over it, where they may read the
        // short names as other tags (\rays as \r). Its name is compared whole, and it always has its brackets
        const bool vmoe = StartsWith(cmd, kFullForm), brackets = src[j] == '(';
        if(vmoe) cmd = cmd.Mid(kFullFormLen).Trim();
        TagId id = Named(cmd);
        const unsigned flags = Table()[id].flags;

        // Presets have a fixed positional list and require brackets
        if(const auto* preset = vsfm::made::FindPreset(id))
        {
            if(!brackets) continue;
            const int first = ++j;
            while(src[j] && src[j] != ')' && src[j] != '\\') j++;
            if(src[j] != ')') continue;
            SSATagSplit t;
            t.id = id;
            t.preset = preset;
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
            if(id == Tag_tail)
            {
                // A shorthand that only updates the pointer on an existing plate.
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
            if(t.params.size() <= preset->tag.params.size()) out.push_back(t);
            continue;
        }

        const bool full = vmoe || id == Tag_stagger; // (whose short form keeps the values left empty as well)
        // a tag of the script's own looks the same as the full form, with another name before the second tilde
        const bool made = !full && brackets && cmd[0] == L'~' && cmd.Find(L'~', 1) > 1;
        const bool pairs = (flags & Pairs) != 0;
        if(pairs && !brackets) continue;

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
            if((flags & Closed) && src[j] != ')') continue;
            if((flags & Single) && wmemchr(src + p0, ',', j - p0)) continue;
            CStringW param(src + p0, j - p0);
            param.Trim();

            // Keep missing widths/colours: only an empty list resets the extra borders.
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
        t.full = full;
        t.made = made;
        if(made)
        {
            bool ascii = true;
            for(int k = 0; k < cmd.GetLength() && ascii; k++) ascii = cmd[k] < 0x80;
            if(ascii) t.own = CStringA(cmd);
        }
        else if(full)
        {
            if(!brackets || !(flags & Full)) continue;
        }
        else
        {
            const TagRow& row = Beginning(cmd);
            if(row.value == Gone) continue;
            const CStringW behind = cmd.Mid(row.length);
            // what is in brackets alone has nothing between its name and them
            id = row.value == Brackets && !behind.IsEmpty() ? Tag_none : row.id;
            if(row.value == Behind) params.Add(behind);
            else if(row.value == Hex) params.Add(CStringW(behind).Trim(L"&H"));
            else if(row.value == Given && !behind.IsEmpty()) params.Add(behind);
        }

        t.id = id;
        t.tilde = id == Tag_t && params.GetCount() > 0 && params[params.GetCount() - 1].Find(L"\\~") >= 0;
        if(id == Tag_curve)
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
        bytes += sizeof(SSATagSplit) + 32 + t.own.GetLength();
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

// The way of a tag that goes from one place to another: effect is EF_MOVE (the line), EF_ORG or EF_VECTCLP
static vsfm::made::Move WayOf(const CSubtitle* s, int effect, int delay, double start)
{
    using vsfm::made::Move;
    Move m = { false, 0, 0, 0, 0, 0, 0 };
    const int unit = effect == EF_VECTCLP ? 1 : 8; // a clip goes in whole pixels, the others in eighths
    m.start = start;
    m.dur = delay;
    m.ux = unit * s->m_scalex;
    m.uy = unit * s->m_scaley;
    const Effect* const e = s->m_effects[effect];
    if(!e) return m;
    m.moving = true;
    m.t1 = min(e->t[0], e->t[1]);
    m.t2 = max(e->t[0], e->t[1]);
    if(m.t1 <= 0 && m.t2 <= 0) m.t1 = 0, m.t2 = delay; // no times given: all the line long
    const int* const p = effect == EF_MOVE ? e->param + 1 : e->param;
    m.x1 = p[0], m.y1 = p[1], m.x2 = p[2], m.y2 = p[3];
    if(effect == EF_MOVE) m.kind = (Move::Kind)e->param[0];
    if(m.kind != Move::Straight) m.x3 = p[4], m.y3 = p[5];
    if(m.kind == Move::Round || m.kind == Move::Spline4) m.x4 = p[6], m.y4 = p[7];
    if(e->curve)
    {
        m.curve = e->curve;
        m.curveValue.assign(e->curveValue, e->curveValue + e->curve->params.size() * 4);
    }
    // \org and \movevc stay at their first place where both times are the same; a \move goes to its last
    else if(effect != EF_MOVE && m.t1 == m.t2) m.x2 = m.x1, m.y2 = m.y1;
    return m;
}

// the line's \move, for the sims of its tags, which do not follow the other moves
static vsfm::made::Move MoveOf(const CSubtitle* s, int delay, double start)
{
    vsfm::made::Move m = WayOf(s, EF_MOVE, delay, start);
    if(m.kind != vsfm::made::Move::Straight) m.moving = false;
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
    if(!t.made || !made || t.own.IsEmpty()) return false;
    const std::shared_ptr<const Tag> tag = made->Share((LPCSTR)t.own + 1); // after its first tilde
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

#ifdef _VSMOD
// A transform may change these values after its field was declared. None
// affects glyph geometry. Keep all corner data, including gradient alpha.
static unsigned PaintField(TagId id)
{
    if(id == Tag_bloom) return 1u<<8;
    if(id == Tag_rays) return 1u<<9;
    if(id >= Tag_1vc && id <= Tag_4vc) return 16u << (id - Tag_1vc);
    if(id >= Tag_1va && id <= Tag_4va) return 16u << (id - Tag_1va);
    return id >= Tag_1noise && id <= Tag_4noise ? 1u << (id - Tag_1noise) : 0;
}

// Be conservative: one override block, one finished word and no per-frame
// changes except to paint. A later static colour supersedes a
// transform, so only allow those before the first transform.
static bool Repaintable(const SSATagBlock& block)
{
    auto has = [](TagId id, unsigned flag) { return (Table()[id].flags & flag) != 0; };
    unsigned fields = 0;
    bool vectorClip = false;
    bool animated = false;
    for(const SSATagSplit& tag : block.tags)
    {
        const TagId id = tag.id;
        if(!animated && (id == Tag_clip || id == Tag_iclip))
        {
            if(tag.params.size() != 4) vectorClip = true;
            continue;
        }
        // Built-in paint fields have the same normalized command name
        // in both spellings. The original parameters are replayed below.
        // A tilde on a transform can be just a long name. The inner
        // allowlist below still rules out curves and user-defined effects.
        if(tag.made || (tag.full && !PaintField(id))) return false;
        if(id == Tag_t)
        {
            if(tag.params.empty() || tag.params.size() > 4) return false;
            const auto inner = GetSSATagBlock(tag.params.back());
            if(inner->tags.empty()) return false;
            for(const SSATagSplit& t : inner->tags)
            {
                if(!vectorClip && (t.id == Tag_clip || t.id == Tag_iclip) && t.params.size() == 4) continue;
                if(t.made || t.tilde || (t.full && !PaintField(t.id))) return false;
                if((fields & PaintField(t.id)) && !t.params.empty()) continue;
                if(!has(t.id, Paint) || t.params.size() != 1 ||
                   t.params[0].IsEmpty() || t.params[0].Find(L'@') >= 0) return false;
            }
            animated = true;
        }
        else if(!animated && PaintField(id) && !tag.params.empty()) fields |= PaintField(id);
        else if(!has(id, animated ? Still : Still | Paint)) return false;
    }
    return animated || fields != 0;
}

// A fixed drawing or a fixed Gaussian can survive an animated opacity.
// Keep only one explicit global or primary alpha pulse. ReadCurve and ParseSSATag
// still evaluate the transform from its original channels on every seek.
static bool PulseReplayable(const SSATagBlock& block, bool allowText)
{
    bool curvedMove = false;
    bool afterMove = false, way = false, alpha = false, pulse = false, blur = false, drawing = false;
    TagId field = Tag_alpha;
    for(const SSATagSplit& tag : block.tags)
    {
        if(tag.made || tag.preset) return false;
        if(tag.id == Tag_curve)
        {
            if(!afterMove || !tag.full || tag.curve.IsEmpty()) return false;
            curvedMove = true;
            afterMove = false;
            continue;
        }
        if(tag.full || (pulse && tag.id != Tag_blur)) return false;
        afterMove = tag.id == Tag_move;
        switch(tag.id)
        {
        case Tag_move: case Tag_pos:
            if(way || (afterMove ? tag.params.size()!=4 && tag.params.size()!=6 : tag.params.size()!=2))
                return false;
            way = true;
            break;
        case Tag_an: case Tag_fs: case Tag_fn: case Tag_p: case Tag_c: case Tag_1c:
            if(tag.params.size()!=1 || tag.params[0].IsEmpty()) return false;
            if(tag.id == Tag_p) { drawing = tag.params[0] == L"1"; allowText = false; }
            break;
        case Tag_blur:
            if(blur || tag.params.size()!=1 || tag.params[0].IsEmpty()) return false;
            blur = true;
            break;
        case Tag_alpha: case Tag_1a:
            if(alpha || tag.params.size()!=1 || tag.params[0].IsEmpty()) return false;
            field = tag.id;
            alpha = true;
            break;
        case Tag_t:
        {
            if(!way || !alpha || !tag.tilde || tag.params.empty() || tag.params.size()>4) return false;
            const auto inner = GetSSATagBlock(tag.params.back());
            if(inner->tags.size()!=2) return false;
            const auto& a = inner->tags.front();
            const auto& f = inner->tags.back();
            if(a.id!=field || a.made || a.preset || a.full || a.params.size()!=1 ||
               a.params[0].IsEmpty() || f.id!=Tag_curve || f.made || f.preset || !f.full ||
               f.curve.IsEmpty()) return false;
            pulse = true;
            break;
        }
        default: return false;
        }
    }
    // A movement curve changes placement, not the glyph outlines.
    // The same single-word, paint and odd-height checks below still
    // apply, and every placement uses the current line and absolute time.
    return pulse && (blur || drawing || (allowText && curvedMove && field==Tag_1a));
}

#ifndef VSFM_DISABLE_CLIP_REPLAY
// A narrower kind of repaint. Every transform changes one rectangle,
// optionally following its own inline curve. A move or fade retains its
// separate curve in the effect. Static colours may follow a transform
// because the inner commands never touch the paint.
static bool ClipReplayable(const SSATagBlock& block)
{
    bool animated = false, afterWay = false;
    for(const SSATagSplit& tag : block.tags)
    {
        if(tag.made || tag.preset) return false;
        const TagId id = tag.id;
        if(id == Tag_curve)
        {
            if(!afterWay || !tag.full || tag.curve.IsEmpty()) return false;
            afterWay = false;
            continue;
        }
        if(tag.full) return false;
        afterWay = id == Tag_move || id == Tag_fad || id == Tag_fade;
        if(id == Tag_clip || id == Tag_iclip)
        {
            if(animated || tag.params.size() != 4) return false;
            continue;
        }
        if(id != Tag_t)
        {
            if(!(Table()[id].flags & (Still | Paint))) return false;
            continue;
        }
        if(tag.params.empty() || tag.params.size() > 4) return false;
        const auto inner = GetSSATagBlock(tag.params.back());
        bool clip = false, curve = false;
        for(const SSATagSplit& t : inner->tags)
        {
            if(t.made || t.preset) return false;
            if(!clip && !t.full && (t.id == Tag_clip || t.id == Tag_iclip) && t.params.size() == 4)
                clip = true;
            else if(!curve && t.id == Tag_curve && t.full && !t.curve.IsEmpty())
                curve = true;
            else return false;
        }
        if(!clip) return false;
        animated = true;
    }
    return animated;
}
#endif

#ifndef VSFM_DISABLE_TEXT_LAYOUT
// Only a static prefix, an explicit position and up to two transforms
// at the end. Move curves are already evaluated by PlaceLine.
static bool TextLayoutBlock(const SSATagBlock& block)
{
    bool positioned = false, afterMove = false;
    int steps = 0;
    for(const auto& tag : block.tags)
    {
        if(tag.made || tag.preset) return false;
        if(afterMove && tag.id == Tag_curve && tag.full && !tag.curve.IsEmpty())
        {
            afterMove = false;
            continue;
        }
        if(tag.full || (steps && tag.id != Tag_t)) return false;
        afterMove = tag.id == Tag_move;
        switch(tag.id)
        {
        case Tag_pos: case Tag_move:
            if(positioned || (afterMove ? tag.params.size()!=4 && tag.params.size()!=6 : tag.params.size()!=2))
                return false;
            positioned = true;
            break;
        case Tag_org:
            if(tag.params.size()!=2) return false;
            break;
        case Tag_an: case Tag_fn: case Tag_fs: case Tag_fsp: case Tag_b: case Tag_i:
        case Tag_1c: case Tag_c: case Tag_1a: case Tag_alpha:
        case Tag_fscx: case Tag_fscy: case Tag_frz: case Tag_fr: case Tag_fax: case Tag_fay:
        case Tag_bord: case Tag_shad:
            if(tag.params.size()!=1 || tag.params[0].IsEmpty()) return false;
            break;
        case Tag_t:
            if(!positioned || ++steps>2 || tag.params.empty() || tag.params.size()>4 ||
               tag.params.back().GetLength()>256) return false;
            break;
        default: return false;
        }
    }
    return steps != 0;
}

static bool TextLayoutStep(CSubtitle::TextLayout::Step& step, const CStringW& tags)
{
    using Step = CSubtitle::TextLayout::Step;
    const auto inner = GetSSATagBlock(tags);
    bool curve = false;
    for(const auto& field : inner->tags)
    {
        if(field.made || field.preset) return false;
        if(field.id == Tag_curve)
        {
            if(curve || !field.full || field.curve.IsEmpty() || !step.curve || !step.curve->params.empty())
                return false;
            curve = true;
            continue;
        }
        if(field.full || field.params.size()!=1 || field.params[0].IsEmpty()) return false;
        const auto& p = field.params[0];
        unsigned bit;
        switch(field.id)
        {
        case Tag_fscx: bit=Step::ScaleX; step.x=TagNumber(p); break;
        case Tag_fscy: bit=Step::ScaleY; step.y=TagNumber(p); break;
        case Tag_frz: case Tag_fr: bit=Step::Rotation; step.z=TagNumber(p); break;
        case Tag_1a: bit=Step::Alpha; step.alpha=BYTE(wcstol(p,nullptr,16)&255); break;
        default: return false;
        }
        if(step.fields & bit) return false;
        step.fields |= bit;
    }
    return curve == bool(step.curve) && step.fields;
}
#endif

// Progress is clamped outside a transform or move. Formulas that can
// still change there (e.g. references to t or now) must run each frame.
static bool ProgressCurve(const SSATagSplit& tag)
{
    return tag.id == Tag_curve && tag.full && !tag.curve.IsEmpty() &&
           strspn((LPCSTR)tag.curve, "p0123456789.+-*/^() <>?:") == (size_t)tag.curve.GetLength();
}

// A word moving along a curve can outlive its last scale or rotation.
// NoteTransform has checked the transform times. Only their clamped p
// may determine layout. The move (including x/y assignments) and fade
// are still evaluated by PlaceLine, even when seeking backwards.
static bool MovingLayoutAtRest(CSubtitle* sub, const CStringW& str)
{
#ifdef VSFM_DISABLE_MOVING_LAYOUT
    return false;
#else
    const Effect* way = sub->m_effects[EF_MOVE];
    if(sub->stableFrom <= 0 || sub->stableUntil != INT_MAX || !way || !way->curve ||
       sub->m_repaint || sub->m_layers || sub->m_stagger || sub->m_pClipper || sub->m_rectClip ||
       sub->m_clipInverse || sub->m_effects[EF_ORG] || sub->m_fOccl ||
       sub->blur.mode != CSubtitle::LineBlur::Off || sub->m_rect.Height() <= 0 ||
       str.IsEmpty() || str[0] != L'{' || str.Find(L'{', 1) >= 0) return false;
    const CWord* word = sub->GetHead()->GetHead();
    const STSStyle& st = word->m_style;
    const MOD_GRADIENT& g = st.mod_grad;
    if(word->m_fLineBreak || word->m_ktype || word->m_kstart || st.shadowDepthX || st.shadowDepthY ||
       st.mod_horizontalSpace || st.mod_verticalSpace || st.fontAngleX || st.fontAngleY ||
       st.borderStyle || st.mod_blendMode != BLEND_NORMAL || st.mod_jitter.enabled ||
       g.dither || g.maskOn || g.borders || g.mode[0] || g.mode[1] || g.mode[2] || g.mode[3] ||
       g.raysK || g.made || word->mLit.on || word->mLit.castOnly) return false;

    const int close = str.Find(L'}');
    if(close <= 1 || str.Find(L'\\', close + 1) >= 0 || str.Find(L'<', close + 1) >= 0) return false;
    const auto block = GetSSATagBlock(str.Mid(1, close - 1));
    bool moved = false, afterMove = false, placed = false, faded = false, transformed = false;
    for(const SSATagSplit& tag : block->tags)
    {
        if(tag.made || tag.preset) return false;
        if(afterMove)
        {
            if(tag.id != Tag_curve || !tag.full || tag.curve.IsEmpty()) return false;
            afterMove = false;
            placed = true;
            continue;
        }
        if(tag.full) return false;
        const size_t n = tag.params.size();
        switch(tag.id)
        {
        case Tag_an: case Tag_fs: case Tag_fscx: case Tag_fscy: case Tag_frz: case Tag_embolden:
        case Tag_bord: case Tag_c: case Tag_1c: case Tag_3c: case Tag_1a: case Tag_3a:
            if(n != 1) return false;
            break;
        case Tag_fad:
            if(faded || n != 2) return false;
            faded = true;
            break;
        case Tag_move:
            if(moved || n != 6) return false;
            moved = afterMove = true;
            break;
        case Tag_t:
        {
            if(n != 3) return false;
            const auto inner = GetSSATagBlock(tag.params.back());
            bool change = false, curve = false;
            for(const SSATagSplit& t : inner->tags)
            {
                if(t.made || t.preset) return false;
                if(!t.full && (t.id == Tag_fscx || t.id == Tag_fscy || t.id == Tag_frz) &&
                   t.params.size() == 1)
                    change = true;
                else if(!curve && ProgressCurve(t))
                    curve = true;
                else return false;
            }
            if(!change) return false;
            transformed = true;
            break;
        }
        default: return false;
        }
    }
    return placed && transformed;
#endif
}

// LeftOf subtracts a fixed width from org.x. Vertically a centred line
// of odd height has an extra eighth in org.y - top on one side of zero:
// CenterPoint divides 2*y - 1 by two, truncating towards zero. Check
// the actual curved position, not its endpoints.
static signed char CentreSide(const CSubtitle* sub, int y, int videoTop)
{
    return (long long)y + (sub->m_relativeTo == 1 ? videoTop : 0) > 0 ? 1 : -1;
}

// A single clipped word or positioned group drawing can keep its layout
// between scale or fixed-origin rotation transforms. The normal parser has already intersected
// their inactive intervals. Also require the position to be at rest,
// since even a rounded centre can change the cached shape on a move.
static bool TransformAtRest(CSubtitle* sub, const CStringW& str, int time)
{
    const Effect* way = sub->m_effects[EF_MOVE];
    if(!way || sub->m_repaint || sub->m_layers || sub->m_stagger || sub->m_pClipper || sub->m_clipInverse ||
       sub->GetHead()->GetHead()->m_ktype || sub->blur.mode != CSubtitle::LineBlur::Off ||
       (!sub->m_rectClip && str.Find(L"\\group(") < 0) ||
       str.IsEmpty() || str[0] != L'{' || str.Find(L'{', 1) >= 0) return false;
    const int close = str.Find(L'}');
    if(close <= 1 || str.Find(L'\\', close + 1) >= 0 || str.Find(L'<', close + 1) >= 0) return false;
    const auto block = GetSSATagBlock(str.Mid(1, close - 1));
    bool positioned = false, moved = false, afterMove = false, transformed = false, origin = false;
    bool drawing = false, grouped = false, clipped = false, faded = false;
    for(const SSATagSplit& tag : block->tags)
    {
        if(tag.made || tag.preset) return false;
        if(afterMove && ProgressCurve(tag))
        {
            afterMove = false;
            continue;
        }
        afterMove = false;
        if(tag.full) return false;
        const size_t n = tag.params.size();
        switch(tag.id)
        {
        case Tag_an: case Tag_fs: case Tag_c: case Tag_1c: case Tag_fscx: case Tag_fscy:
            if(n != 1) return false;
            break;
        case Tag_fad:
            if(faded || n != 2) return false;
            faded = true;
            break;
        case Tag_p:
            if(drawing || n != 1 || tag.params[0] != L"1") return false;
            drawing = true;
            break;
        case Tag_group:
            // Group membership and layer order are read afresh by FrameDraw.
            if(grouped || n != 2 || tag.params[0].IsEmpty() || tag.params[1] != L"hide") return false;
            grouped = true;
            break;
        case Tag_org:
            if(origin || !drawing || !grouped || !positioned || moved || n != 2 || !sub->m_effects[EF_ORG]) return false;
            origin = true;
            break;
        case Tag_frz:
            if(!origin || n != 1) return false;
            break;
        case Tag_pos:
            if(positioned || n != 2) return false;
            positioned = true;
            break;
        case Tag_move:
            if(positioned || n != 6) return false;
            sub->NoteTransform(time, way->t[0], way->t[1]);
            if(sub->stableUntil < 0) return false;
            positioned = moved = afterMove = true;
            break;
        case Tag_clip:
            if(clipped || !sub->m_rectClip || n != 4) return false;
            clipped = true;
            break;
        case Tag_t:
        {
            if(n != 3) return false;
            const auto inner = GetSSATagBlock(tag.params.back());
            bool change = false, clip = false, curve = false;
            for(const SSATagSplit& t : inner->tags)
            {
                if(t.made || t.preset) return false;
                if(!t.full && (t.id == Tag_fscx || t.id == Tag_fscy || (origin && t.id == Tag_frz)) &&
                   t.params.size() == 1)
                    change = true;
                else if(!t.full && clipped && !clip && t.id == Tag_clip && t.params.size() == 4)
                    clip = true;
                else if(!curve && ProgressCurve(t))
                    curve = true;
                else return false;
            }
            if(!change) return false;
            transformed = true;
            break;
        }
        default: return false;
        }
    }
    return positioned && transformed && (drawing ? grouped && !moved && !clipped : clipped && !grouped);
}

// A group can appear or disappear while this line is present. Keep
// m_fAnimated for placement and redraw, but retain the word's own shape.
// PieceDraw::Clip looks up this frame's group on every draw. A horizontal
// move and its optional curve, like a fade, are evaluated by PlaceLine.
static bool PlainMatteWord(CSubtitle* sub, const CStringW& str)
{
    const CWord* word = sub->GetHead()->GetHead();
    const STSStyle& st = word->m_style;
    const MOD_GRADIENT& g = st.mod_grad;
    if(g.maskOn != 2 || g.matteChan != 0 || g.matteCard || word->m_ktype || word->m_fLineBreak ||
       st.fontAngleX || st.fontAngleY || st.fontAngleZ || st.shadowDepthX || st.shadowDepthY ||
       st.borderStyle || st.mod_blendMode != BLEND_NORMAL || st.mod_jitter.enabled ||
       sub->m_repaint || sub->m_layers || sub->m_stagger || sub->m_pClipper || sub->m_rectClip ||
       sub->blur.mode != CSubtitle::LineBlur::Off) return false;
    const Effect* way = sub->m_effects[EF_MOVE];
    // An inline y assignment can leave the horizontal path despite equal endpoints.
    if(!way || way->param[2] != way->param[4] || (way->curve && way->curve->Places()) ||
       str.IsEmpty() || str[0] != L'{' || str.Find(L'{', 1) >= 0) return false;
    const int close = str.Find(L'}');
    if(close <= 1 || str.Find(L'\\', close + 1) >= 0 || str.Find(L'<', close + 1) >= 0) return false;
    const auto block = GetSSATagBlock(str.Mid(1, close - 1));
    bool matte = false, placed = false, faded = false, afterMove = false;
    bool path = false, fixed = false;
    for(const SSATagSplit& tag : block->tags)
    {
        if(tag.made || tag.preset) return false;
        if(afterMove && tag.id == Tag_curve && tag.full && !tag.curve.IsEmpty())
        {
            afterMove = false;
            continue;
        }
        afterMove = false;
        if(tag.full) return false;
        const size_t n = tag.params.size();
        switch(tag.id)
        {
        case Tag_an: case Tag_fs: case Tag_bord: case Tag_c: case Tag_1c: case Tag_3c: case Tag_1a:
            if(n != 1) return false;
            break;
        case Tag_fad:
            if(faded || n != 2) return false;
            faded = true;
            break;
        case Tag_p:
            // Retain a fixed single path, never its matte. PieceDraw::Clip
            // finds the current group on every draw, including after seeks.
            if(path || n != 1 || tag.params[0].GetLength() != 1 ||
               tag.params[0][0] < L'1' || tag.params[0][0] > L'9') return false;
            path = true;
            break;
        case Tag_mask:
            if(matte || (n != 1 && (n != 2 || tag.params[1] != L"a")) || !IsGroupName(tag.params[0])) return false;
            matte = true;
            break;
        case Tag_move:
            if(placed || n != 6) return false;
            placed = afterMove = true;
            break;
        case Tag_pos:
            if(placed || n != 2) return false;
            placed = fixed = true;
            break;
        default: return false;
        }
    }
    if(path && (!fixed || way->curve || faded || st.fBlur || st.fGaussianBlurX || st.fGaussianBlurY ||
                st.outlineWidthX || st.outlineWidthY || g.dither || g.borders || g.made || g.raysK ||
                !dynamic_cast<const CPolygon*>(word))) return false;
    return matte && placed;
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
#ifdef _VSMOD
            sub->stableUntil = -1;
#endif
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
            if(k >= kMostUses || ((fAnimate || tag.id == Tag_tail) && k == list->uses.size())) continue;
            Use u;
            if(fAnimate || tag.id == Tag_tail) u = list->uses[k];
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
        // a curve right behind a move or a fade (Way) is the way that tag goes. The tag before this one has just made its
        // effect; one that did not count, because the line had one already, made none and takes its curve with it
        if(!fAnimate)
        {
            Effect* fresh = NULL;
            for(int k = 0; k < EF_NUMBEROFEFFECTS; k++)
                if(sub->m_effects[k] != was[k]) fresh = was[k] = sub->m_effects[k];
            if(fresh && tagi > 0 && (tag.made || !tag.curve.IsEmpty()) && (Table()[block->tags[tagi - 1].id].flags & Way))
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
        const SSATagParams params(tag.params, tag.params.size(), tag.full);
#ifdef _VSMOD
        const TagId key = tag.id;
        if(sub->stableUntil >= 0 && !sub->checkLayout && (tag.made || tag.tilde || tag.full ||
           !(key == Tag_p || key == Tag_an || key == Tag_move || key == Tag_pos ||
             key == Tag_fad || key == Tag_fade || key == Tag_blur || key == Tag_bord ||
             key == Tag_shad || key == Tag_fscx || key == Tag_fscy || key == Tag_alpha ||
             key == Tag_frz || key == Tag_c || (key == Tag_t && !nested) ||
             (key >= Tag_1c && key <= Tag_4c) || (key >= Tag_1a && key <= Tag_4a))))
            sub->checkLayout = true;
#endif

        CStringW p = params.GetCount() > 0 ? params[0] : L"";

        if(tag.made)
        {
            ParseMadeTag(sub, tag.own, tag.params, style, fAnimate);
            continue;
        }

        // a tag of the table without a case here is an error
#pragma warning(push)
#pragma warning(error: 4062)
        switch(tag.id)
        {
        case Tag_1c: case Tag_2c: case Tag_3c: case Tag_4c:
        {
            const int i = tag.id - Tag_1c;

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
            break;
        }
        case Tag_1a: case Tag_2a: case Tag_3a: case Tag_4a:
        {
            DWORD al = wcstol(p, NULL, 16) & 0xff;
            const int i = tag.id - Tag_1a;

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
            break;
        }
#ifdef _VSMOD // patch m010. png background
        case Tag_1img: case Tag_2img: case Tag_3img: case Tag_4img:
        {
            const int i = tag.id - Tag_1img;

            if(params.GetCount() >= 1)// file[,xoffset,yoffset[,angle]]
            {
                // inside a \t the image changes when the \t begins, and offsets left out go back to 0, as they do outside
                // one. (from Masaiki's VSFilterMod, 3189c701 and 35318367)
                MOD_PNGIMAGE& im = style.mod_grad.b_images[i];
                bool named = false;
                if(params.Given(0) && !Waits(fAnimate, true))
                {
                    MOD_PNGIMAGE other;
                    if(!LoadModImage(params[0], other)) break; // the tag does nothing without its image
                    if(fAnimate) // from where the last one lies
                    {
                        other.xoffset = im.xoffset;
                        other.yoffset = im.yoffset;
                        other.setTransform(im.angle, im.xscale, im.yscale);
                    }
                    im = other;
                    style.mod_grad.mode[i] = 2;
                    named = fAnimate;
                }
                const bool offsets = params.Enough(3);
                if(offsets ? params.Given(1) : named) im.xoffset = CalcAnimation(offsets ? wcstol(params[1], NULL, 10) : 0, im.xoffset, fAnimate);
                if(offsets ? params.Given(2) : named) im.yoffset = CalcAnimation(offsets ? wcstol(params[2], NULL, 10) : 0, im.yoffset, fAnimate);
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
            break;
        }
        case Tag_hdr:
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
            break;
        }
        case Tag_mbsoft:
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
            break;
        }
        case Tag_mbord:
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
            break;
        }
        case Tag_glass:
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
            break;
        }
        case Tag_bloom:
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
            break;
        }
        case Tag_dither:
        {
            // \dither1 (or \dither): colours, soft edges and opacity are rounded by an even pattern; \dither0: to the
            // nearest level, as by default
            if(!fAnimate) style.mod_grad.dither = p.IsEmpty() || wcstol(p, NULL, 10) != 0;
            break;
        }
        case Tag_rays:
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
            break;
        }
        case Tag_mask:
        {
            MOD_GRADIENT& g = style.mod_grad;
            if(params.GetCount() >= 1 && IsGroupName(params[0]))
            {
                // name[,channel[,black[,white[,gamma]]]][,card]: the layer of that group is the matte. Its channel: a (how
                // much it covers), l (how bright it is), r, g, b, or rgb (red, green and blue, each for the line's
                // own); front and behind (whether the line is in front of its cards or behind them), or z (how far away
                // they are), whose black and white are lengths. card: it lies on the line's own card. \t animates black,
                // white and gamma; \mask alone turns it off
                size_t last = params.GetCount();
                for(; last > 1; last--)
                {
                    CStringW word = params[last - 1];
                    word.Trim();
                    if(!word.CompareNoCase(L"card")) break;
                }
                const size_t card = last - 1; // (0: it is not there)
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
                    g.matteCard = card > 0;
                    if(params.Given(1) && card != 1)
                    {
                        CStringW ch = params[1];
                        ch.Trim();
                        ch.MakeLower();
                        g.matteChan = ch == L"l" || ch == L"luma" ? 1 : ch == L"r" || ch == L"red" ? 2
                                      : ch == L"g" || ch == L"green" ? 3 : ch == L"b" || ch == L"blue" ? 4 : ch == L"rgb" ? 5
                                      : DepthChannel(ch);
                        if(g.matteChan == MOD_GRADIENT::Front || g.matteChan == MOD_GRADIENT::Behind) g.maskHi = 0;
                    }
                }
                if(g.maskOn == 2)
                {
                    if(params.Given(2) && card != 2) g.maskLo = (float)CalcAnimation(TagNumber(params[2]), g.maskLo, fAnimate);
                    if(params.Given(3) && card != 3) g.maskHi = (float)CalcAnimation(TagNumber(params[3]), g.maskHi, fAnimate);
                    if(params.Given(4) && card != 4) g.maskGamma = (float)CalcAnimation(TagNumber(params[4]), g.maskGamma, fAnimate);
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
            break;
        }
        case Tag_group:
            break; // read by Render before the line is drawn (FindGroupTag)
        case Tag_3d:
        {
            // a card in the 3D scene, seen through the camera named (none: the unnamed one); made again for every
            // frame, as the camera can move
            sub->m_f3d = true;
            sub->m_camHash = CamHash(p);
            sub->m_fAnimated = true;
            break;
        }
        case Tag_3dsbas:
        {
            // \3dsbas1: the lengths of a card's dressing are lengths in the scene (CardSizes). On a \camera line it
            // counts for every card the camera draws, and a card's own \3dsbas0 or \3dsbas1 comes first
            if(!fAnimate && !p.IsEmpty())
            {
                sub->m_size3d = wcstol(p, NULL, 10) != 0;
                sub->m_cam.sizes = sub->m_size3d != 0;
            }
            break;
        }
        case Tag_camera:
        {
            sub->m_fCamera = true;
            sub->m_camHash = CamHash(p);
            break;
        }
        case Tag_cpos: case Tag_ctarget:
        {
            if(params.Enough(3))
            {
                Cam3DParams& c = sub->m_cam;
                const bool isPos = tag.id == Tag_cpos;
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
            break;
        }
        case Tag_croll:
        {
            if(!p.IsEmpty()) sub->m_cam.roll = (float)CalcAnimation(TagNumber(p), sub->m_cam.roll, fAnimate);
            break;
        }
        case Tag_fov:
        {
            if(!p.IsEmpty()) sub->m_cam.fov = (float)CalcAnimation(TagNumber(p), sub->m_cam.fov, fAnimate);
            break;
        }
        case Tag_motionblur: case Tag_dblur:
        {
            CSubtitle::LineBlur& b = sub->blur;
            const bool automatic = tag.id == Tag_motionblur;
            if(params.Given(0) && (automatic || params.Given(1)))
            {
                const auto mode = automatic ? CSubtitle::LineBlur::Shutter : CSubtitle::LineBlur::Direction;
                const bool same = b.mode == mode;
                const double a = CalcAnimation(TagNumber(params[0]), same ? b.angle : 0, fAnimate);
                b.angle = (float)(automatic ? max(0., min(720., a)) : fmod(a, 360.));
                if(!automatic)
                    b.length = (float)max(0., min(2000., CalcAnimation(TagNumber(params[1]), same ? b.length : 0, fAnimate)));
                else if(params.Given(1))
                {
                    b.phase = (float)max(-720., min(720., CalcAnimation(TagNumber(params[1]), same && b.phased ? b.phase : -b.angle / 2, fAnimate)));
                    b.phased = true;
                }
                else if(!same || !fAnimate) b.phased = false;
                b.mode = mode;
            }
            break;
        }
        case Tag_shutter:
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
            break;
        }
        case Tag_lens:
        {
            // \lens(type[,k1[,k2]]): 0 perspective, 1 fisheye, 2 equisolid fisheye, 3 stereographic, 4 parallel; k1 and
            // k2 bend straight lines, outward below 0 (barrel) and inward above (pincushion)
            Cam3DParams& c = sub->m_cam;
            if(params.Given(0) && !fAnimate) c.lens = max(0, min(4, (int)wcstol(params[0], NULL, 10)));
            if(params.Given(1)) c.k1 = (float)CalcAnimation(TagNumber(params[1]), c.k1, fAnimate);
            if(params.Given(2)) c.k2 = (float)CalcAnimation(TagNumber(params[2]), c.k2, fAnimate);
            break;
        }
        case Tag_dof:
        {
            // \dof(focus,aperture[,blades[,angle[,gain[,soft]]]]): the distance in focus (0: the target's), the blur in
            // pixels of what is far away, the iris (0 round, else its blades) and its turn, a gain on what is blurred, and
            // how much the iris fades towards its rim, 0 to 1
            Cam3DParams& c = sub->m_cam;
            if(params.Given(0)) c.focus = (float)CalcAnimation(TagNumber(params[0]), c.focus, fAnimate);
            if(params.Given(1)) c.aperture = (float)CalcAnimation(TagNumber(params[1]), c.aperture, fAnimate);
            if(params.Given(2) && !fAnimate) c.blades = max(0, min(16, (int)wcstol(params[2], NULL, 10)));
            if(params.Given(3)) c.bladeAngle = (float)CalcAnimation(TagNumber(params[3]), c.bladeAngle, fAnimate);
            if(params.Given(4)) c.gain = (float)CalcAnimation(TagNumber(params[4]), c.gain, fAnimate);
            if(params.Given(5)) c.soft = (float)CalcAnimation(TagNumber(params[5]), c.soft, fAnimate);
            break;
        }
        case Tag_light:
        {
            // a light of the 3D scene, lighting the \3d cards seen through the camera of its name; it draws nothing,
            // and its \1c is its colour
            sub->m_fLight = true;
            sub->m_camHash = CamHash(p);
            break;
        }
        case Tag_ltype:
        {
            // \ltype(type): point (0), spot (1), parallel (2) or ambient (3), by name or number
            if(!p.IsEmpty() && !fAnimate) sub->m_light.type = LightTypeByName(p);
            break;
        }
        case Tag_lpos: case Tag_ltarget:
        {
            // \lpos(x,y,z): where the light is; \ltarget(x,y,z): where a spot or parallel light shines
            if(params.Enough(3))
            {
                Light3DParams& c = sub->m_light;
                const bool isPos = tag.id == Tag_lpos;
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
            break;
        }
        case Tag_lint:
        {
            // \lint<percent>: the light's intensity; below 0 it takes light away
            if(!p.IsEmpty()) sub->m_light.intensity = (float)CalcAnimation(TagNumber(p), sub->m_light.intensity, fAnimate);
            break;
        }
        case Tag_lfall:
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
            break;
        }
        case Tag_lcone:
        {
            // \lcone(angle[,feather]): a spot light's cone, in degrees across, and how much of it fades to its edge, in
            // percent
            Light3DParams& c = sub->m_light;
            if(params.Given(0)) c.cone = (float)CalcAnimation(TagNumber(params[0]), c.cone, fAnimate);
            if(params.Given(1)) c.feather = (float)CalcAnimation(TagNumber(params[1]), c.feather, fAnimate);
            break;
        }
        case Tag_mat:
        {
            // \mat(ambient,diffuse,specular,shininess,metal[,transmission]): how a \3d card takes light, in percent, as
            // After Effects' material options (100,50,50,5,100,0); any leading part
            Mat3D& m = sub->m_mat;
            float* v[6] = {&m.ambient, &m.diffuse, &m.specular, &m.shininess, &m.metal, &m.transmission};
            for(size_t k = 0, n = min((size_t)6, params.GetCount()); k < n; k++)
                if(params.Given(k)) *v[k] = (float)CalcAnimation(TagNumber(params[k]) / 100, *v[k], fAnimate);
            break;
        }
        case Tag_lshadow:
        {
            // \lshadow(darkness[,diffusion]): the light casts shadows of \cast cards, darkness in percent (0: none), and
            // is this many pixels across, softening them
            Light3DParams& c = sub->m_light;
            if(params.Given(0)) c.shadowDark = (float)CalcAnimation(TagNumber(params[0]), c.shadowDark, fAnimate);
            if(params.Given(1)) c.shadowDiff = (float)CalcAnimation(TagNumber(params[1]), c.shadowDiff, fAnimate);
            break;
        }
        case Tag_occl:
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
            break;
        }
        case Tag_cast:
        {
            // \cast1: the card casts shadows from lights that cast them; \cast2: only its shadows are seen; \cast0: none
            if(!fAnimate) sub->m_mat.cast = p.IsEmpty() ? 1 : max(0, min(2, (int)wcstol(p, NULL, 10)));
            break;
        }
        case Tag_accept:
        {
            // \accept0: the card takes no shadows; \accept1 (or \accept): it does, as by default
            if(!fAnimate) sub->m_mat.catches = p.IsEmpty() || wcstol(p, NULL, 10) != 0;
            break;
        }
        case Tag_lit:
        {
            // \lit0: the card takes no light and is drawn as it is; \lit1 (or \lit): it takes light, as by default
            if(!fAnimate) sub->m_mat.accepts = p.IsEmpty() || wcstol(p, NULL, 10) != 0;
            break;
        }
        case Tag_1noise: case Tag_2noise: case Tag_3noise: case Tag_4noise:
        {
            // numbers: scale,speed,octaves,seed,warp,contrast,screen,type,angle,stretch,offset (any leading part)
            // colours: &HAABBGGRR& stops anywhere in the list, two to eight, evenly spaced
            // \t animates scale, warp, contrast, angle, stretch, offset, and the colours when their count stays the same
            const int i = tag.id - Tag_1noise;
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
                if(!nested && !sub->m_fAnimated && sub->m_words.IsEmpty() && Repaintable(*block))
                    sub->m_repaint.reset(new CSubtitle::Repaint());
                // Preserve animation timing and collision policy. Only the
                // need to reconstruct the glyphs is decided independently.
                sub->m_fAnimated = true;
            }
            break;
        }
#endif
#ifdef _VSMOD // patch m004. gradient colors
        case Tag_1vc: case Tag_2vc: case Tag_3vc: case Tag_4vc:
        {
            const int i = tag.id - Tag_1vc;

            if(params.Enough(4) && !Waits(fAnimate, style.mod_grad.mode[i] > 1))
            {
                style.mod_grad.begin(i, style.colors[i], style.alpha[i]);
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
            }
            break;
        }
        case Tag_1va: case Tag_2va: case Tag_3va: case Tag_4va:
        {
            const int i = tag.id - Tag_1va;

            if(params.Enough(4) && !Waits(fAnimate, style.mod_grad.mode[i] > 1))
            {
                style.mod_grad.begin(i, style.colors[i], style.alpha[i]);
                int a;
                for(int j = 0; j < 4; j++)
                {
                    if(!params.Given(j)) continue;
                    a = wcstol(CStringW(params[j]).Trim(L"&H"), NULL, 16);
                    style.mod_grad.alpha[i][j] = (int)CalcChannel(a, style.mod_grad.alpha[i][j], fAnimate);
                }
            }
            break;
        }
#endif
        case Tag_alpha:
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
            break;
        }
        case Tag_an:
        {
            int n = wcstol(p, NULL, 10);
            if(sub->m_scrAlignment < 0)
                sub->m_scrAlignment = (n > 0 && n < 10) ? n : org.scrAlignment;
            break;
        }
        case Tag_a:
        {
            int n = wcstol(p, NULL, 10);
            if(sub->m_scrAlignment < 0)
                sub->m_scrAlignment = (n > 0 && n < 12) ? ((((n - 1) & 3) + 1) + ((n & 4) ? 6 : 0) + ((n & 8) ? 3 : 0)) : org.scrAlignment;
            break;
        }
        case Tag_blur:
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
            break;
        }
        case Tag_bord:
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
            break;
        }
        case Tag_be:
        {
            style.fBlur = !p.IsEmpty() ? CalcAnimation(TagNumber(p), style.fBlur, fAnimate) : org.fBlur;
            break;
        }
        case Tag_b:
        {
            int n = wcstol(p, NULL, 10);
            style.fontWeight = !p.IsEmpty()
                               ? (n == 0 ? FW_NORMAL : n == 1 ? FW_BOLD : n >= 100 ? n : org.fontWeight)
                                   : org.fontWeight;
            break;
        }
        case Tag_clipblur:
        {
            if(params.GetCount() != 1 || p.IsEmpty()) continue;
            wchar_t* end;
            const double x = wcstod(p, &end);
            if(*end || !vsfm::IsNumber((float)x) || x < 0) continue;
            sub->m_clipBlur = max(0.0, CalcAnimation(vsfm::Bounded(x), sub->m_clipBlur, fAnimate));
            break;
        }
        case Tag_clip: case Tag_iclip:
        {
            bool invert = tag.id == Tag_iclip;

            if(params.GetCount() == 1 && !sub->m_pClipper)
            {
                sub->m_pClipper = DNew CClipper(params[0], CSize(m_size.cx >> 3, m_size.cy >> 3), sub->m_scalex, sub->m_scaley, invert);
            }
            else if(params.GetCount() == 2 && !sub->m_pClipper)
            {
                int scale = max(wcstol(p, NULL, 10), 1);
                sub->m_pClipper = DNew CClipper(params[1], CSize(m_size.cx >> 3, m_size.cy >> 3), sub->m_scalex, sub->m_scaley, invert, DrawingScale(scale));
            }
            else if(params.GetCount() == 4)
            {
                sub->m_clipInverse = invert;
#ifdef _VSMOD
                sub->m_rectClip = true;
#endif

                CPoint o(0, 0);

                if(sub->m_relativeTo == 1) // TODO: this should also apply to the other two clippings above
                {
                    o.x = m_vidrect.left >> 3;
                    o.y = m_vidrect.top >> 3;
                }

                // (not by m_scalex and m_scaley, which are cut to a double: the last pixel of a video could be lost by it)
                const bool named = !(m_doOverrideStyle && m_pStyleOverride) && m_dstScreenSize.cx > 0 && m_dstScreenSize.cy > 0;
                const CSize size = sub->m_relativeTo == 1 ? m_vidrect.Size() : m_size;
                double* const edges[4] = {&sub->m_clip.left, &sub->m_clip.top, &sub->m_clip.right, &sub->m_clip.bottom};
                for(int k = 0; k < 4; k++)
                {
                    const double n = TagNumber(params[k]);
                    const bool down = (k & 1) != 0;
                    const double at = named ? ScaledEdge(n, down ? size.cy >> 3 : size.cx >> 3, down ? m_dstScreenSize.cy : m_dstScreenSize.cx)
                                            : n * (down ? sub->m_scaley : sub->m_scalex);
                    *edges[k] = CalcAnimation(at + (down ? o.y : o.x), *edges[k], fAnimate);
                }
            }
            break;
        }
        case Tag_c:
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
            break;
        }
#ifdef _VSMOD // patch m008. distort
        case Tag_distort:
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
            break;
        }
#endif
        case Tag_fade: case Tag_fad:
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
            break;
        }
        case Tag_fax:
        {
            style.fontShiftX = !p.IsEmpty()
                               ? CalcAnimation(TagNumber(p), style.fontShiftX, fAnimate)
                               : org.fontShiftX;
            break;
        }
        case Tag_fay:
        {
            style.fontShiftY = !p.IsEmpty()
                               ? CalcAnimation(TagNumber(p), style.fontShiftY, fAnimate)
                               : org.fontShiftY;
            break;
        }
        case Tag_fe:
        {
            int n = FontCharSet(wcstol(p, NULL, 10));
            style.charSet = !p.IsEmpty()
                            ? n
                            : org.charSet;
            break;
        }
        case Tag_fn:
        {
            style.fontName = (!p.IsEmpty() && p != '0')
                             ? CString(p).Trim()
                             : org.fontName;
            break;
        }
#ifdef _VSMOD // patch m007. symbol rotating
        case Tag_frs:
        {
            double dst = TagNumber(p) * 10;

            style.mod_fontOrient = !p.IsEmpty()
                                   ? CalcAnimation(dst, style.mod_fontOrient, fAnimate)
                                   : org.mod_fontOrient;
            break;
        }
#endif
        case Tag_frx:
        {
            style.fontAngleX = !p.IsEmpty()
                               ? CalcAnimation(TagNumber(p), style.fontAngleX, fAnimate)
                               : org.fontAngleX;
            break;
        }
        case Tag_fry:
        {
            style.fontAngleY = !p.IsEmpty()
                               ? CalcAnimation(TagNumber(p), style.fontAngleY, fAnimate)
                               : org.fontAngleY;
            break;
        }
        case Tag_frz: case Tag_fr:
        {
#ifdef _VSMOD
            sub->blur.rate[0] = fAnimate && sub->blur.track && !p.IsEmpty() ? AnimationRate(style.fontAngleZ, TagNumber(p), sub->blur.rate[0]) : 0;
#endif
            style.fontAngleZ = !p.IsEmpty()
                               ? CalcAnimation(TagNumber(p), style.fontAngleZ, fAnimate)
                               : org.fontAngleZ;
            break;
        }
        case Tag_fscx:
        {
#ifdef _VSMOD
            sub->blur.rate[1] = fAnimate && sub->blur.track && !p.IsEmpty() ? AnimationRate(style.fontScaleX, TagNumber(p), sub->blur.rate[1]) : 0;
#endif
            double n = CalcAnimation(TagNumber(p), style.fontScaleX, fAnimate);
            style.fontScaleX = !p.IsEmpty()
                               ? ((n < 0) ? 0 : n)
                                   : org.fontScaleX;
            break;
        }
        case Tag_fscy:
        {
#ifdef _VSMOD
            sub->blur.rate[2] = fAnimate && sub->blur.track && !p.IsEmpty() ? AnimationRate(style.fontScaleY, TagNumber(p), sub->blur.rate[2]) : 0;
#endif
            double n = CalcAnimation(TagNumber(p), style.fontScaleY, fAnimate);
            style.fontScaleY = !p.IsEmpty()
                               ? ((n < 0) ? 0 : n)
                                   : org.fontScaleY;
            break;
        }
        case Tag_fsc:
        {
#ifdef _VSMOD // patch f004. \fsc(%f) is working
            double dst = TagNumber(p);
            sub->blur.rate[1] = fAnimate && sub->blur.track && !p.IsEmpty() ? AnimationRate(style.fontScaleX, dst, sub->blur.rate[1]) : 0;
            sub->blur.rate[2] = fAnimate && sub->blur.track && !p.IsEmpty() ? AnimationRate(style.fontScaleY, dst, sub->blur.rate[2]) : 0;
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
            break;
        }
        case Tag_fsp:
        {
            style.fontSpacing = !p.IsEmpty()
                                ? CalcAnimation(TagNumber(p), style.fontSpacing, fAnimate)
                                : org.fontSpacing;
            break;
        }
#ifdef _VSMOD // patch m001. Vertical fontspacing
        case Tag_fsvp:
        {
            double dst = TagNumber(p) * 8;
            double nx = CalcAnimation(dst, style.mod_verticalSpace, fAnimate);
            style.mod_verticalSpace = !p.IsEmpty() ? nx : org.mod_verticalSpace;
            break;
        }
        // vpatch v002. Horizontal fontspacing
        case Tag_fshp:
        {
            double dst = TagNumber(p) * 8;
            double nx = CalcAnimation(dst, style.mod_horizontalSpace, fAnimate);
            style.mod_horizontalSpace = !p.IsEmpty() ? nx : org.mod_horizontalSpace;
            break;
        }
#endif
        case Tag_fs:
        {
            if(!p.IsEmpty())
            {
                if(p[0] == '-' || p[0] == '+')
                {
                    double n = CalcAnimation(style.fontSize + style.fontSize * TagNumber(p) / 10, style.fontSize, fAnimate);
                    style.fontSize = (n > 0) ? n : org.fontSize;
                }
                else
                {
                    double n = CalcAnimation(TagNumber(p), style.fontSize, fAnimate);
                    style.fontSize = (n > 0) ? n : org.fontSize;
                }
            }
            else
            {
                style.fontSize = org.fontSize;
            }
            break;
        }
        case Tag_i:
        {
            int n = wcstol(p, NULL, 10);
            style.fItalic = !p.IsEmpty()
                            ? (n == 0 ? false : n == 1 ? true : org.fItalic)
                                : org.fItalic;
            break;
        }
#ifdef _VSMOD // patch m011. jitter
        case Tag_jitter: // {\jitter(left,right,up,down,period,[seed])}
        {
            if(params.Enough(4) && !Waits(fAnimate, false))
            {
                CRect& o = style.mod_jitter.offset; // in eighths of a pixel of the video, or of LayoutRes
                LONG* v[4] = {&o.left, &o.right, &o.top, &o.bottom};
                for(int k = 0; k < 4; k++)
                    if(params.Given(k)) *v[k] = vsfm::ToInt(CalcAnimation(min(fabs(TagNumber(params[k])) * 8, 1e9), *v[k], fAnimate));
                style.mod_jitter.enabled = true;

                if(params.Given(4))
                {
                    const double period = CalcAnimation(min(TagNumber(params[4]) * 10000, 2e9), style.mod_jitter.period, fAnimate);
                    style.mod_jitter.period = max(1, vsfm::ToInt(period + 0.5));
                }
                if(params.Given(5) && !Waits(fAnimate, true))
                    style.mod_jitter.seed = wcstol(params[5], NULL, 10);
                sub->m_camJitter = style.mod_jitter; // for a \camera line
            }
            break;
        }
#endif
        case Tag_kt:
        {
            EndSyllable(p.IsEmpty() ? 0 : TagNumber(p) * 100000);
            m_kstart = m_kend;
            break;
        }
        case Tag_kf: case Tag_K:
            AddSyllable(1, p);
            break;
        case Tag_ko:
            AddSyllable(2, p);
            break;
        case Tag_k:
            AddSyllable(0, p);
            break;
#ifdef _VSMOD // patch m005. add some move types
        case Tag_mover: // {\mover(x1,x2,x2,y2,alp1,alp2,r1,r2,t1,t2)}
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
            break;
        }
        case Tag_moves3: // {\moves3(x1,x2,x2,y2,x3,y3[,t1,t2])}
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
            break;
        }
        case Tag_moves4: // {\moves4(x1,x2,x2,y2,x3,y3,x4,y4[,t1,t2])}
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
            break;
        }
#endif
#ifdef _VSMOD // patch m006. moveable vector clip
        case Tag_movevc:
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
            break;
        }
#endif
        case Tag_move: // {\move(x1=param[0], y1=param[1], x2=param[2], y2=param[3][, t1=t[0], t2=t[1]])}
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
            break;
        }
        case Tag_org: // {\org(x=param[0], y=param[1])}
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
            break;
        }
        case Tag_pbo:
        {
            m_polygonBaselineOffset = wcstol(p, NULL, 10);
            break;
        }
        case Tag_pos:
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
            break;
        }
        case Tag_p:
        {
            int n = wcstol(p, NULL, 10);
            m_nPolygon = (n <= 0 ? 0 : n);
            break;
        }
        case Tag_q:
        {
            int n = wcstol(p, NULL, 10);
            sub->m_wrapStyle = !p.IsEmpty() && (0 <= n && n <= 3)
                               ? n
                               : m_defaultWrapStyle;
            break;
        }
#ifdef _VSMOD // patch m003. random text points
        case Tag_rnds:
        {
            double dst = wcstol(p, NULL, 16);
            double nx = CalcAnimation(dst, style.mod_rand.Seed, fAnimate);
            style.mod_rand.Seed = !p.IsEmpty() ? nx : org.mod_rand.Seed;
            break;
        }
        case Tag_rndx:
        {
            double dst = TagNumber(p) * 8; // 1/8 of a pixel
            double nx = CalcAnimation(dst, style.mod_rand.X, fAnimate);
            style.mod_rand.X = !p.IsEmpty() ? nx : org.mod_rand.X;
            break;
        }
        case Tag_rndy:
        {
            double dst = TagNumber(p) * 8;
            double nx = CalcAnimation(dst, style.mod_rand.Y, fAnimate);
            style.mod_rand.Y = !p.IsEmpty() ? nx : org.mod_rand.Y;
            break;
        }
        case Tag_rndz:
        {
            double dst = TagNumber(p) * 8;
            double nx = CalcAnimation(dst, style.mod_rand.Z, fAnimate);
            style.mod_rand.Z = !p.IsEmpty() ? nx : org.mod_rand.Z;
            break;
        }
        case Tag_rnd:
        {
            double dst = TagNumber(p) * 8;
            style.mod_rand.X = !p.IsEmpty() ? CalcAnimation(dst, style.mod_rand.X, fAnimate) : org.mod_rand.X;
            style.mod_rand.Y = !p.IsEmpty() ? CalcAnimation(dst, style.mod_rand.Y, fAnimate) : org.mod_rand.Y;
            style.mod_rand.Z = !p.IsEmpty() ? CalcAnimation(dst, style.mod_rand.Z, fAnimate) : org.mod_rand.Z;
            break;
        }
#endif
        case Tag_r:
        {
#ifdef _VSMOD
            for(double& r : sub->blur.rate) r = 0;
#endif
            STSStyle* val;
            style = (!p.IsEmpty() && m_styles.Lookup(CString(p), val) && val) ? *val : org;
#ifdef _VSMOD
            if(sub->m_words.IsEmpty()) sub->m_layerAlpha = 0;
#endif
            break;
        }
        case Tag_shad:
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
            break;
        }
        case Tag_s:
        {
            int n = wcstol(p, NULL, 10);
            style.fStrikeOut = !p.IsEmpty()
                               ? (n == 0 ? false : n == 1 ? true : org.fStrikeOut)
                                   : org.fStrikeOut;
            break;
        }
        case Tag_t: // \t([<t1>,<t2>,][<accel>,]<style modifiers>)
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

#ifdef _VSMOD
            if(!nested && !sub->m_fAnimated && sub->m_words.IsEmpty())
            {
                if(Repaintable(*block))
                    sub->m_repaint.reset(new CSubtitle::Repaint());
                else if(PulseReplayable(*block,m_mode==TIME && !m_doOverrideStyle &&
                                       !sub->m_layouty && m_subtitleCache.GetCount()<512))
                {
                    sub->m_repaint.reset(new CSubtitle::Repaint());
                    sub->m_repaint->pulse = true;
                }
#ifndef VSFM_DISABLE_CLIP_REPLAY
                else if(ClipReplayable(*block))
                {
                    sub->m_repaint.reset(new CSubtitle::Repaint());
                    sub->m_repaint->clipOnly = true;
                }
#endif
            }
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
                        if(PaintField(field.id))
                        {
                            r.paint.reset(new MOD_GRADIENT(style.mod_grad));
                            break;
                        }
                }
                const auto inner = GetSSATagBlock(p);
                if(r.pulse) r.primaryPulse = !inner->tags.empty() && inner->tags.front().id == Tag_1a;
                for(const SSATagSplit& t : inner->tags)
                    if(t.id == Tag_clip || t.id == Tag_iclip) r.updateClip = true;
                int channel = -1;
                DWORD target = 0;
                if(!r.paint && inner->tags.size() == 1 && inner->tags.front().params.size() == 1)
                {
                    const SSATagSplit& field = inner->tags.front();
                    if(field.id == Tag_c) channel = 0;
                    else if(field.id >= Tag_1c && field.id <= Tag_4c) channel = field.id - Tag_1c;
                    else if(field.id >= Tag_1a && field.id <= Tag_4a) channel = 4 + field.id - Tag_1a;
                    if(field.params[0].IsEmpty()) channel = -1;
                    if(channel >= 0) target = wcstol(field.params[0], NULL, 16);
                }
                r.steps.push_back({m_animStart, m_animEnd, m_animAccel, p, channel, target, (r.clipOnly || r.pulse) && tag.tilde});
            }
#endif
#ifdef _VSMOD
            sub->NoteTransform(m_time,m_animStart,m_animEnd ? m_animEnd : m_delay);
#endif
            if(tag.tilde) ReadCurve(p);
            else m_animCurve.reset();
#ifdef _VSMOD
#ifndef VSFM_DISABLE_TEXT_LAYOUT
            if(!nested && !sub->m_fAnimated && sub->m_words.IsEmpty() && !sub->m_repaint &&
               sub->m_effects[EF_MOVE] && m_mode == TIME && !m_doOverrideStyle &&
               sub->m_layouty == 0 && m_subtitleCache.GetCount()<512 && TextLayoutBlock(*block))
            {
                sub->m_textLayout.reset(new CSubtitle::TextLayout());
                auto& plan = *sub->m_textLayout;
                plan.x = style.fontScaleX;
                plan.y = style.fontScaleY;
                plan.z = style.fontAngleZ;
                plan.alpha = style.alpha[0];
            }
            if(!nested && sub->m_textLayout)
            {
                auto& plan = *sub->m_textLayout;
                if(plan.count >= 2) sub->m_textLayout.reset();
                else
                {
                    auto& step = plan.steps[plan.count++];
                    step.start = m_animStart;
                    step.end = m_animEnd;
                    step.accel = m_animAccel;
                    step.curve = m_animCurve;
                    if(!TextLayoutStep(step,p)) sub->m_textLayout.reset();
                }
            }
#endif
            // A pulse is exactly one explicit alpha followed by a
            // parameter-free inline curve. Bound the extra program references
            // to short transforms on a limited number of live subtitles.
            if(!nested && sub->m_repaint && sub->m_repaint->pulse && m_animCurve &&
               m_animCurve->params.empty() && p.GetLength() <= 256 &&
               m_subtitleCache.GetCount() < 2048 && sub->m_repaint->steps.size() == 1)
            {
                const auto inner = GetSSATagBlock(p);
                if(inner->tags.size() == 2 &&
                   (inner->tags.front().id == Tag_alpha || inner->tags.front().id == Tag_1a) &&
                   inner->tags.front().params.size() == 1 && inner->tags.back().id == Tag_curve)
                {
                    auto& replay = *sub->m_repaint;
                    replay.pulseCurve = m_animCurve;
                    replay.steps[0].target = wcstol(inner->tags.front().params[0], NULL, 16) & 255;
                }
            }
#endif
            if(nested < vsfm::kMostNested) ParseSSATag(sub, p, style, org, true, nested + 1);
            m_animCurve.reset();

            sub->m_fAnimated = true;
            break;
        }
        case Tag_u:
        {
            int n = wcstol(p, NULL, 10);
            style.fUnderline = !p.IsEmpty()
                               ? (n == 0 ? false : n == 1 ? true : org.fUnderline)
                                   : org.fUnderline;
            break;
        }
        case Tag_xbord:
        {
            double dst = TagNumber(p);
            double nx = CalcAnimation(dst, style.outlineWidthX, fAnimate);
            style.outlineWidthX = !p.IsEmpty()
                                  ? (nx < 0 ? 0 : nx)
                                      : org.outlineWidthX;
            break;
        }
        case Tag_xshad:
        {
            double dst = TagNumber(p);
            double nx = CalcAnimation(dst, style.shadowDepthX, fAnimate);
            style.shadowDepthX = !p.IsEmpty()
                                 ? nx
                                 : org.shadowDepthX;
            break;
        }
        case Tag_ybord:
        {
            double dst = TagNumber(p);
            double ny = CalcAnimation(dst, style.outlineWidthY, fAnimate);
            style.outlineWidthY = !p.IsEmpty()
                                  ? (ny < 0 ? 0 : ny)
                                      : org.outlineWidthY;
            break;
        }
        case Tag_yshad:
        {
            double dst = TagNumber(p);
            double ny = CalcAnimation(dst, style.shadowDepthY, fAnimate);
            style.shadowDepthY = !p.IsEmpty()
                                 ? ny
                                 : org.shadowDepthY;
            break;
        }
        case Tag_xblur:
        {
        double dst = TagNumber(p);
        double nx = CalcAnimation(dst, style.fGaussianBlurX, fAnimate);
        style.fGaussianBlurX = !p.IsEmpty()
            ? (nx < 0 ? 0 : nx)
            : org.fGaussianBlurX;
            break;
        }
        case Tag_yblur:
        {
        double dst = TagNumber(p);
        double nx = CalcAnimation(dst, style.fGaussianBlurY, fAnimate);
        style.fGaussianBlurY = !p.IsEmpty()
            ? (nx < 0 ? 0 : nx)
            : org.fGaussianBlurY;
            break;
        }
#ifdef _VSMOD // patch m002. Z-coord
        case Tag_stagger:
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
            break;
        }
        case Tag_vert:
        {
            // \vert1 (or \vert): the font's own vertical letters; \vert2: and Latin letters upright; \vert0: Windows' @
            const int n = p.IsEmpty() ? 1 : wcstol(p, NULL, 10);
            if(!fAnimate && n >= 0 && n <= 2) style.mod_vert = n;
            break;
        }
        case Tag_embolden:
        {
            // one value counts for both. A thousand script pixels are more than any letter's stroke
            auto most = [](double v) { return max(-1000.0, min(v, 1000.0)); };
            const double x = most(TagNumber(p)), y = params.GetCount() > 1 && !params[1].IsEmpty() ? most(TagNumber(params[1])) : x;
            style.mod_emboldenX = !p.IsEmpty() ? CalcAnimation(x, style.mod_emboldenX, fAnimate) : org.mod_emboldenX;
            style.mod_emboldenY = !p.IsEmpty() ? CalcAnimation(y, style.mod_emboldenY, fAnimate) : org.mod_emboldenY;
            break;
        }
        case Tag_z:
        {
            double dst = TagNumber(p) * 80;
            double nx = CalcAnimation(dst, style.mod_z, fAnimate);
            style.mod_z = !p.IsEmpty() ? nx : org.mod_z;
            break;
        }
        case Tag_ortho:// vpatch v001. Orthogonal projection
        {
            int n = wcstol(p, NULL, 10);
            style.mod_ortho = !p.IsEmpty()
                ? (n == 0 ? false : n == 1 ? true : org.mod_ortho)
                : org.mod_ortho;
            if(!fAnimate) sub->m_cam.ortho = style.mod_ortho; // for a \camera line
            break;
        }
        case Tag_blend: // vpatch v003. blending mode
        {
            MOD_BLEND mode = BlendByName(p, org.mod_blendMode);
            style.mod_blendMode = !p.IsEmpty()
                ? mode
                : org.mod_blendMode;
            break;
        }
#endif
        case Tag_curve: // read behind a move and in a \t (CurveOf)
        case Tag_plate: case Tag_tail: case Tag_sticker: case Tag_extrude: case Tag_sweep: case Tag_marker: // presets, above
        case Tag_smoke: case Tag_liquid: case Tag_ink: // left out by the split
        case Tag_none:
            break;
        }
#pragma warning(pop)
    }

//	return(nUnrecognizedTags < nTags);
    return(true); // there are ppl keeping coments inside {}, lets make them happy now
}

bool CRenderedTextSubtitle::ParseHtmlTag(CSubtitle* sub, CStringW str, STSStyle& style, STSStyle& org, std::vector<HtmlFont>& fonts)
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
            HtmlFont was = { style.fontName, style.fontSize, {}, false, false, style.outlineWidthX, style.outlineWidthY, style.shadowDepthX, style.shadowDepthY };
            memcpy(was.colors, style.colors, sizeof(was.colors));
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
                    was.outline = true;
                }
                else if(attribs[i] == L"shadow-color")
                {
                    nColor = 3;
                }
                else if(attribs[i] == L"shadow-level")
                {
                    style.shadowDepthX = style.shadowDepthY = wcstol(params[i], NULL, 10);
                    was.shadow = true;
                }

                if(nColor >= 0 && nColor < 4)
                    style.colors[nColor] = ParseHtmlColor(params[i]);
            }
            fonts.push_back(was);
        }
        else if(!fonts.empty())
        {
            // back to the <font> around this one (from Masaiki, xy-VSFilter 74f64ea)
            const HtmlFont& was = fonts.back();
            style.fontName = was.name;
            style.fontSize = was.size;
            memcpy(style.colors, was.colors, sizeof(style.colors));
            if(was.outline) style.outlineWidthX = was.outlineX, style.outlineWidthY = was.outlineY;
            if(was.shadow) style.shadowDepthX = was.shadowX, style.shadowDepthY = was.shadowY;
            fonts.pop_back();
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
        EndSyllable(m_kticks + wcstol(params[0], NULL, 10) * 10000.0);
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
    CString fpath = !m_resPath.IsEmpty() && !IsNetworkName(m_resPath) ? m_resPath : m_path.Left(max(m_path.ReverseFind('\\'), m_path.ReverseFind('/')) + 1);
    for(ptrdiff_t k = 0, j = mod_images.GetCount(); k < j; k++)
    {
        if(mod_images[k].filename == name || mod_images[k].filename == fpath + name)
        {
            out = mod_images[k];
            return true;
        }
    }
#if !defined(VMOD_PORTABLE) || defined(VMOD_CSRI)
#ifdef VMOD_CSRI
    if(!m_fileImages) return false;
#endif
    if(IsNetworkName(name) || name.IsEmpty()) return false;
    MOD_PNGIMAGE t_temp;
    if((!fpath.IsEmpty() && !IsNetworkName(fpath + name) && t_temp.initImage(fpath + name, PictureRoom()))
       || t_temp.initImage(name, PictureRoom())) // beside the script, then as it is named
    {
        out = t_temp;
        KeepImage(t_temp);
        return true;
    }
#endif

    return false;
}
#endif

// \k and its fellows count in hundredths of a second. The syllables of a line are added up in ticks of 100 ns, so that a
// fraction of one goes on in the next, and a syllable begins and ends on whole milliseconds. (from Masaiki's VSFilterMod,
// 15e80fd2)
void CRenderedTextSubtitle::EndSyllable(double ticks)
{
    m_kticks = llround(max(-2e13, min(2e13, ticks)));
    m_kend = (int)(m_kticks / 10000);
    m_syllableOpened = true;
}

void CRenderedTextSubtitle::AddSyllable(int type, const CStringW& length)
{
    m_ktype = type;
    m_kstart = m_kend;
    EndSyllable((double)m_kticks + (length.IsEmpty() ? 10000000 : llround(TagNumber(length) * 100000)));
}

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

// Whether a tag in a \t has to wait, since the \t has not begun. at once: it is one that changes at the \t's beginning, not
// on the way (a picture gives way to a gradient, another seed). What goes from one value to another doesn't wait where
// a curve stands behind the \t: the curve has a value before its beginning too
bool CRenderedTextSubtitle::Waits(bool fAnimate, bool atOnce) const
{
    return fAnimate && m_time < m_animStart && (atOnce || !m_animCurve);
}

double CRenderedTextSubtitle::CalcChannel(double dst, double src, bool fAnimate, double top)
{
    const double v = CalcAnimation(dst, src, fAnimate);
    if(!fAnimate || !m_animCurve) return v; // as ever
    return v < 0 ? 0 : v > top ? top : v;
}

// a fade with a curve behind it: how far the curve has brought it at the line's time, between t1 and t2 (part: 1 and
// 2; it is over when it has no length)
bool CRenderedTextSubtitle::Bent(const Effect* e, int t1, int t2, int part, double& out)
{
    if(!e->curve) return false;
    const double p = m_time < t1 ? 0 : m_time < t2 ? 1.0 * (m_time - t1) / (t2 - t1) : 1;
    out = vsfm::Bounded(e->curve->Eased(e->curveValue, p, t2 - t1, m_time, m_absTime, m_delay, part)); // (not a number: 0)
    return true;
}

// a card's depth as \z counts it: that of its first word, without what a curve behind its move has added for this frame
static double CardDepth(const CSubtitle* s)
{
    if(s->IsEmpty() || s->GetHead()->IsEmpty()) return 0;
    return s->GetHead()->GetHead()->m_style.mod_z / 80 - s->m_deepened;
}

// A curve behind a card's own move may lay how deep it goes as well: by so much the card then goes deeper (m_deeper)
CPoint CRenderedTextSubtitle::PlaceOf(CSubtitle* s, int effect)
{
    vsfm::made::Move way = WayOf(s, effect, m_delay, (double)m_absTime - m_time);
    const bool card = effect == EF_MOVE && s->m_f3d;
    if(card) way.depth = CardDepth(s);
    int x, y;
    way.At(m_time, x, y, card ? &s->m_deeper : NULL);
    return CPoint(x, y);
}

#ifdef _VSMOD
// Product rule for nested/sequential transforms. Keep only the local velocity,
// measured in script units per millisecond. No previous frame or extra glyphs.
double CRenderedTextSubtitle::AnimationRate(double src, double dst, double previous)
{
    const int a = m_animStart, b = m_animEnd ? m_animEnd : m_delay;
    if(m_time < a) return previous;
    if(m_time >= b || b <= a) return 0;
    const double span = (double)b - a, t = (m_time - (double)a) / span;
    if(!m_animCurve && m_animAccel == 1)
        return (1 - t) * previous + (dst - src) / span;
    auto progress = [&](int off)
    {
        const double p = (m_time + (double)off - a) / span;
        return m_animCurve ? vsfm::Bounded(m_animCurve->Eased(m_animCurveValue, p, b - a, m_time + off,
                    vsfm::ToInt((double)m_absTime + off), m_delay)) : vsfm::Bounded(pow(p, m_animAccel));
    };
    const int before = m_time > a ? -1 : 0;
    const double step = (progress(1) - progress(before)) / (1 - before);
    return (1 - progress(0)) * previous + (dst - src) * step;
}

void CWord::SetLineBlur(const float motion[2][6], float open, float close)
{
    if(mMotionOn == FlatMotion && mSh0 == open && mSh1 == close && !memcmp(mMo, motion, sizeof(mMo))) return;
    const bool affine = motion[1][1] || motion[1][2] || motion[1][4] || motion[1][5];
    const double span = max(fabs(open), fabs(close));
    const bool on = close > open && (affine || span * max(max(fabs(motion[0][0]), fabs(motion[0][3])),
                                                           max(fabs(motion[1][0]), fabs(motion[1][3]))) >= 0.0625);
    if(!on && !mMotionOn) return;
    memcpy(mMo, motion, sizeof(mMo));
    mSh0 = open;
    mSh1 = close;
    mMotionOn = on ? (affine ? AboutOrigin : FlatMotion) : Still;
    mKeepSharp = on ? Patterned() : 0;
    m_motionDirty = true;
}

// The same motion field as a camera shutter, in frame pixels. Its two halves
// are offsets toward the past and future. For a constant velocity they are
// exact opposites, independent of position and of subpixel rounding.
void CRenderedTextSubtitle::PrepareLineBlur(CSubtitle* s, double fps, REFERENCE_TIME rt)
{
    auto& b = s->blur;
    if(m_time >= b.from && m_time <= b.until && fps == b.cachedFps) return;
    b.cachedFps = fps;
    b.from = 1;
    b.until = 0;
    const bool automatic = b.mode == CSubtitle::LineBlur::Shutter;
    const double frame = fps >= 1 && fps <= 1000 ? 1000. / fps : 40.;
    const double open = automatic ? (b.phased ? b.phase : -b.angle * .5) / 360. : -.5;
    const double close = open + (automatic ? b.angle / 360. : 1.);
    double dx[2] = {}, dy[2] = {};
    if(!automatic)
    {
        b.from = 0;
        b.until = m_delay;
        const double a = b.angle * CAM_PI / 180;
        dx[1] = cos(a) * b.length * s->m_scalex;
        dy[1] = sin(a) * b.length * s->m_scaley;
        if(fabs(dx[1]) < 1e-6) dx[1] = 0;
        if(fabs(dy[1]) < 1e-6) dy[1] = 0;
        dx[0] = -dx[1]; dy[0] = -dy[1];
    }
    else if(const Effect* e = s->m_effects[EF_MOVE])
    {
        int a = min(e->t[0], e->t[1]), z = max(e->t[0], e->t[1]);
        if(a <= 0 && z <= 0) a = 0, z = m_delay;
        if(e->param[0] == 0 && !e->curve)
        {
            if(z > a)
            {
                // Reuse the vector while the whole shutter stays in the same
                // linear segment. A seek outside it re-evaluates both ends.
                const double first = a - min(0., open) * frame;
                const double last = z - max(0., close) * frame;
                if(m_time >= first && m_time <= last)
                {
                    b.from = (int)ceil(first);
                    b.until = (int)floor(last);
                }
                // The whole exposure can also fall before or after the move.
                // Keep those stationary intervals separate from the moving one.
                else if(m_time + max(0., close) * frame <= a)
                {
                    b.from = 0;
                    b.until = (int)floor(a - max(0., close) * frame);
                }
                else if(m_time + min(0., open) * frame >= z)
                {
                    b.from = (int)ceil(z - min(0., open) * frame);
                    b.until = m_delay;
                }
                LinearDisplacement(e,a,z,m_time,frame,open,close,dx,dy);
            }
        }
        else
        {
            // Use the same path, clock and endpoint rounding as PlaceOf,
            // including a curve which supplies its own coordinates.
            const auto way = WayOf(s, EF_MOVE, m_delay, (double)m_absTime - m_time);
            int x, y;
            way.At(m_time, x, y);
            for(int i = 0; i < 2; ++i)
            {
                const double dt = (i ? max(0., close) : min(0., open)) * frame;
                if(dt == 0) continue;
                int px, py;
                way.At(m_time + dt, px, py);
                dx[i] = (px - (double)x) * frame / (8. * fabs(dt));
                dy[i] = (py - (double)y) * frame / (8. * fabs(dt));
            }
        }
    }

    const bool turning = automatic && (b.rate[0] || b.rate[1] || b.rate[2]);
    for(POSITION lp = s->GetHeadPosition(); lp; )
    {
        CLine* line = s->GetNext(lp);
        for(POSITION wp = line->GetHeadPosition(); wp; )
        {
            CWord* w = line->GetNext(wp);
            const STSStyle& st = w->m_style;
            const bool shake = automatic && st.mod_jitter.enabled;
            if(shake || turning) { b.from = 1; b.until = 0; }
            const CPoint jit = shake ? w->JitterAt(rt) : CPoint(0, 0);
            float mo[2][6] = {};
            for(int i = 0; i < 2; ++i)
            {
                double x = dx[i], y = dy[i];
                const double side = i ? max(0., close) : min(0., open);
                if(shake && side != 0)
                {
                    CPoint q = w->JitterAt(rt + (REFERENCE_TIME)round(side * frame * 10000));
                    x += (q.x - (double)jit.x) / (8 * fabs(side));
                    y += (q.y - (double)jit.y) / (8 * fabs(side));
                }
                if(turning || (automatic && s->m_effects[EF_ORG] && st.fontAngleZ))
                {
                    ApplyMotionRates(st,b.rate,s->m_effects[EF_ORG] != nullptr,frame,i,x,y,mo[i]);
                }
                mo[i][0] = (float)max(-4000., min(4000., x));
                mo[i][3] = (float)max(-4000., min(4000., y));
            }
            w->SetLineBlur(mo, (float)open, (float)close);
        }
    }
}
#endif

void CRenderedTextSubtitle::ReadCurve(const CStringW& tags)
{
    using namespace vsfm::made;
    m_animCurve.reset();
    const std::shared_ptr<const SSATagBlock> block = GetSSATagBlock(tags);
    for(size_t i = 0; i < block->tags.size(); i++) // the last one counts
        CurveOf(block->tags[i], m_made, m_animCurve, m_animCurveValue);
    EvaluateCurve();
}

void CRenderedTextSubtitle::EvaluateCurve()
{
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
#if defined(__EMSCRIPTEN__) && defined(VMOD_ACCEL)
    std::vector<float>* storage;
    const vsfm::made::Word* word;
    int height;

    void Blank(int, int, int) override {} // Field() supplies a zero border
    float* Field(int x, int y, int w, int h) override
    {
        // Cropping must also preserve the comparison with the original
        // glyph. Only remove rows and columns where both fields are zero.
        const bool crop = (x - 1 <= x0 || x - 1 <= word->x) &&
                          (y - 1 <= y0 || y - 1 <= word->y) &&
                          (x + w + 1 >= x0 + pitch || x + w + 1 >= word->x + word->w) &&
                          (y + h + 1 >= y0 + height || y + h + 1 >= word->y + word->h);
        if(crop)
        {
            x0 = x - 1;
            y0 = y - 1;
            pitch = w + 2;
            height = h + 2;
        }
        storage->assign((size_t)pitch * height, 0.0f);
        to = storage->data();
        return crop ? to : nullptr;
    }
#endif
    void Run(int x, int y, int n, const float* const c[4]) override
    {
        float* const d = to + (ptrdiff_t)pitch * (y - y0) + (x - x0);
        for(int k = 0; k < n; k++) d[k] = c[0][k];
    }
};

// what the script's own tags are told of the line and the frame: no video yet
vsfm::made::Scene CRenderedTextSubtitle::SceneOf(const CSubtitle* s, const SubPicDesc& spd) const
{
    const vsfm::made::Scene scene = { s->m_scalex, s->m_scaley, m_dstScreenSize.cx, m_dstScreenSize.cy, spd.w, spd.h, (float)m_time, (float)m_absTime,
                                      (float)m_delay, NULL, 0, 0, 0, MoveOf(s, m_delay, (double)m_absTime - m_time), false, s->m_facts };
    return scene;
}

void CRenderedTextSubtitle::ShapeMade(CSubtitle* s, SubPicDesc& spd, CPoint p2, CPoint org, CPoint org2)
{
    using namespace vsfm::made;
    const int kBeyond = 64; // how far beyond the frame an outline goes, so that its border there is not seen
    vsfm::made::Scene scene = SceneOf(s, spd);
    int nowX, nowY, atX, atY;
    scene.move.At(m_time, nowX, nowY);
    scene.move.At(0, atX, atY);
    auto paint = [&](CWord* w, CPoint at)
    {
        w->Paint(at, org2);
    };
    std::vector<BYTE> copy;
    std::vector<float> field;
    std::vector<std::pair<int, int> > points;
    std::vector<char> begins;
    CPoint p = p2;
    for(POSITION lp = s->GetHeadPosition(); lp; )
    {
        CLine* l = s->GetNext(lp);
        p.x = s->LeftOf(l, org);
        int x = p.x;
        for(POSITION wp = l->GetHeadPosition(); wp; )
        {
            CWord* w = l->GetNext(wp);
            if(w->m_fLineBreak) break;
            const CPoint at = l->PlaceOf(w, CPoint(x, p.y));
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
                word.look = w->mLook.get();

                int box[4];
                LayerArea(u, scene, word, box);
                const int x0 = max(box[0], -kBeyond), y0 = max(box[1], -kBeyond), x1 = min(box[2], spd.w + kBeyond), y1 = min(box[3], spd.h + kBeyond);
                if(x1 <= x0 || y1 <= y0) continue;
                int W = x1 - x0 + 2, H = y1 - y0 + 2; // with a pixel of nothing all round
                FieldRows to;
                to.x0 = x0 - 1;
                to.y0 = y0 - 1;
                to.pitch = W;
#if defined(__EMSCRIPTEN__) && defined(VMOD_ACCEL)
                to.storage = &field;
                to.height = H;
                to.word = &word;
                to.to = nullptr;
                if(u.tag->native) to.Field(x0, y0, W - 2, H - 2);
#else
                field.assign((size_t)W * H, 0.0f);
                to.to = &field[0];
#endif
                if(!PaintLayer(u, scene, word, x0, y0, x1 - x0, y1 - y0, to)) continue;
#if defined(__EMSCRIPTEN__) && defined(VMOD_ACCEL)
                W = to.pitch;
                H = to.height;
#endif

                // the glyphs as they are: they keep their own outline, which is finer
                bool same = true;
                for(int r = 0; r < H && same; r++)
                    for(int c = 0; c < W && same; c++)
                    {
                        const int gx = to.x0 + c - word.x, gy = to.y0 + r - word.y;
                        const float g = gx >= 0 && gy >= 0 && gx < word.w && gy < word.h ? word.cover[word.pitch * gy + gx * 2] * (1.0f / kCovered) : 0.0f;
                        const float d = field[(size_t)W * r + c] - g;
                        same = d < 0.01f && d > -0.01f;
                    }
                if(same) continue;
                Trace(&field[0], to.x0, to.y0, W, H, points, begins);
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
        p.x = s->LeftOf(l, org);
        int x = p.x;
        for(POSITION wp = l->GetHeadPosition(); wp; )
        {
            CWord* w = l->GetNext(wp);
            if(w->m_fLineBreak) break;
            const CPoint at = l->PlaceOf(w, CPoint(x, p.y));
            x += w->m_width;
            if(w->m_fWhiteSpaceChar) continue;
            w->Paint(at, org2);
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
    word.look = places[0].w->mLook.get();
    word.whole = true;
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

    vsfm::made::Scene scene = SceneOf(s, spd);
    const float light = Rasterizer::s_hdrPass > 1 || Rasterizer::s_hdrPass < 0 ? Rasterizer::HdrFactor(first->mod_grad.hdr[0]) : -1.0f;
#if VSFM_WEB_CANVAS
    if(DrawList* const list = DrawList::Current())
    {
        if(first->mod_grad.maskOn == 2) list->Early(Rasterizer::LayerOf(first->mod_grad.matteName));
        bool early = first->mod_grad.maskOn == 2 && first->mod_grad.matteChan >= MOD_GRADIENT::Front;
        for(const Use& u : s->m_layers->uses) early = early || u.tag->on == on && u.tag->Reads(pVideo);
        if(early) list->WorkOff(DrawList::Layers);
    }
#endif
    // a \mask(name) covers the layers as well: that of the line's first word
    MOD_GRADIENT matte = first->mod_grad;
    Rasterizer::FindMatte(matte, spd.bits);
    const CWord* const lead = places[0].w;
    const CardPlane card = matte.maskOn == 2 && lead->mLit.geo ? CardPlane(lead->mLit) : CardPlane();
    if(!card.Flat()) matte.matteOwn = &card;
    for(int k = 0; k < 2; k++) matte.matteFrom[k] = lead->mMatteFrom[k];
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
                w->Paint(at, org2);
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
                if(shaped || at != places[i].at) w->Paint(places[i].at, org2);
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
// deep: the same for lengths into the scene
static void ScaleEffectSizes(MOD_GRADIENT& g, double s, double deep)
{
    if(g.maskOn == 2 && g.matteChan > 5)
    {
        g.maskLo = (float)(g.maskLo * deep);
        g.maskHi = (float)(g.maskHi * deep);
    }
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

#ifdef _VSMOD
// Only accept shutter overrides when the line renderer provides that effect.
#ifndef VSFM_LINE_MOTION
#define VSFM_LINE_MOTION 0
#endif
#include "VectorOverrides.inl"
#endif

void CRenderedTextSubtitle::ApplyPAR(STSStyle& stss) const
{
    if(m_ePARCompensationType == EPCTUpscale)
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
}

void CRenderedTextSubtitle::DrawingScaleFor(int relativeTo, double& sx, double& sy) const
{
    // The Windows Release renderer multiplies by the reciprocal. Preserve
    // that rounding before truncating override coordinates to eighths. Even
    // equal input and output dimensions can give the value just below one.
    sx = m_dstScreenSize.cx > 0 ? (relativeTo == 1 ? m_vidrect.Width() : m_size.cx) * (1.0 / (m_dstScreenSize.cx * 8.0)) : 1.0;
    sy = m_dstScreenSize.cy > 0 ? (relativeTo == 1 ? m_vidrect.Height() : m_size.cy) * (1.0 / (m_dstScreenSize.cy * 8.0)) : 1.0;
}

#ifdef _VSMOD
// Only one drawing with an explicit position and a single opening block.
// All animated channels must start from explicit script values, even on
// backwards seeks. The optional plan only covers disjoint transforms
// with one shared time interval and one inline curve per step.
static bool FixedDrawingLayout(CSubtitle* sub,const CStringW& str)
{
    if(!sub->m_fAnimated || sub->stableUntil>=0 || sub->m_repaint || sub->m_textLayout ||
       sub->m_fShaken || sub->m_fMade || sub->m_f3d || sub->m_fOccl || sub->m_stagger ||
       sub->m_layers || sub->m_pClipper || sub->blur.track || sub->blur.mode!=CSubtitle::LineBlur::Off ||
       !sub->m_effects[EF_MOVE] || sub->GetCount()!=1 || sub->GetHead()->GetCount()!=1) return false;
    auto* w=dynamic_cast<CPolygon*>(sub->GetHead()->GetHead());
    if(!w || !w->FixedPath() || str.IsEmpty() || str[0]!=L'{' || str.Find(L'{',1)>=0) return false;
    const int close=str.Find(L'}');
    if(close<=1 || str.Find(L'<',close+1)>=0 || w->Text()!=str.Mid(close+1)) return false;
    const auto& st=w->m_style;
    const auto& g=st.mod_grad;
    if(st.borderStyle || st.shadowDepthX || st.shadowDepthY || st.fBlur || st.fGaussianBlurX ||
       st.fGaussianBlurY || st.mod_jitter.enabled || st.mod_blendMode!=BLEND_NORMAL ||
       g.dither || g.maskOn || g.borders || g.made || g.raysK || g.mode[0] || g.mode[1] ||
       g.mode[2] || g.mode[3]) return false;

    const auto block=GetSSATagBlock(str.Mid(1,close-1));
    auto field=[](TagId id) -> unsigned {
        switch(id)
        {
        case Tag_fscx: return 1;
        case Tag_fscy: return 2;
        case Tag_bord: return 4;
        case Tag_1a: return 8;
        case Tag_3a: return 16;
        default: return 0;
        }
    };
    CPolygon::DrawingPlan plan;
    auto value=[](CPolygon::DrawingPlan::Values& v,unsigned bit,const CStringW& p,bool target) {
        if(bit==8) v.body=BYTE(wcstol(p,nullptr,16)&255);
        else if(bit==16) v.edge=BYTE(wcstol(p,nullptr,16)&255);
        else
        {
            double d=TagNumber(p);
            if(!target && d<0) d=0;
            if(bit==1) v.x=d;
            if(bit==2) v.y=d;
            if(bit==4) v.pen=d;
        }
    };
    unsigned initial=0,animated=0;
    int count=0;
    bool placed=false,draw=false,canPlan=true;
    for(const auto& tag:block->tags)
    {
        if(tag.made || tag.preset || tag.full) return false;
        if(tag.id==Tag_pos)
        {
            if(placed || tag.params.size()!=2) return false;
            placed=true;
        }
        else if(tag.id==Tag_t)
        {
            if(tag.params.empty() || tag.params.size()>4) return false;
            const auto inside=GetSSATagBlock(tag.params.back());
            canPlan=canPlan && count<3 && tag.tilde && tag.params.size()==3 && tag.params.back().GetLength()<=512;
            if(canPlan)
            {
                const int a=int(TagNumber(tag.params[0])), b=int(TagNumber(tag.params[1]));
                if(!count) { plan.start=a; plan.end=b; }
                else if(a!=plan.start || b!=plan.end) canPlan=false;
            }
            bool curve=false;
            for(const auto& part:inside->tags)
            {
                if(part.made || part.preset) return false;
                if(part.id==Tag_curve && part.full && !part.curve.IsEmpty())
                {
                    if(canPlan)
                    {
                        std::shared_ptr<const vsfm::made::Tag> program;
                        float params[vsfm::made::kMostParams*4];
                        canPlan=!curve && CurveOf(part,{},program,params) && program->params.empty();
                        if(canPlan) plan.curve[count]=program;
                    }
                    curve=true;
                    continue;
                }
                const auto bit=field(part.id);
                if(!(initial&bit) || part.full || part.params.size()!=1 || part.params[0].IsEmpty()) return false;
                canPlan=canPlan && !(animated&bit);
                if(canPlan)
                {
                    value(plan.dst,bit,part.params[0],true);
                    plan.fields[count]|=BYTE(bit);
                }
                animated|=bit;
            }
            canPlan=canPlan && curve && plan.fields[count];
            ++count;
        }
        else
        {
            if(tag.params.size()!=1 || tag.params[0].IsEmpty()) return false;
            if(tag.id==Tag_p)
            {
                if(draw) return false;
                draw=true;
            }
            else if(auto bit=field(tag.id))
            {
                canPlan=canPlan && !(animated&bit);
                if(canPlan) value(plan.src,bit,tag.params[0],false);
                initial|=bit;
            }
            else if(tag.id!=Tag_an && tag.id!=Tag_1c && tag.id!=Tag_3c && tag.id!=Tag_c) return false;
        }
    }
    // Border sizes are converted from script units after the block.
    if(!placed || !draw || !(initial&4) || !(animated&7)) return false;
    if(canPlan) w->m_drawingPlan.reset(new CPolygon::DrawingPlan(std::move(plan)));
    return true;
}

void CRenderedTextSubtitle::ReplayTextLayout(CSubtitle* sub)
{
    // Rebuild from the original inputs, including on a backwards seek.
    // Steps can target the same field successively. Within one step every
    // channel is independent. Use the parser's own easing and conversions.
    const auto& plan = *sub->m_textLayout;
    auto* line = sub->GetHead();
    auto* word = static_cast<CText*>(line->GetHead());
    auto& st = word->m_style;
    st.fontScaleX = plan.x;
    st.fontScaleY = plan.y;
    st.fontAngleZ = plan.z;
    st.alpha[0] = plan.alpha;
    using Step = CSubtitle::TextLayout::Step;
    for(int i=0; i<plan.count; ++i)
    {
        const auto& step = plan.steps[i];
        m_animStart = step.start;
        m_animEnd = step.end;
        m_animAccel = step.accel;
        m_animCurve = step.curve;
        if(m_animCurve)
        {
            memset(m_animCurveValue,0,sizeof(m_animCurveValue));
            EvaluateCurve();
        }
        if(step.fields & Step::ScaleX)
        {
            const double n=CalcAnimation(step.x,st.fontScaleX,true);
            st.fontScaleX=n<0 ? 0 : n;
        }
        if(step.fields & Step::ScaleY)
        {
            const double n=CalcAnimation(step.y,st.fontScaleY,true);
            st.fontScaleY=n<0 ? 0 : n;
        }
        if(step.fields & Step::Rotation) st.fontAngleZ=CalcAnimation(step.z,st.fontAngleZ,true);
        if(step.fields & Step::Alpha)
            st.mod_grad.alphas[0]=st.alpha[0]=(BYTE)CalcChannel(step.alpha,st.alpha[0],true);
    }
    m_animCurve.reset();
    word->LayoutAgain(plan.size);
    line->m_width = word->m_width;
    line->m_ascent = max(0,word->m_ascent);
    line->m_descent = max(0,word->m_descent);
    sub->PlaceBox(m_size,plan.margins,CSize(max(0,line->m_width+line->m_borderX),line->m_ascent+line->m_descent));
    sub->m_frame = m_frames;
}
#endif

CSubtitle* CRenderedTextSubtitle::GetSubtitle(int entry)
{
    CSubtitle* sub;
    if(m_subtitleCache.Lookup(entry, sub))
    {
#ifdef _VSMOD
        if(sub->m_pathLayout && sub->m_frame!=m_frames)
        {
            auto* line=sub->GetHead();
            auto* w=static_cast<CPolygon*>(line->GetHead());
            auto& st=w->m_style;
            m_animStart=m_animEnd=0;
            m_animAccel=1;
            m_animCurve.reset();
            m_animEased=0;
            m_nPolygon=m_polygonBaselineOffset=0;
            auto& plan=w->m_drawingPlan;
            std::shared_ptr<const vsfm::made::Tag> curves[3];
            // Acquire all programs before changing any channel.
            for(int i=0;plan && i<3 && plan->fields[i];++i)
                if(!(curves[i]=plan->curve[i].lock())) plan.reset();
            if(plan)
            {
                const auto& a=plan->src;
                const auto& b=plan->dst;
                st.outlineWidthX=st.outlineWidthY=a.pen;
                m_animStart=plan->start;
                m_animEnd=plan->end;
                memset(m_animCurveValue,0,sizeof(m_animCurveValue));
                auto tween=[&](double src,double dst) {
                    const double d=CalcAnimation(dst,src,true);
                    return d<0 ? 0. : d;
                };
                for(int i=0;i<3 && curves[i];++i)
                {
                    m_animCurve=std::move(curves[i]);
                    EvaluateCurve();
                    const unsigned bits=plan->fields[i];
                    if(bits&1) st.fontScaleX=tween(a.x,b.x);
                    if(bits&2) st.fontScaleY=tween(a.y,b.y);
                    if(bits&4) st.outlineWidthX=st.outlineWidthY=tween(a.pen,b.pen);
                    if(bits&8) st.mod_grad.alphas[0]=st.alpha[0]=BYTE(CalcChannel(b.body,a.body,true));
                    if(bits&16) st.mod_grad.alphas[2]=st.alpha[2]=BYTE(CalcChannel(b.edge,a.edge,true));
                }
                m_animCurve.reset();
            }
            else
            {
                const CStringW text=GetStrW(entry,true);
                ParseSSATag(sub,text.Mid(1,text.Find(L'}')-1),st,st);
            }
            st.outlineWidthX*=(m_fScaledBAS ? sub->m_scalex : 1)*8;
            st.outlineWidthY*=(m_fScaledBAS ? sub->m_scaley : 1)*8;
            w->LayoutDrawing();
            line->m_width=w->m_width;
            line->m_ascent=max(0,w->m_ascent);
            line->m_descent=0;
            line->m_borderX=int(st.outlineWidthX+.5);
            line->m_borderY=int(st.outlineWidthY+.5);
            sub->m_topborder=sub->m_bottomborder=line->m_borderY;
            // PlaceLine replaces the origin of an explicitly positioned
            // drawing, retaining only the width and height from MakeLines.
            sub->m_rect=CRect(0,0,max(0,line->m_width+line->m_borderX),line->m_ascent);
            sub->m_frame=m_frames;
        }
        if(sub->m_textLayout && sub->m_frame != m_frames) ReplayTextLayout(sub);
        if(sub->m_fAnimated && !sub->m_repaint && m_time >= sub->stableFrom && m_time <= sub->stableUntil &&
           (!sub->centreSide || sub->centreSide == CentreSide(sub, PlaceOf(sub, EF_MOVE).y, m_vidrect.top)))
            sub->m_frame = m_frames;
        if(sub->m_repaint && sub->m_frame != m_frames)
        {
            // Re-evaluate from the original channels even on backward seeks.
            // Every recorded target is explicit, so the parser never needs a
            // style fallback. Keep using its channel rounding and time rules.
            STSStyle& st = sub->GetHead()->GetHead()->m_style;
            const CSubtitle::Repaint& base = *sub->m_repaint;
            if(!base.clipOnly && !base.steps.empty())
            {
                memcpy(st.colors, base.colors, sizeof(st.colors));
                memcpy(st.alpha, base.alpha, sizeof(st.alpha));
                if(base.pulse && !base.primaryPulse)
                    st.mod_grad.borderAlpha = sub->m_layerAlpha = base.alpha[0];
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
                if(base.pulseCurve && base.steps.size() == 1)
                {
                    // PulseReplayable established an explicit starting
                    // alpha. No gradient, outline or layer can override it.
                    // Use the parser's timing, clipping and byte conversion.
                    // Adjacent layers often differ only in geometry. Match
                    // the inline program's owner and all inputs to Eased and
                    // CalcChannel, including the line and absolute clocks.
                    // Inline programs are shared by formula, never aliased.
                    auto& last = m_lastPulse;
                    const auto& curve = base.pulseCurve;
                    if(last.curve.owner_before(curve) || curve.owner_before(last.curve) ||
                       last.start != step.start || last.end != step.end ||
                       last.time != m_time || last.absolute != m_absTime || last.delay != m_delay ||
                       last.source != base.alpha[0] || last.target != step.target)
                    {
                        m_animCurve = curve;
                        memset(m_animCurveValue, 0, sizeof(m_animCurveValue));
                        EvaluateCurve();
                        last.result = (BYTE)CalcChannel(step.target, base.alpha[0], true);
                        last.curve = curve;
                        last.start = step.start;
                        last.end = step.end;
                        last.time = m_time;
                        last.absolute = m_absTime;
                        last.delay = m_delay;
                        last.source = base.alpha[0];
                        last.target = step.target;
                    }
                    const BYTE alpha = last.result;
                    st.mod_grad.alphas[0] = st.alpha[0] = alpha;
                    if(!base.primaryPulse)
                    {
                        st.mod_grad.borderAlpha = sub->m_layerAlpha = alpha;
                        for(int i = 1; i < 4; ++i)
                            st.mod_grad.alphas[i] = st.alpha[i] = alpha;
                    }
                }
                else
                {
                    if(step.curve) ReadCurve(step.tags);
                    ParseSSATag(sub, step.tags, st, st, true, 1);
                }
                m_animCurve.reset();
            }
            for(int i=0; i<4; ++i)
                if(st.mod_grad.mode[i] == 3)
                {
                    MOD_NOISE& n = st.mod_grad.noise[i];
                    n.z = (float)(m_absTime / 1000.0 * n.speed);
                }
            if(base.paint)
            {
                ScaleEffectSizes(st.mod_grad, sub->m_scaley, (sub->m_scalex + sub->m_scaley) / 2);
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

    CStringW str = GetStrW(entry, true);
#ifdef _VSMOD
    // A transform can come before the shutter in the override block.
    sub->blur.track = str.Find(L"motionblur") >= 0;
#endif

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
    if(!layout) ApplyPAR(stss);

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
        DrawingScaleFor(stss.relativeTo,sub->m_scalex,sub->m_scaley);
    }
    if(layout)
    {
        sub->m_layoutx = (stss.relativeTo == 1 ? m_vidrect.Width() : m_size.cx) / (m_layoutRes.cx * 8.0);
        sub->m_layouty = (stss.relativeTo == 1 ? m_vidrect.Height() : m_size.cy) / (m_layoutRes.cy * 8.0);
    }
    double par = sub->m_layouty > 0 ? sub->m_layoutx / sub->m_layouty : 1;
    const bool named = sub->m_layouty > 0 && par > 0.01 && par < 100; // (no picture is of such a shape)
    if(!named) par = 1, sub->m_layoutx = sub->m_layouty = 0;
    // what a border or a shadow counts in
    const double borderx = m_fScaledBAS ? sub->m_scalex : named ? sub->m_layoutx : 1;
    const double bordery = m_fScaledBAS ? sub->m_scaley : named ? sub->m_layouty : 1;
    // ... and a blur: pixels of the video, whatever ScaledBorderAndShadow says, as in the other VSFilterMods, xy-VSFilter
    // and libass; of LayoutRes where the script names it
    double blurx, blury;
    BlurScale(blurx, blury);
    if(named) blurx = sub->m_layoutx, blury = sub->m_layouty;

    m_animStart = m_animEnd = 0;
    m_animAccel = 1;
    m_animCurve.reset();
    m_animEased = 0;
    m_ktype = m_kstart = m_kend = 0;
    m_kticks = 0;
    m_syllableOpened = false;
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
    std::vector<HtmlFont> fonts; // the <font> tags that are open
    int first = 0;
#ifdef _VSMOD
    if(!layout && (GetAt(entry).effect.IsEmpty() || GetAt(entry).effect == _T("fx")))
        first = ReadMovingDrawing(sub,str,stss);
#endif
    for(int at = first, i; at < length; at = i)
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
            if(angle < length && angle - at <= kMostHtml && (fParsed = ParseHtmlTag(sub, str.Mid(at + 1, angle - at - 1), stss, orgstss, fonts)))
                at = angle + 1;
        }

        // the text up to the next of the two, or, where a tag was none, with its first letter
        const wchar_t* p = at < length ? wcspbrk(text + at + (fParsed ? 0 : 1), L"{<") : NULL;
        i = p ? int(p - text) : length;
        if(i == at) continue;

        STSStyle tmp;

        tmp = stss;
#ifdef _VSMOD
        tmp.mod_grad.sizes[0] = (float)tmp.fontSize;
        tmp.mod_grad.sizes[1] = (float)tmp.outlineWidthX;
        tmp.mod_grad.sizes[2] = (float)tmp.shadowDepthX;
#endif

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
        tmp.fGaussianBlurX *= blurx;
        tmp.fGaussianBlurY *= blury;
        // \be: so many more passes as the pixels it was written for are larger than those of the frame. It may spread as far
        // as in Masaiki's VSFilterMod and xy-VSFilter
        tmp.beReach = tmp.fBlur > 0 ? min(floor(max(blurx, blury) * sqrt(tmp.fBlur / 4) + 0.5), 1000.0) : 0;
        tmp.fBlur = tmp.fBlur > 0 ? min(tmp.fBlur * (blurx + blury) / 2, 1e6) : 0;
        if(par != 1 && !m_nPolygon)
        {
            // letters have the height the script gives them, and the width that goes with it on the video it was made
            // for. Their spacing is a width of the script, as every place is
            tmp.fontScaleX *= par;
            tmp.fontSpacing /= par;
        }
#ifdef _VSMOD
        ScaleEffectSizes(tmp.mod_grad, sub->m_scaley, (sub->m_scalex + sub->m_scaley) / 2);
        tmp.mod_grad.raysX = (float)(tmp.mod_grad.raysX * sub->m_scalex);
        tmp.mod_grad.raysY = (float)(tmp.mod_grad.raysY * sub->m_scaley);
        for(int k = 0; k < 4; k++)
        {
            tmp.mod_grad.b_images[k].vidx = (float)sub->m_scalex;
            tmp.mod_grad.b_images[k].vidy = (float)sub->m_scaley;
        }
        // \fsvp, \fshp and \jitter move by pixels of the video, or of LayoutRes, as in Masaiki's VSFilterMod, \fsvp by whole
        // eighths of one
        tmp.mod_verticalSpace = trunc(tmp.mod_verticalSpace) * blury;
        tmp.mod_horizontalSpace *= blurx;
        tmp.mod_jitter.scaleX = blurx;
        tmp.mod_jitter.scaleY = blury;
        tmp.mod_emboldenX *= sub->m_scalex;
        tmp.mod_emboldenY *= sub->m_scaley;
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

    // the eye of \frx and \fry counts in the pixels of a blur; letters that are widened are turned as if they were not
    for(POSITION wp = sub->m_words.GetHeadPosition(); wp; ) sub->m_words.GetNext(wp)->SetEye(named ? blury : blurx, blury, par);
#ifdef _VSMOD
    sub->m_camJitter.scaleX = blurx;
    sub->m_camJitter.scaleY = blury;
#endif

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
#ifdef _VSMOD
    if(!sub->m_fAnimated || sub->m_fShaken || sub->m_fMade || sub->m_f3d ||
       sub->GetCount() != 1 || sub->GetHead()->GetCount() != 1 ||
       (!GetAt(entry).effect.IsEmpty() && GetAt(entry).effect != _T("fx")))
        sub->stableUntil = -1;
    if(sub->stableUntil >= 0)
    {
        if(sub->checkLayout)
        {
            if(m_mode != TIME || m_doOverrideStyle || !GetAt(entry).effect.IsEmpty())
                sub->stableUntil = -1;
            else if(str.Find(L"\\t(") < 0)
            {
                if(!PlainMatteWord(sub, str)) sub->stableUntil = -1;
            }
            else if(!TransformAtRest(sub, str, m_time))
            {
                if(!MovingLayoutAtRest(sub, str)) sub->stableUntil = -1;
                else if((sub->m_rect.Height() & 1) && sub->m_scrAlignment >= 4 && sub->m_scrAlignment <= 6)
                    sub->centreSide = CentreSide(sub, PlaceOf(sub, EF_MOVE).y, m_vidrect.top);
            }
        }
        else if(str.Find(L"\\p1") < 0 || str.Find(L"\\t(") < 0 || str.Find(L'<') >= 0)
            sub->stableUntil = -1;
    }
    if(const Effect* way = sub->stableUntil >= 0 && (sub->m_rect.Height() & 1) ? sub->m_effects[EF_MOVE] : NULL)
    {
        // Half of an odd height is rounded towards y = 0. So a line in the middle rows turns about another point above it than
        // below it, and its shape is made anew in every frame if its way goes over y = 0
        const int align = abs(sub->m_scrAlignment), above = sub->m_relativeTo == 1 ? m_vidrect.top : 0;
        if(align >= 4 && align <= 6 && min(way->param[2], way->param[4]) + above <= 1 && max(way->param[2], way->param[4]) + above >= -1)
            sub->stableUntil = -1;
    }
    if(sub->m_repaint)
    {
        // The parser consumes the entire opening block through its first
        // closing brace. A comparison such as p<0.5 in an inline clip
        // curve is inside it. Reject HTML anywhere in the text that follows.
        const bool clipOnly = sub->m_repaint->clipOnly;
        const int textAt = (clipOnly || sub->m_repaint->pulse) ? str.Find(L'}') + 1 : 0;
        if(sub->m_fShaken || sub->GetCount() != 1 || sub->GetHead()->GetCount() != 1 ||
           sub->GetHead()->GetHead()->m_style.borderStyle != 0 || !GetAt(entry).effect.IsEmpty() ||
           str.IsEmpty() || str[0] != '{' || str.Find(L'{', 1) >= 0 || str.Find(L'<', textAt) >= 0)
            sub->m_repaint.reset();
        else if(clipOnly || sub->m_repaint->pulse)
        {
            const Effect* way = sub->m_effects[EF_MOVE];
            const int align = sub->m_scrAlignment, above = sub->m_relativeTo == 1 ? m_vidrect.top : 0;
            // A curve may cross y=0 even when its endpoints do not. Keep
            // the odd-height centre rounding of a freshly placed word.
            const STSStyle& st = sub->GetHead()->GetHead()->m_style;
            const MOD_GRADIENT& g = st.mod_grad;
            const bool unsuitable = sub->m_repaint->pulse &&
                (!way || sub->m_stagger || st.shadowDepthX || st.shadowDepthY ||
                 st.outlineWidthX || st.outlineWidthY || st.mod_blendMode != BLEND_NORMAL ||
                 g.mode[0] || g.mode[1] || g.mode[2] || g.mode[3] || g.maskOn || g.borders || g.made);
            if(unsuitable || sub->m_fMade || sub->m_f3d || sub->m_layers || sub->m_pClipper ||
               (way && (sub->m_rect.Height() & 1) && align >= 4 && align <= 6 &&
                (way->curve || (min(way->param[2], way->param[4]) + above <= 1 &&
                                max(way->param[2], way->param[4]) + above >= -1))))
                sub->m_repaint.reset();
        }
    }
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
    if(sub->m_textLayout)
    {
        auto& plan = *sub->m_textLayout;
        const int close = str.Find(L'}');
        auto* word = sub->GetCount()==1 && sub->GetHead()->GetCount()==1 ?
                     dynamic_cast<CText*>(sub->GetHead()->GetHead()) : nullptr;
        bool transforms = false;
        for(int k=0; k<plan.count; ++k)
            transforms |= (plan.steps[k].fields & ~CSubtitle::TextLayout::Step::Alpha)!=0;
        if(!word || !transforms || !sub->m_fAnimated || !sub->m_effects[EF_MOVE] || sub->m_repaint ||
           !GetAt(entry).effect.IsEmpty() || sub->m_fMade || sub->m_f3d || sub->m_fShaken || sub->m_fOccl ||
           sub->m_stagger || sub->m_pClipper || sub->m_layers || sub->blur.mode!=CSubtitle::LineBlur::Off ||
           plan.size.width<=0 || close<1 || str[0]!=L'{' || str.Find(L'{',1)>=0 ||
           str.Find(L'<',close+1)>=0 || str.Find(L'\\',close+1)>=0 ||
           word->Text()!=str.Mid(close+1) || word->m_fWhiteSpaceChar || word->m_fLineBreak)
            sub->m_textLayout.reset();
        else
        {
            const auto& st = word->m_style;
            const auto& g = st.mod_grad;
            if(st.borderStyle || st.shadowDepthX || st.shadowDepthY || st.outlineWidthX || st.outlineWidthY ||
               st.fBlur || st.fGaussianBlurX || st.fGaussianBlurY || st.mod_jitter.enabled ||
               st.mod_blendMode!=BLEND_NORMAL || g.borders || g.maskOn || g.dither || g.made ||
               g.mode[0] || g.mode[1] || g.mode[2] || g.mode[3] || g.raysK)
                sub->m_textLayout.reset();
            else plan.margins = marginRect;
        }
    }
    if(!first && m_nPolygon && !layout && !m_doOverrideStyle && m_mode==TIME &&
       GetAt(entry).effect.IsEmpty() && m_subtitleCache.GetCount()<512)
    {
        // The first complete frame already exists. Losing an optional
        // plan only means that the next frame parses normally.
        try { sub->m_pathLayout=FixedDrawingLayout(sub,str); }
        catch(const std::bad_alloc&) {}
#ifdef _MFC_VER
        catch(CMemoryException* e) { e->Delete(); }
#endif
    }
    if(sub->m_stagger) sub->StaggerAt(m_time);
#endif
    m_subtitleCache[entry] = sub;
    made.release();

    return(sub);
}

//

#ifndef VMOD_PORTABLE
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

#endif
// As in HasVmoeTag, these are hints. Leave parsing to the existing handlers.
// Keep them with the entry through the depth sort and the hidden group pass.
static unsigned SceneTags(const CStringW& str, int* drawing = nullptr)
{
    static const std::vector<const TagRow*> scene = []
    {
        std::vector<const TagRow*> v;
        for(const TagRow& r : Table())
            if(r.flags & SceneFlags) v.push_back(&r);
        return v;
    }();
    unsigned found = 0;
    bool vector = false, transform = false, extension = false;
    for(LPCWSTR p = str; (p = wcschr(p, L'\\')) != NULL; )
    {
        ++p;
        if(*p == 'p' && p[1] == '1') vector = true;
        if(*p == 't' && p[1] == '(') transform = true;
#if VSFM_LINE_MOTION
        // A moving shutter can reuse the sharp mask of a fixed shape.
        if(*p == 'm' && p[1] == 'o' && !wcsncmp(p,L"motionblur(",11)) transform = true;
#endif
        if(*p == '~' && !wcsncmp(p, L"~vmoe~", 6))
        {
            // VectorOverrides cannot interpret extended commands. Keep
            // the normal scene-tag scan but do not give these lines
            // a slot in a repeated vector run.
            extension = true;
            p += 6;
        }
        for(const TagRow* r : scene)
            if(r->Begins(p)) found |= r->flags & SceneFlags;
    }
    if(drawing)
    {
        *drawing = 0;
        if(!found && !extension && vector && transform && str.GetLength() <= 1024)
        {
            LPCWSTR q = wcsrchr(str, '}');
            if(q && q[1] == 'm' && q[2] == ' ') *drawing = int(q + 1 - (LPCWSTR)str);
        }
    }
    return found;
}

struct LSub
{
    int idx, layer, readorder;
    unsigned tags;
    int drawing;
    int drawingWriter;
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
    vsfm::GrowStack();
    const long was = vsfm::Refused();
    HRESULT hr = S_OK;
    bool cut = false; // left before its end
    try
    {
#ifndef VMOD_PORTABLE
        if(m_libass)
        {
            vsfm::Held held(m_renderLock);
            hr = m_libass->Render(*this, spd, rt, fps, m_hdrPass != 0, bbox, m_videoSize);
        }
        else
#endif
            hr = RenderFrame(spd, rt, fps, bbox);
    }
    catch(...) // (the program's own exceptions, new's among them; not a fault of the processor)
    {
        vsfm::NoteThrown();
        cut = true;
#ifdef VMOD_PORTABLE
        // The C API and CSRI adapters can discard a partial frame, even
        // when the renderer stopped for a reason other than allocation.
        hr = E_FAIL;
#else
        hr = S_OK;
#endif
        bbox = CRect(0, 0, spd.w, spd.h);
    }
    if(!cut && vsfm::Refused() == was) return hr;

    // what it left half done goes, and what is kept from frame to frame and may lack something: a letter without its
    // outline, say. The next frame begins afresh
    try
    {
#ifndef VMOD_PORTABLE
        ForgetTexts();
        ForgetFonts();
        vert::Forget();
#endif
#ifdef _VSMOD
        vsfm::made::Forget();
#endif
    }
    catch(...) {} // (no memory for a new list of fonts)
    {
        s_paintNotes = NULL;
        Rasterizer::s_noting = false;
#ifdef _VSMOD
        SetBlendIsolated(false);
#endif
        vsfm::Held held(m_renderLock);
#ifndef VMOD_PORTABLE
        if(m_libass) m_libass->Forget();
#endif
        if(m_scene->text) m_scene->text->Clear();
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
        m_particles.reset();
        m_dynamic.reset();
#endif
#ifdef _VSMOD
        m_groupBufs.clear();
        m_groupDepths.clear();
#endif
    }
    return hr;
}

// What holds on the thread that draws a frame of a script while it does, and is as it was when this goes. One render of a
// script at a time (what it parses and paints is kept in it); renders of other scripts run alongside, each in its own scene
class DrawingState
{
    CRenderedTextSubtitle& rts;
    const vsfm::Held held;
    void*& scene;
    void* const was;

    DrawingState(const DrawingState&);
    DrawingState& operator=(const DrawingState&);

public:
    explicit DrawingState(CRenderedTextSubtitle& r) : rts(r), held(r.m_renderLock), scene(vsfm::CurrentScene()), was(scene)
    {
        scene = r.m_scene;
        InterlockedIncrement(&vsfm::ActiveRenders());
        Rasterizer::s_hdrPass = r.m_hdrPass;
        SetBlendShare(r.m_share);
        SetPictureRead(false);
    }
    ~DrawingState()
    {
        rts.m_read = PictureRead();
        SetBlendShare(false);
        Rasterizer::s_hdrPass = 0;
        InterlockedDecrement(&vsfm::ActiveRenders());
        scene = was;
    }
};

// while it is there, the words that would be painted are noted, and nothing is drawn
struct Noting
{
    explicit Noting(std::vector<WordPaint>& notes) { s_paintNotes = &notes; Rasterizer::s_noting = true; }
    ~Noting() { s_paintNotes = NULL; Rasterizer::s_noting = false; }
};

// while it is there, the tags of the script's own on the words are drawn, as m has the line
struct MadeHere
{
    explicit MadeHere(const vsfm::made::Scene* m) { Rasterizer::s_madeScene = m; }
    ~MadeHere() { Rasterizer::s_madeScene = NULL; }
};

// a line as the frame has it
struct LineDraw
{
    CSubtitle* s;
    CPoint top, org;    // its words go down from top.y on, and lie across from org.x as its alignment says
    CPoint turn;        // the point it is turned about: \org, else org
    int alpha;          // what \fad and \occl take of it, 0 to 255
    CRect clips[4];     // it is drawn inside these, pixels: \clip with a rectangle, or the four pieces around that of \iclip
    int nclips;
    BYTE* mask;         // \clip with a drawing, painted; NULL: none
    MOD_MOVEVC maskAt;  // where \movevc has that, and its soft edge
    SubPicDesc to;      // what it is drawn on: the frame or its group's layer
    CRect* got;         // ... and the box there that takes in what is drawn
};

static int FadeAt(const Effect& e, int time, int t1, int t2, int t3, int t4)
{
    int alpha = 0;
    if(time < t1) alpha = e.param[0];
    else if(time >= t1 && time < t2)
    {
        double t = 1.0 * (time - t1) / (t2 - t1);
        alpha = (int)(e.param[0] * (1 - t) + e.param[1] * t);
    }
    else if(time >= t2 && time < t3) alpha = e.param[1];
    else if(time >= t3 && time < t4)
    {
        double t = 1.0 * (time - t3) / (t4 - t3);
        alpha = (int)(e.param[1] * (1 - t) + e.param[2] * t);
    }
    else if(time >= t4) alpha = e.param[2];
    return alpha;
}

// Move::At rounds positions that are within one millionth of an integer.
static int ParticleAxis(int a, int b, double u)
{
    const double p = (1-u)*a + u*b;
    return vsfm::ToInt(p + (p < 0 ? -1e-6 : 1e-6));
}

static CPoint MovePoint(const Effect& e, int time, int delay)
{
    int a = min(e.t[0], e.t[1]), z = max(e.t[0], e.t[1]);
    if(a <= 0 && z <= 0) a = 0, z = delay;
    const double u = time <= a ? 0. : time < z ? (time - (double)a) / (z - a) : 1.;
    return CPoint(ParticleAxis(e.param[1],e.param[3],u), ParticleAxis(e.param[2],e.param[4],u));
}

static DWORD BodyColor(DWORD rgb, DWORD transparency, int fade)
{
    if(fade > 0) transparency += MulDiv(fade, 255 - transparency, 255);
    return revcolor(rgb) | ((255 - transparency) << 24);
}

// Only the first walk uses the parser. Subsequent frames with a constant
// motion field can prepare the cached words independently on pool threads.
static CPoint BodyPoint(const CSubtitle* sub, int time, int delay, double start)
{
    const Effect& e = *sub->m_effects[EF_MOVE];
    if(!e.curve) return MovePoint(e, time, delay);
    int x, y;
    WayOf(sub, EF_MOVE, delay, start).At(time, x, y);
    return CPoint(x, y);
}

struct SolidMove
{
    CSubtitle* sub;
    SolidBody* body;
    int time, delay, start;

    void Paint(const CRect& screen) const
    {
        CWord* word = sub->GetHead()->GetHead();
        DWORD rgb = word->m_style.colors[0], transparency = word->m_style.alpha[0];
        const auto* r = sub->m_repaint.get();
        if(r && r->pulseCurve)
        {
            // The line has one explicit, parameter-free alpha pulse and a
            // separate move. Evaluate only the primary channel consumed by
            // this solid body. Match EvaluateCurve and CalcChannel, even
            // outside the transform interval or after a backward seek.
            const auto& step = r->steps.front();
            const int end = step.end ? step.end : delay;
            const double p = time < step.start ? 0. : time < end ?
                double(time - step.start) / (end - step.start) : 1.;
            const double t = r->pulseCurve->Eased(nullptr,p,end-step.start,time,double(start)+time,delay);
            const double a = r->alpha[0], b = step.target;
            const double value = a==b ? b : vsfm::Bounded((1-t)*a+t*b);
            transparency = BYTE(value < 0 ? 0 : value > 255 ? 255 : value);
            rgb = r->colors[0];
        }
        else if(r && !r->steps.empty())
        {
            rgb = r->colors[0];
            transparency = r->alpha[0];
            for(const auto& step : r->steps)
            {
                if(step.channel != 0 && step.channel != 4) continue;
                const int end = step.end ? step.end : delay;
                if(time < step.start) continue;
                const double fraction = time < end ? (time - (double)step.start) / (end - (double)step.start) : 1.;
                const double t = step.accel == 1 ? fraction : pow(fraction, step.accel);
                auto interpolate = [&](DWORD base, int mask)
                {
                    const int src = base & mask, dst = step.target & mask;
                    if(src == dst || time >= end) return dst;
                    return (int)vsfm::Bounded((1 - t) * src + t * dst) & mask;
                };
                if(step.channel == 4) transparency = interpolate(transparency, 255);
                else rgb = interpolate(rgb, 255) | interpolate(rgb, 0xff00) | interpolate(rgb, 0xff0000);
            }
        }
        int fade = 0;
        if(const Effect* f = sub->m_effects[EF_FADE])
        {
            const bool simple = f->t[0] == -1 && f->t[3] == -1;
            fade = FadeAt(*f, time, simple ? 0 : f->t[0], f->t[1],
                          simple ? delay - f->t[2] : f->t[2], simple ? delay : f->t[3]);
        }
        body->color = BodyColor(rgb, transparency, fade);
        body->at = BodyPoint(sub, time, delay, start) + sub->m_bodyOffset;
        body->clip = CRect(sub->m_clip) & screen;
        body->word = word;
        word->PaintApart(body->at, CPoint(0,0), false);
    }
};

// Schedule exactly the body PaintBody would paint. Shadow, outline, masks,
// karaoke, made layers and non-normal blends stay on the ordinary path.
static bool NoteSolidBody(CSubtitle* s, int time, int delay, int now, int alpha, CPoint org, CPoint org2,
                          const CRect& r, const CRect& clip, SolidBody& body, bool textBody)
{
    (void)textBody; // (not every build asks)
    if(!s->m_effects[EF_MOVE] || s->m_clipInverse || s->m_pClipper ||
       s->m_layers || s->m_fMade || s->m_f3d ||
       s->m_fOccl || s->GetCount() != 1 || s->GetHead()->GetCount() != 1) return false;
    CLine* line = s->GetHead();
    CWord* w = line->GetHead();
    const STSStyle& st = w->m_style;
    const MOD_GRADIENT& g = st.mod_grad;
    // The normal replay path can share a pulse across translated copies.
    // Parallelize independent curves only on compact, unfiltered drawings.
    const bool movingPulse = s->m_repaint && s->m_repaint->pulseCurve &&
        s->m_repaint->steps.size()==1 && s->m_effects[EF_MOVE]->curve &&
        s->m_scrAlignment==7 && !st.fBlur && !st.fGaussianBlurX && !st.fGaussianBlurY &&
        !st.fontAngleZ && !st.fontAngleX && !st.fontAngleY &&
        r.Width()<=128*8 && r.Height()<=128*8 && int64_t(r.Width())*r.Height()<=2048*64;
#ifdef __EMSCRIPTEN__
    // A long strip benefits from the normal phase and row caches.
    // Reserve this shortcut for compact moving masks.
    // TextLayout already excludes filters and complex paints. It
    // replays layout and transform every frame, retaining the real
    // anchor and rotation origin for Paint, not a cached move offset.
    if(!textBody && (r.Width()>128*8 || r.Height()>128*8 || int64_t(r.Width())*r.Height()>2048*64 ||
       st.fBlur || st.fGaussianBlurX || st.fGaussianBlurY || (s->m_fAnimated && !movingPulse) ||
       st.fontAngleZ || st.fontAngleX || st.fontAngleY)) return false;
#endif
    if(w->m_fLineBreak || w->m_fNoted || w->m_ktype || time < w->m_kstart ||
       st.shadowDepthX || st.shadowDepthY || st.outlineWidthX || st.outlineWidthY || st.borderStyle ||
       st.mod_blendMode != BLEND_NORMAL || st.mod_jitter.enabled || g.dither || g.maskOn || g.borders ||
       g.mode[0] || g.mode[1] || g.raysK || g.made || w->mLit.on || w->mLit.castOnly) return false;

    const int align = s->m_scrAlignment % 3;
    const CPoint at = line->PlaceOf(w, CPoint(s->LeftOf(line,org),r.top));
    body.color = BodyColor(st.colors[0], st.alpha[0], alpha);
    body.at = w->m_anchor = at;
    body.clip = clip;
    body.word = w;
    w->Paint(at, org2);

    const Effect* move = s->m_effects[EF_MOVE];
    const Effect* fade = s->m_effects[EF_FADE];
    // An odd centred width can round differently when crossing x = 0.
    s->m_solidMove = (align != 2 || !(r.Width() & 1)) && !move->param[0] &&
                     (!move->curve || movingPulse || (align==1 && s->m_scrAlignment==7 && !s->m_repaint)) &&
                     (!fade || !fade->curve) &&
                     !s->m_effects[EF_ORG] && !s->m_effects[EF_SCROLL] && !s->m_effects[EF_BANNER] &&
                     !s->m_effects[EF_VECTCLP] && !w->m_kstart && !s->m_fShaken && (!s->m_fAnimated || s->m_repaint);
    if(s->m_solidMove && s->m_repaint && !movingPulse)
    {
        const auto& replay = *s->m_repaint;
        if(replay.paint || replay.updateClip) s->m_solidMove = false;
        for(const auto& step : replay.steps)
            if(step.channel < 0 || !(step.accel > 0) || step.start < 0 || (step.end && step.end <= step.start))
                s->m_solidMove = false;
    }
    if(s->m_solidMove) s->m_bodyOffset = CPoint(at - BodyPoint(s, time, delay, double(now) - time));
    return true;
}

#if (defined(_M_X64) || defined(__wasm_simd128__)) && defined(_VSMOD) && !defined(VSFM_DISABLE_CLIP_ROWS)
// Only a freshly transformed fixed-position drawing with a full-frame clip.
// The word cannot be reused for another placement or a wider clip. Effects
// that sample the untrimmed coverage, or paint offsets on the same word,
// are excluded. Hidden groups and visible flat drawings have the same proof.
static void NoteCoverageWindow(const LineDraw& d, WordPaint& note)
{
    const CSubtitle* s = d.s;
    if(!note.full || !s->m_fAnimated || s->m_repaint || s->stableUntil>=0 ||
       s->m_stagger || s->m_layers || s->m_fMade || s->m_f3d || s->m_fOccl ||
       s->m_fShaken || s->m_pClipper || s->m_rectClip || s->m_clipInverse ||
       s->m_effects[EF_SCROLL] || s->m_effects[EF_BANNER] || s->m_effects[EF_VECTCLP] ||
       s->blur.mode!=CSubtitle::LineBlur::Off || d.mask || d.maskAt.enable || d.maskAt.feather ||
       d.nclips!=1 || d.clips[0].left>0 || d.clips[0].top>0 ||
       d.clips[0].right<d.to.w || d.clips[0].bottom<d.to.h ||
       s->GetCount()!=1 || s->GetHead()->GetCount()!=1) return;
    const Effect* way = s->m_effects[EF_MOVE];
    if(!way || way->param[0] || way->curve || way->param[1]!=way->param[3] ||
       way->param[2]!=way->param[4]) return;
    const CWord* w = note.w;
    const STSStyle& st = w->m_style;
    const MOD_GRADIENT& g = st.mod_grad;
    if(w->m_fLineBreak || w->m_ktype || w->m_kstart || w->mLit.on || w->mLit.castOnly ||
       st.shadowDepthX || st.shadowDepthY || st.borderStyle || st.fBlur || st.fGaussianBlurX || st.fGaussianBlurY ||
       st.mod_blendMode!=BLEND_NORMAL || st.mod_jitter.enabled || g.dither || g.maskOn || g.borders ||
       g.mode[0] || g.mode[1] || g.mode[2] || g.mode[3] || g.raysK || g.made ||
       !dynamic_cast<const CPolygon*>(w)) return;
    note.viewport = true;
    note.clip = CRect(0,0,d.to.w,d.to.h);
}

// Only a single ordinary word with a rectangular clip. Both PaintWords
// and DrawSolidRun then read the same rows, including when an outline
// and its fill are painted separately. Cards, layers, masks and effects
// can sample the coverage outside the rectangle.
static void NoteVisibleRows(const LineDraw& d, WordPaint& note)
{
    CSubtitle* const s = d.s;
    if(d.nclips != 1 || (d.clips[0].top <= 0 && d.clips[0].bottom >= d.to.h) ||
       d.mask || d.maskAt.enable || d.maskAt.feather || s->m_clipInverse || s->m_pClipper ||
       s->m_layers || s->m_fMade || s->m_f3d || s->m_fOccl || s->m_fShaken ||
       s->m_effects[EF_SCROLL] || s->m_effects[EF_BANNER] || s->m_effects[EF_VECTCLP] ||
       s->GetCount() != 1 || s->GetHead()->GetCount() != 1) return;
    CWord* w = note.w;
    const STSStyle& st = w->m_style;
    const MOD_GRADIENT& g = st.mod_grad;
    if(w->m_fLineBreak || w->m_ktype || w->mLit.on || w->mLit.castOnly ||
       st.shadowDepthX || st.shadowDepthY || st.borderStyle || st.fBlur || st.fGaussianBlurX || st.fGaussianBlurY ||
       st.mod_blendMode != BLEND_NORMAL || st.mod_jitter.enabled || g.dither || g.maskOn || g.borders ||
       g.mode[0] || g.mode[1] || g.mode[2] || g.mode[3] || g.raysK || g.made) return;
    note.clip = d.clips[0] & CRect(0, 0, d.to.w, d.to.h);
}
#endif

#include "ParticleBatch.inl"
#ifdef VMOD_PARTICLES
#include "../libass-vmod/gpu/ParticleClient.h"
#endif
#include "DynamicDrawings.inl"

// One frame of a script. RenderFrame takes the steps below in this order; what one of them finds is kept here for the rest
struct FrameDraw
{
    using ParticleBatch = CRenderedTextSubtitle::ParticleBatch;
    using DynamicDrawings = CRenderedTextSubtitle::DynamicDrawings;
    ParticleBatch* mixed = nullptr;
    DynamicDrawings* dynamic = nullptr;
    bool particlesOnly = false;
    int drawings = 0;
    bool textBodies = false;
    std::vector<SolidBody> bodies;
    std::vector<SolidMove> moves;

    CRenderedTextSubtitle& rts;
    SubPicDesc& spd;
    const REFERENCE_TIME rt;
    const double fps;
    const int t;                // rt in ms
    int segment;
    CRect box;                  // what of the frame is drawn on

    std::vector<LSub> subs;     // the lines of the frame, in the order they are drawn
    unsigned tags;              // the SceneTags of all of them
    std::vector<char> unseen;   // for each line, whether it is a camera or a light, which draws nothing

    struct Group { CStringW name; MOD_BLEND mode; bool hide; ptrdiff_t first, last; CRect rc; bool done, depth; };
    std::vector<Group> groups;
    std::vector<int> groupOf;   // for each line, or -1
    std::vector<char> noLayer;  // for each line, whether it is one of a hidden group that no layer is left for: not drawn
    std::vector<Rasterizer::GroupLayer> layers;
    std::vector<DWORD> before; // see Rasterizer::GroupLayer

    VideoScratch video;         // the frame as it was before a line whose tags read it

    FrameDraw(CRenderedTextSubtitle& script, SubPicDesc& to, REFERENCE_TIME time, double rate);
    ~FrameDraw();

    // what is there
    bool TakeLines();
    void TakeCameras();
    void TakeCameraMoves();
    void TakeLights();
    // in what order
    void SortCards();
    void HiddenGroupsFirst();
    // onto what
    void MakeGroups();
    void Draw();

private:
    FrameDraw(const FrameDraw&);
    FrameDraw& operator=(const FrameDraw&);

    CSubtitle* LineAt(int entry, int time);
    int CameraOf(const CSubtitle* s);

    bool FlatMattes() const;
    void TakeCasters();
    void FlushGroups(ptrdiff_t upto);
    bool GroupOnto(size_t g, vsfm::gpu::CanvasHost* canvas = NULL);
    void ClearGroups();

    void DrawLine(size_t i, std::vector<WordPaint>* notes);
    void PutInScene(CSubtitle* s);
    void PlaceLine(LineDraw& d, size_t i);
    int Fade(const CSubtitle* s);
    void PlaceCard(const LineDraw& d);
    void AimLine(LineDraw& d, int group);
    double Seen(const CSubtitle* s);
    void PaintWords(LineDraw& d);
    void TellMade(const LineDraw& d, size_t i);
};

FrameDraw::FrameDraw(CRenderedTextSubtitle& script, SubPicDesc& to, REFERENCE_TIME time, double rate)
    : rts(script), spd(to), rt(time), fps(rate), t((int)(time / 10000)), segment(0), box(0, 0, 0, 0), tags(0)
{
}

FrameDraw::~FrameDraw()
{
    // the layers are this frame's alone
    Rasterizer::s_groupLayers = NULL;
    Rasterizer::s_groupLayerCount = 0;
}

// a line with its tags as they are at a time (ms); NULL: there is none
CSubtitle* FrameDraw::LineAt(int entry, int time)
{
    const int start = rts.TranslateStart(entry, fps);
    rts.m_time = time - start;
    rts.m_absTime = time;
    rts.m_delay = rts.TranslateEnd(entry, fps) - start;
    return rts.GetSubtitle(entry);
}

// false: the script has nothing at this time
bool FrameDraw::TakeLines()
{
    const STSSegment* const now = rts.SearchSubs(t, fps, &segment);
    if(!now) return false;

    // clear any cached subs that current position is not in its bounds
    {
        // Removing a key can rehash the map. Finish the walk before removing
        // anything, rather than restarting for every expired entry on a seek.
        std::vector<int> expired;
        POSITION pos = rts.m_subtitleCache.GetStartPosition();
        while(pos)
        {
            int key;
            CSubtitle* value;
            rts.m_subtitleCache.GetNextAssoc(pos, key, value);

            const STSEntry& stse = rts.GetAt(key);
            if(stse.end <= t || stse.start > t) expired.push_back(key);
        }
        for(int key : expired)
        {
            delete rts.m_subtitleCache.Lookup(key)->m_value;
            rts.m_subtitleCache.RemoveKey(key);
        }
    }

    rts.m_sla.AdvanceToSegment(segment, now->subs);

    // An overlay only changes the alpha rule for special blend modes and
    // paint sampled from the video (see shares in OverlayMix). Both batch
    // parsers accept normal, solid colours only. Keep other lines in place.
    if(rts.m_mode == TIME && !rts.m_hdrPass && !rts.m_doOverrideStyle &&
       !rts.m_layoutRes.cx && spd.bpp == 32 && now->subs.GetCount() >= 512 &&
       now->subs.GetCount() <= 131072 && vsfm::CpuCount() > 1 && vsfm::HasAVX2())
    {
#if defined(VMOD_NATIVE_REGION) && defined(VSFM_DISABLE_MATTE_CLEAR)
        // The all-particle renderer may draw before the normal word walk.
        if(spd.regionPass) spd.regionPass->Clear();
#endif
        if(rts.TryParticles(*now, segment, t, fps, spd, box))
        {
            particlesOnly = true;
            return true;
        }
        if(rts.m_particles && rts.m_particles->ready && rts.m_particles->mixed) mixed = rts.m_particles.get();
    }
#ifdef VMOD_PORTABLE
    // The SDK replaces the script on load and revokes this guarantee on
    // the first packet edit. No time-dependent layout or paint is reused.
    if(rts.m_fixedEvents && !mixed && rts.m_dynamic &&
       rts.m_dynamic->fixedSegment == segment && !rts.m_dynamic->fixedOrder.empty() &&
       rts.m_dynamic->fixedOrder.size() == now->subs.GetCount())
    {
        subs = rts.m_dynamic->fixedOrder;
        drawings = (int)subs.size();
        unseen.assign(subs.size(),0);
        return true;
    }
#endif
    subs.resize(now->subs.GetCount());
    // Inspect the text just once, before sorting. Workers only touch
    // their own slots, never the subtitle cache or shared parser state.
    const int count = (int)subs.size();
    auto inspect = [&](int first,int end)
    {
        for(int i = first; i < end; ++i)
        {
            LSub& ls = subs[i];
            ls.idx = now->subs[i];
            const STSEntry& e = rts.GetAt(ls.idx);
            ls.layer = e.layer;
            ls.readorder = e.readorder;
            ls.drawingWriter = -1;
#ifdef _VSMOD
            if(rts.m_dynamic && (ls.drawing = rts.m_dynamic->Drawing(ls.idx,e.str,ls.drawingWriter)) != 0)
            {
                ls.tags = 0;
                if(ls.drawing < 0) ls.drawing = 0;
                continue;
            }
#endif
            ls.tags = SceneTags(e.str,&ls.drawing);
        }
    };
    if(count >= 512) vsfm::ParallelRows(count,1,inspect,128,512);
    else inspect(0,count);

    bool ordered = true;
    for(int i = 0; i < count; ++i)
    {
        tags |= subs[i].tags;
        drawings += subs[i].drawing != 0;
        if(i && ordered && lscomp(&subs[i - 1], &subs[i]) > 0) ordered = false;
    }
    if(!ordered) qsort(subs.data(), subs.size(), sizeof(LSub), lscomp);
    if(tags) mixed = nullptr;

    unseen.assign(subs.size(), 0);
    return true;
}

// \camera lines: the frame's cameras, from their tags as they are now (the lines draw nothing). \3d lines are seen
// through them.
void FrameDraw::TakeCameras()
{
    RenderScene& scene = Scene();
    scene.cams.clear();
    scene.camHashes.clear();
    for(size_t i = 0; (tags & HasCamera) && i < subs.size(); i++)
    {
        if(!(subs[i].tags & HasCamera)) continue;
        CSubtitle* const s = LineAt(subs[i].idx, t);
        if(!s || !s->m_fCamera) continue;
        unseen[i] = 1;
        scene.cams.push_back(MakeCam3D(CamAt(s, rt), s->m_scalex, s->m_scaley, rts.m_dstScreenSize));
        scene.camHashes.push_back(s->m_camHash);
    }
}

// \shutter: the same cameras one frame before and one after, from their lines then (each line read afresh and
// put back as it was, as the frame's own lines may be among them)
void FrameDraw::TakeCameraMoves()
{
    RenderScene& scene = Scene();
    scene.camMotion.assign(scene.cams.size(), CamMotion());
    bool shutter = false;
    for(size_t c = 0; c < scene.cams.size(); c++) shutter = shutter || scene.cams[c].sh1 > scene.cams[c].sh0;
    const int F = fps > 0 ? (int)(1000.0 / fps + 0.5) : 0;
    for(int side = 0; shutter && F > 0 && side < 2; side++)
    {
        const int then = side ? t + F : t - F;
        if(then < 0) continue;
        int seg = 0;
        const STSSegment* const lines = rts.SearchSubs(then, fps, &seg);
        if(!lines) continue;
        for(size_t q = 0; q < lines->subs.GetCount(); q++)
        {
            const int entry = lines->subs[q];
            if(!HasVmoeTag(rts.GetAt(entry).str, Tag_camera)) continue;
            CSubtitle* cached = NULL;
            const bool had = !!rts.m_subtitleCache.Lookup(entry, cached);
            if(had) rts.m_subtitleCache.RemoveKey(entry);
            std::unique_ptr<CSubtitle> old(cached); // (NULL where there was none)
            CSubtitle* const s = LineAt(entry, then);
            if(s && s->m_fCamera)
            {
                const Cam3D cm = MakeCam3D(CamAt(s, rt + (REFERENCE_TIME)(then - t) * 10000), s->m_scalex, s->m_scaley,
                                           rts.m_dstScreenSize);
                for(size_t c = 0; c < scene.cams.size(); c++)
                {
                    if(scene.camHashes[c] != s->m_camHash) continue;
                    if(side) scene.camMotion[c].next = 1, scene.camMotion[c].n = cm;
                    else scene.camMotion[c].prev = 1, scene.camMotion[c].p = cm;
                }
            }
            if(s)
            {
                rts.m_subtitleCache.RemoveKey(entry);
                delete s;
            }
            if(!had) continue;
            CSubtitle*& again = rts.m_subtitleCache[entry];
            again = old.release();
        }
    }
}

// \light lines: the frame's lights, from their tags as they are now (the lines draw nothing)
void FrameDraw::TakeLights()
{
    SceneLights().clear();
    SceneCasters().clear();
    for(size_t i = 0; (tags & HasLight) && i < subs.size(); i++)
    {
        if(unseen[i] || !(subs[i].tags & HasLight)) continue;
        CSubtitle* const s = LineAt(subs[i].idx, t);
        if(!s || !s->m_fLight) continue;
        unseen[i] = 1;
        SceneLights().push_back(MakeLight3D(s->m_light, s->m_camHash, s->m_scalex, s->m_scaley, rts.m_dstScreenSize));
    }
}

// the camera a \3d line is seen through: the last \camera line of its name, else one where the camera is when
// nothing says
int FrameDraw::CameraOf(const CSubtitle* s)
{
    RenderScene& scene = Scene();
    for(int c = (int)scene.cams.size() - 1; c >= 0; c--)
        if(scene.camHashes[c] == s->m_camHash) return c;
    Cam3DParams d;
    d.clear();
    scene.cams.push_back(MakeCam3D(d, s->m_scalex, s->m_scaley, rts.m_dstScreenSize));
    scene.camHashes.push_back(s->m_camHash);
    scene.camMotion.push_back(CamMotion());
    return (int)scene.cams.size() - 1;
}

// the \3d lines of a layer are drawn from the farthest to the nearest, in the places among the layer's lines that
// they hold; how far is told by where the line is placed (\pos, or as far as its move has it) and its depth
void FrameDraw::SortCards()
{
    for(size_t a = 0, b = 0; (tags & HasCard) && a < subs.size(); a = b)
    {
        for(b = a; b < subs.size() && subs[b].layer == subs[a].layer; ) b++;
        std::vector<size_t> slots;
        std::vector<std::pair<double, LSub> > cards;
        for(size_t i = a; i < b; i++)
        {
            if(unseen[i] || !(subs[i].tags & HasCard)) continue;
            CSubtitle* const s = LineAt(subs[i].idx, t);
            if(!s || !s->m_f3d || s->IsEmpty() || s->GetHead()->IsEmpty()) continue;
            const int c = CameraOf(s);
            const Cam3D& cam = Scene().cams[c];
            double x = cam.cx, y = cam.cy; // video pixels
            if(s->m_effects[EF_MOVE])
            {
                const CPoint at = rts.PlaceOf(s, EF_MOVE);
                x = at.x / 8.0;
                y = at.y / 8.0;
            }
            const double z = (CardDepth(s) + s->m_deeper) * (s->m_scalex + s->m_scaley) / 2;
            double xc, yc, zc;
            cam.view(x, y, z, xc, yc, zc);
            const double depth = cam.lens == 0 || cam.lens == 4 ? zc : sqrt(xc * xc + yc * yc + zc * zc);
            slots.push_back(i);
            cards.push_back(std::make_pair(depth, subs[i]));
        }
        if(cards.size() < 2) continue;
        std::sort(cards.begin(), cards.end(), [](const std::pair<double, LSub>& p, const std::pair<double, LSub>& q)
        {
            return p.first > q.first || (p.first == q.first && (p.second.readorder < q.second.readorder
                || (p.second.readorder == q.second.readorder && p.second.idx < q.second.idx)));
        });
        for(size_t k = 0; k < slots.size(); k++) subs[slots[k]] = cards[k].second;
    }
}

// \group(name,hide): a group that is not shown has no place among the lines. Its lines are drawn first, in their
// order, so that its layer is whole when a line with \mask(name) reads it. The group's first line says whether
// it is shown
void FrameDraw::HiddenGroupsFirst()
{
    if(!(tags & HasGroup)) return;
    std::vector<std::pair<CStringW, bool> > named;
    std::vector<int> of(subs.size(), -1);
    bool any = false;
    for(size_t i = 0; i < subs.size(); i++)
    {
        CStringW name;
        MOD_BLEND mode;
        bool hide = false;
        if(!(subs[i].tags & HasGroup) || !FindGroupTag(rts.GetAt(subs[i].idx).str, name, mode, hide)) continue;
        size_t g = 0;
        while(g < named.size() && named[g].first != name) g++;
        if(g == named.size()) named.push_back(std::make_pair(name, hide));
        of[i] = (int)g;
        any = any || named[g].second;
    }
    if(!any) return;
    std::vector<LSub> order;
    std::vector<char> theirs;
    for(int pass = 0; pass < 2; pass++)
        for(size_t i = 0; i < subs.size(); i++)
            if((of[i] >= 0 && named[of[i]].second) == (pass == 0))
            {
                order.push_back(subs[i]);
                theirs.push_back(unseen[i]);
            }
    subs.swap(order);
    unseen.swap(theirs);
}

// \group(name[,blend]): a group's lines are drawn into a buffer of its own. There a line with a blend mode works
// like an adjustment layer: it recolours only what the group holds below it and never reaches the video. The
// finished group goes onto the frame in one piece, normally or with the blend mode its first line names, at the
// place of its topmost line in the stacking order.
// A group with hide in the mode's place never goes onto the frame. Every group's layer stays as it is until the
// frame is done, so that a line with \mask(name) can take it as its matte.
void FrameDraw::MakeGroups()
{
    groupOf.assign(subs.size(), -1);
    noLayer.assign(subs.size(), 0);
    std::vector<std::pair<CStringW, bool> > refused;
    std::vector<DWORD> deep; // the groups that lines read by how far away what is in them is
    for(size_t i = 0; (tags & HasGroup) && i < subs.size(); i++) FindDepthMattes(rts.GetAt(subs[i].idx).str, deep);
    double held = 0; // bytes
    for(size_t i = 0; (tags & HasGroup) && i < subs.size(); i++)
    {
        Group rg;
        if(!(subs[i].tags & HasGroup) || !FindGroupTag(rts.GetAt(subs[i].idx).str, rg.name, rg.mode, rg.hide)) continue;
        size_t g = 0;
        while(g < groups.size() && groups[g].name != rg.name) g++;
        if(g == groups.size())
        {
            size_t r = 0;
            while(r < refused.size() && refused[r].first != rg.name) r++;
            const DWORD hash = GroupNameHash(rg.name);
            rg.depth = std::find(deep.begin(), deep.end(), hash) != deep.end();
            const double more = (double)spd.w * spd.h * (sizeof(DWORD) + (rg.depth ? sizeof(MatteDepth::Spot) : 0));
            if(r == refused.size() && held + more > (double)vsfm::kMostLayers)
                refused.push_back(std::make_pair(rg.name, rg.hide));
            if(r < refused.size())
            {
                noLayer[i] = refused[r].second;
                continue;
            }
            rg.rc = CRect(0, 0, 0, 0);
            rg.done = false;
            rg.first = rg.last = i;
            groups.push_back(rg);
            held += more;
        }
        groups[g].last = i;
        groupOf[i] = (int)g;
    }
    for(const Group& g : groups)
        if(!g.hide && g.mode != BLEND_NORMAL && g.mode != BLEND_GLASS && g.mode != BLEND_BLOOM) NotePictureRead(true);

    std::vector<std::vector<DWORD> >& bufs = rts.m_groupBufs;
    if(!groups.empty() && !bufs.empty() && bufs[0].size() != (size_t)spd.w * spd.h) bufs.clear();
    while(bufs.size() < groups.size()) bufs.push_back(std::vector<DWORD>((size_t)spd.w * spd.h, 0xFF000000));
    for(size_t g = 0; g < groups.size(); g++)
    {
        MatteDepth* depth = NULL;
        if(groups[g].depth)
        {
            std::vector<std::unique_ptr<MatteDepth> >& depths = rts.m_groupDepths;
            if(depths.size() <= g) depths.resize(g + 1);
            if(!depths[g]) depths[g].reset(new MatteDepth);
            depth = depths[g].get();
            depth->Begin(spd.w, spd.h);
        }
        const Rasterizer::GroupLayer layer = { GroupNameHash(groups[g].name), bufs[g].data(), spd.w, spd.h, depth, NULL, &before };
        layers.push_back(layer);
    }
    Rasterizer::s_groupLayers = layers.empty() ? NULL : &layers[0];
    Rasterizer::s_groupLayerCount = (int)layers.size();
}

// the groups whose last line is drawn before the line `upto` go onto the frame
void FrameDraw::FlushGroups(ptrdiff_t upto)
{
    for(size_t g = 0; g < groups.size(); g++)
    {
        Group& rg = groups[g];
        if(rg.done || rg.last >= upto) continue;
        rg.done = true;
        if(DrawList* const list = DrawList::Current()) list->Then([this, g]() { GroupOnto(g); }, [this, g](vsfm::gpu::CanvasHost& canvas) { return GroupOnto(g, &canvas); });
        else GroupOnto(g);
    }
}

// canvas: it goes there with the pieces that wait. False: it cannot
bool FrameDraw::GroupOnto(size_t g, vsfm::gpu::CanvasHost* canvas)
{
    const Group& rg = groups[g];
    DrawGlows();
    const CRect rc = rg.rc & CRect(0, 0, spd.w, spd.h);
    if(rg.hide || rc.IsRectEmpty()) return true;
#ifdef VMOD_CSRI
    spd.Preserve(rc);
#endif
    const bool hdrPass = rts.m_hdrPass > 1 || rts.m_hdrPass < 0;
#if VSFM_CANVAS
    if(canvas)
    {
        SubPicDesc layer = spd;
        layer.bits = rts.m_groupBufs[g].data();
        layer.pitch = spd.w * 4;
        const bool over = rg.mode == BLEND_NORMAL || rg.mode == BLEND_GLASS || rg.mode == BLEND_BLOOM;
        canvas->refused = "a mode above white";
        if((hdrPass && !over) || !canvas->AddLayer(spd, layer, rc, rg.mode, over, LayerShares())) return false;
    }
    else
#endif
    CompositeGroup(spd.bits, spd.pitch, rts.m_groupBufs[g].data(), spd.w * 4, rc, rg.mode, hdrPass);
    if(rg.mode == BLEND_NORMAL) layers[g].under = spd.bits;
    box |= rc;
    return true;
}

void FrameDraw::ClearGroups()
{
    for(size_t g = 0; g < groups.size(); g++)
    {
        const CRect rc = groups[g].rc & CRect(0, 0, spd.w, spd.h);
        if(rc.IsRectEmpty()) continue;
        DWORD* const b = rts.m_groupBufs[g].data();
#ifndef VSFM_DISABLE_GROUP_ROWS
        const int pitch = spd.w;
        const auto& layer = layers[g];
        if(layer.ranges)
        {
            // Only the written spans need clearing. Reuse the same
            // frame-space origin and clip as the successful draw.
            vsfm::DrawingRows(rc.Height(),rc.Width(),[&](int first, int last)
            {
                for(int y = rc.top+first; y < rc.top+last; ++y)
                {
                    if(unsigned(y-layer.y) >= unsigned(layer.ranges->h)) continue;
                    const auto& row = layer.ranges->rows[y-layer.y];
                    if(layer.pending)
                    {
                        row.paint(-layer.x,int(rc.left),int(rc.right),[&](int a,int z) {
                            std::fill_n(b + size_t(y)*pitch + a,z-a,DWORD(0xff000000));
                        });
                        continue;
                    }
                    const int lo = max(int(rc.left),layer.x+int(row.lo));
                    const int hi = min(int(rc.right),layer.x+int(row.hi));
                    if(lo < hi) std::fill_n(b + size_t(y)*pitch + lo, hi-lo, DWORD(0xff000000));
                }
            },48,layer.pending ? INT_MAX : 512*1024);
            continue;
        }
        const bool stream = int64_t(rc.Width()) * rc.Height() >= 2 * 1024 * 1024;
        vsfm::DrawingRows(rc.Height(), rc.Width(), [&](int first, int last)
        {
            DWORD* const top = b + size_t(rc.top + first) * pitch + rc.left;
            vsfm::ClearLayerRows(top, pitch, rc.Width(), last - first, stream);
        }, 48, 512 * 1024);
#else
        for(int y = rc.top; y < rc.bottom; y++)
            for(DWORD* q = b + (size_t)y * spd.w + rc.left, *qe = b + (size_t)y * spd.w + rc.right; q < qe; q++)
                *q = 0xFF000000;
#endif
        if(layers[g].depth) layers[g].depth->Clear(rc);
    }
}

// \cast: the cards that cast shadows, painted by now, for lit cards to look through on the way to a light
void FrameDraw::TakeCasters()
{
    SceneCasters().clear();
    for(size_t k = 0; k < subs.size(); k++)
    {
        if(unseen[k] || !(subs[k].tags & HasCast)) continue;
        CSubtitle* const s = LineAt(subs[k].idx, t);
        if(!s || !s->m_f3d || !s->m_mat.cast) continue;
        for(POSITION lp = s->GetHeadPosition(); lp; )
        {
            CLine* const l = s->GetNext(lp);
            for(POSITION wp = l->GetHeadPosition(); wp; )
            {
                CWord* const w = l->GetNext(wp);
                if(w->m_cam3d < 0 || !w->mLit.geo) continue;
                Caster3D c;
                c.w = w;
                c.ax = w->m_anchor.x;
                c.ay = w->m_anchor.y;
                c.space = w->m_litSpace;
                c.border = w->m_style.borderStyle == 0 && w->HasBorder();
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
}

// Each hidden group must occupy a complete, uninterrupted run at the
// front. Leave interleaved groups, missing layers, depth mattes, visible
// blends and any 3D scene on the ordinary per-line path.
bool FrameDraw::FlatMattes() const
{
    if(tags != HasGroup || groups.empty()) return false;
    size_t i = 0;
    for(size_t g = 0; g < groups.size(); ++g)
    {
        if(!groups[g].hide || groups[g].depth) return false;
        for(; i <= (size_t)groups[g].last; ++i)
            if(groupOf[i] != (int)g) return false;
    }
    for(; i < subs.size(); ++i)
        if(subs[i].tags & HasGroup) return false;
    return true;
}

// The lines are walked twice. The first walk draws nothing: it notes where each word is first painted, and those
// words are then painted together on all cores. The second walk draws them, already painted.
void FrameDraw::Draw()
{
    // \cast needs the words painted before any is drawn, so the first walk is made for it on one core too
    // \occl reads the same cards, with or without lights
    const bool casting = (!SceneLights().empty() || (tags & HasOcclusion)) && (tags & HasCast);
    auto stopped = [this]() { return rts.m_blank && PictureRead(); };

    size_t firstWord = 0;
    std::vector<WordPaint> notes;
    GlowsWait glowsWait;
    // The WebAssembly mixer has its own bounded SIMD128 row kernel. The
    // drawing cache also works on one thread, without native AVX2.
    const bool nativeBatch = vsfm::CpuCount() > 1 && vsfm::HasAVX2();
#ifdef __wasm_simd128__
    // Many ordinary, moving vector paths have no animated transform and
    // therefore cannot use the dynamic particle parser. They can still
    // borrow masks until the ordered WebGPU overlay pass ends.
    const bool canBatch = drawings >= 128 ||
        (spd.packed && spd.packed->atlas && !mixed && subs.size()<=4096);
#else
    const bool canBatch = nativeBatch;
#endif
    const bool mattes = nativeBatch && subs.size() >= 32 && rts.m_mode == TIME && !rts.m_doOverrideStyle && FlatMattes();
#ifndef VSFM_DISABLE_TEXT_BODIES
    // A small set of positioned text lines has no particle batch.
    // Allocate its ordered body slots lazily, only on a validated text
    // layout, and leave all other words on their ordinary draw path.
    textBodies=!tags && !mixed && !mattes && subs.size()>=2 && subs.size()<128 &&
               canBatch && !rts.m_hdrPass && !rts.m_layoutRes.cx && spd.bpp==32 &&
               rts.m_mode==TIME && !rts.m_doOverrideStyle;
#endif
    if(((!tags && subs.size() >= 128 && canBatch) || mattes) && !rts.m_hdrPass &&
       !rts.m_layoutRes.cx && spd.bpp == 32)
    {
        if(!tags && drawings >= 128 && (!mixed || mixed->ordinary >= 128) && rts.m_mode == TIME &&
           !rts.m_doOverrideStyle && subs.size() <= 131072)
        {
            if(!rts.m_dynamic) rts.m_dynamic = std::make_shared<DynamicDrawings>();
            if(rts.m_dynamic->Prepare(spd,rts,subs.data(),(int)subs.size(),t,fps,mixed,segment))
                dynamic = rts.m_dynamic.get();
        }
        // A complete batch needs no word layout or arrays of blank bodies.
        // Leave the ordered draw pass unchanged, including partial fallback.
        while(firstWord < subs.size() && ((dynamic && dynamic->Ready(firstWord)) ||
              (mixed && mixed->images[firstWord].src))) ++firstWord;
#ifdef __EMSCRIPTEN__
        if(!dynamic && !mixed && !tags && spd.packed && spd.packed->atlas && subs.size()<=4096)
#else
        if(nativeBatch && firstWord < subs.size())
#endif
        {
            bodies.resize(subs.size());
            notes.reserve(subs.size()-firstWord);
            moves.reserve(subs.size()-firstWord);
        }
    }
#ifdef VMOD_PORTABLE
    // Keep the Windows renderer's first paint order on single-threaded
    // hosts too. Behind layers call Paint before PaintWords, which would
    // otherwise project a card before its anchor or shadow is in place.
    const bool prepareWords = true;
#else
    const bool prepareWords = vsfm::CpuCount() > 1 || casting;
#endif
    for(size_t i = firstWord; prepareWords && i < subs.size(); i++)
    {
        if((dynamic && dynamic->Ready(i)) || (mixed && mixed->images[i].src)) continue;
        if(!textBodies && !bodies.empty())
        {
            const int entry = subs[i].idx, start = rts.TranslateStart(entry, fps), time = t - start;
            CSubtitle* old;
            // Do not skip StaggerAt on newly batched curves or atlas words.
            // Keep native non-curve replay compatible with the legacy filter.
            if(time >= 0 && rts.m_subtitleCache.Lookup(entry, old) && old->m_solidMove &&
#ifdef __EMSCRIPTEN__
               !old->m_stagger &&
#else
               (!old->m_stagger || (!mattes && !old->m_effects[EF_MOVE]->curve)) &&
#endif
#if VSFM_LINE_MOTION
               (old->blur.mode == CSubtitle::LineBlur::Off ||
                (old->blur.cachedFps == fps && time >= old->blur.from && time <= old->blur.until)) &&
#endif
               old->GetHead()->GetHead()->HasPaintedPath())
            {
                moves.push_back({old, &bodies[i], time, rts.TranslateEnd(entry,fps)-start, start});
                continue;
            }
        }
        DrawLine(i, &notes);
    }
#if defined(__EMSCRIPTEN__) && defined(VMOD_ACCEL)
    Rasterizer::WebBlurRun display(false);
#ifdef VSFM_WEB_STROKE
    vsfm::WebStroke strokes;
#endif
#ifdef VSFM_WEB_TEXT_MASK
    vsfm::WebTextMask textMasks;
#endif
#endif
    if(stopped())
        for(const WordPaint& n : notes) n.w->m_fNoted = false; // not painted after all
    else
    {
#if defined(__EMSCRIPTEN__) && defined(VMOD_ACCEL)
#ifndef VMOD_PLAIN_BATCH
        const bool allow=false;
#else
        const bool allow=spd.packed && spd.packed->atlas && spd.packed->layers &&
            spd.bpp==32 && spd.pitch==4*spd.w && spd.w<=4096 && spd.h<=4096 &&
            size_t(spd.w)*spd.h>=128*1024 && rts.m_share && !rts.m_late && !rts.m_blank &&
            !tags && !casting && groups.empty() && !rts.m_hdrPass && !mixed && !dynamic &&
            !mattes && !DrawList::Wanted() && (!PictureRead() || OnlyLocalBlendRead());
#endif
#ifdef VSFM_WEB_STROKE
        // Opaque backdrops and mixed drawing runs normally use the
        // tile atlas. Do not defer a stroke that will have to be read
        // back into a CPU mask before that atlas can be assembled.
        const bool stroke=allow && bodies.empty() && moves.empty() && !notes.empty() &&
            notes.size()<=16 && !PictureRead() && (spd.packed->maskCaps&2) &&
            !vsfm::WebStroke::display && (notes.size()==1 ||
            std::all_of(notes.begin(),notes.end(),[](const WordPaint& p) {
                return !p.flatGroup && !p.viewport && !p.Rows() && dynamic_cast<CText*>(p.w);
            }));
#endif
#ifdef VSFM_WEB_TEXT_MASK
        const bool compact=allow && textBodies && !bodies.empty() && !PictureRead();
        if(compact) textMasks.Plan(bodies);
#ifdef VSFM_WEB_ROW_ATLAS
        if(compact && web_text_rows_ready()) textMasks.EnableRows();
#endif
#endif
        PaintNoted(notes,allow ? &display : nullptr
#ifdef VSFM_WEB_STROKE
                   ,stroke ? &strokes : nullptr
#endif
#ifdef VSFM_WEB_TEXT_MASK
                   ,compact ? &textMasks : nullptr
#endif
        );
#ifdef VSFM_WEB_STROKE
        if(stroke) strokes.Publish();
#endif
#ifdef VSFM_WEB_TEXT_MASK
        if(compact) textMasks.Publish();
#endif
#else
        PaintNoted(notes);
#endif
        const CRect screen(0,0,spd.w,spd.h);
        vsfm::ParallelRows((int)moves.size(), 1, [&](int first, int last)
        {
            for(int k = first; k < last; ++k) moves[k].Paint(screen);
        }, 16, 128);
        if(casting) TakeCasters();
    }
#ifdef VSFM_PLAIN_BATCH
    // The first walk has identified picture reads and joined all mask writers.
    PlainBatch plain(spd, !DrawList::Wanted() && vsfm::CpuCount() > 1 && !tags && !casting && groups.empty() &&
                     !rts.m_hdrPass && !PictureRead() && !mixed && !dynamic);
#endif
#ifdef VMOD_PLAIN_BATCH
    // The solid-body list can contain gaps. Queue the ordinary words
    // between solid runs and flush them before each direct draw.
    bool canDefer = !PictureRead();
#ifdef __EMSCRIPTEN__
    // Local blends can join the ordered presenter only after a
    // full opaque base. Keep actual video and delayed frames immediate.
    canDefer |= spd.packed && spd.packed->atlas && spd.packed->layers &&
                rts.m_share && !rts.m_late && !rts.m_blank && OnlyLocalBlendRead();
#endif
    const bool plain = !tags && !casting && groups.empty() && !rts.m_hdrPass && canDefer &&
                       !mixed && !dynamic;
#ifdef __EMSCRIPTEN__
    // The planning walk found exactly one unfiltered hidden writer
    // before all visible draws. Do not start borrowing coverage until
    // its group has finished and no later line can modify the matte.
    bool afterMask = false;
#ifndef VSFM_DISABLE_ATLAS_MATTE
    afterMask = spd.packed && spd.packed->atlas && spd.packed->layers &&
        spd.bpp==32 && spd.pitch==4*spd.w && spd.w<=4096 && spd.h<=4096 &&
        size_t(spd.w)*spd.h>=128*1024 && rts.m_share && !rts.m_late && !rts.m_blank &&
        !casting && !mixed && !dynamic && !rts.m_hdrPass && !mattes && !PictureRead() &&
        !DrawList::Wanted() && subs.size()>1 && groups.size()==1 && FlatMattes() &&
        groups[0].last==0 && layers[0].single;
#endif
    PlainBatch batch(spd,plain,afterMask);
#ifdef VMOD_ACCEL
    if(PlainBatch::Current()!=&batch) Rasterizer::WebBlurRun::Replay();
#endif
#else
    // Video and eligible SDK overlays can keep their queue through the
    // final error checks. A local batch must finish before leaving Draw.
    std::unique_ptr<PlainBatch> overlay;
    if(spd.backup && spd.backup->plain) spd.backup->plain->Start(spd,plain);
#ifndef VMOD_DISABLE_OVERLAY_BATCH
    if(!spd.backup && plain && nativeBatch && subs.size()>=2)
    {
#ifdef VMOD_NATIVE_REGION
        if(spd.overlayBatch && !spd.regionPass && !DrawList::Wanted() && box.IsRectEmpty())
            spd.overlayBatch->StartOverlay(spd,subs.size());
        else
#endif
        {
            overlay.reset(new(std::nothrow) PlainBatch);
            if(overlay) overlay->Start(spd,true);
        }
    }
#endif
#ifdef VMOD_NATIVE_REGION
    if(spd.regionPass && (!overlay || PlainBatch::Current()!=overlay.get()))
    {
        auto& pass = *spd.regionPass;
#ifndef VSFM_DISABLE_MATTE_CLEAR
        // FlatMattes proves that only hidden, isolated destinations precede
        // the first main-frame line. Every one of these draws must already
        // have a plain body. No effect can read the pending frame or draw
        // between this check and the first main-frame write. The per-frame
        // glow queue is still empty at this point.
        // A particle scene without groups may also start with a full
        // opaque solid. Only the first line qualifies: the planning walk
        // leaves its body empty for any particle, ordinary effect or gap.
        const bool simpleFirst = !tags && groups.empty() && (dynamic || mixed);
        if(pass.dirty && (simpleFirst || (mattes && !mixed && !dynamic)) && !casting &&
           !PictureRead() && !rts.m_blank && !bodies.empty() && pass.frame == spd.bits &&
           pass.width == spd.w && pass.height == spd.h && spd.pitch == spd.w*4)
        {
            const size_t i = simpleFirst ? 0 : size_t(groups.back().last) + 1;
            if(i < bodies.size() && (simpleFirst || groupOf[i] < 0) && bodies[i].word &&
               (bodies[i].color >> 24) == 255 && bodies[i].clip == CRect(0,0,spd.w,spd.h))
            {
                size_t k = 0;
                while(k < i && bodies[k].word) ++k;
                if(k == i)
                {
                    const SolidBody& b = bodies[i];
                    int w,h,x,y;
                    if(b.word->Coverage(b.at.x,b.at.y,w,h,x,y,true) &&
                       x <= 0 && y <= 0 && x+w >= spd.w && y+h >= spd.h &&
                       b.word->FullBody(-x,-y,spd.w,spd.h))
                    {
                        pass.dirty=false;
                        if(simpleFirst && dynamic && !mixed && !DrawList::Wanted() && box.IsRectEmpty() &&
                           size_t(spd.w)*spd.h>=512*1024)
                        {
                            // If the optional row index cannot be allocated,
                            // keep drawing the first body in the ordinary way.
                            try
                            {
                                pass.intervals.resize(spd.h);
                                pass.underlay=b.color&0xffffffu;
                                box=CRect(0,0,spd.w,spd.h);
                            }
                            catch(const std::bad_alloc&) {}
                        }
                    }
                }
            }
        }
#endif
#if defined(VMOD_PARTICLES) && VSFM_LINE_MOTION
        // A single dense dynamic run owns this private overlay. Its
        // unpainted background is known, even when the clear is pending.
        // Any CPU validation or fallback materialises that clear first.
        if(dynamic && !mixed && !tags && !casting && groups.empty() && !PictureRead() &&
           dynamic->deviceFirst==0 && size_t(dynamic->deviceEnd)==subs.size() &&
           !dynamic->device.config.patches && box.IsRectEmpty() &&
           pass.frame==spd.bits && pass.width==spd.w && pass.height==spd.h && spd.pitch==spd.w*4)
            pass.particles=dynamic->device.bounds;
        else
#endif
        pass.Clear();
    }
#endif
#endif
#endif
    std::unique_ptr<DrawList> list;
    if(DrawList::Wanted()) list.reset(new DrawList([this]() { before.clear(); }));
    size_t firstDraw=0;
#ifdef VMOD_NATIVE_REGION
    if(spd.regionPass && !spd.regionPass->intervals.empty()) firstDraw=1;
#endif
    for(size_t i = firstDraw; i < subs.size(); i++)
    {
        if(stopped())
        {
            if(list) list->Drop();
            DropGlows();
            break;
        }
        FlushGroups(i);
#if defined(VMOD_PLAIN_BATCH) && defined(__EMSCRIPTEN__)
        if(afterMask && i==1)
        {
            SetBlendIsolated(false);
            batch.BeginMatte(layers[0],groups[0].rc & CRect(0,0,spd.w,spd.h));
        }
#endif
        if(dynamic && dynamic->Ready(i))
        {
            size_t end = i + 1;
            while(end < subs.size() && dynamic->Ready(end)) ++end;
            if(list) list->WorkOff(DrawList::Drawings);
            const DrawList::Pause atOnce;
            dynamic->Draw(spd,box,i,end,[&](size_t j) { DrawLine(j,nullptr); });
            i = end - 1;
            continue;
        }
        if(mixed && mixed->images[i].src)
        {
            size_t end = i + 1;
            while(end < subs.size() && mixed->images[end].src) ++end;
            if(list) list->WorkOff(DrawList::Drawings);
            DrawParticles(spd, box, &mixed->images[i], end-i);
            i = end - 1;
            continue;
        }
        if(!bodies.empty() && bodies[i].word)
        {
            // A run never crosses a layer boundary. AimLine sets both
            // the destination and the dirty rectangle for this group.
            const int group = mattes ? groupOf[i] : -1;
            const size_t stop = group < 0 ? subs.size() : (size_t)groups[group].last + 1;
            size_t end = i + 1;
            while(end < stop && bodies[end].word) ++end;
            if(list) list->WorkOff(DrawList::Drawings);
#ifdef VMOD_PLAIN_BATCH
            if(auto* batch = PlainBatch::Current())
            {
#if (defined(VMOD_NATIVE_REGION) || defined(__EMSCRIPTEN__)) && !defined(VSFM_DISABLE_SOLID_JOIN)
                if(!mattes && batch->Solids(spd,box,&bodies[i],end-i))
                {
                    i = end-1;
                    continue;
                }
#endif
                batch->Flush();
            }
#endif
            if(mattes)
            {
                LineDraw d;
                AimLine(d, group);
                DrawSolidRun(d.to, *d.got, &bodies[i], end - i);
            }
            else DrawSolidRun(spd, box, &bodies[i], end - i);
            i = end - 1;
            continue;
        }
        DrawLine(i, NULL);
    }

#ifdef VSFM_PLAIN_BATCH
    plain.Finish();
#endif
#ifdef VMOD_PLAIN_BATCH
#ifdef __EMSCRIPTEN__
    batch.Finish(&spd,&box);
#elif defined(VMOD_NATIVE_REGION)
    if(overlay) overlay->FinishRegion(spd,box);
#else
    if(overlay) overlay->Finish();
#endif
#endif
    FlushGroups(subs.size());
    if(list) list->WorkOff(DrawList::End);
    list.reset();
    DrawGlows();
    ClearGroups();
    SetBlendIsolated(false);
}

// notes: the first walk, where its words are only noted
void FrameDraw::DrawLine(size_t i, std::vector<WordPaint>* notes)
{
    if(unseen[i] || noLayer[i]) return;
    CSubtitle* const s = LineAt(subs[i].idx, t);
    if(!s) return;

    LineDraw d;
    d.s = s;
    if(s->m_f3d) PutInScene(s);
    PlaceLine(d, i);
    if(s->m_f3d) PlaceCard(d);
    else if(s->blur.mode != CSubtitle::LineBlur::Off && s->blur.frame != rts.m_frames)
    {
        s->blur.frame = rts.m_frames;
        rts.PrepareLineBlur(s, fps, rt);
    }
    AimLine(d, groupOf[i]);

    // the script's own tags: those on a fill or on the outline that read the video, and the layers that do or have
    // a blend mode
    const bool grouped = groupOf[i] >= 0;
    const bool late = rts.m_late && s->m_fMadeVideo && LineCanBeLate(s, grouped);
    if(s->m_fMadeVideo && !late) NotePictureRead(true);
    for(size_t k = 0; notes && s->m_layers && k < s->m_layers->uses.size(); k++)
    {
        const vsfm::made::Tag& tag = *s->m_layers->uses[k].tag;
        const bool mode = BlendByName(CStringW(tag.blend.c_str()), BLEND_NORMAL) != BLEND_NORMAL;
        if(mode) NotePictureRead();
        if(tag.Reads(vsfm::made::pVideo) && (mode || !rts.m_late || !CanBeLate(tag, grouped))) NotePictureRead(true);
    }

    if(notes)
    {
        const Noting noting(*notes);
#if (defined(_M_X64) || defined(__wasm_simd128__)) && defined(_VSMOD) && !defined(VSFM_DISABLE_CLIP_ROWS)
        const size_t beforePaint = notes->size();
#endif
        if(textBodies && s->m_textLayout && bodies.empty()) bodies.resize(subs.size());
        const bool solid = !bodies.empty() && (!textBodies || s->m_textLayout) && (!tags || !s->m_stagger) &&
            d.nclips == 1 && !d.mask && !d.maskAt.enable && !d.maskAt.feather &&
            NoteSolidBody(s,rts.m_time,rts.m_delay,rts.m_absTime,d.alpha,d.org,d.turn,CRect(d.top,s->m_rect.Size()),
                          d.clips[0] & CRect(0,0,spd.w,spd.h),bodies[i],textBodies);
        if(!solid) PaintWords(d);
#if (defined(_M_X64) || defined(__wasm_simd128__)) && defined(_VSMOD) && !defined(VSFM_DISABLE_CLIP_ROWS)
        if(notes->size() == beforePaint + 1)
        {
            notes->back().textLayout=s->m_textLayout && !grouped && !rts.m_hdrPass;
            if(!solid && !rts.m_hdrPass) NoteCoverageWindow(d, notes->back());
            if(!grouped) NoteVisibleRows(d, notes->back());
#ifndef VSFM_DISABLE_FLAT_RANGE
            else if(!solid && notes->back().viewport && !d.alpha && rts.m_time >= 0 && !DrawList::Wanted())
            {
                const int g = groupOf[i];
                const Group& group = groups[g];
                const CWord* w = notes->back().w;
                if(group.first == group.last && group.hide && !group.depth &&
                   !w->m_style.alpha[0] && !w->m_style.outlineWidthX && !w->m_style.outlineWidthY)
                {
                    notes->back().flatGroup = true;
                    layers[g].single = w;
                }
            }
#endif
#if defined(_M_X64) && !defined(VSFM_DISABLE_FLAT_RANGE)
            else if(solid) notes->back().flatGroup = true;
#endif
        }
#endif
        return;
    }

#if defined(VMOD_PLAIN_BATCH) || defined(VSFM_PLAIN_BATCH)
#ifdef VMOD_NATIVE_REGION
    if(spd.regionPass && !spd.regionPass->intervals.empty() &&
       (s->m_layers || s->m_fMade || s->m_fMadeShape || s->m_fMadeVideo || s->m_f3d ||
        s->m_fOccl || grouped || d.maskAt.feather))
        spd.regionPass->Materialize();
#endif
    // Layers and feather clips can sample the frame before reaching
    // PieceDraw::Mix. Finish the preceding plain run before that happens.
    if(auto* batch = PlainBatch::Current())
        if(s->m_layers || s->m_fMade || s->m_fMadeShape || s->m_fMadeVideo || s->m_f3d ||
           s->m_fOccl || grouped || d.mask || d.maskAt.enable || d.maskAt.feather)
            batch->Finish();
#endif
    if(s->m_fOccl) d.alpha = 255 - (int)((255 - d.alpha) * Seen(s) + 0.5);
    if(s->m_layers || s->m_fMade) TellMade(d, i);
    // the words' outlines as the script's own tags have them in this frame
    if(s->m_fMadeShape) rts.ShapeMade(s, d.to, d.top, d.org, d.turn);
    DrawList* const list = DrawList::Current();
#if !VSFM_WEB_CANVAS
    if(list && s->m_layers) list->WorkOff(DrawList::Layers);
#endif
    std::unique_ptr<FeatherLine> feather;
    if(d.maskAt.feather && !Rasterizer::DepthOf(d.to.bits) && FeatherLine::Needed(s, d.to, rts.m_late))
    {
        if(list) list->WorkOff(DrawList::SoftClip);
        feather.reset(new FeatherLine(d.to, d.maskAt, d.mask));
        d.maskAt.tiles = feather.get();
        d.maskAt.feather = NULL;
        d.mask = NULL;
    }

    if(list) list->NextLine();
    else before.clear();
    if(s->m_layers) *d.got |= rts.DrawLayers(s, false, d.to, spd, d.top, d.org, d.turn, d.alpha, d.clips, d.nclips, d.mask, d.maskAt);
    vsfm::made::Scene scene = rts.SceneOf(s, spd);
    scene.late = late;
    if(list && s->m_fMadeVideo) list->WorkOff(DrawList::Video);
    if(s->m_fMadeVideo) ReadFrame(spd, video, scene, grouped || OneFill(s), late);
    const MadeHere here(s->m_fMade ? &scene : NULL);
    Rasterizer::s_ditherAt = (unsigned)subs[i].idx * 5;
    PaintWords(d);
#if !VSFM_WEB_CANVAS
    if(list && s->m_layers) list->WorkOff(DrawList::Layers);
#endif
    if(s->m_layers) *d.got |= rts.DrawLayers(s, true, d.to, spd, d.top, d.org, d.turn, d.alpha, d.clips, d.nclips, d.mask, d.maskAt);
    if(feather) feather->Finish();
}

// a \3d line's words: the camera they are seen through and how they take light
void FrameDraw::PutInScene(CSubtitle* s)
{
    const int cam = CameraOf(s);
    for(POSITION lp = s->GetHeadPosition(); lp; )
    {
        CLine* const l = s->GetNext(lp);
        for(POSITION wp = l->GetHeadPosition(); wp; )
        {
            CWord* const w = l->GetNext(wp);
            w->m_cam3d = cam;
            w->m_mat = s->m_mat;
            w->m_litSpace = s->m_camHash;
        }
    }
}

// what \fad or \fade takes of the line, 0 to 255
int FrameDraw::Fade(const CSubtitle* s)
{
    const Effect* const e = s->m_effects[EF_FADE]; // {\fade(a1=param[0], a2=param[1], a3=param[2], t1=t[0], t2=t[1], t3=t[2], t4=t[3]) or {\fad(t1=t[1], t2=t[2])
    if(!e) return 0;
    const int now = rts.m_time;
    int t1 = e->t[0], t2 = e->t[1], t3 = e->t[2], t4 = e->t[3];
    if(t1 == -1 && t4 == -1)
    {
        t1 = 0;
        t3 = rts.m_delay - t3;
        t4 = rts.m_delay;
    }

    double wayIn, wayOut;
    if(rts.Bent(e, t1, t2, 1, wayIn) && rts.Bent(e, t3, t4, 2, wayOut))
    {
        // each part has a p of its own, and the second starts from where the first has left the line
        double a = e->param[0] * (1 - wayIn) + e->param[1] * wayIn;
        a = a * (1 - wayOut) + e->param[2] * wayOut;
        return a <= 0 ? 0 : a >= 255 ? 255 : (int)a;
    }
    if(now < t1) return e->param[0];
    if(now < t2)
    {
        const double p = 1.0 * (now - t1) / (t2 - t1);
        return (int)(e->param[0] * (1 - p) + e->param[1] * p);
    }
    if(now < t3) return e->param[1];
    if(now < t4)
    {
        const double p = 1.0 * (now - t3) / (t4 - t3);
        return (int)(e->param[1] * (1 - p) + e->param[2] * p);
    }
    return e->param[2];
}

// Where the line is: by its tags or its effect, else beside the lines that are there already. And its clip and its fade,
// which come with these
void FrameDraw::PlaceLine(LineDraw& d, size_t i)
{
    CSubtitle* const s = d.s;
    CRect r = s->m_rect, clip = s->m_clip;
    const CSize size = r.Size();
    bool placed = false;

    if(s->m_effects[EF_MOVE]) // \pos, \move, \mover, \moves3, \moves4
    {
        const CPoint p = rts.PlaceOf(s, EF_MOVE);
        r = CRect(
                CPoint((s->m_scrAlignment % 3) == 1 ? p.x : (s->m_scrAlignment % 3) == 0 ? p.x - size.cx : p.x - (size.cx + 1) / 2,
                       s->m_scrAlignment <= 3 ? p.y - size.cy : s->m_scrAlignment <= 6 ? p.y - (size.cy + 1) / 2 : p.y),
                size);

        if(s->m_relativeTo == 1) r.OffsetRect(rts.m_vidrect.TopLeft());
        placed = true;
    }

    const bool turned = s->m_effects[EF_ORG] != NULL;
    if(turned) d.turn = rts.PlaceOf(s, EF_ORG);

    d.alpha = Fade(s);

    if(const Effect* const e = s->m_effects[EF_BANNER]) // Banner;delay=pace[;leftoright=param[1];fadeawaywidth=param[2]]
    {
        const int left = s->m_relativeTo == 1 ? rts.m_vidrect.left : 0,
                  right = s->m_relativeTo == 1 ? rts.m_vidrect.right : rts.m_size.cx;

        r.left = !!e->param[1]
                 ? (left/*marginRect.left*/ - size.cx) + Scrolled(rts.m_time, e->pace)
                 : (right /*- marginRect.right*/) - Scrolled(rts.m_time, e->pace);
        r.right = r.left + size.cx;

        clip &= CRect(left >> 3, clip.top, right >> 3, clip.bottom);
        placed = true;
    }

    if(const Effect* const e = s->m_effects[EF_SCROLL]) // Scroll up/down(toptobottom=param[3]);top=param[0];bottom=param[1];delay=pace[;fadeawayheight=param[4]]
    {
        r.top = !!e->param[3]
                ? e->param[0] + Scrolled(rts.m_time, e->pace) - size.cy
                : e->param[1] - Scrolled(rts.m_time, e->pace);
        r.bottom = r.top + size.cy;

        CRect cr(0, (e->param[0] + 4) >> 3, spd.w, (e->param[1] + 4) >> 3);
        if(s->m_relativeTo == 1)
        {
            r.top += rts.m_vidrect.top;
            r.bottom += rts.m_vidrect.top;
            cr.top += rts.m_vidrect.top >> 3;
            cr.bottom += rts.m_vidrect.top >> 3;
        }

        clip &= cr;
        placed = true;
    }

    // the clip that is a drawing, which \movevc moves (patch m006)
    d.mask = s->m_pClipper ? s->m_pClipper->m_pAlphaMask : NULL;
    d.maskAt.spd = CSize(spd.w, spd.h);
    d.maskAt.feather = s->m_feather.get();
    d.maskAt.size = s->m_pClipper ? s->m_pClipper->m_size : CSize(0, 0);
    if(s->m_effects[EF_VECTCLP])
    {
        d.maskAt.pos = rts.PlaceOf(s, EF_VECTCLP);
        d.maskAt.enable = true;
        d.maskAt.isInverse = s->m_pClipper ? s->m_pClipper->m_inverse : false;
    }

    // (a line of a hidden group stays where it is, and moves no line that is seen)
    const bool hidden = groupOf[i] >= 0 && groups[groupOf[i]].hide;
    if(!placed && !turned && !s->m_fAnimated && !hidden)
        r = rts.m_sla.AllocRect(s, segment, subs[i].idx, subs[i].layer, rts.m_collisions, rts.m_size.cy);

    d.org.x = (s->m_scrAlignment % 3) == 1 ? r.left : (s->m_scrAlignment % 3) == 2 ? r.CenterPoint().x : r.right;
    d.org.y = s->m_scrAlignment <= 3 ? r.bottom : s->m_scrAlignment <= 6 ? r.CenterPoint().y : r.top;
    d.top = CPoint(0, r.top);
    if(!turned) d.turn = d.org;

    d.nclips = 1;
    d.clips[0] = clip;
    if(s->m_clipInverse)
    {
        d.nclips = 4;
        d.clips[0] = CRect(0, 0, spd.w, clip.top);
        d.clips[1] = CRect(0, clip.top, clip.left, clip.bottom);
        d.clips[2] = CRect(clip.right, clip.top, spd.w, clip.bottom);
        d.clips[3] = CRect(0, clip.bottom, spd.w, spd.h);
    }
}

// a \3d line that has been placed, before any of its words is painted
void FrameDraw::PlaceCard(const LineDraw& d)
{
    CSubtitle* const s = d.s;
    // a curve behind the card's move that gives a depth: every word goes that much deeper
    if(s->m_deeper != s->m_deepened)
    {
        const double more = (s->m_deeper - s->m_deepened) * 80; // (\z keeps it times 80)
        for(POSITION lp = s->GetHeadPosition(); lp; )
        {
            CLine* const l = s->GetNext(lp);
            for(POSITION wp = l->GetHeadPosition(); wp; ) l->GetNext(wp)->m_style.mod_z += more;
        }
        s->m_deepened = s->m_deeper;
    }
    // \mask(name,card): the matte is laid out for where the line is at first
    if(s->m_effects[EF_MOVE])
    {
        int x, y;
        WayOf(s, EF_MOVE, rts.m_delay, (double)rts.m_absTime - rts.m_time).At(0, x, y);
        const CPoint now = rts.PlaceOf(s, EF_MOVE);
        for(POSITION lp = s->GetHeadPosition(); lp; )
        {
            CLine* const l = s->GetNext(lp);
            for(POSITION wp = l->GetHeadPosition(); wp; )
            {
                CWord* const w = l->GetNext(wp);
                w->mMatteFrom[0] = (now.x - x) / 8.0;
                w->mMatteFrom[1] = (now.y - y) / 8.0;
            }
        }
    }
    // \3dsbas1, on the card or on its camera's line: once for the frame
    if(s->m_fSized) return;
    s->m_fSized = true;
    CLine* const l = s->GetCount() > 0 ? s->GetHead() : NULL;
    CWord* const w = l && l->GetCount() > 0 ? l->GetHead() : NULL;
    if(!w || w->m_cam3d < 0 || w->m_cam3d >= (int)Scene().cams.size()) return;
    const Cam3D& cam = Scene().cams[w->m_cam3d];
    if(s->m_size3d >= 0 ? s->m_size3d != 0 : cam.sizes) CardSizes(s, CardScale(cam, w, d.org + w->JitterAt(rt), d.turn));
}

// what the line is drawn on: the frame, or the layer of its group (-1: it is in none)
void FrameDraw::AimLine(LineDraw& d, int group)
{
    Group* const g = group >= 0 ? &groups[group] : NULL;
    SetBlendIsolated(g != NULL);
    // the HDR passes: a group that recolours what is below it does so with its ordinary colours, not as black. And those
    // of a group that is there as a matte are read as they are
    Rasterizer::s_hdrPass = g && (g->hide || BlendRecolours(g->mode)) ? 0 : rts.m_hdrPass;
    d.to = spd;
    d.got = &box;
    if(g)
    {
        d.to.bits = rts.m_groupBufs[group].data();
        d.to.pitch = spd.w * 4;
        d.got = &g->rc;
    }
    SetGlowBox(d.got);
}

// What the script's own tags ask of the line: its karaoke, its place and fade, and the style of each word. Nothing, where none asks
void FrameDraw::TellMade(const LineDraw& d, size_t i)
{
    using namespace vsfm::made;
    CSubtitle* const s = d.s;
    int asks = 0;
    const auto ask = [&](const std::shared_ptr<const MOD_MADE>& made)
    {
        for(size_t k = 0; made && k < made->uses.size(); k++) asks |= made->uses[k].tag->Asks();
    };
    ask(s->m_layers);
    for(POSITION lp = s->m_fMade ? s->GetHeadPosition() : NULL; lp; )
    {
        CLine* const l = s->GetNext(lp);
        for(POSITION wp = l->GetHeadPosition(); wp; ) ask(l->GetNext(wp)->m_style.mod_grad.made);
    }
    s->m_facts.reset();
    if(!asks) return;

    const std::shared_ptr<Facts> f = std::make_shared<Facts>();
    f->line = rts.GetAt(subs[i].idx).readorder;
    f->fade = (float)(1 - min(max(Fade(s), 0), 255) / 255.0);
    const CPoint at = s->m_effects[EF_MOVE] ? rts.PlaceOf(s, EF_MOVE) : d.org;
    f->posX = at.x / 8.0 / s->m_scalex;
    f->posY = at.y / 8.0 / s->m_scaley;
    int y = d.top.y;
    for(POSITION lp = s->GetHeadPosition(); lp; )
    {
        CLine* const l = s->GetNext(lp);
        int x = s->LeftOf(l, d.org);
        for(POSITION wp = l->GetHeadPosition(); wp; )
        {
            CWord* const w = l->GetNext(wp);
            if(w->m_fLineBreak) break;
            const CPoint p = l->PlaceOf(w, CPoint(x, y));
            x += w->m_width;
            if(w->m_fWhiteSpaceChar) continue;
            Facts::Part part = { w->m_kstart, w->m_kend, w->m_ktype, p.x / 8.0, (p.x + w->m_width) / 8.0 };
            if(asks & Tag::kEdge)
            {
                // by the letters, as the edge of a \kf goes; and by the font's, not a tag's
                if(w->PathChanged())
                {
                    w->m_fShaped = false;
                    w->Repath();
                }
                w->Paint(p, d.turn);
                double box[4];
                w->OutlineBox(p.x, p.y, box);
                part.left = box[0];
                part.right = box[2];
            }
            const std::shared_ptr<Look> look = std::make_shared<Look>();
            for(int k = 0; k < 4; k++)
            {
                const COLORREF c = w->m_style.colors[k];
                for(int q = 0; q < 3; q++) look->colour[k][q] = (c >> (8 * q) & 0xff) / 255.0f;
                look->colour[k][3] = 1 - w->m_style.alpha[k] / 255.0f;
            }
            look->fs = w->m_style.mod_grad.sizes[0];
            look->bord = w->m_style.mod_grad.sizes[1];
            look->shad = w->m_style.mod_grad.sizes[2];
            look->part = (int)f->parts.size();
            w->mLook = look;
            f->parts.push_back(part);
        }
        y += l->m_ascent + l->m_descent;
    }
    s->m_facts = f;
}

// \occl: how much of the line the cards between the camera and its point leave seen, 0 to 1
double FrameDraw::Seen(const CSubtitle* s)
{
    const double sz = (s->m_scalex + s->m_scaley) / 2;
    return Rasterizer::OcclusionAt(s->m_occl[0] * s->m_scalex, s->m_occl[1] * s->m_scaley,
                                   s->m_occl[2] * sz, s->m_occl[3] * sz, s->m_occl[4] / 100.0);
}

// all its shadows, over them all its borders, over them its letters
void FrameDraw::PaintWords(LineDraw& d)
{
    typedef CRect (CLine::*Part)(SubPicDesc&, CRect&, BYTE*, CPoint, CPoint, int, int, MOD_MOVEVC&, REFERENCE_TIME);
    static const Part parts[] = { &CLine::PaintShadow, &CLine::PaintOutline, &CLine::PaintBody };
    for(const Part part : parts)
    {
        CPoint p = d.top;
        for(POSITION pos = d.s->GetHeadPosition(); pos; )
        {
            CLine* const l = d.s->GetNext(pos);
            p.x = d.s->LeftOf(l, d.org);
            for(int k = 0; k < d.nclips; k++)
                *d.got |= (l->*part)(d.to, d.clips[k], d.mask, p, d.turn, rts.m_time, d.alpha, d.maskAt, rt);
            p.y += l->m_ascent + l->m_descent;
        }
    }
}

HRESULT CRenderedTextSubtitle::RenderFrame(SubPicDesc& spd, REFERENCE_TIME rt, double fps, RECT& bbox)
{
    const DrawingState state(*this);
    if(m_scene->text) m_scene->text->Begin();

    if(m_size != CSize(spd.w * 8, spd.h * 8) || m_vidrect != CRect(spd.vidrect.left * 8, spd.vidrect.top * 8, spd.vidrect.right * 8, spd.vidrect.bottom * 8))
        Init(CSize(spd.w, spd.h), spd.vidrect);

    m_frames++;

#if VSFM_NATIVE_GPU
    m_scene->nativeGpu.Tidy();
    m_scene->glass.Tidy();
    m_scene->formulas.Tidy();
    if(m_dynamic) m_dynamic->Tidy();
#endif
#if VSFM_CANVAS
    // from here to the end its time counts
    struct Timed
    {
        vsfm::gpu::CanvasHost& canvas;
        Timed(vsfm::gpu::CanvasHost& c, const SubPicDesc& to) : canvas(c) { canvas.Frame(to); }
        ~Timed() { canvas.Done(); }
    } timed(m_scene->canvas, spd);
#endif

    FrameDraw frame(*this, spd, rt, fps);
    if(!frame.TakeLines()) return S_FALSE;
    if(frame.particlesOnly)
    {
        bbox = frame.box;
        return frame.box.IsRectEmpty() ? S_FALSE : S_OK;
    }
    frame.TakeCameras();
    frame.TakeCameraMoves();
    frame.TakeLights();
    frame.SortCards();
    frame.HiddenGroupsFirst();
    frame.MakeGroups();
    frame.Draw();

    bbox = frame.box;
    return !frame.subs.empty() && !frame.box.IsRectEmpty() ? S_OK : S_FALSE;
}

#ifndef VMOD_PORTABLE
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
#endif
