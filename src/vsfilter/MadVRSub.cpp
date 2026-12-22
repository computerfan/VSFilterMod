/*
 *  Subtitles drawn in madVR's render callback, over the picture it has finished.
 */

#include "stdafx.h"
#include "MadVRSub.h"
#include "TextInputPin.h"
#include "VSFilter.h"
#include "..\SubPic\MemSubPic.h"
#include <moreuuids.h>
#include "systray.h"
#include "..\DSUtil\DSUtil.h"
#include <vector>
#include <algorithm>

static const char s_osdName[] = "VSFilterMod.Subtitles";

//
// CMadVROsd: the callback madVR calls once it is done with a frame
//
// The frame is copied to 8 bits on the GPU and read back; the script is drawn onto that copy as onto any RGB32
// picture; the pixels it changed are marked in alpha and only they go back, through an alpha test, so the rest of
// the picture stays as madVR made it (10 bits, dithered). Nothing is read back while no subtitle is showing.

class CMadVROsd : public IOsdRenderCallback
{
    LONG m_ref;
    CCritSec m_cs; // one frame at a time; Detach waits for the one being drawn
    CMadVRSubFilter* m_filter;

    CComPtr<IDirect3DDevice9> m_dev;
    CComPtr<IDirect3DSurface9> m_rt8, m_sys, m_texSurf;
    CComPtr<IDirect3DTexture9> m_tex;
    int m_w, m_h;
    std::vector<DWORD> m_orig;

    // the last frame drawn, which madVR may ask for again (it renders a frame more than once): m_tex holds it
    struct Last
    {
        bool valid, changed;
        REFERENCE_TIME rt;
        ISubPicProvider* provider; // compared only
        unsigned gen;
        int w, h;
        RECT vid, box;
    } m_last;

    void Release3D()
    {
        m_last.valid = false;
        m_rt8 = NULL;
        m_sys = NULL;
        m_texSurf = NULL;
        m_tex = NULL;
        m_w = m_h = 0;
    }

    bool Alloc(int w, int h)
    {
        if(w == m_w && h == m_h && m_rt8) return true;
        Release3D();
        if(FAILED(m_dev->CreateRenderTarget(w, h, D3DFMT_A8R8G8B8, D3DMULTISAMPLE_NONE, 0, FALSE, &m_rt8, NULL))
           || FAILED(m_dev->CreateOffscreenPlainSurface(w, h, D3DFMT_A8R8G8B8, D3DPOOL_SYSTEMMEM, &m_sys, NULL))
           || FAILED(m_dev->CreateTexture(w, h, 1, 0, D3DFMT_A8R8G8B8, D3DPOOL_DEFAULT, &m_tex, NULL))
           || FAILED(m_tex->GetSurfaceLevel(0, &m_texSurf)))
        {
            Release3D();
            return false;
        }
        m_w = w;
        m_h = h;
        m_orig.resize((size_t)w * h);
        return true;
    }

