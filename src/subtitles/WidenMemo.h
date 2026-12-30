#pragma once

#include <algorithm>
#include <memory>
#include <new>
#include <utility>
#include <vector>
#ifdef __EMSCRIPTEN__
#include "WebMasks.h"
#endif

namespace vsfm {
// An animated line can arrive with a fresh Rasterizer on every frame. Its
// fill spans are independent of the pen radius, subpixel translation,
// colour, camera blur, clip and background. Cache only the span expansion.
template<class Buffer>
class WidenMemo
{
    using Span = typename Buffer::value_type;
    enum { Slots = 12, Recent = 48, Limit = sizeof(void*) == 8 ? 8*1024*1024 : 2*1024*1024 };
    struct Hint
    {
        int rx = 0, ry = 0;
        size_t n = 0;
        Span first, middle, last;
        bool operator==(const Hint& b) const
        {
            return rx==b.rx && ry==b.ry && n==b.n && first==b.first && middle==b.middle && last==b.last;
        }
    };
    struct Entry
    {
        Hint hint;
        std::shared_ptr<const Buffer> in;
        Buffer out;
#ifdef __EMSCRIPTEN__
        uint64_t id = 0;
#endif
        size_t Size() const { return (in->capacity()+out.capacity())*sizeof(Span); }
    };
    Hint recent[Recent];
    Entry entries[Slots];
    size_t next = 0, count = 0, used = 0;

    static Hint Key(const Buffer& in,int rx,int ry)
    {
        Hint h;
        h.rx = rx; h.ry = ry; h.n = in.size();
        h.first = in.front(); h.middle = in[in.size()/2]; h.last = in.back();
        return h;
    }
public:
#ifdef __EMSCRIPTEN__
    // Only after Find has compared the complete input and promoted it.
    uint64_t Identity()
    {
        auto& id = entries[0].id;
        if(!id) id = WebMasks::NewId();
        return id;
    }
#endif
    bool Find(const Buffer& in,int rx,int ry,Buffer& out,bool& admit,
              const std::shared_ptr<const Buffer>& owner = {})
    {
        admit = false;
        if(!out.empty() || ry<4 || in.size()<64 || in.size()>Limit/sizeof(Span)) return false;
        const Hint h = Key(in,rx,ry);
        for(size_t i=0; i<count; ++i)
        {
            Entry& e = entries[i];
            // Shared immutable spans cannot be recycled while held.
            // Otherwise compare every row, including unsampled holes.
            if(!(h==e.hint) || (e.in.get()!=&in && *e.in!=in)) continue;
            // Scan admission may follow width admission. Drop our copy
            // on the first complete match with a shared fill.
            if(owner.get()==&in && e.in!=owner && owner->capacity()<=e.in->capacity())
            {
                used-=(e.in->capacity()-owner->capacity())*sizeof(Span);
                e.in=owner;
            }
            try { out = e.out; }
            catch(...) { out.clear(); return false; } // (MFC throws an exception of its own)
            for(size_t j=i; j>0; --j) std::swap(entries[j],entries[j-1]);
            return true;
        }

        // Do not copy the outlines of a continuously rotating word just
        // to evict them on the next frame. Require a second sighting.
        for(const Hint& r : recent)
            if(h==r) { admit = true; break; }
        recent[next] = h;
        next = (next+1)%Recent;
        return false;
    }
    void Keep(const Buffer& in,int rx,int ry,const Buffer& out,
              const std::shared_ptr<const Buffer>& owner = {})
    {
        if(in.empty() || in.size()>Limit/sizeof(Span) || out.empty() ||
           out.size()>Limit/sizeof(Span)-in.size()) return;
        try
        {
            Entry e;
            e.hint = Key(in,rx,ry);
            e.in = owner.get()==&in ? owner : std::make_shared<Buffer>(in);
            e.out = out;
            const size_t bytes = e.Size();
            if(bytes>Limit) return;
            while(count && (count==Slots || used+bytes>Limit))
            {
                used -= entries[--count].Size();
                entries[count] = Entry();
            }
            used += bytes;
            for(size_t j=count; j>0; --j) entries[j] = std::move(entries[j-1]);
            entries[0] = std::move(e);
            ++count;
        }
        catch(...) {} // The uncached output is complete.
    }
};
}
