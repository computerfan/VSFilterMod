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

#include "StdAfx.h"
#include <mmintrin.h>
#include "BaseVideoFilter.h"
#include "MediaSideData.h"
#include "..\DSUtil\DSUtil.h"
#include "..\DSUtil\MediaTypes.h"

#include <initguid.h>
#include <moreuuids.h>

// What the video says of its colours goes on to the renderer. VIDEOINFOHEADER2's dwControlFlags hold the range,
// the matrix, the primaries and the transfer function (DXVA_ExtendedFormat); a renderer that is not told has
// to guess, and takes HDR video for ordinary video.
// From Masaiki's xy-VSFilter (Masaiki/xy-VSFilter@9cd9b6f, and @6f0bf48 for a change while the video plays).
namespace
{
    const DWORD kControlFlagsMask = AMCONTROL_USED | AMCONTROL_PAD_TO_4x3 | AMCONTROL_PAD_TO_16x9 | AMCONTROL_COLORINFO_PRESENT;
    const DWORD kChromaSubsamplingMask = 0x00000f00;
    const DWORD kTransferMatrixMask = 0x00038000;
    const DWORD kRgbColorInfoMask = 0x00007000  // nominal range
                                    | 0x003c0000 // lighting
                                    | 0x07c00000 // primaries
                                    | 0xf8000000; // transfer function

    const VIDEOINFOHEADER2* GetVideoInfoHeader2(const CMediaType& mt)
    {
        if(mt.formattype != FORMAT_VideoInfo2 || mt.FormatLength() < sizeof(VIDEOINFOHEADER2) || !mt.Format())
            return NULL;
        return (const VIDEOINFOHEADER2*)mt.Format();
    }

    bool IsYuvSubtype(const GUID& subtype)
    {
        return subtype == MEDIASUBTYPE_P010 || subtype == MEDIASUBTYPE_P016 || subtype == MEDIASUBTYPE_NV12
               || subtype == MEDIASUBTYPE_YV12 || subtype == MEDIASUBTYPE_I420 || subtype == MEDIASUBTYPE_IYUV
               || subtype == MEDIASUBTYPE_YUY2 || subtype == MEDIASUBTYPE_AYUV;
    }

    // the flags for an output type, from those of the input type
    DWORD ColorControlFlagsForOutput(bool inputVih2, DWORD inputFlags, const GUID& inputSubtype, const CMediaType& output)
    {
        if(!inputVih2 || !GetVideoInfoHeader2(output) || (inputFlags & AMCONTROL_USED) == 0)
            return 0;

        DWORD outputFlags = inputFlags & kControlFlagsMask;

        if((inputFlags & AMCONTROL_COLORINFO_PRESENT) == 0)
            return outputFlags;

        if(inputSubtype == output.subtype)
            return outputFlags | (inputFlags & 0xffffff00);

        // another YUV format may lay its chroma out differently (4:2:0 to 4:2:2, say), so the input's
        // chroma siting is not claimed for it
        if(IsYuvSubtype(inputSubtype) && IsYuvSubtype(output.subtype))
            return outputFlags | (inputFlags & 0xffffff00 & ~kChromaSubsamplingMask);

        // matrix and chroma siting describe YUV, not an RGB picture; range, lighting, primaries and transfer
        // function still hold for it
        if(!IsYuvSubtype(output.subtype))
            return outputFlags | (inputFlags & 0xffffff00 & ~kTransferMatrixMask & ~kChromaSubsamplingMask & kRgbColorInfoMask);

        return outputFlags;
    }
}

//
// CBaseVideoFilter
//
bool f_need_set_aspect;

CBaseVideoFilter::CBaseVideoFilter(TCHAR* pName, LPUNKNOWN lpunk, HRESULT* phr, REFCLSID clsid, long cBuffers)
    : CTransformFilter(pName, lpunk, clsid)
    , m_cBuffers(cBuffers)
    , m_colorInfoIn(false)
    , m_colorFlagsIn(0)
    , m_colorSubtypeIn(GUID_NULL)
    , m_checkColorInfo(0)
{
    if(phr) *phr = S_OK;

    if(!(m_pInput = DNew CBaseVideoInputPin(NAME("CBaseVideoInputPin"), this, phr, L"Video"))) * phr = E_OUTOFMEMORY;
    if(FAILED(*phr)) return;

    if(!(m_pOutput = DNew CBaseVideoOutputPin(NAME("CBaseVideoOutputPin"), this, phr, L"Output"))) * phr = E_OUTOFMEMORY;
    if(FAILED(*phr))
    {
        delete m_pInput, m_pInput = NULL;
        return;
    }

    m_wout = m_win = m_w = 0;
    m_hout = m_hin = m_h = 0;
    m_arxout = m_arxin = m_arx = 0;
    m_aryout = m_aryin = m_ary = 0;

    f_need_set_aspect = false;
}

CBaseVideoFilter::~CBaseVideoFilter()
{
}

void CBaseVideoFilter::SetAspect(CSize aspect)
{
    f_need_set_aspect = true;
    m_arx = aspect.cx;
    m_ary = aspect.cy;
}

int CBaseVideoFilter::GetPinCount()
{
    return 2;
}

CBasePin* CBaseVideoFilter::GetPin(int n)
{
    switch(n)
    {
    case 0:
        return m_pInput;
    case 1:
        return m_pOutput;
    }
    return NULL;
}

