#pragma once

// Included by Blur.h after the scalar coverage types, for Vulkan only.
// Send just the proven nonconstant bands and the constant neighbours read
// by their stencil. Each tile receives the starting address of its two
// external rows because the neighbouring band may have a different pitch.
namespace vsfm { namespace edge_tiles {
inline bool deviceStrips(const vmod::Job& job, const Plan& plan, RimRow* rim, bool partial, bool& contended)
{
    if(!plan.workers || !rim || job.fine || job.side || job.plane!=1 ||
       job.edges<16 || job.edges>vmod::EdgeBatch::MaxSteps || job.w>32768 || job.h>16384 || !vmod::currentGpu())
        return false;
    const int w=job.w, h=job.h;
    Strips layout(rim,w,h,job.edges,plan.rows,job.loss);
    if(!layout.samples || layout.samples>size_t(w)*h*3/4) return false;
    unsigned words=0, tiles=0;
    static_assert(Width%32==0,"Vulkan edge tile width");
    for(int j=0; j<plan.rows; ++j)
    {
        auto& b=layout.bands[j];
        // Round the packed row up to two samples per word, including a
        // possible single sample at the far right of an odd-sized plane.
        auto& s=b.saved;
        if((s.lo&1) || (s.right<s.hi && ((s.left|s.right)&1))) return false;
        b.pitch=(b.pitch+1)&~1;
        b.start=size_t(words)*2;
        const int height=(std::min)(int(Height),h-j*Height);
        words+=unsigned(b.pitch/2)*height;
        const auto& a=b.all;
        if(a.lo>a.left || a.left>a.right || a.right>a.hi) return false;
        tiles+=((a.left-a.lo+31)/32+(a.hi-a.right+31)/32)*((height+15)/16);
    }
    if(!tiles || tiles>65535 || words+size_t(tiles)*5>size_t(w)*h/2) return false;
    vmod::EdgeBatch batch;
    batch.tiles=tiles;
    batch.words=words;
    batch.pack=[&](uint32_t* data) {
        // Both device snapshots initially hold the original samples.
        // Append groups in order of first possible change. A constant
        // square of radius n stays fixed through the first n passes.
        // The active interval can only grow, so every group is added once.
        struct Cover
        {
            int lo, left, right, hi;
            bool touches(int x, int end) const
            {
                return x<hi && end>lo && (x<left || end>right);
            }
        };
        auto cover=[&](int y, int end, int n) -> Cover {
            if(!n) return {w,w,0,0};
            int lo=w, left=0, right=w, hi=0;
            const int from=(std::max)(0,y-n), to=(std::min)(h,end+n);
            for(int i=from; i<to; ++i)
            {
                const auto& r=rim[i];
                lo=(std::min)(lo,int(r.lo));
                hi=(std::max)(hi,int(r.hi));
                left=(std::max)(left,int(r.left));
                right=(std::min)(right,int(r.right));
            }
            if(lo>=hi) return {w,w,0,0};
            return {lo-n,left+n,right-n,hi+n};
        };
        uint32_t* const begin=data;
        uint32_t* const pixels=data+5*tiles;
        for(int t=0; t<job.edges; t+=vmod::EdgeBatch::Period)
        {
            const int n=(std::min)(job.edges, t+vmod::EdgeBatch::Period);
            for(int band=0; band<plan.rows; ++band)
            {
                const auto& b=layout.bands[band];
                const int end=(std::min)(h,(band+1)*Height);
                for(int y=band*Height; y<end; y+=16)
                {
                    const int height=(std::min)(16,end-y);
                    const Cover next=cover(y,y+height,n);
                    const Cover prev=cover(y,y+height,t);
                    for(int x=b.all.lo; x<b.all.hi; x+=32)
                    {
                        const int until=(std::min)(w,x+32);
                        if(!b.all.has(x) || !next.touches(x,until) || prev.touches(x,until)) continue;
                        *data++=(unsigned(y)<<16)|unsigned(x/2);
                        *data++=unsigned(layout.offset(x,y)/2);
                        *data++=(unsigned(height)<<16)|unsigned(b.pitch/2);
                        *data++=y ? unsigned(layout.offset(x,y-1)/2) : 0;
                        *data++=y+height<h ? unsigned(layout.offset(x,y+height)/2) : 0;
                    }
                }
            }
            batch.active[t/vmod::EdgeBatch::Period]=unsigned((data-begin)/5);
        }
        // The transfer layout is unchanged even when the tighter grid
        // can omit whole groups for every pass.
        std::fill(data,pixels,0u);
        plan.convert([&](int y) {
            const auto& b=layout.bands[y/Height];
            if(!b.pitch) return;
            const auto& s=b.saved;
            auto* row=job.pixels+2*size_t(y)*w;
            if(partial)
            {
                rim[y].expose(row,s.lo,s.left);
                rim[y].expose(row,s.right,s.hi);
            }
            auto* dst=pixels+(b.start+size_t(y%Height)*b.pitch)/2;
            dst[b.pitch/2-1]=0;
            PackEdgeRow(dst,row+2*s.lo,nullptr,1,s.left-s.lo);
            if(s.right<s.hi)
                PackEdgeRow(dst+(s.left-s.lo)/2,row+2*s.right,nullptr,1,s.hi-s.right);
        });
    };
    batch.unpack=[&](const uint32_t* data) {
        plan.convert([&](int y) {
            const auto& a=layout.bands[y/Height].all;
            auto* row=job.pixels+2*size_t(y)*w;
            if(a.lo<a.left) UnpackEdgeRow(row+2*a.lo,nullptr,data+layout.offset(a.lo,y)/2,1,a.left-a.lo);
            if(a.right<a.hi) UnpackEdgeRow(row+2*a.right,nullptr,data+layout.offset(a.right,y)/2,1,a.hi-a.right);
            rim[y].lo=uint16_t(a.lo);
            rim[y].hi=uint16_t(a.hi);
            if(partial)
            {
                rim[y].left=uint16_t(a.left);
                rim[y].right=uint16_t(a.right);
            }
        });
    };
    auto sparse=job;
    if(partial) batch.contended=&contended;
    sparse.batch=&batch;
    return vmod::accelerate(sparse);
}
}}
