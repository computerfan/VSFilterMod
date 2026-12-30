#pragma once

#ifdef VMOD_PORTABLE
#include "../libass-vmod/platform/Compat.h"
#else
#include <windows.h>
#endif
#include <new>
#if defined(_WIN32) && defined(_MSC_VER)
#include <malloc.h>
#endif

// ParallelFor(n, f): runs f(i) for every i in [0, n) on a Windows thread pool and the calling thread, and
// returns when all are done. Each f(i) must only write what no other i writes.
namespace vsfm
{
    inline int CpuCount()
    {
#ifdef _WIN32
        static const int n = [] { SYSTEM_INFO si; GetSystemInfo(&si); return (int)si.dwNumberOfProcessors; }();
        return n;
#else
        return 1;
#endif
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

#ifdef _WIN32
    // The pool of the helpers. Its threads start with memory for 256 KB of stack. A stack that has to grow while Windows
    // refuses memory ends the program, and telling that a request was refused (a C++ exception) takes a good deal of
    // stack. Where there is no memory for a thread, it does not start, and the others do its work
    inline PTP_CALLBACK_ENVIRON Helpers()
    {
        static struct Pool
        {
            TP_CALLBACK_ENVIRON env;
            PTP_CALLBACK_ENVIRON use = nullptr; // (none: Windows' own pool)
            Pool()
            {
                typedef BOOL (WINAPI* Stack)(PTP_POOL, PTP_POOL_STACK_INFORMATION); // (Windows 7)
                const Stack stack = (Stack)GetProcAddress(GetModuleHandleW(L"kernel32.dll"), "SetThreadpoolStackInformation");
                const PTP_POOL pool = stack ? CreateThreadpool(nullptr) : nullptr;
                if (!pool) return;
                TP_POOL_STACK_INFORMATION size = { 1 << 20, 256 << 10 };
                if (!stack(pool, &size)) { CloseThreadpool(pool); return; }
                InitializeThreadpoolEnvironment(&env);
                SetThreadpoolCallbackPool(&env, pool);
                use = &env;
            }
        } pool;
        return pool.use;
    }

#ifdef _MSC_VER
    __declspec(noinline) inline void TouchStack()
    {
        // (_alloca goes through the pages one by one, and each gets its memory)
        volatile char* p = (volatile char*)_alloca(256 << 10);
        p[0] = 0;
    }

    // The same for the thread that asks for the frame. It comes from the player, and its stack grows when a frame first
    // needs more of it. So it grows at the thread's first frame, not at a later one, when there may be no memory left
    inline void GrowStack()
    {
        static thread_local bool grown = false;
        if (grown) return;
        grown = true;
        __try { TouchStack(); }
        __except (GetExceptionCode() == EXCEPTION_STACK_OVERFLOW ? EXCEPTION_EXECUTE_HANDLER : EXCEPTION_CONTINUE_SEARCH)
        {
            _resetstkoflw(); // a small stack, or no memory: it goes on with what there is
        }
    }
#else
    inline void GrowStack() {}
#endif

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
        PTP_WORK w = helpers > 0 ? CreateThreadpoolWork(ParallelWork<F>, &job, Helpers()) : nullptr;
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

#else
    inline void GrowStack() {}

    template<class F> void ParallelFor(int n, F f)
    {
        for(int i = 0; i < n; ++i) f(i);
    }
#endif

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