HRESULT CBaseVideoFilter::Receive(IMediaSample* pIn)
{
#ifndef _M_X64
    _mm_empty(); // just for safety
#endif

    CAutoLock cAutoLock(&m_csReceive);

    HRESULT hr;

    AM_SAMPLE2_PROPERTIES* const pProps = m_pInput->SampleProps();
    if(pProps->dwStreamId != AM_STREAM_MEDIA)
        return m_pOutput->Deliver(pIn);

    AM_MEDIA_TYPE* pmt;
    if(SUCCEEDED(pIn->GetMediaType(&pmt)) && pmt)
    {
        CMediaType mt(*pmt);
        m_pInput->SetMediaType(&mt);
        DeleteMediaType(pmt);
    }

    if(FAILED(hr = Transform(pIn)))
        return hr;

    return S_OK;
}

HRESULT CBaseVideoFilter::GetDeliveryBuffer(int w, int h, IMediaSample** ppOut)
{
    CheckPointer(ppOut, E_POINTER);

    HRESULT hr;

    if(FAILED(hr = ReconnectOutput(w, h)))
        return hr;

    if(FAILED(hr = m_pOutput->GetDeliveryBuffer(ppOut, NULL, NULL, 0)))
        return hr;

    AM_MEDIA_TYPE* pmt;
    if(SUCCEEDED((*ppOut)->GetMediaType(&pmt)) && pmt)
    {
        CMediaType mt = *pmt;
        {
            CAutoLock cAutoLock(&m_csOutputType);
            m_pOutput->SetMediaType(&mt);
        }
        DeleteMediaType(pmt);
    }

    // a colour description that came with a later frame goes on with the next frame handed on
    if(InterlockedExchange(&m_checkColorInfo, 0))
    {
        if(FAILED(hr = UpdateColorInfo(*ppOut)))
        {
            (*ppOut)->Release();
            *ppOut = NULL;
            return hr;
        }
    }

    (*ppOut)->SetDiscontinuity(FALSE);
    (*ppOut)->SetSyncPoint(TRUE);

    // FIXME: hell knows why but without this the overlay mixer starts very skippy
    // (don't enable this for other renderers, the old for example will go crazy if you do)
    if(GetCLSID(m_pOutput->GetConnected()) == CLSID_OverlayMixer)
        (*ppOut)->SetDiscontinuity(TRUE);

    return S_OK;
}

DWORD CBaseVideoFilter::ColorFlagsForOutput(const CMediaType& mtOut)
{
    CAutoLock cs(&m_csColorInfo);
    return ColorControlFlagsForOutput(m_colorInfoIn, m_colorFlagsIn, m_colorSubtypeIn, mtOut);
}

HRESULT CBaseVideoFilter::UpdateColorInfo(IMediaSample* pOut)
{
    const CMediaType& output = m_pOutput->CurrentMediaType();
    const VIDEOINFOHEADER2* header = GetVideoInfoHeader2(output);
    if(!header)
        return S_OK;

    DWORD flags;
    {
        CAutoLock cs(&m_csColorInfo);
        if(!m_colorInfoIn)
            return S_OK;
        flags = ColorControlFlagsForOutput(true, m_colorFlagsIn, m_colorSubtypeIn, output);
    }

    if(header->dwControlFlags == flags)
        return S_OK;

    // The picture is laid out as before, so the new type goes with the first frame it holds for.
    // A renderer that will not have it keeps the type agreed before.
    CMediaType updated(output);
    if(!GetVideoInfoHeader2(updated))
        return E_OUTOFMEMORY;
    ((VIDEOINFOHEADER2*)updated.Format())->dwControlFlags = flags;

    if(m_pOutput->GetConnected()->QueryAccept(&updated) != S_OK)
        return S_FALSE;

    HRESULT hr = pOut->SetMediaType(&updated);
    if(FAILED(hr))
        return hr;

    CAutoLock cAutoLock(&m_csOutputType);
    return m_pOutput->SetMediaType(&updated);
}

void CBaseVideoFilter::OutputBIH(BITMAPINFOHEADER* bih)
{
    CAutoLock cAutoLock(&m_csOutputType);
    ExtractBIH(&m_pOutput->CurrentMediaType(), bih);
}