    // m_tex's `box` onto the same place in rt, only the texels whose alpha is set; madVR's state is put back after
    HRESULT DrawBack(IDirect3DSurface9* rt, const D3DSURFACE_DESC& d, const RECT& box)
    {
        CComPtr<IDirect3DStateBlock9> sb;
        HRESULT hr = m_dev->CreateStateBlock(D3DSBT_ALL, &sb);
        if(FAILED(hr)) return hr;
        m_dev->SetRenderTarget(0, rt);
        m_dev->SetVertexShader(NULL);
        m_dev->SetPixelShader(NULL);
        m_dev->SetFVF(D3DFVF_XYZRHW | D3DFVF_TEX1);
        m_dev->SetTexture(0, m_tex);
        m_dev->SetTextureStageState(0, D3DTSS_COLOROP, D3DTOP_SELECTARG1);
        m_dev->SetTextureStageState(0, D3DTSS_COLORARG1, D3DTA_TEXTURE);
        m_dev->SetTextureStageState(0, D3DTSS_ALPHAOP, D3DTOP_SELECTARG1);
        m_dev->SetTextureStageState(0, D3DTSS_ALPHAARG1, D3DTA_TEXTURE);
        m_dev->SetTextureStageState(1, D3DTSS_COLOROP, D3DTOP_DISABLE);
        m_dev->SetTextureStageState(1, D3DTSS_ALPHAOP, D3DTOP_DISABLE);
        m_dev->SetSamplerState(0, D3DSAMP_MINFILTER, D3DTEXF_POINT);
        m_dev->SetSamplerState(0, D3DSAMP_MAGFILTER, D3DTEXF_POINT);
        m_dev->SetSamplerState(0, D3DSAMP_MIPFILTER, D3DTEXF_NONE);
        m_dev->SetSamplerState(0, D3DSAMP_ADDRESSU, D3DTADDRESS_CLAMP);
        m_dev->SetSamplerState(0, D3DSAMP_ADDRESSV, D3DTADDRESS_CLAMP);
        m_dev->SetSamplerState(0, D3DSAMP_SRGBTEXTURE, FALSE);
        m_dev->SetRenderState(D3DRS_SRGBWRITEENABLE, FALSE);
        m_dev->SetRenderState(D3DRS_ALPHABLENDENABLE, FALSE);
        m_dev->SetRenderState(D3DRS_ALPHATESTENABLE, TRUE);
        m_dev->SetRenderState(D3DRS_ALPHAREF, 0x80);
        m_dev->SetRenderState(D3DRS_ALPHAFUNC, D3DCMP_GREATEREQUAL);
        m_dev->SetRenderState(D3DRS_ZENABLE, FALSE);
        m_dev->SetRenderState(D3DRS_STENCILENABLE, FALSE);
        m_dev->SetRenderState(D3DRS_FOGENABLE, FALSE);
        m_dev->SetRenderState(D3DRS_CULLMODE, D3DCULL_NONE);
        m_dev->SetRenderState(D3DRS_LIGHTING, FALSE);
        m_dev->SetRenderState(D3DRS_SCISSORTESTENABLE, FALSE);
        m_dev->SetRenderState(D3DRS_CLIPPLANEENABLE, 0);
        m_dev->SetRenderState(D3DRS_COLORWRITEENABLE, 0xF);
        D3DVIEWPORT9 vp = {0, 0, d.Width, d.Height, 0, 1};
        m_dev->SetViewport(&vp);
        const float u0 = (float)box.left / m_w, u1 = (float)box.right / m_w;
        const float v0 = (float)box.top / m_h, v1 = (float)box.bottom / m_h;
        struct V { float x, y, z, rhw, u, v; } q[4] =
        {
            {box.left - 0.5f, box.top - 0.5f, 0, 1, u0, v0}, {box.right - 0.5f, box.top - 0.5f, 0, 1, u1, v0},
            {box.left - 0.5f, box.bottom - 0.5f, 0, 1, u0, v1}, {box.right - 0.5f, box.bottom - 0.5f, 0, 1, u1, v1}
        };
        const bool own = SUCCEEDED(m_dev->BeginScene());
        hr = m_dev->DrawPrimitiveUP(D3DPT_TRIANGLESTRIP, 2, q, sizeof(V));
        if(own) m_dev->EndScene();
        sb->Apply();
        return hr;
    }

    // a subtitle shows at rt
    static bool Showing(ISubPicProvider* p, REFERENCE_TIME rt, double fps)
    {
        POSITION pos = p->GetStartPosition(rt, fps);
        return pos && p->GetStart(pos, fps) <= rt && rt < p->GetStop(pos, fps);
    }

public:
    CMadVROsd(CMadVRSubFilter* filter) : m_ref(1), m_filter(filter), m_w(0), m_h(0) { m_last.valid = false; }

    void Detach()
    {
        CAutoLock cAutoLock(&m_cs);
        m_filter = NULL;
        Release3D();
        m_dev = NULL;
    }

    STDMETHODIMP QueryInterface(REFIID riid, void** ppv)
    {
        CheckPointer(ppv, E_POINTER);
        if(riid == IID_IUnknown || riid == __uuidof(IOsdRenderCallback))
        {
            *ppv = static_cast<IOsdRenderCallback*>(this);
            AddRef();
            return S_OK;
        }
        *ppv = NULL;
        return E_NOINTERFACE;
    }
    STDMETHODIMP_(ULONG) AddRef() { return InterlockedIncrement(&m_ref); }
    STDMETHODIMP_(ULONG) Release()
    {
        const LONG r = InterlockedDecrement(&m_ref);
        if(!r) delete this;
        return r;
    }

