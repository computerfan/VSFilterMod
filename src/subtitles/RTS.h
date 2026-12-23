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

#pragma once

#include "STS.h"
#include "Rasterizer.h"
#include "..\SubPic\ISubPic.h"
#include "Smoke.h"
#include "Liquid.h"
#include "Ink.h"

// a font for a style, borrowed from a cache of the fonts made so far (it is never deleted through this object)
struct RenderScene;

class CMyFont : public CFont
{
public:
    int m_ascent, m_descent;
    LOGFONT m_lf; // as the font was made: the key of the text cache
    void* m_gen;  // the cache's generation of fonts it belongs to

    CMyFont(STSStyle& style);
    ~CMyFont();
};

class CPolygon;

class CWord : public Rasterizer
{
    bool m_fDrawn;
    CPoint m_p;
    
#if defined (_VSMOD) && defined(_LUA)
    void CustomTransform(CPoint org, CString F, int Layer);
#endif

    void Transform(CPoint org);

    bool CreateOpaqueBox();

protected:
    double m_scalex, m_scaley;
    CStringW m_str;

    virtual bool CreatePath() = 0;

public:
    bool m_fWhiteSpaceChar, m_fLineBreak;
    const CStringW& Text() const { return m_str; }

    STSStyle m_style;

    CPolygon* m_pOpaqueBox;

    bool isOpaqueBox;

    int m_ktype, m_kstart, m_kend;

    int m_width, m_ascent, m_descent;

    CWord(STSStyle& style, CStringW str, int ktype, int kstart, int kend, double scalex, double scaley); // str[0] = 0 -> m_fLineBreak = true (in this case we only need and use the height of m_font from the whole class)
    virtual ~CWord();

    virtual CWord* Copy() = 0;
    virtual bool Append(CWord* w);

#if defined (_VSMOD) && defined(_LUA)
    void Paint(CPoint p, CPoint org, int Layer);
#else
    void Paint(CPoint p, CPoint org);
#endif

    // Painting many words at once (see CRenderedTextSubtitle::Render): while a frame is only walked, Paint notes
    // where a word is first painted. PaintPath then makes the outlines one at a time (they come from the one GDI
    // device) and PaintApart does the rest, on any thread. PaintPath is false for a word left to Paint.
    bool m_fNoted;
    bool PaintPath(bool full);
    void PaintApart(CPoint p, CPoint org, bool full);
#ifdef _VSMOD
    // \3d: the frame's camera the word is seen through (-1: drawn flat), where its line puts the word's body and where
    // the word was first painted (1/8 pixels). The word is seen at its body's place; a shadow moves it on screen.
    int m_cam3d;
    CPoint m_anchor, m_tp;
    // \light: how the word takes light, and the camera name of its scene (set with m_cam3d)
    Mat3D m_mat;
    int m_litSpace;
    // \liquid: an outline to take the place of the glyphs' when the word's outline is next made (64ths of a pixel
    // from the frame's corner, see Liquid.h); Repath has it made again when next painted
    bool m_fLiquidPath;
    std::vector<POINT> m_liquidPts;
    std::vector<BYTE> m_liquidTypes;
    void Repath() { m_fDrawn = false; }
    // \jitter: how far the word is moved at a time, in eighths of a pixel of the frame
    CPoint JitterAt(REFERENCE_TIME rt) { return m_style.mod_jitter.getOffset(rt, m_scalex, m_scaley); }
private:
    void Transform3D(CPoint org);
    void UseLiquidPath(CPoint p);
#endif
};

class CText : public CWord
{
protected:
    virtual bool CreatePath();

public:
    CText(STSStyle& style, CStringW str, int ktype, int kstart, int kend, double scalex, double scaley);

    virtual CWord* Copy();
    virtual bool Append(CWord* w);
};

