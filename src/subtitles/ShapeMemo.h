#pragma once

#include "MadeTags.h"
#include <array>
#include <cstring>
#include <new>
#include <utility>
#include <vector>

namespace vsfm {
namespace made {
// A preset owns one of these per calling thread. Remember the expensive
// geometry, never the output colour, fade, clip or background. No pointer
// into the script, rasterizer or output survives the call.
template<class T, size_t N>
class ShapeMemo
{
public:
    using Key = std::array<double,N>;

private:
    enum { Slots = 6, Budget = sizeof(void*) == 8 ? 8*1024*1024 : 2*1024*1024 };
    struct Entry
    {
        Key key = {};
        int w = 0, h = 0;
        unsigned long long used = 0;
        std::vector<BYTE> source;
        std::vector<T> data;
        size_t Size() const { return source.capacity() + data.capacity()*sizeof(T); }
    };
    Entry items[Slots];
    size_t bytes = 0;
    unsigned long long serial = 0;

    int Oldest(bool allowEmpty) const
    {
        int j = -1;
        for(int i=0; i<Slots; ++i)
            if((allowEmpty || items[i].used) && (j < 0 || items[i].used < items[j].used)) j = i;
        return j;
    }
    void Clear(int i)
    {
        bytes -= items[i].Size();
        items[i] = Entry();
    }

public:
    const T* Find(const Word& word, const Key& key)
    {
        if(!word.cover || word.w <= 0 || word.h <= 0) return nullptr;
        const size_t pitch = (size_t)word.w*2;
        for(auto& item : items)
        {
            if(!item.used || item.w != word.w || item.h != word.h || item.key != key) continue;
            // Glyphs with the very same bounds may have different counters.
            // Always check the complete body and border, ignoring padding.
            if(word.pitch == (ptrdiff_t)pitch)
            {
                if(memcmp(item.source.data(),word.cover,pitch*word.h)) continue;
            }
            else
            {
                int y = 0;
                while(y < word.h && !memcmp(item.source.data()+pitch*y,word.cover+word.pitch*y,pitch)) ++y;
                if(y < word.h) continue;
            }
            item.used = ++serial;
            return item.data.data();
        }
        return nullptr;
    }

    // Keep the caller's vector alive on a miss too. Retained capacity counts
    // against the budget. An oversized or failed insertion must still render.
    const T* Keep(const Word& word, const Key& key, std::vector<T>& scratch)
    {
        if(!word.cover || word.w <= 0 || word.h <= 0 || scratch.empty() ||
           2.*word.w*word.h + (double)scratch.capacity()*sizeof(T) > Budget) return scratch.data();
        const size_t pitch = (size_t)word.w*2;
        Entry e;
        try { e.source.resize(pitch*word.h); }
        catch(const std::bad_alloc&) { return scratch.data(); }
        const size_t size = e.source.capacity()+scratch.capacity()*sizeof(T);
        if(size > Budget) return scratch.data();
        for(int y=0; y<word.h; ++y)
            memcpy(e.source.data()+pitch*y,word.cover+word.pitch*y,pitch);
        e.key = key;
        e.w = word.w;
        e.h = word.h;
        e.used = ++serial;
        e.data.swap(scratch);
        const int slot = Oldest(true);
        Clear(slot);
        while(bytes+size > Budget) Clear(Oldest(false));
        items[slot] = std::move(e);
        bytes += items[slot].Size();
        return items[slot].data.data();
    }
};
}
}