HRESULT CBaseVideoFilter::ReconnectOutput(int w, int h, bool bSendSample, int realWidth, int realHeight)
{
    CMediaType& mt = m_pOutput->CurrentMediaType();

    bool m_update_aspect = false;
    if(f_need_set_aspect)
    {
        int wout = 0, hout = 0, arxout = 0, aryout = 0;
        ExtractDim(&mt, wout, hout, arxout, aryout);
        if(arxout != m_arx || aryout != m_ary)
        {
            CString debug_s;
            debug_s.Format(_T("\nCBaseVideoFilter::ReconnectOutput; wout = %d, hout = %d, current = %dx%d, set = %dx%d\n"), wout, hout, arxout, aryout, m_arx, m_ary);
            TRACE(debug_s);
            m_update_aspect = true;
        }
    }

    int w_org = m_w;
    int h_org = m_h;

    bool fForceReconnection = false;
    if(w != m_w || h != m_h)
    {
        fForceReconnection = true;
        m_w = w;
        m_h = h;
    }

    HRESULT hr = S_OK;

    if(m_update_aspect || fForceReconnection || m_w != m_wout || m_h != m_hout || m_arx != m_arxout || m_ary != m_aryout)
    {
        if(GetCLSID(m_pOutput->GetConnected()) == CLSID_VideoRenderer)
        {
            NotifyEvent(EC_ERRORABORT, 0, 0);
            return E_FAIL;
        }

        BITMAPINFOHEADER* bmi = NULL;

        m_csOutputType.Lock(); // the type is changed in place
        if(mt.formattype == FORMAT_VideoInfo)
        {
            VIDEOINFOHEADER* vih = (VIDEOINFOHEADER*)mt.Format();
            if(realWidth != -1 && realHeight != -1)
            {
                SetRect(&vih->rcSource, 0, 0, realWidth, realHeight);
                SetRect(&vih->rcTarget, 0, 0, realWidth, realHeight);
            }
            else
            {
                SetRect(&vih->rcSource, 0, 0, m_w, m_h);
                SetRect(&vih->rcTarget, 0, 0, m_w, m_h);
            }
            bmi = &vih->bmiHeader;
            bmi->biXPelsPerMeter = m_w * m_ary;
            bmi->biYPelsPerMeter = m_h * m_arx;
        }
        else if(mt.formattype == FORMAT_VideoInfo2)
        {
            VIDEOINFOHEADER2* vih = (VIDEOINFOHEADER2*)mt.Format();
            if(realWidth != -1 && realHeight != -1)
            {
                SetRect(&vih->rcSource, 0, 0, realWidth, realHeight);
                SetRect(&vih->rcTarget, 0, 0, realWidth, realHeight);
            }
            else
            {
                SetRect(&vih->rcSource, 0, 0, m_w, m_h);
                SetRect(&vih->rcTarget, 0, 0, m_w, m_h);
            }
            bmi = &vih->bmiHeader;
            vih->dwPictAspectRatioX = m_arx;
            vih->dwPictAspectRatioY = m_ary;
        }

        bmi->biWidth = m_w;
        bmi->biHeight = m_h;
        bmi->biSizeImage = m_w * m_h * bmi->biBitCount >> 3;
        m_csOutputType.Unlock();

        hr = m_pOutput->GetConnected()->QueryAccept(&mt);
        ASSERT(SUCCEEDED(hr)); // should better not fail, after all "mt" is the current media type, just with a different resolution
        HRESULT hr1 = 0, hr2 = 0;
        CComPtr<IMediaSample> pOut;
        if(SUCCEEDED(hr1 = m_pOutput->GetConnected()->ReceiveConnection(m_pOutput, &mt)))
        {
            if(bSendSample)
            {
                if(SUCCEEDED(hr2 = m_pOutput->GetDeliveryBuffer(&pOut, NULL, NULL, 0)))
                {
                    AM_MEDIA_TYPE* pmt;
                    CAutoLock cAutoLock(&m_csOutputType);
                    if(SUCCEEDED(pOut->GetMediaType(&pmt)) && pmt)
                    {
                        CMediaType mt = *pmt;
                        m_pOutput->SetMediaType(&mt);
                        DeleteMediaType(pmt);
                    }
                    else // stupid overlay mixer won't let us know the new pitch...
                    {
                        long size = pOut->GetSize();
                        bmi->biWidth = size / bmi->biHeight * 8 / bmi->biBitCount;
                    }
                }
                else
                {
                    m_w = w_org;
                    m_h = h_org;
                    return E_FAIL;
                }
            }
        }

        m_wout = m_w;
        m_hout = m_h;
        m_arxout = m_arx;
        m_aryout = m_ary;

        // some renderers don't send this
        NotifyEvent(EC_VIDEO_SIZE_CHANGED, MAKELPARAM(m_w, m_h), 0);

        return S_OK;
    }

    return S_FALSE;
}

HRESULT CBaseVideoFilter::CopyBuffer(BYTE* pOut, BYTE* pIn, int w, int h, int pitchIn, const GUID& subtype, bool fInterlaced)
{
    int abs_h = abs(h);
    BYTE* pInYUV[3] = {pIn, pIn + pitchIn*abs_h, pIn + pitchIn*abs_h + (pitchIn >> 1)*(abs_h >> 1)};
    return CopyBuffer(pOut, pInYUV, w, h, pitchIn, subtype, fInterlaced);
}

