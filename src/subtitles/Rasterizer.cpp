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
#include <string.h>
#include <math.h>
#include <float.h>
#include <memory>
#include <vector>
#include <algorithm>
#include "Parallel.h"
#include "BigBlocks.h"
#include "WidenMemo.h"
#include "WidenReach.h"
#include "ScanMemo.h"
#include "WidenBits.h"
#ifdef VMOD_WEB_HELPERS
#include "../libass-vmod/platform/WebPool.h"
#endif
#include <type_traits>
#include "Limits.h"
#include "Refused.h"
#ifndef VMOD_PORTABLE
#include "LetterSize.h"
#endif
#include "Rasterizer.h"
#include "DrawList.h"
#if defined(__wasm_simd128__) || defined(_M_X64)
#define VMOD_SPAN_PREFIX
#include "SpanCoverage.h"
#endif
#include "Blur.h"
#include "OverlayMix.h"
#include "LensSteps.h"
#include "MatteDepth.h"
#include "CanvasClient.h"

#ifndef _MAX	/* avoid collision with common (nonconforming) macros */
#define _MAX	(max)
#define _MIN	(min)
#define _IMPL_MAX max
#define _IMPL_MIN min
#else
#define _IMPL_MAX _MAX
#define _IMPL_MIN _MIN
#endif

#ifdef _VSMOD

float Rasterizer::CoverageAt(double u, double v, int ax, int ay, bool border) const
{
    if(!mpOverlayBuffer || mOverlayWidth <= 0 || mOverlayHeight <= 0) return 0;
    // as Draw places the overlay: its top left pixel at ((ax + mOffsetX + 4) >> 3, (ay + mOffsetY + 4) >> 3)
    const double x = u - ((ax + mOffsetX + 4) >> 3) - 0.5, y = v - ((ay + mOffsetY + 4) >> 3) - 0.5;
    if(x < -1 || y < -1 || x > mOverlayWidth || y > mOverlayHeight) return 0;
    const int x0 = (int)floor(x), y0 = (int)floor(y), ch = border ? 1 : 0;
    const double fx = x - x0, fy = y - y0;
    auto at = [&](int xx, int yy) -> double
    {
        if(xx < 0 || yy < 0 || xx >= mOverlayWidth || yy >= mOverlayHeight) return 0;
        return mpOverlayBuffer[2 * ((size_t)yy * mOverlayWidth + xx) + ch];
    };
    const double c = (1 - fy) * ((1 - fx) * at(x0, y0) + fx * at(x0 + 1, y0)) + fy * ((1 - fx) * at(x0, y0 + 1) + fx * at(x0 + 1, y0 + 1));
    return (float)min(1.0, c / kCovered);
}

const BYTE* Rasterizer::Coverage(int ax, int ay, int& w, int& h, int& x, int& y) const
{
    w = h = x = y = 0;
    if(!mpOverlayBuffer || mOverlayWidth <= 0 || mOverlayHeight <= 0) return NULL;
    w = mOverlayWidth;
    h = mOverlayHeight;
    x = (ax + mOffsetX + 4) >> 3;
    y = (ay + mOffsetY + 4) >> 3;
    return mpOverlayBuffer;
}

const BYTE* Rasterizer::CardCoverage(int ax, int ay, int& w, int& h, int& x, int& y) const
{
    const BYTE* const c = Coverage(ax, ay, w, h, x, y);
    if(!c || !mpSharp) return c;
    w = mSharpW;
    h = mSharpH;
    x += mSharpX;
    y += mSharpY;
    return mpSharp;
}

void Rasterizer::OutlineBox(int ax, int ay, double box[4]) const
{
    for(int i = 0; i < 4; i++) box[i] = (i & 1 ? ay : ax) / 8.0 + mPathBox[i];
}

double Rasterizer::OcclusionAt(double u, double v, double z, double r, double k)
{
    static const double ring[12][2] = {
        {0.4, 0}, {0, 0.4}, {-0.4, 0}, {0, -0.4},
        {1, 0}, {0.707, 0.707}, {0, 1}, {-0.707, 0.707}, {-1, 0}, {-0.707, -0.707}, {0, -1}, {0.707, -0.707}};
    const double PI_ = 3.14159265358979323846;
    double vis = 1;
    for(size_t i = 0; i < SceneCasters().size(); i++)
    {
        const Caster3D& c = SceneCasters()[i];
        if(c.opacity <= 0) continue;
        const Lit3D& L = c.w->mLit;
        // the ray of the card's camera through (u, v): from O along D, whose forward part is 1, so that t below is
        // how far ahead of the camera it meets the card's plane
        double O[3], D[3];
        const double x = u - L.cx, y = v - L.cy;
        if(L.lens == 4)
        {
            if(L.ortho <= 0) continue;
            for(int q = 0; q < 3; q++)
            {
                O[q] = L.c[q] + (L.r[q] * x + L.d[q] * y) / L.ortho;
                D[q] = L.f[q];
            }
        }
        else
        {
            if(L.zoom <= 0) continue;
            double a = x / L.zoom, b = y / L.zoom;
            if(L.lens != 0)
            {
                // fisheye lenses: the angle off the axis from the distance from the centre, as COverlayLit::project
                const double rho = sqrt(a * a + b * b);
                const double th = L.lens == 1 ? rho : L.lens == 2 ? (rho < 2 ? 2 * asin(rho / 2) : PI_) : 2 * atan(rho / 2);
                if(th >= PI_ / 2 - 1e-6) continue;
                const double s = rho > 0 ? tan(th) / rho : 1;
                a *= s;
                b *= s;
            }
            for(int q = 0; q < 3; q++)
            {
                O[q] = L.c[q];
                D[q] = L.f[q] + a * L.r[q] + b * L.d[q];
            }
        }
        const double den = D[0] * c.n[0] + D[1] * c.n[1] + D[2] * c.n[2];
        if(fabs(den) < 1e-12) continue;
        const double t = ((c.p0[0] - O[0]) * c.n[0] + (c.p0[1] - O[1]) * c.n[1] + (c.p0[2] - O[2]) * c.n[2]) / den;
        if(t <= 0 || t >= z) continue;
        double cov = c.w->CoverageAt(u, v, c.ax, c.ay, c.border != 0);
        if(r > 0.75)
        {
            double sum = cov;
            for(int q = 0; q < 12; q++)
                sum += c.w->CoverageAt(u + ring[q][0] * r, v + ring[q][1] * r, c.ax, c.ay, c.border != 0);
            cov = sum / 13;
        }
        vis *= 1 - max(0.0, min(1.0, k)) * cov * c.opacity;
        if(vis < 0.002) return 0;
    }
    return max(0.0, vis);
}
#endif

int Rasterizer::SungTo(double t) const
{
    return (mPathOffsetX - mOffsetX + (int)(t * max(mWidth - 1, 0))) >> 3;
}

Rasterizer::Rasterizer() : mpPathTypes(NULL), mpPathPoints(NULL), mPathPoints(0), mpOverlayBuffer(NULL)
{
    mOverlayWidth = mOverlayHeight = 0;
    mpFine[0] = mpFine[1] = NULL;
#ifdef _VSMOD
    mpSharp = NULL;
    mpSharpFine[0] = mpSharpFine[1] = NULL;
    mSharpX = mSharpY = mSharpW = mSharpH = mSharpInk = 0;
    mKeepSharp = 0;
#endif
    mInkHeight = 0;
    mOverlayKept = 0;
    mTooMuch = false;
    mPathOffsetX = mPathOffsetY = 0;
    mOffsetX = mOffsetY = 0;
    mEdgeTurned = 0;
#ifdef _VSMOD
    for(int i = 0; i < 4; i++) mPathBox[i] = 0;
    mPathChanged = false;
    mFaceOn = false;
#endif
#ifdef _VSMOD
    mLensR = mLensAngle = mLensSoft = 0;
    mLensGain = 1;
    mMotionOn = Still;
    mSh0 = mSh1 = 0;
    mLensBlades = 0;
    mLit.on = mLit.geo = mLit.castOnly = 0;
    mLit.mat.clear();
    mMatteFrom[0] = mMatteFrom[1] = 0;
#endif
}

Rasterizer::~Rasterizer()
{
    _TrashPath();
    _TrashOverlay();
}

void Rasterizer::_TrashPath()
{
    free(mpPathTypes);
    free(mpPathPoints);
    mpPathTypes = NULL;
    mpPathPoints = NULL;
    mPathPoints = 0;
}

// the bytes of all the bitmaps there are
static volatile LONG64 s_overlaysKept = 0;

void Rasterizer::_TrashOverlay()
{
#ifdef __EMSCRIPTEN__
    mWebMask.id = 0;
#endif
#ifdef VMOD_PLAIN_BATCH
    PlainBatch::BeforeWrite();
#endif
    if(mLent && mLent.use_count() > 1)
    {
        // a drawing list still needs them
        mLent->left = true;
        if(DrawList* const list = DrawList::Current()) list->Left(mOverlayKept);
        mpOverlayBuffer = NULL;
        mpFine[0] = mpFine[1] = NULL;
        mpSharp = NULL;
        mpSharpFine[0] = mpSharpFine[1] = NULL;
        mOverlayKept = 0;
        mLent.reset();
        return;
    }
    mLent.reset();
    vsfm::BigFree(mpOverlayBuffer);
    mpOverlayBuffer = NULL;
    for(int k = 0; k < 2; k++)
    {
        vsfm::BigFree(mpFine[k]);
        mpFine[k] = NULL;
#ifdef _VSMOD
        vsfm::BigFree(mpSharpFine[k]);
        mpSharpFine[k] = NULL;
#endif
    }
#ifdef _VSMOD
    vsfm::BigFree(mpSharp);
    mpSharp = NULL;
#endif
    if(mOverlayKept) InterlockedExchangeAdd64(&s_overlaysKept, -mOverlayKept);
    mOverlayKept = 0;
}

Rasterizer::Bitmaps::~Bitmaps()
{
    if(!left) return;
    vsfm::BigFree(overlay);
    vsfm::BigFree(sharp);
    for(int k = 0; k < 2; k++)
    {
        vsfm::BigFree(fine[k]);
        vsfm::BigFree(sharpFine[k]);
    }
    if(kept) InterlockedExchangeAdd64(&s_overlaysKept, -kept);
}

std::shared_ptr<Rasterizer::Bitmaps> Rasterizer::Lend()
{
    if(mLent) return mLent;
    const Bitmaps s = { mpOverlayBuffer, { mpFine[0], mpFine[1] }, mpSharp, { mpSharpFine[0], mpSharpFine[1] }, mOverlayKept,
                      mOffsetX, mOffsetY, mOverlayWidth, mOverlayHeight, mInkHeight,
                      mSharpX, mSharpY, mSharpW, mSharpH, mSharpInk, false };
    return mLent = std::make_shared<Bitmaps>(s);
}

void Rasterizer::Swap(Bitmaps& s)
{
    std::swap(mpOverlayBuffer, s.overlay);
    std::swap(mpSharp, s.sharp);
    for(int k = 0; k < 2; k++)
    {
        std::swap(mpFine[k], s.fine[k]);
        std::swap(mpSharpFine[k], s.sharpFine[k]);
    }
    std::swap(mOverlayKept, s.kept);
    std::swap(mOffsetX, s.x);
    std::swap(mOffsetY, s.y);
    std::swap(mOverlayWidth, s.w);
    std::swap(mOverlayHeight, s.h);
    std::swap(mInkHeight, s.ink);
    std::swap(mSharpX, s.sharpX);
    std::swap(mSharpY, s.sharpY);
    std::swap(mSharpW, s.sharpW);
    std::swap(mSharpH, s.sharpH);
    std::swap(mSharpInk, s.sharpInk);
}

// ScanConvert's edge and scan-line buffers, kept by each thread between calls: a glyph's are tens or hundreds of
// kilobytes, which the heap hands out under one lock for every thread. Taken while in use (a call within a call
// would make its own), given back after; one of more than 16 MB is let go.
namespace
{
    struct ScanKept
    {
        void* edges;
        size_t edgeCap;
        size_t* scan;
        size_t scanCap;
        ScanKept() : edges(nullptr), edgeCap(0), scan(nullptr), scanCap(0) {}
        ~ScanKept() { free(edges); free(scan); }
    };
    thread_local ScanKept s_scanKept;
}

bool Rasterizer::_ReallocEdgeBuffer(int edges)
{
    Edge* e = edges <= vsfm::kMostEdges ? (Edge*)realloc(mpEdgeBuffer, sizeof(Edge) * edges) : NULL;
    if(!e)
    {
        mTooMuch = true;
        return false;
    }
    mEdgeHeapSize = edges;
    mpEdgeBuffer = e;
    return true;
}

void Rasterizer::_EvaluateBezier(int ptbase, bool fBSpline)
{
    const POINT* pt0 = mpPathPoints + ptbase;
    const POINT* pt1 = mpPathPoints + ptbase + 1;
    const POINT* pt2 = mpPathPoints + ptbase + 2;
    const POINT* pt3 = mpPathPoints + ptbase + 3;

    double x0 = pt0->x;
    double x1 = pt1->x;
    double x2 = pt2->x;
    double x3 = pt3->x;
    double y0 = pt0->y;
    double y1 = pt1->y;
    double y2 = pt2->y;
    double y3 = pt3->y;

    double cx3, cx2, cx1, cx0, cy3, cy2, cy1, cy0;

    if(fBSpline)
    {
        // 1   [-1 +3 -3 +1]
        // - * [+3 -6 +3  0]
        // 6   [-3  0 +3  0]
        //	   [+1 +4 +1  0]

        double _1div6 = 1.0 / 6.0;

        cx3 = _1div6 * (-  x0 + 3 * x1 - 3 * x2 + x3);
        cx2 = _1div6 * (3 * x0 - 6 * x1 + 3 * x2);
        cx1 = _1div6 * (-3 * x0	   + 3 * x2);
        cx0 = _1div6 * (x0 + 4 * x1 + 1 * x2);

        cy3 = _1div6 * (-  y0 + 3 * y1 - 3 * y2 + y3);
        cy2 = _1div6 * (3 * y0 - 6 * y1 + 3 * y2);
        cy1 = _1div6 * (-3 * y0     + 3 * y2);
        cy0 = _1div6 * (y0 + 4 * y1 + 1 * y2);
    }
    else // bezier
    {
        // [-1 +3 -3 +1]
        // [+3 -6 +3  0]
        // [-3 +3  0  0]
        // [+1  0  0  0]

        cx3 = -  x0 + 3 * x1 - 3 * x2 + x3;
        cx2 =  3 * x0 - 6 * x1 + 3 * x2;
        cx1 = -3 * x0 + 3 * x1;
        cx0 =    x0;

        cy3 = -  y0 + 3 * y1 - 3 * y2 + y3;
        cy2 =  3 * y0 - 6 * y1 + 3 * y2;
        cy1 = -3 * y0 + 3 * y1;
        cy0 =    y0;
    }

    //
    // This equation is from Graphics Gems I.
    //
    // The idea is that since we're approximating a cubic curve with lines,
    // any error we incur is due to the curvature of the line, which we can
    // estimate by calculating the maximum acceleration of the curve.  For
    // a cubic, the acceleration (second derivative) is a line, meaning that
    // the absolute maximum acceleration must occur at either the beginning
    // (|c2|) or the end (|c2+c3|).  Our bounds here are a little more
    // conservative than that, but that's okay.
    //
    // If the acceleration of the parametric formula is zero (c2 = c3 = 0),
    // that component of the curve is linear and does not incur any error.
    // If a=0 for both X and Y, the curve is a line segment and we can
    // use a step size of 1.

    double maxaccel1 = fabs(2 * cy2) + fabs(6 * cy3);
    double maxaccel2 = fabs(2 * cx2) + fabs(6 * cx3);

    double maxaccel = maxaccel1 > maxaccel2 ? maxaccel1 : maxaccel2;
    double h = 1.0;

    if(maxaccel > 8.0) h = sqrt(8.0 / maxaccel);

    if(!fFirstSet)
    {
        firstp.x = (LONG)cx0;
        firstp.y = (LONG)cy0;
        lastp = firstp;
        fFirstSet = true;
    }

    for(double t = 0; t < 1.0; t += h)
    {
        double x = cx0 + t * (cx1 + t * (cx2 + t * cx3));
        double y = cy0 + t * (cy1 + t * (cy2 + t * cy3));
        _EvaluateLine(lastp.x, lastp.y, (int)x, (int)y);
    }

    double x = cx0 + cx1 + cx2 + cx3;
    double y = cy0 + cy1 + cy2 + cy3;
    _EvaluateLine(lastp.x, lastp.y, (int)x, (int)y);
}

void Rasterizer::_EvaluateLine(int pt1idx, int pt2idx)
{
    const POINT* pt1 = mpPathPoints + pt1idx;
    const POINT* pt2 = mpPathPoints + pt2idx;

    _EvaluateLine(pt1->x, pt1->y, pt2->x, pt2->y);
}

void Rasterizer::_EvaluateLine(int x0, int y0, int x1, int y1)
{
    if(lastp.x != x0 || lastp.y != y0)
    {
        _EvaluateLine(lastp.x, lastp.y, x0, y0);
    }

    if(!fFirstSet)
    {
        firstp.x = x0;
        firstp.y = y0;
        fFirstSet = true;
    }
    lastp.x = x1;
    lastp.y = y1;

    if(y1==y0) return;
    const int down = y1>y0;
    if(!down)
    {
        std::swap(x0,x1);
        std::swap(y0,y1);
    }

    // Sample at the centres of the subpixel rows, top inclusive and
    // bottom exclusive. Keep the original fixed-point slope rounding.
    const int y = ((y0+3)&~7)+4;
    const int first = y>>3, last = (y1-5)>>3;
    if(first>last) return;
    const int n = last-first+1;
    while(mEdgeNext+n>mEdgeHeapSize)
        if(!_ReallocEdgeBuffer(mEdgeHeapSize*2)) return;

    const __int64 slope = (__int64)(x1-x0)*65536/(y1-y0);
    __int64 acc = (__int64)x0*8192 + ((slope*(y-y0))>>3);
    const int flag = down ^ mEdgeTurned;
    Edge* out = mpEdgeBuffer+mEdgeNext;
    size_t* rows = mpScanBuffer+first;
    for(int i=0; i<n; ++i)
    {
        const int ix = (int)((acc+32768)>>16);
        out[i].posandflag = ix*2 + flag;
#ifdef __EMSCRIPTEN__
        out[i].next = first+i;
        ++rows[i];
#else
        out[i].next = (int)rows[i];
        rows[i] = mEdgeNext+i;
#endif
        acc += slope;
    }
    mEdgeNext += n;
}

#ifndef VMOD_PORTABLE
bool Rasterizer::BeginPath(HDC hdc)
{
    _TrashPath();

    return !!::BeginPath(hdc);
}

bool Rasterizer::EndPath(HDC hdc, double grow)
{
    ::CloseFigure(hdc);

    if(::EndPath(hdc))
    {
        const int nPoints = GetPath(hdc, NULL, NULL, 0);

        if(nPoints < 0)
        {
            vsfm::NoteRefused();
            _TrashPath();
            return false;
        }

        mPathPoints = nPoints;

        if(!mPathPoints)
            return true;

        mpPathTypes = (BYTE*)malloc(sizeof(BYTE) * mPathPoints);
        mpPathPoints = (POINT*)malloc(sizeof(POINT) * mPathPoints);

        if(!mpPathTypes || !mpPathPoints)
        {
            _TrashPath();
            return false;
        }

        if(mPathPoints == GetPath(hdc, mpPathPoints, mpPathTypes, mPathPoints))
        {
            if(grow != 1)
                for(ptrdiff_t i = 0; i < mPathPoints; ++i)
                {
                    mpPathPoints[i].x = vsfm::Grown(mpPathPoints[i].x, grow);
                    mpPathPoints[i].y = vsfm::Grown(mpPathPoints[i].y, grow);
                }
            return true;
        }
    }

    vsfm::NoteRefused();
    ::AbortPath(hdc);

    return false;
}

bool Rasterizer::PartialBeginPath(HDC hdc, bool bClearPath)
{
    if(bClearPath)
        _TrashPath();

    return !!::BeginPath(hdc);
}

bool Rasterizer::PartialEndPath(HDC hdc, long dx, long dy, double grow)
{
    ::CloseFigure(hdc);

    if(::EndPath(hdc))
    {
        int nPoints;
        BYTE* pNewTypes;
        POINT* pNewPoints;

        nPoints = GetPath(hdc, NULL, NULL, 0);

        if(!nPoints)
            return true;

        if(nPoints < 0)
        {
            vsfm::NoteRefused();
            return false;
        }

        pNewTypes = (BYTE*)realloc(mpPathTypes, (mPathPoints + nPoints) * sizeof(BYTE));
        pNewPoints = (POINT*)realloc(mpPathPoints, (mPathPoints + nPoints) * sizeof(POINT));

        if(pNewTypes)
            mpPathTypes = pNewTypes;

        if(pNewPoints)
            mpPathPoints = pNewPoints;

        BYTE* pTypes = DNew BYTE[nPoints];
        POINT* pPoints = DNew POINT[nPoints];

        if(pNewTypes && pNewPoints && nPoints == GetPath(hdc, pPoints, pTypes, nPoints))
        {
            for(ptrdiff_t i = 0; i < nPoints; ++i)
            {
                mpPathPoints[mPathPoints + i].x = vsfm::Grown(pPoints[i].x, grow) + dx;
                mpPathPoints[mPathPoints + i].y = vsfm::Grown(pPoints[i].y, grow) + dy;
                mpPathTypes[mPathPoints + i] = pTypes[i];
            }

            mPathPoints += nPoints;

            delete[] pTypes;
            delete[] pPoints;
            return true;
        }

        delete[] pTypes;
        delete[] pPoints;
    }

    vsfm::NoteRefused();
    ::AbortPath(hdc);

    return false;
}
#endif