    STDMETHODIMP SetDevice(IDirect3DDevice9* dev)
    {
        CAutoLock cAutoLock(&m_cs);
        Release3D();
        m_dev = dev;
        return S_OK;
    }

    STDMETHODIMP ClearBackground(LPCSTR, REFERENCE_TIME, RECT*, RECT*)
    {
        return CALLBACK_EMPTY;
    }

    // Always CALLBACK_INFO_DISPLAY while attached, frames without subtitles too: told nothing is drawn, madVR stops
    // calling with each frame it renders.
    STDMETHODIMP RenderOsd(LPCSTR, REFERENCE_TIME frameStart, RECT* fullOutputRect, RECT* activeVideoRect)
    {
        CAutoLock cAutoLock(&m_cs);
        if(!m_filter || !m_dev) return CALLBACK_EMPTY;

        CComPtr<ISubPicProvider> p;
        REFERENCE_TIME rt = 0;
        double fps = 25;
        unsigned gen = 0;
        if(!m_filter->FrameSubs(frameStart, p, rt, fps, gen) || !Showing(p, rt, fps))
            return CALLBACK_INFO_DISPLAY;

        CComPtr<IDirect3DSurface9> target;
        D3DSURFACE_DESC d;
        if(FAILED(m_dev->GetRenderTarget(0, &target)) || FAILED(target->GetDesc(&d)) || !Alloc(d.Width, d.Height))
            return CALLBACK_INFO_DISPLAY;
        const int w = m_w, h = m_h;

        // the same frame again: what was drawn on it last time
        if(m_last.valid && m_last.rt == rt && m_last.provider == p && m_last.gen == gen && m_last.w == w && m_last.h == h
           && EqualRect(&m_last.vid, activeVideoRect))
        {
            if(m_last.changed) DrawBack(target, d, m_last.box);
            return CALLBACK_INFO_DISPLAY;
        }
        m_last.valid = false;

        // the picture, read back in 8 bits
        D3DLOCKED_RECT lr;
        if(FAILED(m_dev->StretchRect(target, NULL, m_rt8, NULL, D3DTEXF_NONE))
           || FAILED(m_dev->GetRenderTargetData(m_rt8, m_sys))
           || FAILED(m_sys->LockRect(&lr, NULL, 0)))
            return CALLBACK_INFO_DISPLAY;
        BYTE* bits = (BYTE*)lr.pBits;
        for(int y = 0; y < h; y++)
            memcpy(&m_orig[(size_t)y * w], bits + (size_t)y * lr.Pitch, (size_t)w * 4);

        // the script drawn onto it
        SubPicDesc spd;
        spd.type = MSP_RGB32;
        spd.w = w;
        spd.h = h;
        spd.bpp = 32;
        spd.pitch = lr.Pitch;
        spd.bits = bits;
        spd.vidrect = *activeVideoRect;
        RECT bbox = {0, 0, 0, 0};
        p->Lock();
        p->Render(spd, rt, fps, bbox);
        p->Unlock();

        // what it changed, within the box Render tells (and a pixel around it): alpha set there and clear elsewhere,
        // and the bounds of it
        CRect b(bbox);
        b.InflateRect(1, 1);
        b &= CRect(0, 0, w, h);
        RECT box = {w, h, 0, 0};
        int changed = 0;
        for(int y = b.top; y < b.bottom; y++)
        {
            DWORD* row = (DWORD*)(bits + (size_t)y * lr.Pitch);
            const DWORD* o = &m_orig[(size_t)y * w];
            int x0 = -1, x1 = -1;
            for(int x = b.left; x < b.right; x++)
            {
                if((row[x] ^ o[x]) & 0xFFFFFF)
                {
                    row[x] |= 0xFF000000;
                    if(x0 < 0) x0 = x;
                    x1 = x;
                    changed++;
                }
                else
                    row[x] &= 0xFFFFFF;
            }
            if(x0 >= 0)
            {
                box.left = std::min<LONG>(box.left, x0);
                box.right = std::max<LONG>(box.right, x1 + 1);
                box.top = std::min<LONG>(box.top, y);
                box.bottom = y + 1;
            }
        }
        m_sys->UnlockRect();

        bool ok = true;
        if(changed)
        {
            POINT pt = {box.left, box.top};
            ok = SUCCEEDED(m_dev->UpdateSurface(m_sys, &box, m_texSurf, &pt));
            if(ok)
                DrawBack(target, d, box);
        }
        if(ok)
        {
            m_last.valid = true;
            m_last.changed = changed > 0;
            m_last.rt = rt;
            m_last.provider = p;
            m_last.gen = gen;
            m_last.w = w;
            m_last.h = h;
            m_last.vid = *activeVideoRect;
            m_last.box = box;
        }
        return CALLBACK_INFO_DISPLAY;
    }
};

