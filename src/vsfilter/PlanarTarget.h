#pragma once
#include "PlaneBits.h"
#include "../subpic/MemSubPic.h"
#include "../subtitles/Parallel.h"
#include <memory>
#include <new>

namespace vsfm {
// The host provides a writable planar frame. Blend large memory pictures
// directly. Small areas and other ISubPic implementations keep AlphaBlt.
struct PlanarTarget
{
    BYTE* data[3];
    int pitch[3];
    int width, height, type;

    // Preserve the historical two AlphaBlt calls, including byte wrap
    // and truncation. The low byte is untouched unless accurate is set.
    template<int Bits, bool Accurate, class T>
    static __forceinline void Blend(T& sample, int alpha, int ink, int black)
    {
        if(alpha==255) return;
        const int high = sample>>(Bits-8);
        const BYTE result = (BYTE)((((high-black)*alpha)>>8)+ink);
        if(Bits==8) sample = result;
        else
        {
            const BYTE low = (BYTE)(sample<<(16-Bits));
            const BYTE sub = Accurate ? (BYTE)((((low-black)*alpha)>>8)+ink) : low;
            sample = (T)(((result<<8)|sub)>>(16-Bits));
        }
    }

    template<int Bits, bool Accurate, class T>
    void Rows(const SubPicDesc& src, CRect area, int black, int sx, int sy) const
    {
        const int w = area.Width();
        // Each band owns complete chroma samples, including both luma
        // rows for 4:2:0. A crop may give all three planes different pitches.
        ParallelRows(area.Height()>>sy,w<<sy,[&](int first, int last) {
            for(int i=first; i<last; ++i)
            {
                const int y = area.top+(i<<sy);
                const BYTE* s = (const BYTE*)src.bits+(ptrdiff_t)y*src.pitch+area.left*4;
                T* luma = (T*)(data[0]+(ptrdiff_t)y*pitch[0])+area.left;
                T* u = (T*)(data[1]+(ptrdiff_t)(y>>sy)*pitch[1])+(area.left>>sx);
                T* v = (T*)(data[2]+(ptrdiff_t)(y>>sy)*pitch[2])+(area.left>>sx);
                if(!sx)
                {
                    for(int x=0; x<w; ++x, s+=4)
                    {
                        if(s[3]==255) continue;
                        Blend<Bits,Accurate>(luma[x],s[3],s[2],black);
                        Blend<Bits,Accurate>(u[x],s[3],s[1],128);
                        Blend<Bits,Accurate>(v[x],s[3],s[0],128);
                    }
                }
                else if(!sy)
                {
                    for(int x=0; x<w; x+=2, s+=8)
                    {
                        const int alpha = (s[3]+s[7])>>1;
                        if(alpha==255) continue;
                        Blend<Bits,Accurate>(luma[x],s[3],s[1],black);
                        Blend<Bits,Accurate>(luma[x+1],s[7],s[5],black);
                        Blend<Bits,Accurate>(u[x/2],alpha,s[0],128);
                        Blend<Bits,Accurate>(v[x/2],alpha,s[4],128);
                    }
                }
                else
                {
                    const BYTE* next = s+src.pitch;
                    T* below = (T*)((BYTE*)luma+pitch[0]);
                    for(int x=0; x<w; x+=2, s+=8, next+=8)
                    {
                        const int alpha = (s[3]+s[7]+next[3]+next[7])>>2;
                        if(alpha==255) continue;
                        Blend<Bits,Accurate>(luma[x],s[3],s[1],black);
                        Blend<Bits,Accurate>(luma[x+1],s[7],s[5],black);
                        Blend<Bits,Accurate>(below[x],next[3],next[1],black);
                        Blend<Bits,Accurate>(below[x+1],next[7],next[5],black);
                        Blend<Bits,Accurate>(u[x/2],alpha,(s[0]+next[0])>>1,128);
                        Blend<Bits,Accurate>(v[x/2],alpha,(s[4]+next[4])>>1,128);
                    }
                }
            }
        },8,131072);
    }

