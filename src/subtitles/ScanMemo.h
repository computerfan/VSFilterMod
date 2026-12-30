#pragma once

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <memory>
#include <mutex>
#include <new>
#include <type_traits>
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

// Two crossings can only return to winding zero if their directions
// differ. After sorting, the first crossing selects the orientation.
template<class Emit>
inline void ScanPair(int a, int b, int way, Emit emit)
{
    const int first = (std::min)(a,b), last = (std::max)(a,b);
    if(((first^last)&1) && (!way || (first&1)==(way<0)))
        emit(size_t(first)>>1,size_t(last)>>1);
}

// Short rows of text often have independent pairs in arbitrary
// order. Compare the signed packed values, including their direction.
// Do not emit anything before proving a return to zero after each pair.
// Other windings, longer rows and directed fills use the normal scan.
template<class Emit>
inline bool ScanFew(const int* p,size_t n,int way,Emit emit)
{
    if(n==2)
    {
        ScanPair(p[0],p[1],way,emit);
        return true;
    }
    if(way) return false;
    auto order=[](int& x,int& y) {
        const int a=x;
        x=(std::min)(x,y);
        y=(std::max)(a,y);
    };
    if(n==4)
    {
        int a=p[0], b=p[1], c=p[2], d=p[3];
        order(a,c); order(b,d); order(a,b); order(c,d);
        order(b,c);
        if(!(((a^b) & (c^d)) & 1)) return false;
        emit(size_t(a)>>1,size_t(b)>>1);
        emit(size_t(c)>>1,size_t(d)>>1);
        return true;
    }
    if(n==6)
    {
        int a=p[0], b=p[1], c=p[2], d=p[3], e=p[4], f=p[5];
        order(a,f); order(b,d); order(c,e); order(b,c);
        order(d,e); order(a,d); order(c,f); order(a,b);
        order(c,d); order(e,f); order(b,c); order(d,e);
        if(!(((a^b) & (c^d) & (e^f)) & 1)) return false;
        emit(size_t(a)>>1,size_t(b)>>1);
        emit(size_t(c)>>1,size_t(d)>>1);
        emit(size_t(e)>>1,size_t(f)>>1);
        return true;
    }
    if(n==8)
    {
        int a=p[0], b=p[1], c=p[2], d=p[3], e=p[4], f=p[5], g=p[6], h=p[7];
        order(a,c); order(b,d); order(e,g); order(f,h);
        order(a,e); order(b,f); order(c,g); order(d,h);
        order(a,b); order(c,d); order(e,f); order(g,h);
        order(c,e); order(d,f); order(b,e); order(d,g);
        order(b,c); order(d,e); order(f,g);
        if(!(((a^b) & (c^d) & (e^f) & (g^h)) & 1)) return false;
        emit(size_t(a)>>1,size_t(b)>>1);
        emit(size_t(c)>>1,size_t(d)>>1);
        emit(size_t(e)>>1,size_t(f)>>1);
        emit(size_t(g)>>1,size_t(h)>>1);
        return true;
    }
    return false;
}

// Consume one sorted row. Pass through zero-width intervals, letting
// the caller discard them when advancing its output pointer.
template<bool Pairs, class Emit>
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
    if(Pairs)
    {
        // Consecutive opposite edges take the winding number from
        // zero back to zero. At a nested contour, stop before the
        // first edge of the pair so the general scan sees both.
        const int* stop = p+((end-p)&~1);
        while(p!=stop)
        {
            const size_t a = p[0], b = p[1];
            if(!((a^b)&1)) break;
            emit(a>>1,b>>1);
            p += 2;
        }
    }
    for(; p!=end; ++p)
    {
        const size_t x = *p;
        if(!count) start = x>>1;
        count += (x&1) ? 1 : -1;
        if(!count) emit(start,x>>1);
    }
}

// Adjacent subrows of a long word usually have the same permutation,
// even when every crossing moved. Validate that permutation on each
// new row. A rejected trial has only touched unused output slots and
// leaves the input intact for the ordinary sort and winding scan.
class PairOrder
{
    unsigned char index[128];
    size_t count=0;

