#include "../platform/WebPool.h"
#include <emscripten/heap.h>

// Only a helper grows memory. Before returning to a player, the owner
// must have published views of the entire new buffer, including on error.
static bool grow(bool fail)
{
    const auto owner = std::this_thread::get_id();
    const size_t initial = emscripten_get_heap_size();
    std::mutex lock;
    std::condition_variable changed;
    bool finished = false, ok = false, caught = false;
    try
    {
        vsfm::WebWorkers().For(2,[&](int) {
            std::unique_lock<std::mutex> guard(lock);
            if(std::this_thread::get_id() == owner)
            {
                changed.wait_for(guard,std::chrono::seconds(3),[&] { return finished; });
                return;
            }
            if(finished) return;
            ok = emscripten_resize_heap(initial + 1048576);
            finished = true;
            changed.notify_one();
            if(fail) throw std::bad_alloc();
        });
    }
    catch(const std::bad_alloc&) { caught = true; }
    const size_t size = emscripten_get_heap_size();
    return caught == fail && ok && size > initial &&
           size == size_t(EM_ASM_INT({ return Module['HEAPU8'].byteLength; })) &&
           size == size_t(EM_ASM_INT({ return Module['HEAP32'].byteLength; }));
}

// Consecutive tiny batches often finish before a helper wakes up.
// Also exercise a nested loop, which must run on its caller.
static bool batches()
{
    std::atomic<unsigned> hits[32]{};
    for(unsigned t=0; t<4096; ++t)
    {
        const int n = 2 + t%31;
        const unsigned value = (t+1)*3;
        for(int i=0; i<n; ++i) hits[i] = 0;
        vsfm::WebWorkers().For(n,[&](int i) {
            if(i) hits[i] += value;
            else vsfm::WebWorkers().For(3,[&](int) { hits[i] += value/3; });
        });
        for(int i=0; i<n; ++i) if(hits[i] != value) return false;
    }
    return true;
}

int main()
{
    // This test starts a single preloaded worker even on a one-core host.
    EM_ASM({ Module['vmodHelpers'] = 1; });
    vsfm::WebWorkers();
    if(!EM_ASM_INT({ return Module['vmodHelpers']; })) return 1;
    return grow(false) && batches() && grow(true) && batches() && grow(false) ? 0 : 2;
}