bool Rasterizer::ScanConvert()
{
    size_t lastmoveto = -1;
    size_t i;

    // Drop any outlines we may have.

    DeleteOutlines();
    mWideBorder = 0;

    // Determine bounding box

    if(!mPathPoints)
    {
        mPathOffsetX = mPathOffsetY = 0;
        mWidth = mHeight = 0;
        return 0;
    }

    long long minx = INT_MAX;
    long long miny = INT_MAX;
    long long maxx = INT_MIN;
    long long maxy = INT_MIN;

    for(i = 0; i < mPathPoints; ++i)
    {
        ptrdiff_t ix = mpPathPoints[i].x;
        ptrdiff_t iy = mpPathPoints[i].y;

        if(ix < minx) minx = ix;
        if(ix > maxx) maxx = ix;
        if(iy < miny) miny = iy;
        if(iy > maxy) maxy = iy;
    }

#ifdef _VSMOD
    if(!mPathChanged)
    {
        mPathBox[0] = minx / 64.0;
        mPathBox[1] = miny / 64.0;
        mPathBox[2] = maxx / 64.0;
        mPathBox[3] = maxy / 64.0;
    }
#endif
    minx = (minx >> 3) & ~7;
    miny = (miny >> 3) & ~7;
    maxx = (maxx + 7) >> 3;
    maxy = (maxy + 7) >> 3;

    // too big a one is not drawn
    const bool tooBig = maxx - minx > 8LL * vsfm::kMostWide || maxy - miny > 8LL * vsfm::kMostHigh
                        || (double)(maxx - minx) * (double)(maxy - miny) > 64 * vsfm::kMostPixels;

    if(!tooBig)
        for(i = 0; i < mPathPoints; ++i)
        {
            mpPathPoints[i].x -= (LONG)(minx * 8);
            mpPathPoints[i].y -= (LONG)(miny * 8);
        }

    if(tooBig || minx > maxx || miny > maxy)
    {
        mWidth = mHeight = 0;
        mPathOffsetX = mPathOffsetY = 0;
        _TrashPath();
        return true;
    }

    mWidth = (int)(maxx + 1 - minx);
    mHeight = (int)(maxy + 1 - miny);

    mPathOffsetX = (int)minx;
    mPathOffsetY = (int)miny;

    bool keepPath = false;
    static thread_local vsfm::ScanMemo<POINT,tSpanBuffer> memo;
    if(!mFill.way && memo.Find(mpPathTypes,mpPathPoints,mPathPoints,mOutline,keepPath))
    {
        _TrashPath();
        return true;
    }

    // Initialize edge buffer.  We use edge 0 as a sentinel.

    mEdgeNext = 1;
    ScanKept& kept = s_scanKept;
    if(kept.edges)
    {
        mpEdgeBuffer = (Edge*)kept.edges;
        mEdgeHeapSize = kept.edgeCap;
        kept.edges = nullptr;
        kept.edgeCap = 0;
    }
    else
    {
        mEdgeHeapSize = 2048;
        mpEdgeBuffer = (Edge*)malloc(sizeof(Edge) * mEdgeHeapSize);
    }

    // Initialize scanline list.

    size_t scanCap = 0;
    if(kept.scan && kept.scanCap >= (size_t)mHeight)
    {
        mpScanBuffer = kept.scan;
        scanCap = kept.scanCap;
        kept.scan = nullptr;
        kept.scanCap = 0;
    }
    else
    {
        scanCap = max((size_t)mHeight, (size_t)256);
        mpScanBuffer = (size_t*)malloc(scanCap * sizeof(size_t));
    }
    mTooMuch = false;
    if(!mpEdgeBuffer || !mpScanBuffer)
    {
        free(mpEdgeBuffer);
        free(mpScanBuffer);
        mpEdgeBuffer = NULL;
        mpScanBuffer = NULL;
        mWidth = mHeight = 0;
        mPathOffsetX = mPathOffsetY = 0;
        _TrashPath();
        return true;
    }
    memset(mpScanBuffer, 0, mHeight * sizeof(size_t));

    // Scan convert the outline.  Yuck, Bezier curves....

    // Unfortunately, Windows 95/98 GDI has a bad habit of giving us text
    // paths with all but the first figure left open, so we can't rely
    // on the PT_CLOSEFIGURE flag being used appropriately.

    fFirstSet = false;
    firstp.x = firstp.y = 0;
    lastp.x = lastp.y = 0;

    // what is filled may be only what goes round one way, as on the screen: a mirrored letter goes the other way round
    int way = mFill.way;
    if(way && vsfm::FigureArea(mpPathTypes, mpPathPoints, mPathPoints, mFill.figure) * mFill.area < 0) way = -way;
    const std::vector<BYTE>* turned = way && !mFill.turned.empty() ? &mFill.turned : NULL;
    size_t figure = 0;
    if(turned) mEdgeTurned = (*turned)[0];

    for(i = 0; i < mPathPoints; ++i)
    {
        BYTE t = mpPathTypes[i] & ~PT_CLOSEFIGURE;

        switch(t)
        {
        case PT_MOVETO:
            if(lastmoveto >= 0 && firstp != lastp)
                _EvaluateLine(lastp.x, lastp.y, firstp.x, firstp.y);
            if(turned && i && ++figure < turned->size()) mEdgeTurned = (*turned)[figure];
            lastmoveto = i;
            fFirstSet = false;
            lastp = mpPathPoints[i];
            break;
        case PT_MOVETONC:
            if(turned && i && ++figure < turned->size()) mEdgeTurned = (*turned)[figure];
            break;
        case PT_LINETO:
            if(mPathPoints - (i - 1) >= 2) _EvaluateLine(i - 1, i);
            break;
        case PT_BEZIERTO:
            if(mPathPoints - (i - 1) >= 4) _EvaluateBezier(i - 1, false);
            i += 2;
            break;
        case PT_BSPLINETO:
            if(mPathPoints - (i - 1) >= 4) _EvaluateBezier(i - 1, true);
            i += 2;
            break;
        case PT_BSPLINEPATCHTO:
            if(mPathPoints - (i - 3) >= 4) _EvaluateBezier(i - 3, true);
            break;
        }
    }

    if(lastmoveto >= 0 && firstp != lastp)
        _EvaluateLine(lastp.x, lastp.y, firstp.x, firstp.y);
    mEdgeTurned = 0;

    // A repeated path may supply the key for the completed span list.
    if(!keepPath || mTooMuch) _TrashPath();

    if(mTooMuch)
    {
        // more edges than there may be, or than there is memory for: not drawn
        free(mpEdgeBuffer);
        free(mpScanBuffer);
        mpEdgeBuffer = NULL;
        mpScanBuffer = NULL;
        mWidth = mHeight = 0;
        mPathOffsetX = mPathOffsetY = 0;
        return true;
    }

    // Convert the edges to spans.  We couldn't do this before because some of
    // the regions may have winding numbers >+1 and it would have been a pain
    // to try to adjust the spans on the fly.  We use one heap to detangle
    // a scanline's worth of edges from the singly-linked lists, and another
    // to collect the actual scans.

    std::vector<int> heap;

#ifdef __EMSCRIPTEN__
    static thread_local vsfm::EdgeRows rows;
    int* const ordered = rows.Group(mpEdgeBuffer,mEdgeNext,mpScanBuffer,mHeight);
    size_t start = 0, used = 0;
    // Each interval needs at least two crossings. Pre-size only for
    // grouped rows, where EdgeRows bounds the number of crossings.
    if(ordered) mOutline.resize((mEdgeNext-1)/2);
    else
#endif
        mOutline.reserve(mEdgeNext/2);

    for(__int64 y=0; y<mHeight; ++y)
    {
        int* itX1;
        int* itX2;
#ifdef __EMSCRIPTEN__
        if(ordered)
        {
            itX1 = ordered + start;
            start = mpScanBuffer[y];
            itX2 = ordered + start;
        }
        else
#endif
        {
            if(!mpScanBuffer[y]) continue;
            heap.clear();
            for(size_t ptr = mpScanBuffer[y]; ptr; ptr = mpEdgeBuffer[ptr].next)
                heap.push_back(mpEdgeBuffer[ptr].posandflag);
            itX1 = heap.data();
            itX2 = itX1 + heap.size();
        }

        // Sort edge heap.  Note that we conveniently made the opening edges
        // one more than closing edges at the same spot, so we won't have any
        // problems with abutting spans.

        vsfm::SortEdges(itX1,itX2-itX1);

        const unsigned __int64 row = (y<<32)+0x4000000040000000LL;
#ifdef __EMSCRIPTEN__
        if(ordered)
        {
            vsfm::ScanSpans<true>(itX1,itX2,way,[&](size_t a, size_t b) {
                mOutline[used] = {row+a,row+b};
                used += b>a;
            });
            continue;
        }
#endif
        vsfm::ScanSpans<false>(itX1,itX2,way,[&](size_t a, size_t b) {
            if(b>a) mOutline.emplace_back(row+a,row+b);
        });
    }
#ifdef __EMSCRIPTEN__
    if(ordered) mOutline.resize(used);
#endif

    // Dump the edge and scan buffers, since we no longer need them.

    // (kept by the thread: the bigger of what it holds and these)
    const size_t keepMax = (size_t)16 << 20;
    if(mEdgeHeapSize * sizeof(Edge) <= keepMax && mEdgeHeapSize > kept.edgeCap)
    {
        free(kept.edges);
        kept.edges = mpEdgeBuffer;
        kept.edgeCap = mEdgeHeapSize;
    }
    else
        free(mpEdgeBuffer);
    if(scanCap * sizeof(size_t) <= keepMax && scanCap > kept.scanCap)
    {
        free(kept.scan);
        kept.scan = mpScanBuffer;
        kept.scanCap = scanCap;
    }
    else
        free(mpScanBuffer);
    mpEdgeBuffer = NULL;
    mpScanBuffer = NULL;

    if(keepPath)
    {
        memo.Keep(mpPathTypes,mpPathPoints,mPathPoints,mOutline);
        _TrashPath();
    }

    // All done!

    return true;
}

#ifndef VMOD_PORTABLE
using namespace std;
#endif

void Rasterizer::_OverlapRegion(tSpanBuffer& dst, tSpanBuffer& src, int dx, int dy)
{
    // dst's spans move to temp and the merge is written back into dst; temp is kept between calls (it is
    // called once per row of the pen when an outline is widened) so its memory is not asked for each time
    static thread_local tSpanBuffer temp;

    temp.clear();
    temp.reserve(dst.size() + src.size());

    dst.swap(temp);

    tSpanBuffer::iterator itA = temp.begin();
    tSpanBuffer::iterator itAE = temp.end();
    tSpanBuffer::iterator itB = src.begin();
    tSpanBuffer::iterator itBE = src.end();

    // Don't worry -- even if dy<0 this will still work! // G: hehe, the evil twin :)

    unsigned __int64 offset1 = (((__int64)dy) << 32) - dx;
    unsigned __int64 offset2 = (((__int64)dy) << 32) + dx;

    while(itA != itAE && itB != itBE)
    {
        if((*itB).first + offset1 < (*itA).first)
        {
            // B span is earlier.  Use it.

            unsigned __int64 x1 = (*itB).first + offset1;
            unsigned __int64 x2 = (*itB).second + offset2;

            ++itB;

            // B spans don't overlap, so begin merge loop with A first.

            for(;;)
            {
                // If we run out of A spans or the A span doesn't overlap,
                // then the next B span can't either (because B spans don't
                // overlap) and we exit.

                if(itA == itAE || (*itA).first > x2)
                    break;

                do
                {
                    x2 = _MAX(x2, (*itA++).second);
                }
                while(itA != itAE && (*itA).first <= x2);

                // If we run out of B spans or the B span doesn't overlap,
                // then the next A span can't either (because A spans don't
                // overlap) and we exit.

                if(itB == itBE || (*itB).first + offset1 > x2)
                    break;

                do
                {
                    x2 = _MAX(x2, (*itB++).second + offset2);
                }
                while(itB != itBE && (*itB).first + offset1 <= x2);
            }

            // Flush span.

            dst.push_back(tSpan(x1, x2));
        }
        else
        {
            // A span is earlier.  Use it.

            unsigned __int64 x1 = (*itA).first;
            unsigned __int64 x2 = (*itA).second;

            ++itA;

            // A spans don't overlap, so begin merge loop with B first.

            for(;;)
            {
                // If we run out of B spans or the B span doesn't overlap,
                // then the next A span can't either (because A spans don't
                // overlap) and we exit.

                if(itB == itBE || (*itB).first + offset1 > x2)
                    break;

                do
                {
                    x2 = _MAX(x2, (*itB++).second + offset2);
                }
                while(itB != itBE && (*itB).first + offset1 <= x2);

                // If we run out of A spans or the A span doesn't overlap,
                // then the next B span can't either (because B spans don't
                // overlap) and we exit.

                if(itA == itAE || (*itA).first > x2)
                    break;

                do
                {
                    x2 = _MAX(x2, (*itA++).second);
                }
                while(itA != itAE && (*itA).first <= x2);
            }

            // Flush span.

            dst.push_back(tSpan(x1, x2));
        }
    }

    // Copy over leftover spans.

    while(itA != itAE)
        dst.push_back(*itA++);

    while(itB != itBE)
    {
        dst.push_back(tSpan((*itB).first + offset1, (*itB).second + offset2));
        ++itB;
    }
}

// The outline widened by the pen: row R of it is the union, over d = -ry..ry, of the outline's row R - d with each
// span made w[|d|] longer at both ends. (It was made by merging the outline, so moved and lengthened, into the whole
// widened outline once for every d.) Here each span of the outline is put into the rows it reaches, one at a time,
// among the few spans each of them has so far; and only into those where it shows: a span is left out of the rows
// beyond the one where a span of the row next to it, nearer them (so one step of d less, its pen as wide or wider),
// covers it, as inside a glyph most are. The spans are the same, but merged wherever they touch, which the coverage
// drawn from them does not see. (After xy-VSFilter's xy_widen_region, which widens in one pass too, but not exactly
// as the merges did.)
typedef std::pair<unsigned __int64, unsigned __int64> WidenSpan;

// puts c among a row's spans, which are kept in order and apart
template<bool Grow = true>
static bool WidenAdd(std::vector<WidenSpan>& u, const WidenSpan& c)
{
    // the first span that ends where c starts or after it
    size_t lo = 0, hi = u.size();
    while(lo < hi)
    {
        const size_t m = (lo + hi) >> 1;
        if(u[m].second < c.first) lo = m + 1;
        else hi = m;
    }
    if(lo == u.size() || u[lo].first > c.second)
    {
        if(!Grow && u.size() == u.capacity()) return false;
        u.insert(u.begin() + lo, c);
        return true;
    }
    WidenSpan& s = u[lo];
    if(c.first < s.first) s.first = c.first;
    if(c.second <= s.second) return true;
    s.second = c.second;
    size_t e = lo + 1;
    while(e < u.size() && u[e].first <= s.second)
    {
        if(u[e].second > s.second) s.second = u[e].second;
        e++;
    }
    u.erase(u.begin() + lo + 1, u.begin() + e);
    return true;
}

// (false: too much work, and nothing done)
static bool WidenRows(std::vector<WidenSpan>& dst, const std::vector<WidenSpan>& src, const int* w, int ry
#ifdef __EMSCRIPTEN__
                      , const vsfm::WidenBits::Coverage* coverage=nullptr
#endif
    )
{
    if(src.empty()) return true;
    struct Kept
    {
        std::vector<size_t> at;                   // where each row's spans start in src
        std::vector<int> reachDown, reachUp;      // each span: the farthest d it shows at, below its row and above
        std::vector<int> below;                   // the farthest d with a pen step less than each need
        std::vector<std::vector<WidenSpan>> rows; // the rows being made, 2 ry + 1 of them at a time, in turn
    };
    static thread_local Kept k;
    const __int64 r0 = (__int64)(src.front().first >> 32), r1 = (__int64)(src.back().first >> 32);
    const int nr = (int)(r1 - r0 + 1);
    const size_t n = src.size();
    // one span a row, each touching the next: the outline of a simple shape
    auto& dense = vsfm::WidenBits::Scratch();
    if(
#ifdef __EMSCRIPTEN__
       !coverage &&
#endif
       n == (size_t)nr && n*(2LL*ry+1) <= vsfm::kMostWidening && dense.Connected(dst,src,w,ry)) return true;
    k.at.resize(nr + 1);
    for(size_t i = 0, r = 0; r <= (size_t)nr; r++)
    {
        while(i < n && (__int64)(src[i].first >> 32) < r0 + (__int64)r) i++;
        k.at[r] = i;
    }
    k.reachDown.resize(n);
    k.reachUp.resize(n);
    vsfm::WidenReach(src, k.at.data(), nr, w, ry, k.reachUp.data(), k.reachDown.data(), k.below);
    long long work = 0;
    for(size_t i = 0; i < n; i++) work += 1 + (long long)k.reachDown[i] + k.reachUp[i];
    if(work > vsfm::kMostWidening) return false;
#ifdef __EMSCRIPTEN__
#ifdef VMOD_WEB_HELPERS
    // A long rotating word can be the only job in a frame. Partition
    // its output rows, keeping the pen radius of neighbouring input on
    // both sides. The owner computed reach over the whole shape, so a
    // strip never invents an edge at a split. An outer word job already
    // owns the pool and will just run the ordinary single-worker union.
    if(work>=65536 && ry<=64 && nr>=256 && n<=262144)
    {
        const int parts = min(vsfm::WebWorkers().Capacity(),
                              min(int(work/20000),nr/max(64,ry*3)));
        if(parts > 1)
        {
            struct Slice
            {
                const WidenSpan* p;
                size_t n;
                bool empty() const { return !n; }
                size_t size() const { return n; }
                const WidenSpan& front() const { return p[0]; }
                const WidenSpan& back() const { return p[n-1]; }
                const WidenSpan& operator[](size_t i) const { return p[i]; }
            };
            if(k.rows.size() < (size_t)parts) k.rows.resize(parts);
            // Capture the owner's arrays. Only the bitmap is thread-local.
            auto* rows = k.rows.data();
            const size_t* at = k.at.data();
            const int* up = k.reachUp.data();
            const int* down = k.reachDown.data();
            bool ok[VMOD_WEB_HELPERS+1] = {};
            vsfm::WebWorkers().For(parts,[&](int i) {
                int a = nr*i/parts, b = nr*(i+1)/parts;
                if(coverage)
                {
                    if(i) a -= (unsigned(r0+a)+coverage->dy)&7;
                    if(i+1<parts) b -= (unsigned(r0+b)+coverage->dy)&7;
                }
                const size_t start = at[max(0,a-ry)], end = at[min(nr,b+ry)];
                rows[i].clear();
                ok[i] = end == start ||
                    vsfm::WidenBits::Scratch().Draw(rows[i],Slice{src.data()+start,end-start},w,ry,up+start,down+start,work,
                               r0+a-(i ? 0 : ry),r0+b+(i+1==parts ? ry : 0),coverage);
            });
            if(coverage)
            {
                for(int i=0;i<parts;++i) if(!ok[i]) return false;
                return true;
            }
            size_t total = 0;
            for(int i=0; i<parts && ok[i]; ++i)
            {
                total += rows[i].size();
                if(i+1 != parts) continue;
                dst.reserve(dst.size()+total);
                for(int j=0; j<parts; ++j) dst.insert(dst.end(),rows[j].begin(),rows[j].end());
                return true;
            }
        }
    }
#endif
    if(coverage) return dense.Draw(dst,src,w,ry,k.reachUp.data(),k.reachDown.data(),work,0,UINT64_MAX,coverage);
    if(dense.Draw(dst, src, w, ry, k.reachUp.data(), k.reachDown.data(), work)) return true;
#endif
    // Large animated outlines spend most of the frame inserting spans.
    // Partition by destination row, so no two threads ever merge into the
    // same vector. Each band also reads the radius-sized halo of input rows.
    // The original work guard and reach tests above still apply. Keep the
    // streaming ring below for small glyphs and unbounded scratch sizes.
    const int count = nr + 2*ry;
    if(work >= 65536 && work <= 8000000 && n <= 262144 && ry <= 512 &&
       count >= 256 && count <= 16384 && vsfm::CpuCount() > 1)
    {
        if(k.rows.size() < (size_t)count) k.rows.resize(count);
        // Capture the caller's storage, never a helper's thread_local k.
        auto* rows = k.rows.data();
        const size_t* at = k.at.data();
        const int* up = k.reachUp.data();
        const int* down = k.reachDown.data();
        const int bands = min(count / 64, min(48, (int)(work / 16384)));
        // Allocate on the calling thread. Under a tight job memory limit a
        // worker may lack even the space needed to handle an allocation
        // failure. Retry only the bands which outgrow their rows.
        const size_t room = min((size_t)64, 8 + 2*n/nr);
        for(int y=0; y<count; ++y) rows[y].reserve(room);
        bool retry[48] = {};
        auto fill = [&](int b, auto grow) {
            constexpr bool canGrow = decltype(grow)::value;
            const int lo = count*b/bands, hi = count*(b+1)/bands;
            for(int y=lo; y<hi; y++) rows[y].clear();
            const int last = min(nr, hi);
            for(int r=max(0, lo-2*ry); r<last; r++)
            {
                const int y = r + ry;
                const bool centre = y >= lo && y < hi;
                const int d0 = max(1, lo-y), u0 = max(1, y-hi+1);
                for(size_t i=at[r]; i<at[r+1]; i++)
                {
                    const WidenSpan& s = src[i];
                    if(centre && !WidenAdd<canGrow>(rows[y], WidenSpan(s.first-w[0], s.second+w[0]))) return false;
                    const int dn = min(down[i], hi-y-1), un = min(up[i], y-lo);
                    for(int d=d0; d<=dn; d++)
                    {
                        const unsigned __int64 o = (unsigned __int64)d << 32;
                        if(!WidenAdd<canGrow>(rows[y+d], WidenSpan(s.first+o-w[d], s.second+o+w[d]))) return false;
                    }
                    for(int d=u0; d<=un; d++)
                    {
                        const unsigned __int64 o = (unsigned __int64)d << 32;
                        if(!WidenAdd<canGrow>(rows[y-d], WidenSpan(s.first-o-w[d], s.second-o+w[d]))) return false;
                    }
                }
            }
            return true;
        };
        vsfm::ParallelFor(bands, [&](int b) { retry[b] = !fill(b, std::false_type()); });
        for(int b=0; b<bands; ++b)
            if(retry[b]) fill(b, std::true_type());
        size_t extra = 0;
        for(int y=0; y<count; y++) extra += rows[y].size();
        dst.reserve(dst.size()+extra);
        for(int y=0; y<count; y++) dst.insert(dst.end(), rows[y].begin(), rows[y].end());
        return true;
    }
    // row r (from r0) of the widened outline, r from -ry, is made in k.rows[(r + ry) % P]
    const int P = 2 * ry + 1;
    if(k.rows.size() < (size_t)P) k.rows.resize(P);
    for(int i = 0; i < P; i++) k.rows[i].clear();
    auto row = [&](int r) -> std::vector<WidenSpan>& { return k.rows[(size_t)((r + ry) % P)]; };
    auto done = [&](int r)
    {
        std::vector<WidenSpan>& u = row(r);
        dst.insert(dst.end(), u.begin(), u.end());
        u.clear();
    };
    dst.reserve(dst.size() + n + 2 * (size_t)ry);
    for(int r = 0; r < nr; r++)
    {
        for(size_t i = k.at[r]; i < k.at[r + 1]; i++)
        {
            const WidenSpan& s = src[i];
            WidenAdd(row(r), WidenSpan(s.first - w[0], s.second + w[0]));
            for(int d = 1; d <= k.reachDown[i]; d++)
            {
                const unsigned __int64 o = (unsigned __int64)d << 32;
                WidenAdd(row(r + d), WidenSpan(s.first + o - w[d], s.second + o + w[d]));
            }
            for(int d = 1; d <= k.reachUp[i]; d++)
            {
                const unsigned __int64 o = (unsigned __int64)d << 32;
                WidenAdd(row(r - d), WidenSpan(s.first - o - w[d], s.second - o + w[d]));
            }
        }
        // no row after this one reaches row r - ry
        done(r - ry);
    }
    for(int r = nr - ry; r < nr + ry; r++) done(r);
    return true;
}

