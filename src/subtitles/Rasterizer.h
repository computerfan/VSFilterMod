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
#include "NativeBackend.h"
#include "RimRows.h"
#if defined(__wasm_simd128__) && defined(VMOD_WEB_HELPERS)
// Share fully resolved coverage only within the current worker batch.
// The Web mask cache already owns phase reuse between frames.
#ifndef VSFM_DISABLE_PHASE_TRANSFER
#define VSFM_DISABLE_PHASE_TRANSFER
#endif
#define VSFM_WEB_FRAME_COVERAGE
#endif
#if ((defined(_WIN32) && defined(_M_X64)) || defined(VSFM_WEB_FRAME_COVERAGE)) && defined(_VSMOD) && !defined(VSFM_DISABLE_FRAME_COVERAGE)
#define VSFM_FRAME_COVERAGE
namespace vsfm { struct SharedBody; namespace frame_coverage { struct Table; } }
#endif

#include <algorithm>
#include <memory>
#include <vector>
#ifdef __EMSCRIPTEN__
#include "WebMasks.h"
#include "WebTextMask.h"
#if defined(VSFM_WEB_SHORT_ROWS) && !defined(VSFM_DISABLE_BODY_PHASES)
#define VSFM_WEB_BODY_PHASES
#include "BodyPhases.h"
#endif
#endif
#ifndef VMOD_PORTABLE
#include "..\SubPic\ISubPic.h"
#endif

#ifdef _VSMOD // patch m004. gradient colors
#include "STS.h"

// SDR white in an HDR picture, cd/m2 (ITU-R BT.2408): the light a colour has when the script names none, and what the
// light a script names is measured against (\hdr, &H..&@n, the hdr of TextSubMod)
const int kSdrWhite = 203;
#endif

// coverage: how much of a pixel a line covers, or a clip lets through, in a byte. This is all of it
const int kCovered = 255;

// a colour over a pixel of the frame: a of 255 parts of the colour and the rest of the pixel, in each channel, rounded once.
// The frame's fourth channel holds what is left of the video, so the colour's is 0 there. (from Masaiki's VSFilterMod, 02c3f942)
inline DWORD ColourOver(DWORD pixel, DWORD colour, DWORD a)
{
    const DWORD rest = 255 - a;
    DWORD even = (pixel & 0x00ff00ff) * rest + (colour & 0x00ff00ff) * a + 0x00800080;
    DWORD odd = ((pixel >> 8) & 0x00ff00ff) * rest + ((colour >> 8) & 0x000000ff) * a + 0x00800080;
    even = (even + ((even >> 8) & 0x00ff00ff)) >> 8 & 0x00ff00ff;
    odd = (odd + ((odd >> 8) & 0x00ff00ff)) & 0xff00ff00;
    return even | odd;
}

#ifdef _VSMOD // patch m006. moveable vector clip
// A feathered rectangle is separable. A vector clip alone needs neither table.
struct ClipFeather
{
    std::vector<float> x, y;
    bool inverse = false;
};

// A multi-pass line needs the untouched picture under all its passes.
struct ClipTiles
{
    virtual void Save(const CRect& area) = 0;
};

class MOD_MOVEVC
{
public:
    // movevc
    bool enable;
    CSize size;
    CPoint pos;

    //CSize canvas;	// canvas size
    CSize spd;		// output canvas size
    CPoint curpos;  // output origin point
    int hfull;		// full height
    byte* alphamask;
    bool isInverse;
    const ClipFeather* feather;
    ClipTiles* tiles;

    MOD_MOVEVC();

    byte GetAlphaValue(int wx, int wy); // wx: columns from curpos on; wy: rows from the lower end, 1 for the last
    void clear();
};
#endif

#define PT_MOVETONC 0xfe
#define PT_BSPLINETO 0xfc
#define PT_BSPLINEPATCHTO 0xfa

#include "Embolden.h"

class RasterizerNfo
{
public:
    int w;
    int h;
    int spdw;
    int overlayp;
    int pitch;
    DWORD color;

    int xo;
    int yo;

