#pragma once

#include <algorithm>
#include <cassert>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <new>
#include <type_traits>
#include "ScanMemo.h"
#ifdef __wasm_simd128__
#include <wasm_simd128.h>
#endif

namespace vsfm {
// A line crosses successive subrows at a fixed, already quantized
// slope. Retain the first sample and the step, count the crossings
// at row boundaries, then write them into contiguous buckets. The
// normal linked lists are still available if the contour fragments.
class ScanRuns
{
    struct Run
    {
        int64_t x, dx;
        int first, endFlag;
        int end() const { return endFlag>>1; }
        int flag() const { return endFlag&1; }
    };
    enum : size_t { MaxLines=8192, MaxSamples=262144 };
    std::unique_ptr<Run[]> lines;
    size_t lineCap=0, count=0, total=0;
    int height=0;
    const void* owner=nullptr;

    // The original edge allocation is idle when every line was saved.
    // Start an array of integers in that storage without aliasing the
    // two fields of an Edge. Restore the Edge array before reuse.
    template<class Edge,class Value=int>
    class Samples
    {
        static_assert(std::is_trivial<Edge>::value && std::is_trivial<Value>::value &&
                      sizeof(Edge)>=sizeof(int) && alignof(Edge)>=alignof(Value),"edge storage");
        Edge*& edges;
        void* storage;
        size_t capacity;
    public:
        Value* values;
        Samples(Edge*& block, size_t cap, size_t n)
            : edges(block), storage(block), capacity(cap)
        {
            assert(block && cap*sizeof(Edge)>=n*sizeof(Value));
            values=::new(storage) Value[n];
        }
        Samples(const Samples&)=delete;
        Samples& operator=(const Samples&)=delete;
        ~Samples() { edges=::new(storage) Edge[capacity]; }
    };

    bool grow()
    {
        if(lineCap>=MaxLines) return false;
        const size_t cap=lineCap ? lineCap*2 : 128;
        try
        {
            std::unique_ptr<Run[]> fresh(new Run[cap]);
            if(count) std::copy_n(lines.get(),count,fresh.get());
            lines.swap(fresh);
            lineCap=cap;
            return true;
        }
        catch(const std::bad_alloc&) { return false; }
#ifdef _MFC_VER
        catch(CMemoryException* e) { e->Delete(); return false; }
#endif
    }

    // The caller still enforces the edge work limit and reserves the
    // original edge storage as it goes. No allocation is needed here.
    template<class Edge>
    void replay(Edge* out, size_t* heads)
    {
        std::fill_n(heads,height,size_t(0));
        size_t next=1;
        for(size_t i=0; i<count; ++i)
        {
            const Run& s=lines[i];
            int64_t x=s.x;
            for(int y=s.first; y<s.end(); ++y)
            {
                out[next].posandflag=int(x>>16)*2+s.flag();
#ifdef __EMSCRIPTEN__
                // EdgeRows::Group expects a row number and its count.
                out[next++].next=y;
                ++heads[y];
#else
                out[next].next=int(heads[y]);
                heads[y]=next++;
#endif
                x+=s.dx;
            }
        }
        owner=nullptr;
    }

