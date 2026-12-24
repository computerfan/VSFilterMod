/*
 *  What a decoder says of single frames beside the picture: the HDR mastering display, the light levels,
 *  HDR10+ and Dolby Vision data. MPC-BE's decoder, LAV Video and the renderers that show HDR (MPC Video
 *  Renderer, madVR) pass it from sample to sample through IMediaSideData.
 *
 *  From Masaiki's xy-VSFilter (Masaiki/xy-VSFilter@1469587).
 */

#pragma once

#include <cstddef>

// the interface MPC-BE, LAV Filters and MPC Video Renderer share
interface __declspec(uuid("F940AE7F-48EB-4377-806C-8FC48CAB2292")) IMediaSideData :
public IUnknown
{
    STDMETHOD(SetSideData)(GUID guidType, const BYTE* pData, size_t size) PURE;
    STDMETHOD(GetSideData)(GUID guidType, const BYTE** pData, size_t* pSize) PURE;
};

extern const GUID IID_MediaSideDataHDR;
extern const GUID IID_MediaSideDataHDRContentLightLevel;
extern const GUID IID_MediaSideDataHDR10PlusOld;
extern const GUID IID_MediaSideDataHDR10Plus;
extern const GUID IID_MediaSideDataDOVIRPU;
extern const GUID IID_MediaSideDataDOVIMetadata;
extern const GUID IID_MediaSideDataDOVIMetadataV2;

class CBaseAllocator;
class CMediaSample;
interface IMediaSample;

// a sample of the filter's own allocator that a decoder can hang such data on
CMediaSample* CreateMediaSampleWithSideData(TCHAR* name, CBaseAllocator* allocator, HRESULT* result, LPBYTE buffer, LONG length);

// copies the HDR data of one sample to another; S_FALSE where there was none or either sample cannot hold any
HRESULT CopyHDRMediaSideData(IMediaSample* source, IMediaSample* destination);
