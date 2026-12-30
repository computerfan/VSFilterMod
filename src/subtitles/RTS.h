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

#include <unordered_map>
#include <unordered_set>
#include "STS.h"
#include "Rasterizer.h"
#include "MatteDepth.h"
#ifndef VMOD_PORTABLE
#include "Vertical.h"
#include "../subpic/ISubPic.h"
#endif
#include "TagTable.h"
#ifdef VMOD_ACCEL
#include "../libass-vmod/gpu/Device.h"
#endif


// a font for a style, borrowed from a cache of the fonts made so far (it is never deleted through this object)
struct RenderScene;
namespace vsfm { struct Stagger; class LetterMotion; struct AssPath; }

#ifndef VMOD_PORTABLE
class CMyFont : public CFont
{
public:
    int m_ascent, m_descent;
    LOGFONT m_lf;  // as the style asks for it: the key of the text cache
    int m_part;    // the font is that many times smaller, because Windows does not make letters of any size (LetterSize.h),
    double m_grow; // and what is measured in it or drawn with it is to be made larger by this much: 1, or near m_part
    void* m_gen;   // the cache's generation of fonts it belongs to

    // part, a power of two: how many times smaller at least
    CMyFont(STSStyle& style, int part = 1);
    ~CMyFont();
};

#endif

class CPolygon;

class CWord : public Rasterizer
{
    bool m_fDrawn;
    bool m_motionDirty = false; // re-use the outline even when the trail changes
    CPoint m_p;
    
    bool CreateOpaqueBox();
    bool CreateBorders();

    // whether its soft edges are kept finer than the 255 levels of a pixel's coverage (\dither)
    bool FineEdges() const
    {
#ifdef _VSMOD
        return m_style.mod_grad.dither != 0;
#else
        return false;
#endif
    }

protected:
    double m_scalex, m_scaley; // how large a script pixel is on the picture, for a drawing too
    double m_eyex, m_eyey; // how large a pixel of the video is on the picture, or one of LayoutRes where the script names it
    double m_par;    // how wide such a pixel is against its height: letters are that much wider, and turn as if they were not
    CStringW m_str;

    // How far away the eye is for \frx and \fry, in 64ths of a pixel of the picture: 312.5 pixels of the video or of
    // LayoutRes. After Masaiki/VSFilterMod@a1a0cec5; xy-VSFilter and libass have it there too
    double EyeX() const { return m_eyex * 20000.0; }
    double EyeY() const { return m_eyey * 20000.0; }
    // what the depth of \z and \rndz on a flat line counts in: the pixels of the eye
    double DepthScale() const { return (m_eyex + m_eyey) / 2; }

    void Transform(CPoint org);
    virtual bool CreatePath() = 0;

public:
    bool m_fWhiteSpaceChar, m_fLineBreak;
    const CStringW& Text() const { return m_str; }

    STSStyle m_style;

    CPolygon* m_pOpaqueBox;

    bool isOpaqueBox;

    int m_ktype, m_kstart, m_kend;
    bool m_opensSyllable; // the first word behind a \k: it is not joined to the word before, not even when it has no length

    int m_width, m_ascent, m_descent;

    void SetEye(double x, double y, double par) { m_eyex = x; m_eyey = y; m_par = par; }

    CWord(STSStyle& style, CStringW str, int ktype, int kstart, int kend, double scalex, double scaley); // str[0] = 0 -> m_fLineBreak = true (in this case we only need and use the height of m_font from the whole class)
    virtual ~CWord();

    virtual CWord* Copy() = 0;
    virtual bool Append(CWord* w);

    void Paint(CPoint p, CPoint org);

    // whether the word has a border of its own at that time: one that rounds to nothing leaves no outline, and the shadow is the
    // body's then (from Masaiki, 1837efae)
    bool HasBorder() const;
    bool HasBorder(int time) const { return !(m_ktype == 2 && time < m_kstart) && HasBorder(); }