    // Two complete monotone sides in path order, possibly starting in
    // the middle of either one. Work on the very same fixed-point runs
    // made by _EvaluateLine, including the curve tessellation and turns.
    // Validate before writing a span. The two walks visit disjoint runs
    // (opposite flags); matching the joint sample count proves coverage.
    template<class Buffer>
    bool paired(Buffer& dst,int way) const
    {
        if(count<2 || count>2048 || total%2 || total>2*size_t(height)) return false;
        size_t start[2]={count,count};
        int first[2]={height,height};
        for(size_t j=0;j<count;++j)
        {
            const Run& r=lines[j];
            const int s=r.flag();
            if(r.first<first[s]) { first[s]=r.first; start[s]=j; }
        }
        if(first[0]!=first[1] || first[0]==height) return false;
        const int stop=first[0]+int(total/2);
        if(stop>height) return false;
        auto next=[&](size_t i,bool reverse) {
            if(reverse) return i ? i-1 : count-1;
            return i+1==count ? 0 : i+1;
        };
        bool reverse[2];
        for(int side=0;side<2;++side)
        {
            size_t i=start[side];
            const Run& adjacent=lines[next(i,false)];
            reverse[side]=adjacent.flag()!=side || adjacent.first!=lines[i].end();
            for(int y=first[side];y<stop;)
            {
                const Run& r=lines[i];
                if(r.first!=y || r.flag()!=side || r.end()>stop) return false;
                y=r.end();
                i=next(i,reverse[side]);
            }
        }
        size_t u=start[0], v=start[1];
        int64_t a=lines[u].x, b=lines[v].x;
        uint64_t row=(uint64_t(first[0])<<32)+0x4000000040000000ull;
        for(int y=first[0];y<stop;)
        {
            const Run& left=lines[u];
            const Run& right=lines[v];
            const int end=(std::min)(left.end(),right.end());
            const int64_t da=left.dx, db=right.dx;
            for(;y<end;++y)
            {
                ScanPair(int(a>>16)*2,int(b>>16)*2+1,way,[&](size_t l,size_t r) {
                    if(r>l) dst.emplace_back(row+l,row+r);
                });
                a+=da; b+=db;
                row+=uint64_t(1)<<32;
            }
            if(y==left.end()) { u=next(u,reverse[0]); a=lines[u].x; }
            if(y==right.end()) { v=next(v,reverse[1]); b=lines[v].x; }
        }
        return true;
    }

#if (defined(__wasm_simd128__) || defined(_M_X64) || defined(VSFM_TEST_CHAIN_ROWS)) && !defined(VSFM_DISABLE_CHAIN_ROWS)
    static bool CheckedPairs(const uint16_t* p,size_t n,uint32_t* dst)
    {
        if(n&1) return false;
#ifdef __wasm_simd128__
        if(n>=8)
        {
            v128_t invalid=wasm_i32x4_splat(0);
            // Even lanes start a pair and may equal the previous
            // endpoint. Odd lanes must increase by >= 2 and change
            // direction. An ambiguous one-unit gap uses the scalar
            // winding scan instead. All keys are in [0,32767].
            const auto inspect=[&](size_t j,v128_t v,v128_t prior){
                const auto step=wasm_i16x8_sub(v,prior);
                const auto odd=wasm_i32x4_splat(INT32_MIN);
                const auto moved=wasm_i16x8_sub_sat(step,wasm_i32x4_splat(2<<16));
                const auto same=wasm_v128_andnot(odd,wasm_i16x8_shl(step,15));
                invalid=wasm_v128_or(invalid,wasm_v128_or(moved,same));
                wasm_v128_store(dst+j/2,wasm_u16x8_shr(v,1));
            };
            auto v=wasm_v128_load(p);
            inspect(0,v,wasm_i16x8_shuffle(wasm_i32x4_splat(0),v,7,8,9,10,11,12,13,14));
            for(size_t j=8;j+8<n;j+=8)
                inspect(j,wasm_v128_load(p+j),wasm_v128_load(p+j-1));
            // The final vector overlaps earlier pairs when required.
            // First and last loads both stay inside this subrow.
            if(n>8) inspect(n-8,wasm_v128_load(p+n-8),wasm_v128_load(p+n-9));
            return !wasm_i16x8_bitmask(invalid);
        }
#endif
        uint32_t last=0,invalid=0;
        for(size_t i=0;i<n;i+=2)
        {
            const uint32_t a=p[i], b=p[i+1];
            invalid|=(a-last)|((b>>1)-(a>>1)-1)|((a^b^1u)<<31);
            dst[i/2]=(a>>1)|((b>>1)<<16); last=b;
        }
        return !(invalid>>31);
    }