HRESULT CBaseVideoFilter::CopyBuffer(BYTE* pOut, BYTE** ppIn, int w, int h, int pitchIn, const GUID& subtype, bool fInterlaced)
{
    BITMAPINFOHEADER bihOut;
    ExtractBIH(&m_pOutput->CurrentMediaType(), &bihOut);

    int pitchOut = 0;

    if(bihOut.biCompression == BI_RGB || bihOut.biCompression == BI_BITFIELDS)
        pitchOut = bihOut.biWidth * bihOut.biBitCount >> 3;

    // h below 0: the rows are turned over, where the two pictures' orders differ (the caller sees to that)
    if(h < 0)
    {
        h = -h;
        ppIn[0] += pitchIn * (h - 1);

        if(subtype == MEDIASUBTYPE_I420 || subtype == MEDIASUBTYPE_IYUV || subtype == MEDIASUBTYPE_YV12)
        {
            ppIn[1] += (pitchIn >> 1) * ((h >> 1) - 1);
            ppIn[2] += (pitchIn >> 1) * ((h >> 1) - 1);
        }
        else if(subtype == MEDIASUBTYPE_NV12 || subtype == MEDIASUBTYPE_P010 || subtype == MEDIASUBTYPE_P016)
        {
            ppIn[1] += pitchIn * ((h >> 1) - 1);
        }

        pitchIn = -pitchIn;
    }

    if(subtype == MEDIASUBTYPE_I420 || subtype == MEDIASUBTYPE_IYUV || subtype == MEDIASUBTYPE_YV12)
    {
        BYTE* pIn = ppIn[0];
        BYTE* pInU = ppIn[1];
        BYTE* pInV = ppIn[2];

        if(subtype == MEDIASUBTYPE_YV12)
        {
            BYTE* tmp = pInU;
            pInU = pInV;
            pInV = tmp;
        }

        BYTE* pOutU = pOut + bihOut.biWidth * h;
        BYTE* pOutV = pOut + bihOut.biWidth * h * 5 / 4;

        if(bihOut.biCompression == '21VY')
        {
            BYTE* tmp = pOutU;
            pOutU = pOutV;
            pOutV = tmp;
        }

        ASSERT(w <= abs(pitchIn));

        if(bihOut.biCompression == '2YUY')
        {
            BitBltFromI420ToYUY2(w, h, pOut, bihOut.biWidth * 2, pIn, pInU, pInV, pitchIn, fInterlaced);
        }
        else if(bihOut.biCompression == '024I' || bihOut.biCompression == 'VUYI' || bihOut.biCompression == '21VY')
        {
            BitBltFromI420ToI420(w, h, pOut, pOutU, pOutV, bihOut.biWidth, pIn, pInU, pInV, pitchIn);
        }
        else if(bihOut.biCompression == '21VN')
        {
            const int pitchOut = bihOut.biWidth;
            const int pitchInUV = pitchIn / 2;
            BYTE* pOutUV = pOut + pitchOut * h;

            for(int y = 0; y < h; y++)
                memcpy(pOut + pitchOut * y, pIn + pitchIn * y, w);

            for(int y = 0; y < h / 2; y++)
            {
                BYTE* dst = pOutUV + pitchOut * y;
                BYTE* srcU = pInU + pitchInUV * y;
                BYTE* srcV = pInV + pitchInUV * y;

                for(int x = 0; x < w / 2; x++)
                {
                    dst[x * 2] = srcU[x];
                    dst[x * 2 + 1] = srcV[x];
                }
            }
        }
        else if(bihOut.biCompression == BI_RGB || bihOut.biCompression == BI_BITFIELDS)
        {
            if(!BitBltFromI420ToRGB(w, h, pOut, pitchOut, bihOut.biBitCount, pIn, pInU, pInV, pitchIn))
            {
                for(DWORD y = 0; y < h; y++, pOut += pitchOut)
                    memset(pOut, 0, pitchOut);
            }
        }
    }
    else if(subtype == MEDIASUBTYPE_YUY2)
    {
        if(bihOut.biCompression == '2YUY')
        {
            BitBltFromYUY2ToYUY2(w, h, pOut, bihOut.biWidth * 2, ppIn[0], pitchIn);
        }
        else if(bihOut.biCompression == BI_RGB || bihOut.biCompression == BI_BITFIELDS)
        {
            if(!BitBltFromYUY2ToRGB(w, h, pOut, pitchOut, bihOut.biBitCount, ppIn[0], pitchIn))
            {
                for(DWORD y = 0; y < h; y++, pOut += pitchOut)
                    memset(pOut, 0, pitchOut);
            }
        }
    }
    else if(subtype == MEDIASUBTYPE_ARGB32 || subtype == MEDIASUBTYPE_RGB32 || subtype == MEDIASUBTYPE_RGB24 || subtype == MEDIASUBTYPE_RGB565)
    {
        int sbpp =
            subtype == MEDIASUBTYPE_ARGB32 || subtype == MEDIASUBTYPE_RGB32 ? 32 :
            subtype == MEDIASUBTYPE_RGB24 ? 24 :
            subtype == MEDIASUBTYPE_RGB565 ? 16 : 0;

        if(bihOut.biCompression == '2YUY')
        {
            // TODO
            // BitBltFromRGBToYUY2();
        }
        else if(bihOut.biCompression == BI_RGB || bihOut.biCompression == BI_BITFIELDS)
        {
            if(!BitBltFromRGBToRGB(w, h, pOut, pitchOut, bihOut.biBitCount, ppIn[0], pitchIn, sbpp))
            {
                for(DWORD y = 0; y < h; y++, pOut += pitchOut)
                    memset(pOut, 0, pitchOut);
            }
        }
    }
    else if(subtype == MEDIASUBTYPE_NV12 || subtype == MEDIASUBTYPE_P010 || subtype == MEDIASUBTYPE_P016)
    {
        // Y, then U and V in turn (ppIn[1]); given out as they are (from Masaiki's fork of VSFilterMod, 56abe1f8 and
        // ffc8c812)
        int packsize = (subtype == MEDIASUBTYPE_NV12) ? 1 : 2;
        int pitchOut = bihOut.biWidth * packsize;
        int rowBytes = w * packsize;
        int h2 = h / 2;

        BYTE* pInY = ppIn[0];
        BYTE* pInUV = ppIn[1];
        BYTE* pOutY = pOut;
        BYTE* pOutUV = pOut + pitchOut * h;

        for(int y = 0; y < h; ++y, pInY += pitchIn, pOutY += pitchOut)
            memcpy(pOutY, pInY, rowBytes);
        for(int y = 0; y < h2; ++y, pInUV += pitchIn, pOutUV += pitchOut)
            memcpy(pOutUV, pInUV, rowBytes);
    }
    else
    {
        return VFW_E_TYPE_NOT_ACCEPTED;
    }

    return S_OK;
}