//
// CMadVRSubFilter
//

thread_local bool CMadVRSubFilter::s_quietJoin = false;

CMadVRSubFilter::CMadVRSubFilter(LPUNKNOWN punk, HRESULT* phr, const GUID& clsid)
    : CDirectVobSubFilter(punk, phr, clsid)
    , m_osd(NULL)
    , m_fStarted(false)
{
    m_fNoQueue = true;
}

CMadVRSubFilter::~CMadVRSubFilter()
{
    Detach();
}

STDMETHODIMP CMadVRSubFilter::NonDelegatingQueryInterface(REFIID riid, void** ppv)
{
    if(riid == IID_IAMFilterMiscFlags) return GetInterface(static_cast<IAMFilterMiscFlags*>(this), ppv);
    return __super::NonDelegatingQueryInterface(riid, ppv);
}

bool CMadVRSubFilter::Enabled()
{
    AFX_MANAGE_STATE(AfxGetStaticModuleState());
    return !!theApp.GetProfileInt(ResStr(IDS_R_GENERAL), _T("MadVR"), 1);
}

IMadVROsdServices* CMadVRSubFilter::FindMadVR(IFilterGraph* pGraph)
{
    if(!pGraph) return NULL;
    BeginEnumFilters(pGraph, pEF, pBF)
    {
        IMadVROsdServices* mvr = NULL;
        if(SUCCEEDED(pBF->QueryInterface(__uuidof(IMadVROsdServices), (void**)&mvr)) && mvr)
            return mvr;
    }
    EndEnumFilters
    return NULL;
}

CBasePin* CMadVRSubFilter::GetPin(int n)
{
    return n >= 0 && n < (int)m_pTextInput.GetCount() ? m_pTextInput[n] : NULL;
}

int CMadVRSubFilter::GetPinCount()
{
    return (int)m_pTextInput.GetCount();
}

HRESULT CMadVRSubFilter::CheckInputType(const CMediaType* mtIn)
{
    return VFW_E_TYPE_NOT_ACCEPTED; // no video goes through this filter
}

STDMETHODIMP CMadVRSubFilter::QueryFilterInfo(FILTER_INFO* pInfo)
{
    CheckPointer(pInfo, E_POINTER);
    HRESULT hr = CBaseFilter::QueryFilterInfo(pInfo);
    if(SUCCEEDED(hr))
    {
        CAutoLock cAutoLock(&m_csOsd);
        wcscpy_s(pInfo->achName, m_mvr ? L"VSFilterMod (madVR)" : L"VSFilterMod (madVR, not found yet)");
    }
    return hr;
}

STDMETHODIMP CMadVRSubFilter::JoinFilterGraph(IFilterGraph* pGraph, LPCWSTR pName)
{
    if(!pGraph)
    {
        Detach();
        return __super::JoinFilterGraph(pGraph, pName);
    }

    BeginEnumFilters(pGraph, pEF, pBF)
    {
        if(pBF != (IBaseFilter*)this && GetCLSID(pBF) == __uuidof(CMadVRSubFilter))
            return E_FAIL;
    }
    EndEnumFilters

    HRESULT hr = __super::JoinFilterGraph(pGraph, pName);
    if(FAILED(hr)) return hr;

    // DirectVobSub in the video chain would draw the same subtitles and turn the video into RGB32 before madVR (unless
    // it is the one adding this filter: it steps aside by itself)
    if(!s_quietJoin)
        GetRidOfVSFilter();

    // the subtitles beside the video, found as DirectVobSub finds them
    CStringW fn;
    BeginEnumFilters(pGraph, pEF, pBF)
    {
        if(CComQIPtr<IFileSourceFilter> pFSF = pBF)
        {
            LPOLESTR fnw = NULL;
            if(FAILED(pFSF->GetCurFile(&fnw, NULL)) || !fnw)
                continue;
            fn = fnw;
            CoTaskMemFree(fnw);
            break;
        }
    }
    EndEnumFilters
    if(!fn.IsEmpty())
        put_FileName((LPWSTR)(LPCWSTR)fn);

    return hr;
}

