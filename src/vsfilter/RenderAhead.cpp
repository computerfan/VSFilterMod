/*
 *  Subtitles drawn onto RGB32 video frames ahead of time, by several threads at once.
 */

#include "stdafx.h"
#include <process.h>
#include "RenderAhead.h"
#include "..\subtitles\RTS.h"
#include "..\SubPic\MemSubPic.h"

enum { F_FREE, F_FILLING, F_QUEUED, F_RENDERING, F_DONE, F_DELIVERING };

struct CRenderAhead::Worker
{
    CRenderAhead* owner;
    HANDLE thread;
    CCritSec lock;              // the copy's own (no other thread renders it)
    CRenderedTextSubtitle* rts; // its copy of the script
    unsigned scriptGen;         // the SetScript that copy is of
    bool ok;                    // it is there

    Worker() : owner(NULL), thread(NULL), rts(NULL), scriptGen(0), ok(false) {}
};

CRenderAhead::CRenderAhead(Sink* sink, int workers)
    : m_sink(sink), m_w(0), m_h(0), m_pitch(0), m_scriptGen(0), m_gen(0), m_nextSeq(0)
    , m_nextOut(0), m_flushing(false), m_stop(false), m_delivering(false), m_deliveringGen(0), m_deliverThread(NULL)
{
    InitializeCriticalSection(&m_cs);
    InitializeConditionVariable(&m_cv);
    // a frame for each worker, two waiting their turn to be delivered and one being filled
    m_frames.resize(workers + 3);
    for(size_t i = 0; i < m_frames.size(); i++)
    {
        memset(&m_frames[i], 0, sizeof(Frame));
        m_frames[i].state = F_FREE;
    }
    for(int i = 0; i < workers; i++)
    {
        Worker* w = new Worker();
        w->owner = this;
        m_workers.push_back(w);
        w->thread = (HANDLE)_beginthreadex(NULL, 0, WorkerProc, w, 0, NULL);
    }
    m_deliverThread = (HANDLE)_beginthreadex(NULL, 0, DeliverProc, this, 0, NULL);
}

CRenderAhead::~CRenderAhead()
{
    Stop();
    for(size_t i = 0; i < m_workers.size(); i++)
    {
        if(m_workers[i]->thread)
        {
            WaitForSingleObject(m_workers[i]->thread, INFINITE);
            CloseHandle(m_workers[i]->thread);
        }
        delete m_workers[i]->rts;
        delete m_workers[i];
    }
    if(m_deliverThread)
    {
        WaitForSingleObject(m_deliverThread, INFINITE);
        CloseHandle(m_deliverThread);
    }
    for(size_t i = 0; i < m_frames.size(); i++) _aligned_free(m_frames[i].bits);
    DeleteCriticalSection(&m_cs);
}

void CRenderAhead::SetScript(ISubStream* script)
{
    CComPtr<ISubStream> old = script;
    EnterCriticalSection(&m_cs);
    std::swap(m_script.p, old.p); // (the one before is let go outside of the lock)
    m_scriptGen++;
    WakeAllConditionVariable(&m_cv);
    LeaveCriticalSection(&m_cs);
}

bool CRenderAhead::Ready()
{
    EnterCriticalSection(&m_cs);
    // as soon as one copy of the script is there: the workers without one take no frames until they have it
    bool ready = false;
    for(size_t i = 0; i < m_workers.size() && !ready && m_script && !m_stop; i++)
        ready = m_workers[i]->scriptGen == m_scriptGen && m_workers[i]->ok;
    LeaveCriticalSection(&m_cs);
    return ready;
}

bool CRenderAhead::AllFree()
{
    for(size_t i = 0; i < m_frames.size(); i++)
        if(m_frames[i].state != F_FREE) return false;
    return true;
}