class CPolygon : public CWord
{
    bool Get6BitFixedPoint(CStringW& str, LONG& ret);
    bool GetLONG(CStringW& str, LONG& ret);
    bool GetPOINT(CStringW& str, POINT& ret);
    bool ParseStr();

protected:
    double m_scalex, m_scaley;
    int m_baseline;

    CAtlArray<BYTE> m_pathTypesOrg;
    CAtlArray<CPoint> m_pathPointsOrg;

    virtual bool CreatePath();

public:
    CPolygon(STSStyle& style, CStringW str, int ktype, int kstart, int kend, double scalex, double scaley, int baseline);
    virtual ~CPolygon();

    virtual CWord* Copy();
    virtual bool Append(CWord* w);
};

class CClipper : public CPolygon
{
private:
    CWord* Copy();
    virtual bool Append(CWord* w);

public:
#if defined (_VSMOD) && defined(_LUA)
    CString LuaStyle;
    CClipper(CStringW str, CSize size, double scalex, double scaley, bool inverse, CString LuaStyle, lua_State * L, std::wofstream * LuaLog, int entry);

    void ParseLuaTable(STSStyle& style, CPoint & pos, CPoint & org);
#else
    CClipper(CStringW str, CSize size, double scalex, double scaley, bool inverse);
#endif
    virtual ~CClipper();

    CSize m_size;
    bool m_inverse;
    BYTE* m_pAlphaMask;
};

class CLine : public CAtlList<CWord*>
{
public:
    int m_width, m_ascent, m_descent, m_borderX, m_borderY;

    virtual ~CLine();

    void Compact();

#ifdef _VSMOD // patch m006. moveable vector clip
    CRect PaintShadow(SubPicDesc& spd, CRect& clipRect, BYTE* pAlphaMask, CPoint p, CPoint org, int time, int alpha, MOD_MOVEVC& mod_vc, REFERENCE_TIME rt);
    CRect PaintOutline(SubPicDesc& spd, CRect& clipRect, BYTE* pAlphaMask, CPoint p, CPoint org, int time, int alpha, MOD_MOVEVC& mod_vc, REFERENCE_TIME rt);
    CRect PaintBody(SubPicDesc& spd, CRect& clipRect, BYTE* pAlphaMask, CPoint p, CPoint org, int time, int alpha, MOD_MOVEVC& mod_vc, REFERENCE_TIME rt);
#else
    CRect PaintShadow(SubPicDesc& spd, CRect& clipRect, BYTE* pAlphaMask, CPoint p, CPoint org, int time, int alpha);
    CRect PaintOutline(SubPicDesc& spd, CRect& clipRect, BYTE* pAlphaMask, CPoint p, CPoint org, int time, int alpha);
    CRect PaintBody(SubPicDesc& spd, CRect& clipRect, BYTE* pAlphaMask, CPoint p, CPoint org, int time, int alpha);
#endif
};

enum eftype
{
    EF_MOVE = 0,	// {\move(x1=param[0], y1=param[1], x2=param[2], y2=param[3], t1=t[0], t2=t[1])} or {\pos(x=param[0], y=param[1])}
    EF_ORG,			// {\org(x=param[0], y=param[1])}
    EF_FADE,		// {\fade(a1=param[0], a2=param[1], a3=param[2], t1=t[0], t2=t[1], t3=t[2], t4=t[3])} or {\fad(t1=t[1], t2=t[2])
    EF_BANNER,		// Banner;delay=param[0][;lefttoright=param[1];fadeawaywidth=param[2]]
    EF_SCROLL,		// Scroll up/down=param[3];top=param[0];bottom=param[1];delay=param[2][;fadeawayheight=param[4]]
#ifdef _VSMOD // patch m006. moveable vector clip
    EF_VECTCLP
#endif
};

#ifdef _VSMOD // patch m006. moveable vector clip
#define EF_NUMBEROFEFFECTS 6
#else
#define EF_NUMBEROFEFFECTS 5
#endif

class Effect
{
public:
    enum eftype type;
    int param[9];
    int t[4];
};

