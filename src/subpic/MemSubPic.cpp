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
#include "MemSubPic.h"
#include "../subtitles/Parallel.h"

// color conv
#define DEFINE_YUV_MATRIX(Kr,Kg,Kb) {                        \
    {   Kr            ,  Kg           ,   Kb            , 0},\
    {  -Kr /((1-Kb)*2), -Kg/((1-Kb)*2),(1-Kb)/((1-Kb)*2), 0},\
    {(1-Kr)/((1-Kr)*2), -Kg/((1-Kr)*2),  -Kb /((1-Kr)*2), 0} \
}

//YUV to RGB: INV stand for inverse
#define DEFINE_YUV_MATRIX_INV(Kr,Kg,Kb) {       \
    {   1,  0             ,  2*(1-Kr)      , 0},\
    {   1, -2*(1-Kb)*Kb/Kg, -2*(1-Kr)*Kr/Kg, 0},\
    {   1,  2*(1-Kb)      ,  0             , 0} \
}

const float MATRIX_BT_601[3][4] = DEFINE_YUV_MATRIX(0.299f, 0.587f, 0.114f);
const float MATRIX_BT_601_INV[3][4] = DEFINE_YUV_MATRIX_INV(0.299f, 0.587f, 0.114f);
const float MATRIX_BT_709[3][4] = DEFINE_YUV_MATRIX(0.2126f, 0.7152f, 0.0722f);
const float MATRIX_BT_709_INV[3][4] = DEFINE_YUV_MATRIX_INV(0.2126f, 0.7152f, 0.0722f);
const float MATRIX_BT_2020[3][4] = DEFINE_YUV_MATRIX(0.2627f, 0.678f, 0.0593f);
const float MATRIX_BT_2020_INV[3][4] = DEFINE_YUV_MATRIX_INV(0.2627f, 0.678f, 0.0593f);
const int YUV_PC[3][4] = {
    {255,   0,   0,   0},
    {  0, 255,   0, 128},
    {  0,   0, 255, 128}
};
const int YUV_TV[3][4] = {
    {219,   0,   0,  16},
    {  0, 224,   0, 128},
    {  0,   0, 224, 128}
};
unsigned char Clip_base[256*3];
unsigned char* Clip = Clip_base + 256;

int c2y_cyb;
int c2y_cyg;
int c2y_cyr;
int c2y_cu;
int c2y_cv;

int y2c_cbu;
int y2c_cgu;
int y2c_cgv;
int y2c_crv;

int c2y_yb[256];
int c2y_yg[256];
int c2y_yr[256];

int y2c_bu[256];
int y2c_gu[256];
int y2c_gv[256];
int y2c_rv[256];

int cy_cy;
int cy_cy2;

bool fColorConvInitOK = false;
const float(*MATRIX)[4] = MATRIX_BT_601;
const float(*MATRIX_INV)[4] = MATRIX_BT_601_INV;
const int(*RANGE)[4] = YUV_TV;
// ColorConvInitOther re-initializes the shared YUV<->RGB LUTs. Callers invoke
// it per CMemSubPic from the render thread, so the statics below guard both the
// "did the params actually change?" check and the LUT rewrite.
static CCritSec s_csColorConv;
static int s_lastYCbCrMatrix = -1;
static int s_lastYCbCrRange = -1;

// held while the tables are used, so that no other picture's matrix comes in between (from Masaiki's fork, 200d7172)
CCritSec& GetColorConvLock()
{
    return s_csColorConv;
}