void CRenderAhead::SetFormat(int w, int h, int pitch, const CRect& vidrect)
{
    EnterCriticalSection(&m_cs);
    while(!AllFree() && !m_stop) SleepConditionVariableCS(&m_cv, &m_cs, INFINITE);
    if(w != m_w || h != m_h || pitch != m_pitch)
    {
        for(size_t i = 0; i < m_frames.size(); i++)
        {
            _aligned_free(m_frames[i].bits);
            m_frames[i].bits = w > 0 && h > 0 ? (BYTE*)_aligned_malloc((size_t)pitch * h, 16) : NULL;
        }
        m_w = w;
        m_h = h;
        m_pitch = pitch;
    }
    m_vidrect = vidrect;
    LeaveCriticalSection(&m_cs);
}

CRenderAhead::Frame* CRenderAhead::Acquire()
{
    EnterCriticalSection(&m_cs);
    Frame* f = NULL;
    while(!m_flushing && !m_stop && m_w > 0)
    {
        for(size_t i = 0; i < m_frames.size() && !f; i++)
            if(m_frames[i].state == F_FREE && m_frames[i].bits) f = &m_frames[i];
        if(f) break;
        SleepConditionVariableCS(&m_cv, &m_cs, INFINITE);
    }
    if(f)
    {
        f->state = F_FILLING;
        f->gen = m_gen; // a flush before it is queued drops it
    }
    LeaveCriticalSection(&m_cs);
    return f;
}

void CRenderAhead::Queue(Frame* f)
{
    EnterCriticalSection(&m_cs);
    if(m_flushing || m_stop || f->gen != m_gen)
    {
        f->state = F_FREE;
    }
    else
    {
        f->seq = m_nextSeq++;
        f->state = F_QUEUED;
    }
    WakeAllConditionVariable(&m_cv);
    LeaveCriticalSection(&m_cs);
}

void CRenderAhead::Drain()
{
    EnterCriticalSection(&m_cs);
    // what is queued is dropped by a flush, but a frame on its way out is waited for even then: whoever drains goes on
    // to hand frames on itself, or to change what the delivery reads
    while(!m_stop && (m_delivering || (!m_flushing && m_nextOut != m_nextSeq)))
        SleepConditionVariableCS(&m_cv, &m_cs, INFINITE);
    LeaveCriticalSection(&m_cs);
}

void CRenderAhead::BeginFlush()
{
    EnterCriticalSection(&m_cs);
    m_flushing = true;
    m_gen++;
    for(size_t i = 0; i < m_frames.size(); i++)
        if(m_frames[i].state == F_QUEUED || m_frames[i].state == F_DONE) m_frames[i].state = F_FREE;
    // a frame being rendered or delivered is let go when that is over
    m_nextOut = m_nextSeq;
    WakeAllConditionVariable(&m_cv);
    LeaveCriticalSection(&m_cs);
}

void CRenderAhead::EndFlush()
{
    EnterCriticalSection(&m_cs);
    while(m_delivering && m_deliveringGen != m_gen && !m_stop) SleepConditionVariableCS(&m_cv, &m_cs, INFINITE);
    m_flushing = false;
    WakeAllConditionVariable(&m_cv);
    LeaveCriticalSection(&m_cs);
}

void CRenderAhead::Stop()
{
    EnterCriticalSection(&m_cs);
    m_stop = true;
    m_gen++;
    for(size_t i = 0; i < m_frames.size(); i++)
        if(m_frames[i].state == F_QUEUED || m_frames[i].state == F_DONE) m_frames[i].state = F_FREE;
    m_nextOut = m_nextSeq;
    WakeAllConditionVariable(&m_cv);
    LeaveCriticalSection(&m_cs);
}

unsigned __stdcall CRenderAhead::WorkerProc(void* p)
{
    AFX_MANAGE_STATE(AfxGetStaticModuleState());
    Worker* w = (Worker*)p;
    w->owner->Work(w);
    return 0;
}

unsigned __stdcall CRenderAhead::DeliverProc(void* p)
{
    AFX_MANAGE_STATE(AfxGetStaticModuleState());
    HRESULT hr = CoInitializeEx(NULL, COINIT_MULTITHREADED);
    ((CRenderAhead*)p)->Deliver();
    if(SUCCEEDED(hr)) CoUninitialize();
    return 0;
}

