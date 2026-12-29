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
#include <process.h>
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
// The script is drawn on an empty picture, which says for each pixel how much of the film still shows, and that is laid
// over the frame on the graphics card: the frame stays as madVR made it (10 bits, dithered) as far as it shows. What
// goes by the film's own colours (blend modes, glass, glows, rays, tags that read the video) cannot be drawn so, nor
// what is drawn on PQ. For these the frame is copied to 8 bits on the GPU and read back, for which the card has to stop
// until it is done with all it was asked for; the script is drawn onto that copy as onto any RGB32 picture, the pixels
// it changed are marked in alpha, and only they go back, through an alpha test. The renderer says which of the two a
// drawing is, and the next one is made the same way.
//
// madVR calls from its own drawing thread and draws nothing more until it is answered. So the script is drawn on a
// thread of the filter's, and the callback waits for it only while the frames madVR has ready ahead of the display
// last: down to half of the time they make, and a quarter of a frame's time in any case. A drawing that takes longer
// goes on by itself. Until it is done, a frame gets the last drawing there is, laid over it by how much of the film each
// pixel of the drawing lets through. As long as the script is slower than the film, each drawing is made for the frame
// at which it will be ready: the subtitles then change in fewer steps, each at its right time, and the film runs on.
// The film at hand is then not that of the frame the drawing is for. A tag that reads the video is asked over black and
// over white in place of it, and what it lets through comes from the frame it is laid over (Scene::late).
// While the film stands, every frame waits for its own drawing.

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
    // the picture a drawing is laid over another frame with: its colour, and how much of the frame stays (alpha)
    CComPtr<IDirect3DTexture9> m_overTex;
    CComPtr<IDirect3DSurface9> m_overSurf, m_overSys;
    unsigned m_overId; // the drawing that is in it; 0: none

    CComPtr<IMadVRInfo> m_info;
    CComPtr<IMadVRSettings> m_settings;
    bool m_pq;          // madVR is set to send this display PQ, as asked at m_pqAsked
    DWORD m_pqAsked;
    std::vector<DWORD> m_white, m_drawn, m_over, m_overDrawn; // HDR: the picture up to white, as it is and as drawn on; the light beyond it
    struct { ISubPicProvider* provider; unsigned gen; bool has; } m_hdrTag; // whether the script has \hdr

    // One drawing of the script
    struct Drawing
    {
        unsigned id;                      // 0: there is none
        CComPtr<ISubPicProvider> provider;
        unsigned gen;
        REFERENCE_TIME rt;
        double fps;
        bool hdr;
        int ww, wh;                       // the window
        CRect film;                       // the film in it
        CSize video;                      // the size of the film itself, as it is stored; zeros: madVR did not say
        std::vector<DWORD> orig, pic;     // the film's picture, and that with the script on it: alpha set where that changed it
        std::vector<BYTE> left;           // how much of the film still shows in a pixel, 255: all of it; within `touched`
        CRect touched, box;               // where the script drew; where something changed
        int changed;
        std::vector<DWORD> over8;         // the texels of `touched` to lay it over another frame with (HDR: over16)
        std::vector<unsigned __int64> over16;
        bool made;                        // they are there
        bool apart;                       // made on an empty picture: `pic` holds, within `touched`, what to lay over any frame
        bool clean;                       // ... and outside of that it is still empty
        bool reads;                       // it goes by the film's own colours: made apart from the film it is of no use
        double ms;                        // how long it took
        int frames;                       // how many frames after the one it was asked at could have it first

        Drawing() : id(0), gen(0), rt(0), fps(25), hdr(false), ww(0), wh(0), film(0, 0, 0, 0), video(0, 0), touched(0, 0, 0, 0), box(0, 0, 0, 0), changed(0), made(false), apart(false), clean(false), reads(false), ms(0), frames(1) {}
        int w() const { return film.Width(); }
        int h() const { return film.Height(); }
        bool Fits(const Drawing& d) const
        {
            return id && provider == d.provider && gen == d.gen && hdr == d.hdr && ww == d.ww && wh == d.wh && film == d.film && video == d.video;
        }
        void Clear()
        {
            id = 0;
            provider = NULL;
        }
        void Swap(Drawing& d)
        {
            std::swap(id, d.id);
            std::swap(provider.p, d.provider.p);
            std::swap(gen, d.gen);
            std::swap(rt, d.rt);
            std::swap(fps, d.fps);
            std::swap(hdr, d.hdr);
            std::swap(ww, d.ww);
            std::swap(wh, d.wh);
            std::swap(film, d.film);
            std::swap(video, d.video);
            orig.swap(d.orig);
            pic.swap(d.pic);
            left.swap(d.left);
            std::swap(touched, d.touched);
            std::swap(box, d.box);
            std::swap(changed, d.changed);
            over8.swap(d.over8);
            over16.swap(d.over16);
            std::swap(made, d.made);
            std::swap(apart, d.apart);
            std::swap(clean, d.clean);
            std::swap(reads, d.reads);
            std::swap(ms, d.ms);
            std::swap(frames, d.frames);
        }
    };
    // m_work is the thread's while m_state is Asked; m_shown is what frames get now, m_next what they get from its time on
    Drawing m_work, m_shown, m_next;
    unsigned m_ids;
    enum { Idle, Asked, Done } m_state;
    bool m_workAhead; // it is for a frame to come
    bool m_stop;
    CRITICAL_SECTION m_workLock;
    CONDITION_VARIABLE m_workDone;
    HANDLE m_thread;

    bool m_behind;            // the script is slower than the film
    double m_leadMost;        // how far ahead of the display frames are asked for at most, ms
    double m_cost, m_easy;    // what a drawing took of late, ms; the share of a frame's time it may take to be waited for again
    double m_period;          // the time between frames, ms
    REFERENCE_TIME m_step, m_rt, m_start; // ... in the script's time; the last frame's time there, and madVR's of it
    volatile unsigned m_frames, m_askedAt; // frames so far, and when the thread was last asked
    int m_lag, m_lagBefore;   // how many frames a drawing took, the last and the one before
    bool m_needsFilm;         // the last drawing goes by the film's colours: the next is made on the film's picture at once
    volatile LONG m_late;     // a frame got a drawing not its own since the film last stood

    // the last frame drawn, which madVR may ask for again (it renders a frame more than once): m_tex holds what was
    // drawn on it
    struct Last
    {
        bool valid, changed, hdr;
        unsigned over;             // the drawing laid over it, which m_overTex holds instead; 0: none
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
        ReleaseOver();
        m_w = m_h = 0;
    }
    void ReleaseOver()
    {
        m_overTex = NULL;
        m_overSurf = NULL;
        m_overSys = NULL;
        m_overId = 0;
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

    bool AllocOver()
    {
        if(m_overTex) return true;
        const D3DFORMAT fmt = m_fmt == D3DFMT_A8R8G8B8 ? D3DFMT_A8R8G8B8 : D3DFMT_A16B16G16R16;
        if(FAILED(m_dev->CreateOffscreenPlainSurface(m_w, m_h, fmt, D3DPOOL_SYSTEMMEM, &m_overSys, NULL))
           || FAILED(m_dev->CreateTexture(m_w, m_h, 1, 0, fmt, D3DPOOL_DEFAULT, &m_overTex, NULL))
           || FAILED(m_overTex->GetSurfaceLevel(0, &m_overSurf)))
        {
            ReleaseOver();
            return false;
        }
        return true;
    }

    // our own renderer, where the provider is one
    static CRenderedTextSubtitle* Text(ISubPicProvider* p)
    {
        CComQIPtr<ISubStream> ss = p;
        CLSID clsid;
        if(ss && SUCCEEDED(ss->GetClassID(&clsid)) && clsid == __uuidof(CRenderedTextSubtitle))
            return static_cast<CRenderedTextSubtitle*>(static_cast<ISubStream*>(ss));
        return NULL;
    }

    // the script, locked and told to say in the alpha how much of the picture still shows, whether the picture is an
    // empty one, and whether the drawing is for another frame than the picture's; let go whatever happens
    struct Held
    {
        ISubPicProvider* p;
        CRenderedTextSubtitle* rts;
        Held(ISubPicProvider* provider, CSize video, bool late, bool blank = false) : p(provider), rts(Text(provider))
        {
            p->Lock();
            if(!rts) return;
            rts->SetVideoSize(video);
            rts->m_share = true;
            rts->m_late = late;
            rts->m_blank = blank;
        }
        ~Held() { End(); }
        void End()
        {
            if(!p) return;
            if(rts)
            {
                rts->m_share = false;
                rts->m_late = false;
                rts->m_blank = false;
                rts->m_hdrPass = 0;
            }
            p->Unlock();
            p = NULL;
        }
    };

    // The script onto the film's picture D.pic (A8R8G8B8): what it changed has alpha set after, clear elsewhere. Onto an
    // empty picture (D.apart): each pixel has its own colour, and in alpha how much of a picture under it still shows.
    void DrawSdr(Drawing& D, bool ahead)
    {
        ISubPicProvider* const p = D.provider;
        const int w = D.w(), h = D.h(), pitch = w * 4;
        BYTE* const bits = (BYTE*)D.pic.data();
        CRect box(w, h, 0, 0);
        int changed = 0;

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
        Held held(p, D.video, ahead, D.apart);
        // (what other providers draw is not known to be right on an empty picture)
        D.reads = !held.rts;
        if(!D.apart || held.rts) p->Render(spd, D.rt, D.fps, bbox);
        if(held.rts) D.reads = held.rts->m_read;
        held.End();

        // what it changed, within the box Render tells (and a pixel around it): alpha set there and clear elsewhere,
        // and the bounds of it
        CRect b(bbox);
        b.InflateRect(1, 1);
        b &= CRect(0, 0, w, h);
        if(D.apart)
        {
            D.touched = D.box = b;
            D.changed = !b.IsRectEmpty();
            return;
        }
        for(int y = b.top; y < b.bottom; y++)
        {
            DWORD* row = (DWORD*)(bits + (size_t)y * pitch);
            const DWORD* o = &D.orig[(size_t)y * w];
            BYTE* left = &D.left[(size_t)y * w];
            int x0 = -1, x1 = -1;
            for(int x = b.left; x < b.right; x++)
            {
                left[x] = (BYTE)(row[x] >> 24);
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
        D.touched = b;
        D.box = box;
        D.changed = changed;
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

    // The script onto the film's PQ picture D.pic (A2R10G10B10): what it changed is written there with alpha set, clear
    // elsewhere.
    void DrawHdr(Drawing& D, bool ahead)
    {
        ISubPicProvider* const p = D.provider;
        const unsigned gen = D.gen;
        const REFERENCE_TIME rt = D.rt;
        const double fps = D.fps;
        const int w = D.w(), h = D.h(), pitch = w * 4;
        BYTE* const bits = (BYTE*)D.pic.data();
        const HdrTables& T = Hdr();
        const float top = (float)(kHdrTop - 1);
        m_white.resize((size_t)w * h);

        // the picture up to white, in the script's terms
        volatile LONG beyond = 0;
        vsfm::ParallelRows(h, w, [&](int y0, int y1)
        {
            bool any = false;
            for(int y = y0; y < y1; y++)
            {
                const DWORD* s = (const DWORD*)(bits + (size_t)y * pitch);
                DWORD* d = &m_white[(size_t)y * w];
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
        m_drawn = m_white;

        SubPicDesc spd;
        spd.type = MSP_RGB32;
        spd.w = w;
        spd.h = h;
        spd.bpp = 32;
        spd.pitch = w * 4;
        spd.bits = m_drawn.data();
        spd.vidrect = CRect(0, 0, w, h);

        Held held(p, D.video, ahead);
        CRenderedTextSubtitle* const rts = held.rts;
        if(rts && (m_hdrTag.provider != p || m_hdrTag.gen != gen))
        {
            m_hdrTag.provider = p;
            m_hdrTag.gen = gen;
            m_hdrTag.has = false;
            for(size_t i = 0; i < rts->GetCount() && !m_hdrTag.has; i++)
                m_hdrTag.has = HasVmoeTag(rts->GetAt(i).str, vsfm::tags::Tag_hdr);
        }
        RECT bbox = {0, 0, 0, 0};
        p->Render(spd, rt, fps, bbox);
        if(rts) rts->m_share = false; // the first drawing says it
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
        held.End();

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
                    const DWORD o = m_white[at + x], c = m_drawn[at + x];
                    D.left[at + x] = (BYTE)(c >> 24);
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
        D.touched = b;
        D.box = all;
        D.changed = changed;
    }

    // What a drawing is laid over another frame with. A pixel of it is out = in * left + own: what it shows of the
    // film's picture `in` it was made on, and what is its own. Where it is darker than that share of the picture, the
    // share is taken smaller.
    static void MakeOver(Drawing& D)
    {
        const CRect b = D.touched;
        const int w = D.w(), n = b.Width();
        if(D.hdr) D.over16.resize((size_t)n * b.Height());
        else D.over8.resize((size_t)n * b.Height());
        vsfm::ParallelRows(b.Height(), n, [&](int y0, int y1)
        {
            for(int y = y0; y < y1; y++)
            {
                const size_t at = (size_t)(b.top + y) * w + b.left;
                const DWORD* in = &D.orig[at];
                const DWORD* out = &D.pic[at];
                const BYTE* left = &D.left[at];
                const int bits = D.hdr ? 10 : 8, most = D.hdr ? 1023 : 255;
                DWORD last[3] = {0, 0, 0};
                unsigned __int64 made = 0;
                bool any = false;
                for(int x = 0; x < n; x++)
                {
                    if(!any || in[x] != last[0] || out[x] != last[1] || left[x] != last[2])
                    {
                        last[0] = in[x];
                        last[1] = out[x];
                        last[2] = left[x];
                        any = true;
                        float share = left[x] / 255.0f;
                        int i[3], o[3];
                        for(int k = 0; k < 3; k++)
                        {
                            i[k] = (in[x] >> (bits * k)) & most;
                            o[k] = (out[x] >> (bits * k)) & most;
                            if(i[k] * share > o[k]) share = (float)o[k] / i[k];
                        }
                        // the channels stand blue, green, red from the lowest bits up, but in 16 bits red, green, blue
                        if(D.hdr)
                        {
                            const int a = (int)(share * 65535);
                            made = (unsigned __int64)a << 48;
                            for(int k = 0; k < 3; k++)
                                made |= (unsigned __int64)((o[k] - i[k] * (a / 65535.0f)) * (65535.0f / 1023) + 0.5f) << (32 - 16 * k);
                        }
                        else
                        {
                            const int a = (int)(share * 255 + 0.001f);
                            made = (unsigned)a << 24;
                            for(int k = 0; k < 3; k++) made |= (unsigned)(o[k] - i[k] * (a / 255.0f) + 0.5f) << (8 * k);
                        }
                    }
                    if(D.hdr) D.over16[(size_t)y * n + x] = made;
                    else D.over8[(size_t)y * n + x] = (DWORD)made;
                }
            }
        }, 16);
        D.made = true;
    }

    static double Now()
    {
        LARGE_INTEGER t, f;
        QueryPerformanceCounter(&t);
        QueryPerformanceFrequency(&f);
        return t.QuadPart * 1000.0 / f.QuadPart;
    }

    static unsigned __stdcall ThreadProc(void* p)
    {
        AFX_MANAGE_STATE(AfxGetStaticModuleState());
        ((CMadVROsd*)p)->Work();
        return 0;
    }

    void Work()
    {
        EnterCriticalSection(&m_workLock);
        for(;;)
        {
            while(m_state != Asked && !m_stop) SleepConditionVariableCS(&m_workDone, &m_workLock, INFINITE);
            if(m_stop) break;
            const bool ahead = m_workAhead;
            LeaveCriticalSection(&m_workLock);
            const double t0 = Now();
            Drawing& D = m_work;
            D.made = false;
            D.reads = false;
            D.clean = false;
            D.changed = 0;
            D.touched.SetRectEmpty();
            try
            {
                if(!D.apart) D.left.resize(D.pic.size());
                if(D.hdr) DrawHdr(D, ahead);
                else DrawSdr(D, ahead);
                if(ahead && !D.apart) MakeOver(D);
                D.clean = D.apart;
            }
            catch(...) // no memory: nothing is drawn
            {
                D.made = false;
                D.changed = 0;
                D.touched.SetRectEmpty();
            }
            D.ms = Now() - t0;
            D.frames = std::max<int>(1, std::min<int>(30, (int)(m_frames - m_askedAt) + 1));
            EnterCriticalSection(&m_workLock);
            m_state = Done;
            WakeAllConditionVariable(&m_workDone);
        }
        LeaveCriticalSection(&m_workLock);
    }

    // waits until the thread is done with what it was asked for; false: it is not within ms (below 0: however long)
    bool Await(double ms)
    {
        const double until = Now() + ms;
        EnterCriticalSection(&m_workLock);
        while(m_state == Asked)
        {
            const double rest = ms < 0 ? 0 : until - Now();
            if(ms >= 0 && rest <= 0) break;
            SleepConditionVariableCS(&m_workDone, &m_workLock, ms < 0 ? INFINITE : (DWORD)ceil(rest));
        }
        const bool done = m_state != Asked;
        LeaveCriticalSection(&m_workLock);
        return done;
    }

    // m_work, filled in, is the thread's
    bool Ask(bool ahead)
    {
        if(!m_thread) m_thread = (HANDLE)_beginthreadex(NULL, 0, ThreadProc, this, 0, NULL);
        if(!m_thread) return false;
        // what the film waits for is as urgent as the film; what it does not wait for gives way to it
        SetThreadPriority(m_thread, ahead ? THREAD_PRIORITY_BELOW_NORMAL : GetThreadPriority(GetCurrentThread()));
        EnterCriticalSection(&m_workLock);
        m_workAhead = ahead;
        m_askedAt = m_frames;
        m_state = Asked;
        WakeAllConditionVariable(&m_workDone);
        LeaveCriticalSection(&m_workLock);
        return true;
    }

    // Takes up what the thread has done, and the next drawing once its time has come: rt is the frame's. True: the
    // thread is free to be asked.
    bool Collect(REFERENCE_TIME rt)
    {
        if(!Await(0)) return false;
        for(;;)
        {
            if(m_next.id && m_next.rt <= rt + m_step / 2)
            {
                m_shown.Swap(m_next);
                m_next.Clear();
            }
            if(m_state != Done) return true;
            m_needsFilm = m_work.reads;
            if(m_work.apart && m_work.reads)
            {
                m_state = Idle; // to be made again, on the film's picture
                return true;
            }
            if(m_workAhead)
            {
                if(m_next.id) return false; // its place is taken until the next one's time
                m_next.Swap(m_work);
                m_lagBefore = m_lag;
                m_lag = m_next.frames;
            }
            else m_shown.Swap(m_work);
            m_cost = m_cost > 0 ? m_cost * 0.7 + (m_workAhead ? m_next : m_shown).ms * 0.3 : (m_workAhead ? m_next : m_shown).ms;
            m_state = Idle;
        }
    }

    // m_work begun as a drawing for a frame like `at`
    void Begin(const Drawing& at)
    {
        Drawing& D = m_work;
        D.id = ++m_ids ? m_ids : ++m_ids;
        D.provider = at.provider;
        D.gen = at.gen;
        D.fps = at.fps;
        D.hdr = at.hdr;
        D.ww = at.ww;
        D.wh = at.wh;
        D.film = at.film;
        D.video = at.video;
    }

    // The picture for m_work to be drawn on. The film's has to be fetched from the graphics card, which stops until all
    // it has been asked for is done, so that is left to the drawings that go by its colours (and to PQ, where a pixel
    // half covered is no sum of the two codes): the others are made on an empty one and laid over the frame.
    bool Prepare(IDirect3DSurface9* target, const Drawing& at)
    {
        try { return at.hdr || m_needsFilm ? ReadBack(target, at) : Blank(at); }
        catch(...) { return false; } // no memory
    }

    bool Blank(const Drawing& at)
    {
        Drawing& D = m_work;
        const int w = at.w(), h = at.h();
        const bool kept = D.apart && D.clean && D.w() == w && D.h() == h && D.pic.size() == (size_t)w * h;
        const CRect was = kept ? D.touched : CRect(0, 0, w, h);
        D.clean = false;
        Begin(at);
        D.apart = true;
        D.pic.resize((size_t)w * h);
        vsfm::ParallelRows(was.Height(), was.Width(), [&](int y0, int y1)
        {
            for(int y = was.top + y0; y < was.top + y1; y++)
            {
                DWORD* const d = &D.pic[(size_t)y * w];
                std::fill(d + was.left, d + was.right, 0xFF000000);
            }
        }, 32);
        return true;
    }

    // the picture in m_work's rectangle of the window, as madVR has it now, into m_work.orig and m_work.pic
    bool ReadBack(IDirect3DSurface9* target, const Drawing& at)
    {
        const CRect seen = at.film & CRect(0, 0, at.ww, at.wh);
        const int w = at.w(), h = at.h();
        const DWORD opaque = at.hdr ? 0 : 0xFF000000; // from which Render counts down how much of it still shows
        Drawing& D = m_work;
        D.apart = false;
        std::vector<DWORD>* const to[2] = { &D.orig, &D.pic };
        for(int k = 0; k < 2; k++)
            if(seen == at.film) to[k]->resize((size_t)w * h);
            else to[k]->assign((size_t)w * h, opaque); // what the window does not show of it is black
        D3DLOCKED_RECT lr;
        if(FAILED(m_dev->StretchRect(target, NULL, m_rt8, NULL, D3DTEXF_NONE))
           || FAILED(m_dev->GetRenderTargetData(m_rt8, m_sys))
           || FAILED(m_sys->LockRect(&lr, NULL, D3DLOCK_READONLY)))
            return false;
        Begin(at);
        vsfm::ParallelRows(seen.Height(), seen.Width(), [&](int y0, int y1)
        {
            for(int y = seen.top + y0; y < seen.top + y1; y++)
            {
                const DWORD* s = (const DWORD*)((const BYTE*)lr.pBits + (size_t)y * lr.Pitch) + seen.left;
                const size_t at0 = (size_t)(y - at.film.top) * w + (seen.left - at.film.left);
                DWORD* const o = &D.orig[at0];
                DWORD* const d = &D.pic[at0];
                for(int x = 0, n = seen.Width(); x < n; x++) o[x] = d[x] = s[x] | opaque;
            }
        }, 32);
        m_sys->UnlockRect();
        return true;
    }

    // a drawing made on this very frame: the pixels it changed take the place of the frame's
    bool PutExact(IDirect3DSurface9* target, const D3DSURFACE_DESC& d, const Drawing& D, CRect& box)
    {
        box = CRect(D.box.TopLeft() + D.film.TopLeft(), D.box.Size()) & CRect(0, 0, D.ww, D.wh);
        if(!D.changed || box.IsRectEmpty()) return false;
        D3DLOCKED_RECT lr;
        if(FAILED(m_sys->LockRect(&lr, &box, 0))) return false;
        for(int y = 0; y < box.Height(); y++)
            memcpy((BYTE*)lr.pBits + (size_t)y * lr.Pitch,
                   &D.pic[(size_t)(box.top + y - D.film.top) * D.w() + (box.left - D.film.left)], (size_t)box.Width() * 4);
        m_sys->UnlockRect();
        POINT pt = {box.left, box.top};
        if(FAILED(m_dev->UpdateSurface(m_sys, &box, m_texSurf, &pt))) return false;
        DrawBack(target, d, m_tex, box, false);
        return true;
    }

    // a drawing made on another frame, or apart from any
    bool PutOver(IDirect3DSurface9* target, const D3DSURFACE_DESC& d, Drawing& D, CRect& box)
    {
        box = CRect(D.touched.TopLeft() + D.film.TopLeft(), D.touched.Size()) & CRect(0, 0, D.ww, D.wh);
        if(D.touched.IsRectEmpty() || box.IsRectEmpty() || !AllocOver()) return false;
        if(!D.made && !D.apart) MakeOver(D);
        if(m_overId != D.id)
        {
            m_overId = 0;
            D3DLOCKED_RECT lr;
            if(FAILED(m_overSys->LockRect(&lr, &box, 0))) return false;
            // the texels: those of `touched` in a row, or in the picture of an apart one
            const CRect in = D.apart ? CRect(0, 0, D.w(), D.h()) : D.touched;
            const size_t n = in.Width(), x0 = box.left - D.film.left - in.left;
            for(int y = 0; y < box.Height(); y++)
            {
                const size_t at = (size_t)(box.top + y - D.film.top - in.top) * n + x0;
                BYTE* const to = (BYTE*)lr.pBits + (size_t)y * lr.Pitch;
                if(D.hdr) memcpy(to, &D.over16[at], (size_t)box.Width() * 8);
                else memcpy(to, D.apart ? &D.pic[at] : &D.over8[at], (size_t)box.Width() * 4);
            }
            m_overSys->UnlockRect();
            POINT pt = {box.left, box.top};
            if(FAILED(m_dev->UpdateSurface(m_overSys, &box, m_overSurf, &pt))) return false;
            m_overId = D.id;
        }
        DrawBack(target, d, m_overTex, box, true);
        return true;
    }

    // `box` of a texture of the window's size onto the same place in rt: only the texels whose alpha is set, or (over)
    // each added to as much of the picture as its alpha says; madVR's state is put back after
    HRESULT DrawBack(IDirect3DSurface9* rt, const D3DSURFACE_DESC& d, IDirect3DTexture9* tex, const RECT& box, bool over)
    {
        CComPtr<IDirect3DStateBlock9> sb;
        HRESULT hr = m_dev->CreateStateBlock(D3DSBT_ALL, &sb);
        if(FAILED(hr)) return hr;
        m_dev->SetRenderTarget(0, rt);
        m_dev->SetVertexShader(NULL);
        m_dev->SetPixelShader(NULL);
        m_dev->SetFVF(D3DFVF_XYZRHW | D3DFVF_TEX1);
        m_dev->SetTexture(0, tex);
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
        m_dev->SetRenderState(D3DRS_ALPHABLENDENABLE, over);
        m_dev->SetRenderState(D3DRS_SEPARATEALPHABLENDENABLE, FALSE);
        m_dev->SetRenderState(D3DRS_BLENDOP, D3DBLENDOP_ADD);
        m_dev->SetRenderState(D3DRS_SRCBLEND, D3DBLEND_ONE);
        m_dev->SetRenderState(D3DRS_DESTBLEND, D3DBLEND_SRCALPHA);
        m_dev->SetRenderState(D3DRS_ALPHATESTENABLE, !over);
        m_dev->SetRenderState(D3DRS_ALPHAREF, 0x80);
        m_dev->SetRenderState(D3DRS_ALPHAFUNC, D3DCMP_GREATEREQUAL);
        m_dev->SetRenderState(D3DRS_ZENABLE, FALSE);
        m_dev->SetRenderState(D3DRS_STENCILENABLE, FALSE);
        m_dev->SetRenderState(D3DRS_FOGENABLE, FALSE);
        m_dev->SetRenderState(D3DRS_CULLMODE, D3DCULL_NONE);
        m_dev->SetRenderState(D3DRS_LIGHTING, FALSE);
        m_dev->SetRenderState(D3DRS_SCISSORTESTENABLE, FALSE);
        m_dev->SetRenderState(D3DRS_CLIPPLANEENABLE, 0);
        m_dev->SetRenderState(D3DRS_COLORWRITEENABLE, over ? 0x7 : 0xF);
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
        : m_ref(1), m_filter(filter), m_w(0), m_h(0), m_fmt(D3DFMT_UNKNOWN), m_overId(0), m_pq(false), m_pqAsked(0)
        , m_ids(0), m_state(Idle), m_workAhead(false), m_stop(false), m_thread(NULL), m_behind(false), m_leadMost(0)
        , m_cost(0), m_easy(0.75), m_period(40), m_step(400000), m_rt(0), m_start(0), m_frames(0), m_askedAt(0)
        , m_lag(1), m_lagBefore(1), m_needsFilm(false), m_late(0)
    {
        InitializeCriticalSection(&m_workLock);
        InitializeConditionVariable(&m_workDone);
        m_last.valid = false;
        m_hdrTag.provider = NULL;
        m_hdrTag.gen = 0;
        m_hdrTag.has = false;
        mvr->QueryInterface(__uuidof(IMadVRInfo), (void**)&m_info);
        mvr->QueryInterface(__uuidof(IMadVRSettings), (void**)&m_settings);
    }

    ~CMadVROsd()
    {
        EndThread();
        DeleteCriticalSection(&m_workLock);
    }

    void EndThread()
    {
        if(!m_thread) return;
        EnterCriticalSection(&m_workLock);
        m_stop = true;
        WakeAllConditionVariable(&m_workDone);
        LeaveCriticalSection(&m_workLock);
        WaitForSingleObject(m_thread, INFINITE);
        CloseHandle(m_thread);
        m_thread = NULL;
    }

    // whether a frame since the last call got a drawing not its own
    bool TakeLate() { return InterlockedExchange(&m_late, 0) != 0; }

    void Detach()
    {
        CAutoLock cAutoLock(&m_cs);
        EndThread();
        m_work = Drawing();
        m_shown = Drawing();
        m_next = Drawing();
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


        Drawing at; // what a drawing for this frame is made for
        REFERENCE_TIME rt = 0;
        if(!m_filter->FrameSubs(frameStart, at.provider, rt, at.fps, at.gen))
            return CALLBACK_INFO_DISPLAY;
        ISubPicProvider* const p = at.provider;
        const double fps = at.fps;

        // the time between frames, the film's and the script's; madVR asks for some frames more than once
        if(rt != m_rt)
        {
            const REFERENCE_TIME step = rt - m_rt, real = frameStart - m_start;
            if(step > 0 && step < 2000000 && real > 0 && real < 2000000)
            {
                m_step = step;
                m_period = real / 10000.0;
            }
            m_rt = rt;
            m_start = frameStart;
            m_frames++;
        }

        // how long the film can wait, ms; below 0: as long as it takes, while it stands
        double wait = -1, lead = 0;
        if(m_filter->Lead(frameStart, lead))
        {
            if(_isnan(lead)) lead = m_leadMost = m_period; // half a frame's time, then
            m_leadMost = lead > m_leadMost ? lead : m_leadMost - (m_leadMost - lead) * 0.01;
            wait = std::max<double>(m_period * 0.25, lead - m_leadMost / 2);
            // the script has caught up: its drawings are quick again, and madVR has its frames ready or need not wait
            if(m_behind && (m_cost < 0.2 * m_period || (m_cost < m_easy * m_period && lead > m_leadMost * 0.75))) m_behind = false;
        }
        else
        {
            m_leadMost = 0;
            m_behind = false;
        }
        const double until = Now() + wait;
        auto rest = [&] { return wait < 0 ? -1.0 : std::max<double>(0, until - Now()); };

        // what the thread is at is waited for now, though the film ran on without it before
        if(wait < 0 && m_thread) SetThreadPriority(m_thread, GetThreadPriority(GetCurrentThread()));

        // the script may be asked for something while the thread is not at it, which holds its lock
        if(!m_behind) m_next.Clear(); // each frame gets its own again
        bool free = Await(m_behind ? 0 : rest()) && Collect(rt);
        bool shows = true;
        if(free)
        {
            shows = Showing(p, rt, fps);
            if(!shows && !m_behind)
            {
                m_shown.Clear();
                m_next.Clear();
                return CALLBACK_INFO_DISPLAY;
            }
        }

        CComPtr<IDirect3DSurface9> target;
        D3DSURFACE_DESC d;
        at.hdr = PictureInPQ();
        if(FAILED(m_dev->GetRenderTarget(0, &target)) || FAILED(target->GetDesc(&d)) || !Alloc(d.Width, d.Height, at.hdr))
            return CALLBACK_INFO_DISPLAY;
        const int w = at.ww = m_w, h = at.wh = m_h;

        // the same frame again: what was drawn on it last time
        if(m_last.valid && m_last.rt == rt && m_last.provider == p && m_last.gen == at.gen && m_last.w == w && m_last.h == h
           && m_last.hdr == at.hdr && EqualRect(&m_last.vid, activeVideoRect)
           && (!m_last.changed || !m_last.over || m_last.over == m_overId))
        {
            if(m_last.changed) DrawBack(target, d, m_last.over ? m_overTex : m_tex, m_last.box, m_last.over != 0);
            return CALLBACK_INFO_DISPLAY;
        }

        // The script is drawn on the film's rectangle alone, as the filter in the video chain draws on the film itself:
        // a window of another shape, with black bars beside the film, changes nothing of where its lines stand. Where
        // the film is larger than the window (zoomed, up to twice the window's area), it is drawn on a picture of the
        // film's size, of which the window shows a part; larger still, on the part that shows.
        at.film = CRect(*activeVideoRect);
        if(!m_info || FAILED(m_info->GetSize("originalVideoSize", &at.video)) || at.video.cx <= 0 || at.video.cy <= 0)
            at.video = CSize(0, 0);
        const CRect seen = at.film & CRect(0, 0, w, h);
        if(seen.IsRectEmpty()) return CALLBACK_INFO_DISPLAY;
        if(at.film != seen && (__int64)at.film.Width() * at.film.Height() > 2 * (__int64)w * h) at.film = seen;

        if(free && !m_behind)
        {
            m_last.valid = false;
            bool done = false;
            for(int k = 0; k < 2 && !done; k++)
            {
                m_work.rt = rt;
                if(!Prepare(target, at) || !Ask(false)) return CALLBACK_INFO_DISPLAY;
                if(!Await(rest())) break;
                done = !m_work.apart || !m_work.reads; // else once more, on the film's picture
                Collect(rt);
            }
            if(done)
            {
                m_next.Clear();
                CRect box(0, 0, 0, 0);
                m_last.over = m_shown.apart ? m_shown.id : 0;
                m_last.changed = m_shown.apart ? PutOver(target, d, m_shown, box) : PutExact(target, d, m_shown, box);
                m_last.valid = true;
                m_last.rt = rt;
                m_last.provider = p;
                m_last.gen = at.gen;
                m_last.hdr = at.hdr;
                m_last.w = w;
                m_last.h = h;
                m_last.vid = *activeVideoRect;
                m_last.box = box;
                return CALLBACK_INFO_DISPLAY;
            }
            // it goes on without the film
            SetThreadPriority(m_thread, THREAD_PRIORITY_BELOW_NORMAL);
            free = false;
        }
        if(!m_behind)
        {
            m_behind = true;
            m_easy = std::max<double>(0.3, m_easy * 0.85); // so that it is not tried again too soon
            m_lag = m_lagBefore = std::max<int>(1, std::min<int>(30, (int)ceil(m_cost / m_period)));
        }

        if(free)
        {
            // a drawing for the frame it will be ready at, and none for one that has its drawing
            REFERENCE_TIME then = rt + std::max<int>(m_lag, m_lagBefore) * m_step;
            const Drawing& last = m_next.id ? m_next : m_shown;
            if(last.Fits(at) && then <= last.rt && last.rt - then < 10000000) then = last.rt + m_step;
            if(Showing(p, then, fps))
            {
                m_work.rt = then;
                if(Prepare(target, at)) Ask(true);
            }
            else if(!shows)
            {
                m_behind = false; // nothing shows any more
                m_shown.Clear();
                m_next.Clear();
            }
            else if(!m_next.id)
            {
                // from then on there is nothing
                m_next.id = ++m_ids ? m_ids : ++m_ids;
                m_next.provider = at.provider;
                m_next.gen = at.gen;
                m_next.rt = then;
                m_next.hdr = at.hdr;
                m_next.ww = w;
                m_next.wh = h;
                m_next.film = at.film;
                m_next.video = at.video;
                m_next.touched.SetRectEmpty();
                m_next.changed = 0;
            }
        }

        // the drawing there is, unless it is from another place in the film
        if(m_shown.Fits(at) && m_shown.rt <= rt + m_step && rt - m_shown.rt < 20000000)
        {
            CRect box;
            PutOver(target, d, m_shown, box);
        }
        InterlockedExchange(&m_late, 1);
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
    , m_sleeps(false)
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
    , m_runs(false)
    , m_runStart(0)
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
    if(riid == __uuidof(IMadVRSubSleeper)) return GetInterface(static_cast<IMadVRSubSleeper*>(this), ppv);
    if(m_sleeps && riid != IID_IUnknown && riid != IID_IPersist && riid != IID_IMediaFilter && riid != IID_IBaseFilter)
    {
        CheckPointer(ppv, E_POINTER);
        *ppv = NULL;
        return E_NOINTERFACE;
    }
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
    return n >= 0 && n < GetPinCount() ? m_pTextInput[n] : NULL;
}

int CMadVRSubFilter::GetPinCount()
{
    return m_sleeps ? 0 : (int)m_pTextInput.GetCount();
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
    if(FAILED(hr) || m_sleeps) return hr;

    // DirectVobSub in the video chain would draw the same subtitles and turn the video into RGB32 before madVR (unless
    // it is the one adding this filter: it steps aside by itself)
    if(!s_quietJoin)
        GetRidOfVSFilter();
    TakeFile();
    return hr;
}

STDMETHODIMP CMadVRSubFilter::Wake(BOOL building)
{
    if(!m_sleeps || !m_pGraph) return S_FALSE;
    m_sleeps = false;
    IncrementPinVersion();
    if(building) GetRidOfVSFilter();
    TakeFile();
    return S_OK;
}

// the subtitles beside the video, found as DirectVobSub finds them
void CMadVRSubFilter::TakeFile()
{
    CStringW fn;
    BeginEnumFilters(m_pGraph, pEF, pBF)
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

// How long it is until the display is to show the frame, ms (NaN: not known); false: the film stands.
bool CMadVRSubFilter::Lead(REFERENCE_TIME frameStart, double& ms)
{
    CComPtr<IReferenceClock> clock;
    REFERENCE_TIME began, now;
    {
        CAutoLock cAutoLock(&m_csQueueLock);
        if(!m_runs) return false;
        clock = m_runClock;
        began = m_runStart - m_segStart; // madVR's times count on from where the segment began
    }
    ms = clock && SUCCEEDED(clock->GetTime(&now)) ? (frameStart - (now - began)) / 10000.0 : NAN;
    if(!(ms > -5000 && ms < 5000)) ms = NAN; // the segment is not known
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
    if(m_sleeps) return CBaseFilter::Run(tStart);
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
    {
        CAutoLock cAutoLock(&m_csQueueLock);
        m_runs = true;
        m_runStart = tStart;
        m_runClock = m_pClock;
    }
    return CBaseFilter::Run(tStart);
}

STDMETHODIMP CMadVRSubFilter::Pause()
{
    if(m_sleeps)
    {
        // The graph is built. A DirectVobSub that is still in the video draws the subtitles there: it cannot be taken out
        // any more.
        CComPtr<IMadVROsdServices> mvr;
        mvr.Attach(FindMadVR(m_pGraph));
        if(!mvr || FindFilter(__uuidof(CDirectVobSubFilter2), m_pGraph) || FindFilter(__uuidof(CDirectVobSubFilter), m_pGraph))
            return CBaseFilter::Pause();
        Wake(FALSE);
    }

    const bool ran = m_State == State_Running;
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
    Stands();
    const HRESULT hr = CBaseFilter::Pause();
    if(ran)
    {
        // the frame that stands may have got another frame's drawing: now there is time for its own
        CComPtr<IMadVROsdServices> mvr;
        {
            CAutoLock cAutoLock2(&m_csOsd);
            if(m_osd && m_osd->TakeLate()) mvr = m_mvr;
        }
        if(mvr) mvr->OsdRedrawFrame();
    }
    return hr;
}

STDMETHODIMP CMadVRSubFilter::Stop()
{
    Stands();
    return CBaseFilter::Stop();
}

void CMadVRSubFilter::Stands()
{
    CAutoLock cAutoLock(&m_csQueueLock);
    m_runs = false;
    m_runClock = NULL;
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
    , m_looked(false)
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

        if(!CMadVRSubFilter::Enabled()) return E_FAIL;
        if(CComPtr<IBaseFilter> pBF = FindFilter(__uuidof(CMadVRSubFilter), pGraph))
        {
            CComQIPtr<IMadVRSubSleeper> sleeper = pBF;
            if(!sleeper || !sleeper->Sleeps()) return E_FAIL;
        }
        m_looked = false;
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

// whether a renderer has the video already
static bool VideoShown(IFilterGraph* pGraph)
{
    BeginEnumFilters(pGraph, pEF, pBF)
    {
        bool video = false, further = false;
        BeginEnumPins(pBF, pEP, pPin)
        {
            PIN_DIRECTION dir;
            CMediaType mt;
            if(FAILED(pPin->QueryDirection(&dir))) continue;
            if(dir == PINDIR_OUTPUT) further = true;
            else if(SUCCEEDED(pPin->ConnectionMediaType(&mt)) && mt.majortype == MEDIATYPE_Video) video = true;
        }
        EndEnumPins
        if(video && !further) return true;
    }
    EndEnumFilters
    return false;
}

// Never connects. Once madVR is in the graph (and no filter of ours yet), and there are subtitles, the filter is
// added; for a subtitle pin it also goes into the cache, so the pin being rendered finds it (as XySubFilter's
// loader does).
HRESULT CMadVRSubAutoLoader::Check(const CMediaType* pmt)
{
    if(!m_pGraph) return E_FAIL;
    CComPtr<IBaseFilter> pBF = FindFilter(__uuidof(CMadVRSubFilter), m_pGraph);
    CComQIPtr<IMadVRSubSleeper> sleeper = pBF;
    if(pBF && (!sleeper || !sleeper->Sleeps())) return E_FAIL;

    CComPtr<IMadVROsdServices> mvr;
    mvr.Attach(CMadVRSubFilter::FindMadVR(m_pGraph));
    const bool picture = pmt->majortype == MEDIATYPE_Video;
    if(!mvr)
    {
        // no renderer yet, or another one, beside which there is nothing to wait for
        if(pBF)
        {
            if(!picture && VideoShown(m_pGraph)) m_pGraph->RemoveFilter(pBF);
            return E_FAIL;
        }
        if(!picture || m_looked) return E_FAIL;
        m_looked = true; // (asked again for each format of the pin)
    }

    if(!pBF)
    {
        if(!HasSubtitles(m_pGraph)) return E_FAIL;
        HRESULT hr = S_OK;
        CMadVRSubFilter* const sub = new CMadVRSubFilter(NULL, &hr);
        pBF = sub;
        if(!mvr) sub->StartAsleep();
        if(FAILED(hr) || FAILED(m_pGraph->AddFilter(pBF, L"VSFilterMod (madVR)")) || !mvr)
            return E_FAIL;
    }
    else sleeper->Wake(TRUE);
    if(pmt->majortype == MEDIATYPE_Subtitle || pmt->majortype == MEDIATYPE_Text)
        if(CComQIPtr<IGraphConfig> pGC = m_pGraph)
            pGC->AddFilterToCache(pBF);
    return E_FAIL;
}