// Same rounding as the per-row span merger, shared by both
// first-paint coverage and materialized outlines.
static void PenWidths(int* w, int rx, int ry)
{
    for(int y=0; y<=ry; ++y)
        w[y]=int(0.5 + sqrt(float(ry*ry-y*y))*float(rx)/float(ry));
}

bool Rasterizer::CreateWidenedRegion(int rx, int ry)
{
#ifdef __EMSCRIPTEN__
    const bool direct = mWebMask.pending;
    mWebMask.Reset();
#endif
    if(rx < 0) rx = 0;
    if(ry < 0) ry = 0;
    rx = min(rx, 8 * vsfm::kMostBorder);
    ry = min(ry, 8 * vsfm::kMostBorder);

    mWideBorder = max(rx, ry);

    // a bitmap too big to be drawn is not worked out
    if((mWidth + 2.0 * mWideBorder) * (mHeight + 2.0 * mWideBorder) > 64 * vsfm::kMostPixels)
    {
        mOutline.clear();
        mWideBorder = 0;
        mWidth = mHeight = 0;
        return true;
    }

    if(ry > 0)
    {
        static thread_local vsfm::WidenMemo<tSpanBuffer> memo;
        bool admit = false;
        if(memo.Find(mOutline,rx,ry,mWideOutline,admit))
        {
#ifdef __EMSCRIPTEN__
            mWebMask.shape = memo.Identity();
#endif
            return true;
        }

#ifdef __EMSCRIPTEN__
        // Keep the normal cache admission rule for repeated paths. Only
        // a fresh dense outline can skip the intermediate span list.
        if(direct && !admit && mOutline.size()>=2048 && mOutline.size()<=262144 &&
           rx>0 && rx<=120 && ry<=64 && mWideOutline.empty() && mInnerOutlines.empty() &&
           !mKeepSharp && mMotionOn==Still && mLensR<.5f)
        {
            mWebMask.rx=rx;
            mWebMask.ry=ry;
            mWebMask.pending=true;
            return true;
        }
#endif
        // the pen's half width d rows from its middle, as the merges one row at a time had it
        static thread_local std::vector<int> w;
        w.resize(ry + 1);
        PenWidths(w.data(),rx,ry);
        if(!WidenRows(mWideOutline, mOutline, w.data(), ry))
        {
            // not drawn, as one too big
            mOutline.clear();
            mWideOutline.clear();
            mWideBorder = 0;
            mWidth = mHeight = 0;
            return true;
        }
        if(admit) memo.Keep(mOutline,rx,ry,mWideOutline);
    }
    else if(ry == 0 && rx > 0)
    {
        // There are artifacts if we don't make at least two overlaps of the line, even at same Y coord
        _OverlapRegion(mWideOutline, mOutline, rx, 0);
        _OverlapRegion(mWideOutline, mOutline, rx, 0);
    }

    return true;
}

#ifdef _VSMOD
bool Rasterizer::CreateBorderRegions(const MOD_BORDERS& b, double x, double y, double scale)
{
    // Always widen the same glyph, not the previous ring. Rounded radii are cumulative.
    mInnerOutlines.resize(b.count);
    const double unit = max(b.scaleX,b.scaleY)*scale/8;
    for(int i=0; i<b.count; ++i) mInnerSoft[i] = min(192.,b.softness[i]*unit);
    double extra = b.total();
    for(int i = 0; i < b.count; i++)
    {
        const int rx = vsfm::ToInt(x - extra * b.scaleX * scale + 0.5);
        const int ry = vsfm::ToInt(y - extra * b.scaleY * scale + 0.5);
        if(!CreateWidenedRegion(rx, ry)) return false;
        if(!mWidth || !mHeight) return true;
        mInnerOutlines[i].swap(mWideOutline);
        extra -= b.rings[i].width;
    }
    return CreateWidenedRegion(vsfm::ToInt(x + 0.5), vsfm::ToInt(y + 0.5));
}
#endif

void Rasterizer::DeleteOutlines()
{
#ifdef __EMSCRIPTEN__
    mWebMask.Reset();
#endif
#ifdef _VSMOD
    mInnerOutlines.clear();
#endif
    mWideOutline.clear();
    mOutline.clear();
}

#ifdef _VSMOD
// Straight edges longer than step (path units) get points along them, so that a transform which bends lines (a fisheye
// lens) bends them too; a figure's closing edge as well, which ScanConvert draws whether the figure says so or not.
void Rasterizer::SubdividePath(int step)
{
    if(mPathPoints < 2 || step <= 0) return;
    // the points added, at most a million in all: a drawing whose edges are longer than that takes them further apart
    // (its edges reach far beyond the frame)
    const double kMostAdded = 1 << 20;
    double length = 0;
    for(size_t i = 1; i < mPathPoints; i++)
    {
        const double dx = (double)mpPathPoints[i].x - mpPathPoints[i - 1].x, dy = (double)mpPathPoints[i].y - mpPathPoints[i - 1].y;
        length += sqrt(dx * dx + dy * dy);
    }
    // each figure's closing edge is no longer than the way round it: twice the length is enough for all
    const double apart = (std::max)((double)step, 2 * length / kMostAdded);
    std::vector<BYTE> t;
    std::vector<POINT> p;
    t.reserve(mPathPoints * 2);
    p.reserve(mPathPoints * 2);
    auto split = [&](POINT a, POINT b)
    {
        const double dx = (double)b.x - a.x, dy = (double)b.y - a.y;
        const int k = (int)(sqrt(dx * dx + dy * dy) / apart);
#ifdef VMOD_PORTABLE
        // The Windows release hoists this reciprocal. A division per point
        // can round to the opposite side of the subsequent LONG truncation.
        const double stepFraction = 1.0 / (k + 1);
#endif
        for(int i = 1; i <= k; i++)
        {
#ifdef VMOD_PORTABLE
            const double f = (double)i * stepFraction;
#else
            const double f = (double)i / (k + 1);
#endif
            POINT q = {(LONG)(a.x + dx * f), (LONG)(a.y + dy * f)};
            t.push_back(PT_LINETO);
            p.push_back(q);
        }
    };
    // a figure: from a PT_MOVETO to the next; one with B-splines closes itself
    for(size_t s = 0; s < mPathPoints; )
    {
        size_t e = s + 1;
        while(e < mPathPoints && (mpPathTypes[e] & ~PT_CLOSEFIGURE) != PT_MOVETO) e++;
        const bool startsAt = (mpPathTypes[s] & ~PT_CLOSEFIGURE) == PT_MOVETO;
        bool spline = false;
        for(size_t i = s; i < e; i++)
        {
            const BYTE base = mpPathTypes[i] & ~PT_CLOSEFIGURE;
            spline |= base == PT_BSPLINETO || base == PT_BSPLINEPATCHTO;
            if(base == PT_LINETO && !p.empty()) split(p.back(), mpPathPoints[i]);
            t.push_back(mpPathTypes[i]);
            p.push_back(mpPathPoints[i]);
        }
        if(startsAt && !spline && e - s > 1)
        {
            const POINT a = mpPathPoints[e - 1], b = mpPathPoints[s];
            const size_t before = t.size();
            split(a, b);
            if(t.size() > before && (t[before - 1] & PT_CLOSEFIGURE))
            {
                t[before - 1] &= ~PT_CLOSEFIGURE;
                t.back() |= PT_CLOSEFIGURE;
            }
        }
        s = e;
    }
    if(t.size() == mPathPoints) return;
    BYTE* nt = (BYTE*)malloc(t.size());
    POINT* np = (POINT*)malloc(sizeof(POINT) * p.size());
    if(!nt || !np)
    {
        free(nt);
        free(np);
        return;
    }
    memcpy(nt, t.data(), t.size());
    memcpy(np, p.data(), sizeof(POINT) * p.size());
    free(mpPathTypes);
    free(mpPathPoints);
    mpPathTypes = nt;
    mpPathPoints = np;
    mPathPoints = t.size();
}

// \shutter: the word's move at time tau (frames from the frame's time) at a point x, y of its path, in pixels
static inline void MoveAt(const float mo[2][6], double tau, double x, double y, double& dx, double& dy)
{
    const float* f = tau < 0 ? mo[0] : mo[1];
    const double k = fabs(tau);
    dx = k * (f[0] + f[1] * x + f[2] * y);
    dy = k * (f[3] + f[4] * x + f[5] * y);
}

// \shutter: how far the word's coverage may move while the shutter is open, in pixels, to the left, up, right and
// down (to widen the overlay on those sides only); the move is affine, so the box's corners go furthest
double Rasterizer::MotionReach(int reach[4]) const
{
    const double b = mWideBorder / 8.0;
    const double xs[2] = {mPathOffsetX / 8.0 - b, (mPathOffsetX + mWidth) / 8.0 + b};
    const double ys[2] = {mPathOffsetY / 8.0 - b, (mPathOffsetY + mHeight) / 8.0 + b};
    double l = 0, u = 0, r = 0, d = 0;
    for(int i = 0; i < 2; i++)
        for(int j = 0; j < 2; j++)
            for(int e = 0; e < 2; e++)
            {
                double dx, dy;
                MoveAt(mMo, e ? mSh1 : mSh0, xs[i], ys[j], dx, dy);
                l = max(l, -dx); r = max(r, dx); u = max(u, -dy); d = max(d, dy);
            }
    const double s[4] = {l, u, r, d};
    double most = 0;
    for(int k = 0; k < 4; k++)
    {
        reach[k] = s[k] > 0 ? (int)ceil(min(s[k], 2000.0)) + 1 : 0;
        most = max(most, s[k]);
    }
    return min(most, 2000.0);
}

#include "MotionRows.inl"

// CPU and Vulkan use the same original, padded overlay corners.
int Rasterizer::MotionSamples() const
{
    double way = 0;
    for(int cy = 0; cy < 2; cy++)
        for(int cx = 0; cx < 2; cx++)
        {
            const double x = (8.0 * (cx ? mOverlayWidth - 1 : 0) + 4 + mOffsetX) / 8, y = (8.0 * (cy ? mOverlayHeight - 1 : 0) + 4 + mOffsetY) / 8;
            double ax, ay, bx, by;
            MoveAt(mMo, mSh0, x, y, ax, ay);
            MoveAt(mMo, mSh1, x, y, bx, by);
            const double l = mSh0 < 0 && mSh1 > 0 ? sqrt(ax * ax + ay * ay) + sqrt(bx * bx + by * by)
                                                  : sqrt((bx - ax) * (bx - ax) + (by - ay) * (by - ay));
            way = max(way, l);
        }
    return way < 0.25 ? 0 : max(2, min(64, (int)ceil(way) + 1));
}

// the steps for w x h pixels that lie on the overlay from column x0 and row y0 on
bool Rasterizer::MotionPlan(int w, int h, int x0, int y0, MotionSteps& s, bool bands) const
{
    if(!mMotionOn || w <= 0 || h <= 0) return false;
    const int K = s.K = MotionSamples();
    if(!K) return false;
    // The release build hoists the reciprocal. Keep that operation order
    // explicit for the compute shader, including samples near half a byte.
    const double inv = 1. / K;
    for(int j = 0; j < K; j++) s.taus[j] = mSh0 + (mSh1 - mSh0) * (j + 0.5) * inv;
    // the move is affine in the pixel's place, so at most as far as at a corner (and across a pixel more: a step's
    // four pixels)
    double reach = 0, reachX = 0;
    for(int cy = 0; cy < 2; cy++)
        for(int cx = 0; cx < 2; cx++)
        {
            const double X = (8.0 * (x0 + (cx ? w - 1 : 0)) + 4 + mOffsetX) / 8, Y = (8.0 * (y0 + (cy ? h - 1 : 0)) + 4 + mOffsetY) / 8;
            const double px = mMo[0][0] + mMo[0][1] * X + mMo[0][2] * Y, nx = mMo[1][0] + mMo[1][1] * X + mMo[1][2] * Y;
            const double py = mMo[0][3] + mMo[0][4] * X + mMo[0][5] * Y, ny = mMo[1][3] + mMo[1][4] * X + mMo[1][5] * Y;
            for(int j = 0; j < K; j++)
            {
                reach = max(reach, fabs(s.taus[j] < 0 ? -s.taus[j] * py : s.taus[j] * ny));
                reachX = max(reachX, fabs(s.taus[j] < 0 ? -s.taus[j] * px : s.taus[j] * nx));
            }
        }
    s.R = (int)min(ceil(reach) + 2, (double)h);
    s.RX = (int)min(ceil(reachX) + 3, (double)w);
    // A stamp writes a single band and never consults the per-step
    // vertical bounds used to partition a large overlay.
    if(!bands) return true;
    const double cx = (8.0 * x0 + 4.0 + mOffsetX) / 8, cy = (8.0 * y0 + 4.0 + mOffsetY) / 8;
    for(int j = 0; j < K; j++)
    {
        s.dyLo[j] = 1e30;
        s.dyHi[j] = -1e30;
        const double tau = s.taus[j], t = tau < 0 ? -tau : tau;
        const float* m = mMo[tau < 0 ? 0 : 1];
        for(int qy = 0; qy < 2; qy++)
            for(int qx = 0; qx < 2; qx++)
            {
                const double dy = t * (m[3] + m[4] * ((qx ? w - 1 : 0) + cx) + m[5] * ((qy ? h - 1 : 0) + cy));
                s.dyLo[j] = min(s.dyLo[j], dy);
                s.dyHi[j] = max(s.dyHi[j], dy);
            }
    }
    return true;
}

#ifdef _M_X64
// Round the horizontal and vertical products in the same order as MotionRow_AVX2.
#pragma float_control(precise, on, push)
// One step of uniform translation. As in MotionRow_AVX2, each lane
// gets the right-hand share of its left neighbour before it is added
// to the band. Shifting before the vertical multiply lets both rows
// share one permute, including the carry between groups of eight.
template<class T>
static void TranslateRow_AVX2(const T* src, int width, float* a, float* b,
                              float weight, float x, float y)
{
    const __m256 scale = _mm256_set1_ps(weight);
    const __m256 fx = _mm256_set1_ps(x), gx = _mm256_set1_ps(1 - x);
    const __m256 fy = _mm256_set1_ps(y), gy = _mm256_set1_ps(1 - y);
    const __m256i rot = _mm256_setr_epi32(7,0,1,2,3,4,5,6);
    __m256 carry = _mm256_setzero_ps();
    // The input copy has eight spare elements. The band's right
    // guard has room for a last carry even after a full group.
    for(int i = 0; i <= width; i += 8)
    {
        __m256 v;
        if(std::is_same<T, byte>::value && width-i >= 8)
            v = _mm256_cvtepi32_ps(_mm256_cvtepu8_epi32(_mm_loadl_epi64((const __m128i*)(src+i))));
        else Eight(src+i, width-i, v);
        v = _mm256_mul_ps(v,scale);
        const __m256 l = _mm256_mul_ps(v,gx);
        const __m256 u = _mm256_permutevar8x32_ps(_mm256_mul_ps(v,fx),rot);
        const __m256 r = _mm256_blend_ps(u,carry,1);
        carry = u;
        if(a)
        {
            const __m256 t = _mm256_add_ps(_mm256_mul_ps(l,gy),_mm256_mul_ps(r,gy));
            _mm256_storeu_ps(a+i,_mm256_add_ps(_mm256_loadu_ps(a+i),t));
        }
        if(b)
        {
            const __m256 t = _mm256_add_ps(_mm256_mul_ps(l,fy),_mm256_mul_ps(r,fy));
            _mm256_storeu_ps(b+i,_mm256_add_ps(_mm256_loadu_ps(b+i),t));
        }
    }
}
#pragma float_control(pop)
#endif