    // Painting many words at once (see CRenderedTextSubtitle::Render): while a frame is only walked, Paint notes
    // where a word is first painted. PaintPath then makes the outlines one at a time (they come from the one GDI
    // device) and PaintApart does the rest, on any thread. PaintPath is false for a word left to Paint.
    bool m_fNoted;
    bool PaintPath(bool full);
    bool HasPaintedPath() const { return m_fDrawn; }
    bool NeedsRasterize(CPoint p) const
    {
        return m_motionDirty || (m_p.x & 7) != (p.x & 7) || (m_p.y & 7) != (p.y & 7);
    }
    bool NeedsPaint(CPoint p, const RECT* rows) const { return NeedsRasterize(p) || !CoversRows(p.y, rows); }
    void PaintApart(CPoint p, CPoint org, bool full, const RECT* rows = nullptr, bool flatGroup = false, const RECT* viewport = nullptr);
#ifdef _VSMOD
    // \3d: the frame's camera the word is seen through (-1: drawn flat), where its line puts the word's body and where
    // the word was first painted (1/8 pixels). The word is seen at its body's place; a shadow moves it on screen.
    int m_cam3d;
    CPoint m_anchor, m_tp;
    double m_sizes; // \3dsbas1: what the word's lengths have been multiplied by for its distance (1: nothing)
    // \light: how the word takes light, and the camera name of its scene (set with m_cam3d)
    Mat3D m_mat;
    int m_litSpace;
    // an outline to take the place of the glyphs' when the word's outline is next made, from a tag of the script's own
    // (64ths of a pixel from the frame's corner, see Trace in MadeTags.h); Repath has it made again when next painted
    bool m_fShaped;
    std::vector<POINT> m_shapedPts;
    std::vector<BYTE> m_shapedTypes;
    void Repath() { m_fDrawn = false; }
    bool m_wantsFace; // a layer of the line reads the place on its glyphs (Rasterizer::mFace)
    int m_layered;    // the line has layers of the script's own tags; 2: that go along with the word
    void SetLineBlur(const float motion[2][6], float open, float close);
    int Patterned() const; // whether more than one colour may be on its card, in this frame or another; 2: that go along with it
    // \jitter: how far the word is moved at a time, in eighths of a pixel of the frame
    CPoint JitterAt(REFERENCE_TIME rt) { return m_style.mod_jitter.getOffset(rt); }
    double SceneDepth() const { return m_style.mod_z / 80 * (m_scalex + m_scaley) / 2; } // \z and \pos(x,y,z) keep it times 80
    // whether the word is seen turned. Then: around its letters where they would be if they were not, painted at p; and
    // the plane they lie in, from the frame to those places and back (pixels), by where the corners of `box` there are
    // seen. False: it is seen from its edge
    bool Turned() const;
    void FlatBox(CPoint p, double box[4]) const { for(int i = 0; i < 4; i++) box[i] = (i & 1 ? p.y : p.x) / 8.0 + m_flat[i]; }
    bool PlaneOf(CPoint p, CPoint org, const double box[4], double to[9], double from[9]) const;
private:
    void Transform3D(CPoint org);
    bool SeenAt(double x, double y, CPoint org, double& u, double& v) const;
    bool SeenFrom(double x, double y, CPoint org, double& u, double& v) const;
    double m_flat[4]; // FlatBox from the word's anchor, with m_wantsFace
    void FindFace(CPoint org);
    void UseShapedPath(CPoint p);
#endif
};

