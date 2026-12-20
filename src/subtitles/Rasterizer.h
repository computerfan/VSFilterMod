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

#include <vector>
#include "..\SubPic\ISubPic.h"
#ifdef _VSMOD // patch m004. gradient colors
#include "STS.h"
#endif

#ifdef _VSMOD // patch m006. moveable vector clip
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

    MOD_MOVEVC();

    byte GetAlphaValue(int wx, int wy);
    void clear();
};
#endif

#define PT_MOVETONC 0xfe
#define PT_BSPLINETO 0xfc
#define PT_BSPLINEPATCHTO 0xfa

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
    int fw, fh;     // frame size
    int fx, fy;     // frame position of dst
#else
    byte* am;
#endif

    RasterizerNfo();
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
    float cosIn, cosOut;    // spot: full light inside the cone's feathered part, none outside the cone
};
extern std::vector<Light3D> g_lights3d; // the lights of the frame being drawn

// \mat and \lit: how a \3d card takes light, as After Effects' material options (fractions, not percent)
struct Mat3D
{
    float ambient, diffuse, specular, shininess, metal, transmission;
    int accepts; // \lit: 0 drawn as it is, whatever lights there are

    void clear()
    {
        ambient = 1;
        diffuse = specular = 0.5f;
        shininess = 0.05f;
        metal = 1;
        transmission = 0;
        accepts = 1;
    }
};

// a lit \3d word: its camera and its card's plane (video pixels), to find the point of the card under a pixel
struct Lit3D
{
    int on, space, lens;
    float c[3], r[3], d[3], f[3]; // the camera: where it is; its right, down and forward
    float cx, cy, zoom, ortho;
    float p0[3], n[3];            // a point of the card, and its normal
    Mat3D mat;
};
#endif

#if defined (_VSMOD) && defined(_LUA)
class Rasterizer : public CMyLua
#else
class Rasterizer
#endif
{
    bool fFirstSet;
    CPoint firstp, lastp;

protected:
    BYTE* mpPathTypes;
    POINT* mpPathPoints;
    size_t mPathPoints;

private:
    int mWidth, mHeight;

    typedef std::pair<unsigned __int64, unsigned __int64> tSpan;
    typedef std::vector<tSpan> tSpanBuffer;

    tSpanBuffer mOutline;
    tSpanBuffer mWideOutline;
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
    int mOffsetX, mOffsetY;
    int mOverlayWidth, mOverlayHeight;
    byte *mpOverlayBuffer;
#ifdef _VSMOD
    // lens blur, set by a \3d word's camera (\dof): radius in pixels (0: none), iris blades (0: round) turned by an
    // angle in degrees, and a gain on the blurred coverage
    float mLensR, mLensAngle, mLensGain;
    int mLensBlades;
    // \light: set by a \3d word in a scene with lights (see CWord::Transform3D); Draw lights its colours
    Lit3D mLit;
    void LensBlur();
    void SubdividePath(int step);
#endif

private:
    void _TrashPath();
    void _TrashOverlay();
    void _ReallocEdgeBuffer(int edges);
    void _EvaluateBezier(int ptbase, bool fBSpline);
    void _EvaluateLine(int pt1idx, int pt2idx);
    void _EvaluateLine(int x0, int y0, int x1, int y1);
    static void _OverlapRegion(tSpanBuffer& dst, tSpanBuffer& src, int dx, int dy);
public:
#if defined (_VSMOD) && defined(_LUA)
    int     m_entry; // id
    int     m_layer;
    CString LuaRendererHandler;
#endif

    Rasterizer();
    virtual ~Rasterizer();

    bool BeginPath(HDC hdc);
    bool EndPath(HDC hdc);
    bool PartialBeginPath(HDC hdc, bool bClearPath);
    bool PartialEndPath(HDC hdc, long dx, long dy);
    bool ScanConvert();
    bool CreateWidenedRegion(int borderX, int borderY);
    void DeleteOutlines();
    bool Rasterize(int xsub, int ysub, int fBlur, double fGaussianBlurX, double fGaussianBlurY);
    int getOverlayWidth();
    // set while a frame is only walked to note what its words are painted with (see CRenderedTextSubtitle::Render):
    // Draw draws nothing then
    static thread_local bool s_noting;
#ifdef _VSMOD // patch m004. gradient colors
    CRect Draw(SubPicDesc& spd, CRect& clipRect, byte* pAlphaMask, int xsub, int ysub, const DWORD* switchpts, bool fBody, bool fBorder, int typ, MOD_GRADIENT& mod_grad, MOD_MOVEVC& mod_vc, MOD_BLEND mod_blendMode);
#else
    CRect Draw(SubPicDesc& spd, CRect& clipRect, byte* pAlphaMask, int xsub, int ysub, const DWORD* switchpts, bool fBody, bool fBorder);
#endif
    void FillSolidRect(SubPicDesc& spd, int x, int y, int nWidth, int nHeight, DWORD lColor);
};

