#pragma once

#if defined(__EMSCRIPTEN__) && defined(__wasm_simd128__) && defined(VMOD_ACCEL) && \
    defined(VMOD_PLAIN_BATCH) && defined(_VSMOD) && !defined(VSFM_DISABLE_WEB_STROKE)
#define VSFM_WEB_STROKE
#endif

#if defined(VSFM_WEB_STROKE) || defined(VSFM_TEST_WEB_STROKE)
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <new>
#include <vector>

namespace vsfm {
// A fresh, unfiltered outline may postpone its 8x8 coverage until
// display. Keep the exact pen and all scan intervals. Each record owns
// its input so reusing the rasterizer's outline cannot invalidate it.
class WebStroke
{
public:
    struct Slot
    {
        const void* owner=nullptr;
        unsigned char* pixels=nullptr;
        int w=0,h=0,ry=0;
        bool* dirty=nullptr;
        int Pitch() const { return (w+3)&~3; }
        std::vector<uint32_t> data;

        template<class Buffer>
        bool Pack(unsigned char* dst,int width,int height,const Buffer& spans,
                  const int* pen,int radius,unsigned xsub,unsigned ysub)
        {
            if(pixels || !dst || width<128 || width>1536 ||
               height<16 || height>1024 || radius<1 || radius>64 ||
               spans.size()<2048 || spans.size()>131072 ||
               spans.size()*(2*radius+1)>4194304 ||
               spans.size()*4>size_t(width)*height*3/2) return false;
            // Group 16 consecutive subrows. In each word the lower 28
            // bits are the left/right endpoints, the remaining four
            // locate the subrow. The last index is the end sentinel.
            const unsigned blocks=(height+1)/2;
            const unsigned base=radius+1;
            try { data.resize(base+blocks+1+spans.size()); }
            catch(const std::bad_alloc&) { return false; }
            for(int i=0;i<=radius;++i) data[i]=pen[i];
            unsigned index=0,at=base+blocks+1;
            const unsigned dx=xsub-0x40000000u, dy=ysub-0x40000000u;
            const unsigned r=unsigned(pen[0]);
            unsigned prev=0;
            for(const auto& span:spans)
            {
                const unsigned a=unsigned(span.first)+dx, b=unsigned(span.second)+dx;
                const unsigned y=unsigned(span.first>>32)+dy;
                if(a<r || b<=a || b>8u*width-r || y<unsigned(radius) ||
                   y>=8u*height-radius || y<prev) return false;
                while(index<=y/16) data[base+index++]=at;
                data[at++]=a|(b<<14)|(y<<28);
                prev=y;
            }
            while(index<=blocks) data[base+index++]=at;
            pixels=dst; w=width; h=height; ry=radius;
            return true;
        }

        // A barrier can interrupt an otherwise eligible batch. Compute
        // the same union before a CPU reader or a write to the allocation.
        // No allocation here: rasterizer destruction is a barrier too.
        void Resolve() const noexcept
        {
            const auto* offsets=data.data()+ry+1;
            unsigned char bits[1536];
            for(int y=0;y<h;++y)
            {
                unsigned char* p=pixels+2*size_t(y)*w;
                std::memset(p,0,2*w);
                for(int t=8*y;t<8*y+8;++t)
                {
                    std::memset(bits,0,w);
                    for(int k=(std::max)(0,t-ry)/16;k<=(std::min)(8*h-1,t+ry)/16;++k)
                        for(unsigned i=offsets[k];i<offsets[k+1];++i)
                        {
                            const unsigned word=data[i];
                            int d=16*k+int(word>>28)-t;
                            if(d<0) d=-d;
                            if(d>ry) continue;
                            int a=word&16383, b=(word>>14)&16383;
                            if(!d)
                                for(int x=a/8;x<=(b-1)/8;++x)
                                    p[2*x]+=static_cast<unsigned char>((std::min)(b,8*x+8)-(std::max)(a,8*x));
                            a-=int(data[d]); b+=int(data[d]);
                            for(int x=a/8;x<=(b-1)/8;++x)
                            {
                                const int l=(std::max)(a-8*x,0), r=(std::min)(b-8*x,8);
                                bits[x]|=static_cast<unsigned char>((1u<<r)-(1u<<l));
                            }
                        }
                    for(int x=0;x<w;++x)
                    {
                        unsigned v=bits[x];
                        v-=(v>>1)&85;
                        v=(v&51)+((v>>2)&51);
                        p[2*x+1]+=static_cast<unsigned char>((v+(v>>4))&15);
                    }
                }
                for(int x=0;x<2*w;++x) p[x]=static_cast<unsigned char>((255*p[x]+32)>>6);
            }
        }
    };
    inline static thread_local Slot* target=nullptr;
    inline static thread_local WebStroke* display=nullptr;

private:
    Slot slots[16];
    int count=0;

public:
    struct Bind
    {
        Slot* previous;
        Bind(WebStroke* frame,int i,const void* word):previous(target)
        {
            target=frame && word && i<16 ? frame->slots+i : nullptr;
            if(target) target->owner=word;
        }
        ~Bind() { target=previous; }
    };
    void Publish()
    {
        for(int i=0;i<16;++i)
            if(slots[i].pixels) { count=i+1; *slots[i].dirty=false; }
        if(count) display=this;
    }
    ~WebStroke()
    {
        if(display!=this) return;
        for(int i=0;i<count;++i) if(slots[i].pixels) *slots[i].dirty=true;
        display=nullptr;
    }
    static const Slot* Find(const unsigned char* pixels)
    {
        if(display)
            for(int i=0;i<display->count;++i)
                if(display->slots[i].pixels==pixels) return display->slots+i;
        return nullptr;
    }
    static void Replay() noexcept
    {
        if(!display) return;
        for(int i=0;i<display->count;++i)
            if(display->slots[i].pixels) display->slots[i].Resolve();
        display=nullptr;
    }
};
}
#endif