HRESULT CBaseVideoFilter::CheckInputType(const CMediaType* mtIn)
{
    BITMAPINFOHEADER bih;
    ExtractBIH(mtIn, &bih);

    return mtIn->majortype == MEDIATYPE_Video
           && (mtIn->subtype == MEDIASUBTYPE_YV12
               || mtIn->subtype == MEDIASUBTYPE_I420
               || mtIn->subtype == MEDIASUBTYPE_IYUV
               || mtIn->subtype == MEDIASUBTYPE_NV12
               || mtIn->subtype == MEDIASUBTYPE_P010
               || mtIn->subtype == MEDIASUBTYPE_P016
               || mtIn->subtype == MEDIASUBTYPE_YUY2
               || mtIn->subtype == MEDIASUBTYPE_ARGB32
               || mtIn->subtype == MEDIASUBTYPE_RGB32
               || mtIn->subtype == MEDIASUBTYPE_RGB24
               || mtIn->subtype == MEDIASUBTYPE_RGB565)
           && (mtIn->formattype == FORMAT_VideoInfo
               || mtIn->formattype == FORMAT_VideoInfo2)
           && bih.biHeight != 0
           ? S_OK
           : VFW_E_TYPE_NOT_ACCEPTED;
}

HRESULT CBaseVideoFilter::CheckTransform(const CMediaType* mtIn, const CMediaType* mtOut)
{
    if(FAILED(CheckInputType(mtIn)) || mtOut->majortype != MEDIATYPE_Video)
        return VFW_E_TYPE_NOT_ACCEPTED;

    if(mtIn->majortype == MEDIATYPE_Video
       && (mtIn->subtype == MEDIASUBTYPE_YV12
           || mtIn->subtype == MEDIASUBTYPE_I420
           || mtIn->subtype == MEDIASUBTYPE_IYUV))
    {
        if(mtOut->subtype != MEDIASUBTYPE_YV12
           && mtOut->subtype != MEDIASUBTYPE_I420
           && mtOut->subtype != MEDIASUBTYPE_IYUV
           && mtOut->subtype != MEDIASUBTYPE_NV12
           && mtOut->subtype != MEDIASUBTYPE_YUY2
#ifndef _WIN64 // the conversion to RGB (dsutil/vd.cpp) is for 32 bits only
           && mtOut->subtype != MEDIASUBTYPE_ARGB32
           && mtOut->subtype != MEDIASUBTYPE_RGB32
           && mtOut->subtype != MEDIASUBTYPE_RGB24
           && mtOut->subtype != MEDIASUBTYPE_RGB565
#endif
           )
            return VFW_E_TYPE_NOT_ACCEPTED;
    }
    else if(mtIn->majortype == MEDIATYPE_Video
            && (mtIn->subtype == MEDIASUBTYPE_NV12
                || mtIn->subtype == MEDIASUBTYPE_P010
                || mtIn->subtype == MEDIASUBTYPE_P016))
    {
        // given out as they are
        if(mtOut->subtype != mtIn->subtype)
            return VFW_E_TYPE_NOT_ACCEPTED;
    }
    else if(mtIn->majortype == MEDIATYPE_Video
            && (mtIn->subtype == MEDIASUBTYPE_YUY2))
    {
        // (to RGB: Windows' own converter, which the graph puts after this filter)
        if(mtOut->subtype != MEDIASUBTYPE_YUY2)
            return VFW_E_TYPE_NOT_ACCEPTED;
    }
    else if(mtIn->majortype == MEDIATYPE_Video
            && (mtIn->subtype == MEDIASUBTYPE_ARGB32
                || mtIn->subtype == MEDIASUBTYPE_RGB32
                || mtIn->subtype == MEDIASUBTYPE_RGB24
                || mtIn->subtype == MEDIASUBTYPE_RGB565))
    {
        if(mtOut->subtype != MEDIASUBTYPE_ARGB32
           && mtOut->subtype != MEDIASUBTYPE_RGB32
           && mtOut->subtype != MEDIASUBTYPE_RGB24
           && mtOut->subtype != MEDIASUBTYPE_RGB565)
            return VFW_E_TYPE_NOT_ACCEPTED;
    }

    return S_OK;
}

HRESULT CBaseVideoFilter::CheckOutputType(const CMediaType& mtOut)
{
    int wout = 0, hout = 0, arxout = 0, aryout = 0;
    return ExtractDim(&mtOut, wout, hout, arxout, aryout)
           && m_h == abs((int)hout)
           && mtOut.subtype != MEDIASUBTYPE_ARGB32
           ? S_OK
           : VFW_E_TYPE_NOT_ACCEPTED;
}