// As XySubFilter does: each DirectVobSub's video input and output are joined straight to each other, its subtitle
// streams moved over here, and it leaves the graph.
void CMadVRSubFilter::GetRidOfVSFilter()
{
    for(int guard = 0; guard < 8; guard++)
    {
        CComPtr<IBaseFilter> pBF = FindFilter(__uuidof(CDirectVobSubFilter2), m_pGraph);
        if(!pBF) pBF = FindFilter(__uuidof(CDirectVobSubFilter), m_pGraph);
        if(!pBF) break;

        CComPtr<IPin> videoOut, videoIn; // the decoder's output, the renderer's input
        std::vector<CComPtr<IPin> > subs;
        std::vector<CComPtr<IPin> > pins;
        BeginEnumPins(pBF, pEP, pPin)
        {
            pins.push_back(pPin);
        }
        EndEnumPins
        // what each pin is connected to, all noted first (its video output goes when its input is disconnected)
        std::vector<CComPtr<IPin> > ends(pins.size());
        for(size_t i = 0; i < pins.size(); i++)
        {
            CComPtr<IPin> pTo;
            PIN_DIRECTION dir;
            if(FAILED(pins[i]->QueryDirection(&dir)) || FAILED(pins[i]->ConnectedTo(&pTo)))
                continue;
            CMediaType mt;
            const bool video = SUCCEEDED(pins[i]->ConnectionMediaType(&mt)) && mt.majortype == MEDIATYPE_Video;
            ends[i] = pTo;
            if(dir == PINDIR_OUTPUT) videoIn = pTo;
            else if(video) videoOut = pTo;
            else subs.push_back(pTo);
        }
        for(size_t i = 0; i < pins.size(); i++)
        {
            if(!ends[i]) continue;
            m_pGraph->Disconnect(ends[i]);
            m_pGraph->Disconnect(pins[i]);
        }
        if(FAILED(m_pGraph->RemoveFilter(pBF)))
            break;
        if(videoOut && videoIn && FAILED(m_pGraph->ConnectDirect(videoOut, videoIn, NULL)))
            if(CComQIPtr<IGraphBuilder> gb = m_pGraph)
                gb->Connect(videoOut, videoIn);
        for(size_t i = 0; i < subs.size(); i++)
            if(CBasePin* free = GetPin(GetPinCount() - 1))
                m_pGraph->ConnectDirect(subs[i], free, NULL);
    }
}

void CMadVRSubFilter::Attach()
{
    CAutoLock cAutoLock(&m_csOsd);
    if(m_mvr || !m_pGraph) return;

    CComPtr<IMadVROsdServices> mvr;
    mvr.Attach(FindMadVR(m_pGraph));
    if(!mvr) return;

    // the video's frame rate and pixel aspect ratio, from what madVR takes in
    if(CComQIPtr<IBaseFilter> pBF = mvr)
    {
        CComPtr<IPin> pin = GetFirstPin(pBF, PINDIR_INPUT);
        CMediaType mt;
        if(pin && SUCCEEDED(pin->ConnectionMediaType(&mt)))
        {
            CAutoLock cAutoLock2(&m_csQueueLock);
            REFERENCE_TIME atpf = 0;
            if(mt.formattype == FORMAT_VideoInfo2 && mt.cbFormat >= sizeof(VIDEOINFOHEADER2))
            {
                m_CurrentVIH2 = *(VIDEOINFOHEADER2*)mt.Format();
                atpf = m_CurrentVIH2.AvgTimePerFrame;
            }
            else if(mt.formattype == FORMAT_VideoInfo && mt.cbFormat >= sizeof(VIDEOINFOHEADER))
                atpf = ((VIDEOINFOHEADER*)mt.Format())->AvgTimePerFrame;
            if(atpf > 0) m_fps = 10000000.0 / atpf;
        }
    }

    CMadVROsd* osd = new CMadVROsd(this);
    if(FAILED(mvr->OsdSetRenderCallback(s_osdName, osd, NULL)))
    {
        osd->Detach();
        osd->Release();
        return;
    }
    m_osd = osd;
    m_mvr = mvr;

    // the tray icon, as DirectVobSub shows it once its output is connected
    if(!m_hSystrayThread)
    {
        m_tbid.graph = m_pGraph;
        m_tbid.dvs = static_cast<IDirectVobSub*>(this);
        DWORD tid;
        m_hSystrayThread = CreateThread(0, 0, SystrayThreadProc, &m_tbid, 0, &tid);
    }
}