void CRenderAhead::Work(Worker* w)
{
    EnterCriticalSection(&m_cs);
    for(;;)
    {
        Frame* f = NULL;
        while(!m_stop && w->scriptGen == m_scriptGen)
        {
            if(w->ok)
            {
                // the frame longest in line
                for(size_t i = 0; i < m_frames.size(); i++)
                    if(m_frames[i].state == F_QUEUED && (!f || (int)(m_frames[i].seq - f->seq) < 0)) f = &m_frames[i];
                if(f) break;
            }
            SleepConditionVariableCS(&m_cv, &m_cs, INFINITE);
        }
        if(m_stop) break;

        if(!f)
        {
            // a new script: this worker's copy of it
            const unsigned gen = m_scriptGen;
            CComPtr<ISubStream> script = m_script;
            LeaveCriticalSection(&m_cs);
            delete w->rts;
            w->rts = NULL;
            bool ok = false;
            CComQIPtr<ISubPicProvider> provider = script;
            if(provider)
            {
                CRenderedTextSubtitle* rts = NULL;
                try
                {
                    rts = new CRenderedTextSubtitle(&w->lock);
                    // it may be rendering, or be given lines, meanwhile
                    struct Locked
                    {
                        ISubPicProvider* p;
                        Locked(ISubPicProvider* provider) : p(provider) { p->Lock(); }
                        ~Locked() { p->Unlock(); }
                    } locked(provider);
                    rts->CopyOpened(*static_cast<CRenderedTextSubtitle*>(script.p));
                    ok = rts->GetStreamCount() > 0;
                }
                catch(...) {} // no memory: this worker takes no frames
                if(ok)
                {
                    m_sink->PrepareCopy(rts);
                    w->rts = rts;
                }
                else delete rts;
            }
            provider.Release();
            script.Release();
            EnterCriticalSection(&m_cs);
            w->ok = ok;
            w->scriptGen = gen;
            WakeAllConditionVariable(&m_cv);
            continue;
        }

        f->state = F_RENDERING;
        SubPicDesc spd;
        spd.type = MSP_RGB32;
        spd.w = m_w;
        spd.h = m_h;
        spd.bpp = 32;
        spd.pitch = m_pitch;
        spd.bits = f->bits;
        spd.vidrect = m_vidrect;
        if(f->subUp)
        {
            spd.bits = f->bits + (ptrdiff_t)(m_h - 1) * m_pitch;
            spd.pitch = -m_pitch;
        }
        LeaveCriticalSection(&m_cs);

        RECT bbox;
        w->rts->Render(spd, f->rtSub, f->fps, bbox);

        EnterCriticalSection(&m_cs);
        f->state = f->gen == m_gen ? F_DONE : F_FREE;
        WakeAllConditionVariable(&m_cv);
    }
    LeaveCriticalSection(&m_cs);
}

void CRenderAhead::Deliver()
{
    EnterCriticalSection(&m_cs);
    for(;;)
    {
        Frame* f = NULL;
        while(!m_stop)
        {
            for(size_t i = 0; i < m_frames.size() && !f; i++)
                if(m_frames[i].state == F_DONE && m_frames[i].gen == m_gen && m_frames[i].seq == m_nextOut) f = &m_frames[i];
            if(f) break;
            SleepConditionVariableCS(&m_cv, &m_cs, INFINITE);
        }
        if(m_stop) break;

        f->state = F_DELIVERING;
        m_delivering = true;
        m_deliveringGen = f->gen;
        LeaveCriticalSection(&m_cs);

        m_sink->DeliverAhead(*f);

        EnterCriticalSection(&m_cs);
        if(f->gen == m_gen) m_nextOut = f->seq + 1;
        f->state = F_FREE;
        m_delivering = false;
        WakeAllConditionVariable(&m_cv);
    }
    LeaveCriticalSection(&m_cs);
}