HRESULT CBaseVideoFilter::DecideBufferSize(IMemAllocator* pAllocator, ALLOCATOR_PROPERTIES* pProperties)
{
    if(m_pInput->IsConnected() == FALSE) return E_UNEXPECTED;

    BITMAPINFOHEADER bih;
    ExtractBIH(&m_pOutput->CurrentMediaType(), &bih);

    long cBuffers = m_pOutput->CurrentMediaType().formattype == FORMAT_VideoInfo ? 1 : m_cBuffers;

    pProperties->cBuffers = m_cBuffers;
    pProperties->cbBuffer = bih.biSizeImage;
    pProperties->cbAlign = 1;
    pProperties->cbPrefix = 0;

    HRESULT hr;
    ALLOCATOR_PROPERTIES Actual;
    if(FAILED(hr = pAllocator->SetProperties(pProperties, &Actual)))
        return hr;

    return pProperties->cBuffers > Actual.cBuffers || pProperties->cbBuffer > Actual.cbBuffer
           ? E_FAIL
           : NOERROR;
}


VIDEO_OUTPUT_FORMATS DefaultFormats[] =
{
    {&MEDIASUBTYPE_YV12, 3, 12, '21VY'},
    {&MEDIASUBTYPE_I420, 3, 12, '024I'},
    {&MEDIASUBTYPE_IYUV, 3, 12, 'VUYI'},
    {&MEDIASUBTYPE_NV12, 1, 12, '21VN'},
    {&MEDIASUBTYPE_P010, 1, 24, '010P'},
    {&MEDIASUBTYPE_P016, 1, 24, '610P'},
    {&MEDIASUBTYPE_YUY2, 1, 16, '2YUY'},
    {&MEDIASUBTYPE_ARGB32, 1, 32, BI_RGB},
    {&MEDIASUBTYPE_RGB32, 1, 32, BI_RGB},
    {&MEDIASUBTYPE_RGB24, 1, 24, BI_RGB},
    {&MEDIASUBTYPE_RGB565, 1, 16, BI_RGB},
    {&MEDIASUBTYPE_RGB555, 1, 16, BI_RGB},
    {&MEDIASUBTYPE_ARGB32, 1, 32, BI_BITFIELDS},
    {&MEDIASUBTYPE_RGB32, 1, 32, BI_BITFIELDS},
    {&MEDIASUBTYPE_RGB24, 1, 24, BI_BITFIELDS},
    {&MEDIASUBTYPE_RGB565, 1, 16, BI_BITFIELDS},
    {&MEDIASUBTYPE_RGB555, 1, 16, BI_BITFIELDS},
};

void CBaseVideoFilter::GetOutputFormats(int& nNumber, VIDEO_OUTPUT_FORMATS** ppFormats)
{
    nNumber		= countof(DefaultFormats);
    *ppFormats	= DefaultFormats;
}


HRESULT CBaseVideoFilter::GetMediaType(int iPosition, CMediaType* pmt)
{
    VIDEO_OUTPUT_FORMATS*	fmts;
    int						nFormatCount;

    if(m_pInput->IsConnected() == FALSE) return E_UNEXPECTED;


    // this will make sure we won't connect to the old renderer in dvd mode
    // that renderer can't switch the format dynamically

    bool fFoundDVDNavigator = false;
    CComPtr<IBaseFilter> pBF = this;
    CComPtr<IPin> pPin = m_pInput;
    for(; !fFoundDVDNavigator && (pBF = GetUpStreamFilter(pBF, pPin)); pPin = GetFirstPin(pBF))
        fFoundDVDNavigator = GetCLSID(pBF) == CLSID_DVDNavigator;

    if(fFoundDVDNavigator || m_pInput->CurrentMediaType().formattype == FORMAT_VideoInfo2)
        iPosition = iPosition * 2;

    //
    GetOutputFormats(nFormatCount, &fmts);
    if(iPosition < 0) return E_INVALIDARG;
    if(iPosition >= 2 * nFormatCount) return VFW_S_NO_MORE_ITEMS;

    pmt->majortype = MEDIATYPE_Video;
    pmt->subtype = *fmts[iPosition/2].subtype;

    int w = m_win, h = m_hin, arx = m_arxin, ary = m_aryin;
    int RealWidth = -1;
    int RealHeight = -1;
    GetOutputSize(w, h, arx, ary, RealWidth, RealHeight);

    BITMAPINFOHEADER bihOut;
    memset(&bihOut, 0, sizeof(bihOut));
    bihOut.biSize = sizeof(bihOut);
    bihOut.biWidth = w;
    bihOut.biHeight = h;
    bihOut.biPlanes = fmts[iPosition/2].biPlanes;
    bihOut.biBitCount = fmts[iPosition/2].biBitCount;
    bihOut.biCompression = fmts[iPosition/2].biCompression;
    bihOut.biSizeImage = w * h * bihOut.biBitCount >> 3;

    if(iPosition & 1)
    {
        pmt->formattype = FORMAT_VideoInfo;
        VIDEOINFOHEADER* vih = (VIDEOINFOHEADER*)pmt->AllocFormatBuffer(sizeof(VIDEOINFOHEADER));
        memset(vih, 0, sizeof(VIDEOINFOHEADER));
        vih->bmiHeader = bihOut;
        vih->bmiHeader.biXPelsPerMeter = vih->bmiHeader.biWidth * ary;
        vih->bmiHeader.biYPelsPerMeter = vih->bmiHeader.biHeight * arx;
    }
    else
    {
        pmt->formattype = FORMAT_VideoInfo2;
        VIDEOINFOHEADER2* vih = (VIDEOINFOHEADER2*)pmt->AllocFormatBuffer(sizeof(VIDEOINFOHEADER2));
        memset(vih, 0, sizeof(VIDEOINFOHEADER2));
        vih->bmiHeader = bihOut;
        vih->dwPictAspectRatioX = arx;
        vih->dwPictAspectRatioY = ary;
        if(IsVideoInterlaced()) vih->dwInterlaceFlags = AMINTERLACE_IsInterlaced | AMINTERLACE_DisplayModeBobOrWeave;
    }

    CMediaType& mt = m_pInput->CurrentMediaType();

    // these fields have the same field offset in all four structs
    ((VIDEOINFOHEADER*)pmt->Format())->AvgTimePerFrame = ((VIDEOINFOHEADER*)mt.Format())->AvgTimePerFrame;
    ((VIDEOINFOHEADER*)pmt->Format())->dwBitRate = ((VIDEOINFOHEADER*)mt.Format())->dwBitRate;
    ((VIDEOINFOHEADER*)pmt->Format())->dwBitErrorRate = ((VIDEOINFOHEADER*)mt.Format())->dwBitErrorRate;

    // what the video says of its colours goes on with the type
    if(pmt->formattype == FORMAT_VideoInfo2)
        ((VIDEOINFOHEADER2*)pmt->Format())->dwControlFlags = ColorFlagsForOutput(*pmt);

    CorrectMediaType(pmt);

    // copy source and target rectangles from input pin
    CMediaType&		pmtInput	= m_pInput->CurrentMediaType();
    VIDEOINFOHEADER* vih      = (VIDEOINFOHEADER*)pmt->Format();
    VIDEOINFOHEADER* vihInput = (VIDEOINFOHEADER*)pmtInput.Format();

    if(vih && vihInput && (vihInput->rcSource.right != 0) && (vihInput->rcSource.bottom != 0))
    {
        vih->rcSource = vihInput->rcSource;
        vih->rcTarget = vihInput->rcTarget;
    }
    else
    {
        vih->rcSource.right  = vih->rcTarget.right  = m_win;
        vih->rcSource.bottom = vih->rcTarget.bottom = m_hin;
    }

    if(RealWidth != -1 && vih->rcSource.right > RealWidth)
        vih->rcSource.right = RealWidth;
    if(RealHeight != -1 && vih->rcSource.bottom > RealHeight)
        vih->rcSource.bottom = RealHeight;

    return S_OK;
}