void ColorConvInitOther(int inYCbCrMatrix, int inYCbCrRange)
{
    CAutoLock lock(&s_csColorConv);

    // Re-initialize only when the matrix/range actually changes. This used to
    // be a one-shot guarded by fColorConvInitOK, which locked the conversion to
    // whichever matrix the first subtitle happened to use for the whole session
    // — so the DirectShow path (defaulting to BT601/TV) never honored a
    // script-declared matrix. AUTO and unknown values fall back to BT601/TV. From Masaiki's fork of VSFilterMod,
    // 822c64f9.
    if(inYCbCrMatrix == s_lastYCbCrMatrix && inYCbCrRange == s_lastYCbCrRange)
        return;

    if(inYCbCrMatrix == YCbCrMatrix_BT709)
    {
        MATRIX = MATRIX_BT_709;
        MATRIX_INV = MATRIX_BT_709_INV;
    }
    else if(inYCbCrMatrix == YCbCrMatrix_BT2020)
    {
        MATRIX = MATRIX_BT_2020;
        MATRIX_INV = MATRIX_BT_2020_INV;
    }
    else // BT601, AUTO, unknown -> BT601
    {
        MATRIX = MATRIX_BT_601;
        MATRIX_INV = MATRIX_BT_601_INV;
    }

    if(inYCbCrRange == YCbCrRange_PC)
    {
        RANGE = YUV_PC;
    }
    else // TV, AUTO, unknown -> TV
    {
        RANGE = YUV_TV;
    }

    cy_cy = int(255.0 / RANGE[0][0] * 65536 + 0.5);
    cy_cy2 = int(255.0 / RANGE[0][0] * 32768 + 0.5);
    c2y_cyb = int(MATRIX[0][2] * RANGE[0][0] / 255 * 65536 + 0.5);
    c2y_cyg = int(MATRIX[0][1] * RANGE[0][0] / 255 * 65536 + 0.5);
    c2y_cyr = int(MATRIX[0][0] * RANGE[0][0] / 255 * 65536 + 0.5);
    c2y_cu = int(1.0 / (MATRIX_INV[2][1] * 255 / RANGE[1][1]) * 1024 + 0.5);
    c2y_cv = int(1.0 / (MATRIX_INV[0][2] * 255 / RANGE[2][2]) * 1024 + 0.5);

    y2c_cbu = int((MATRIX_INV[2][1] * 255 / RANGE[1][1]) * 65536 + 0.5);
    y2c_cgu = int(MATRIX_INV[2][1] * 255 / RANGE[1][1] * (MATRIX[0][2] / MATRIX[0][1]) * 65536 + 0.5);
    y2c_cgv = int(MATRIX_INV[0][2] * 255 / RANGE[2][2] * (MATRIX[0][0] / MATRIX[0][1]) * 65536 + 0.5);
    y2c_crv = int((MATRIX_INV[0][2] * 255 / RANGE[2][2]) * 65536 + 0.5);

    int i;

    for(i = 0; i < 256; i++)
    {
        Clip_base[i] = 0;
        Clip_base[i+256] = i;
        Clip_base[i+512] = 255;
    }

    for(i = 0; i < 256; i++)
    {
        c2y_yb[i] = c2y_cyb * i;
        c2y_yg[i] = c2y_cyg * i;
        c2y_yr[i] = c2y_cyr * i;

        y2c_bu[i] = y2c_cbu * (i - 128);
        y2c_gu[i] = y2c_cgu * (i - 128);
        y2c_gv[i] = y2c_cgv * (i - 128);
        y2c_rv[i] = y2c_crv * (i - 128);
    }

    s_lastYCbCrMatrix = inYCbCrMatrix;
    s_lastYCbCrRange = inYCbCrRange;
    fColorConvInitOK = true;
}
void ColorConvInit()
{
    ColorConvInitOther(YCbCrMatrix_BT601, YCbCrRange_TV);
}
 
static bool IsYUV(int type)
{
    return type == MSP_YUY2 || type == MSP_YV12 || type == MSP_IYUV || type == MSP_AYUV
        || type == MSP_NV12 || type == MSP_P010 || type == MSP_P016 || type == MSP_YV16 || type == MSP_YV24;
}

// The tables above, held from Hold() to the end of the block
struct ColorTables
{
    bool held;
    ColorTables() : held(false) {}
    ~ColorTables() { if(held) s_csColorConv.Unlock(); }
    void Hold() { s_csColorConv.Lock(); held = true; }
};

// A sample of P010 or P016, which lie at the top of 16 bits: the video keeps its depth beneath a subtitle, whose own
// colours have 8 bits
static __forceinline WORD Sample16(int v, int type)
{
    if(type == MSP_P010) v = (v + 32) & ~63;
    const int most = type == MSP_P010 ? 0xffc0 : 0xffff;
    return (WORD)(v < 0 ? 0 : v > most ? most : v);
}

//
// CMemSubPic
//

CMemSubPic::CMemSubPic(SubPicDesc& spd, int inYCbCrMatrix, int inYCbCrRange)
    : m_spd(spd)
    , m_eYCbCrMatrix(inYCbCrMatrix)
    , m_eYCbCrRange(inYCbCrRange)
{
    m_maxsize.SetSize(spd.w, spd.h);
    m_rcDirty.SetRect(0, 0, spd.w, spd.h);
}

CMemSubPic::~CMemSubPic()
{
    delete [] m_spd.bits, m_spd.bits = NULL;
}

// ISubPic

STDMETHODIMP_(void*) CMemSubPic::GetObject()
{
    return (void*)&m_spd;
}

STDMETHODIMP CMemSubPic::GetDesc(SubPicDesc& spd)
{
    spd.type = m_spd.type;
    spd.w = m_size.cx;
    spd.h = m_size.cy;
    spd.bpp = m_spd.bpp;
    spd.pitch = m_spd.pitch;
    spd.bits = m_spd.bits;
    spd.bitsU = m_spd.bitsU;
    spd.bitsV = m_spd.bitsV;
    spd.vidrect = m_vidrect;

    return S_OK;
}

