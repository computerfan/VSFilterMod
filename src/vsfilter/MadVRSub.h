/*
 *  Subtitles drawn in madVR's render callback, over the picture it has finished.
 */

#pragma once

// Subtitles drawn by madVR's side: the filter stays out of the video chain (the decoder's pictures go to madVR as they
// are, 10-bit and HDR included) and draws in madVR's own render callback, over the picture madVR has finished, at the
// size it is shown. The picture is read back there, so tags that read the video (glass, the blend modes, ...) see it.
// The idea of a subtitle filter beside madVR, and of a loader that brings it into the graph, is XySubFilter's.

#include "DirectVobSubFilter.h"
#include <d3d9.h>

// madVR's interfaces for drawing over the picture it has rendered (as its developer headers, mvrInterfaces.h, give them:
// Copyright (C) 2011 - 2017 www.madshi.net, BSD license)
// what a render callback returns: nothing drawn, an info display, a user interface (madVR keeps latency low for it)
const static HRESULT CALLBACK_EMPTY = 4306;
const static HRESULT CALLBACK_INFO_DISPLAY = 0;
const static HRESULT CALLBACK_USER_INTERFACE = 77001;

struct __declspec(uuid("57FBF6DC-3E5F-4641-935A-CB62F00C9958")) __declspec(novtable) IOsdRenderCallback : public IUnknown
{
    STDMETHOD(SetDevice)(IDirect3DDevice9* dev) PURE;
    STDMETHOD(ClearBackground)(LPCSTR name, REFERENCE_TIME frameStart, RECT* fullOutputRect, RECT* activeVideoRect) PURE;
    STDMETHOD(RenderOsd)(LPCSTR name, REFERENCE_TIME frameStart, RECT* fullOutputRect, RECT* activeVideoRect) PURE;
};

struct __declspec(uuid("3AE03A88-F613-4BBA-AD3E-EE236976BF9A")) __declspec(novtable) IMadVROsdServices : public IUnknown
{
    STDMETHOD(OsdSetBitmap)(LPCSTR name, HBITMAP leftEye, HBITMAP rightEye, COLORREF colorKey, int posX, int posY,
                            bool posRelativeToVideoRect, int zOrder, DWORD duration, DWORD flags, void* callback,
                            LPVOID callbackContext, LPVOID reserved) PURE;
    STDMETHOD(OsdGetVideoRects)(RECT* fullOutputRect, RECT* activeVideoRect) PURE;
    STDMETHOD(OsdSetRenderCallback)(LPCSTR name, IOsdRenderCallback* callback, LPVOID reserved) PURE;
    STDMETHOD(OsdRedrawFrame)() PURE;
};

struct __declspec(uuid("8FAB7F31-06EF-444C-A798-10314E185532")) __declspec(novtable) IMadVRInfo : public IUnknown
{
    STDMETHOD(GetBool)(LPCSTR field, bool* value) PURE;
    STDMETHOD(GetInt)(LPCSTR field, int* value) PURE;
    STDMETHOD(GetSize)(LPCSTR field, SIZE* value) PURE;
    STDMETHOD(GetRect)(LPCSTR field, RECT* value) PURE;
    STDMETHOD(GetUlonglong)(LPCSTR field, ULONGLONG* value) PURE;
    STDMETHOD(GetDouble)(LPCSTR field, double* value) PURE;
    STDMETHOD(GetString)(LPCSTR field, LPWSTR* value, int* chars) PURE;
    STDMETHOD(GetBin)(LPCSTR field, LPVOID* value, int* size) PURE;
};

struct __declspec(uuid("6F8A566C-4E19-439E-8F07-20E46ED06DEE")) __declspec(novtable) IMadVRSettings : public IUnknown
{
    STDMETHOD_(BOOL, SettingsGetRevision)(LONGLONG* revision) PURE;
    STDMETHOD_(BOOL, SettingsExport)(LPVOID* buf, int* size) PURE;
    STDMETHOD_(BOOL, SettingsImport)(LPVOID buf, int size) PURE;
    STDMETHOD_(BOOL, SettingsSetString)(LPCWSTR path, LPCWSTR value) PURE;
    STDMETHOD_(BOOL, SettingsSetInteger)(LPCWSTR path, int value) PURE;
    STDMETHOD_(BOOL, SettingsSetBoolean)(LPCWSTR path, BOOL value) PURE;
    STDMETHOD_(BOOL, SettingsGetString)(LPCWSTR path, LPWSTR value, int* bufLenInChars) PURE;
    STDMETHOD_(BOOL, SettingsGetInteger)(LPCWSTR path, int* value) PURE;
    STDMETHOD_(BOOL, SettingsGetBoolean)(LPCWSTR path, BOOL* value) PURE;
    STDMETHOD_(BOOL, SettingsGetBinary)(LPCWSTR path, LPVOID* value, int* bufLenInBytes) PURE;
};

class CMadVROsd;

// A madVR filter that is in the graph before madVR is, asleep (CMadVRSubFilter::m_sleeps)
struct __declspec(uuid("BA6E5900-9062-44C3-8ECF-A54C23E0001E")) __declspec(novtable) IMadVRSubSleeper : public IUnknown
{
    STDMETHOD_(BOOL, Sleeps)() PURE;
    STDMETHOD(Wake)(BOOL building) PURE; // building: the graph is being built, and connections can be changed
};

// The filter: DirectVobSub without its video pins. Its text pins, scripts, settings and menus are DirectVobSub's.
[uuid("8FD9B1A4-921A-4376-A5A3-7864B39CDBE8")]
class CMadVRSubFilter : public CDirectVobSubFilter, public IAMFilterMiscFlags, public IMadVRSubSleeper
{
    friend class CMadVROsd;