// \shutter: motion blur of one plane of w x h pixels: every pixel becomes the mean of what passes over it while the
// shutter is open (followed back along the move at the pixel), one sample per pixel of the longest way. Each pixel
// that holds something is spread along its way in K steps, a K-th of it onto the four pixels about each step: the
// card's box, widened by the way, is mostly empty, and only what is covered costs anything. Bands of rows go to several
// threads, each band taking what lands in its own rows from the rows that can reach it, in the same order as one thread
// would (so the sums are the same to the bit); with AVX2 a step at a time, eight pixels at once (see MotionRow_AVX2),
// the sums in another order.
// The plane is read from a copy of its covered pixels, src (row y from first[y] to last[y]; the rest of the copy is
// never read, but for eight more behind the last), so that every band can write its own rows as soon as it is done, by
// put(band, first column, last column). A band sums what lands in its rows in a buffer of its own, over the columns the
// covered pixels in reach can move to; the rows and columns nothing reaches stay as they are (0: nothing there is
// covered)
template<class T, class Put>
void Rasterizer::SpreadPlane(const MotionSteps& s, const T* src, const std::vector<int>& first, const std::vector<int>& last,
                             int w, int h, int left, int top, const Put& put) const
{
    const int K = s.K, R = s.R, RX = s.RX;
    const float wk = 1.0f / K;
#ifdef VMOD_SIMDE
    // Use the same eight-pixel motion accumulation order as Windows.
    // SIMDe lowers the intrinsics to the host's vector operations.
    const bool avx2 = true;
#else
    const bool avx2 = vsfm::HasAVX2();
#endif
    const double cx = (8.0 * left + 4.0 + mOffsetX) / 8, cy = (8.0 * top + 4.0 + mOffsetY) / 8;
    if(avx2)
    {
#ifdef VMOD_EXTERNAL_STAMP
        // Small overlays can still have dozens of shutter samples.
        // Split them more finely while limiting overlap to 2 * R.
        constexpr int minRows = 12;
#else
        constexpr int minRows = 32;
#endif
        vsfm::ParallelRows(h, w * K / 4 + 1, [&](int d0, int d1)
        {
            const int s0 = max(0, d0 - R), s1 = min(h, d1 + R);
            int lo = w, hi = 0;
            for(int sy = s0; sy < s1; sy++)
                if(first[sy] < last[sy]) { lo = min(lo, first[sy]); hi = max(hi, last[sy]); }
            if(lo >= hi) return;
            MotionBand b;
            b.xb0 = lo - RX - 1;
            b.cwp = hi + RX + 9 - b.xb0;
            b.d0 = d0;
            b.d1 = d1;
            b.acc = (float*)vsfm::BigAlloc(sizeof(float) * (d1 - d0) * b.cwp);
            if(!b.acc) return;
            const vsfm::BigHeld heldAcc = { b.acc };
            std::fill(b.acc, b.acc + (size_t)(d1 - d0) * b.cwp, 0.0f);
            for(int j = 0; j < K; j++)
            {
                const double tau = s.taus[j], t = tau < 0 ? -tau : tau;
                const float* m = mMo[tau < 0 ? 0 : 1];
                // the rows that can land in the band at this step: y + dy from d0 - 1 to d1
                const int ya = max(s0, (int)floor(d0 - 1 - s.dyHi[j]) - 1), yb = min(s1, (int)ceil(d1 - s.dyLo[j]) + 1);
#ifdef _M_X64
                if(!m[1] && !m[2] && !m[4] && !m[5])
                {
                    const float x = (float)(t*m[0]), y = (float)(t*m[3]);
                    const float dx = floorf(x), dy = floorf(y);
                    // The band's reach may have been clamped to the image.
                    // Only use the fast path if all nine columns fit.
                    if(fabsf(dx) <= min(RX,1<<24) && fabsf(dy) <= min(R,1<<24))
                    {
                        const int ix = (int)dx, iy = (int)dy;
                        for(int sy = max(ya,d0-1-iy); sy < min(yb,d1-iy); ++sy)
                        {
                            const int left = first[sy], width = last[sy]-left;
                            if(width <= 0) continue;
                            const int dst = sy+iy, pos = left+ix-b.xb0;
                            float* const a = dst<d0 ? nullptr : b.acc+(size_t)(dst-d0)*b.cwp+pos;
                            float* const z = dst+1>=d1 ? nullptr : b.acc+(size_t)(dst+1-d0)*b.cwp+pos;
                            TranslateRow_AVX2(src+(size_t)sy*w+left,width,a,z,wk,x-dx,y-dy);
                        }
                        continue;
                    }
                }
#endif
                for(int sy = ya; sy < yb; sy++)
                {
                    if(first[sy] >= last[sy]) continue;
                    const double Y = sy + cy;
                    MotionRow_AVX2(b, src + (size_t)sy * w, first[sy], last[sy], sy,
                                   t * (m[0] + m[1] * cx + m[2] * Y), t * m[1], t * (m[3] + m[4] * cx + m[5] * Y), t * m[4], wk);
                }
            }
            put(b, max(0, b.xb0), min(w, b.xb0 + b.cwp));
        }, max(minRows, 2 * R));
        return;
    }
    vsfm::ParallelRows(h, w * K / 4 + 1, [&](int d0, int d1)
    {
        const int s0 = max(0, d0 - R), s1 = min(h, d1 + R);
        int lo = w, hi = 0;
        for(int sy = s0; sy < s1; sy++)
            if(first[sy] < last[sy]) { lo = min(lo, first[sy]); hi = max(hi, last[sy]); }
        if(lo >= hi) return;
        const int c0 = max(0, lo - RX), c1 = min(w, hi + RX), cw = c1 - c0;
        float* const acc = (float*)vsfm::BigAlloc(sizeof(float) * (d1 - d0) * cw);
        if(!acc) return;
        const vsfm::BigHeld heldAcc = { acc };
        std::fill(acc, acc + (size_t)(d1 - d0) * cw, 0.0f);
        for(int sy = s0; sy < s1; sy++)
        {
            const double Y = (8.0 * (top + sy) + 4 + mOffsetY) / 8;
            const T* row = src + (size_t)sy * w;
            for(int sx = first[sy], ex = last[sy]; sx < ex; sx++)
            {
                const T c = row[sx];
                if(!c) continue;
                const double X = (8.0 * (left + sx) + 4 + mOffsetX) / 8;
                const double px = mMo[0][0] + mMo[0][1] * X + mMo[0][2] * Y, py = mMo[0][3] + mMo[0][4] * X + mMo[0][5] * Y;
                const double nx = mMo[1][0] + mMo[1][1] * X + mMo[1][2] * Y, ny = mMo[1][3] + mMo[1][4] * X + mMo[1][5] * Y;
                const float v = c * wk;
                for(int j = 0; j < K; j++)
                {
                    const double tau = s.taus[j];
                    const double ox = sx + (tau < 0 ? -tau * px : tau * nx), oy = sy + (tau < 0 ? -tau * py : tau * ny);
                    const int x0 = (int)floor(ox), y0 = (int)floor(oy);
                    if(x0 < -1 || y0 < -1 || x0 >= w || y0 >= h) continue;
                    if(y0 + 1 < d0 || y0 >= d1) continue;
                    const float fx = (float)(ox - x0), fy = (float)(oy - y0);
                    // x0 and x0 + 1 are within c0 .. c1 by RX
                    if(y0 >= d0)
                    {
                        float* a = acc + (size_t)(y0 - d0) * cw;
                        if(x0 >= 0) a[x0 - c0] += v * (1 - fx) * (1 - fy);
                        if(x0 + 1 < w) a[x0 + 1 - c0] += v * fx * (1 - fy);
                    }
                    if(y0 + 1 < d1)
                    {
                        float* a = acc + (size_t)(y0 + 1 - d0) * cw;
                        if(x0 >= 0) a[x0 - c0] += v * (1 - fx) * fy;
                        if(x0 + 1 < w) a[x0 + 1 - c0] += v * fx * fy;
                    }
                }
            }
        }
        const MotionBand b = { acc, cw, c0, d0, d1 };
        put(b, c0, c1);
    }, max(16, 2 * R));
}

// Uniform translation along one axis. Integrate the linearly reconstructed
// coverage between the shutter endpoints. Each endpoint touches two fractional
// pixels and a prefix sum, even for a trail hundreds of pixels long.
static void AxisExposure(byte* pixels, unsigned short* fine, int plane, int w, int h,
                         bool vertical, double lo, double hi)
{
    struct Edge
    {
        int k;
        double a, b;
        explicit Edge(double pos) : k((int)floor(pos))
        {
            const double f = pos - k;
            b = .5 * f * f;
            a = .5 + f - b;
        }
        double at(const int* sums, int x, int n) const
        {
            const int i = x + k;
            if(i < -1) return 0;
            if(i >= n) return sums[n];
            // One zero on either side, including the triangular tails.
            return sums[i] + a * (sums[i+1] - sums[i]) + b * (sums[i+2] - sums[i+1]);
        }
    };
    const Edge left(-hi), right(-lo);
    const double scale = 1. / (hi - lo);
    const int n = vertical ? h : w, step = vertical ? w : 1;
    vsfm::ParallelRows(vertical ? w : h, n, [&](int first, int end)
    {
        static thread_local std::vector<int> work;
        work.resize(n + 3);
        int* sums = work.data() + 1;
        sums[-1] = sums[0] = 0;
        for(int row = first; row < end; row++)
        {
            const int start = vertical ? row : row * w;
            for(int x = 0, i = start; x < n; x++, i += step)
                sums[x+1] = sums[x] + pixels[2*i + plane];
            sums[n+1] = sums[n];
            if(!sums[n]) continue;
            for(int x = 0, i = start; x < n; x++, i += step)
            {
                const double v = (right.at(sums, x, n) - left.at(sums, x, n)) * scale;
                pixels[2*i + plane] = (byte)(v + .5);
                if(fine) fine[i] = (unsigned short)(v * vsfm::kFineUnit + .5);
            }
        }
    }, 32, 65536);
}

// A small particle needs neither a band queue nor separate scratch allocations.
// Compute the bilinear taps once per shutter step, shared by all covered pixels.
static void ParticleExposure(byte* pixels, unsigned short* fine, int plane, int w, int h,
                             double ax, double ay, double bx, double by, double length)
{
    const int n = w * h;
    float sum[1024];
    memset(sum, 0, sizeof(float) * n);
    const int steps = min(64, (int)ceil(length) + 1);
    struct Tap { int offset; float a, b, c, d; } taps[64];
    int xlo = 0, ylo = 0, xhi = 0, yhi = 0;
    const double inv = 1. / steps;
    for(int j = 0; j < steps; ++j)
    {
        const double t = (j + .5) * inv;
        const double x = ax + (bx - ax) * t, y = ay + (by - ay) * t;
        const int ix = (int)floor(x), iy = (int)floor(y);
        xlo = min(xlo, ix); ylo = min(ylo, iy);
        xhi = max(xhi, ix + 1); yhi = max(yhi, iy + 1);
        const float u = (float)(x - ix), v = (float)(y - iy);
        taps[j] = { iy*w + ix, (1-u)*(1-v), u*(1-v), (1-u)*v, u*v };
    }
    // MotionReach reserves a guard pixel past both extrema of the path.
    const float scale = 1.f / steps;
    for(int y = -ylo; y < h - yhi; y++)
        for(int x = -xlo; x < w - xhi; x++)
        {
            const int i = y*w + x;
            if(!pixels[2*i + plane]) continue;
            const float v = pixels[2*i + plane] * scale;
            for(int j = 0; j < steps; ++j)
            {
                const Tap& tap = taps[j];
                float* p = sum + (i + tap.offset);
                p[0] += v*tap.a; p[1] += v*tap.b;
                p[w] += v*tap.c; p[w+1] += v*tap.d;
            }
        }
    for(int i = 0; i < n; i++) pixels[2*i + plane] = (byte)(sum[i] + .5f);
    if(fine) FineRow(sum, fine, n);
}

// A straight translation is independent of the pixel's position. The
// general shutter still handles affine fields and patterns moving with a word.
bool Rasterizer::FlatExposure(byte* pixels, unsigned short* const precision[2], bool wide) const
{
    const int w = mOverlayWidth, h = mOverlayHeight;
    if(mKeepSharp != 2 &&
       !mMo[1][1] && !mMo[1][2] && !mMo[1][4] && !mMo[1][5] &&
       (mSh0 >= 0 || mSh1 <= 0 || (mMo[0][0] == -mMo[1][0] && mMo[0][3] == -mMo[1][3])))
    {
        double ax, ay, bx, by;
        MoveAt(mMo, mSh0, 0, 0, ax, ay);
        MoveAt(mMo, mSh1, 0, 0, bx, by);
        const double length = hypot(bx - ax, by - ay);
        if(length < .25) return true;
        const bool vertical = ax == 0 && bx == 0;
        const bool axis = (vertical || (ay == 0 && by == 0)) && max(w, h) <= 32768;
        if(axis || w*h <= 1024)
        {
            for(int k = 0; k < (wide ? 2 : 1); ++k)
            {
                if(axis)
                {
                    const double a = vertical ? ay : ax, b = vertical ? by : bx;
                    AxisExposure(pixels, precision[k], k, w, h, vertical, min(a,b), max(a,b));
                }
                else ParticleExposure(pixels, precision[k], k, w, h, ax, ay, bx, by, length);
            }
            return true;
        }
    }
    return false;
}

// \shutter: motion blur of the overlay, its body and its border coverage alike
void Rasterizer::MotionBlur(byte* pixels, unsigned short* const precision[2])
{
    if(mMotionOn == FlatMotion && FlatExposure(pixels,precision,!mWideOutline.empty())) return;
    const int w = mOverlayWidth, h = mOverlayHeight;
    MotionSteps s;
    if(!MotionPlan(w, h, 0, 0, s)) return;
    SpreadOverlay(pixels,precision,s,!mWideOutline.empty());
}

void Rasterizer::SpreadOverlay(byte* pixels, unsigned short* const precision[2], const MotionSteps& s, bool wide)
{
    const int w = mOverlayWidth, h = mOverlayHeight;
    // (and eight bytes more: AVX2 reads a row eight bytes at a time)
    byte* const src = (byte*)vsfm::BigAlloc((size_t)w * h + 8);
    if(!src) return;
    const vsfm::BigHeld held = { src };
    const bool avx2 = vsfm::HasAVX2();
    std::vector<int> first(h), last(h);
    for(int plane = 0; plane < 2; plane++)
    {
        if(plane == 1 && !wide) break;
        vsfm::ParallelRows(h, w / 4 + 1, [&](int r0, int r1)
        {
            for(int y = r0; y < r1; y++)
            {
                const byte* row = pixels + 2 * (size_t)y * w;
                const int a = FirstCovered(row, plane, 0, w), b = a < w ? EndCovered(row, plane, a, w) : a;
                first[y] = a;
                last[y] = b;
                byte* o = src + (size_t)y * w;
                for(int x = a; x < b; x++) o[x] = row[2 * x + plane];
            }
        });
        SpreadPlane(s, src, first, last, w, h, 0, 0, [&](const MotionBand& b, int x0, int x1)
        {
            MotionWrite(b, pixels, precision[plane], w, plane, x0, x1, avx2);
        });
    }
}

void Rasterizer::MotionStamp(bool wide, const RECT& ink)
{
    const int w = mOverlayWidth, h = mOverlayHeight;
    MotionSteps s;
    // SIMDe uses the same eight-lane arithmetic in SpreadPlane.
#ifdef __wasm_simd128__
    const bool singleBand = w <= kStampSide && h <= kStampSide;
#else
    const bool singleBand = w <= kStampSide && h <= kStampSide && vsfm::HasAVX2();
#endif
    if(!MotionPlan(w,h,0,0,s,!singleBand)) return;
    if(singleBand)
    {
        SpreadStamp(s,ink,0);
        if(wide) SpreadStamp(s,ink,1);
    }
    else SpreadOverlay(mpOverlayBuffer,mpFine,s,wide);
}

// The per-particle shutter runs on both sharp planes. As in Rasterize,
// Gaussian blur is applied afterwards to the outline, or to the body
// of a drawing without an outline.
bool Rasterizer::BlurAfterMotion(bool wide, double blurX, double blurY)
{
    const double sigma = max(blurX,blurY);
    if(sigma <= 0) return true;
    const int w = mOverlayWidth, h = mOverlayHeight, plane = wide ? 1 : 0;
    struct Scratch
    {
        double sigma = -1;
        std::unique_ptr<GaussianKernel> kernel;
        std::vector<int> from, to;
    };
    static thread_local Scratch tmp;
    if(tmp.sigma != sigma)
    {
        tmp.kernel.reset(new GaussianKernel(sigma));
        tmp.sigma = sigma;
    }
    const auto& filter = *tmp.kernel;
    if(w < filter.width || h < filter.width) return true;
    const int direction = !blurX ? 2 : !blurY ? 1 : 0;
    // One short vector already covers the row. Do not scan the entire
    // stamp just to find the first and last occupied rows.
    if(!direction && w <= 16 && vsfm::BlurNarrowStamp(mpOverlayBuffer,plane,w,h,filter,0,w,0,h))
        return true;
    auto& from = tmp.from;
    auto& to = tmp.to;
    from.resize(h); to.resize(h);
    int left = w, right = 0, top = h, bottom = 0;
    for(int y = 0; y < h; ++y)
    {
        const BYTE* row = mpOverlayBuffer + 2*w*y;
        from[y] = FirstCovered(row,plane,0,w);
        to[y] = from[y] < w ? EndCovered(row,plane,from[y],w) : from[y];
        if(from[y] >= to[y]) continue;
        top = min(top,y); bottom = y+1;
        left = min(left,from[y]); right = max(right,to[y]);
    }
    if(left >= right) return true;
    if(!direction && w > 16 && vsfm::BlurNarrowStamp(mpOverlayBuffer,plane,w,h,filter,left,right,top,bottom))
        return true;
    if(!direction && w <= 128 && h <= 128 && filter.width/2 <= vsfm::kBlurTaps && filter.kernel[0] > 0)
        return vsfm::BlurStamp(mpOverlayBuffer,plane,w,h,filter,from,to);
    return vsfm::BlurPlane(mpOverlayBuffer,plane,w,h,filter,direction,from,to,nullptr);
}

// LensBlur's buffers, kept by each thread between calls (a big one, of more than 16 MB, is let go after)
namespace
{
    struct LensKept
    {
        std::vector<float> src, pre, out[2];
        void trim()
        {
            const size_t big = (size_t)4 << 20;
            for(std::vector<float>* v : { &src, &pre, &out[0], &out[1] })
                if(v->capacity() > big) std::vector<float>().swap(*v);
        }
    };
    thread_local LensKept s_lens;
}

// The iris of a lens: a disc of R pixels, or a polygon of blades turned by an angle. At the part q of the way from its
// middle to its rim it is as bright as 16^(-soft q^2): evenly bright (soft 0) or fading towards the rim. It has up to two
// parts, whose blurs are added up:
//   even  as bright all over as the rim is. A row of it is a span, whose sum comes from the running sums of the picture's
//         rows, so that a wide one costs its rows and not its pixels
//   peak  what is brighter than the rim, with a weight for every pixel. It comes to nothing at the rim: a smooth thing,
//         for which a small picture is enough. (A narrow soft iris is one such part, rim and all)
// A part of more than 30 pixels in radius (a peak: 12) works on the picture shrunk by f, on which it has that radius, and
// what comes out is stretched back. f grows with the radius from 1 on: nothing jumps when a blur widens
struct Iris
{
    // the pixel a row's span starts in and how much of it is covered, and the one it ends in
    struct Span { int a, b; float wa, wb; bool on; };
    struct Part
    {
        bool peak;
        double f, area;             // area: the light of all its pixels, on the shrunk picture
        int rr;
        float k;                    // times this: its share of the iris's light over its area
        std::vector<Span> spans;    // of the rows -rr to rr
        std::vector<float> weights; // a peak's: 2 rr + 1 for each row, for the pixels -rr to rr
        int Room() const { return rr + 2; } // pixels of nothing that a row needs on either side
    };
    Part part[2];
    int parts;                      // 0: nothing

    static double Shrink(float R, bool peak)
    {
        // The Windows Release build multiplies by the selected reciprocal.
        // A last-bit change can move a cell boundary on large apertures.
        return max(1.0, R * (peak ? 1.0/12 : 1.0/30));
    }

    // how far a blur takes something, pixels, at most
    static int Reach(float R, float soft)
    {
        const double even = Shrink(R, false), peak = soft > 0 ? Shrink(R, true) : 1;
        return (int)ceil(R) + 2 + (int)ceil(max(even > 1 ? 2 * even : 0, peak > 1 ? 3 * peak : 0));
    }

    // gain: the light that comes out for 1 that goes in
    Iris(float lensR, int blades, float angle, float soft, float gain) : parts(0)
    {
        const bool two = soft > 0 && Shrink(lensR, true) > 1;
        const double rim = two ? pow(16.0, -(double)soft) : 0;
        if(two || !(soft > 0)) Make(part[parts++], lensR, blades, angle, false, 0, 0);
        if(soft > 0) Make(part[parts++], lensR, blades, angle, true, soft, rim);
        if(!two)
        {
            if(part[0].area > 0) part[0].k = (float)(gain / part[0].area);
            else parts = 0;
            return;
        }
        // both in pixels of the picture as it is
        const double e = part[0].f * part[0].f * rim, p = part[1].f * part[1].f, light = e * part[0].area + p * part[1].area;
        part[0].k = (float)(gain * e / light);
        part[1].k = (float)(gain * p / light);
    }

    // the row dy's chord of the iris of R pixels, from l to r of its middle; false: it has none
    struct Shape
    {
        double R, vx[17], vy[17];
        int nb;
        Shape(double R, int blades, float angle) : R(R), nb(blades >= 3 ? min(blades, 16) : 0)
        {
            for(int k = 0; k <= nb; k++)
            {
                const double a = (angle - 90) * 3.14159265358979 / 180 + 2 * 3.14159265358979 * k / max(nb, 1);
                vx[k] = R * cos(a);
                vy[k] = R * sin(a);
            }
        }
        bool Chord(int dy, double& l, double& r) const
        {
            l = 1;
            r = 0;
            if(nb)
            {
                double mn = 1e9, mx = -1e9;
                for(int k = 0; k < nb; k++)
                {
                    const double y0 = vy[k], y1 = vy[k + 1];
                    if(y0 != y1 && (dy - y0) * (dy - y1) <= 0)
                    {
                        const double x = vx[k] + (dy - y0) * (vx[k + 1] - vx[k]) / (y1 - y0);
                        mn = min(mn, x);
                        mx = max(mx, x);
                    }
                }
                if(mx > mn) l = mn, r = mx;
            }
            else if(abs(dy) < R)
            {
                r = sqrt(R * R - dy * dy);
                l = -r;
            }
            return r > l;
        }
        // the square of the part of the way to the rim that (x, y) is at, 1 at most. (A side's normal goes through the
        // middle of its corners)
        double Way(double x, double y) const
        {
            double q = (x * x + y * y) / (R * R);
            if(nb)
            {
                double m = 0;
                for(int k = 0; k < nb; k++)
                {
                    const double nx = vx[k] + vx[k + 1], ny = vy[k] + vy[k + 1];
                    m = max(m, 2 * (x * nx + y * ny) / (nx * nx + ny * ny));
                }
                q = m * m;
            }
            return min(q, 1.0);
        }
    };

    static void Make(Part& p, float lensR, int blades, float angle, bool peak, float soft, double rim)
    {
        p.peak = peak;
        p.f = Shrink(lensR, peak);
        p.area = 0;
        p.k = 0;
        const double R = lensR / p.f;
        const Shape shape(R, blades, angle);
        const int rr = p.rr = (int)ceil(R);
        p.spans.resize(2 * rr + 1);
        if(peak) p.weights.assign((size_t)(2 * rr + 1) * (2 * rr + 1), 0.0f);
        const double fall = -4 * 0.693147180559945 * soft;
        const int fine = R <= 8 ? 4 : 1; // a narrow one's fall is taken at so many places of a pixel across and down
        for(int dy = -rr; dy <= rr; dy++)
        {
            double l, r;
            Span& s = p.spans[dy + rr];
            s.on = shape.Chord(dy, l, r);
            if(!s.on) continue;
            // the span [a, b) about a pixel's centre, pixel j covering [j, j + 1)
            const double a = 0.5 + l, b = 0.5 + r;
            s.a = (int)floor(a);
            s.b = (int)floor(b);
            s.wa = s.a == s.b ? (float)(b - a) : (float)(s.a + 1 - a);
            s.wb = s.a == s.b ? 0 : (float)(b - s.b);
            if(!peak)
            {
                p.area += r - l;
                continue;
            }
            s.a = max(s.a, -rr);
            s.b = min(s.b, rr);
            float* const w = &p.weights[(size_t)(dy + rr) * (2 * rr + 1)];
            for(int j = s.a; j <= s.b; j++)
            {
                const double x0 = max(a, (double)j) - 0.5, x1 = min(b, j + 1.0) - 0.5;
                if(!(x1 > x0)) continue;
                double v = 0;
                for(int m = 0; m < fine; m++)
                    for(int n = 0; n < fine; n++)
                        v += exp(fall * shape.Way(x0 + (x1 - x0) * (n + 0.5) / fine, dy + (m + 0.5) / fine - 0.5));
                v = max(0.0, v / (fine * fine) - rim) * (x1 - x0);
                w[j + rr] = (float)v;
                p.area += v;
            }
        }
    }