HRESULT CBaseVideoFilter::SetMediaType(PIN_DIRECTION dir, const CMediaType* pmt)
{
    if(dir == PINDIR_INPUT)
    {
        m_w = m_h = m_arx = m_ary = 0;
        ExtractDim(pmt, m_w, m_h, m_arx, m_ary);
        m_win = m_w;
        m_hin = m_h;
        m_arxin = m_arx;
        m_aryin = m_ary;
        int RealWidth;
        int RealHeight;
        GetOutputSize(m_w, m_h, m_arx, m_ary, RealWidth, RealHeight);

        DWORD a = m_arx, b = m_ary;
        while(a)
        {
            int tmp = a;
            a = b % tmp;
            b = tmp;
        }
        if(b) m_arx /= b, m_ary /= b;

        CAutoLock cs(&m_csColorInfo);
        const VIDEOINFOHEADER2* vih2 = GetVideoInfoHeader2(*pmt);
        m_colorInfoIn = vih2 != NULL;
        m_colorFlagsIn = vih2 ? vih2->dwControlFlags : 0;
        m_colorSubtypeIn = pmt->subtype;
    }
    else if(dir == PINDIR_OUTPUT)
    {
        int wout = 0, hout = 0, arxout = 0, aryout = 0;
        ExtractDim(pmt, wout, hout, arxout, aryout);
        if(m_w == wout && m_h == hout && m_arx == arxout && m_ary == aryout)
        {
            m_wout = wout;
            m_hout = hout;
            m_arxout = arxout;
            m_aryout = aryout;
        }
    }

    InterlockedExchange(&m_checkColorInfo, 1);

    return __super::SetMediaType(dir, pmt);
}

//
// CBaseVideoInputAllocator
//

CBaseVideoInputAllocator::CBaseVideoInputAllocator(HRESULT* phr)
    : CMemAllocator(NAME("CBaseVideoInputAllocator"), NULL, phr)
{
    if(phr) *phr = S_OK;
}

