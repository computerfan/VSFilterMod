#pragma once
#include <algorithm>
#include <atomic>
#include <cstdint>
#include <cstring>
#include <memory>
#include <new>
#include <vector>
#ifdef _MSC_VER
#include <intrin.h>
#endif

namespace vsfm {
// Horizontal translations of a fixed, unfiltered body. A subrow contributes
// the length of [a+dx,b+dx) intersected with each 8-sample pixel. For
// dx=0..7 only the pixels touched by either endpoint can change. Keep their
// actual rounded bytes, never a reconstruction of a previous coverage value.
// The prior complete pair supplies the rest. No surface pointer is retained.
class BodyPhases
{
    static constexpr unsigned Limit=768*1024;
    inline static std::atomic<unsigned> used{0};
    const unsigned charge;
    const int narrow, height, sub, count;
    std::unique_ptr<uint16_t[]> data;
    uint64_t mask[8]={};
    int pitch[8]={};

    BodyPhases(unsigned bytes, int w, int h, int dy, int n)
        : charge(bytes), narrow(w), height(h), sub(dy), count(n) {}

    // The endpoint test also works on the compact subrow index.
    static int Mark(const std::vector<uint32_t>& src,int w,int h,int dy,uint16_t* out)
    {
        const int last=int(src[0])-1;
        int n=0;
        unsigned at=src[0];
        for(int y=0;y<h;++y)
        {
            uint32_t bits[64]={};
            auto mark=[&](unsigned x) { bits[x>>5]|=1u<<(x&31); };
            const unsigned stop=src[(std::min)(last,8*(y+1)-dy)];
            for(;at<stop;++at)
            {
                const unsigned pair=src[at], a=pair&65535, b=pair>>16;
                mark(a>>3); mark((a+7)>>3);
                mark(b>>3); mark((b+7)>>3);
            }
            for(int k=0;k<(w+31)/32;++k)
            {
                unsigned set=bits[k];
                if(!out)
                {
#ifdef _MSC_VER
                    n+=__popcnt(set);
#else
                    n+=__builtin_popcount(set);
#endif
                    continue;
                }
                while(set)
                {
#ifdef _MSC_VER
                    unsigned long i;
                    _BitScanForward(&i,set);
#else
                    const int i=__builtin_ctz(set);
#endif
                    out[h+n++]=uint16_t(32*k+i);
                    set&=set-1;
                }
            }
            if(n>65535 || n*10>int(Limit/2)) return 0;
            if(out) out[y]=uint16_t(n);
        }
        return at==src.size() ? n : 0;
    }

public:
    // Exact inverse of ExpandTextRows. The wider placement's last column
    // remains empty. Refuse malformed spans before releasing the source.
    template<class Buffer>
    static bool Compact(const Buffer& src,int w,int lines,std::vector<uint32_t>& out)
    {
        if(!out.empty() || w<64 || w>2048 || lines<=0 || lines>16384 ||
           src.size()<4096 || src.size()>262144) return false;
        std::vector<uint32_t> rows;
        try { rows.resize(lines+1+src.size()); }
        catch(const std::bad_alloc&) { return false; }
        unsigned at=rows[0]=unsigned(lines)+1;
        int next=1;
        for(const auto& s:src)
        {
            const unsigned y=uint32_t(s.first>>32)-0x40000000u;
            const unsigned a=uint32_t(s.first)-0x40000000u;
            const unsigned b=uint32_t(s.second)-0x40000000u;
            if(y>=unsigned(lines) || y+1<unsigned(next) || (s.first>>32)!=(s.second>>32) ||
               a>=b || b>8u*w-8) return false;
            while(unsigned(next)<=y) rows[next++]=at;
            if(at>rows[y] && (rows[at-1]>>16)>a) return false;
            rows[at++]=a|(b<<16);
        }
        while(next<=lines) rows[next++]=at;
        out.swap(rows);
        return true;
    }
    ~BodyPhases() { used.fetch_sub(charge,std::memory_order_relaxed); }
    // Only accept the proven table just produced by Compact(). The plan
    // and retained subrows together must fit inside the old span payload.
    static std::unique_ptr<BodyPhases> Build(const std::vector<uint32_t>& src,int w,int h,int dy)
    {
        if(w<64 || w>2048 || h<16 || h>2048 || unsigned(dy)>7 ||
           src.empty() || !src[0] || src[0]>=src.size() || src[0]-1+dy>8u*h) return {};
        const int n=Mark(src,w,h,dy,nullptr);
        if(!n || 6*n>w*h) return {};
        const unsigned bytes=sizeof(BodyPhases)+64+2u*h+10u*n;
        if(bytes+4*src.capacity()>16*(src.size()-src[0])) return {};
        if(used.fetch_add(bytes,std::memory_order_relaxed)<=Limit-bytes)
        {
            std::unique_ptr<BodyPhases> result(new(std::nothrow) BodyPhases(bytes,w,h,dy,n));
            if(result)
            {
                result->data.reset(new(std::nothrow) uint16_t[h+5*n]);
                if(!result->data || Mark(src,w,h,dy,result->data.get())!=n) return {};
                return result;
            }
        }
        used.fetch_sub(bytes,std::memory_order_relaxed);
        return {};
    }