    // A side of a picture of n pixels, from pixel i0 of the word's bitmap on, and its cells of f pixels. They are counted
    // from the bitmap's first pixel, so that a pixel comes out the same whatever piece of the bitmap is blurred
    struct Side
    {
        double f;
        int first, count;                 // cells
        std::vector<int> cell;            // that a pixel falls into,
        std::vector<float> here, next;    // and what of a cell it is there and in the next one
        int taps;                         // stretched back: a pixel is made of so many cells, by straight lines or cubic
        std::vector<int> from;
        std::vector<float> w;

        Side(int i0, int n, double f, bool cubic) : f(f), first(i0), count(n), taps(0)
        {
            if(f <= 1) return;
            first = (int)floor(i0 / f);
            count = max(1, (int)ceil((i0 + n) / f) - first);
            cell.resize(n); here.resize(n); next.resize(n);
            taps = cubic ? 4 : 2;
            from.resize((size_t)taps * n);
            w.resize((size_t)taps * n);
            for(int i = 0; i < n; i++)
            {
                const double x = i0 + i;
                const int c = (int)floor(x / f);
                const double in = max(0.0, min(1.0, (c + 1) * f - x));
                cell[i] = min(c - first, count - 1);
                here[i] = (float)(in / f);
                next[i] = (float)((1 - in) / f);
                const double at = (x + 0.5) / f - 0.5, a = floor(at), t = at - a;
                double v[4] = { 1 - t, t, 0, 0 };
                if(cubic) // Catmull and Rom's
                {
                    v[0] = ((-0.5 * t + 1) * t - 0.5) * t;
                    v[1] = (1.5 * t - 2.5) * t * t + 1;
                    v[2] = ((-1.5 * t + 2) * t + 0.5) * t;
                    v[3] = (0.5 * t - 0.5) * t * t;
                }
                for(int k = 0; k < taps; k++)
                {
                    from[(size_t)taps * i + k] = max(0, min(count - 1, (int)a - first + k - (cubic ? 1 : 0)));
                    w[(size_t)taps * i + k] = (float)v[k];
                }
            }
        }
    };

    // Part p's blur of a picture of w x h pixels, on its cells X and Y, into out. load(y, room) gives a row of the picture,
    // where it lies or in room (w floats). src: Pitch(p, X) x Y.count floats and 32 more (a row is read in blocks), pre:
    // one more a row, out: X.count x Y.count. most: what comes out at most
    static size_t Pitch(const Part& p, const Side& X) { return (size_t)X.count + 2 * p.Room(); }
    template<class L> static void Blur(const Part& p, const Side& X, const Side& Y, int w, int h, const L& load, float* src, float* pre,
                                       float* out, float most)
    {
        const int P = p.Room(), lw = X.count, lh = Y.count;
        const size_t pw = Pitch(p, X);
        vsfm::ParallelRows(lh, (int)(w * p.f), [&](int r0, int r1)
        {
            std::vector<float> room(p.f > 1 ? 2 * (size_t)w : 0);
            for(int r = r0; r < r1; r++)
            {
                float* const s = src + r * pw;
                std::fill(s, s + pw, 0.0f);
                float* const d = s + P;
                if(p.f > 1)
                {
                    // each cell the mean of its pixels: down first, then across
                    float* const sum = &room[w];
                    std::fill(sum, sum + w, 0.0f);
                    for(int y = (int)(std::lower_bound(Y.cell.begin(), Y.cell.end(), r - 1) - Y.cell.begin()); y < h && Y.cell[y] <= r; y++)
                    {
                        const float v = Y.cell[y] == r ? Y.here[y] : Y.next[y];
                        if(!(v > 0)) continue;
                        const float* const row = load(y, &room[0]);
                        for(int x = 0; x < w; x++) sum[x] += row[x] * v;
                    }
                    for(int x = 0; x < w; x++)
                    {
                        float* const c = d + X.cell[x];
                        c[0] += sum[x] * X.here[x];
                        c[1] += sum[x] * X.next[x];
                    }
                    d[lw] = 0;
                }
                else
                {
                    const float* const row = load(r, d);
                    if(row != d) memcpy(d, row, w * sizeof(float));
                }
                if(p.peak) continue;
                float* const q = pre + r * (pw + 1);
                q[0] = 0;
                for(size_t x = 0; x < pw; x++) q[x + 1] = q[x] + s[x];
            }
        }, 16, 65536);
        const int side = 2 * p.rr + 1;
        vsfm::ParallelRows(lh, p.peak ? lw * side * side / 8 : lw * side / 8, [&](int r0, int r1)
        {
            if(p.peak) Peak(p, src, out, lw, lh, r0, r1, most);
            else Rows(p, src, pre, out, lw, lh, r0, r1, most);
        }, 8, 65536);
    }

    // rows y0 to y1 of a picture of lw x lh pixels: each pixel becomes the sum of part p around it, times its k,
    // `most` at most. src: the picture, Room() pixels of nothing on either side of a row; pre: the running sums of its rows, p[j]
    // what is left of pixel j. (Behind both and behind out there are 32 floats more: the last eight pixels of a row are
    // read whole)
    static void Rows(const Part& p, const float* src, const float* pre, float* out, int lw, int lh, int y0, int y1, float most)
    {
        const int P = p.Room(), pw = lw + 2 * P, rr = p.rr;
        const float k = p.k;
        const bool avx2 = vsfm::HasAVX2();
        // an iris row's share of an output row: its span of a source row and the running sums of that row
        struct Term { const float* s; const float* p; int a, b; float wa, wb; };
        std::vector<Term> terms;
        terms.reserve(2 * rr + 1);
        for(int y = y0; y < y1; y++)
        {
            terms.clear();
            for(int dy = max(-rr, -y), dyEnd = min(rr, lh - 1 - y); dy <= dyEnd; dy++)
            {
                const Span& sp = p.spans[dy + rr];
                if(!sp.on) continue;
                // p[j]: the row's sum left of pixel j
                const Term t = { &src[(size_t)(y + dy) * pw + P], &pre[(size_t)(y + dy) * (pw + 1) + P], sp.a, sp.b, sp.wa, sp.wb };
                terms.push_back(t);
            }
            // each pixel's sum over the iris rows in order, each row's share added to it in turn: s[x + a] wa, or
            // ((p[x + b] - p[x + a + 1]) + s[x + a] wa) + (s[x + b] wb + sum) (the whole pixels between from the
            // running sums), grouped so as the compiler grouped the loop this replaces
            float* o = &out[(size_t)y * lw];
            if(avx2)
            {
                const __m256 vk = _mm256_set1_ps(k), cap = _mm256_set1_ps(most);
                const __m256i lane = _mm256_setr_epi32(0, 1, 2, 3, 4, 5, 6, 7);
                for(int x = 0; x < lw; x += 8)
                {
                    __m256 ac = _mm256_setzero_ps();
                    for(const Term& t : terms)
                    {
                        const __m256 sa = _mm256_mul_ps(_mm256_loadu_ps(t.s + x + t.a), _mm256_set1_ps(t.wa));
                        if(t.a == t.b)
                            ac = _mm256_add_ps(ac, sa);
                        else
                        {
                            const __m256 d = _mm256_sub_ps(_mm256_loadu_ps(t.p + x + t.b), _mm256_loadu_ps(t.p + x + t.a + 1));
                            const __m256 sb = _mm256_mul_ps(_mm256_loadu_ps(t.s + x + t.b), _mm256_set1_ps(t.wb));
                            ac = _mm256_add_ps(_mm256_add_ps(d, sa), _mm256_add_ps(sb, ac));
                        }
                    }
                    const __m256 v = _mm256_min_ps(_mm256_mul_ps(ac, vk), cap);
                    if(x + 8 <= lw)
                        _mm256_storeu_ps(o + x, v);
                    else
                        _mm256_maskstore_ps(o + x, _mm256_cmpgt_epi32(_mm256_set1_epi32(lw - x), lane), v);
                }
                _mm256_zeroupper();
            }
            else
            {
                for(int x = 0; x < lw; x++)
                {
                    float ac = 0;
                    for(const Term& t : terms)
                    {
                        if(t.a == t.b)
                            ac += t.s[x + t.a] * t.wa;
                        else
#ifdef VMOD_PORTABLE
                        {
                            // Match the AVX2 grouping above on scalar hosts.
                            const float d = t.p[x + t.b] - t.p[x + t.a + 1];
                            ac = (d + t.s[x + t.a] * t.wa) + (t.s[x + t.b] * t.wb + ac);
                        }
#else
                            ac += t.s[x + t.a] * t.wa + (t.p[x + t.b] - t.p[x + t.a + 1]) + t.s[x + t.b] * t.wb;
#endif
                    }
                    o[x] = min(most, ac * k);
                }
            }
        }
    }

    // The same for a peak: every pixel times its weight
    static void Peak(const Part& p, const float* src, float* out, int lw, int lh, int y0, int y1, float most)
    {
        const int P = p.Room(), side = 2 * p.rr + 1;
        const size_t pw = (size_t)lw + 2 * P;
        const bool avx2 = vsfm::HasAVX2();
        for(int y = y0; y < y1; y++)
        {
            float* const o = out + (size_t)y * lw;
            const int from = max(-p.rr, -y), to = min(p.rr, lh - 1 - y);
            for(int x = 0; x < lw; x += 32)
            {
                float sums[32];
                if(avx2)
                {
                    __m256 a = _mm256_setzero_ps(), b = a, c = a, d = a;
                    for(int dy = from; dy <= to; dy++)
                    {
                        const Span& sp = p.spans[dy + p.rr];
                        if(!sp.on) continue;
                        const float* const w = &p.weights[(size_t)(dy + p.rr) * side + p.rr];
                        const float* const s = src + (y + dy) * pw + P + x;
                        for(int dx = sp.a; dx <= sp.b; dx++)
                        {
                            const __m256 v = _mm256_set1_ps(w[dx]);
                            a = _mm256_add_ps(a, _mm256_mul_ps(_mm256_loadu_ps(s + dx), v));
                            b = _mm256_add_ps(b, _mm256_mul_ps(_mm256_loadu_ps(s + dx + 8), v));
                            c = _mm256_add_ps(c, _mm256_mul_ps(_mm256_loadu_ps(s + dx + 16), v));
                            d = _mm256_add_ps(d, _mm256_mul_ps(_mm256_loadu_ps(s + dx + 24), v));
                        }
                    }
                    _mm256_storeu_ps(sums, a);
                    _mm256_storeu_ps(sums + 8, b);
                    _mm256_storeu_ps(sums + 16, c);
                    _mm256_storeu_ps(sums + 24, d);
                    _mm256_zeroupper();
                }
                else
                {
                    std::fill(sums, sums + 32, 0.0f);
                    for(int dy = from; dy <= to; dy++)
                    {
                        const Span& sp = p.spans[dy + p.rr];
                        if(!sp.on) continue;
                        const float* const w = &p.weights[(size_t)(dy + p.rr) * side + p.rr];
                        const float* const s = src + (y + dy) * pw + P + x;
                        for(int dx = sp.a; dx <= sp.b; dx++)
                            for(int i = 0; i < 32; i++) sums[i] += s[dx + i] * w[dx];
                    }
                }
                for(int i = 0; i < 32 && x + i < lw; i++) o[x + i] = min(most, sums[i] * p.k);
            }
        }
    }

    // row y of what Blur made, stretched back and added to `to` (n pixels). room: X.count floats
    static void Back(const Side& X, const Side& Y, const float* out, int y, int n, float* to, float* room)
    {
        const int lw = X.count;
        if(!X.taps)
        {
            const float* const o = out + (size_t)y * lw;
            for(int x = 0; x < n; x++) to[x] += o[x];
            return;
        }
        std::fill(room, room + lw, 0.0f);
        for(int k = 0; k < Y.taps; k++)
        {
            const float* const o = out + (size_t)Y.from[(size_t)Y.taps * y + k] * lw;
            const float v = Y.w[(size_t)Y.taps * y + k];
            for(int x = 0; x < lw; x++) room[x] += o[x] * v;
        }
        const int* from = X.from.data();
        const float* w = X.w.data();
        if(X.taps == 2) for(int x = 0; x < n; x++, from += 2, w += 2) to[x] += room[from[0]] * w[0] + room[from[1]] * w[1];
        else for(int x = 0; x < n; x++, from += 4, w += 4)
#ifdef VMOD_PORTABLE
            // In the Windows release the first cubic tap is added directly
            // to the light from the uniform aperture before the second tap.
            to[x] = (to[x] + room[from[0]] * w[0] + room[from[1]] * w[1]) + (room[from[2]] * w[2] + room[from[3]] * w[3]);
#else
            to[x] += (room[from[0]] * w[0] + room[from[1]] * w[1]) + (room[from[2]] * w[2] + room[from[3]] * w[3]);
#endif
    }
};

// Lens blur of the overlay, its body and its border coverage alike: every pixel becomes the mean of the iris around it,
// times mLensGain
void Rasterizer::LensBlur(byte* pixels, unsigned short* const precision[2])
{
    const int w = mOverlayWidth, h = mOverlayHeight;
    if(w <= 0 || h <= 0 || mLensR < 0.5f) return;
    const Iris iris(mLensR, mLensBlades, mLensAngle, mLensSoft, mLensGain);
    if(!iris.parts) return;
    LensKept& kept = s_lens;
    struct Trim { LensKept& k; ~Trim() { k.trim(); } } trimAtEnd = { kept };
    const auto atLeast = [](std::vector<float>& v, size_t n) { if(v.size() < n) v.resize(n); return v.data(); };
    std::vector<Iris::Side> X, Y;
    for(int k = 0; k < iris.parts; k++)
    {
        X.emplace_back(0, w, iris.part[k].f, iris.part[k].peak);
        Y.emplace_back(0, h, iris.part[k].f, iris.part[k].peak);
    }
    const bool plain = iris.parts == 1 && !X[0].taps; // what comes out are the overlay's own pixels
    for(int plane = 0; plane < 2; plane++)
    {
        if(plane == 1 && mWideOutline.empty()) break;
        byte* const buf = pixels + plane;
        unsigned short* const fine = precision[plane];
        float* out[2] = {};
        for(int k = 0; k < iris.parts; k++)
        {
            const Iris::Part& p = iris.part[k];
            const size_t pw = Iris::Pitch(p, X[k]), lh = Y[k].count;
            float* const src = atLeast(kept.src, pw * lh + 32);
            float* const pre = p.peak ? NULL : atLeast(kept.pre, (pw + 1) * lh + 32);
            out[k] = atLeast(kept.out[k], X[k].count * lh);
            Iris::Blur(p, X[k], Y[k], w, h, [&](int y, float* to) -> const float*
            {
                if(fine)
                {
                    const unsigned short* const row = fine + (size_t)w * y;
                    for(int x = 0; x < w; x++) to[x] = row[x] * (1.0f / vsfm::kFineUnit);
                }
                else
                {
                    const byte* const row = buf + (size_t)2 * w * y;
                    for(int x = 0; x < w; x++) to[x] = row[2 * x];
                }
                return to;
            }, src, pre, out[k], iris.parts == 1 ? (float)kCovered : FLT_MAX);
        }
        vsfm::ParallelRows(h, w, [&](int r0, int r1)
        {
            std::vector<float> sum(plain ? 0 : w), room(plain ? 0 : w + 2);
            for(int y = r0; y < r1; y++)
            {
                const float* o = out[0] + (size_t)w * y;
                if(!plain)
                {
                    std::fill(sum.begin(), sum.end(), 0.0f);
                    for(int k = 0; k < iris.parts; k++) Iris::Back(X[k], Y[k], out[k], y, w, &sum[0], &room[0]);
                    for(int x = 0; x < w; x++) sum[x] = max(0.0f, min((float)kCovered, sum[x]));
                    o = &sum[0];
                }
                byte* const row = buf + (size_t)2 * w * y;
                for(int x = 0; x < w; x++) row[2 * x] = (byte)(o[x] + 0.5f);
                if(fine) FineRow(o, fine + (size_t)w * y, w);
            }
        }, 16, 65536);
    }
}

// the same for a plane of floats, in place: w x h of them, from column x0 and row y0 of the word's bitmap on. False:
// there is no memory
static bool LensPlane(const Iris& iris, float* plane, int w, int h, int x0, int y0)
{
    std::vector<Iris::Side> X, Y;
    size_t made[2] = {};
    for(int k = 0; k < iris.parts; k++)
    {
        X.emplace_back(x0, w, iris.part[k].f, iris.part[k].peak);
        Y.emplace_back(y0, h, iris.part[k].f, iris.part[k].peak);
        made[k] = ((size_t)X[k].count * Y[k].count + 32) * sizeof(float);
    }
    const vsfm::BigHeld out[2] = { { vsfm::BigAlloc(made[0]) }, { iris.parts > 1 ? vsfm::BigAlloc(made[1]) : NULL } };
    for(int k = 0; k < iris.parts; k++)
    {
        const Iris::Part& p = iris.part[k];
        const size_t pw = Iris::Pitch(p, X[k]), lh = Y[k].count;
        const vsfm::BigHeld src = { vsfm::BigAlloc((pw * lh + 32) * sizeof(float)) };
        const vsfm::BigHeld pre = { p.peak ? NULL : vsfm::BigAlloc(((pw + 1) * lh + 32) * sizeof(float)) };
        if(!src.p || (!pre.p && !p.peak) || !out[k].p) return false;
        Iris::Blur(p, X[k], Y[k], w, h, [&](int y, float*) -> const float* { return plane + (size_t)w * y; },
                   (float*)src.p, (float*)pre.p, (float*)out[k].p, FLT_MAX);
    }
    const bool plain = iris.parts == 1 && !X[0].taps;
    vsfm::ParallelRows(h, w, [&](int r0, int r1)
    {
        std::vector<float> room(plain ? 0 : w + 2);
        for(int y = r0; y < r1; y++)
        {
            float* const row = plane + (size_t)w * y;
            if(plain)
            {
                memcpy(row, (float*)out[0].p + (size_t)w * y, w * sizeof(float));
                continue;
            }
            std::fill(row, row + w, 0.0f);
            for(int k = 0; k < iris.parts; k++) Iris::Back(X[k], Y[k], (float*)out[k].p, y, w, row, &room[0]);
            for(int x = 0; x < w; x++) row[x] = max(0.0f, row[x]);
        }
    }, 16, 65536);
    return true;
}

void Rasterizer::SoftReach(int w, int h, int x0, int y0, int& across, int& down) const
{
    MotionSteps s;
    const bool moves = mKeepSharp == 2 && MotionPlan(w, h, x0, y0, s), lens = mLensR >= 0.5f;
    const int r = lens ? Iris::Reach(mLensR, mLensSoft) : 0;
    across = r;
    down = r;
    if(!moves) return;
    // (MotionPlan's reach ends at the size it is asked about)
    double most[2] = { 0, 0 };
    for(int k = 0; k < 4; k++)
    {
        const double X = (8.0 * (x0 + (k & 1 ? w - 1 : 0)) + 4 + mOffsetX) / 8, Y = (8.0 * (y0 + (k & 2 ? h - 1 : 0)) + 4 + mOffsetY) / 8;
        for(int e = 0; e < 2; e++)
        {
            double dx, dy;
            MoveAt(mMo, e ? mSh1 : mSh0, X, Y, dx, dy);
            most[0] = max(most[0], fabs(dx));
            most[1] = max(most[1], fabs(dy));
        }
    }
    across += (int)ceil(min(most[0], 2000.0)) + 2;
    down += (int)ceil(min(most[1], 2000.0)) + 2;
}

bool Rasterizer::SoftSteps(int w, int h, int x0, int y0, LensSteps& steps) const
{
    steps.parts.clear();
    MotionSteps s;
    if(mKeepSharp == 2 && MotionPlan(w, h, x0, y0, s, false)) return false;
    if(mLensR < 0.5f) return true;
    const Iris iris(mLensR, mLensBlades, mLensAngle, mLensSoft, 1);
    for(int k = 0; k < iris.parts; k++)
    {
        const Iris::Part& p = iris.part[k];
        const Iris::Side side[2] = { { x0, w, p.f, p.peak }, { y0, h, p.f, p.peak } };
        steps.parts.emplace_back();
        LensSteps::Part& to = steps.parts.back();
        to.w = side[0].count;
        to.h = side[1].count;
        to.reach = p.rr;
        to.even = !p.peak;
        to.scaled = side[0].taps > 0;
        to.share = p.k;
        if(p.peak) to.weights = p.weights;
        else for(const Iris::Span& q : p.spans)
        {
            to.first.push_back(q.on ? q.a : 1);
            to.last.push_back(q.on ? q.b : 0);
            to.weights.push_back(q.wa);
            to.weights.push_back(q.wb);
        }
        for(int a = 0; a < 2 && to.scaled; a++)
        {
            const Iris::Side& q = side[a];
            const int n = (int)q.cell.size();
            // a cell takes all of a pixel or a part of it, and the rest of the last pixel of the cell before
            LensSteps::Scale& down = to.smaller[a];
            down.taps = (int)ceil(p.f) + 2;
            down.from.assign(q.count, 0);
            down.weights.assign((size_t)down.taps * q.count, 0.0f);
            std::vector<bool> begun(q.count);
            for(int i = 0; i < n; i++)
                for(int e = 0; e < 2; e++)
                {
                    const int c = q.cell[i] + e;
                    const float v = e ? q.next[i] : q.here[i];
                    if(c >= q.count || !(v > 0)) continue;
                    if(!begun[c]) down.from[c] = i;
                    begun[c] = true;
                    down.weights[(size_t)down.taps * c + i - down.from[c]] += v;
                }
            LensSteps::Scale& up = to.larger[a];
            up.taps = q.taps;
            up.weights = q.w;
            up.from.resize(n);
            for(int i = 0; i < n; i++) up.from[i] = (int)floor((a ? y0 + i + 0.5 : x0 + i + 0.5) / p.f - 0.5) - q.first - (p.peak ? 1 : 0);
        }
    }
    return true;
}
bool Rasterizer::Soften(float* const* planes, int n, int w, int h, int x0, int y0) const
{
    if(w <= 0 || h <= 0) return true;
    MotionSteps s;
    if(mKeepSharp == 2 && MotionPlan(w, h, x0, y0, s))
    {
        // (and eight more: a row is read eight at a time)
        const vsfm::BigHeld copy = { vsfm::BigAlloc(((size_t)w * h + 8) * sizeof(float)) };
        if(!copy.p) return false;
        float* const src = (float*)copy.p;
        std::vector<int> first(h), last(h);
        for(int k = 0; k < n; k++)
        {
            float* const plane = planes[k];
            vsfm::ParallelRows(h, w, [&](int r0, int r1)
            {
                for(int y = r0; y < r1; y++)
                {
                    const float* const row = plane + (size_t)w * y;
                    int a = 0, b = w;
                    while(a < w && row[a] == 0) a++;
                    while(b > a && row[b - 1] == 0) b--;
                    first[y] = a;
                    last[y] = b;
                    if(a < b) memcpy(src + (size_t)w * y + a, row + a, (b - a) * sizeof(float));
                }
            }, 16, 65536);
            SpreadPlane(s, src, first, last, w, h, x0, y0, [&](const MotionBand& b, int c0, int c1)
            {
                for(int y = b.d0; y < b.d1; y++) memcpy(plane + (size_t)w * y + c0, b.row(y) + c0, (c1 - c0) * sizeof(float));
            });
        }
    }
    if(mLensR < 0.5f) return true;
    const Iris iris(mLensR, mLensBlades, mLensAngle, mLensSoft, 1);
    for(int k = 0; k < n && iris.parts; k++) if(!LensPlane(iris, planes[k], w, h, x0, y0)) return false;
    return true;
}
#endif

