#pragma once

#include <algorithm>
#include <cstddef>
#include <cstring>
#include <memory>
#include <new>
#include <utility>
#include <vector>

namespace vsfm {
// Glyphs arrive in roughly horizontal order, reversed for linked lists.
// Only the loops inside each glyph are generally out of place. Limit
// the shifts for arbitrary paths.
inline void SortEdges(int* p, size_t n)
{
    if(n<2) return;
    if(p[0]>p[n-1]) std::reverse(p,p+n);
    size_t moved = 0;
    for(size_t i=1; i<n; ++i)
    {
        const int key = p[i];
        if(key>=p[i-1]) continue;
        size_t j = i;
        do { p[j] = p[j-1]; --j; } while(j && key<p[j-1]);
        p[j] = key;
        moved += i-j;
        if(moved>4*n)
        {
            std::sort(p,p+n);
            return;
        }
    }
}

// Consume one sorted row. Pass through zero-width intervals, letting
// the caller discard them when advancing its output pointer.
template<class Emit>
inline void ScanSpans(const int* p, const int* end, int way, Emit emit)
{
    size_t start = 0;
    int count = 0;
    if(way)
    {
        // Emboldening may request only one orientation, including
        // after a reflection. A pair in the other direction is empty.
        const size_t begins = way > 0 ? 0 : 1;
        for(; p!=end; ++p)
        {
            const size_t x = *p;
            if((x&1)==begins)
            {
                if(++count==1) start = x>>1;
            }
            else if(--count==0)
                emit(start,x>>1);
        }
        return;
    }
    for(; p!=end; ++p)
    {
        const size_t x = *p;
        if(!count) start = x>>1;
        count += (x&1) ? 1 : -1;
        if(!count) emit(start,x>>1);
    }
}

// An animated blur, border or paint can recreate a word while leaving
// its transformed path untouched. Reuse only the fill spans, before any
// widening, subpixel placement, blur or colour work. Call with the
// ordinary non-zero winding rule and coordinates relative to the box.
template<class Point, class Buffer>
class ScanMemo
{
    enum : size_t { Slots=4, Recent=32, KeyLimit=64*1024, Limit=512*1024 };
    struct Hint
    {
        size_t n=0;
        Point first{}, middle{}, last{};
        bool operator==(const Hint& h) const
        {
            return n==h.n && first.x==h.first.x && first.y==h.first.y &&
                   middle.x==h.middle.x && middle.y==h.middle.y &&
                   last.x==h.last.x && last.y==h.last.y;
        }
    };
    struct Entry
    {
        Hint hint;
        std::vector<unsigned char> types;
        std::vector<Point> points;
        Buffer spans;
    };
    Entry entries[Slots];
    Hint recent[Recent];
    size_t pos=0, next=0;

    static Hint Key(const Point* p, size_t n) { return {n,p[0],p[n/2],p[n-1]}; }
public:
    bool Find(const unsigned char* types, const Point* points, size_t n, Buffer& out, bool& admit)
    {
        admit=false;
        if(n<8 || n>KeyLimit/(sizeof(Point)+1)) return false;
        const auto h=Key(points,n);
        for(const auto& e : entries)
        {
            // A sampled key is never sufficient. Compare all controls
            // and all path commands, including subpath closures.
            if(!(h==e.hint) || memcmp(points,e.points.data(),n*sizeof(Point)) ||
               memcmp(types,e.types.data(),n)) continue;
            try { out=e.spans; }
            catch(const std::bad_alloc&) { out.clear(); return false; }
            return true;
        }
        for(const auto& r : recent)
            if(h==r) { admit=true; break; }
        recent[pos]=h;
        pos=(pos+1)%Recent;
        return false;
    }

    void Keep(const unsigned char* types, const Point* points, size_t n, const Buffer& spans)
    {
        if(spans.size()<64 || spans.size()>(Limit-KeyLimit)/sizeof(typename Buffer::value_type)) return;
        try
        {
            Entry e;
            e.hint=Key(points,n);
            e.types.assign(types,types+n);
            e.points.assign(points,points+n);
            e.spans=spans;
            if(e.types.capacity()+e.points.capacity()*sizeof(Point)+
               e.spans.capacity()*sizeof(typename Buffer::value_type)>Limit) return;
            entries[next]=std::move(e);
            next=(next+1)%Slots;
        }
        catch(const std::bad_alloc&) {} // The uncached spans are ready.
    }
};
}