    template<class Span>
    bool Emit(const int* p,uint64_t line,Span* out) const
    {
        uint32_t invalid=0, last=0;
        for(size_t i=0;i<count;i+=2)
        {
            const uint32_t a=p[index[i]], b=p[index[i+1]];
            const uint32_t x=a>>1, z=b>>1;
            // Check signed keys are nonnegative, a >= last, z > x,
            // and opposite directions. No pair can nest or overlap.
            invalid|=a|b|(a-last)|(z-x-1)|((a^b^1u)<<31);
            if constexpr(std::is_same<Span,uint32_t>::value)
            {
                invalid|=uint32_t(z>65535)<<31;
                out[i/2]=x|(z<<16);
            }
            else out[i/2]={line+x,line+z};
            last=b;
        }
        return !(invalid>>31);
    }

public:
    template<class Span>
    bool Write(const int* p,size_t n,uint64_t line,Span* out)
    {
        if(n<10 || n>sizeof(index) || (n&1)) return false;
        if(count==n && Emit(p,line,out)) return true;
        count=0;
        size_t cost=0;
        for(size_t i=0;i<n;++i)
        {
            size_t j=i;
            while(j && p[index[j-1]]>p[i])
            {
                index[j]=index[j-1];
                --j;
            }
            index[j]=static_cast<unsigned char>(i);
            if((cost+=i-j)>4*n) return false;
        }
        count=n;
        return Emit(p,line,out);
    }
};

// Preserve every subrow and both endpoint coordinates. The index
// stores the first interval of each subrow and one final sentinel.
// Invalid coordinates are retried by the normal full-width scan.
inline bool ShortRows(int* values,const size_t* ends,int height,int way,std::vector<uint32_t>& rows)
{
    rows.clear();
    if(!values || !ends || height<1 || height>16384) return false;
    const size_t total=ends[height-1];
    if(total<1024 || total>262144 || total<size_t(height)*2) return false;
    try { rows.resize(size_t(height)+1+total/2); }
    catch(const std::bad_alloc&) { return false; }
#ifdef _MFC_VER
    catch(CMemoryException* e) { e->Delete(); return false; }
#endif
    size_t next=rows[0]=uint32_t(height+1);
    size_t at=0;
    uint32_t bad=0;
#ifndef VSFM_DISABLE_PAIR_ORDER
    PairOrder order;
#endif
    for(int y=0;y<height;++y)
    {
        int* p=values+at;
        const size_t n=ends[y]-at;
        at=ends[y];
        if(n>=2)
        {
#ifndef VSFM_DISABLE_PAIR_ORDER
            if(n>=10 && !way && order.Write(p,n,0,rows.data()+next))
                next+=n/2;
            else
#endif
            {
                auto emit=[&](size_t a,size_t b) {
                    if(b>a)
                    {
                        bad|=uint32_t(b);
                        rows[next++]=uint32_t(a)|(uint32_t(b)<<16);
                    }
                };
                if(n==2) ScanPair(p[0],p[1],way,emit);
                else
                {
                    SortEdges(p,n);
                    ScanSpans<true>(p,p+n,way,emit);
                }
            }
        }
        rows[y+1]=uint32_t(next);
    }
    if(bad>65535) { rows.clear(); return false; }
    rows.resize(next);
    return true;
}

// Group edge crossings by scanline before sorting. The input has a
// sentinel at index zero. Each real edge stores its row in 'next' and
// each row has its count. Scatter in path order so a horizontal text
// run rarely has to be reversed. The counts become exclusive row ends.
class EdgeRows
{
    std::unique_ptr<int[]> values;
    size_t capacity = 0;
public:
    template<class Edge>
    int* Group(Edge* edges, size_t end, size_t* rows, int height)
    {
        if(end<=1) return nullptr;
        const size_t n = end-1;
        if(n>capacity && n<=262144)
        {
            const size_t cap = (n+4095)&~size_t(4095);
            if(auto* p = new(std::nothrow) int[cap])
            {
                values.reset(p);
                capacity = cap;
            }
        }
        // Limit extra storage to 1 MiB per thread. Rebuild the usual
        // lists on a larger path or when scratch allocation fails.
        if(n>capacity)
        {
            std::fill_n(rows,height,0);
            for(size_t i=1; i<end; ++i)
            {
                auto& head = rows[edges[i].next];
                edges[i].next = int(head);
                head = i;
            }
            return nullptr;
        }
        size_t pos = 0;
        for(int y=0; y<height; ++y)
        {
            const size_t len = rows[y];
            rows[y] = pos;
            pos += len;
        }
        for(size_t i=1; i<end; ++i)
            values[rows[edges[i].next]++] = edges[i].posandflag;
        return values.get();
    }
};