    // Contiguous runs of one direction form a strictly y-monotone
    // chain. Sort only at chain starts, and scatter in that global
    // order. Crossings can invalidate the guess on any subrow; verify
    // every pair before accepting and sort the original keys on failure.
    template<bool Full,class Edge,class Buffer>
    bool ChainRows(Edge*& out,size_t capacity,size_t* heads,std::vector<uint32_t>* rows,Buffer& dst)
    {
        constexpr int Limit=384, Crossings=128;
        if(height>8192 || total<2048 || total<3*size_t(height)) return false;
        struct Chain { uint16_t first,end,at,until,next; };
        Chain chains[Limit+1];
        chains[0].next=0;
        uint16_t active[Crossings+1];
        active[0]=0;
        int num=0;
        Samples<Edge,uint16_t> space(out,capacity,total+height);
        uint16_t* values=space.values;
        uint16_t* starts=values+total;
        std::fill_n(starts,height,uint16_t(0));
        const Run* line=lines.get();
        for(size_t i=0;i<count;)
        {
            const size_t begin=i;
            const int flag=line[i].flag();
            for(;;)
            {
                const Run& r=line[i];
                const int steps=r.end()-r.first-1;
                // A linear run lies between its endpoints. Validate
                // the original 16.16 samples before narrowing the key
                // to positive signed 16 bits, direction included.
                if(uint64_t(r.x)>INT32_C(0x3fffffff) ||
                   (steps && (r.dx<INT32_MIN || r.dx>INT32_MAX ||
                    uint64_t(r.x+steps*r.dx)>INT32_C(0x3fffffff)))) return false;
                if(++i==count || line[i].flag()!=flag ||
                   (flag ? line[i-1].end()!=line[i].first : line[i].end()!=line[i-1].first)) break;
            }
            if(num==Limit) return false;
            const size_t at=flag ? begin : i-1, last=flag ? i-1 : begin;
            auto& head=starts[line[at].first];
            chains[++num]={uint16_t(begin),uint16_t(i),uint16_t(at),uint16_t(line[last].end()),head};
            head=uint16_t(num);
        }
        // Rounded endpoints at the top of a loop can coincide. One
        // subrow of lookahead generally separates them. This orders
        // the scatter only, never the samples used to fill a pixel.
        auto sample=[&](Chain& c,int y){
            y+=c.until>y+1;
            while(line[c.at].end()<=y) c.at+=line[c.at].flag() ? 1 : -1;
            const auto& p=line[c.at];
            return uint32_t(p.x)+uint32_t(y-p.first)*uint32_t(p.dx);
        };
        int live=0;
        for(int y=0;y<height;++y)
        {
            if(!starts[y]) continue;
            int kept=0;
            for(int j=1;j<=live;++j)
                if(chains[active[j]].until>y) active[++kept]=active[j];
            live=kept;
            for(uint16_t id=starts[y];id;)
            {
                if(live==Crossings) return false;
                auto& c=chains[id];
                const auto following=c.next;
                const uint32_t key=sample(c,y);
                int j=live;
                while(j)
                {
                    if(sample(chains[active[j]],y)<=key) break;
                    active[j+1]=active[j];
                    --j;
                }
                auto& link=chains[active[j]].next;
                c.next=link; link=id;
                active[j+1]=id; ++live;
                id=following;
            }
        }
        try
        {
            if constexpr(Full) dst.resize(total/2);
            else rows->resize(size_t(height)+1+total/2);
        }
        catch(const std::bad_alloc&) { return false; }
#ifdef _MFC_VER
        catch(CMemoryException* e) { e->Delete(); return false; }
#endif
        // The original row deltas and every run remain intact until
        // all checks and the optional allocation have succeeded.
        for(size_t y=0,n=0,offset=0;y<size_t(height);++y)
        {
            n+=heads[y]; heads[y]=offset; offset+=n;
        }
        for(int id=chains[0].next;id;id=chains[id].next)
        {
            const auto& c=chains[id];
            for(int i=c.first;i<c.end;++i)
            {
                const Run& r=line[i];
                const uint32_t dx=uint32_t(r.dx);
                uint32_t x=uint32_t(r.x);
                const int last=r.end(), flag=r.flag();
                for(int y=r.first;y<last;++y)
                {
                    values[heads[y]++]=uint16_t(((x>>16)<<1)|flag);
                    x+=dx;
                }
            }
        }
        size_t at=0, next=0;
        if constexpr(!Full) next=(*rows)[0]=uint32_t(height+1);
        uint32_t pairs[Crossings/2];
        // At most one crossing per active chain and subrow. Each
        // emitted interval consumes at least two crossings.
        int temp[Crossings];
        for(int y=0;y<height;++y)
        {
            const auto* p=values+at;
            const size_t n=heads[y]-at;
            at=heads[y];
            if(n>=2)
            {
                const uint64_t row=(uint64_t(y)<<32)+0x4000000040000000ull;
                if(CheckedPairs(p,n,Full ? pairs : rows->data()+next))
                {
                    if constexpr(Full)
                        for(size_t j=0;j<n/2;++j)
                            dst[next+j]={row+(pairs[j]&65535u),row+(pairs[j]>>16)};
                    next+=n/2;
                }
                else
                {
                    for(size_t j=0;j<n;++j)temp[j]=p[j];
                    SortEdges(temp,n);
                    ScanSpans<true>(temp,temp+n,0,[&](size_t a,size_t b){
                        if(b<=a) return;
                        if constexpr(Full) dst[next++]={row+a,row+b};
                        else (*rows)[next++]=uint32_t(a)|(uint32_t(b)<<16);
                    });
                }
            }
            if constexpr(!Full) (*rows)[y+1]=uint32_t(next);
        }
        if constexpr(Full) dst.resize(next);
        else rows->resize(next);
        return true;
    }

#endif

public:
    // One scratch area per worker. Another rasterizer on the same
    // thread uses the linked path if this area is already in use.
    class Scope
    {
        ScanRuns* scan=nullptr;
    public:
        Scope(ScanRuns& pool, const void* rasterizer, size_t points, int rows)
        {
            if(pool.owner || rows<128 || rows>65536 || points<9 || points>8192) return;
            pool.owner=rasterizer;
            pool.height=rows;
            pool.count=pool.total=0;
            scan=&pool;
        }
        Scope(const Scope&)=delete;
        Scope& operator=(const Scope&)=delete;
        ~Scope()
        {
            if(!scan) return;
            scan->owner=nullptr;
            // Retain at most 96 KiB of lines per worker.
            if(scan->lineCap>4096) {scan->lines.reset();scan->lineCap=0;}
        }
    };