// CMemAllocator::Alloc with samples of another kind: a decoder that fills this filter's samples can hang
// the HDR data of a frame on them (from Masaiki's xy-VSFilter, Masaiki/xy-VSFilter@1469587)
HRESULT CBaseVideoInputAllocator::Alloc(void)
{
    CAutoLock lck(this);

    HRESULT hr = CBaseAllocator::Alloc();
    if(FAILED(hr))
        return hr;

    // nothing that was asked for has changed
    if(hr == S_FALSE)
    {
        ASSERT(m_pBuffer);
        return NOERROR;
    }

    if(m_pBuffer)
        ReallyFree();

    if(m_lSize < 0 || m_lPrefix < 0 || m_lCount < 0)
        return E_OUTOFMEMORY;

    LONG lAlignedSize = m_lSize + m_lPrefix;
    if(lAlignedSize < m_lSize)
        return E_OUTOFMEMORY;

    if(m_lAlignment > 1)
    {
        LONG lRemainder = lAlignedSize % m_lAlignment;
        if(lRemainder != 0)
        {
            LONG lNewSize = lAlignedSize + m_lAlignment - lRemainder;
            if(lNewSize < lAlignedSize)
                return E_OUTOFMEMORY;
            lAlignedSize = lNewSize;
        }
    }

    LONGLONG lToAllocate = m_lCount * (LONGLONG)lAlignedSize;
    if(lToAllocate > MAXLONG)
        return E_OUTOFMEMORY;

    m_pBuffer = (PBYTE)VirtualAlloc(NULL, (LONG)lToAllocate, MEM_COMMIT, PAGE_READWRITE);
    if(m_pBuffer == NULL)
        return E_OUTOFMEMORY;

    LPBYTE pNext = m_pBuffer;
    ASSERT(m_lAllocated == 0);

    for(; m_lAllocated < m_lCount; m_lAllocated++, pNext += lAlignedSize)
    {
        CMediaSample* pSample = CreateMediaSampleWithSideData(NAME("CBaseVideoInputAllocator media sample"), this, &hr, pNext + m_lPrefix, m_lSize);
        ASSERT(SUCCEEDED(hr));
        if(pSample == NULL)
            return E_OUTOFMEMORY;

        m_lFree.Add(pSample);
    }

    m_bChanged = FALSE;
    return NOERROR;
}

void CBaseVideoInputAllocator::SetMediaType(const CMediaType& mt)
{
    m_mt = mt;
}

STDMETHODIMP CBaseVideoInputAllocator::GetBuffer(IMediaSample** ppBuffer, REFERENCE_TIME* pStartTime, REFERENCE_TIME* pEndTime, DWORD dwFlags)
{
    if(!m_bCommitted)
        return VFW_E_NOT_COMMITTED;

    HRESULT hr = __super::GetBuffer(ppBuffer, pStartTime, pEndTime, dwFlags);

    if(SUCCEEDED(hr) && m_mt.majortype != GUID_NULL)
    {
        (*ppBuffer)->SetMediaType(&m_mt);
        m_mt.majortype = GUID_NULL;
    }

    return hr;
}

//
// CBaseVideoInputPin
//

CBaseVideoInputPin::CBaseVideoInputPin(TCHAR* pObjectName, CBaseVideoFilter* pFilter, HRESULT* phr, LPCWSTR pName)
    : CTransformInputPin(pObjectName, pFilter, phr, pName)
    , m_pAllocator(NULL)
{
}

CBaseVideoInputPin::~CBaseVideoInputPin()
{
    delete m_pAllocator;
}

STDMETHODIMP CBaseVideoInputPin::GetAllocator(IMemAllocator** ppAllocator)
{
    CheckPointer(ppAllocator, E_POINTER);

    if(m_pAllocator == NULL)
    {
        HRESULT hr = S_OK;
        m_pAllocator = DNew CBaseVideoInputAllocator(&hr);
        m_pAllocator->AddRef();
    }

    (*ppAllocator = m_pAllocator)->AddRef();

    return S_OK;
}

STDMETHODIMP CBaseVideoInputPin::ReceiveConnection(IPin* pConnector, const AM_MEDIA_TYPE* pmt)
{
    CAutoLock cObjectLock(m_pLock);

    if(m_Connected)
    {
        CMediaType mt(*pmt);

        if(FAILED(CheckMediaType(&mt)))
            return VFW_E_TYPE_NOT_ACCEPTED;

        ALLOCATOR_PROPERTIES props, actual;

        CComPtr<IMemAllocator> pMemAllocator;
        if(FAILED(GetAllocator(&pMemAllocator))
           || FAILED(pMemAllocator->Decommit())
           || FAILED(pMemAllocator->GetProperties(&props)))
            return E_FAIL;

        BITMAPINFOHEADER bih;
        if(ExtractBIH(pmt, &bih) && bih.biSizeImage)
            props.cbBuffer = bih.biSizeImage;

        if(FAILED(pMemAllocator->SetProperties(&props, &actual))
           || FAILED(pMemAllocator->Commit())
           || props.cbBuffer != actual.cbBuffer)
            return E_FAIL;

        if(m_pAllocator)
            m_pAllocator->SetMediaType(mt);

        return SetMediaType(&mt) == S_OK
               ? S_OK
               : VFW_E_TYPE_NOT_ACCEPTED;
    }

    return __super::ReceiveConnection(pConnector, pmt);
}

//
// CBaseVideoOutputPin
//

CBaseVideoOutputPin::CBaseVideoOutputPin(TCHAR* pObjectName, CBaseVideoFilter* pFilter, HRESULT* phr, LPCWSTR pName)
    : CTransformOutputPin(pObjectName, pFilter, phr, pName)
{
}

HRESULT CBaseVideoOutputPin::CheckMediaType(const CMediaType* mtOut)
{
    if(IsConnected())
    {
        HRESULT hr = ((CBaseVideoFilter*)m_pFilter)->CheckOutputType(*mtOut);
        if(FAILED(hr)) return hr;
    }

    return __super::CheckMediaType(mtOut);
}

HRESULT CBaseVideoOutputPin::CompleteConnect(IPin* pReceivePin)
{
    HRESULT hr = __super::CompleteConnect(pReceivePin);

    if(SUCCEEDED(hr))
        static_cast<CBaseVideoFilter*>(m_pTransformFilter)->OutputConnected();

    return hr;
}
