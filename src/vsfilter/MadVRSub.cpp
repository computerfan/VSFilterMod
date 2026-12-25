/*
 *  Subtitles drawn in madVR's render callback, over the picture it has finished.
 */

#include "stdafx.h"
#include "MadVRSub.h"
#include "TextInputPin.h"
#include "VSFilter.h"
#include "..\SubPic\MemSubPic.h"
#include <moreuuids.h>
#include <dxgi1_6.h>
#include "systray.h"
#include "..\DSUtil\DSUtil.h"
#include "..\subtitles\Parallel.h"
#include <vector>
#include <algorithm>

static const char s_osdName[] = "VSFilterMod.Subtitles";

//
// madVR sending HDR (BT.2020, PQ) to the display
//
// Scripts are written for SDR: 8 bits, BT.709, gamma 2.4. So the picture is split as for HDR footage in AviSynth: its
// light up to SDR white (203 nits, ITU-R BT.2408), which the script is drawn on as usual, and the light beyond that up
// to kHdrTop whites, which it is drawn on in the HDR pass (CRenderedTextSubtitle::m_hdrPass): there lines cover what is
// below them and give the light of their \hdr. The sum of the two goes back, in PQ, where the script changed the
// picture. Light is counted in SDR whites.

static const double kHdrWhite = 203, kHdrTop = 12;

struct HdrTables
{
    float light[1024];          // of a 10-bit PQ code
    float fromGamma[256];       // of an 8-bit gamma 2.4 code
    BYTE toGamma[4097];         // the 8-bit gamma 2.4 code of light 0..1, by its square root
    float toPQ[4098];           // the 10-bit PQ code of light 0..10000 nits, by its fourth root

    HdrTables()
    {
        const double m1 = 0.1593017578125, m2 = 78.84375, c1 = 0.8359375, c2 = 18.8515625, c3 = 18.6875;
        for(int i = 0; i < 1024; i++)
        {
            const double e = pow(i / 1023.0, 1 / m2);
            light[i] = (float)(pow(std::max<double>(0, e - c1) / (c2 - c3 * e), 1 / m1) * 10000 / kHdrWhite);
        }
        for(int i = 0; i < 256; i++) fromGamma[i] = (float)pow(i / 255.0, 2.4);
        for(int i = 0; i < 4097; i++) toGamma[i] = (BYTE)(255 * pow(i / 4096.0, 2 / 2.4) + 0.5);
        for(int i = 0; i < 4098; i++)
        {
            const double y = pow(std::min<double>(1, pow(i / 4096.0, 4)), m1);
            toPQ[i] = (float)(1023 * pow((c1 + c2 * y) / (1 + c3 * y), m2));
        }
    }

    DWORD Gamma(float l) const { return toGamma[(int)(sqrtf(l < 0 ? 0 : l > 1 ? 1 : l) * 4096 + 0.5f)]; }
    DWORD PQ(float l) const
    {
        l *= (float)(kHdrWhite / 10000);
        const float q = sqrtf(sqrtf(l < 0 ? 0 : l > 1 ? 1 : l)) * 4096;
        const int i = (int)q;
        return (DWORD)(toPQ[i] + (toPQ[i + 1] - toPQ[i]) * (q - i) + 0.5f);
    }
    // a pixel's light (r, g, b) in BT.709, below 0 where it lies outside that; p: A2R10G10B10, BT.2020
    void Light(DWORD p, float c[3]) const
    {
        const float r = light[(p >> 20) & 1023], g = light[(p >> 10) & 1023], b = light[p & 1023];
        c[0] = 1.6605f * r - 0.5876f * g - 0.0728f * b;
        c[1] = -0.1246f * r + 1.1329f * g - 0.0083f * b;
        c[2] = -0.0182f * r - 0.1006f * g + 1.1187f * b;
    }
    DWORD Code(const float c[3]) const
    {
        return PQ(0.6274f * c[0] + 0.3293f * c[1] + 0.0433f * c[2]) << 20
            | PQ(0.0691f * c[0] + 0.9195f * c[1] + 0.0114f * c[2]) << 10
            | PQ(0.0164f * c[0] + 0.0880f * c[1] + 0.8956f * c[2]);
    }
};

static const HdrTables& Hdr()
{
    static const HdrTables t;
    return t;
}

