/*
 *  Subtitles drawn onto RGB32 video frames ahead of time, by several threads at once.
 */

#pragma once

#include <vector>

class CRenderedTextSubtitle;
interface ISubStream;

// Subtitles drawn straight onto RGB32 video frames by several threads at once, each with its own copy of the script
// (the text of its lines alone is there once for all of them: it can be hundreds of megabytes), the frames handed back in
// order by a thread of their own. A frame still takes as long as one render, but as many are rendered side by side as there are workers, so
// playback keeps up with scripts several times slower than the frame rate. The frames are the filter's own copies
// of the pictures: the decoder's and the renderer's samples are never held.
class CRenderAhead
{
public:
    struct Frame
    {
        BYTE* bits;                     // the picture, `pitch` bytes a row, rows in the input's order
        REFERENCE_TIME rtStart, rtStop; // the sample's times, if hasTime
        bool hasTime, disc, sync, preroll;
        REFERENCE_TIME rtSub;           // the subtitles' time
        double fps;
        bool subUp;                     // the rows run bottom-up: the subtitles are drawn from the last row up
        bool flipOut;                   // turned over as it is copied out
        // the engine's
        int state;
        unsigned gen, seq;
    };

    class Sink
    {
    public:
        // the filter's settings on a copy of the script just made (default style, aspect ratio compensation)
        virtual void PrepareCopy(CRenderedTextSubtitle* pRTS) = 0;
        // hands a finished frame downstream; called in order, on the engine's delivery thread
        virtual HRESULT DeliverAhead(Frame& f) = 0;
    };

    CRenderAhead(Sink* sink, int workers);
    ~CRenderAhead(); // joins the threads: only once nothing downstream can block (Stop first)

    // the script to render (a CRenderedTextSubtitle; NULL for none): the workers make their copies of it in the
    // background, and the engine is Ready() once one has (the rest take frames as they finish). Only when nothing is
    // queued (Drain first).
    void SetScript(ISubStream* script);
    bool Ready();

    // the pictures' size and layout; waits until no frame is in use, and makes them anew if it changed
    void SetFormat(int w, int h, int pitch, const CRect& vidrect);

    // a free frame to fill and Queue, or NULL while flushing or stopping (waits while every frame is in use)
    Frame* Acquire();
    void Queue(Frame* f);

    // waits until every frame queued has been delivered (or dropped by a flush or a stop), and none is being delivered
    void Drain();

    void BeginFlush(); // drops what is queued; Acquire gives nothing until EndFlush
    void EndFlush();   // returns once no frame from before the flush is being delivered
    void Stop();       // drops everything and lets every wait return; the threads end

private:
    struct Worker;

    Sink* m_sink;
    CRITICAL_SECTION m_cs;
    CONDITION_VARIABLE m_cv; // woken on every change
    std::vector<Frame> m_frames;
    int m_w, m_h, m_pitch;
    CRect m_vidrect;
    CComPtr<ISubStream> m_script;
    unsigned m_scriptGen;  // SetScript calls so far
    unsigned m_gen;        // flushes so far
    unsigned m_nextSeq;    // the place in line of the next frame queued
    unsigned m_nextOut;    // ... of the next frame to deliver
    bool m_flushing, m_stop;
    bool m_delivering;
    unsigned m_deliveringGen;
    std::vector<Worker*> m_workers;
    HANDLE m_deliverThread;

    static unsigned __stdcall WorkerProc(void* p);
    static unsigned __stdcall DeliverProc(void* p);
    void Work(Worker* w);
    void Deliver();
    bool AllFree();
};
