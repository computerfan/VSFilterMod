#pragma once
#include "BigBlocks.h"
#include <cstdint>
#include <memory>
#include <utility>
#include <vector>

namespace vsfm {
// The table below shares only complete unfiltered masks. An independent
// WebBlurRun can also hand its finished pair to the next word. BigFree
// runs after the last reader. Each word still reserves its usual byte
// charge against the renderer's bitmap limit.
struct SharedBody
{
    unsigned char* pixels = nullptr;
    ~SharedBody() { BigFree(pixels); }
};

namespace frame_coverage {
using Spans = std::vector<std::pair<uint64_t, uint64_t>>;

// PaintNoted processes each word just once. All those words and their
// immutable post-scan spans live through the join. No span pointer or
// lookup table escapes the batch, only the independently owned pixels.
struct Cell
{
    SRWLOCK lock;
    const Spans* spans = nullptr;
    const Spans* border = nullptr;
    int w = 0, h = 0, x = 0, y = 0;
    std::shared_ptr<SharedBody> mask;
    Cell() { InitializeSRWLock(&lock); }
};

struct Table
{
    Cell cells[64];
    Cell& slot(const Spans& s, int x, int y)
    {
        uint64_t key = (s.size() * 1000003ull + s.front().first) ^ s[s.size()/2].second ^ s.back().first;
        key = (key ^ (key >> 32)) * 0x9e3779b97f4a7c15ull;
        return cells[((key >> 58) + unsigned(x)*9 + unsigned(y)) & 63];
    }

#ifndef VSFM_DISABLE_PHASE_TRANSFER
    // Only the rendering thread calls request and offer, before workers
    // start. Pin existing masks only for an exact request in this walk.
    // A hash conflict can miss reuse. It can never authorize a hit.
    size_t available = 32u * 1024 * 1024;
    void request(const Spans& s, int w, int h, int x, int y)
    {
        if(s.empty()) return;
        Cell& c = slot(s,x,y);
        if(c.spans) return;
        c.spans = &s;
        c.w = w;
        c.h = h;
        c.x = x;
        c.y = y;
    }
    void offer(const Spans& s, int w, int h, int x, int y, const std::shared_ptr<SharedBody>& mask)
    {
        if(!mask || s.empty() || w <= 0 || h <= 0) return;
        const size_t bytes = size_t(w)*h*2;
        if(bytes > available) return;
        Cell& c = slot(s,x,y);
        if(c.mask || !c.spans || c.border || c.w != w || c.h != h || c.x != x || c.y != y ||
           (c.spans != &s && *c.spans != s)) return;
        c.mask = mask;
        available -= bytes;
    }
#endif
    static Table*& current()
    {
        static thread_local Table* value = nullptr;
        return value;
    }
};

struct Bind
{
    Table* previous;
    explicit Bind(Table& t) : previous(Table::current()) { Table::current() = &t; }
    ~Bind() { Table::current() = previous; }
    Bind(const Bind&) = delete;
};

class Claim
{
    Cell* held = nullptr;
    void unlock()
    {
        ReleaseSRWLockExclusive(&held->lock);
        held = nullptr;
    }

public:
    Claim() = default;
    Claim(const Claim&) = delete;
    ~Claim() { if(held) unlock(); }

    // The small hash only chooses a slot. Compare *all* subrow endpoints
    // as well as the raster size and both eighth-pixel offsets. A collision
    // with another shape bypasses sharing rather than evicting its mask.
    bool find(const Spans& s, int w, int h, int x, int y, std::shared_ptr<SharedBody>& out,
              const Spans* border = nullptr)
    {
        Table* table = Table::current();
        if(!table || s.empty()) return false;
        Cell& c = table->slot(s,x,y);
        AcquireSRWLockExclusive(&c.lock);
        held = &c;
        if(!c.mask)
        {
            // Only synchronous accumulation follows on a miss. Never
            // wait for helpers or a device while holding a cell.
            c.spans = &s;
            c.border = border;
            c.w = w;
            c.h = h;
            c.x = x;
            c.y = y;
            return false;
        }
        const bool same = c.w == w && c.h == h && c.x == x && c.y == y &&
                          (c.spans == &s || *c.spans == s) &&
                          (c.border == border || (c.border && border && *c.border == *border));
        if(same) out = c.mask;
        unlock();
        return same;
    }

    void publish(unsigned char* pixels, std::shared_ptr<SharedBody>& owner)
    {
        if(!held) return;
        try
        {
            // Construct the control block before transferring ownership.
            // On failure the word keeps its ordinary private buffer.
            auto value = std::make_shared<SharedBody>();
            value->pixels = pixels;
            owner = value;
            held->mask = std::move(value);
        }
        catch(const std::bad_alloc&) {}
#ifdef _MFC_VER
        catch(CMemoryException* e) { e->Delete(); }
#endif
        unlock();
    }
};
}
}