    const DWORD* sw;
    byte* s;
    byte* src;
    DWORD* dst;

#ifdef _VSMOD
    int typ;
    MOD_GRADIENT mod_grad;
    MOD_MOVEVC mod_vc;
    MOD_BLEND mod_blendMode;
    DWORD* fbits;   // the whole frame, for effects that read around the line (\blend(glass))
    float hdrK;     // the HDR pass: the factor on the line's own light, gamma-encoded (-1: an ordinary render)
    bool share;     // the picture's alpha tells how much of it still shows (SetBlendShare)
    bool film;      // the colours are made from the picture's own: it still shows in them as in what a blend mode made
    int fw, fh;     // frame size
    int fx, fy;     // frame position of dst
    const unsigned short* fine[2]; // the finer planes beside src, overlayp values to a row, or NULL
    bool dither;    // \dither
    int ditherX, ditherY; // where in the pattern dst is
#ifdef VMOD_CSRI
    vmod::FrameBackup* backup = nullptr; // prepared before the parallel draw
#endif
    // the coverage of a pixel in one of the planes, 0 to vsfm::kFineCovered; and whether it has any
    int cover(int plane, int x, int r) const
    {
        const ptrdiff_t at = (ptrdiff_t)overlayp * r + x;
        return fine[plane] ? fine[plane][at] : src[2 * at + plane] * 256;
    }
    bool covers(int x, int r) const { return cover(0, x, r) || cover(1, x, r); }
#else
    byte* am;
#endif

    RasterizerNfo();

    // Ordinary mixers own disjoint, clipped rows. Keep each video row
    // hot between preserving its original pixels and blending into it.
    void SaveVideoRow(int r) const
    {
#ifdef VMOD_CSRI
        if(backup) backup->SaveRow(fy+r,fx,fx+w);
#endif
    }

    // how many of the w columns have the first colour, sw[0]: the letters sung. The others have sw[2]
    int Sung() const
    {
        if(sw[1] == 0xffffffff) return w;
        const int n = (int)sw[3] + 1 - xo;
        return n < 0 ? 0 : n < w ? n : w;
    }
};

#ifdef _VSMOD
// \light: one of the frame's lights, in video pixels (made by CRenderedTextSubtitle::Render from its \light lines).
// 4-byte members only: some headers leave #pragma pack(4) behind, so 8-byte ones would lay out differently per file.
struct Light3D
{
    int space;              // the name of the camera whose \3d cards it lights (0: the unnamed one)
    int type;               // 0 point, 1 spot, 2 parallel, 3 ambient
    int fall;               // falloff: 0 none, 1 smooth, 2 inverse square clamped
    float pos[3];           // where it is
    float dir[3];           // spot and parallel: the way it shines, towards its target (unit length)
    float rgb[3];           // its colour times its intensity (1 = 100%)
    float radius, distance; // falloff: full light up to radius; smooth: none beyond radius + distance
    float rayRadius, rayDistance; // the same for the rays it sends from the cards it lights (\rays)
    float cosIn, cosOut;    // spot: full light inside the cone's feathered part, none outside the cone
    float shadowDark;       // \lshadow: how much a casting card hides it (0: it casts no shadows)
    float shadowDiff;       // \lshadow: its size in video pixels, for soft shadows
};
std::vector<Light3D>& SceneLights(); // the lights of the frame being drawn (by the render on this thread)

// \mat and \lit: how a \3d card takes light, as After Effects' material options (fractions, not percent)
struct Mat3D
{
    float ambient, diffuse, specular, shininess, metal, transmission;
    int accepts; // \lit: 0 drawn as it is, whatever lights there are
    int cast;    // \cast: 0 casts no shadows, 1 casts them, 2 casts them and is not drawn
    int catches; // \accept: 0 takes no shadows

    void clear()
    {
        ambient = 1;
        diffuse = specular = 0.5f;
        shininess = 0.05f;
        metal = 1;
        transmission = 0;
        accepts = 1;
        cast = 0;
        catches = 1;
    }
};