    template<class Edge>
    bool Add(const void* token, Edge* out, size_t* heads, int first, int stop,
             int flag, int64_t x, int64_t dx)
    {
        if(!owner || owner!=token) return false;
        if(first<0 || stop>height || stop<=first || unsigned(flag)>1 ||
           total+size_t(stop-first)>MaxSamples || (count==lineCap && !grow()))
        {
            replay(out,heads);
            return false;
        }
        lines[count++]={x+32768,dx,first,stop*2+flag};
        total+=size_t(stop-first);
        // Deltas in unsigned words add modulo 2^N. The prefix sum is
        // always in [0, MaxSamples]. Omit the closing event at height.
        ++heads[first];
        if(stop<height) --heads[stop];
        return true;
    }

    template<class Edge,class Buffer>
    bool Draw(const void* token, Edge*& out, size_t capacity, size_t* heads, Buffer& dst, int way,
              std::vector<uint32_t>* compact=nullptr)
    {
        if(!owner || owner!=token) return false;
        if(total<1024 || total<4*count || !dst.empty() || (!compact && dst.capacity()<total/2))
        {
            replay(out,heads);
            return false;
        }
#if !defined(VSFM_DISABLE_RUN_PAIRS) && !defined(VSFM_DISABLE_SCAN_PAIR)
        if(!compact && paired(dst,way))
        {
            owner=nullptr;
            return true;
        }
#endif
#ifdef __EMSCRIPTEN__
        // Reuse the native bucket writer on dense long paths. It borrows
        // the edge allocation until all sorted spans have been emitted.
        if(way || (!compact && (total<10000 || total<size_t(height)*10)))
        {
            replay(out,heads);
            return false;
        }
#endif
#if (defined(__wasm_simd128__) || defined(_M_X64) || defined(VSFM_TEST_CHAIN_ROWS)) && !defined(VSFM_DISABLE_CHAIN_ROWS)
#ifdef _M_X64
        // Native outlines may feed widening, directional contours or
        // sharing. Preserve their full 64-bit coordinates and row bias.
        if(!compact && !way && ChainRows<true>(out,capacity,heads,nullptr,dst))
        {
            owner=nullptr;
            return true;
        }
#endif
        if(compact && !way && ChainRows<false>(out,capacity,heads,compact,dst))
        {
            owner=nullptr;
            return true;
        }
#endif
        Samples<Edge> space(out,capacity,total);
        int* values=space.values;
        for(size_t y=0, active=0, offset=0; y<size_t(height); ++y)
        {
            active+=heads[y];
            heads[y]=offset;
            offset+=active;
        }
        for(size_t i=0; i<count; ++i)
        {
            const Run& s=lines[i];
            int64_t x=s.x;
            const int end=s.end(), flag=s.flag();
            const int64_t dx=s.dx;
            for(int y=s.first; y<end; ++y)
            {
                values[heads[y]++]=int(x>>16)*2+flag;
                x+=dx;
            }
        }

        if(compact)
        {
            if(ShortRows(values,heads,height,way,*compact))
            {
                owner=nullptr;
                return true;
            }
            dst.reserve(total/2);
        }
#ifndef VSFM_DISABLE_PAIR_ORDER
        PairOrder order;
        const bool dense=!way && total>=10000 && total>=size_t(height)*10;
        size_t written=0;
        if(dense) dst.resize(total/2);
#endif
        size_t start=0;
        for(int y=0; y<height; ++y)
        {
            int* p=values+start;
            const size_t n=heads[y]-start;
            start=heads[y];
            if(n<2) continue;
            const uint64_t row=(uint64_t(y)<<32)+0x4000000040000000ull;
#ifndef VSFM_DISABLE_PAIR_ORDER
            if(dense)
            {
                if(order.Write(p,n,row,dst.data()+written))
                    written+=n/2;
                else
                {
                    SortEdges(p,n);
                    ScanSpans<true>(p,p+n,0,[&](size_t a,size_t b) {
                        dst[written]={row+a,row+b};
                        written+=b>a;
                    });
                }
                continue;
            }
#endif
            auto emit=[&](size_t a,size_t b) { if(b>a) dst.emplace_back(row+a,row+b); };
#if !defined(VSFM_DISABLE_SCAN_PAIR) && !defined(VSFM_DISABLE_SCAN_FEW)
            if(ScanFew(p,n,way,emit)) continue;
#elif !defined(VSFM_DISABLE_SCAN_PAIR)
            if(n==2)
            {
                ScanPair(p[0],p[1],way,emit);
                continue;
            }
#endif
            SortEdges(p,n);
#if !defined(VSFM_DISABLE_SCAN_PAIR) && !defined(VSFM_DISABLE_SCAN_PREFIX)
            ScanSpans<true>(p,p+n,way,emit);
#else
            ScanSpans<false>(p,p+n,way,emit);
#endif
        }
#ifndef VSFM_DISABLE_PAIR_ORDER
        if(dense) dst.resize(written);
#endif
        assert(start==total);
        owner=nullptr;
        return true;
    }
};
}