    template<int Bits>
    bool Composite(ISubPic* sub, CRect area, bool accurate) const
    {
        SubPicDesc hi;
        hi.type = type;
        hi.bpp = 8;
        if(Bits==8 && pitch[1]==pitch[2])
        {
            hi.w = width; hi.h = height;
            hi.bits = data[0]; hi.bitsU = data[1]; hi.bitsV = data[2];
            hi.pitch = pitch[0]; hi.pitchUV = pitch[1];
            return SUCCEEDED(sub->AlphaBlt(area,area,&hi));
        }

        const int sx = type==MSP_YV24 ? 0 : 1;
        const int sy = type==MSP_YV12 || type==MSP_IYUV ? 1 : 0;
        const int w = area.Width();
        const int uv = (w+sx)>>sx;
        const int band = min(128,area.Height());
        const size_t pixels = (size_t)w*band + 2*(size_t)uv*((band+sy)>>sy);
        // Let the host's frame retry handle allocation failures. A false
        // return is reserved for an unsupported format or failed AlphaBlt.
        std::unique_ptr<BYTE[]> storage(new BYTE[pixels*2]);
        hi.w = hi.pitch = w;
        hi.pitchUV = uv;
        hi.bits = storage.get();
        hi.bitsU = storage.get() + (size_t)w*band;
        hi.bitsV = hi.bitsU + (size_t)uv*((band+sy)>>sy);
        SubPicDesc lo = hi;
        lo.bits = storage.get()+pixels;
        lo.bitsU += pixels;
        lo.bitsV += pixels;
        BYTE* const plane[3] = {storage.get(),hi.bitsU,hi.bitsV};
        const int bytes = Bits==8 ? 1 : 2;
        for(int y=area.top; y<area.bottom; y+=band)
        {
            const int h = hi.h = lo.h = min(band,(int)area.bottom-y);
            CRect src(area.left,y,area.right,y+h), dst(0,0,w,h);
            auto transfer = [&](bool write)
            {
                for(int p=0; p<3; ++p)
                {
                    const int count = p ? uv : w;
                    const int rows = p ? h>>sy : h;
                    BYTE* row = data[p]+(ptrdiff_t)pitch[p]*(p ? y>>sy : y)
                              + bytes*(p ? area.left>>sx : area.left);
                    BYTE* a = plane[p];
                    for(int j=0; j<rows; ++j, a+=count)
                    {
                        BYTE* q = row + (ptrdiff_t)j*pitch[p];
                        if(Bits==8)
                        {
                            if(write) memcpy(q,a,count);
                            else memcpy(a,q,count);
                        }
                        else if(write) MergeBits<Bits>(count,(uint16_t*)q,a,a+pixels);
                        else SplitBits<Bits>(count,(const uint16_t*)q,a,a+pixels);
                    }
                }
            };
            transfer(false);
            if(FAILED(sub->AlphaBlt(src,dst,&hi))) return false;
            if(Bits>8 && accurate && FAILED(sub->AlphaBlt(src,dst,&lo))) return false;
            transfer(true);
        }
        return true;
    }

    bool Draw(ISubPic* picture, CRect r, int depth, bool accurate) const
    {
        if(r.IsRectEmpty()) return true;
        if((long long)r.Width()*r.Height()>=131072 && picture &&
           (type==MSP_YV12 || type==MSP_IYUV || type==MSP_YV16 || type==MSP_YV24))
        {
            const int sx = type==MSP_YV24 ? 0 : 1;
            const int sy = type==MSP_YV12 || type==MSP_IYUV ? 1 : 0;
            SubPicDesc src;
            const CMemSubPic* mem = dynamic_cast<CMemSubPic*>(picture);
            if(mem && SUCCEEDED(picture->GetDesc(src)) && src.type==type && src.bits &&
               src.bpp==32 && src.pitch>0 && data[0] && data[1] && data[2] &&
               r.left>=0 && r.top>=0 && r.right<=min(src.w,width) && r.bottom<=min(src.h,height) &&
               !((r.left|r.right)&sx) && !((r.top|r.bottom)&sy))
            {
                const int black = mem->LumaBlack();
                if(depth==8) Rows<8,false,BYTE>(src,r,black,sx,sy);
                else if(depth==10 && accurate) Rows<10,true,WORD>(src,r,black,sx,sy);
                else if(depth==10) Rows<10,false,WORD>(src,r,black,sx,sy);
                else if(depth==16 && accurate) Rows<16,true,WORD>(src,r,black,sx,sy);
                else if(depth==16) Rows<16,false,WORD>(src,r,black,sx,sy);
                else return false;
                return true;
            }
        }
        switch(depth)
        {
        case 8: return Composite<8>(picture,r,false);
        case 10: return Composite<10>(picture,r,accurate);
        case 16: return Composite<16>(picture,r,accurate);
        default: return false;
        }
    }
};
}
