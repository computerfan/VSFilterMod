#pragma once

#include <windows.h>
#include <new>

// ParallelFor(n, f): runs f(i) for every i in [0, n) on the Windows thread pool and the calling thread, and
// returns when all are done. Each f(i) must only write what no other i writes.
namespace vsfm
{
    // Only the render with too little memory runs its work on the caller.
    // A new frame on the same thread can use the pool again.
    inline bool& SerialFrame()
    {
        static thread_local bool serial = false;
        return serial;
    }

    inline int CpuCount()
    {
        if (SerialFrame()) return 1;
        static const int n = [] { SYSTEM_INFO si; GetSystemInfo(&si); return (int)si.dwNumberOfProcessors; }();
        return n;
    }

    // renders running now in the process: a job takes its share of the cores, so that frames rendered at once do
    // not crowd the thread pool
    inline volatile LONG& ActiveRenders()
    {
        static volatile LONG n = 0;
        return n;
    }

    // the scene of the render running on this thread (its frame's cameras and lights, see RTS.cpp): a job's
    // helpers work in the scene of the thread that started it
    inline void*& CurrentScene()
    {
        static thread_local void* scene = nullptr;
        return scene;
    }

    template<class F> struct ParallelJob
    {
        F* f;
        volatile LONG next;
        LONG n;
        void* scene;
        volatile LONG failed;
        int priority; // of the thread that started it: helpers of one that gives way to others do so too
    };

    template<class F> VOID CALLBACK ParallelWork(PTP_CALLBACK_INSTANCE helper, PVOID p, PTP_WORK)
    {
        ParallelJob<F>* job = (ParallelJob<F>*)p;
        const bool low = helper && job->priority < THREAD_PRIORITY_NORMAL;
        if (low) SetThreadPriority(GetCurrentThread(), job->priority);
        void*& scene = CurrentScene();
        void* const was = scene;
        scene = job->scene;
        for (;;)
        {
            const LONG i = InterlockedIncrement(&job->next) - 1;
            if (i >= job->n) break;
            try { (*job->f)((int)i); }
            catch (...) { InterlockedExchange(&job->failed, 1); InterlockedExchange(&job->next, job->n); }
        }
        scene = was;
        if (low) SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_NORMAL);
    }

    template<class F> void ParallelFor(int n, F f)
    {
        if (n <= 0) return;
        const LONG active = ActiveRenders();
        const int share = active > 1 ? (CpuCount() + active - 1) / active : CpuCount();
        const int helpers = (n < share ? n : share) - 1;
        ParallelJob<F> job = { &f, 0, n, CurrentScene(), 0, GetThreadPriority(GetCurrentThread()) };
        PTP_WORK w = helpers > 0 ? CreateThreadpoolWork(ParallelWork<F>, &job, nullptr) : nullptr;
        if (!w)
        {
            for (int i = 0; i < n; i++) f(i);
            return;
        }
        for (int k = 0; k < helpers; k++) SubmitThreadpoolWork(w);
        ParallelWork<F>(nullptr, &job, w);
        // every i is taken by now: the helpers that have not started have nothing to do and are dropped
        WaitForThreadpoolWorkCallbacks(w, TRUE);
        CloseThreadpoolWork(w);
        // what a thread threw (no memory) is thrown here, once all have stopped
        if (job.failed) throw std::bad_alloc();
    }

    // rows [0, rows) in bands of about `band` rows, in parallel when there are at least minWork pixels of work
    template<class F> void ParallelRows(int rows, int width, F f, int band = 8, int minWork = 16384)
    {
        if (rows <= 0) return;
        if ((long long)rows * width < minWork || rows <= band)
        {
            f(0, rows);
            return;
        }
        const int nb = (rows + band - 1) / band;
        ParallelFor(nb, [&](int b) { const int r0 = b * band; f(r0, r0 + band < rows ? r0 + band : rows); });
    }
}