    CCritSec m_csOsd; // over m_osd and m_mvr
    CMadVROsd* m_osd;
    CComPtr<IMadVROsdServices> m_mvr;

    // Put in the graph before there was a renderer, it sleeps: it has no pins and no script, lets the other filters be, and
    // is no DirectVobSub to anybody who asks (one that finds another in the graph stays out). It wakes once madVR is
    // there, and sleeps on beside any other renderer.
    bool m_sleeps;

    bool m_fStarted; // the first pause has taken up the streams, as DirectVobSub's StartStreaming does

    // Where the playing segment began and the play rate, which make a frame's time the film's own for a script beside
    // the film: see FilmTime. Under m_csQueueLock, but for the pause.
    CBasePin* m_segPin;         // a stream of the file that comes in by a pin: the splitter tells it the segment
    bool m_segKnown;            // the graph has told the segment
    REFERENCE_TIME m_segStart, m_segTold; // where it began; as the graph told it, where m_segStart is a guess
    double m_segRate;
    bool m_segGuess;            // m_segStart is guessed from a frame drawn after a seek while the film stood
    REFERENCE_TIME m_segSeen[256], m_segLast; // madVR's times of the last frames drawn of this segment, and the latest
    int m_segSeenN, m_segSeenAt;
    bool m_segWasPaused;        // the film was paused out of a run since the segment was told (graph's thread)
    REFERENCE_TIME m_segPaused; // stream time at that pause
    bool m_segOld;              // no frame of the segment just told has been drawn yet
    REFERENCE_TIME m_segIn, m_segOut; // the frame drawn last: madVR's time, and the film's made of it
    void TakeSegment();
    REFERENCE_TIME FilmTime(REFERENCE_TIME t);
    REFERENCE_TIME SegmentTime(REFERENCE_TIME t);

    // while the film runs: the clock and when stream time began by it. Under m_csQueueLock
    bool m_runs;
    REFERENCE_TIME m_runStart;
    CComPtr<IReferenceClock> m_runClock;
    bool Lead(REFERENCE_TIME frameStart, double& ms);
    void Stands();

    void Attach(); // finds madVR in the graph and gives it the callback
    void Detach();
    void GetRidOfVSFilter();
    void TakeFile(); // the script beside the film

    // what the callback draws for a frame of madVR's: the script, the time in it and the frame rate
    bool FrameSubs(REFERENCE_TIME frameStart, CComPtr<ISubPicProvider>& provider, REFERENCE_TIME& rt, double& fps,
                   unsigned& gen);

public:
    CMadVRSubFilter(LPUNKNOWN punk, HRESULT* phr, const GUID& clsid = __uuidof(CMadVRSubFilter));
    virtual ~CMadVRSubFilter();

    DECLARE_IUNKNOWN;
    STDMETHODIMP NonDelegatingQueryInterface(REFIID riid, void** ppv);

    // IAMFilterMiscFlags: with subtitles from a file none of its pins is connected, and MPC-BE takes such filters out of
    // the graph once a file is open, all but those that say they are sources (and XySubFilter, which it knows)
    STDMETHODIMP_(ULONG) GetMiscFlags() { return AM_FILTER_MISC_FLAGS_IS_SOURCE; }

    // IMadVRSubSleeper
    STDMETHODIMP_(BOOL) Sleeps() { return m_sleeps; }
    STDMETHODIMP Wake(BOOL building);
    void StartAsleep() { m_sleeps = true; } // before it joins a graph

    static bool Enabled(); // General\MadVR, 1 if not set
    static thread_local bool s_quietJoin; // set while DirectVobSub adds it as it steps aside: it is not taken out now
    static IMadVROsdServices* FindMadVR(IFilterGraph* pGraph); // AddRef'd

    CBasePin* GetPin(int n);
    int GetPinCount();
    STDMETHODIMP JoinFilterGraph(IFilterGraph* pGraph, LPCWSTR pName);
    STDMETHODIMP QueryFilterInfo(FILTER_INFO* pInfo);
    STDMETHODIMP Pause();
    STDMETHODIMP Run(REFERENCE_TIME tStart);
    STDMETHODIMP Stop();
    HRESULT CheckInputType(const CMediaType* mtIn);
};

// Offered every pin while a graph is built (it has the highest merit) and connects to none: once madVR is in the
// graph and there are subtitles to show, it adds CMadVRSubFilter. As XySubFilter's auto-loader does. The picture is
// offered before madVR is there, and in a film without sound no other pin follows: so the filter is added then already,
// asleep.
[uuid("9127D6CB-664B-4945-8B68-5D926A45E5D8")]
class CMadVRSubAutoLoader : public CBaseFilter
{
    class CPin : public CBaseInputPin
    {
        CMadVRSubAutoLoader* m_loader;
    public:
        CPin(CMadVRSubAutoLoader* pFilter, CCritSec* pLock, HRESULT* phr);
        HRESULT CheckMediaType(const CMediaType* pmt);
    };

    CCritSec m_lock;
    CPin* m_pin;
    bool m_looked; // for subtitles, when the picture was offered

    HRESULT Check(const CMediaType* pmt);
    bool HasSubtitles(IFilterGraph* pGraph);

public:
    CMadVRSubAutoLoader(LPUNKNOWN punk, HRESULT* phr);
    virtual ~CMadVRSubAutoLoader();

    CBasePin* GetPin(int n);
    int GetPinCount();
    STDMETHODIMP JoinFilterGraph(IFilterGraph* pGraph, LPCWSTR pName);
};
