#pragma once
#if defined(__EMSCRIPTEN__) && defined(__wasm_simd128__) && defined(_VSMOD) && \
    defined(VMOD_ACCEL) && !defined(VSFM_DISABLE_TEXT_MASK)
#define VSFM_WEB_TEXT_MASK
#if !defined(VSFM_DISABLE_SHORT_ROWS) && !defined(VSFM_DISABLE_BODY_COVERAGE)
#define VSFM_WEB_SHORT_ROWS
#endif
#endif

#if defined(VSFM_WEB_TEXT_MASK) || defined(VSFM_TEST_TEXT_MASK)
#include <cstddef>
#include <cstdint>
#if (defined(VSFM_WEB_SHORT_ROWS) && !defined(VSFM_DISABLE_ROW_ATLAS)) || defined(VSFM_TEST_ROW_ATLAS)
#define VSFM_WEB_ROW_ATLAS
#include <new>
#include <vector>
#include "BodyCoverage.h"
#endif
namespace vsfm {
// One record per unique word in the frame's ordinary solid-body list.
// Only a full paint can write a record. Slots keep the allocation at
// its normal two-byte capacity. Until replay the first half is R8.
class WebTextMask
{
public:
    struct Slot
    {
        const void* owner;
        unsigned char* pixels;
        int w,h;
#ifdef VSFM_WEB_ROW_ATLAS
        const uint32_t* rows=nullptr;
        unsigned dx=0,dy=0;
        bool direct=false;
#endif
    };
    inline static thread_local Slot* target=nullptr;
    inline static thread_local WebTextMask* display=nullptr;

private:
    Slot slots[128];
    int count=0;

    Slot* Select(const void* owner)
    {
        for(int i=0;i<count;++i) if(slots[i].owner==owner) return slots+i;
        return nullptr;
    }

public:
    template<class Bodies> void Plan(const Bodies& bodies)
    {
        if(display || bodies.size()>128) return;
        for(const auto& b:bodies)
        {
            if(!b.word) continue;
            // A second placement could need a different phase. Refuse
            // the whole compact batch before any worker can claim it.
            if(Select(b.word)) { count=0; return; }
            slots[count++]={b.word,nullptr,0,0};
        }
    }

#ifdef VSFM_WEB_ROW_ATLAS
    // Keep the compact rows in the unused second half of the private
    // overlay. Neither a later vector resize nor a failed atlas can
    // invalidate them. Only the main thread reads after Publish().
    static bool Delay(Slot& s,unsigned char* pixels,int w,int h,
                      const std::vector<uint32_t>& rows,unsigned dx,unsigned dy)
    {
        if(!s.direct || !pixels || w<512 || w>2048 || h<48 || h>1024 ||
           dx>7 || dy>7 || rows.empty()) return false;
        const size_t bytes=size_t(w)*h, cut=(bytes+3)&~size_t(3);
        if(bytes<96*1024 || bytes>1536*1024 || rows.size()>(2*bytes-cut)/4 ||
           uintptr_t(pixels+cut)%alignof(uint32_t)) return false;
        const size_t first=rows[0];
        if(first<2 || first>rows.size() || first-1+dy>8u*h || rows[first-1]!=rows.size() ||
           4*(rows.size()-first+4*h)>bytes*3/4) return false;
        // Checked compact scan output is ordered by x on each subrow.
        // Verify the last endpoint against this particular placement.
        for(size_t j=1;j<first;++j)
        {
            const size_t end=rows[j];
            if(end<rows[j-1] || end>rows.size() ||
               (end>rows[j-1] && (rows[end-1]>>16)>unsigned(w)*8-dx)) return false;
        }
        auto* copy=::new(static_cast<void*>(pixels+cut)) uint32_t[rows.size()];
        std::memcpy(copy,rows.data(),4*rows.size());
        s.rows=copy; s.dx=dx; s.dy=dy;
        return true;
    }

    static void Resolve(Slot& s)
    {
        if(!s.rows) return;
        // Delay checked dimensions, offsets and maximum x before publishing.
        ShortBody(s.pixels,s.w,s.h,s.rows,s.dx,s.dy);
        s.rows=nullptr;
    }