bool Rasterizer::Rasterize(int xsub, int ysub, double fBlur, double beReach, double fGaussianBlurX, double fGaussianBlurY, bool fine, int stampLimit, bool deferBlur)
{
#ifdef __EMSCRIPTEN__
    if(mWebMask.ry && (!mWebMask.pending || fBlur || fGaussianBlurX || fGaussianBlurY ||
                       fine || stampLimit || deferBlur || mKeepSharp || mMotionOn!=Still || mLensR>=.5f))
    {
        mWebMask.pending=false;
        if(!CreateWidenedRegion(mWebMask.rx,mWebMask.ry)) return false;
    }
    // Only revisit masks already drawn as ordinary words. A rotating
    // outline gets a fresh scan and never pays for these copies.
    const bool repeat = mWebMask.id && !stampLimit && !deferBlur && !fine &&
                        !mKeepSharp && mMotionOn==Still && mLensR<.5f && mInnerOutlines.empty();
    const int phase = (xsub&7) | ((ysub&7)<<3);
#endif
#if defined(VMOD_CSRI) && defined(_M_X64)
    // Changing the subpixel placement may replace a borrowed mask.
    // Drain in parallel here. Destruction still has a serial fallback.
    if(auto* batch=PlainBatch::Current())
        if(batch->Pending()) batch->Flush();
#endif
    _TrashOverlay();

    if(!mWidth || !mHeight)
    {
        mOverlayWidth = mOverlayHeight = 0;
        return true;
    }

    xsub &= 7;
    ysub &= 7;

    int width = mWidth + xsub;
    int height = mHeight;// + ysub

    mOffsetX = mPathOffsetX - xsub;
    mOffsetY = mPathOffsetY - ysub;

    mWideBorder = (mWideBorder + 7)&~7;

    double fGaussianBlur = max(fGaussianBlurX, fGaussianBlurY);
    // from about 200 pixels on every weight of the kernel rounds to 0: nothing of what is blurred is left
    const bool blurredAway = fGaussianBlur > 200 && (fGaussianBlur > vsfm::kMostBlur || GaussianKernel(fGaussianBlur).divisor == 0);
    fGaussianBlur = min(fGaussianBlur, vsfm::kMostBlur);
    if(blurredAway && mWideOutline.empty())
    {
        mOverlayWidth = mOverlayHeight = 0;
        return true;
    }

    int direction = 0;
    if (fGaussianBlurX != 0 && fGaussianBlurY == 0)
        direction = 1;
    else if (fGaussianBlurX == 0 && fGaussianBlurY != 0)
        direction = 2;

#ifdef _VSMOD
    const bool lens = mLensR >= 0.5f;
    int reach[4] = {0, 0, 0, 0};
    const int moveR = mMotionOn && MotionReach(reach) > 0 ? 1 : 0;
#else
    const bool lens = false;
    const int moveR = 0;
#endif
    int beyond[4] = {0, 0, 0, 0}; // the pixels that the lens and the moves add on each side: left, top, right, bottom
    if(!mWideOutline.empty() || fBlur > 0 || fGaussianBlur > 0 || lens || moveR
#ifdef __EMSCRIPTEN__
       || mWebMask.pending
#endif
    )
    {
        int bluradjust = 0;
        // as far as the blur reaches to each side, no further: images and gradients begin at the corner of this room. (from
        // Masaiki's VSFilterMod, 371d455c. GaussianKernel is at most as wide)
        if(fGaussianBlur > 0)
            bluradjust += 8 * ((int)ceil(fGaussianBlur * 3) / 2);
        if(fBlur > 0)
            bluradjust += 8 * (int)beReach;
#ifdef _VSMOD
        const int sharp = (bluradjust + 7)&~7;
        if(lens)
            bluradjust += (int)(mLensR * 8) + 8;
        for(int k = 0; k < 4; k++) beyond[k] = (((bluradjust + 7)&~7) - sharp) / 8 + (mKeepSharp == 2 ? reach[k] : 0);
#endif

        // Expand the buffer a bit when we're blurring, since that can also widen the borders a bit
        bluradjust = (bluradjust + 7)&~7;

        width += 2 * mWideBorder + bluradjust * 2;
        height += 2 * mWideBorder + bluradjust * 2;

        xsub += mWideBorder + bluradjust;
        ysub += mWideBorder + bluradjust;

        mOffsetX -= mWideBorder + bluradjust;
        mOffsetY -= mWideBorder + bluradjust;
#ifdef _VSMOD
        // \shutter: room for the trail on the sides it goes to, whole pixels so the sub-pixel offset stays
        width += (reach[0] + reach[2]) * 8;
        height += (reach[1] + reach[3]) * 8;
        xsub += reach[0] * 8;
        ysub += reach[1] * 8;
        mOffsetX -= reach[0] * 8;
        mOffsetY -= reach[1] * 8;
#endif
    }

    mOverlayWidth = ((width + 7) >> 3) + 1;
    mOverlayHeight = ((height + 14) >> 3) + 1; // as MOD_GRADIENT::getmixcolor has it
    mInkHeight = height;
    // A caller with bounded stamp storage can decline a large bitmap
    // before allocating it or doing either blur pass.
    if(stampLimit && (mOverlayWidth > stampLimit || mOverlayHeight > stampLimit)) return false;

    // too big a bitmap, or one there is no memory for, is not drawn
    if((double)mOverlayWidth * mOverlayHeight <= vsfm::kMostPixels && mOverlayWidth > 0 && mOverlayHeight > 0)
    {
        mOverlayKept = 2LL * mOverlayWidth * mOverlayHeight;
#ifdef _VSMOD
        mOverlayKept *= 1 + (mInnerOutlines.size() + 1) / 2;
#endif
        if(InterlockedExchangeAdd64(&s_overlaysKept, mOverlayKept) + mOverlayKept <= vsfm::kMostKept)
            // (and 32 bytes more: the blurs' vector loads may reach past the last row's end, whose bytes they let go of)
            mpOverlayBuffer = (byte*)vsfm::BigAlloc((size_t)mOverlayKept + 32);
    }
    if(!mpOverlayBuffer)
    {
        _TrashOverlay();
        mOverlayWidth = mOverlayHeight = 0;
        return true;
    }
#ifdef __EMSCRIPTEN__
    vsfm::WebMasks* masks = nullptr;
    if(repeat && mOverlayKept>=8192 && mOverlayKept<=384*1024)
    {
        masks = vsfm::WebMasks::Prepare(mWebMask.phases,fBlur,beReach,fGaussianBlurX,fGaussianBlurY);
        if(masks && masks->Read(phase,mOverlayWidth,mOverlayHeight,mpOverlayBuffer,mWebMask.id)) return true;
    }
#endif
    memset(mpOverlayBuffer, 0, (size_t)mOverlayKept);

    // the pixels of each row that are covered, from the first to the last: of the body, of the border
    std::vector<int> from[2], to[2];
#ifdef __EMSCRIPTEN__
    if(mWebMask.pending)
    {
        mWebMask.pending=false;
        const int rx=mWebMask.rx, ry=mWebMask.ry;
        int pen[65];
        PenWidths(pen,rx,ry);
        for(int i=0;i<2;++i)
        {
            from[i].assign(mOverlayHeight,mOverlayWidth);
            to[i].assign(mOverlayHeight,0);
        }
        vsfm::WidenBits::Coverage target = {mpOverlayBuffer,mOverlayWidth,mOverlayHeight,
             unsigned(xsub)-0x40000000u,unsigned(ysub)-0x40000000u,from[1].data(),to[1].data()};
        if(WidenRows(mWideOutline,mOutline,pen,ry,&target))
        {
            vsfm::AccumulatePlane(mpOverlayBuffer, mOverlayWidth, from[0].data(), to[0].data(), mOutline, xsub, ysub);
            for(int y=0; y<mOverlayHeight; ++y)
            {
                byte* row=mpOverlayBuffer+2*size_t(y)*mOverlayWidth;
                const int x=min(from[0][y],from[1][y]), end=max(to[0][y],to[1][y]);
                vsfm::ResolveCoverage<true>(row,x,end,mOverlayWidth);
            }
            return true;
        }
        // Some worker strips may already have written samples. Discard
        // them before the span fallback, including on allocation failure.
        memset(mpOverlayBuffer,0,(size_t)mOverlayKept);
        if(!CreateWidenedRegion(rx,ry)) return false;
        if(!mWidth || !mHeight)
        {
            _TrashOverlay();
            mOverlayWidth=mOverlayHeight=0;
            return true;
        }
    }
#endif
    auto paintPair = [&](byte* pixels, tSpanBuffer& firstPlane, tSpanBuffer& secondPlane)
    {
        tSpanBuffer* pOutline[2] = {&firstPlane, &secondPlane};
        for(int i = 0; i < 2; i++)
        {
            from[i].assign(mOverlayHeight, mOverlayWidth); // (a row without any: from its end to its start)
            to[i].assign(mOverlayHeight, 0);
        }

        for(ptrdiff_t i = countof(pOutline) - 1; i >= 0; i--)
        {
#ifdef VMOD_SPAN_PREFIX
            vsfm::AccumulatePlane(pixels+i, mOverlayWidth, from[i].data(), to[i].data(), *pOutline[i], xsub, ysub);
#else
            tSpanBuffer::iterator it = pOutline[i]->begin();
            tSpanBuffer::iterator itEnd = pOutline[i]->end();

            for(; it != itEnd; ++it)
            {
                size_t y = (((*it).first >> 32) - 0x40000000 + ysub);
                size_t x1 = (((*it).first & 0xffffffff) - 0x40000000 + xsub);
                size_t x2 = (((*it).second & 0xffffffff) - 0x40000000 + xsub);

                if(x2 > x1)
                {
                    size_t first = x1 >> 3;
                    size_t last = (x2 - 1) >> 3;
                    byte* dst = pixels + 2 * (mOverlayWidth * (y >> 3) + first) + i;
                    from[i][y >> 3] = min(from[i][y >> 3], (int)first);
                    to[i][y >> 3] = max(to[i][y >> 3], (int)last + 1);

                    if(first == last)
                        *dst += x2 - x1;
                    else
                    {
                        *dst += ((first + 1) << 3) - x1;
                        dst += 2;

                        while(++first < last)
                        {
                            *dst += 0x08;
                            dst += 2;
                        }

                        *dst += x2 - (last << 3);
                    }
                }
            }
#endif
        }

        // from the 8 x 8 points of a pixel to 255ths
        for(int y = 0; y < mOverlayHeight; y++)
        {
            byte* const row = pixels + 2 * (size_t)mOverlayWidth * y;
            int x = min(from[0][y], from[1][y]);
            const int end = max(to[0][y], to[1][y]);
#ifdef VMOD_SPAN_PREFIX
            vsfm::ResolveCoverage(row, x, end, mOverlayWidth);
#else
            const __m128i low = _mm_set1_epi16(0x00ff), half = _mm_set1_epi16(32);
            for(; x + 8 <= end; x += 8)
            {
                __m128i* const p = (__m128i*)(row + 2 * x);
                const __m128i v = _mm_loadu_si128(p);
                const __m128i u = _mm_and_si128(v, low), o = _mm_srli_epi16(v, 8);
                const __m128i a = _mm_srli_epi16(_mm_add_epi16(_mm_sub_epi16(_mm_slli_epi16(u, 8), u), half), 6);
                const __m128i b = _mm_srli_epi16(_mm_add_epi16(_mm_sub_epi16(_mm_slli_epi16(o, 8), o), half), 6);
                _mm_storeu_si128(p, _mm_or_si128(a, _mm_slli_epi16(b, 8)));
            }
            for(; x < end; x++)
            {
                row[2 * x] = (byte)((row[2 * x] * kCovered + 32) >> 6);
                row[2 * x + 1] = (byte)((row[2 * x + 1] * kCovered + 32) >> 6);
            }
#endif
        }
    };
#ifdef _VSMOD
    // Camera effects act on every contour. Only the outermost is softened by the word's blur.
    for(size_t i = 0; i < mInnerOutlines.size(); i += 2)
    {
        byte* pixels = mpOverlayBuffer + (i + 2) * mOverlayWidth * mOverlayHeight;
        tSpanBuffer empty;
        paintPair(pixels, mInnerOutlines[i], i + 1 < mInnerOutlines.size() ? mInnerOutlines[i + 1] : empty);
    }
#endif
#ifdef __EMSCRIPTEN__
    static thread_local vsfm::WebCoverage raw;
    const uint64_t shape = mWebMask.shape;
    const bool stable = shape && !repeat && !stampLimit && !deferBlur && !fine &&
                        (fGaussianBlur>0 || fBlur>0) && !mKeepSharp && mMotionOn==Still &&
                        !lens && !moveR && mInnerOutlines.empty();
    const int pad = (xsub-mWideBorder)/8;
    if(!stable || !raw.Read(shape,phase,pad,mOverlayWidth,mOverlayHeight,mpOverlayBuffer,from,to))
    {
        paintPair(mpOverlayBuffer, mOutline, mWideOutline);
        if(stable) raw.Keep(shape,phase,pad,mOverlayWidth,mOverlayHeight,mpOverlayBuffer,from,to);
    }
#else
    paintPair(mpOverlayBuffer, mOutline, mWideOutline);
#endif

    const int blurred = !mWideOutline.empty() ? 1 : 0; // the plane that is: the border's, of a body without one its own
#ifdef _VSMOD
    // the card as it is without its lens (and its moves, where they take what is on it along), for what is on it (Soften)
    std::vector<int> sharpFrom, sharpTo;
    const auto keepSharp = [&]()
    {
        mSharpX = beyond[0];
        mSharpY = beyond[1];
        mSharpW = mOverlayWidth - beyond[0] - beyond[2];
        mSharpH = mOverlayHeight - beyond[1] - beyond[3];
        mSharpInk = mInkHeight - 8 * (beyond[1] + beyond[3]);
        const bool soft = fine && (fGaussianBlur > 0 || fBlur > 0);
        // The sharp card must carry its own nested border masks. The border
        // colours are sampled here before they pass through the lens.
        const size_t pairs = 1 + (mInnerOutlines.size() + 1) / 2;
        const size_t bytes = 2 * pairs * (size_t)mSharpW * mSharpH;
        const long long more = bytes + (soft ? 2LL * mSharpW * mSharpH : 0);
        mOverlayKept += more;
        if(InterlockedExchangeAdd64(&s_overlaysKept, more) + more <= vsfm::kMostKept)
            mpSharp = (byte*)vsfm::BigAlloc(bytes + 32);
        if(mpSharp && soft) mpSharpFine[blurred] = (unsigned short*)vsfm::BigAlloc(2 * (size_t)mSharpW * mSharpH);
        sharpFrom.assign(mSharpH, 0);
        sharpTo.assign(mSharpH, mSharpW);
        for(int y = 0; y < mSharpH && mpSharp; y++)
        {
            byte* const row = mpSharp + 2 * (size_t)mSharpW * y;
            for(size_t k = 0; k < pairs; k++)
                memcpy(row + 2 * k * mSharpW * mSharpH,
                       mpOverlayBuffer + 2 * ((size_t)mOverlayWidth * (k * mOverlayHeight + y + mSharpY) + mSharpX),
                       2 * (size_t)mSharpW);
            if(mKeepSharp == 2) // (what has moved is somewhere in the row)
            {
                sharpFrom[y] = max(0, min(mSharpW, from[blurred][y + mSharpY] - mSharpX));
                sharpTo[y] = max(0, min(mSharpW, to[blurred][y + mSharpY] - mSharpX));
            }
            const unsigned short* const f = mpFine[blurred] ? mpFine[blurred] + (size_t)mOverlayWidth * (y + mSharpY) + mSharpX : NULL;
            for(int x = 0; x < mSharpW && mpSharpFine[blurred]; x++)
                mpSharpFine[blurred][(size_t)mSharpW * y + x] = f ? f[x] : (unsigned short)(row[2 * x + blurred] * vsfm::kFineUnit);
        }
    };
    if(mKeepSharp == 2 && (lens || moveR)) keepSharp();
#endif
    // (without the room for a finer plane the edges are as they are without \dither)
    for(int k = 0; k < 2 && fine; k++)
    {
        if(k == blurred ? !(moveR || lens || fGaussianBlur > 0 || fBlur > 0) : k > blurred || !(moveR || lens)) continue;
        const long long more = 2LL * mOverlayWidth * mOverlayHeight;
        mOverlayKept += more;
        if(InterlockedExchangeAdd64(&s_overlaysKept, more) + more > vsfm::kMostKept) break;
        mpFine[k] = (unsigned short*)vsfm::BigAlloc((size_t)more);
        for(size_t q = 0, n = (size_t)mOverlayWidth * mOverlayHeight; q < n && mpFine[k]; q++)
            mpFine[k][q] = (unsigned short)(mpOverlayBuffer[2 * q + k] * vsfm::kFineUnit);
    }
#ifdef _VSMOD
    if(moveR || lens)
        for(size_t i = 0; i < mInnerOutlines.size(); i += 2)
        {
            byte* const pixels = mpOverlayBuffer + (i + 2) * mOverlayWidth * mOverlayHeight;
            unsigned short* precision[2] = {};
            if(moveR) MotionBlur(pixels, precision);
            if(lens) LensBlur(pixels, precision);
        }
    if(moveR) MotionBlur(mpOverlayBuffer, mpFine);
    if(mKeepSharp == 1 && lens) keepSharp();
    if(lens) LensBlur(mpOverlayBuffer, mpFine);
    if((moveR || lens) && fGaussianBlur > 0 && !blurredAway)
        for(int y = 0; y < mOverlayHeight; y++)
        {
            const byte* const row = mpOverlayBuffer + 2 * (size_t)mOverlayWidth * y;
            int a = FirstCovered(row, blurred, 0, mOverlayWidth), b = a < mOverlayWidth ? EndCovered(row, blurred, a, mOverlayWidth) : a;
            if(const unsigned short* const f = mpFine[blurred] ? mpFine[blurred] + (size_t)mOverlayWidth * y : NULL)
            {
                // it goes on where the overlay has less than half a level
                if(a == b) b = 0;
                for(int x = 0; x < a; x++) if(f[x]) { a = x; b = max(b, x + 1); }
                for(int x = mOverlayWidth; x > b; x--) if(f[x - 1]) b = x;
                if(a >= b) a = b = mOverlayWidth;
            }
            from[blurred][y] = a;
            to[blurred][y] = b;
        }
#endif

    // Do some gaussian blur magic
    if(blurredAway)
    {
        // (the border's: a body with one is not blurred)
        byte* const b = mpOverlayBuffer + 1;
        for(size_t k = 0, n = (size_t)mOverlayWidth * mOverlayHeight; k < n; k++) b[2 * k] = 0;
        if(mpFine[1]) memset(mpFine[1], 0, 2 * (size_t)mOverlayWidth * mOverlayHeight);
#ifdef _VSMOD
        for(size_t k = 0, n = mpSharp ? (size_t)mSharpW * mSharpH : 0; k < n; k++) mpSharp[2 * k + 1] = 0;
        if(mpSharpFine[1]) memset(mpSharpFine[1], 0, 2 * (size_t)mSharpW * mSharpH);
#endif
    }
    else if(fGaussianBlur > 0 && !deferBlur)
    {
        const GaussianKernel filter(fGaussianBlur);
        if(mOverlayWidth >= filter.width && mOverlayHeight >= filter.width)
        {
            if(stampLimit && !fine && !direction && mOverlayWidth <= 128 && mOverlayHeight <= 128 &&
               filter.width/2 <= vsfm::kBlurTaps && filter.kernel[0] > 0)
            {
                if(!vsfm::BlurStamp(mpOverlayBuffer, blurred, mOverlayWidth, mOverlayHeight, filter, from[blurred], to[blurred]))
                    return false;
            }
            else if(!vsfm::BlurPlane(mpOverlayBuffer, blurred, mOverlayWidth, mOverlayHeight, filter, direction,
                                     from[blurred], to[blurred], mpFine[blurred]))
                return false;
        }
#ifdef _VSMOD
        if(mpSharp && mSharpW >= filter.width && mSharpH >= filter.width
           && !vsfm::BlurPlane(mpSharp, blurred, mSharpW, mSharpH, filter, direction, sharpFrom, sharpTo, mpSharpFine[blurred]))
            return(false);
#endif
    }

    // \be, as many passes as there is time for
    if(fBlur > 0 && !vsfm::EdgeBlur(mpOverlayBuffer, blurred, mOverlayWidth, mOverlayHeight,
                                    min(fBlur, floor(vsfm::kMostEdgeBlur / ((double)mOverlayWidth * mOverlayHeight)) + 1), mpFine[blurred]))
        return(false);
#ifdef _VSMOD
    if(fBlur > 0 && mpSharp && !vsfm::EdgeBlur(mpSharp, blurred, mSharpW, mSharpH,
                                               min(fBlur, floor(vsfm::kMostEdgeBlur / ((double)mOverlayWidth * mOverlayHeight)) + 1), mpSharpFine[blurred]))
        return(false);
#endif

#ifdef _VSMOD
    auto finishBorders = [&](byte* buffer, int width, int height, unsigned short* fineBorder)
    {
        // The halo can shrink away under a crisp inner border. Keep that border intact,
        // letting the blurred plane show through just the uncovered fraction of its rim.
        if(fGaussianBlur > 0 || fBlur > 0)
        {
            const size_t n = (size_t)width * height, i = mInnerOutlines.size() - 1;
            const byte* inner = buffer + (2 + (i & ~size_t(1))) * n + (i & 1);
            for(size_t q = 0; q < n; q++)
            {
                const int u = inner[2 * q];
                if(!u) continue;
                byte& outer = buffer[2 * q + 1];
                outer = (byte)(u + Of255((255 - u) * outer));
                if(fineBorder) fineBorder[q] = (unsigned short)(u * vsfm::kFineUnit + ((255 - u) * fineBorder[q] + 127) / 255);
            }
        }

        // Soften only the boundaries between adjacent inks, after finalizing
        // the outer silhouette and shadow. Keep the cumulative masks nested.
        for(size_t i=0; i<mInnerOutlines.size(); ++i)
        {
            if(!(mInnerSoft[i]>0)) continue;
            const GaussianKernel kernel(mInnerSoft[i]);
            if(width<kernel.width || height<kernel.width || !kernel.divisor) continue;
            const size_t area = (size_t)width*height;
            auto plane = [&](size_t k) -> byte* {
                return buffer + (2 + (k & ~size_t(1)))*area + (k & 1);
            };
            const int slot = (int)(i&1);
            byte* pair = plane(i)-slot;
            for(int y=0; y<height; ++y)
            {
                const byte* row = pair + 2*(size_t)y*width;
                const int a = FirstCovered(row,slot,0,width);
                from[slot][y] = a;
                to[slot][y] = a<width ? EndCovered(row,slot,a,width) : a;
            }
            if(!vsfm::BlurPlane(pair,slot,width,height,kernel,0,from[slot],to[slot],nullptr))
                return false;
            const byte* inner = i ? plane(i-1) : buffer;
            const byte* outer = i+1<mInnerOutlines.size() ? plane(i+1) : buffer+1;
            byte* current = pair+slot;
            for(size_t j=0; j<2*area; j+=2) current[j] = min(outer[j],max(inner[j],current[j]));
        }
        return true;
    };
    if(!mInnerOutlines.empty())
    {
        if(!finishBorders(mpOverlayBuffer, mOverlayWidth, mOverlayHeight, mpFine[1])) return false;
        if(mpSharp && !finishBorders(mpSharp, mSharpW, mSharpH, mpSharpFine[1])) return false;
    }
#endif
#ifdef __EMSCRIPTEN__
    if(masks) masks->Keep(phase,mOverlayWidth,mOverlayHeight,mpOverlayBuffer,mWebMask.id);
#endif
    return true;
}