void CMadVRSubFilter::Detach()
{
    CComPtr<IMadVROsdServices> mvr;
    CMadVROsd* osd;
    {
        CAutoLock cAutoLock(&m_csOsd);
        mvr = m_mvr;
        m_mvr = NULL;
        osd = m_osd;
        m_osd = NULL;
    }
    if(osd) osd->Detach(); // waits for a frame being drawn
    if(mvr) mvr->OsdSetRenderCallback(s_osdName, NULL, NULL);
    if(osd) osd->Release();
}

bool CMadVRSubFilter::FrameSubs(REFERENCE_TIME frameStart, CComPtr<ISubPicProvider>& provider, REFERENCE_TIME& rt, double& fps,
                                unsigned& gen)
{
    CAutoLock cAutoLock(&m_csQueueLock);
    if(!m_pProvider) return false;
    provider = m_pProvider;
    m_tPrev = frameStart;
    rt = CalcCurrentTime();
    fps = m_fps;
    gen = m_subGen;
    return true;
}

STDMETHODIMP CMadVRSubFilter::Pause()
{
    CAutoLock cAutoLock(m_pLock);
    if(!m_fStarted)
    {
        // what DirectVobSub's StartStreaming does with the streams: the chosen one is taken up
        m_fStarted = true;
        m_fLoading = false;
        m_tbid.fRunOnce = true;
        if(m_fMediaFPSEnabled) put_MediaFPS(m_fMediaFPSEnabled, m_MediaFPS);
        UpdateSubtitle(false);
    }
    Attach();
    return CBaseFilter::Pause();
}

STDMETHODIMP CMadVRSubFilter::Stop()
{
    return CBaseFilter::Stop();
}

//
// CMadVRSubAutoLoader
//

CMadVRSubAutoLoader::CPin::CPin(CMadVRSubAutoLoader* pFilter, CCritSec* pLock, HRESULT* phr)
    : CBaseInputPin(NAME("CMadVRSubAutoLoader::CPin"), pFilter, pLock, phr, L"Input")
    , m_loader(pFilter)
{
}

HRESULT CMadVRSubAutoLoader::CPin::CheckMediaType(const CMediaType* pmt)
{
    return m_loader->Check(pmt);
}

CMadVRSubAutoLoader::CMadVRSubAutoLoader(LPUNKNOWN punk, HRESULT* phr)
    : CBaseFilter(NAME("CMadVRSubAutoLoader"), punk, &m_lock, __uuidof(CMadVRSubAutoLoader))
{
    m_pin = new CPin(this, &m_lock, phr);
}

CMadVRSubAutoLoader::~CMadVRSubAutoLoader()
{
    delete m_pin;
}

CBasePin* CMadVRSubAutoLoader::GetPin(int n)
{
    return n == 0 ? m_pin : NULL;
}

int CMadVRSubAutoLoader::GetPinCount()
{
    return 1;
}

STDMETHODIMP CMadVRSubAutoLoader::JoinFilterGraph(IFilterGraph* pGraph, LPCWSTR pName)
{
    if(pGraph)
    {
        AFX_MANAGE_STATE(AfxGetStaticModuleState());

        // the same programs DirectVobSub keeps out of
        static const TCHAR* const blacklisted[] =
        {
            _T("WM8EUTIL."), _T("explorer."), _T("producer."), _T("GoogleDesktopIndex."), _T("GoogleDesktopDisplay."),
            _T("GoogleDesktopCrawl."),
        };
        for(size_t i = 0; i < countof(blacklisted); i++)
            if(theApp.m_AppName.Find(blacklisted[i]) >= 0)
                return E_FAIL;

        if(!CMadVRSubFilter::Enabled() || FindFilter(__uuidof(CMadVRSubFilter), pGraph))
            return E_FAIL;
    }
    return __super::JoinFilterGraph(pGraph, pName);
}