#ifdef _VSMOD
// what a \camera line says, in script pixels and degrees (see CRenderedTextSubtitle::Render)
struct Cam3DParams
{
    float pos[3], tgt[3];       // \cpos, \ctarget
    float roll, fov;            // \croll, \fov
    float k1, k2;               // \lens distortion
    float focus, aperture;      // \dof
    float bladeAngle, gain;
    int lens, blades;
    float shutter, phase;       // \shutter: degrees of a frame
    bool hasPos, hasTgt, hasPhase;

    void clear()
    {
        for(int k = 0; k < 3; k++) pos[k] = tgt[k] = 0;
        roll = 0;
        fov = 39.6f; // a 50 mm lens on a 36 mm wide frame
        k1 = k2 = 0;
        focus = aperture = 0;
        bladeAngle = 0;
        gain = 1;
        lens = blades = 0;
        shutter = phase = 0;
        hasPos = hasTgt = hasPhase = false;
    }
};

// what a \light line says, in script pixels, degrees and percent (see CRenderedTextSubtitle::Render)
struct Light3DParams
{
    float pos[3], tgt[3];       // \lpos, \ltarget
    float intensity;            // \lint
    float radius, distance;     // \lfall
    float rayRadius, rayDistance; // \lfall's 4th and 5th: how far its \rays reach (below 0: as far as its light)
    float cone, feather;        // \lcone
    int type, fall;             // \ltype, \lfall
    float shadowDark, shadowDiff; // \lshadow: percent (0: no shadows), pixels
    COLORREF color;             // the line's \1c
    bool hasPos, hasTgt;

    void clear()
    {
        for(int k = 0; k < 3; k++) pos[k] = tgt[k] = 0;
        intensity = 100;
        radius = distance = 500;
        rayRadius = rayDistance = -1;
        cone = 90;
        feather = 50;
        type = fall = 0;
        shadowDark = shadowDiff = 0;
        color = 0xFFFFFF;
        hasPos = hasTgt = false;
    }
};
#endif

#if defined (_VSMOD) && defined(_LUA)
class CSubtitle : public CAtlList<CLine*>, public CMyLua
#else
class CSubtitle : public CAtlList<CLine*>
#endif
{
    int GetFullWidth();
    int GetFullLineWidth(POSITION pos);
    int GetWrapWidth(POSITION pos, int maxwidth);
    CLine* GetNextLine(POSITION& pos, int maxwidth);

public:
    int m_scrAlignment;
    int m_wrapStyle;
    bool m_fAnimated;
    int m_relativeTo;

    Effect* m_effects[EF_NUMBEROFEFFECTS];

    CAtlList<CWord*> m_words;

    CClipper* m_pClipper;

    CRect m_rect, m_clip;
    int m_topborder, m_bottomborder;
    bool m_clipInverse;

    double m_scalex, m_scaley;

    int m_frame; // the Render call it was made in

#ifdef _VSMOD
    // \3d: seen through a camera; \camera: a camera, which draws nothing. m_camHash names the camera (0: unnamed)
    bool m_f3d, m_fCamera;
    int m_camHash;
    Cam3DParams m_cam;
    // \light: a light of the scene of the camera m_camHash names, which draws nothing; \mat \lit: how its \3d
    // cards take light
    bool m_fLight;
    Light3DParams m_light;
    Mat3D m_mat;
    // \occl(x,y,z[,radius[,strength]]): drawn as far as the \cast cards nearer the camera than z leave (x, y) seen
    bool m_fOccl;
    float m_occl[5];
    // \smoke(amount[,rise[,life[,swirl[,wind[,glow]]]]]): smoke given off by the glyphs, drawn beneath the line; its
    // tags in the order written, the \t ones as they animate, so that its values can be had for any moment of the line
    bool m_fSmoke;
    std::vector<SmokeOp> m_smoke;
    // \liquid(melt[,firm[,gravity[,viscosity[,floor]]]]): the glyphs as a liquid; its tags as \smoke's are kept
    std::shared_ptr<const MOD_MADE> m_layers; // the script's own tags that draw a layer under or over the line; NULL: none
    bool m_fMade;        // tags of the script's own on some of its words
    bool m_fMadeShape;   // ... that give words another outline
    bool m_fMadeVideo;   // ... that read the video
    bool m_fLiquid;
    std::vector<LiquidOp> m_liquid;
    // \ink(amount[,speed[,life[,size[,sink[,spread]]]]]): ink given off by the glyphs into the water about them, drawn
    // beneath the line; its tags as \smoke's are kept
    bool m_fInk;
    std::vector<SmokeOp> m_ink;
#endif

public:
    CSubtitle();
    virtual ~CSubtitle();
    virtual void Empty();

    void CreateClippers(CSize size);

    void MakeLines(CSize size, CRect marginRect);
};