// a lit \3d word: its camera and its card's plane (video pixels), to find the point of the card under a pixel
struct Lit3D
{
    int on, space, lens;
    int geo;                      // the fields below are set: the card is in the scene and seen
    int castOnly;                 // \cast2: not drawn
    float c[3], r[3], d[3], f[3]; // the camera: where it is; its right, down and forward
    float cx, cy, zoom, ortho;
    float k1, k2, r0;             // the lens's distortion
    float p0[3], n[3];            // a point of the card, and its normal
    float ux[3], uy[3], flat[2];  // the card's right and down, and where that point is before the card is turned
    float sc[3], sr;              // a sphere around what the card draws
    Mat3D mat;
};

// \cast: a card that casts shadows in the frame being drawn, and its painted coverage
class Rasterizer;
struct LensSteps;
namespace vsfm { namespace gpu { class CanvasHost; } }
#pragma pack(push, 8)
struct Caster3D
{
    const Rasterizer* w;
    int ax, ay;     // where its body is drawn, 1/8 pixels
    int space;      // the camera name of its scene
    int border;     // its coverage with the border (else the body's)
    float opacity;
    float p0[3], n[3];
    float sc[3], sr;
};
#pragma pack(pop)
std::vector<Caster3D>& SceneCasters();
#endif

class Rasterizer
{
    bool fFirstSet;
    CPoint firstp, lastp;

protected:
#if defined(_VSMOD) && (defined(_M_X64) || defined(__wasm_simd128__)) && !defined(VSFM_DISABLE_RIM_REPLAY)
#define VSFM_RIM_REPLAY
    struct RimKey
    {
        enum { MaxPoints=128 };
        BYTE data[8*sizeof(int)+MaxPoints*(1+sizeof(POINT))];
        size_t n=0;
        uint32_t hint=0;
        int rx, ry;
        bool admit=false, eager=false;
    };
    void KeyForRim(RimKey& key, CPoint p, const RECT& clip, int rx, int ry) const;
    bool ReplayRim(RimKey& key);
    void RememberRim(const RimKey& key) const;
    // The pen belongs to the original spans, not to lent or discarded
    // pixels. A new phase needs it even after DiscardCoverage().
    uint16_t mReplayX=0, mReplayY=0;
#endif
    BYTE* mpPathTypes;
    POINT* mpPathPoints;
    size_t mPathPoints;
#ifdef _VSMOD
#ifdef VMOD_WEB_HELPERS
    void* RetireTextBody();
#endif
    void DiscardCoverage()
    {
        _TrashOverlay();
        mOverlayWidth = mOverlayHeight = 0;
    }
#endif
    vsfm::FillWay mFill; // which way round the outline goes where it is to be filled

private:
    int mWidth, mHeight;
    int mEdgeTurned; // 1 while the edges of a figure are taken that counts the other way round

    typedef std::pair<unsigned __int64, unsigned __int64> tSpan;
    typedef std::vector<tSpan> tSpanBuffer;

#ifdef VSFM_WEB_SHORT_ROWS
    std::vector<uint32_t> mTextRows;
    void ExpandTextRows();
#endif
    tSpanBuffer mOutline;
    std::shared_ptr<const tSpanBuffer> mSavedOutline;
    const tSpanBuffer& Outline() const { return mSavedOutline ? *mSavedOutline : mOutline; }
    void ClearOutline()
    {
#ifdef VSFM_WEB_SHORT_ROWS
        mTextRows.clear();
#endif
#if defined(VSFM_FRAME_COVERAGE) && !defined(VSFM_DISABLE_PHASE_TRANSFER)
        mSharedPhase = -1;
#endif
        mSavedOutline.reset();
        mOutline.clear();
    }
    tSpanBuffer mWideOutline;
#ifdef _VSMOD
    // \mbord: the intermediate outlines, innermost first. Their bitmaps follow the body's and
    // the outermost border's in mpOverlayBuffer, in interleaved pairs of the same dimensions.
    std::vector<tSpanBuffer> mInnerOutlines;
    double mInnerSoft[MOD_BORDERS::Max] = {};
#endif
    int mWideBorder;

    struct Edge
    {
        int next;
        int posandflag;
    } *mpEdgeBuffer;
    size_t mEdgeHeapSize;
    size_t mEdgeNext;

    size_t* mpScanBuffer;