STDMETHODIMP CMemSubPic::CopyTo(ISubPic* pSubPic)
{
    HRESULT hr;
    if(FAILED(hr = __super::CopyTo(pSubPic)))
        return hr;

    SubPicDesc src, dst;
    if(FAILED(GetDesc(src)) || FAILED(pSubPic->GetDesc(dst)))
        return E_FAIL;

    int w = m_rcDirty.Width(), h = m_rcDirty.Height();

    BYTE* s = (BYTE*)src.bits + src.pitch * m_rcDirty.top + m_rcDirty.left * 4;
    BYTE* d = (BYTE*)dst.bits + dst.pitch * m_rcDirty.top + m_rcDirty.left * 4;

    for(ptrdiff_t j = 0; j < h; j++, s += src.pitch, d += dst.pitch)
        memcpy(d, s, w * 4);

    return S_OK;
}

STDMETHODIMP CMemSubPic::ClearDirtyRect(DWORD color)
{
    if(m_rcDirty.IsRectEmpty())
        return S_FALSE;

    BYTE* p = (BYTE*)m_spd.bits + m_spd.pitch * m_rcDirty.top + m_rcDirty.left * (m_spd.bpp >> 3);
    for(ptrdiff_t j = 0, h = m_rcDirty.Height(); j < h; j++, p += m_spd.pitch)
    {
//

        int w = m_rcDirty.Width();
#ifdef _WIN64
        memsetd(p, color, w * 4); // nya
#else
        __asm
        {
            mov eax, color
            mov ecx, w
            mov edi, p
            cld
            rep stosd
        }
#endif
    }

    m_rcDirty.SetRectEmpty();

    return S_OK;
}

STDMETHODIMP CMemSubPic::Lock(SubPicDesc& spd)
{
    return GetDesc(spd);
}