class CText : public CWord
{
#ifdef _VSMOD
#ifdef VMOD_WEB_HELPERS
    std::weak_ptr<const vsfm::AssPath> m_measuredPath;
#endif
#ifdef VMOD_WEB_HELPERS
    struct Retired
    {
        void* p=nullptr;
        Retired() = default;
        Retired(const Retired&) {}
        Retired& operator=(const Retired&) { Reset(); return *this; }
        ~Retired() { Reset(); }
        void Reset(void* block=nullptr);
    } m_retired;
#endif
    std::shared_ptr<vsfm::LetterMotion> m_motion;
    friend class CSubtitle;
    // the outline of the letters of \vert, in the font selected into the text's context
#ifndef VMOD_PORTABLE
    bool CreateVerticalPath(const std::vector<vert::Part>& parts, const CMyFont& font);
#endif
#endif

protected:
    virtual bool CreatePath();

public:
    struct Measure { int width = 0, ascent = 0, descent = 0; };
    CText(STSStyle& style, CStringW str, int ktype, int kstart, int kend, double scalex, double scaley,
          Measure* measure = nullptr);
#ifdef _VSMOD
    void LayoutAgain(const Measure& size);
#ifdef VMOD_WEB_HELPERS
    bool PaintMeasuredPath();
#endif
#endif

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
    int m_divide, m_baseline;

    CAtlArray<BYTE> m_pathTypesOrg;
    CAtlArray<CPoint> m_pathPointsOrg;

    virtual bool CreatePath();

public:
    // divide: how many units of the drawing make a script pixel
    CPolygon(STSStyle& style, CStringW str, int ktype, int kstart, int kend, double scalex, double scaley, int baseline, int divide = 1);
    CPolygon(STSStyle&& style, CStringW str, int ktype, int kstart, int kend, double scalex, double scaley, int baseline, int divide = 1)
        : CPolygon(style, str, ktype, kstart, kend, scalex, scaley, baseline, divide) {}
    virtual ~CPolygon();
#ifdef _VSMOD
    bool FixedPath() const { return !m_baseline && m_pathPointsOrg.GetCount()>=3; }
    void LayoutDrawing();
    // A small optional extension of the fixed path. The formula library
    // owns all programs; eviction returns this drawing to ordinary replay.
    struct DrawingPlan
    {
        struct Values { double x=0,y=0,pen=0; BYTE body=0,edge=0; };
        Values src,dst;
        int start=0,end=0;
        BYTE fields[3]={};
        std::weak_ptr<const vsfm::made::Tag> curve[3];
    };
    std::unique_ptr<DrawingPlan> m_drawingPlan;
#endif

    virtual CWord* Copy();
    virtual bool Append(CWord* w);
};

class CClipper : public CPolygon
{
private:
    CWord* Copy();
    virtual bool Append(CWord* w);

public:
    CClipper(CStringW str, CSize size, double scalex, double scaley, bool inverse, int divide = 1);
    virtual ~CClipper();
    void MakeMask(double blur);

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

    CPoint PlaceOf(const CWord* w, CPoint p) const;
    CRect PaintShadow(SubPicDesc& spd, CRect& clipRect, BYTE* pAlphaMask, CPoint p, CPoint org, int time, int alpha, MOD_MOVEVC& mod_vc, REFERENCE_TIME rt);
    CRect PaintOutline(SubPicDesc& spd, CRect& clipRect, BYTE* pAlphaMask, CPoint p, CPoint org, int time, int alpha, MOD_MOVEVC& mod_vc, REFERENCE_TIME rt);
    CRect PaintBody(SubPicDesc& spd, CRect& clipRect, BYTE* pAlphaMask, CPoint p, CPoint org, int time, int alpha, MOD_MOVEVC& mod_vc, REFERENCE_TIME rt);
};

enum eftype
{
    EF_MOVE = 0,	// {\move(x1=param[0], y1=param[1], x2=param[2], y2=param[3], t1=t[0], t2=t[1])} or {\pos(x=param[0], y=param[1])}
    EF_ORG,			// {\org(x=param[0], y=param[1])}
    EF_FADE,		// {\fade(a1=param[0], a2=param[1], a3=param[2], t1=t[0], t2=t[1], t3=t[2], t4=t[3])} or {\fad(t1=t[1], t2=t[2])
    EF_BANNER,		// Banner;delay=pace[;lefttoright=param[1];fadeawaywidth=param[2]]
    EF_SCROLL,		// Scroll up/down=param[3];top=param[0];bottom=param[1];delay=pace[;fadeawayheight=param[4]]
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
    double pace; // EF_BANNER, EF_SCROLL: the milliseconds a pixel of the picture takes
#ifdef _VSMOD
    // \~vmoe~curve(...) or a curve of the script's own right behind the tag: the way it goes (none: evenly)
    std::shared_ptr<const vsfm::made::Tag> curve;
    float curveValue[vsfm::made::kMostParams * 4];
#endif
};