#ifdef _VSMOD
// whether a line's text has the tag, in short or in full (\~vmoe~tag)
bool HasVmoeTag(const CStringW& s, LPCWSTR tag);
#endif

class CScreenLayoutAllocator
{
    typedef struct
    {
        CRect r;
        int segment, entry, layer;
    } SubRect;

    CAtlList<SubRect> m_subrects;

public:
    virtual void Empty();

    void AdvanceToSegment(int segment, const CAtlArray<int>& sa);
    CRect AllocRect(CSubtitle* s, int segment, int entry, int layer, int collisions);
};

class CLibassRenderer;

[uuid("537DCACA-2812-4a4f-B2C6-1A34C17ADEB0")]
class CRenderedTextSubtitle : public CSimpleTextSubtitle, public ISubPicProviderImpl, public ISubStream
{
    CAtlMap<int, CSubtitle*> m_subtitleCache;

    CScreenLayoutAllocator m_sla;

#if defined(_VSMOD) && defined(_LUA)
    int   m_entry; // Id of line

    int   m_start; // Start time
    int   m_end;   // End time
#endif

    CSize m_size;
    CRect m_vidrect;

    // temp variables, used when parsing the script
    int m_time, m_delay;
    int m_absTime; // time of the frame being rendered, ms
    int m_frames; // Render calls so far
#ifdef _VSMOD
    std::vector<std::vector<DWORD> > m_groupBufs; // \group: one frame-sized buffer per group, left transparent between uses
#endif
    int m_animStart, m_animEnd;
    double m_animAccel;
    int m_ktype, m_kstart, m_kend;
    int m_nPolygon;
    int m_polygonBaselineOffset;
    STSStyle *m_pStyleOverride; // the app can decide to use this style instead of a built-in one
    bool m_doOverrideStyle;

    void ParseEffect(CSubtitle* sub, CString str);
    void ParseString(CSubtitle* sub, CStringW str, STSStyle& style);
    void ParsePolygon(CSubtitle* sub, CStringW str, STSStyle& style);
    bool ParseSSATag(CSubtitle* sub, CStringW str, STSStyle& style, STSStyle& org, bool fAnimate = false);
    void ParseMadeTag(CSubtitle* sub, const CStringA& name, const std::vector<CStringW>& params, STSStyle& style, bool fAnimate);
#ifdef _VSMOD
    bool LoadModImage(const CString& name, MOD_PNGIMAGE& out);
    // \smoke (\ink when ink): the line's smoke (ink), from its glyphs as the body pass will draw them (the line placed
    // by p2, org, org2 as Render places it), onto spd
    CRect DrawSmoke(CSubtitle* s, int entry, const STSEntry& stse, SubPicDesc& spd, CPoint p2, CPoint org, CPoint org2,
                    int alpha, bool ink = false);
    // the script's own tags on the outline: the words' outlines made again where the tags' field passes a half (placed as
    // for DrawSmoke)
    void ShapeMade(CSubtitle* s, SubPicDesc& spd, CPoint p2, CPoint org, CPoint org2);
    // the script's own layers, under the line or over it, with the glyphs as they are in this frame (placed as for
    // DrawSmoke), inside the rectangles and the clip mask
    CRect DrawLayers(CSubtitle* s, bool over, SubPicDesc& spd, const SubPicDesc& frame, CPoint p2, CPoint org, CPoint org2,
                     int alpha, const CRect* clips, int nclips, BYTE* pAlphaMask, const MOD_MOVEVC& mod_vc);
    // \liquid: the line's words given the outlines the liquid has now (placed as for DrawSmoke)
    void ShapeLiquid(CSubtitle* s, int entry, const STSEntry& stse, SubPicDesc& spd, CPoint p2, CPoint org, CPoint org2);
#endif
    bool ParseHtmlTag(CSubtitle* sub, CStringW str, STSStyle& style, STSStyle& org);

#if defined(_VSMOD) && defined(_LUA)
    void ParseLuaTable(CSubtitle* sub, STSStyle& style);
#endif