//
// CMadVROsd: the callback madVR calls once it is done with a frame
//
// The frame is copied to 8 bits on the GPU and read back; the script is drawn onto that copy as onto any RGB32
// picture; the pixels it changed are marked in alpha and only they go back, through an alpha test, so the rest of
// the picture stays as madVR made it (10 bits, dithered). Nothing is read back while no subtitle is showing.

// a DLL of Windows, from the system's folder by its whole path
static HMODULE SystemDll(const wchar_t* name)
{
    wchar_t path[MAX_PATH + 32];
    const UINT n = GetSystemDirectoryW(path, MAX_PATH);
    if(!n || n >= MAX_PATH || wcslen(name) > 30) return NULL;
    wcscat_s(path, L"\\");
    wcscat_s(path, name);
    return LoadLibraryW(path);
}

class CMadVROsd : public IOsdRenderCallback
{
    LONG m_ref;
    CCritSec m_cs; // one frame at a time; Detach waits for the one being drawn
    CMadVRSubFilter* m_filter;

    CComPtr<IDirect3DDevice9> m_dev;
    CComPtr<IDirect3DSurface9> m_rt8, m_sys, m_texSurf;
    CComPtr<IDirect3DTexture9> m_tex;
    int m_w, m_h;
    D3DFORMAT m_fmt;
    std::vector<DWORD> m_orig;
    std::vector<DWORD> m_film; // the film's picture where it is larger than the window: see RenderOsd

    CComPtr<IMadVRInfo> m_info;
    CComPtr<IMadVRSettings> m_settings;
    bool m_pq;          // madVR is set to send this display PQ, as asked at m_pqAsked
    DWORD m_pqAsked;
    std::vector<DWORD> m_drawn, m_over, m_overDrawn; // HDR: the picture up to white as drawn on; the light beyond it
    struct { ISubPicProvider* provider; unsigned gen; bool has; } m_hdrTag; // whether the script has \hdr

    // the last frame drawn, which madVR may ask for again (it renders a frame more than once): m_tex holds it
    struct Last
    {
        bool valid, changed, hdr;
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

    bool Alloc(int w, int h, bool hdr)
    {
        const D3DFORMAT fmt = hdr ? D3DFMT_A2R10G10B10 : D3DFMT_A8R8G8B8;
        if(w == m_w && h == m_h && fmt == m_fmt && m_rt8) return true;
        Release3D();
        if(FAILED(m_dev->CreateRenderTarget(w, h, fmt, D3DMULTISAMPLE_NONE, 0, FALSE, &m_rt8, NULL))
           || FAILED(m_dev->CreateOffscreenPlainSurface(w, h, fmt, D3DPOOL_SYSTEMMEM, &m_sys, NULL))
           || FAILED(m_dev->CreateTexture(w, h, 1, 0, fmt, D3DPOOL_DEFAULT, &m_tex, NULL))
           || FAILED(m_tex->GetSurfaceLevel(0, &m_texSurf)))
        {
            Release3D();
            return false;
        }
        m_w = w;
        m_h = h;
        m_fmt = fmt;
        return true;
    }