#ifdef _VSMOD
// what a \camera line says, in script pixels and degrees (see CRenderedTextSubtitle::Render)
struct Cam3DParams
{
    float pos[3], tgt[3];       // \cpos, \ctarget
    float roll, fov;            // \croll, \fov
    float k1, k2;               // \lens distortion
    float focus, aperture;      // \dof
    float bladeAngle, gain, soft;
    int lens, blades;
    float shutter, phase;       // \shutter: degrees of a frame
    bool hasPos, hasTgt, hasPhase;
    bool ortho;                 // \ortho1 on the line: the parallel lens, whatever \lens names
    bool sizes;                 // \3dsbas1 on the line: for every card it draws
    float jit[2];               // \jitter on the line: what a flat line would be moved now, frame pixels

    void clear()
    {
        ortho = sizes = false;
        jit[0] = jit[1] = 0;
        for(int k = 0; k < 3; k++) pos[k] = tgt[k] = 0;
        roll = 0;
        fov = 39.6f; // a 50 mm lens on a 36 mm wide frame
        k1 = k2 = 0;
        focus = aperture = 0;
        bladeAngle = 0;
        gain = 1;
        soft = 0;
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

// the edges of a box \clip in pixels of the video, with their fractions: a \t takes them on from there. What is drawn ends
// on whole pixels, those the edges lie in
struct ClipEdges
{
    double left, top, right, bottom;
    void SetRect(double l, double t, double r, double b) { left = l; top = t; right = r; bottom = b; }
    operator CRect() const { return CRect((int)floor(left), (int)floor(top), (int)floor(right), (int)floor(bottom)); }
};

class CSubtitle : public CAtlList<CLine*>
{
    int GetFullWidth();
    int GetFullLineWidth(POSITION pos);
    int GetWrapWidth(POSITION pos, int maxwidth);
    CLine* GetNextLine(POSITION& pos, int maxwidth);

public:
    int m_scrAlignment;
    int m_wrapStyle;
#ifdef _VSMOD
    std::shared_ptr<vsfm::Stagger> m_stagger;
    void StaggerAt(int time);
#endif
    bool m_fAnimated;
#ifdef _VSMOD
    bool m_pathLayout = false; // a single positioned drawing, with a fixed source path
    bool m_fShaken; // a word shaken by \jitter and turned: made anew for every frame, though it keeps its place among the lines
    // Plain colours can change without changing any of the cached outlines.
    struct Repaint
    {
        struct Step
        {
            int start, end;
            double accel;
            CStringW tags;
            int channel; // -1: parse as usual, 0..3: colour, 4..7: alpha
            DWORD target;
            bool curve; // evaluate the inline curve for this step at the current time
        };
        COLORREF colors[4];
        BYTE alpha[4];
        std::unique_ptr<MOD_GRADIENT> paint; // script units, before the first transform
        std::vector<Step> steps;
        ClipEdges clip;
        bool updateClip = false, invert = false;
        bool clipOnly = false; // retain the final static colours, even ones after the last transform
        bool pulse = false; // one alpha transform over fixed coverage
        bool primaryPulse = false; // \1a leaves layer, border and other channels untouched
        std::shared_ptr<const vsfm::made::Tag> pulseCurve; // validated, parameter-free inline program
    };
    std::unique_ptr<Repaint> m_repaint;
    // A positioned, single text run with a fixed font. No path, style,
    // glyph, or bitmap is kept in this record.
    struct TextLayout
    {
        struct Step
        {
            int start, end;
            double accel;
            std::shared_ptr<const vsfm::made::Tag> curve;
            enum { ScaleX = 1, ScaleY = 2, Rotation = 4, Alpha = 8 };
            unsigned fields = 0;
            double x, y, z;
            BYTE alpha;
        } steps[2];
        int count = 0;
        CText::Measure size;
        CRect margins;
        double x, y, z;
        BYTE alpha;
    };
    std::unique_ptr<TextLayout> m_textLayout;
    // The interval where no transform changes layout or paint.
    // A block outside the plain drawing set needs a separate check.
    int stableFrom = 0, stableUntil = INT_MAX;
    bool checkLayout = false;
    signed char centreSide = 0; // 0: no rounding check, +/-1: side of the last centred move
    void NoteTransform(int time, int start, int end)
    {
        if(stableUntil < 0) return;
        if(start < 0 || end <= start) stableUntil = -1;
        else if(time < start) stableUntil = min(stableUntil,start-1);
        else if(time >= end) stableFrom = max(stableFrom,end);
        else stableUntil = -1;
    }
    bool m_solidMove = false; // layout follows a translation, only plain paint channels change
    CPoint m_bodyOffset;
#endif
    int m_relativeTo;

    Effect* m_effects[EF_NUMBEROFEFFECTS];

    CAtlList<CWord*> m_words;

    CClipper* m_pClipper;

    CRect m_rect;
    ClipEdges m_clip;
    int m_topborder, m_bottomborder;
    bool m_clipInverse;
#ifdef _VSMOD
    bool m_rectClip = false;
    double m_clipBlur = 0;
    std::unique_ptr<ClipFeather> m_feather;
#endif

    double m_scalex, m_scaley;
    double m_layoutx, m_layouty; // the size of a pixel of LayoutRes on the picture; 0 where the script does not name it

    int m_frame; // the Render call it was made in

#ifdef _VSMOD
    // \3d: seen through a camera; \camera: a camera, which draws nothing. m_camHash names the camera (0: unnamed)
    bool m_f3d, m_fCamera;
    int m_camHash;
    Cam3DParams m_cam;
    // Flat line, in script units. A shutter follows the line; a directional blur
    // has a fixed angle and length. Only the last of the two applies.
    struct LineBlur
    {
        enum Mode { Off, Shutter, Direction } mode = Off;
        float angle = 0, length = 0, phase = 0;
        bool phased = false, track = false;
        double cachedFps = 0;
        int from = 1, until = 0; // inclusive range with a constant motion field
        int frame = -1;
        double rate[3] = {}; // frz, fscx, fscy per ms
    } blur;
    MOD_JITTER m_camJitter; // the line's \jitter, which shakes the camera where the line is one
    int m_size3d;           // \3dsbas on the line: 0, 1, or -1 where it has none
    bool m_fSized;          // the card's lengths have been brought to its distance for this frame
    // \light: a light of the scene of the camera m_camHash names, which draws nothing; \mat \lit: how its \3d
    // by a curve behind a card's move: how much deeper it has the card at the frame's time, as \z counts, and how much
    // of that the card's words have been given
    double m_deeper, m_deepened;
    // cards take light
    bool m_fLight;
    Light3DParams m_light;
    Mat3D m_mat;
    // \occl(x,y,z[,radius[,strength]]): drawn as far as the \cast cards nearer the camera than z leave (x, y) seen
    bool m_fOccl;
    float m_occl[5];
    std::shared_ptr<const MOD_MADE> m_layers; // the script's own tags that draw a layer under or over the line; NULL: none
    std::shared_ptr<const vsfm::made::Facts> m_facts; // what they ask of the line in this frame; NULL: nothing
    BYTE m_layerAlpha = 0; // first span's \alpha, distinct from \1a
    bool m_fMade;        // tags of the script's own on some of its words
    bool m_fMadeShape;   // ... that give words another outline
    bool m_fMadeVideo;   // ... that read the video
#endif

public:
    CSubtitle();
    virtual ~CSubtitle();
    virtual void Empty();

    void CreateClippers(CSize size);

    void MakeLines(CSize size, CRect marginRect);
    void PlaceBox(CSize size, CRect marginRect, CSize spaceNeeded);
    int LeftOf(const CLine* l, CPoint org) const;
};

#ifdef _VSMOD
// whether a line's text has the tag, in short or in full (\~vmoe~tag)
bool HasVmoeTag(const CStringW& s, vsfm::tags::TagId tag);
#endif

class CScreenLayoutAllocator
{
    typedef struct
    {
        CRect r;
        int segment, entry, layer;
    } SubRect;

    CAtlList<SubRect> m_subrects;
    std::unordered_map<int, POSITION> m_byEntry; // the first of m_subrects of each entry

public:
    virtual void Empty();

    void AdvanceToSegment(int segment, const CAtlArray<int>& sa);
    CRect AllocRect(CSubtitle* s, int segment, int entry, int layer, int collisions, int height);
};

enum class TextRenderer { VSFilterMod, Libass, LibassVmod };

#ifdef VMOD_PORTABLE
class CRenderedTextSubtitle : public CSimpleTextSubtitle
#else
class CLibassRenderer;

[uuid("537DCACA-2812-4a4f-B2C6-1A34C17ADEB0")]
class CRenderedTextSubtitle : public CSimpleTextSubtitle, public ISubPicProviderImpl, public ISubStream
#endif
{
    CAtlMap<int, CSubtitle*> m_subtitleCache;
#ifdef _VSMOD
    struct DynamicDrawings;
    std::shared_ptr<DynamicDrawings> m_dynamic;
    struct ParticleBatch;
    std::shared_ptr<ParticleBatch> m_particles;
    bool TryParticles(const STSSegment& active, int segment, int time, double fps, SubPicDesc& spd, CRect& bbox);
#endif

    CScreenLayoutAllocator m_sla;

    CSize m_size;
    CRect m_vidrect;
    CSize m_videoSize; // SetVideoSize

    // temp variables, used when parsing the script
    int m_time, m_delay;
    int m_absTime; // time of the frame being rendered, ms
    int m_frames; // Render calls so far
#ifdef _VSMOD
    std::vector<std::unique_ptr<MatteDepth> > m_groupDepths; // beside those that a line reads by how far away they are
    std::vector<std::vector<DWORD> > m_groupBufs; // \group: one frame-sized buffer per group, left transparent between uses
#endif
#ifdef _VSMOD
    // The preceding, parameter-free alpha transform. A weak owner keeps
    // neither a subtitle nor a program alive across seeks or track edits.
    struct LastPulse
    {
        std::weak_ptr<const vsfm::made::Tag> curve;
        int start, end, time, absolute, delay;
        DWORD target;
        BYTE source, result;
    } m_lastPulse{};
#endif
    int m_animStart, m_animEnd;
    double m_animAccel;
    std::shared_ptr<const vsfm::made::Tag> m_animCurve;  // the curve the \t being read goes by; none: by m_animAccel
    float m_animCurveValue[vsfm::made::kMostParams * 4]; // ... its values
    double m_animEased;                                  // ... and how far it has brought the \t's values at m_time
    int m_ktype, m_kstart, m_kend;
    REFERENCE_TIME m_kticks; // where the last syllable ends, in 100 ns: m_kend with its fraction
    void EndSyllable(double ticks);
    void AddSyllable(int type, const CStringW& length);
    bool m_syllableOpened; // a \k has been read, and no word since
    void AddWord(CSubtitle* sub, CWord* w);
    int m_nPolygon;
    int m_polygonBaselineOffset;
    STSStyle *m_pStyleOverride; // the app can decide to use this style instead of a built-in one
    bool m_doOverrideStyle;

    void ParseEffect(CSubtitle* sub, CString str);
    void ParseString(CSubtitle* sub, CStringW str, STSStyle& style);
    void ParsePolygon(CSubtitle* sub, CStringW str, STSStyle& style);
#ifdef _VSMOD
    int ReadMovingDrawing(CSubtitle* sub, const CStringW& str, STSStyle& st);
#endif
    void ApplyPAR(STSStyle& style) const;
    void DrawingScaleFor(int relativeTo, double& sx, double& sy) const;
    // the size on the picture of what \blur counts in: a pixel of the video
    void BlurScale(double& x, double& y) const;
    bool ParseSSATag(CSubtitle* sub, CStringW str, STSStyle& style, STSStyle& org, bool fAnimate = false, int nested = 0);
    void ParseMadeTag(CSubtitle* sub, const CStringA& name, const std::vector<CStringW>& params, STSStyle& style, bool fAnimate);
#ifdef _VSMOD
    bool LoadModImage(const CString& name, MOD_PNGIMAGE& out);
    vsfm::made::Scene SceneOf(const CSubtitle* s, const SubPicDesc& spd) const;
    // the script's own tags on the outline: the words' outlines made again where the tags' field passes a half; the
    // line placed by p2, org, org2 as Render places it
    void ShapeMade(CSubtitle* s, SubPicDesc& spd, CPoint p2, CPoint org, CPoint org2);
    // the script's own layers, under the line or over it, with the glyphs as they are in this frame, inside the rectangles and the clip mask
    CRect DrawLayers(CSubtitle* s, bool over, SubPicDesc& spd, const SubPicDesc& frame, CPoint p2, CPoint org, CPoint org2,
                     int alpha, const CRect* clips, int nclips, BYTE* pAlphaMask, const MOD_MOVEVC& mod_vc);
#endif
    // what a <font> changes, as it was before it: </font> gives it back
    struct HtmlFont
    {
        CString name;
        double size;
        COLORREF colors[4];
        bool outline, shadow; // whether the tag set these two
        double outlineX, outlineY, shadowX, shadowY;
    };
    bool ParseHtmlTag(CSubtitle* sub, CStringW str, STSStyle& style, STSStyle& org, std::vector<HtmlFont>& fonts);

    double CalcAnimation(double dst, double src, bool fAnimate);
    // a colour's channel or an alpha on its way: where a curve takes a \t beyond its ends, kept from 0 to top
    double CalcChannel(double dst, double src, bool fAnimate, double top = 255);
    bool Waits(bool fAnimate, bool atOnce) const;
#ifdef _VSMOD
    void SetColourLight(STSStyle& style, const STSStyle& org, int i, const CStringW& p, bool fAnimate);
#endif
    // the curve among a \t's tags (the last of them), and how far it has brought the values
    void ReadCurve(const CStringW& tags);
    void EvaluateCurve();
    bool Bent(const Effect* e, int t1, int t2, int part, double& out);
    // where a tag that goes from one place to another has the line, its \org or its clip at the frame's time
    CPoint PlaceOf(CSubtitle* s, int effect);
#ifdef _VSMOD
    double AnimationRate(double src, double dst, double previous);
    void ReplayTextLayout(CSubtitle* sub);
    void PrepareLineBlur(CSubtitle* s, double fps, REFERENCE_TIME rt);
#endif

    CSubtitle* GetSubtitle(int entry);

    friend struct FrameDraw; // the steps in which RenderFrame draws a frame (RTS.cpp)

protected:
    virtual void OnChanged();
    virtual void OnOpened();

#ifndef VMOD_PORTABLE
    CLibassRenderer* m_libass = nullptr;
public:
    // Chosen before Open. Libass alone produces ASS_Image. LibassVmod
    // supplies libass outlines to the shared effect renderer.
    void SetRenderer(TextRenderer renderer);
    static TextRenderer s_renderer;

    // whether the GPU may draw what it does faster than the processor (docs/graphics-card.md): called before
    // the first frame. New scripts begin with s_useGpu, the DirectShow filter's setting. The picture is the same
    // anew: another GPU was chosen, start with that one
    void UseGpu(bool use, bool anew = false); // (not while a frame is being drawn: under the lock of the script)
    static bool s_useGpu;
    bool m_gpu;
#else
public:
    void SetGpu(const std::shared_ptr<vmod::Gpu>& gpu);
    void FontsChanged();
    bool MissingFont() const;
    // Only an SDK-owned, fully loaded track can promise immutable events.
    // Streaming edits revoke this before altering text or segment indices.
    bool m_fixedEvents = false;
#endif

    // the HDR pass (TextSubMod's hdr, as a multiple of SDR white): above 1, Render draws only the light beyond SDR
    // white of the lines that have some, (g-1)/(this-1) of it, and every other line as an occluder; below 0, every
    // line as an occluder. The picture is the video's light beyond white: glass and the tags of the script's own that
    // show the video keep what they show of it
    float m_hdrPass;
    // set: a picture whose alpha begins at 255 comes back with how much of it still shows in each pixel there, for a
    // drawing that is laid over another picture later (the filter beside madVR)
    bool m_share;
    // set: the drawing will be laid over another frame than the one it is drawn on. The tags of the script's own that
    // read the video are then drawn by how much of a video they leave and what they add to it (Scene::late)
    bool m_late;
    // of the last render: something in it goes by the picture's own colours (PictureRead in OverlayMix.h)
    bool m_read;
    // set: the picture is an empty one that stands for another. A render that would have to read it stops there, and
    // what it has drawn by then is of no use
    bool m_blank;

    // what a render puts together for its frame and its helpers read (RTS.cpp), and the lock that lets one render
    // of this script run at a time (renders of other scripts run alongside)
    RenderScene* m_scene;
    SRWLOCK m_renderLock;

#ifdef VMOD_PORTABLE
    CRenderedTextSubtitle();
#else
    CRenderedTextSubtitle(CCritSec* pLock, STSStyle *styleOverride = NULL, bool doOverride = false);
#endif
    virtual ~CRenderedTextSubtitle();

    virtual void Copy(CSimpleTextSubtitle& sts);
    virtual void Empty();
    // the script of another one that a file was opened into, to be rendered beside it: as if the file were opened again,
    // but the lines' text is there once for both (a string of it is only read from then on). Under `from`'s lock
    void CopyOpened(CRenderedTextSubtitle& from);

    // call to signal this RTS to ignore any of the styles and apply the given override style
    void SetOverride(bool doOverride = true, STSStyle *styleOverride = NULL)
    {
        m_doOverrideStyle = doOverride;
        if(styleOverride != NULL) m_pStyleOverride = styleOverride;
    }

public:
    bool Init(CSize size, CRect vidrect); // will call Deinit()
    // How large the video itself is, where the picture it is drawn on shows it in another size (beside madVR). Zeros:
    // the picture is the video. Called under the lock of the provider
    void SetVideoSize(CSize video);
    CSize GetVideoSize() const { return m_videoSize; }
    void Deinit();

#ifdef VMOD_PORTABLE
    HRESULT Render(SubPicDesc& spd, REFERENCE_TIME rt, double fps, RECT& bbox);
#else
    DECLARE_IUNKNOWN
    STDMETHODIMP NonDelegatingQueryInterface(REFIID riid, void** ppv);

    // ISubPicProvider
    STDMETHODIMP_(POSITION) GetStartPosition(REFERENCE_TIME rt, double fps);
    STDMETHODIMP_(POSITION) GetNext(POSITION pos);
    STDMETHODIMP_(REFERENCE_TIME) GetStart(POSITION pos, double fps);
    STDMETHODIMP_(REFERENCE_TIME) GetStop(POSITION pos, double fps);
    STDMETHODIMP_(bool) IsAnimated(POSITION pos);
    STDMETHODIMP Render(SubPicDesc& spd, REFERENCE_TIME rt, double fps, RECT& bbox);

    // IPersist
    STDMETHODIMP GetClassID(CLSID* pClassID);

    // ISubStream
    STDMETHODIMP_(int) GetStreamCount();
    STDMETHODIMP GetStreamInfo(int i, WCHAR** ppName, LCID* pLCID);
    STDMETHODIMP_(int) GetStream();
    STDMETHODIMP SetStream(int iStream);
    STDMETHODIMP Reload();
#endif
    HRESULT RenderFrame(SubPicDesc& spd, REFERENCE_TIME rt, double fps, RECT& bbox);
};