///////////////////////////////////////////////////////////////////////////

#ifdef VMOD_SIMDE
#include "../libass-vmod/platform/Simd.h"
#else
#include <xmmintrin.h>
#include <emmintrin.h>
#endif

// For CPUID usage in Rasterizer::Draw
#ifndef VMOD_PORTABLE
#include "../dsutil/vd.h"
#endif

thread_local bool Rasterizer::s_noting = false;
#ifdef _VSMOD
thread_local const vsfm::made::Scene* Rasterizer::s_madeScene = NULL;
thread_local unsigned Rasterizer::s_ditherAt = 0;
#endif
thread_local float Rasterizer::s_hdrPass = 0;
thread_local const Rasterizer::GroupLayer* Rasterizer::s_groupLayers = NULL;
thread_local int Rasterizer::s_groupLayerCount = 0;

void Rasterizer::FindMatte(MOD_GRADIENT& g, const void* to)
{
    if (g.maskOn != 2) return;
    g.matteBits = NULL;
    g.matteDepth = NULL;
    g.matteUnder = false;
    for (int k = 0; k < s_groupLayerCount; k++)
    {
        if (s_groupLayers[k].name != g.matteName) continue;
        g.matteBits = s_groupLayers[k].bits;
        g.matteW = s_groupLayers[k].w;
        g.matteH = s_groupLayers[k].h;
        g.matteDepth = s_groupLayers[k].depth;
        g.matteUnder = to == s_groupLayers[k].bits || to == s_groupLayers[k].under;
        if (g.matteCard && g.matteChan < MOD_GRADIENT::Front && to == g.matteBits)
        {
            std::vector<DWORD>& before = *s_groupLayers[k].before;
            if (before.empty()) before.assign(g.matteBits, g.matteBits + (size_t)g.matteW * g.matteH);
            g.matteBits = before.data();
        }
        return;
    }
}

const DWORD* Rasterizer::LayerOf(DWORD name)
{
    for (int k = 0; k < s_groupLayerCount; k++)
        if (s_groupLayers[k].name == name) return s_groupLayers[k].bits;
    return NULL;
}

MatteDepth* Rasterizer::DepthOf(const void* bits)
{
    for (int k = 0; k < s_groupLayerCount; k++)
        if (s_groupLayers[k].bits == bits) return s_groupLayers[k].depth;
    return NULL;
}

// the HDR pass: (g-1)/(G-1) of the line's light in linear terms; the occluder pass: none of it; an ordinary render: all
float Rasterizer::HdrFactor(float g)
{
    if (!(s_hdrPass > 1 || s_hdrPass < 0)) return 1;
    const float s = s_hdrPass > 1 && g > 1 ? min(1.0f, (g - 1) / (s_hdrPass - 1)) : 0.0f;
    return s > 0 ? powf(s, 1 / 2.4f) : 0.0f;
}

// m of the point (a x + b, c y + d) in place of (x, y)
static void FaceFrom(const double m[9], double a, double b, double c, double d, double o[9])
{
    for(int k = 0; k < 9; k += 3)
    {
        o[k] = m[k] * a;
        o[k + 1] = m[k + 1] * c;
        o[k + 2] = m[k] * b + m[k + 1] * d + m[k + 2];
    }
}

bool Rasterizer::BitmapFace(Face& f, int left, int top, int width, int height) const
{
    if(!mFaceOn) return false;
    double o[9];
    // the middle of a pixel, from the anchor
    FaceFrom(mFace, 1, mOffsetX / 8.0 + left + 0.5, 1, mOffsetY / 8.0 + top + 0.5, o);
    // about 1 below the line in the middle of the bitmap, so that the numbers keep their digits as floats
    const double w = o[6] * width / 2 + o[7] * height / 2 + o[8];
    if(!(w > 0)) return false;
    for(int k = 0; k < 9; k++) f.m[k] = (float)(o[k] / w);
    return true;
}

bool Rasterizer::FrameFace(int ax, int ay, double m[9], double size[2]) const
{
    if(!mFaceOn) return false;
    FaceFrom(mFace, 1, -ax / 8.0, 1, -ay / 8.0, m);
    size[0] = mFaceSize[0];
    size[1] = mFaceSize[1];
    for(int k = 0; k < 3; k++)
    {
        // from the box's middle to its corner
        m[k] += m[6 + k] * size[0] / 2;
        m[3 + k] += m[6 + k] * size[1] / 2;
    }
    return true;
}

// The HDR passes: how much of its light each colour of a piece gives (HdrFactor), the corners of a \Nvc gradient each
// their own. top is the largest of them; the colours are scaled against it one by one (rel, corner, ring) and the piece
// as a whole by it after that, so that the modes that take one number for a piece have one.
struct HdrShares
{
    bool on;
    float top, rel[2], corner[2][4], ring[MOD_BORDERS::Max];
    bool corners[2];
    int colour[2]; // of getcolor1 and getcolor2

    HdrShares(const MOD_GRADIENT& paint, int typ, int rings);
};

// A piece of a word that is drawn: its shadow (typ 3), its border (2) or its body (0). Rasterizer::Draw takes the steps
// below in this order, and what one of them finds is kept here for the rest
struct PieceDraw
{
    Rasterizer& word;
    SubPicDesc& spd;
    const int typ;
    const bool body, border;
    const MOD_BLEND blend;
    const MOD_GRADIENT& paint;
    const CPoint place;             // of the word, eighths of a pixel
    const CPoint corner;            // where the overlay's first pixel goes on the frame
    const CRect area;               // what of the frame the piece covers
    RasterizerNfo info;
    Face face;

    // \dof and \shutter: the colours are those of the card without its lens and its moves (sharp), and then go through them
    // as its coverage did (SoftColours). through: the part of the overlay that takes. Glass bends what is behind it by its
    // coverage as it is seen
    std::unique_ptr<RasterizerNfo> sharp;
    CRect through;
    DWORD sharpSw[4];
    Face sharpFace;

    const int rings;                // of \mbord, on a border
    const HdrShares hdr;

    Colours colour;
    Colours bare;                   // the HDR passes: colours made from the video's, as they are over a black one
    std::unique_ptr<COverlayLit> lights; // those that glass asks, and \rays where the colours go through the lens
    COverlayLit* lit;               // \rays: the card's lights
    bool clipped, underBody, clipMatte; // see COverlayAlpha
    CardPlane plane;                // the word's own, for a matte that reads how far away it is or lies on it
    bool onCard;                    // the matte lies on it
    bool held;                      // it goes between the matte's cards, or onto them (DrawHeld)
    COverlayGetter* rayColour;
    bool rays;
    float rayLight;
    std::unique_ptr<RaysLight> smeared; // the light of the rays, where the word goes through a lens or moves
    bool handed;                        // the GPU makes it, or would not (offCanvas)
    bool offCanvas;

    PieceDraw(Rasterizer& w, SubPicDesc& to, const CRect& where, CPoint at, CPoint first, int kind, bool fBody, bool fBorder,
              const MOD_GRADIENT& grad, MOD_BLEND mode);

    void Coverage(const DWORD* switchpts, const MOD_MOVEVC& clip, int clipBottom, unsigned ditherAt);
    bool KeepSharp(const DWORD* switchpts);
    void Paint(const DWORD* switchpts);
    void PaintMade(int fade);
    void Clip();
    void Light();
    void Rays(const CRect& limit, vsfm::gpu::CanvasHost* canvas);
    void ThroughLens();
    bool Scale();
    CRect Mix(const CRect& limit);
    bool Send(vsfm::gpu::CanvasHost& canvas, const CRect& limit, CRect& got);

private:
    PieceDraw(const PieceDraw&);
    PieceDraw& operator=(const PieceDraw&);

    RasterizerNfo& card() { return sharp ? *sharp : info; } // what the colours are made for
};

HdrShares::HdrShares(const MOD_GRADIENT& paint, int typ, int rings) : on(Rasterizer::s_hdrPass > 1 || Rasterizer::s_hdrPass < 0), top(0)
{
    for(int k = 0; k < 2; k++)
    {
        rel[k] = 1;
        corners[k] = false;
        colour[k] = typ == 0 ? k : typ;
    }
    if(!on || typ < 0 || typ >= 4) return;
    for(int k = 0; k < 2; k++)
    {
        const int i = colour[k];
        corners[k] = paint.mode[i] == 1;
        rel[k] = Rasterizer::HdrFactor(paint.hdr[i]);
        for(int j = 0; j < 4; j++)
        {
            corner[k][j] = Rasterizer::HdrFactor(paint.light(i, j));
            if(corners[k]) top = max(top, corner[k][j]);
        }
        if(!corners[k]) top = max(top, rel[k]);
    }
    for(int i = 0; i < rings; i++)
    {
        const float g = paint.borders->rings[i].light;
        ring[i] = Rasterizer::HdrFactor(g > 0 ? g : paint.hdr[2]);
        top = max(top, ring[i]);
    }
    for(int i = 0; i < rings; i++) ring[i] = top <= 0 ? 1 : ring[i] / top;
    for(int k = 0; k < 2; k++)
    {
        rel[k] = corners[k] || top <= 0 ? 1 : rel[k] / top;
        for(int j = 0; j < 4; j++) corner[k][j] = top <= 0 ? 1 : corner[k][j] / top;
    }
}

PieceDraw::PieceDraw(Rasterizer& w, SubPicDesc& to, const CRect& where, CPoint at, CPoint first, int kind, bool fBody, bool fBorder,
                     const MOD_GRADIENT& grad, MOD_BLEND mode)
    : word(w), spd(to), typ(kind), body(fBody), border(fBorder), blend(mode), paint(grad), place(at), corner(first), area(where),
      through(0, 0, 0, 0), rings(w.Rings(grad, kind, fBorder)), hdr(grad, kind, rings), lit(NULL),
      clipped(false), underBody(false), clipMatte(false), onCard(false), held(false), rayColour(NULL), rays(false), rayLight(1), handed(false), offCanvas(false)
{
}

// The part of the overlay that is drawn, and where to. clipBottom: the lower end of the rectangle it is drawn in
void PieceDraw::Coverage(const DWORD* switchpts, const MOD_MOVEVC& clip, int clipBottom, unsigned ditherAt)
{
    const int xo = area.left - corner.x, yo = area.top - corner.y;
    const int lower = corner.y + word.mOverlayHeight; // the overlay's lower end on the frame
    const size_t at = (size_t)word.mOverlayWidth * yo + xo;

    info.color = switchpts[0];
    info.sw = switchpts;
    info.dst = (DWORD*)((char*)spd.bits + (spd.pitch * area.top)) + area.left;
    info.w = area.Width();
    info.h = area.Height();
    info.xo = xo;
    info.yo = yo;
    info.overlayp = word.mOverlayWidth;
    info.pitch = spd.pitch;
    info.spdw = spd.w;
    // The coverage: two bytes a pixel, that of the body and that of the body and the border in one. s is the one that is drawn
    info.src = word.mpOverlayBuffer + 2 * at;
    info.s = border ? info.src + 1 : info.src;
    for(int k = 0; k < 2; k++) info.fine[k] = word.mpFine[k] ? word.mpFine[k] + at : NULL;
    info.mod_vc = clip;
    info.typ = typ;
    info.mod_blendMode = blend; // vpatch v003. blending mode
    info.hdrK = -1;
    info.share = BlendShare();
    info.film = false;
    // the whole frame, for what reads or draws around the piece
    info.fbits = (DWORD*)spd.bits;
    info.fw = spd.w;
    info.fh = spd.h;
    info.fx = area.left;
    info.fy = area.top;
    info.dither = paint.dither != 0;
    // the pattern lies on the frame, moved for each piece: two after another by one pixel, four of them to every place in
    // a square of two by two, and so on
    info.ditherX = area.left + ((ditherAt & 1) | (ditherAt >> 1 & 2) | (ditherAt >> 2 & 4));
    info.ditherY = area.top + (((ditherAt ^ ditherAt >> 1) & 1) | ((ditherAt ^ ditherAt >> 1) >> 1 & 2) | ((ditherAt ^ ditherAt >> 1) >> 2 & 4));

    info.mod_grad = paint;
    MOD_GRADIENT& g = info.mod_grad;
    g.width = word.mOverlayWidth;
    g.height = word.mOverlayHeight;
    g.inkHeight = word.mInkHeight;
    g.xoffset = xo;
    g.yoffset = yo;
    g.clipDiff = clipBottom < lower ? lower - clipBottom : 0;
    g.scrLeft = corner.x;
    g.scrBottom = lower - 1;
    g.midX = place.x / 8.0 + (word.mPathBox[0] + word.mPathBox[2]) / 2;
    g.midY = place.y / 8.0 + (word.mPathBox[1] + word.mPathBox[3]) / 2;
    g.face = word.BitmapFace(face, 0, 0, word.mOverlayWidth, word.mOverlayHeight) ? &face : NULL;
}

// The same for the card without its lens and its moves, where the word has it. False: nothing of the card is there
bool PieceDraw::KeepSharp(const DWORD* switchpts)
{
    if(!word.mpSharp || blend == BLEND_GLASS) return true;
    int across, down;
    word.SoftReach(info.w, info.h, info.xo, info.yo, across, down);
    through = CRect(max(0, info.xo - across), max(0, info.yo - down), min(word.mOverlayWidth, info.xo + info.w + across),
                    min(word.mOverlayHeight, info.yo + info.h + down));
    const CRect own = through & CRect(word.mSharpX, word.mSharpY, word.mSharpX + word.mSharpW, word.mSharpY + word.mSharpH);
    if(own.IsRectEmpty()) return false;
    sharp.reset(new RasterizerNfo(info));
    RasterizerNfo& c = *sharp;
    c.xo = own.left - word.mSharpX;
    c.yo = own.top - word.mSharpY;
    c.w = own.Width();
    c.h = own.Height();
    c.overlayp = word.mSharpW;
    const size_t at = (size_t)word.mSharpW * c.yo + c.xo;
    c.src = word.mpSharp + 2 * at;
    c.s = border ? c.src + 1 : c.src;
    for(int k = 0; k < 2; k++) c.fine[k] = word.mpSharpFine[k] ? word.mpSharpFine[k] + at : NULL;
    for(int k = 0; k < 4; k++) sharpSw[k] = switchpts[k];
    sharpSw[3] = (DWORD)((int)switchpts[3] - word.mSharpX);
    c.sw = sharpSw;
    MOD_GRADIENT& g = c.mod_grad;
    g.width = word.mSharpW;
    g.height = word.mSharpH;
    g.inkHeight = word.mSharpInk;
    g.xoffset = c.xo;
    g.yoffset = c.yo;
    g.clipDiff = word.mSharpH - c.yo - c.h;
    g.scrLeft = corner.x + word.mSharpX;
    g.scrBottom = corner.y + word.mSharpY + word.mSharpH - 1;
    g.face = word.BitmapFace(sharpFace, word.mSharpX, word.mSharpY, word.mSharpW, word.mSharpH) ? &sharpFace : NULL;
    return true;
}

// The colours: one or two, a gradient, a picture or a pattern, then the script's own tags, then the rings of \mbord
void PieceDraw::Paint(const DWORD* switchpts)
{
    // the script's own tags take the paint without the line's fade, which is put on what they make of it
    const bool made = Rasterizer::s_madeScene && paint.isMade(typ);
    const int fade = made ? paint.fadalpha : 0;

    if(typ == 0 ? paint.mode[0] == 0 && paint.mode[1] == 0 : paint.mode[typ] == 0)
    {
        DWORD c[2] = { switchpts[0], switchpts[2] };
        for(int k = 0; k < 2 && fade > 0 && fade < 255; k++)
        {
            const DWORD a = ((c[k] >> 24) * 255 + (255 - fade) / 2) / (255 - fade);
            c[k] = (c[k] & 0x00ffffff) | (a < 255 ? a : 255) << 24;
        }
        colour.reset(new COverlayColor(c[0], c[1]));
    }
    else // patch m004. gradient colors
    {
        MOD_GRADIENT& g = card().mod_grad;
        if(made) g.fadalpha = 0;
        // the corners of a gradient that differ in light: each colour against the brightest
        for(int k = 0; k < 2; k++)
            for(int j = 0; j < 4 && hdr.on && hdr.corners[k] && (k == 0 || hdr.colour[1] != hdr.colour[0]); j++)
            {
                const int q = (int)(hdr.corner[k][j] * 256 + 0.5f);
                COLORREF& c = g.color[hdr.colour[k]][j];
                if(q < 256) c = ((c & 0xff) * q >> 8) | ((((c >> 8) & 0xff) * q >> 8) << 8) | ((((c >> 16) & 0xff) * q >> 8) << 16);
            }
        colour.reset(new COverlayGradient(g, typ));
        g.fadalpha = paint.fadalpha;
        for(int k = 0; k < 2; k++)
            for(int j = 0; j < 4; j++) g.color[hdr.colour[k]][j] = paint.color[hdr.colour[k]][j];
    }
    // the two colours of a fill that differ in light (the letters sung and those to come)
    if(hdr.on && (hdr.rel[0] < 1 || hdr.rel[1] < 1)) colour.reset(new COverlayScaled(std::move(colour), hdr.rel[0], hdr.rel[1]));

    if(made) PaintMade(fade);
    if(!rings) return;
    colour.reset(new COverlayBorders(std::move(colour), card(), body, hdr.on ? hdr.ring : NULL));
    if(bare) bare.reset(new COverlayBorders(std::move(bare), card(), body, hdr.on ? hdr.ring : NULL));
}