    double CalcAnimation(double dst, double src, bool fAnimate);

    CSubtitle* GetSubtitle(int entry);

protected:
    virtual void OnChanged();
    virtual void OnOpened();

    CLibassRenderer* m_libass; // draws the script in this renderer's place; NULL: it does not

public:
    // whether libass draws the script (LibassRenderer.h): called before Open. New scripts begin with s_useLibass,
    // the DirectShow filter's setting
    void UseLibass(bool use);
    static bool s_useLibass;

    // the HDR pass (TextSubMod's hdr): above 1, Render draws only the light beyond SDR white of the \hdr lines,
    // (g-1)/(this-1) of it, and every other line as an occluder; below 0, every line as an occluder
    float m_hdrPass;

    // what a render puts together for its frame and its helpers read (RTS.cpp), and the lock that lets one render
    // of this script run at a time (renders of other scripts run alongside)
    RenderScene* m_scene;
    SRWLOCK m_renderLock;

    CRenderedTextSubtitle(CCritSec* pLock, STSStyle *styleOverride = NULL, bool doOverride = false);
    virtual ~CRenderedTextSubtitle();

    virtual void Copy(CSimpleTextSubtitle& sts);
    virtual void Empty();

    // call to signal this RTS to ignore any of the styles and apply the given override style
    void SetOverride(bool doOverride = true, STSStyle *styleOverride = NULL)
    {
        m_doOverrideStyle = doOverride;
        if(styleOverride != NULL) m_pStyleOverride = styleOverride;
    }

public:
    bool Init(CSize size, CRect vidrect); // will call Deinit()
    void Deinit();

    DECLARE_IUNKNOWN
    STDMETHODIMP NonDelegatingQueryInterface(REFIID riid, void** ppv);

    // ISubPicProvider
    STDMETHODIMP_(POSITION) GetStartPosition(REFERENCE_TIME rt, double fps);
    STDMETHODIMP_(POSITION) GetNext(POSITION pos);
    STDMETHODIMP_(REFERENCE_TIME) GetStart(POSITION pos, double fps);
    STDMETHODIMP_(REFERENCE_TIME) GetStop(POSITION pos, double fps);
    STDMETHODIMP_(bool) IsAnimated(POSITION pos);
    STDMETHODIMP Render(SubPicDesc& spd, REFERENCE_TIME rt, double fps, RECT& bbox);
    HRESULT RenderFrame(SubPicDesc& spd, REFERENCE_TIME rt, double fps, RECT& bbox);

    // IPersist
    STDMETHODIMP GetClassID(CLSID* pClassID);

    // ISubStream
    STDMETHODIMP_(int) GetStreamCount();
    STDMETHODIMP GetStreamInfo(int i, WCHAR** ppName, LCID* pLCID);
    STDMETHODIMP_(int) GetStream();
    STDMETHODIMP SetStream(int iStream);
    STDMETHODIMP Reload();
};
