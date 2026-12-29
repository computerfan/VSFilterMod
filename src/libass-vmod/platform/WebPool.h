#pragma once

#include "../../subtitles/Parallel.h"
#include <emscripten/em_asm.h>
#include <algorithm>
#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <mutex>
#include <thread>

// Emscripten's memory.grow hook normally runs only on the caller.
extern "C" void emscripten_notify_memory_growth(size_t memory_index);

namespace vsfm {
// One Emscripten instance per stream. The render worker owns the queue
// and participates in every job. Only independent CPU work enters it.
// In particular a helper cannot suspend the owner for a WebGPU callback.
class WebPool
{
    std::thread helpers[VMOD_WEB_HELPERS];
    std::mutex mutex;
    std::condition_variable ready, done;
    int started = 0, active = 0;
    uint64_t generation = 0;
    bool stopping = false;

    std::atomic<int> next{0};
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
        std::unique_lock<std::mutex> lock(mutex);
        for(;;)
        {
            ready.wait(lock,[&] { return stopping || generation != last; });
            if(stopping) return;
            last = generation;
            // A short batch may have finished before this helper woke.
            // Borrow the callback only under the lock. Once active we
            // keep it alive even if the owner claims the last job first.
            if(!work || next.load(std::memory_order_relaxed) >= count) continue;
            ++active;
            lock.unlock();
            Run();
            lock.lock();
            if(!--active) done.notify_one();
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
        {
            std::lock_guard<std::mutex> lock(mutex);
            stopping = true;
        }
        ready.notify_all();
        for(auto& helper : helpers) if(helper.joinable()) helper.join();
    }

    int Capacity()
    {
        std::lock_guard<std::mutex> lock(mutex);
        return work ? 1 : started+1;
    }

    template<class F> void For(int n, F f)
    {
        std::unique_lock<std::mutex> lock(mutex);
        if(n < 2 || !started || work)
        {
            lock.unlock();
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
        ++generation;
        lock.unlock();
        if(n>started) ready.notify_all();
        else for(int i=1; i<n; ++i) ready.notify_one();
        Run();
        lock.lock();
        done.wait(lock,[&] { return !active; });
        work = scene = nullptr;
        // A helper may have grown the shared heap. Its fixed-length JS
        // views were updated on that helper only. Refresh the owner's
        // exported HEAPU8/HEAP32 before it reads a frame or uploads data.
        if(pages != __builtin_wasm_memory_size(0)) emscripten_notify_memory_growth(0);
        if(failed) throw std::bad_alloc();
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