// whether DirectVobSub would load here: a subtitle stream on some filter, or a subtitle file beside the video
bool CMadVRSubAutoLoader::HasSubtitles(IFilterGraph* pGraph)
{
    AFX_MANAGE_STATE(AfxGetStaticModuleState());

    const int level = theApp.GetProfileInt(ResStr(IDS_R_GENERAL), ResStr(IDS_RG_LOADLEVEL), 0) & 3;
    bool external = !!theApp.GetProfileInt(ResStr(IDS_R_GENERAL), ResStr(IDS_RG_EXTERNALLOAD), 1);
    bool web = !!theApp.GetProfileInt(ResStr(IDS_R_GENERAL), ResStr(IDS_RG_WEBLOAD), 0);
    bool embedded = !!theApp.GetProfileInt(ResStr(IDS_R_GENERAL), ResStr(IDS_RG_EMBEDDEDLOAD), 1);
    if(level < 0 || level >= 2) return false;
    if(level == 1) return true;

    CStringW fn;
    bool streams = false;
    BeginEnumFilters(pGraph, pEF, pBF)
    {
        if(fn.IsEmpty())
            if(CComQIPtr<IFileSourceFilter> pFSF = pBF)
            {
                LPOLESTR fnw = NULL;
                if(SUCCEEDED(pFSF->GetCurFile(&fnw, NULL)) && fnw)
                {
                    fn = fnw;
                    CoTaskMemFree(fnw);
                }
            }
        if(embedded && !streams)
        {
            BeginEnumPins(pBF, pEP, pPin)
            {
                PIN_DIRECTION dir;
                if(FAILED(pPin->QueryDirection(&dir)) || dir != PINDIR_OUTPUT) continue;
                BeginEnumMediaTypes(pPin, pEM, pmt)
                {
                    if(pmt->majortype == MEDIATYPE_Text || pmt->majortype == MEDIATYPE_Subtitle)
                    {
                        streams = true;
                        break;
                    }
                }
                EndEnumMediaTypes(pmt)
                if(streams) break;
            }
            EndEnumPins
        }
    }
    EndEnumFilters
    if(streams) return true;

    if(fn.IsEmpty() || !(external || web) || (!web && (wcsstr(fn, L"http://") || wcsstr(fn, L"mms://"))))
        return false;

    CAtlArray<CString> paths;
    for(ptrdiff_t i = 0; i < 10; i++)
    {
        CString tmp;
        tmp.Format(IDS_RP_PATH, i);
        CString path = theApp.GetProfileString(ResStr(IDS_R_DEFTEXTPATHES), tmp);
        if(!path.IsEmpty()) paths.Add(path);
    }
    CAtlArray<SubFile> ret;
    GetSubFileNames(fn, paths, ret);
    return ret.GetCount() > 0;
}

// Never connects. Once madVR is in the graph (and no filter of ours yet), and there are subtitles, the filter is
// added; for a subtitle pin it also goes into the cache, so the pin being rendered finds it (as XySubFilter's
// loader does).
HRESULT CMadVRSubAutoLoader::Check(const CMediaType* pmt)
{
    if(!m_pGraph || FindFilter(__uuidof(CMadVRSubFilter), m_pGraph))
        return E_FAIL;
    CComPtr<IMadVROsdServices> mvr;
    mvr.Attach(CMadVRSubFilter::FindMadVR(m_pGraph));
    if(!mvr || !HasSubtitles(m_pGraph))
        return E_FAIL;

    HRESULT hr = S_OK;
    CComPtr<IBaseFilter> pBF = new CMadVRSubFilter(NULL, &hr);
    if(FAILED(hr) || FAILED(m_pGraph->AddFilter(pBF, L"VSFilterMod (madVR)")))
        return E_FAIL;
    if(pmt->majortype == MEDIATYPE_Subtitle || pmt->majortype == MEDIATYPE_Text)
        if(CComQIPtr<IGraphConfig> pGC = m_pGraph)
            pGC->AddFilterToCache(pBF);
    return E_FAIL;
}