STDMETHODIMP CMemSubPic::Unlock(RECT* pDirtyRect)
{
    // what was drawn is within the picture, whatever size the provider says
    m_rcDirty = pDirtyRect ? *pDirtyRect : CRect(0, 0, m_spd.w, m_spd.h);
    m_rcDirty &= CRect(0, 0, m_spd.w, m_spd.h);

    if(m_rcDirty.IsRectEmpty())
        return S_OK;

    ColorTables tables;

    if(IsYUV(m_spd.type))
    {
        // Keep the current matrix stable until all conversion bands have joined.
        tables.Hold();
        ColorConvInitOther(m_eYCbCrMatrix, m_eYCbCrRange);

        if(m_spd.type != MSP_AYUV && m_spd.type != MSP_YV24)
        {
            m_rcDirty.left &= ~1;
            m_rcDirty.right = (m_rcDirty.right + 1)&~1;

            // 4:2:2 has a chroma sample for every row
            const bool rowPairs = m_spd.type != MSP_YUY2 && m_spd.type != MSP_YV16;

            if(rowPairs)
            {
                m_rcDirty.top &= ~1;
                m_rcDirty.bottom = (m_rcDirty.bottom + 1)&~1;
            }

            // pixels go in pairs (and rows too, but in 4:2:2): rounded out, a pair still ends within the picture, so an
            // odd last column (or row) is left as it is
            m_rcDirty &= CRect(0, 0, m_spd.w & ~1, rowPairs ? m_spd.h & ~1 : m_spd.h);
            if(m_rcDirty.IsRectEmpty())
                return S_OK;
        }
    }

    int w = m_rcDirty.Width(), h = m_rcDirty.Height();

    BYTE* top = (BYTE*)m_spd.bits + m_spd.pitch * m_rcDirty.top + m_rcDirty.left * 4;
    BYTE* bottom = top + m_spd.pitch * h;

    if(m_spd.type == MSP_RGB16)
    {
        for(; top < bottom ; top += m_spd.pitch)
        {
            DWORD* s = (DWORD*)top;
            DWORD* e = s + w;
            for(; s < e; s++)
            {
                *s = ((*s >> 3) & 0x1f000000) | ((*s >> 8) & 0xf800) | ((*s >> 5) & 0x07e0) | ((*s >> 3) & 0x001f);
//				*s = (*s&0xff000000)|((*s>>8)&0xf800)|((*s>>5)&0x07e0)|((*s>>3)&0x001f);
            }
        }
    }
    else if(m_spd.type == MSP_RGB15)
    {
        for(; top < bottom; top += m_spd.pitch)
        {
            DWORD* s = (DWORD*)top;
            DWORD* e = s + w;
            for(; s < e; s++)
            {
                *s = ((*s >> 3) & 0x1f000000) | ((*s >> 9) & 0x7c00) | ((*s >> 6) & 0x03e0) | ((*s >> 3) & 0x001f);
//				*s = (*s&0xff000000)|((*s>>9)&0x7c00)|((*s>>6)&0x03e0)|((*s>>3)&0x001f);
            }
        }
    }
    else if(m_spd.type == MSP_YUY2 || m_spd.type == MSP_YV12 || m_spd.type == MSP_IYUV
            || m_spd.type == MSP_NV12 || m_spd.type == MSP_P010 || m_spd.type == MSP_P016
            || m_spd.type == MSP_YV16)
    {
        vsfm::ParallelRows(h,w,[&](int first, int last) {
            for(int row=first; row<last; ++row)
            {
                BYTE* s = top + (ptrdiff_t)row*m_spd.pitch;
                BYTE* e = s + w * 4;
                for(; s < e; s += 8) // ARGB ARGB -> AxYU AxYV
                {
                    if((s[3] + s[7]) < 0x1fe)
                    {
                        s[1] = (c2y_yb[s[0]] + c2y_yg[s[1]] + c2y_yr[s[2]] + (RANGE[0][3] << 16) + 0x8000) >> 16;
                        s[5] = (c2y_yb[s[4]] + c2y_yg[s[5]] + c2y_yr[s[6]] + (RANGE[0][3] << 16) + 0x8000) >> 16;

                        int scaled_y = (s[1] + s[5] - RANGE[0][3]*2) * cy_cy2;

                        s[0] = Clip[(((((s[0] + s[4]) << 15) - scaled_y) >> 10) * c2y_cu + (RANGE[1][3] << 16) + 0x8000) >> 16];
                        s[4] = Clip[(((((s[2] + s[6]) << 15) - scaled_y) >> 10) * c2y_cv + (RANGE[2][3] << 16) + 0x8000) >> 16];
                    }
                    else
                    {
                        s[1] = s[5] = RANGE[0][3];
                        s[0] = RANGE[1][3], s[4] = RANGE[2][3];
                    }
                }
            }
        },16,131072);
    }
    else if(m_spd.type == MSP_AYUV || m_spd.type == MSP_YV24)
    {
        vsfm::ParallelRows(h,w,[&](int first, int last) {
            for(int row=first; row<last; ++row)
            {
                BYTE* s = top + (ptrdiff_t)row*m_spd.pitch;
                BYTE* e = s + w * 4;
                for(; s < e; s += 4) // ARGB -> AYUV
                {
                    if(s[3] < 0xff)
                    {
                        int y = (c2y_yb[s[0]] + c2y_yg[s[1]] + c2y_yr[s[2]] + (RANGE[0][3] << 16) + 0x8000) >> 16;
                        int scaled_y = (y - RANGE[0][3]) * cy_cy; // one pixel's luma: its black level once
                        s[1] = Clip[((((s[0] << 16) - scaled_y) >> 10) * c2y_cu + (RANGE[1][3] << 16) + 0x8000) >> 16];
                        s[0] = Clip[((((s[2] << 16) - scaled_y) >> 10) * c2y_cv + (RANGE[2][3] << 16) + 0x8000) >> 16];
                        s[2] = y;
                    }
                    else
                    {
                        s[0] = RANGE[2][3], s[1] = RANGE[1][3];
                        s[2] = RANGE[0][3];
                    }
                }
            }
        },16,131072);
    }

    return S_OK;
}