void PieceDraw::PaintMade(int fade)
{
    const double* const box = word.mPathBox;
    vsfm::made::Word w = { word.mpOverlayBuffer, (ptrdiff_t)2 * word.mOverlayWidth, corner.x, corner.y, word.mOverlayWidth, word.mOverlayHeight,
                           place.x / 8.0 + box[0], place.y / 8.0 + box[1], box[2] - box[0], box[3] - box[1] };
    w.letters = word.FrameFace(place.x, place.y, w.face, w.faceSize);
    if(sharp)
    {
        w.cover = word.mpSharp;
        w.pitch = (ptrdiff_t)2 * word.mSharpW;
        w.x += word.mSharpX;
        w.y += word.mSharpY;
        w.w = word.mSharpW;
        w.h = word.mSharpH;
    }
    const vsfm::made::Scene& scene = *Rasterizer::s_madeScene;
    std::unique_ptr<COverlayMade> made(new COverlayMade(*colour, card(), scene, w, typ, fade));
    info.film = made->film;
    const unsigned int dark = 0xff000000;
    if(hdr.on && made->film && blend == BLEND_NORMAL)
        bare.reset(new COverlayMade(*colour, card(), scene.Over(dark), w, typ, fade));
    colour = std::move(made);
}

// The clip that is a drawing and the matte of \mask: which of them the mixer puts on the coverage (COverlayAlpha), and
// which the colours take
void PieceDraw::Clip()
{
    const MOD_MOVEVC& clip = info.mod_vc;
    const bool group = paint.maskOn == 2;
    if(word.mLit.geo && (Rasterizer::DepthOf(spd.bits) || (group && (paint.matteChan > 5 || paint.matteCard)))) plane = CardPlane(word.mLit);
    onCard = group && paint.matteCard && paint.matteChan <= 5 && !plane.Flat();
    for(RasterizerNfo* n = &info; n; n = n == &info ? sharp.get() : NULL)
    {
        MOD_GRADIENT& g = n->mod_grad;
        Rasterizer::FindMatte(g, spd.bits);
        g.matteOwn = plane.Flat() ? NULL : &plane;
        for(int k = 0; k < 2; k++) g.matteFrom[k] = word.mMatteFrom[k];
    }
    // front, of a group that is in the picture already: neither goes over the other whole. behind, z: it goes onto the cards alone
    held = group && paint.matteChan >= MOD_GRADIENT::Front && info.mod_grad.matteUnder && info.mod_grad.matteDepth
           && blend != BLEND_GLASS && blend != BLEND_BLOOM && !colour->late() && !(typ == 0 && body && paint.raysK > 0 && paint.raysL > 0);
    underBody = typ == 2 && border && body && blend == BLEND_NORMAL && (rings || clip.feather || clip.tiles);
    // An opacity matte and a feather act together on the joint under an opaque fill.
    // RGB mattes still colour the rings in COverlayMasked.
    clipMatte = underBody && !held && (paint.maskOn == 1 ? !sharp && !paint.maskChan : group && paint.matteChan != 5 && !(sharp && onCard));
    clipped = clip.alphamask || clip.feather || clipMatte;
    // A group matte applies to the picture after the lens, if it is not on the card.
    if(!paint.maskOn || clipMatte || held || (sharp && group && !onCard)) return;
    colour.reset(new COverlayMasked(std::move(colour), card().mod_grad));
    if(bare) bare.reset(new COverlayMasked(std::move(bare), card().mod_grad));
}

// \light, on all but a shadow. Glass lights its bevel itself
void PieceDraw::Light()
{
    const Lit3D& card3d = word.mLit;
    if(!card3d.on || typ == 3) return;
    if(blend == BLEND_GLASS)
    {
        lights.reset(new COverlayLit(Colours(), card3d, info.mod_grad, &word));
        lit = lights.get();
        return;
    }
    colour.reset(lit = new COverlayLit(std::move(colour), card3d, card().mod_grad, &word));
    if(bare) bare.reset(new COverlayLit(std::move(bare), card3d, card().mod_grad, &word));
}

// \rays: drawn after the body, as light of its own (none in the occluder pass), in the line's colour before the HDR pass
// scales it. Of a word that goes through a lens or moves, the rays are those of the card as it is without them, which hides
// its share of them, and what is seen of them then goes the same way as the letters
void PieceDraw::Rays(const CRect& limit, vsfm::gpu::CanvasHost* canvas)
{
    rays = typ == 0 && body && paint.raysK > 0 && paint.raysL > 0 && blend != BLEND_BLOOM && Rasterizer::s_hdrPass >= 0
           && !(hdr.on && hdr.top == 0);
    if(!rays || !word.Softens()) return;
    // (all by the pixels of the overlay that is seen: the clip, the lights, the matte of a group, and the card's colours)
    COverlayAlpha clip(info, underBody, clipMatte);
    std::unique_ptr<COverlayLit> lamps;
    if(lit) lamps.reset(new COverlayLit(Colours(), word.mLit, info.mod_grad, &word));
    Colours seen;
    if(sharp)
    {
        const int right = info.xo - word.mSharpX - sharp->xo;
        const int down = info.yo - word.mSharpY - sharp->yo;
        seen.reset(new COverlayMoved(*colour, right, sharp->h - info.h - down, sharp->w, sharp->h));
        if(paint.maskOn == 2 && !clipMatte && !onCard) seen.reset(new COverlayMasked(std::move(seen), info.mod_grad));
    }
    const SharpCard card = { word.mpSharp + (border ? 1 : 0), CRect(CPoint(word.mSharpX, word.mSharpY), CSize(word.mSharpW, word.mSharpH)), &word };
#if VSFM_NATIVE_GPU
    if(canvas)
    {
        handed = true;
        offCanvas = hdr.on || !canvas->Smear(info, seen ? *seen : *colour, clipped ? &clip : NULL, lamps.get(), limit, card);
        return;
    }
#endif
    smeared.reset(new RaysLight);
    RECT none;
    DrawRays(&info, seen ? seen.get() : colour.get(), clipped ? &clip : NULL, body, limit, lamps.get(), NULL, 1, none, &card, smeared.get());
}

void PieceDraw::ThroughLens()
{
    if(!sharp) return;
    lit = NULL; // (it was the colours')
    const CPoint at(word.mSharpX, word.mSharpY);
    if(bare) bare = SoftColours(std::move(bare), *sharp, info, through, at, body, word);
    colour = SoftColours(std::move(colour), *sharp, info, through, at, body, word);
    if(paint.maskOn != 2 || clipMatte || held || onCard) return;
    colour.reset(new COverlayMasked(std::move(colour), info.mod_grad));
    if(bare) bare.reset(new COverlayMasked(std::move(bare), info.mod_grad));
}

// The HDR pass: (g-1)/(G-1) of the piece's light in linear terms, its coverage unchanged; the occluder pass: none of it.
// False: it adds nothing to the picture
bool PieceDraw::Scale()
{
    rayColour = colour.get();
    if(!hdr.on) return true;
    const float k = hdr.top;
    rayLight = k;
    switch(blend)
    {
    case BLEND_ADD:
    case BLEND_SCREEN:
    case BLEND_BLOOM:
        if(k == 0) return false;
        if(blend == BLEND_BLOOM)
        {
            info.hdrK = k; // on the finished glow
            break;
        }
        // fall through
    case BLEND_NORMAL:
        if(bare) colour.reset(new COverlayOfVideo(std::move(colour), std::move(bare), k));
        else colour.reset(new COverlayScaled(std::move(colour), k));
        break;
    case BLEND_GLASS:
        info.hdrK = k; // glass keeps what is seen through it
        break;
    default:
        info.hdrK = k; // the other modes change the light under them: on what they add to it (passLight)
        break;
    }
    return true;
}

// In place of Mix: to the canvas. False: it cannot go there. got: what of the frame will have changed
bool PieceDraw::Send(vsfm::gpu::CanvasHost& canvas, const CRect& limit, CRect& got)
{
#if VSFM_NATIVE_GPU
    if(offCanvas && !hdr.on) return false; // (it has said why)
    canvas.refused = rays && hdr.on ? "rays above white" : held ? "between the cards of a matte" : info.dither ? "dither" :
        info.film || colour->late() ? "colours that need the picture" : info.hdrK >= 0 ? "a mode above white" : Rasterizer::DepthOf(spd.bits) ? "a layer read by its depth" : NULL;
    if(canvas.refused) return false;
    COverlayAlpha clip(info, underBody, clipMatte);
    return canvas.Add(spd, info, word.mpOverlayBuffer, *colour, clipped ? &clip : NULL, lit, body, limit, rays, got);
#else
    return false;
#endif
}

// Onto the frame, inside limit. What of it has changed
CRect PieceDraw::Mix(const CRect& limit)
{
#ifdef VMOD_PLAIN_BATCH
    if(auto* batch = PlainBatch::Current())
    {
        // Only borrow the word's own interleaved coverage. Temporary
        // masks, custom paint and anything reading the target stay here.
        if(blend == BLEND_NORMAL && !rays && !held && !clipped && !lit && !sharp && !rings &&
           !paint.maskOn && !paint.made && !info.film && !info.dither && !hdr.on &&
           !Rasterizer::DepthOf(spd.bits) && !colour->late() && colour->plain() &&
           info.src == word.mpOverlayBuffer + 2*(size_t(info.yo)*word.mOverlayWidth+info.xo) &&
           info.s == info.src + (border ? 1 : 0))
        {
            const int split = info.Sung();
            uint64_t* id = nullptr;
#ifdef __EMSCRIPTEN__
            id = &word.mWebMask.id;
#endif
            if(batch->Add(info,body,split ? colour->getcolor1(0,0) : 0,
                          split<info.w ? colour->getcolor2(0,0) : 0,id)) return area;
        }
        batch->Finish();
    }
#endif
#ifdef VMOD_CSRI
#ifdef _M_X64
    if(spd.backup && !rays && !clipped && !held && blend==BLEND_NORMAL &&
       !Rasterizer::DepthOf(spd.bits) && DrawPlainVideo(info,colour.get(),body,*spd.backup)) return area;
#endif
    // Normal coverage, dither and clip mixers own independent rows.
    // Keep whole-piece preservation for paths that can bypass those
    // mixers. Bloom and rays save their own (wider) output at the end.
    const bool byRow = spd.backup && !rays && !held && blend != BLEND_GLASS && !info.mod_grad.maskOn &&
                       !info.mod_grad.borders && !colour->late() &&
                       info.fx>=0 && info.fy>=0 && info.w<=info.fw-info.fx && info.h<=info.fh-info.fy;
    if((blend == BLEND_BLOOM || byRow) && spd.backup && spd.backup->Prepare(info.fbits))
        info.backup = spd.backup;
    else if(blend != BLEND_BLOOM) spd.Preserve(area);
#endif
    COverlayAlpha clip(info, underBody, clipMatte);
    COverlayGetter* const alpha = clipped ? &clip : NULL;
    if(blend == BLEND_BLOOM)
    {
        CRect glow;
        DrawBloom(&info, colour.get(), alpha, body, limit, glow);
        return glow;
    }
    std::vector<DWORD> under;
    if(rays)
    {
        under.resize((size_t)info.w * info.h);
        for(int y = 0; y < info.h; y++)
            memcpy(&under[(size_t)info.w * y], (const byte*)info.fbits + (ptrdiff_t)info.pitch * (info.fy + y) + 4 * (ptrdiff_t)info.fx, 4 * (size_t)info.w);
    }
    const bool sse2 = vsfm::HasSSE2();
    MatteDepth* const deep = Rasterizer::DepthOf(spd.bits); // the word is itself read by how far away it is
    const int id = deep ? deep->Add(plane) : 0;
    if(held) DrawHeld(&info, colour.get(), alpha, body, deep, id);
    else if(blend == BLEND_GLASS) DrawGlass(&info, colour.get(), alpha, body, lit, rays || deep);
    else if(alpha && sse2) COverlayAlphaMixer<COverlayMixerSSE2>(&info, colour.get(), alpha).Draw(body);
    else if(alpha) COverlayAlphaMixer<COverlayMixer>(&info, colour.get(), alpha).Draw(body);
    else if(sse2) COverlayMixerSSE2(&info, colour.get()).Draw(body);
    else COverlayMixer(&info, colour.get()).Draw(body);
    if(deep && !held) NoteDepth(&info, colour.get(), alpha, body, *deep, id);
    if(!rays) return area;
#ifdef VMOD_CSRI
    if(spd.backup && spd.backup->Prepare(info.fbits)) info.backup = spd.backup;
#endif
    CRect got(0, 0, 0, 0);
    if(smeared) LayRays(&info, *smeared, limit, under.data(), rayLight, got);
    else DrawRays(&info, rayColour, alpha, body, limit, lit, under.data(), rayLight, got);
    return area | got;
}

// how many rings of \mbord a piece has
int Rasterizer::Rings(const MOD_GRADIENT& grad, int typ, bool fBorder) const
{
    return typ == 2 && fBorder && grad.borders && !mInnerOutlines.empty() ? grad.borders->count : 0;
}

// Render a piece of the word onto a surface, and give back what of it has changed.
// spd is the surface to render on.
// clipRect is a rectangular clip region to render inside.
// pAlphaMask is an alpha clipping mask.
// xsub and ysub are the place of the word on it, in eighths of a pixel.
// switchpts is an array of fill colours interlaced with coordinates.
//    switchpts[i*2] contains a colour and switchpts[i*2+1] contains the coordinate to use that colour from
// fBody tells whether to render the body of the subs.
// fBorder tells whether to render the border of the subs.
CRect Rasterizer::Draw(SubPicDesc& spd, CRect& clipRect, byte* pAlphaMask, int xsub, int ysub,
                       const DWORD* switchpts, bool fBody, bool fBorder, int typ, MOD_GRADIENT& mod_grad, MOD_MOVEVC& mod_vc, MOD_BLEND mod_blendMode)
{
    const CRect nothing(0, 0, 0, 0);
    const unsigned ditherAt = s_ditherAt++;
    // (on the frame's first walk too, which draws nothing: so this is known before anything is painted)
    if(mod_blendMode != BLEND_NORMAL || (typ == 0 && mod_grad.raysK > 0 && mod_grad.raysL > 0)) NotePictureRead();
    if(!switchpts || !fBody && !fBorder || s_noting) return nothing;
    if(mLit.castOnly) return nothing; // \cast2: only its shadow is seen

    // the frame inside the clip, and what of it the overlay covers. (x+4)>>3 rounds eighths to the nearest whole pixel
    const CRect inside = CRect(0, 0, spd.w, spd.h) & clipRect;
    const CPoint corner((xsub + mOffsetX + 4) >> 3, (ysub + mOffsetY + 4) >> 3);
    const CRect area = inside & CRect(corner, CSize(mOverlayWidth, mOverlayHeight));
    if(area.IsRectEmpty()) return nothing;
    if(DrawList* const list = DrawList::Current())
        if(list->Put(*this, spd, clipRect, pAlphaMask, CPoint(xsub, ysub), switchpts, fBody, fBorder, typ, mod_grad, mod_vc, mod_blendMode, ditherAt))
            return nothing;
    return DrawNow(spd, clipRect, pAlphaMask, xsub, ysub, switchpts, fBody, fBorder, typ, mod_grad, mod_vc, mod_blendMode, ditherAt);
}

CRect Rasterizer::DrawNow(SubPicDesc& spd, CRect& clipRect, byte* pAlphaMask, int xsub, int ysub, const DWORD* switchpts, bool fBody,
                          bool fBorder, int typ, MOD_GRADIENT& mod_grad, MOD_MOVEVC& mod_vc, MOD_BLEND mod_blendMode, unsigned ditherAt,
                          vsfm::gpu::CanvasHost* canvas, bool* sent)
{
    const CRect nothing(0, 0, 0, 0);
    if(sent) *sent = true; // (also where nothing is seen of it)
    const CRect inside = CRect(0, 0, spd.w, spd.h) & clipRect;
    const CPoint corner((xsub + mOffsetX + 4) >> 3, (ysub + mOffsetY + 4) >> 3);
    const CRect area = inside & CRect(corner, CSize(mOverlayWidth, mOverlayHeight));

    // Those that wait go below this, or are its matte. Glass waits on if this neither lies there nor looks further around:
    // for the matte of a group, for the picture as it was (tiles, rays) or for colours made from it. New glass sees to it itself
    if(!canvas) // (which sees to it before it draws)
    {
        if(mod_blendMode != BLEND_BLOOM || mod_grad.maskOn == 2) DrawGlowsAlone();
        if(mod_grad.maskOn == 2 || mod_vc.tiles || (s_madeScene && s_madeScene->video) ||
           (typ == 0 && mod_grad.raysK > 0 && mod_grad.raysL > 0)) DrawGlass();
        else if(mod_blendMode != BLEND_BLOOM && mod_blendMode != BLEND_GLASS) DrawGlass(spd.bits, &area);
    }

    // patch m006. moveable vector clip
    mod_vc.hfull = area.Height();
    mod_vc.curpos = area.TopLeft();
    mod_vc.alphamask = pAlphaMask ? pAlphaMask + (ptrdiff_t)spd.w * area.top + area.left : NULL;
    if(mod_vc.tiles) mod_vc.tiles->Save(area);

    CRect got = nothing;
    {
        PieceDraw piece(*this, spd, area, CPoint(xsub, ysub), corner, typ, fBody, fBorder, mod_grad, mod_blendMode);
        piece.Coverage(switchpts, mod_vc, clipRect.bottom, ditherAt);
        if(!piece.KeepSharp(switchpts)) return nothing;
        piece.Paint(switchpts);
        piece.Clip();
        piece.Light();
        piece.Rays(inside, canvas);
        piece.ThroughLens();
        if(!piece.Scale()) return nothing;
        if(!canvas) got = piece.Mix(inside);
        else *sent = piece.Send(*canvas, inside, got);
    }
#if !defined(_M_X64) && !defined(VMOD_SIMDE)
    // Remember to EMMS!
    // Rendering fails in funny ways if we don't do this.
    _mm_empty();
#endif
    return got;
}


#if 0
void Rasterizer::FillSolidRect(SubPicDesc& spd, int x, int y, int nWidth, int nHeight, DWORD lColor)
{
    bool fSSE2 = vsfm::HasSSE2();

    // Warning : lColor is AARRGGBB (same format as DirectX D3DCOLOR_ARGB)
    for(int wy = y; wy < y + nHeight; wy++)
    {
        DWORD* dst = (DWORD*)((BYTE*)spd.bits + spd.pitch * wy) + x;

        memsetd(dst, lColor, nWidth * 4);
    }
}
#else
void Rasterizer::FillSolidRect(SubPicDesc& spd, int x, int y, int nWidth, int nHeight, DWORD lColor)
{
#ifdef VMOD_CSRI
    spd.Preserve(CRect(x,y,x+nWidth,y+nHeight));
#endif
    for(int wy = y; wy < y + nHeight; wy++)
    {
        DWORD* dst = (DWORD*)((BYTE*)spd.bits + spd.pitch * wy) + x;

        for(int wt = 0; wt < nWidth; ++wt)
            dst[wt] = ColourOver(dst[wt], lColor, lColor >> 24);
    }
}
#endif

#ifdef _VSMOD // patch m006. moveable vector clip
MOD_MOVEVC::MOD_MOVEVC()
{
    clear();
}

void MOD_MOVEVC::clear()
{
    enable = false;
    size = CSize(0, 0);
    pos = CPoint(0, 0);
//	canvas = CSize(0,0);
    spd = CSize(0, 0);
    curpos = CPoint(0, 0);
    hfull = 0;
    alphamask = NULL;
    isInverse = false;
    feather = NULL;
    tiles = NULL;
}

byte MOD_MOVEVC::GetAlphaValue(int wx, int wy)
{
    if(feather)
    {
        const int x = curpos.x + wx, y = curpos.y + hfull - wy;
        if((unsigned)x >= (unsigned)spd.cx || (unsigned)y >= (unsigned)spd.cy) return 0;
        BYTE a = kCovered;
        if(!feather->x.empty())
        {
            a = (BYTE)(kCovered * feather->x[x] * feather->y[y] + 0.5f);
            if(feather->inverse) a = kCovered - a;
        }
        if(!a || !alphamask) return a;
        // Only the vector mask moves with \movevc.
        const int u = x - pos.x, v = y - pos.y;
        if((unsigned)u >= (unsigned)size.cx || (unsigned)v >= (unsigned)size.cy)
            return isInverse ? a : 0;
        return (BYTE)Of255(a * alphamask[(ptrdiff_t)(v - curpos.y) * spd.cx + u - curpos.x]);
    }
    if(!alphamask) return kCovered; // a matte alone
    byte alpham;
    if(!enable)
    {
//		return 0xFF;
        if((wx < 0) || (wx >= spd.cx)) return 0;
        if((wy <= 0) || (wy > spd.cy)) return 0;

        return alphamask[wx+((hfull-wy)*spd.cx)];
    }

    int xInCanvas = wx - pos.x + curpos.x;
    int yInCanvas = -pos.y + (hfull - wy) + curpos.y;

    //check if the point is in canvas, in case of crash
    if (xInCanvas < 0 || xInCanvas >= spd.cx)
        alpham = isInverse ? kCovered : 0; // assume content outside canvas is visible when using iclip
    else if (yInCanvas < 0 || yInCanvas >= spd.cy)
        alpham = isInverse ? kCovered : 0;
    else
        alpham = alphamask[wx - pos.x - pos.y*spd.cx + ((hfull - wy)*spd.cx)];

    return alpham;
}
#endif

RasterizerNfo::RasterizerNfo()
{
    hdrK = -1;
    share = film = false;
    fine[0] = fine[1] = NULL;
    dither = false;
    ditherX = ditherY = 0;
    /*
    w = 0;
    h = 0;
    spdw = 0;
    overlayp = 0;
    typ = 0;
    pitch = 0;
    color = 0;

    xo = 0;

    sw = NULL;
    s = NULL;
    src = NULL;
    dst = NULL;

    #ifdef _VSMOD
    mod_grad.clear();
    mod_vc.clear();
    #else
    am = NULL;
    #endif
    */
}