    // The script onto the film's picture at bits (A8R8G8B8, w by h): what it changed has alpha set after, clear
    // elsewhere; returns the number of pixels changed and their bounds.
    int DrawSdr(ISubPicProvider* p, REFERENCE_TIME rt, double fps, int w, int h, BYTE* bits, int pitch, RECT& box)
    {
        int changed = 0;
        m_orig.resize((size_t)w * h);
        for(int y = 0; y < h; y++)
            memcpy(&m_orig[(size_t)y * w], bits + (size_t)y * pitch, (size_t)w * 4);

        // the script drawn onto it
        SubPicDesc spd;
        spd.type = MSP_RGB32;
        spd.w = w;
        spd.h = h;
        spd.bpp = 32;
        spd.pitch = pitch;
        spd.bits = bits;
        spd.vidrect = CRect(0, 0, w, h);
        RECT bbox = {0, 0, 0, 0};
        p->Lock();
        p->Render(spd, rt, fps, bbox);
        p->Unlock();

        // what it changed, within the box Render tells (and a pixel around it): alpha set there and clear elsewhere,
        // and the bounds of it
        CRect b(bbox);
        b.InflateRect(1, 1);
        b &= CRect(0, 0, w, h);
        for(int y = b.top; y < b.bottom; y++)
        {
            DWORD* row = (DWORD*)(bits + (size_t)y * pitch);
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
        return changed;
    }

    // Windows has the display madVR draws on in HDR mode (Windows 10 on; DXGI tells)
    bool DisplayInHdr()
    {
        typedef HRESULT (WINAPI* CreateFactory)(REFIID, void**);
        static const HMODULE dxgi = SystemDll(L"dxgi.dll");
        static const CreateFactory create = dxgi ? (CreateFactory)GetProcAddress(dxgi, "CreateDXGIFactory1") : NULL;
        D3DDEVICE_CREATION_PARAMETERS cp;
        CComPtr<IDirect3D9> d3d;
        CComPtr<IDXGIFactory1> factory;
        if(!create || FAILED(m_dev->GetCreationParameters(&cp)) || FAILED(m_dev->GetDirect3D(&d3d))
           || FAILED(create(__uuidof(IDXGIFactory1), (void**)&factory)))
            return false;
        const HMONITOR monitor = d3d->GetAdapterMonitor(cp.AdapterOrdinal);
        CComPtr<IDXGIAdapter1> adapter;
        for(UINT a = 0; SUCCEEDED(factory->EnumAdapters1(a, &adapter)); a++, adapter.Release())
        {
            CComPtr<IDXGIOutput> output;
            for(UINT o = 0; SUCCEEDED(adapter->EnumOutputs(o, &output)); o++, output.Release())
            {
                CComQIPtr<IDXGIOutput6> output6 = output;
                DXGI_OUTPUT_DESC1 d;
                if(output6 && SUCCEEDED(output6->GetDesc1(&d)) && d.Monitor == monitor)
                    return d.ColorSpace == DXGI_COLOR_SPACE_RGB_FULL_G2084_NONE_P2020;
            }
        }
        return false;
    }

    // The picture madVR has finished is PQ. Its "hdrOutput" says so of any HDR video, also where it has turned it into
    // SDR for the display, so what it is set to do on this display is asked too (once a second).
    bool PictureInPQ()
    {
        bool hdr = false;
        if(!m_info || !m_settings || FAILED(m_info->GetBool("hdrOutput", &hdr)) || !hdr) return false;
        const DWORD now = GetTickCount();
        if(!m_pqAsked || now - m_pqAsked > 1000)
        {
            WCHAR mode[64] = L"";
            int len = _countof(mode);
            BOOL out = FALSE;
            if(!m_settings->SettingsGetString(L"hdrMode", mode, &len)) mode[0] = 0;
            if(!m_settings->SettingsGetBoolean(L"hdrOutputHdr", &out)) out = FALSE;
            if(!_wcsicmp(mode, L"passthrough")) m_pq = true;
            else if(!_wcsicmp(mode, L"auto")) m_pq = DisplayInHdr();
            else m_pq = !!out; // it maps the tones itself: to SDR, or to HDR
            m_pqAsked = now | 1;
        }
        return m_pq;
    }

    // The script onto the film's PQ picture at bits (A2R10G10B10, w by h): what it changed is written there with alpha
    // set, clear elsewhere; returns the number of pixels changed and their bounds.
    int DrawHdr(ISubPicProvider* p, unsigned gen, REFERENCE_TIME rt, double fps, int w, int h, BYTE* bits, int pitch,
                RECT& box)
    {
        const HdrTables& T = Hdr();
        const float top = (float)(kHdrTop - 1);
        m_orig.resize((size_t)w * h);

        // the picture up to white, in the script's terms
        volatile LONG beyond = 0;
        vsfm::ParallelRows(h, w, [&](int y0, int y1)
        {
            bool any = false;
            for(int y = y0; y < y1; y++)
            {
                const DWORD* s = (const DWORD*)(bits + (size_t)y * pitch);
                DWORD* d = &m_orig[(size_t)y * w];
                DWORD last = 0, code = 0xFF000000;
                for(int x = 0; x < w; x++)
                {
                    const DWORD v = s[x] & 0x3FFFFFFF;
                    if(v != last)
                    {
                        float c[3];
                        T.Light(v, c);
                        any = any || c[0] > 1 || c[1] > 1 || c[2] > 1;
                        code = 0xFF000000 | T.Gamma(c[0]) << 16 | T.Gamma(c[1]) << 8 | T.Gamma(c[2]);
                        last = v;
                    }
                    d[x] = code;
                }
            }
            if(any) InterlockedExchange(&beyond, 1);
        });
        m_drawn = m_orig;

        SubPicDesc spd;
        spd.type = MSP_RGB32;
        spd.w = w;
        spd.h = h;
        spd.bpp = 32;
        spd.pitch = w * 4;
        spd.bits = m_drawn.data();
        spd.vidrect = CRect(0, 0, w, h);

        CRenderedTextSubtitle* rts = NULL;
        {
            CComQIPtr<ISubStream> ss = p;
            CLSID clsid;
            if(ss && SUCCEEDED(ss->GetClassID(&clsid)) && clsid == __uuidof(CRenderedTextSubtitle))
                rts = static_cast<CRenderedTextSubtitle*>(static_cast<ISubStream*>(ss));
        }

        p->Lock();
        if(rts && (m_hdrTag.provider != p || m_hdrTag.gen != gen))
        {
            m_hdrTag.provider = p;
            m_hdrTag.gen = gen;
            m_hdrTag.has = false;
            for(size_t i = 0; i < rts->GetCount() && !m_hdrTag.has; i++)
                m_hdrTag.has = HasVmoeTag(rts->GetAt(i).str, L"hdr");
        }
        RECT bbox = {0, 0, 0, 0};
        p->Render(spd, rt, fps, bbox);
        CRect b(bbox);
        b.InflateRect(1, 1);
        b &= CRect(0, 0, w, h);

        // the light beyond white, where there is some or the script gives some
        const bool second = !b.IsRectEmpty() && rts && (beyond || m_hdrTag.has);
        if(second)
        {
            m_over.assign((size_t)w * h, 0xFF000000);
            if(beyond)
            {
                CRect r(b);
                r.InflateRect(64, 64); // glass and lenses show what lies beside them
                r &= CRect(0, 0, w, h);
                vsfm::ParallelRows(r.Height(), r.Width(), [&](int y0, int y1)
                {
                    for(int y = r.top + y0; y < r.top + y1; y++)
                    {
                        const DWORD* s = (const DWORD*)(bits + (size_t)y * pitch);
                        DWORD* d = &m_over[(size_t)y * w];
                        for(int x = r.left; x < r.right; x++)
                        {
                            float c[3];
                            T.Light(s[x], c);
                            if(c[0] > 1 || c[1] > 1 || c[2] > 1)
                                d[x] = 0xFF000000 | T.Gamma((c[0] - 1) / top) << 16 | T.Gamma((c[1] - 1) / top) << 8
                                    | T.Gamma((c[2] - 1) / top);
                        }
                    }
                });
            }
            m_overDrawn = m_over;
            spd.bits = m_overDrawn.data();
            RECT bbox2 = {0, 0, 0, 0};
            rts->m_hdrPass = (float)kHdrTop;
            p->Render(spd, rt, fps, bbox2);
            rts->m_hdrPass = 0;
            CRect b2(bbox2);
            b2.InflateRect(1, 1);
            b |= b2 & CRect(0, 0, w, h);
        }
        p->Unlock();

        // The sum, where either changed. What the two parts lost of the picture (their 8 bits, colours outside BT.709,
        // light beyond the top) is added back as far as the picture still shows: whole at the faint edge of a glow, so
        // that no outline shows, and none from a change of 24 codes on.
        CCritSec cs;
        int changed = 0;
        RECT all = {w, h, 0, 0};
        vsfm::ParallelRows(b.Height(), b.Width(), [&](int y0, int y1)
        {
            int n = 0;
            RECT bb = {w, h, 0, 0};
            for(int y = b.top + y0; y < b.top + y1; y++)
            {
                DWORD* s = (DWORD*)(bits + (size_t)y * pitch);
                const size_t at = (size_t)y * w;
                for(int x = b.left; x < b.right; x++)
                {
                    const DWORD o = m_orig[at + x], c = m_drawn[at + x];
                    const DWORD xo = second ? m_over[at + x] : 0, xc = second ? m_overDrawn[at + x] : 0;
                    if(!(((o ^ c) | (xo ^ xc)) & 0xFFFFFF))
                    {
                        s[x] &= 0x3FFFFFFF;
                        continue;
                    }
                    float src[3], out[3];
                    T.Light(s[x], src);
                    int most = 0;
                    for(int k = 0; k < 3; k++)
                    {
                        const int sh = 16 - 8 * k;
                        const int o8 = (o >> sh) & 0xff, c8 = (c >> sh) & 0xff;
                        const int xo8 = (xo >> sh) & 0xff, xc8 = (xc >> sh) & 0xff;
                        most = std::max<int>(most, std::max<int>(abs(o8 - c8), abs(xo8 - xc8)));
                        out[k] = T.fromGamma[c8] + top * T.fromGamma[xc8];
                        src[k] -= T.fromGamma[o8] + top * T.fromGamma[xo8];
                    }
                    if(most < 24)
                    {
                        const float keep = 1 - most / 24.0f;
                        for(int k = 0; k < 3; k++) out[k] += src[k] * keep;
                    }
                    s[x] = 0xC0000000 | T.Code(out);
                    n++;
                    bb.left = std::min<LONG>(bb.left, x);
                    bb.right = std::max<LONG>(bb.right, x + 1);
                    bb.top = std::min<LONG>(bb.top, y);
                    bb.bottom = y + 1;
                }
            }
            if(n)
            {
                CAutoLock lock(&cs);
                changed += n;
                all.left = std::min<LONG>(all.left, bb.left);
                all.right = std::max<LONG>(all.right, bb.right);
                all.top = std::min<LONG>(all.top, bb.top);
                all.bottom = std::max<LONG>(all.bottom, bb.bottom);
            }
        });
        box = all;
        return changed;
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

    // a subtitle shows at rt; under the provider's lock, as lines of an embedded stream are added and its segments
    // made anew under it
    static bool Showing(ISubPicProvider* p, REFERENCE_TIME rt, double fps)
    {
        p->Lock();
        POSITION pos = p->GetStartPosition(rt, fps);
        const bool on = pos && p->GetStart(pos, fps) <= rt && rt < p->GetStop(pos, fps);
        p->Unlock();
        return on;
    }

public:
    CMadVROsd(CMadVRSubFilter* filter, IUnknown* mvr)
        : m_ref(1), m_filter(filter), m_w(0), m_h(0), m_fmt(D3DFMT_UNKNOWN), m_pq(false), m_pqAsked(0)
    {
        m_last.valid = false;
        m_hdrTag.provider = NULL;
        m_hdrTag.gen = 0;
        m_hdrTag.has = false;
        mvr->QueryInterface(__uuidof(IMadVRInfo), (void**)&m_info);
        mvr->QueryInterface(__uuidof(IMadVRSettings), (void**)&m_settings);
    }

    void Detach()
    {
        CAutoLock cAutoLock(&m_cs);
        m_filter = NULL;
        m_info = NULL;
        m_settings = NULL;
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
        const bool hdr = PictureInPQ();
        if(FAILED(m_dev->GetRenderTarget(0, &target)) || FAILED(target->GetDesc(&d)) || !Alloc(d.Width, d.Height, hdr))
            return CALLBACK_INFO_DISPLAY;
        const int w = m_w, h = m_h;

        // the same frame again: what was drawn on it last time
        if(m_last.valid && m_last.rt == rt && m_last.provider == p && m_last.gen == gen && m_last.w == w && m_last.h == h
           && m_last.hdr == hdr && EqualRect(&m_last.vid, activeVideoRect))
        {
            if(m_last.changed) DrawBack(target, d, m_last.box);
            return CALLBACK_INFO_DISPLAY;
        }
        m_last.valid = false;

        // the picture, read back in 8 bits (10 in HDR)
        D3DLOCKED_RECT lr;
        if(FAILED(m_dev->StretchRect(target, NULL, m_rt8, NULL, D3DTEXF_NONE))
           || FAILED(m_dev->GetRenderTargetData(m_rt8, m_sys))
           || FAILED(m_sys->LockRect(&lr, NULL, 0)))
            return CALLBACK_INFO_DISPLAY;
        BYTE* bits = (BYTE*)lr.pBits;

        // The script is drawn on the film's rectangle alone, as the filter in the video chain draws on the film itself:
        // a window of another shape, with black bars beside the film, changes nothing of where its lines stand. Where
        // the film is larger than the window (zoomed, up to twice the window's area), it is drawn on a picture of the
        // film's size, of which the window shows a part; larger still, on the part that shows.
        const CRect win(0, 0, w, h);
        CRect film(*activeVideoRect);
        const CRect seen = film & win;
        if(seen.IsRectEmpty())
        {
            m_sys->UnlockRect();
            return CALLBACK_INFO_DISPLAY;
        }
        if(film != seen && (__int64)film.Width() * film.Height() > 2 * (__int64)w * h) film = seen;
        const bool whole = film == seen;
        const int fw = film.Width(), fh = film.Height();
        const CRect part = seen - film.TopLeft(); // what the window shows, within the film
        BYTE* fbits;
        int fpitch;
        if(whole)
        {
            fbits = bits + (size_t)film.top * lr.Pitch + (size_t)film.left * 4;
            fpitch = lr.Pitch;
            if(m_film.capacity()) std::vector<DWORD>().swap(m_film);
        }
        else
        {
            m_film.assign((size_t)fw * fh, 0);
            for(int y = part.top; y < part.bottom; y++)
                memcpy(&m_film[(size_t)y * fw + part.left], bits + (size_t)(y + film.top) * lr.Pitch + (size_t)seen.left * 4,
                       (size_t)part.Width() * 4);
            fbits = (BYTE*)m_film.data();
            fpitch = fw * 4;
        }

        CRect box(fw, fh, 0, 0);
        int changed = 0;
        if(hdr)
            changed = DrawHdr(p, gen, rt, fps, fw, fh, fbits, fpitch, box);
        else
            changed = DrawSdr(p, rt, fps, fw, fh, fbits, fpitch, box);
        if(changed)
        {
            box &= part;
            if(box.IsRectEmpty())
                changed = 0;
            else if(!whole)
                for(int y = box.top; y < box.bottom; y++)
                    memcpy(bits + (size_t)(y + film.top) * lr.Pitch + (size_t)(box.left + film.left) * 4,
                           &m_film[(size_t)y * fw + box.left], (size_t)box.Width() * 4);
            box.OffsetRect(film.TopLeft());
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
    , m_segPin(NULL)
    , m_segKnown(false)
    , m_segStart(0)
    , m_segTold(0)
    , m_segRate(1)
    , m_segGuess(false)
    , m_segLast(0)
    , m_segSeenN(0)
    , m_segSeenAt(0)
    , m_segWasPaused(false)
    , m_segPaused(0)
    , m_segOld(false)
    , m_segIn(0)
    , m_segOut(0)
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

    CMadVROsd* osd = new CMadVROsd(this, mvr);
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
    const REFERENCE_TIME film = FilmTime(frameStart);
    m_tPrev = m_fEmbeddedSub ? frameStart : film;
    rt = CalcCurrentTime();
    fps = m_fps;
    gen = m_subGen;
    return true;
}

// madVR gives a frame the time its sample came with, counted from where the playing segment began. The splitter has
// divided that time by the play rate, as it has the times of the lines inside the file, which so need no more. A script
// beside the film has the film's own times: for it a frame's time is made the film's own again,
//     where the segment began + (madVR's time - where the segment began) * play rate,
// as the filter in the video chain does, and as MPC-HC does for its own subtitles beside madVR.
//
// This filter has no video pin to be told of a segment. A stream of the file that comes in by a pin is told by the
// splitter, and that is taken where there is one. Else the graph is asked, on its own thread, when it tells this filter
// to pause or to run: madVR's drawing thread asks nobody, since a call from it into the graph can wait on a thread that
// waits for the drawing thread. A seek while the film stands tells this filter nothing until the film runs again: see
// below.
REFERENCE_TIME CMadVRSubFilter::FilmTime(REFERENCE_TIME t)
{
    // The frame that stood when another segment was told is drawn again before the first of that segment comes: it is
    // the frame it was.
    if(m_segOld && t == m_segIn) return m_segOut;
    m_segOld = false;
    m_segIn = t;
    return m_segOut = SegmentTime(t);
}

REFERENCE_TIME CMadVRSubFilter::SegmentTime(REFERENCE_TIME t)
{
    if(m_segPin)
    {
        REFERENCE_TIME start;
        double rate;
        do // the splitter's thread writes them
        {
            start = m_segPin->CurrentStartTime();
            rate = m_segPin->CurrentRate();
        }
        while(start != m_segPin->CurrentStartTime());
        return rate > 0 && rate != 1 ? start + FilmTimeSince(t - start, rate) : t;
    }
    if(!m_segKnown || m_segRate == 1) return t;

    // A frame drawn while the film stands, which neither was drawn before nor follows the last one: the film was sought,
    // and another segment began at a place nobody tells before the film runs again. Its first frame lies less than a
    // frame behind that place, so the place is taken at the frame, or a frame before it where that keeps the time made
    // of it within the frame: the script is drawn for the right frame, and to the moment once the film runs.
    const REFERENCE_TIME step = (REFERENCE_TIME)(10000000 / (m_fps > 0 ? m_fps : 25) / m_segRate);
    bool seen = !m_segSeenN;
    for(int i = 0; i < m_segSeenN && !seen; i++)
        seen = m_segSeen[i] == t;
    const bool follows = t > m_segLast && t <= m_segLast + 4 * step;
    if(!seen && !follows && m_State != State_Running)
    {
        m_segGuess = true;
        m_segStart = m_segRate > 1 ? t - step : t;
        m_segSeenN = m_segSeenAt = 0;
    }
    if(!seen || !m_segSeenN)
    {
        m_segSeen[m_segSeenAt++ % _countof(m_segSeen)] = t;
        if(m_segSeenN < _countof(m_segSeen)) m_segSeenN++;
    }
    if(t > m_segLast || m_segSeenN == 1) m_segLast = t;
    return m_segStart + FilmTimeSince(t - m_segStart, m_segRate);
}

// While the film does not run, the graph's place is where it will go on from: after a stop or a seek that is where the
// segment begins. On the graph's thread.
void CMadVRSubFilter::TakeSegment()
{
    LONGLONG start = 0;
    double rate = 1;
    CComQIPtr<IMediaSeeking> graph = m_pGraph;
    const bool known = graph && graph->IsUsingTimeFormat(&TIME_FORMAT_MEDIA_TIME) == S_OK
                       && SUCCEEDED(graph->GetCurrentPosition(&start)) && SUCCEEDED(graph->GetRate(&rate)) && rate > 0;
    CBasePin* pin = NULL;
    for(size_t i = 0; i < m_pTextInput.GetCount() && !pin; i++)
        if(m_pTextInput[i]->IsConnected()) pin = m_pTextInput[i];

    CAutoLock cAutoLock(&m_csQueueLock);
    m_segPin = pin;
    m_segKnown = known;
    m_segStart = m_segTold = start;
    m_segRate = rate;
    m_segGuess = false;
    m_segSeenN = m_segSeenAt = 0;
    m_segWasPaused = false;
    m_segOld = true;
}

STDMETHODIMP CMadVRSubFilter::Run(REFERENCE_TIME tStart)
{
    if(m_State == State_Paused)
    {
        // A run after a seek or a stop begins another segment; a run after a pause goes on with the one there was, and
        // the graph's place is then not where it began. The two are told apart by stream time, which the graph begins
        // 10 ms before nothing for a new segment and lets go on from where it was for a pause. Paused within 20 ms of a
        // segment's beginning they look alike: there, and where a frame drawn since says so, a seek shows by that frame.
        bool guess;
        {
            CAutoLock cAutoLock(&m_csQueueLock);
            guess = m_segGuess;
        }
        bool sought = !m_segWasPaused;
        if(!sought)
        {
            REFERENCE_TIME now = 0;
            const bool timed = m_segPaused > 200000 && m_pClock && SUCCEEDED(m_pClock->GetTime(&now));
            const REFERENCE_TIME since = now - tStart + 100000;
            sought = guess ? !timed || since < m_segPaused - 50000 : timed && since < m_segPaused / 2;
        }
        if(sought)
            TakeSegment();
        else if(guess)
        {
            CAutoLock cAutoLock(&m_csQueueLock);
            m_segStart = m_segTold;
            m_segGuess = false;
            m_segSeenN = m_segSeenAt = 0;
        }
    }
    return CBaseFilter::Run(tStart);
}

STDMETHODIMP CMadVRSubFilter::Pause()
{
    if(m_State == State_Stopped)
        TakeSegment();
    else if(m_State == State_Running)
    {
        REFERENCE_TIME now = 0;
        m_segPaused = m_pClock && SUCCEEDED(m_pClock->GetTime(&now)) ? now - m_tStart : 0;
        m_segWasPaused = true;
    }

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