#ifdef _WIN64
// For CPUID usage
#include "../dsutil/vd.h"
#include <emmintrin.h>
#endif
STDMETHODIMP CMemSubPic::AlphaBlt(RECT* pSrc, RECT* pDst, SubPicDesc* pTarget)
{
    ASSERT(pTarget);

    if(!pSrc || !pDst || !pTarget)
        return E_POINTER;

    const SubPicDesc& src = m_spd;
    SubPicDesc dst = *pTarget; // copy, because we might modify it

    if(src.type != dst.type)
        return E_INVALIDARG;

    CRect rs(*pSrc), rd(*pDst);

    if(dst.h < 0)
    {
        dst.h = -dst.h;
        rd.bottom = dst.h - rd.bottom;
        rd.top = dst.h - rd.top;
    }

    if(rs.Width() != rd.Width() || rs.Height() != abs(rd.Height()))
        return E_INVALIDARG;

    int w = rs.Width(), h = rs.Height();

    // the range this picture was converted to, maybe frames ago
    ColorTables tables;
    if(IsYUV(dst.type))
    {
        tables.Hold();
        ColorConvInitOther(m_eYCbCrMatrix, m_eYCbCrRange);
    }

    BYTE* s = (BYTE*)src.bits + src.pitch * rs.top + rs.left * 4;
    BYTE* d = (BYTE*)dst.bits + dst.pitch * rd.top + ((rd.left * dst.bpp) >> 3);

    if(rd.top > rd.bottom)
    {
        if(dst.type == MSP_RGB32 || dst.type == MSP_RGB24
           || dst.type == MSP_RGB16 || dst.type == MSP_RGB15
           || dst.type == MSP_YUY2 || dst.type == MSP_AYUV
           || dst.type == MSP_P010 || dst.type == MSP_P016)
        {
            d = (BYTE*)dst.bits + dst.pitch * (rd.top - 1) + (rd.left * dst.bpp >> 3);
        }
        else if(dst.type == MSP_YV12 || dst.type == MSP_IYUV || dst.type == MSP_NV12
                || dst.type == MSP_YV16 || dst.type == MSP_YV24)
        {
            d = (BYTE*)dst.bits + dst.pitch * (rd.top - 1) + (rd.left * 8 >> 3);
        }
        else
        {
            return E_NOTIMPL;
        }

        dst.pitch = -dst.pitch;
    }

    for(ptrdiff_t j = 0; j < h; j++, s += src.pitch, d += dst.pitch)
    {
        if(dst.type == MSP_RGBA)
        {
            BYTE* s2 = s;
            BYTE* s2end = s2 + w * 4;
            DWORD* d2 = (DWORD*)d;
            for(; s2 < s2end; s2 += 4, d2++)
            {
                if(s2[3] < 0xff)
                {
                    DWORD bd = 0x00000100 - ((DWORD) s2[3]);
                    DWORD B = ((*((DWORD*)s2) & 0x000000ff) << 8) / bd;
                    DWORD V = ((*((DWORD*)s2) & 0x0000ff00) / bd) << 8;
                    DWORD R = (((*((DWORD*)s2) & 0x00ff0000) >> 8) / bd) << 16;
                    *d2 = B | V | R
                          | (0xff000000 - (*((DWORD*)s2) & 0xff000000)) & 0xff000000;
                }
            }
        }
        else if(dst.type == MSP_RGB32 || dst.type == MSP_AYUV)
        {
            BYTE* s2 = s;
            BYTE* s2end = s2 + w * 4;

            DWORD* d2 = (DWORD*)d;
            for(; s2 < s2end; s2 += 4, d2++)
            {
                if(s2[3] < 0xff)
                {
                    *d2 = ((((*d2 & 0x00ff00ff) * s2[3]) >> 8) + (*((DWORD*)s2) & 0x00ff00ff) & 0x00ff00ff)
                          | ((((*d2 & 0x0000ff00) * s2[3]) >> 8) + (*((DWORD*)s2) & 0x0000ff00) & 0x0000ff00);
                }
            }
        }
        else if(dst.type == MSP_RGB24)
        {
            BYTE* s2 = s;
            BYTE* s2end = s2 + w * 4;
            BYTE* d2 = d;
            for(; s2 < s2end; s2 += 4, d2 += 3)
            {
                if(s2[3] < 0xff)
                {
                    d2[0] = ((d2[0] * s2[3]) >> 8) + s2[0];
                    d2[1] = ((d2[1] * s2[3]) >> 8) + s2[1];
                    d2[2] = ((d2[2] * s2[3]) >> 8) + s2[2];
                }
            }
        }
        else if(dst.type == MSP_RGB16)
        {
            BYTE* s2 = s;
            BYTE* s2end = s2 + w * 4;
            WORD* d2 = (WORD*)d;
            for(; s2 < s2end; s2 += 4, d2++)
            {
                if(s2[3] < 0x1f)
                {

                    *d2 = (WORD)((((((*d2 & 0xf81f) * s2[3]) >> 5) + (*(DWORD*)s2 & 0xf81f)) & 0xf81f)
                                 | (((((*d2 & 0x07e0) * s2[3]) >> 5) + (*(DWORD*)s2 & 0x07e0)) & 0x07e0));
                }
            }
        }
        else if(dst.type == MSP_RGB15)
        {
            BYTE* s2 = s;
            BYTE* s2end = s2 + w * 4;
            WORD* d2 = (WORD*)d;
            for(; s2 < s2end; s2 += 4, d2++)
            {
                if(s2[3] < 0x1f)
                {
                    *d2 = (WORD)((((((*d2 & 0x7c1f) * s2[3]) >> 5) + (*(DWORD*)s2 & 0x7c1f)) & 0x7c1f)
                                 | (((((*d2 & 0x03e0) * s2[3]) >> 5) + (*(DWORD*)s2 & 0x03e0)) & 0x03e0));
                }
            }
        }
        else if(dst.type == MSP_YUY2)
        {
            unsigned int ia, c;
#ifdef _WIN64
            // CPUID from VDub
            bool fSSE2 = !!(g_cpuid.m_flags & CCpuID::sse2);
#endif
            DWORD* d2 = (DWORD*)d;

            BYTE* s2 = s;
            BYTE* s2end = s2 + w * 4;
            static const __int64 _8181 = 0x0080001000800010i64;

            for(; s2 < s2end; s2 += 8, d2++)
            {
                ia = (s2[3] + s2[7]) >> 1;
                if(ia < 0xff)
                {
                    c = (s2[4] << 24) | (s2[5] << 16) | (s2[0] << 8) | s2[1]; // (v<<24)|(y2<<16)|(u<<8)|y1;
#ifdef _WIN64
                    if(fSSE2)
                    {
                        ia = (ia << 24) | (s2[7] << 16) | (ia << 8) | s2[3];
                        // SSE2
                        __m128i mm_zero = _mm_setzero_si128();
                        __m128i mm_8181 = _mm_move_epi64(_mm_cvtsi64_si128(_8181));
                        __m128i mm_c = _mm_cvtsi32_si128(c);
                        mm_c = _mm_unpacklo_epi8(mm_c, mm_zero);
                        __m128i mm_d = _mm_cvtsi32_si128(*d2);
                        mm_d = _mm_unpacklo_epi8(mm_d, mm_zero);
                        __m128i mm_a = _mm_cvtsi32_si128(ia);
                        mm_a = _mm_unpacklo_epi8(mm_a, mm_zero);
                        mm_a = _mm_srli_epi16(mm_a, 1);
                        mm_d = _mm_sub_epi16(mm_d, mm_8181);
                        mm_d = _mm_mullo_epi16(mm_d, mm_a);
                        mm_d = _mm_srai_epi16(mm_d, 7);
                        mm_d = _mm_adds_epi16(mm_d, mm_c);
                        mm_d = _mm_packus_epi16(mm_d, mm_d);
                        *d2 = (DWORD)_mm_cvtsi128_si32(mm_d);
                    }
                    else
                    {
                        // YUY2 colorspace fix. rewrited from sse2 asm
                        DWORD y1 = (DWORD)(((((*d2 & 0xff) - 0x10) * (s2[3] >> 1)) >> 7) + s2[1]) & 0xff;	// y1
                        DWORD uu = (DWORD)((((((*d2 >> 8) & 0xff) - 0x80) * (ia >> 1)) >> 7) + s2[0]) & 0xff;	// u
                        DWORD y2 = (DWORD)((((((*d2 >> 16) & 0xff) - 0x10) * (s2[7] >> 1)) >> 7) + s2[5]) & 0xff;	// y2
                        DWORD vv = (DWORD)((((((*d2 >> 24) & 0xff) - 0x80) * (ia >> 1)) >> 7) + s2[4]) & 0xff;		// v
                        *d2 = (y1) | (uu << 8) | (y2 << 16) | (vv << 24);
                    }

#else
                    ia = (ia << 24) | (s2[7] << 16) | (ia << 8) | s2[3];
                    __asm
                    {
                        mov			esi, s2
                        mov			edi, d2
                        pxor		mm0, mm0
                        movq		mm1, _8181
                        movd		mm2, c
                        punpcklbw	mm2, mm0
                        movd		mm3, [edi]
                        punpcklbw	mm3, mm0
                        movd		mm4, ia
                        punpcklbw	mm4, mm0
                        psrlw		mm4, 1
                        psubsw		mm3, mm1
                        pmullw		mm3, mm4
                        psraw		mm3, 7
                        paddsw		mm3, mm2
                        packuswb	mm3, mm3
                        movd		[edi], mm3
                    };
#endif
                }
            }
        }
        else if(dst.type == MSP_YV12 || dst.type == MSP_IYUV || dst.type == MSP_NV12 || dst.type == MSP_YV16)
        {
            BYTE* s2 = s;
            BYTE* s2end = s2 + w * 4;
            BYTE* d2 = d;
            for(; s2 < s2end; s2 += 4, d2++)
            {
                if(s2[3] < 0xff)
                {
                    d2[0] = (((d2[0] - RANGE[0][3]) * s2[3]) >> 8) + s2[1];
                }
            }
        }
        else if(dst.type == MSP_P010 || dst.type == MSP_P016)
        {
            const BYTE* s2 = s;
            const BYTE* s2end = s2 + w * 4;
            WORD* d2 = (WORD*)d;
            const int zero = RANGE[0][3] << 8;
            for(; s2 < s2end; s2 += 4, d2++)
                if(s2[3] < 0xff)
                    d2[0] = Sample16((d2[0] - zero) * s2[3] / 255 + (s2[1] << 8), dst.type);
        }
        else if (dst.type == MSP_YV24)
        {
            BYTE* s2 = s;
            BYTE* s2end = s2 + w * 4;
            BYTE* d2 = d;
            for (; s2 < s2end; s2 += 4, d2++)
            {
                if (s2[3] < 0xff)
                    d2[0] = (((d2[0] - RANGE[0][3]) * s2[3]) >> 8) + s2[2];
            }
        }
        else
        {
            return E_NOTIMPL;
        }
    }

    dst.pitch = abs(dst.pitch);

    if(dst.type == MSP_YV12 || dst.type == MSP_IYUV || dst.type == MSP_YV16 || dst.type == MSP_YV24)
    {
        int h_loop = h;
        if (dst.type == MSP_YV12 || dst.type == MSP_IYUV)
            h_loop = h / 2;

        if(!dst.pitchUV)
        {
            if (dst.type == MSP_YV24)
                dst.pitchUV = dst.pitch;
            else
                dst.pitchUV = dst.pitch / 2;
        }

        BYTE* ss[2];
        ss[0] = (BYTE*)src.bits + src.pitch * rs.top + rs.left * 4;
        ss[1] = ss[0] + 4;

        if(!dst.bitsU || !dst.bitsV)
        {
            dst.bitsU = (BYTE*)dst.bits + dst.pitch * dst.h;
            
            int u_height = dst.h;
            if (dst.type == MSP_YV12 || dst.type == MSP_IYUV)
                u_height = dst.h / 2;

            dst.bitsV = dst.bitsU + dst.pitchUV * u_height;

            if(dst.type == MSP_YV12)
            {
                BYTE* p = dst.bitsU;
                dst.bitsU = dst.bitsV;
                dst.bitsV = p;
            }
        }

        BYTE* dd[2];
        int v_shift = (dst.type == MSP_YV12 || dst.type == MSP_IYUV) ? 1 : 0;
        int h_shift = (dst.type == MSP_YV24) ? 0 : 1;

        dd[0] = dst.bitsU + dst.pitchUV * (rd.top >> v_shift) + (rd.left >> h_shift);
        dd[1] = dst.bitsV + dst.pitchUV * (rd.top >> v_shift) + (rd.left >> h_shift);

        if(rd.top > rd.bottom)
        {
            dd[0] = dst.bitsU + dst.pitchUV * ((rd.top >> v_shift) - 1) + (rd.left >> h_shift);
            dd[1] = dst.bitsV + dst.pitchUV * ((rd.top >> v_shift) - 1) + (rd.left >> h_shift);
            dst.pitchUV = -dst.pitchUV;
        }

        int src_pitch_step = src.pitch;
        if (dst.type == MSP_YV12 || dst.type == MSP_IYUV)
            src_pitch_step *= 2;

        for(ptrdiff_t i = 0; i < 2; i++)
        {
            s = ss[i];
            d = dd[i];
            BYTE* is = ss[1-i];

            if (dst.type == MSP_YV24 && i == 1)
                s = ss[0];

            for(ptrdiff_t j = 0; j < h_loop; j++, s += src_pitch_step, d += dst.pitchUV, is += src_pitch_step)
            {
                BYTE* s2 = s;
                BYTE* s2end = s2 + w * 4;
                BYTE* d2 = d;
                BYTE* is2 = is;
                if (dst.type == MSP_YV24)
                {
                    int offset = (i == 0) ? 1 : 0;

                    for (; s2 < s2end; s2 += 4, d2++)
                    {
                        if (s2[3] < 0xff)
                            *d2 = (((*d2 - RANGE[i + 1][3]) * s2[3]) >> 8) + s2[offset];
                    }
                }
                else
                {
                    for (; s2 < s2end; s2 += 8, d2++, is2 += 8)
                    {
                        unsigned int ia;
                        int val;
                        
                        if (dst.type == MSP_YV16)
                        {
                            ia = (s2[3] + is2[3]) >> 1;
                            val = s2[0];
                        }
                        else
                        {
                            ia = (s2[3] + s2[3 + src.pitch] + is2[3] + is2[3 + src.pitch]) >> 2;
                            val = (s2[0] + s2[src.pitch]) >> 1;
                        }

                        if (ia < 0xff)
                            *d2 = (((*d2 - RANGE[i + 1][3]) * ia) >> 8) + val;
                    }
                }
            }
        }
    }
    else if(dst.type == MSP_NV12)
    {
        // one plane of U and V in turn (NV12 and the two below from Masaiki's fork of VSFilterMod, fa5335d8)
        int h2 = h / 2;

        BYTE* ss[2];
        ss[0] = (BYTE*)src.bits + src.pitch * rs.top + rs.left * 4;
        ss[1] = ss[0] + 4;

        if(!dst.bitsU)
        {
            dst.bitsU = (BYTE*)dst.bits + dst.pitch * dst.h;
        }

        BYTE* dd[2];
        dd[0] = dst.bitsU + dst.pitch * rd.top / 2 + rd.left;
        if(rd.top > rd.bottom)
        {
            dd[0] = dst.bitsU + dst.pitch * (rd.top / 2 - 1) + rd.left;
            dst.pitch = -dst.pitch;
        }
        dd[1] = dd[0] + 1;

        for(ptrdiff_t i = 0; i < 2; i++)
        {
            s = ss[i];
            d = dd[i];
            BYTE* is = ss[1-i];
            for(ptrdiff_t j = 0; j < h2; j++, s += src.pitch * 2, d += dst.pitch, is += src.pitch * 2)
            {
                const BYTE* s2 = s;
                const BYTE* s2end = s2 + w * 4;
                BYTE* d2 = d;
                const BYTE* is2 = is;
                for(; s2 < s2end; s2 += 8, d2 += 2, is2 += 8)
                {
                    unsigned int ia = (s2[3] + s2[3+src.pitch] + is2[3] + is2[3+src.pitch]) >> 2;
                    if(ia < 0xff)
                    {
                        *d2 = (((*d2 - RANGE[i+1][3]) * ia) >> 8) + ((s2[0] + s2[src.pitch]) >> 1);
                    }
                }
            }
        }
    }
    else if(dst.type == MSP_P010 || dst.type == MSP_P016)
    {
        int h2 = h / 2;

        BYTE* ss[2];
        ss[0] = (BYTE*)src.bits + src.pitch * rs.top + rs.left * 4;
        ss[1] = ss[0] + 4;

        if(!dst.bitsU)
        {
            dst.bitsU = (BYTE*)dst.bits + dst.pitch * dst.h;
        }

        BYTE* dd[2];
        dd[0] = dst.bitsU + dst.pitch * rd.top / 2 + rd.left * 2;
        if(rd.top > rd.bottom)
        {
            dd[0] = dst.bitsU + dst.pitch * (rd.top / 2 - 1) + rd.left * 2;
            dst.pitch = -dst.pitch;
        }
        dd[1] = dd[0] + 2;

        for(ptrdiff_t i = 0; i < 2; i++)
        {
            s = ss[i];
            d = dd[i];
            BYTE* is = ss[1-i];
            for(ptrdiff_t j = 0; j < h2; j++, s += src.pitch * 2, d += dst.pitch, is += src.pitch * 2)
            {
                const BYTE* s2 = s;
                const BYTE* s2end = s2 + w * 4;
                WORD* d2 = (WORD*)d;
                const BYTE* is2 = is;
                const int zero = RANGE[i+1][3] << 8;
                for(; s2 < s2end; s2 += 8, d2 += 2, is2 += 8)
                {
                    const int ia = s2[3] + s2[3+src.pitch] + is2[3] + is2[3+src.pitch]; // of four pixels
                    if(ia < 4 * 0xff)
                        d2[0] = Sample16((d2[0] - zero) * ia / (4 * 255) + ((s2[0] + s2[src.pitch]) << 7), dst.type);
                }
            }
        }
    }


#ifndef _WIN64
    __asm emms;
#endif

    return S_OK;
}

//
// CMemSubPicAllocator
//

CMemSubPicAllocator::CMemSubPicAllocator(int type, SIZE maxsize, int inYCbCrMatrix, int inYCbCrRange)
    : ISubPicAllocatorImpl(maxsize, false, false)
    , m_type(type)
    , m_maxsize(maxsize)
    , m_eYCbCrMatrix(inYCbCrMatrix)
    , m_eYCbCrRange(inYCbCrRange)
{
}

// ISubPicAllocatorImpl

bool CMemSubPicAllocator::Alloc(bool fStatic, ISubPic** ppSubPic)
{
    if(!ppSubPic)
        return(false);

    SubPicDesc spd;
    spd.w = m_maxsize.cx;
    spd.h = m_maxsize.cy;
    spd.bpp = 32;
    spd.pitch = (spd.w * spd.bpp) >> 3;
    spd.type = m_type;
    spd.bits = DNew BYTE[spd.pitch*spd.h]; 
 	if(!spd.bits) 
        return(false);

    *ppSubPic = DNew CMemSubPic(spd, m_eYCbCrMatrix, m_eYCbCrRange);
 	if(!(*ppSubPic)) 
        return(false);

    (*ppSubPic)->AddRef();

    return(true);
}