    typedef unsigned char byte;

protected:
    int mPathOffsetX, mPathOffsetY;
#ifdef _VSMOD
    // from its anchor on the picture, pixels, to its glyphs before they are scaled and turned; mFaceSize: their box there
    bool mFaceOn;
    double mFace[9], mFaceSize[2];
    // the same from the bitmap's columns and rows (from the top); false: not known
    bool BitmapFace(Face& f, int left, int top, int width, int height) const; // of the part of it from (left, top) on
    double mPathBox[4]; // around the outline's points as the font has them: left, top, right, bottom; pixels from where the word is
    bool mPathChanged;  // the outline is one that a tag on shape made
#endif
    int mOffsetX, mOffsetY;
    int mOverlayWidth, mOverlayHeight;
    // A plain word drawn through a short rectangular clip can have a
    // partially resolved bitmap. A zero end denotes the complete bitmap.
    int mResolvedTop = 0, mResolvedEnd = 0;
    // Optional row limits for subtracting the fill from a large outline.
    // Owned for exactly as long as the borrowed coverage.
    std::shared_ptr<vsfm::RimMask> mRim;
#ifdef VSFM_FRAME_COVERAGE
    std::shared_ptr<vsfm::SharedBody> mSharedBody;
#ifndef VSFM_DISABLE_PHASE_TRANSFER
    // Only while the same immutable scan and the same complete bitmap
    // are still present. This is the actual raster phase, not placement.
    signed char mSharedPhase = -1;
#endif
#endif
#if defined(VMOD_NATIVE_REGION) || defined(_M_X64)
    vsfm::SolidBox mSolid;
#endif
    vsfm::RimRow* RimRows() const { return mRim ? mRim->rows.get() : nullptr; }
    void CompleteRim() const
    {
        if(mRim && mRim->partial) mRim->complete(mpOverlayBuffer, mOverlayWidth);
    }
    bool CoversRows(int ysub, const RECT* clip) const
    {
        if(!mResolvedEnd) return true;
        if(!clip) return false;
        const int y = (ysub + mOffsetY + 4) >> 3;
        const int top = (std::max)(0, int(clip->top) - y);
        const int end = (std::min)(mOverlayHeight, int(clip->bottom) - y);
        return top >= end || (top >= mResolvedTop && end <= mResolvedEnd);
    }
    long long mOverlayKept; // the bitmap's bytes, counted among all there are (Limits.h)
    bool mTooMuch; // the outline has more edges than there may be
    int mInkHeight; // the bitmap's height before it is made whole pixels with a margin, eighths of a pixel
    byte *mpOverlayBuffer;
#ifdef __EMSCRIPTEN__
    // Layout copies words before painting. A copy always starts with its
    // own mask identity, even if an old buffer address is used again.
    struct MaskState
    {
        mutable uint64_t id = 0;
        uint64_t shape = 0;
        // A direct first paint has no stored span list. Retain its
        // pen so a later placement (or a copy) can materialize one.
        int rx=0, ry=0;
        bool pending=false;
#ifdef VSFM_WEB_BODY_PHASES
        bool tried=false;
        std::unique_ptr<vsfm::BodyPhases> edges;
#endif
        std::unique_ptr<vsfm::WebMasks> phases;
        MaskState() = default;
        MaskState(const MaskState& s) : rx(s.rx), ry(s.ry) {}
        MaskState& operator=(const MaskState& s)
        {
            if(this!=&s) { Reset(); rx=s.rx; ry=s.ry; }
            return *this;
        }
        void Reset()
        {
            rx=ry=0; pending=false; id=shape=0; phases.reset();
#ifdef VSFM_WEB_BODY_PHASES
            edges.reset();
            tried=false;
#endif
        }
    } mWebMask;
#endif
    // \dither: a plane of the overlay in 256ths of its levels, a value a pixel (the body's, the border's), where a blur
    // has made it soft; NULL: the overlay itself is exact
    unsigned short* mpFine[2];
#ifdef _VSMOD
    // \dof and \shutter: the coverage without them, where more than one colour may be on the card (mKeepSharp): what is on
    // it is made for this and then goes through the lens as the card does. 1: the colours stand still on the frame while the
    // card moves, and only the lens blurs them; the coverage has its moves then. 2: they go along with the card. mpSharp: as mpOverlayBuffer, mSharpW x mSharpH
    // pixels that lie on the overlay from column mSharpX and row mSharpY on; mpSharpFine: as mpFine; NULL: there is none
    int mKeepSharp;
    byte* mpSharp;
    unsigned short* mpSharpFine[2];
    int mSharpX, mSharpY, mSharpW, mSharpH, mSharpInk;
    // lens blur, set by a \3d word's camera (\dof): radius in pixels (0: none), iris blades (0: round) turned by an
    // angle in degrees, how much it fades towards its rim (0 to 1), and a gain on the blurred coverage
    float mLensR, mLensAngle, mLensSoft, mLensGain;
    int mLensBlades;
    void LensBlur(byte* pixels, unsigned short* const precision[2]);
    void SubdividePath(int step);
    // \shutter, set by a \3d word (CWord::Transform3D): its move on the frame towards the frame before [0] and after [1],
    // a + b x + c y for x then for y (pixels; x, y relative to its anchor), and when the shutter opens and closes, in
    // frames
    // Flat motion is already in screen space, except for a turn whose
    // origin is resolved once the first paint supplies the word position.
    enum MotionKind { Still, CameraMotion, FlatMotion, AboutOrigin };
    MotionKind mMotionOn;
    float mMo[2][6];
    float mSh0, mSh1;
    double MotionReach(int reach[4]) const;
    bool FlatExposure(byte* pixels, unsigned short* const precision[2], bool wide) const;
    void MotionBlur(byte* pixels, unsigned short* const precision[2]);
    struct MotionSteps;
    void SpreadStamp(const MotionSteps& s, const RECT& ink, int plane);
    int MotionSamples() const;
    bool MotionPlan(int w, int h, int x0, int y0, MotionSteps& s, bool bands = true) const;
    template<class T, class Put>
    void SpreadPlane(const MotionSteps& s, const T* src, const std::vector<int>& first, const std::vector<int>& last, int w, int h,
                     int left, int top, const Put& put) const;
    void SpreadOverlay(byte* pixels, unsigned short* const precision[2], const MotionSteps& s, bool wide);
    void MotionStamp(bool wide, const RECT& ink);
    // Measured before shutter padding. Store with the sharp stamp so the
    // per-event shutter uses the very same corners as the ordinary path.
public:
    struct MotionBox
    {
        int x, y, width, height, border;
        bool wide;
    };
protected:
    MotionBox CaptureMotionBox() const
    {
        bool wide=!mWideOutline.empty();
#ifdef VSFM_RIM_REPLAY
        wide=wide || mReplayY!=0;
#endif
        return {mPathOffsetX,mPathOffsetY,mWidth,mHeight,mWideBorder,wide};
    }
    void RestoreMotionBox(const MotionBox& box)
    {
        mPathOffsetX = box.x; mPathOffsetY = box.y;
        mWidth = box.width; mHeight = box.height; mWideBorder = box.border;
    }
    bool BlurAfterMotion(bool wide, double blurX, double blurY);
#endif

public:
    // The bitmaps that Rasterize has made, and where they lie. A word lends them to a drawing list (DrawList.h) that still
    // needs them; when it is painted again in the meantime, it leaves them to the list and makes new ones
    struct Bitmaps
    {
        BYTE* overlay;
        unsigned short* fine[2];
        BYTE* sharp;
        unsigned short* sharpFine[2];
        long long kept;
        int x, y, w, h, ink;
        int sharpX, sharpY, sharpW, sharpH, sharpInk;
        // A deferred draw must keep the same coverage and ownership
        // even if the originating word has already been rasterized again.
        std::shared_ptr<vsfm::RimMask> rim;
        int resolvedTop, resolvedEnd;
#ifdef VSFM_FRAME_COVERAGE
        std::shared_ptr<vsfm::SharedBody> shared;
#endif
        bool left; // the word has left them: they go with this
        ~Bitmaps();
    };
    std::shared_ptr<Bitmaps> Lend();
    // while it is there, the word has the bitmaps that it lent
    class Borrow
    {
        Rasterizer& word;
        Bitmaps& stamp;
        const bool swapped;
        Borrow(const Borrow&);
        Borrow& operator=(const Borrow&);
    public:
        Borrow(Rasterizer& w, Bitmaps& s) : word(w), stamp(s), swapped(s.left) { if(swapped) word.Swap(stamp); }
        ~Borrow() { if(swapped) word.Swap(stamp); }
    };

private:
    std::shared_ptr<Bitmaps> mLent;
    void Swap(Bitmaps& s);
    friend class DrawList;
    friend struct PieceDraw; // the steps in which Draw draws a piece (Rasterizer.cpp)
    int Rings(const MOD_GRADIENT& grad, int typ, bool fBorder) const;
    void _TrashPath();
    void _TrashOverlay();
    bool _ReallocEdgeBuffer(int edges);
    void _EvaluateBezier(int ptbase, bool fBSpline);
    void _EvaluateLine(int pt1idx, int pt2idx);
    void _EvaluateLine(int x0, int y0, int x1, int y1);
    static void _OverlapRegion(tSpanBuffer& dst, const tSpanBuffer& src, int dx, int dy);
public:

