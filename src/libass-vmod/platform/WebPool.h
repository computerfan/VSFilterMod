#pragma once

#include "../../subtitles/Parallel.h"
#include <emscripten/em_asm.h>
#include <algorithm>
#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <mutex>
#include <thread>
#include <emscripten/atomic.h>
#include <emscripten/threading.h>
#include <limits>

// Emscripten's memory.grow hook normally runs only on the caller.
extern "C" void emscripten_notify_memory_growth(size_t memory_index);

namespace vsfm {
// One Emscripten instance per stream. The render worker owns the queue
// and participates in every job. Only independent CPU work enters it.
// In particular a helper cannot suspend the owner for a WebGPU callback.
class WebPool
{
    std::thread helpers[VMOD_WEB_HELPERS];
    int started = 0;
    std::atomic<bool> busy{false}, stopping{false};
    // Only pthread helpers wait on generation. The owner can also be
    // the browser's main thread, so its wait uses Emscripten's futex.
    std::atomic<uint64_t> generation{0};
    static constexpr uint32_t Closed = 1u << 31;
    std::atomic<uint32_t> readers{Closed};
    alignas(64) std::atomic<int> next{0};
    std::atomic<bool> failed{false};
    int count = 0;
    void* scene = nullptr;
    void* work = nullptr;
    void (*call)(void*,int) = nullptr;

    void Run()
    {
        void* was = CurrentScene();
        CurrentScene() = scene;
        try
        {
            for(;;)
            {
                const int i = next.fetch_add(1,std::memory_order_relaxed);
                if(i >= count) break;
                call(work,i);
            }
        }
        catch(...)
        {
            failed.store(true);
            next.store(count);
        }
        CurrentScene() = was;
    }

    void Help()
    {
        uint64_t last = 0;
        for(;;)
        {
            const auto now = generation.load(std::memory_order_acquire);
            if(now == last)
            {
                emscripten_atomic_wait_u64(&generation,last,-1);
                continue;
            }
            last = now;
            if(stopping.load(std::memory_order_acquire)) return;
            // Borrow the currently published callback, never the one
            // from an earlier wake. Admission and closing race on the
            // same counter, so the owner cannot miss a late borrower.
            uint32_t n = readers.load(std::memory_order_acquire);
            while(!(n & Closed))
            {
                if(!readers.compare_exchange_weak(n,n+1,std::memory_order_acq_rel)) continue;
                Run();
                if(readers.fetch_sub(1,std::memory_order_acq_rel)==Closed+1)
                    emscripten_futex_wake(&readers,1);
                break;
            }
        }
    }

public:
    WebPool()
    {
        const int available = EM_ASM_INT({ return Module['vmodHelpers'] | 0; });
        for(auto& helper : helpers)
        {
            if(started >= available) break;
            try { helper = std::thread(&WebPool::Help,this); ++started; }
            catch(...) { break; } // The caller can also finish alone.
        }
        EM_ASM({ Module['vmodHelpers'] = $0; },started);
    }

    ~WebPool()
    {
        stopping.store(true,std::memory_order_release);
        generation.fetch_add(1,std::memory_order_release);
        emscripten_atomic_notify(&generation,started);
        for(auto& helper : helpers) if(helper.joinable()) helper.join();
    }

    int Capacity()
    {
        return busy.load(std::memory_order_acquire) ? 1 : started+1;
    }

    template<class F> void For(int n, F f)
    {
        if(n < 2 || !started || busy.exchange(true,std::memory_order_acquire))
        {
            for(int i=0; i<n; ++i) f(i);
            return;
        }
        // The owner drains the same queue. When it returns from Run()
        // there are no remaining jobs to claim. Only helpers that joined
        // this batch can still hold a reference to the borrowed callable.
        count = n;
        work = &f;
        call = [](void* p, int i) { (*static_cast<F*>(p))(i); };
        scene = CurrentScene();
        const auto pages = __builtin_wasm_memory_size(0);
        failed = false;
        next = 0;
        readers.store(0,std::memory_order_release);
        generation.fetch_add(1,std::memory_order_release);
        emscripten_atomic_notify(&generation,(std::min)(n-1,started));
        Run();
        uint32_t state = readers.fetch_or(Closed,std::memory_order_acq_rel) | Closed;
        while(state!=Closed)
        {
            emscripten_futex_wait(&readers,state,std::numeric_limits<double>::infinity());
            state = readers.load(std::memory_order_acquire);
        }
        work = scene = nullptr;
        // A helper may have grown the shared heap. Its fixed-length JS
        // views were updated on that helper only. Refresh the owner's
        // exported HEAPU8/HEAP32 before it reads a frame or uploads data.
        if(pages != __builtin_wasm_memory_size(0)) emscripten_notify_memory_growth(0);
        const bool error = failed;
        busy.store(false,std::memory_order_release);
        if(error) throw std::bad_alloc();
    }
};

inline WebPool& WebWorkers()
{
    static WebPool pool;
    return pool;
}

template<class F> void WebRows(int rows, int width, F f, int band, int minWork)
{
    if(rows <= 0) return;
    if(rows <= band || int64_t(rows)*width < minWork)
    {
        f(0,rows);
        return;
    }
    WebWorkers().For((rows+band-1)/band,[&](int i) {
        f(i*band,(std::min)(rows,(i+1)*band));
    });
}
}