// An animated blur, border or paint can recreate a word while leaving
// its transformed path untouched. Reuse only the fill spans, before any
// widening, subpixel placement, blur or colour work. Coordinates are
// relative to the box. Directed fills also need the winding after the
// mirror test and every per-figure reversal, including empty subpaths.
template<class Point, class Buffer>
class ScanMemo
{
    // A word can be repeated under many clips, on different workers.
    // Bound the whole table instead of keeping copies on every thread.
    enum : size_t {
        KeyLimit=64*1024,
#ifdef VSFM_DISABLE_SHARED_SCAN
        Slots=4, Recent=32, Total=2*1024*1024,
#else
        Slots=sizeof(void*)==8 ? 48 : 12, Recent=64,
        Total=sizeof(void*)==8 ? 8*1024*1024 : 2*1024*1024,
#endif
#ifdef VSFM_DISABLE_SCAN_LARGE
        Limit=512*1024
#else
        Limit=Total/4
#endif
    };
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
        int way = 0;
        std::vector<unsigned char> types; // n commands, then any per-figure reversals
        std::vector<Point> points;
        std::shared_ptr<const Buffer> spans;
        size_t Size() const
        {
            return types.capacity()+points.capacity()*sizeof(Point)+
                   spans->capacity()*sizeof(typename Buffer::value_type);
        }
    };
    using Handle = std::shared_ptr<const Entry>;
    std::mutex guard;
    Handle entries[Slots];
    Hint recent[Recent];
    size_t pos=0, count=0, used=0;

    static Hint Key(const Point* p, size_t n) { return {n,p[0],p[n/2],p[n-1]}; }

    // Called under guard. A sampled key is never sufficient. Compare all
    // controls, commands, closures and per-figure reversal flags.
    const Handle* match(const Hint& h, const unsigned char* types, const Point* points,
                        int way, const std::vector<unsigned char>* turned) const
    {
        const size_t n=h.n, flags=turned ? turned->size() : 0;
        for(size_t i=0; i<count; ++i)
        {
            const auto& e=*entries[i];
            if(h==e.hint && way==e.way && e.types.size()==n+flags &&
               !memcmp(points,e.points.data(),n*sizeof(Point)) && !memcmp(types,e.types.data(),n) &&
               (!flags || !memcmp(turned->data(),e.types.data()+n,flags))) return entries+i;
        }
        return nullptr;
    }

public:
    std::shared_ptr<const Buffer> Find(const unsigned char* types, const Point* points, size_t n,
              bool& admit, int way = 0, const std::vector<unsigned char>* turned = nullptr)
    {
        admit=false;
        if(n<3 || n>KeyLimit/(sizeof(Point)+1)) return {};
        const size_t flags = turned ? turned->size() : 0;
        if(flags > KeyLimit - n*(sizeof(Point)+1)) return {};
        const auto h=Key(points,n);
        std::lock_guard<std::mutex> lock(guard);
        // The spans outlive eviction without pinning their path keys.
        if(const auto* hit=match(h,types,points,way,turned)) return (*hit)->spans;
        for(const auto& r : recent)
            if(h==r) { admit=true; break; }
        recent[pos]=h;
        pos=(pos+1)%Recent;
        return {};
    }

    void Keep(const unsigned char* types, const Point* points, size_t n, const Buffer& spans,
              int way = 0, const std::vector<unsigned char>* turned = nullptr)
    {
        const size_t flags = turned ? turned->size() : 0;
        if(n<3 || n>KeyLimit/(sizeof(Point)+1) || flags>KeyLimit-n*(sizeof(Point)+1) ||
           spans.size()<64 || spans.size()>(Limit-KeyLimit)/sizeof(typename Buffer::value_type)) return;
        try
        {
            // Allocate, copy and release evicted data outside the lock.
            auto e=std::make_shared<Entry>();
            e->hint=Key(points,n);
            e->way=way;
            e->types.resize(n+flags);
            memcpy(e->types.data(),types,n);
            if(flags) memcpy(e->types.data()+n,turned->data(),flags);
            e->points.assign(points,points+n);
            e->spans=std::make_shared<Buffer>(spans);
            const size_t bytes=e->Size();
            if(bytes>Limit) return;
            Handle retired[Slots];
            std::lock_guard<std::mutex> lock(guard);
            // Several workers can have finished scanning the same path.
            if(match(e->hint,types,points,way,turned)) return;
            while(count && (count==Slots || used+bytes>Total))
            {
                used-=entries[--count]->Size();
                retired[count]=std::move(entries[count]);
            }
            std::move_backward(entries,entries+count,entries+count+1);
            entries[0]=std::move(e);
            used+=bytes;
            ++count;
        }
        catch(const std::bad_alloc&) {} // The uncached spans are ready.
#ifdef _MFC_VER
        catch(CMemoryException* e) { e->Delete(); }
#endif
    }
};
}