    // A single workgroup resolves a full output row. All workgroups use
    // distinct, four-byte aligned views following the immutable upload.
    // Gaussian and row packets never share a scratch range or job flag.
    class RowAtlas
    {
        struct Job {
            const uint32_t* rows;
            int w,h,dx,dy,piece,offset;
        };
        Job jobs[16];
        int count=0, table=0, words=0, output=0;
    public:
        template<class Piece>
        bool Add(const Slot& s,const Piece& p,int i)
        {
            const int pitch=(s.w+3)/4;
            if(count==16 || table+s.h>2048 || output+pitch*s.h>384*1024 ||
               2*p.w<s.w || 2*p.h<s.h) return false;
            jobs[count++]={s.rows,s.w,s.h,int(s.dx),int(s.dy),i,p.offset/2};
            words+=2+int(s.rows[s.rows[0]-1]-s.rows[0]);
            table+=s.h;
            output+=pitch*s.h;
            return true;
        }

        template<class Word>
        bool Pack(Word* frame,int limit,int first,int records) const
        {
            if(!count) return true;
            const int end=int(frame[0])+words+table*4+1;
            if(end>limit) return false;
            int pos=int(frame[0]), desc=pos+words, dst=end;
            for(int i=0;i<count;++i)
            {
                const auto& j=jobs[i];
                const int pitch=(j.w+3)/4;
                auto* op=frame+records+8*(j.piece-first);
                op[4]=0xc0000000u|unsigned(pos);
                frame[pos++]=4*(dst+(j.offset/j.w)*pitch)+j.offset%j.w;
                frame[pos++]=4*pitch;
                const auto* index=j.rows;
                const int height=int(index[0])-1;
                const unsigned base=index[0], n=index[height]-base;
                std::memcpy(frame+pos,index+base,n*sizeof(uint32_t));
                unsigned at=pos;
                for(int y=0;y<j.h;++y)
                {
                    const int row=(std::min)(height,(y+1)*8-j.dy);
                    frame[desc++]=at;
                    at=pos+(index[row]-base);
                    frame[desc++]=at;
                    frame[desc++]=dst;
                    frame[desc++]=pitch|(j.dx<<16);
                    dst+=pitch;
                }
                pos+=n;
            }
            frame[end-1]=output;
            frame[0]=end;
            frame[1]|=0x80000000u|(unsigned(table)<<16);
            return true;
        }
    };
#endif

#ifdef VSFM_WEB_ROW_ATLAS
    void EnableRows()
    {
        for(int i=0;i<count;++i) slots[i].direct=true;
    }
#endif

    struct Bind
    {
        Slot* prior;
        Bind(WebTextMask* frame,const void* word):prior(target)
        {
            target=frame && word ? frame->Select(word) : nullptr;
        }
        ~Bind() { target=prior; }
    };

    // Call on the owner after every writer joined. Publish only complete
    // records. The word stays dirty for its next paint, even after throw.
    void Publish()
    {
        int n=0;
        for(int i=0;i<count;++i)
            if(slots[i].pixels) slots[n++]=slots[i];
        if((count=n)!=0) display=this;
    }
    ~WebTextMask() { if(display==this) display=nullptr; }

    // Some operations replace or borrow the outline before they discard
    // the old bitmap. Resolve that owner's frame while both still exist.
    static void BeforeChange(const void* owner)
    {
        if(display && display->Select(owner)) Replay();
    }

    // 0 means ordinary coverage, 1 a valid R8 view and -1 a conflicting
    // use that must abandon the atlas before reading any source bytes.
    template<class Piece> static int Kind(const Piece& p,Slot** source=nullptr)
    {
        if(!display || !p.coverage) return 0;
        for(int i=0;i<display->count;++i)
        {
            const Slot& s=display->slots[i];
            const uintptr_t off=uintptr_t(p.coverage)-uintptr_t(s.pixels);
            if(off>=2u*size_t(s.w)*s.h && (p.offset<0 || off!=uintptr_t(p.offset))) continue;
            if(p.w<=0 || p.h<=0 || !p.body || p.rim || p.step!=2*s.w || p.offset<0 || (p.offset&1) ||
               size_t(p.offset)>=2u*size_t(s.w)*s.h || p.coverage!=s.pixels+p.offset ||
               p.w>s.w-(p.offset/2)%s.w || p.h>s.h-(p.offset/2)/s.w) return -1;
            if(source) *source=display->slots+i;
            return 1;
        }
        return 0;
    }

    // Expand only for a CPU reader or a rejected packet. Every compact
    // source byte is consumed before a wider destination can cover it.
    static void Replay()
    {
        if(!display) return;
        for(int i=0;i<display->count;++i)
        {
            const Slot& s=display->slots[i];
#ifdef VSFM_WEB_ROW_ATLAS
            Resolve(display->slots[i]);
#endif
            for(size_t k=size_t(s.w)*s.h;k--;)
            {
                const unsigned char coverage=s.pixels[k];
                s.pixels[2*k]=coverage;
                s.pixels[2*k+1]=0;
            }
        }
        display=nullptr;
    }
};
}
#endif