    Rasterizer();
    virtual ~Rasterizer();

    size_t PriorSpans() const {
#ifdef VSFM_WEB_SHORT_ROWS
        if(!mTextRows.empty()) return mTextRows.size()-mTextRows[0];
#endif
        return Outline().size();
    }

#ifndef VMOD_PORTABLE
    bool BeginPath(HDC hdc);
    bool EndPath(HDC hdc, double grow = 1); // grow: the font is that many times smaller than the letters are to be
    bool PartialBeginPath(HDC hdc, bool bClearPath);
    bool PartialEndPath(HDC hdc, long dx, long dy, double grow = 1);
#endif
#ifdef VSFM_RIM_REPLAY
    bool ScanConvert(RimKey* replay=nullptr);
#else
    bool ScanConvert();
#endif
#if defined(VSFM_FRAME_COVERAGE) && !defined(VSFM_DISABLE_PHASE_TRANSFER)
    bool HasSharedPhase() const { return mSharedPhase >= 0 && mSharedBody && !mResolvedEnd; }
    void RequestPhase(vsfm::frame_coverage::Table& table, CPoint p) const;
    void OfferPhase(vsfm::frame_coverage::Table& table) const;
#endif
    bool CreateWidenedRegion(int borderX, int borderY);

#ifdef _VSMOD
    bool CreateBorderRegions(const MOD_BORDERS& borders, double x, double y, double scale);
#endif
    void DeleteOutlines();
#ifdef __EMSCRIPTEN__
    bool OrdinaryMask() const
    {
        return !mWebMask.pending && !mKeepSharp && mMotionOn==Still && mLensR<.5f &&
               !mResolvedEnd && mInnerOutlines.empty();
    }
    // Only the PaintNoted owner can borrow its own completed words.
    // Helpers have separate TLS and all words live until the join.
    struct WebBlurRun
    {
        inline static thread_local WebBlurRun* active = nullptr;
        WebBlurRun* outer = active;
        const Rasterizer* target = nullptr;
        Rasterizer* source = nullptr;
        int x = 0, y = 0;
        double gx = 0, gy = 0;
#ifdef VMOD_ACCEL
        struct Pending
        {
            unsigned char* pixels;
            int plane, w, h, divisor;
            double sigma;
            std::vector<int> taps, from, to;
            bool* dirty = nullptr;
            // PaintNoted owns the word until Flush. Its phase cache stays
            // in the word, including when the render is interrupted.
            Rasterizer* cacheOwner = nullptr;
            int phase = 0;
            const unsigned char* copyFrom = nullptr;
        };
        bool collect = false, borrow = false;
        std::vector<Pending> pending;
        unsigned words = 0, rows = 0, largest = 0;
        void Flush();
        // Borrow only the last independent run, on the presenter thread.
        // An intervening CPU consumer materializes it through Flush.
        inline static thread_local WebBlurRun* display = nullptr;
        void Hold(WebBlurRun& run);
        static void Replay();
        int Find(const unsigned char* pixels) const;
        void Discard();
#endif
        explicit WebBlurRun(bool paint=true) { if(paint) active = this; }
        ~WebBlurRun()
        {
#ifdef VMOD_ACCEL
            if(display==this) Discard();
#endif
            active = outer;
        }
    };
#endif
    // fine: soft edges are kept finer than the overlay's levels too (\dither)
    // rows, if present, is in screen coordinates and ysub is the full position in eighths.
    bool Rasterize(int xsub, int ysub, double fBlur, double beReach, double fGaussianBlurX, double fGaussianBlurY,
                   bool fine = false, int stampLimit = 0, bool deferBlur = false, const RECT* rows = nullptr,
                   bool deferRim = false, bool flatGroup = false, const RECT* viewport = nullptr);
    // the column of its bitmap that \kf has come to when t (0..1) of the word is sung: it goes over the letters alone, not
    // over the room beside them that the border, the blur, the lens and the moves take. From Masaiki's fork of VSFilterMod,
    // b65ef900
    int SungTo(double t) const;
    // set while a frame is only walked to note what its words are painted with (see CRenderedTextSubtitle::Render):
    // Draw draws nothing then
    static thread_local bool s_noting;
#ifdef _VSMOD
    // where and when the line now drawn is drawn, for the script's own tags; NULL: they are left out
    static thread_local const vsfm::made::Scene* s_madeScene;
    // \dither: which place in the pattern the next piece starts at. Set for each line and counted on with its pieces,
    // so that each has a place of its own, the same in every frame
    static thread_local unsigned s_ditherAt;
#endif
    // the HDR pass of the render on this thread (CRenderedTextSubtitle::m_hdrPass; 0: an ordinary render;
    // below 0: the occluder pass), as a multiple of SDR white
    static thread_local float s_hdrPass;
    // \mask(name): the layers of the frame's groups (CRenderedTextSubtitle::RenderFrame), for a line that takes one
    // of them as its matte
    // depth: beside a layer that a line reads by how far away it is, else NULL; under: the picture it has gone onto as
    // it is, NULL: none yet; before: one for all layers: the layer as it was before a line of its own that
    // reads other places of it than the one it draws (`card`), empty until such a line asks for it
    struct GroupLayer
    {
        DWORD name; DWORD* bits; int w, h; MatteDepth* depth; const void* under; std::vector<DWORD>* before;
        // Only one hidden, opaque, unfiltered writer. Published after a
        // successful draw and held no longer than this frame.
        const Rasterizer* single = nullptr;
        mutable int x = 0, y = 0;
        mutable std::shared_ptr<const vsfm::RimMask> ranges{};
        // When nonzero, only the edge strips reside in bits. The opaque
        // colour is in straight BGRA, so even black has a nonzero marker.
        mutable DWORD pending = 0;
        void Finish() const;
    };
    static thread_local const GroupLayer* s_groupLayers;
    static thread_local int s_groupLayerCount;
    static void FindMatte(MOD_GRADIENT& g, const void* to, const GroupLayer** lazy = nullptr); // that layer as it is now, for a \mask(name) of a line drawn onto `to`
    static const DWORD* LayerOf(DWORD name); // the pixels of the layer of that name, or NULL
    static MatteDepth* DepthOf(const void* bits); // beside the layer that these are the pixels of, or NULL
    static float HdrFactor(float g); // the factor on the light of a colour g times as bright as SDR white in the pass being drawn, gamma-encoded
#ifdef _VSMOD
    // \light: set by a \3d word (see CWord::Transform3D); Draw lights its colours when it is on
    Lit3D mLit;
    double mMatteFrom[2]; // MOD_GRADIENT::matteFrom
    std::shared_ptr<const vsfm::made::Look> mLook; // for the script's own tags that ask for it
    // \cast: the painted coverage (0..1) at a point of the frame, for the body drawn at (ax, ay) in 1/8 pixels
    float CoverageAt(double u, double v, int ax, int ay, bool border) const;
    // the coverage painted (kCovered: full; two bytes a pixel, the second with the border), its size, and where Draw
    // puts its top left pixel for the body drawn at (ax, ay) (1/8 pixels); NULL when nothing is painted
#if defined(VMOD_NATIVE_REGION) || defined(_M_X64)
    bool FullBody(int x, int y, int w, int h) const { return mSolid.covers(x,y,w,h); }
#endif
    // Only the solid group compositor can borrow an incomplete body.
    const vsfm::RimRow* FlatRows() const { return mRim && mRim->bodyOnly ? RimRows() : nullptr; }
#ifdef __EMSCRIPTEN__
    uint64_t& CoverageID() const { return mWebMask.id; }
#endif
    const BYTE* Coverage(int ax, int ay, int& w, int& h, int& x, int& y, bool readFlatRows = false) const;
    // the same without the lens and the moves of its camera, where the word has it so (Softens)
    const BYTE* CardCoverage(int ax, int ay, int& w, int& h, int& x, int& y) const;
    // Whether what is on the word goes through a lens or moves while the shutter is open. Soften does that to n planes of
    // w x h floats, in place: what is on the card, times how much of the pixel it covers. They lie on the word's bitmap
    // from column x0, row y0 on (which may be outside it). False: there is no memory. SoftReach: how far that takes
    // something, pixels, at most
    bool Softens() const { return mpSharp != NULL; }
    float SoftGain() const { return mLensR >= 0.5f ? mLensGain : 1.0f; }
    bool Soften(float* const* planes, int n, int w, int h, int x0, int y0) const;
    void SoftReach(int w, int h, int x0, int y0, int& across, int& down) const;
    // What Soften does, for the GPU. False: the word moves too, which is not told
    bool SoftSteps(int w, int h, int x0, int y0, LensSteps& steps) const;
#ifdef __EMSCRIPTEN__
private:
    void LensOnly(int w, int h, int x0, int y0, LensSteps& steps) const; // without the moves
    // The lens on the browser's GPU. in, out: numbers of 16 bits, two to a word and `pairs` words to a pixel; no more than cap comes out
    bool WebLens(const uint32_t* in, int pairs, int w, int h, int x0, int y0, float gain, float cap, uint32_t* out) const;
    static bool WebLensWorth(float R, float soft, double pixels, int planes);
public:
#endif
    // the box around its outline (no border, shadow or blur) there: left, top, right, bottom, pixels of the frame
    void OutlineBox(int ax, int ay, double box[4]) const;
    bool PathChanged() const { return mPathChanged; }
    // the way from the frame's pixels to its glyphs as they were, for the body drawn at (ax, ay) in 1/8 pixels, counted
    // there from the top left corner of their box, which is size wide and high; false: not known
    bool FrameFace(int ax, int ay, double m[9], double size[2]) const;
    // \occl: how much of the point (u, v) of the frame (pixels) the \cast cards nearer their camera than z (along its
    // view) leave seen: their coverage averaged over a disc of radius r, times k and their opacity, 1 = all seen
    static double OcclusionAt(double u, double v, double z, double r, double k);
#endif
    CRect Draw(SubPicDesc& spd, CRect& clipRect, byte* pAlphaMask, int xsub, int ysub, const DWORD* switchpts, bool fBody, bool fBorder, int typ, MOD_GRADIENT& mod_grad, MOD_MOVEVC& mod_vc, MOD_BLEND mod_blendMode);
private:
    // what Draw does once it is known that there is something to draw. dither: the piece's number (s_ditherAt)
    // canvas: where the piece goes in place of the frame, with sent telling whether it could
    CRect DrawNow(SubPicDesc& spd, CRect& clipRect, byte* pAlphaMask, int xsub, int ysub, const DWORD* switchpts, bool fBody, bool fBorder, int typ, MOD_GRADIENT& mod_grad, MOD_MOVEVC& mod_vc, MOD_BLEND mod_blendMode, unsigned dither,
                  vsfm::gpu::CanvasHost* canvas = NULL, bool* sent = NULL);
public:
    void FillSolidRect(SubPicDesc& spd, int x, int y, int nWidth, int nHeight, DWORD lColor);
};