    // A gap has no endpoint at any phase, so every sample in it
    // has the current depth. Initialize both bytes, including margins.
    static void Flat(uint8_t* dst,int n,uint64_t depth)
    {
        if(!depth) { std::memset(dst,0,2*n); return; }
        const uint64_t four=((depth*255+4)>>3)*0x0001000100010001ull;
        for(;n>=4;n-=4,dst+=8) std::memcpy(dst,&four,8);
        for(;n;n--,dst+=2) { dst[0]=uint8_t(four); dst[1]=0; }
    }

    // Make all eight horizontal phases from the signed endpoint counts.
    // Compact proved disjoint spans in each of at most eight subrows.
    // Consequently each subpixel count is in [0,8] and each sum in [0,64].
    template<class NewId>
    uint64_t Prime(const std::vector<uint32_t>& rows,int width,NewId next,
                   uint8_t* dst,int phase,int w,int h)
    {
        if(mask[0] || !dst || width<=0 || width>16376 || ((width+7)>>3)+1!=narrow ||
           h!=height || unsigned(phase)>63 || phase/8!=sub ||
           ((width+(phase&7)+7)>>3)+1!=w) return 0;
        constexpr uint64_t ones=0x0101010101010101ull, bias=8*ones;
        constexpr uint64_t ramp=0x0807060504030201ull;
        const int last=int(rows[0])-1;
        unsigned at=rows[0];
        const auto* index=data.get()+height;
        auto* values=reinterpret_cast<uint8_t*>(data.get()+height+count);
        // Little-endian WebAssembly. Bias each event by 8 to represent
        // negative endpoint sums without borrowing from adjacent bytes.
        uint64_t events[2048];
        auto* bytes=reinterpret_cast<unsigned char*>(events);
        std::memset(bytes,8,sizeof(events));
        for(int y=0,i=0;y<height;++y)
        {
            const unsigned stop=rows[(std::min)(last,8*(y+1)-sub)];
            for(;at<stop;++at)
            {
                const unsigned pair=rows[at];
                ++bytes[pair&65535];
                --bytes[pair>>16];
            }
            uint64_t active=0,tail=0;
            int lastX=-1;
            for(int end=data[y];i<end;++i)
            {
                const int x=index[i];
                // If there is a gap, the column to our left is constant.
                if(x!=lastX+1)
                {
                    Flat(dst+2*(lastX+1),x-lastX-1,active);
                    tail=active*0x0001020304050607ull;
                }
                // In base 256, multiplying by [1,2,...,8] computes two
                // prefix sums. Byte j contains the area through sample j.
                // The final coefficients fit in bytes, so arithmetic mod
                // 2^64 gives the exact result, including negative events.
                const uint64_t q=(events[x]-bias+active)*ramp;
                events[x]=bias;
                const uint64_t v=q+tail;
                active=(q>>56)-((q>>48)&255);
                tail=(q>>56)*ones-q;
                lastX=x;
                // round(v*255/64) = 4*v - (v>32), independently per byte.
                const uint64_t a=4*v-(((v+95*ones)>>7)&ones);
                for(int dx=0;dx<8;++dx)
                    values[i+dx*count]=uint8_t(a>>(56-8*dx));
                dst[2*x]=uint8_t(a>>(56-8*(phase&7)));
                dst[2*x+1]=0;
            }
            std::memset(dst+2*(lastX+1),0,2*(w-lastX-1));
            dst+=2*w;
        }
        for(int dx=0;dx<8;++dx)
        {
            pitch[dx]=((width+dx+7)>>3)+1;
            mask[dx]=next();
        }
        return mask[phase&7];
    }

    void Keep(int phase,int w,int h,const uint8_t* src,uint64_t id)
    {
        if(phase/8!=sub || !id || (w!=narrow && w!=narrow+1) || h!=height) return;
        const int dx=phase&7;
        const auto* index=data.get()+height;
        auto* values=reinterpret_cast<uint8_t*>(data.get()+height+count)+dx*count;
        for(int y=0,i=0;y<height;++y,src+=2*w)
            for(int end=data[y];i<end;++i)
                values[i]=src[2*index[i]];
        pitch[dx]=w;
        mask[dx]=id;
    }

    bool Ready(uint64_t id,int oldWidth,int h,int phase,int w) const
    {
        if(!id || h!=height || phase/8!=sub || !mask[phase&7] || pitch[phase&7]!=w) return false;
        for(int i=0;i<8;++i) if(mask[i]==id) return pitch[i]==oldWidth;
        return false;
    }

    // The caller has proved exclusive ownership, size and phase identity.
    uint64_t Apply(uint8_t* dst,int oldWidth,int phase,int w) const
    {
        if(w>oldWidth)
        {
            for(int y=height;y--;)
            {
                auto* row=dst+2*w*y;
                std::memmove(row,dst+2*oldWidth*y,2*oldWidth);
                row[2*oldWidth]=row[2*oldWidth+1]=0;
            }
        }
        else if(w<oldWidth)
            for(int y=1;y<height;++y)
                std::memmove(dst+2*w*y,dst+2*oldWidth*y,2*w);
        const auto* index=data.get()+height;
        const auto* values=reinterpret_cast<const uint8_t*>(index+count)+(phase&7)*count;
        for(int y=0,i=0;y<height;++y,dst+=2*w)
            for(int end=data[y];i<end;++i)
                dst[2*index[i]]=values[i];
        return mask[phase&7];
    }
};
}
