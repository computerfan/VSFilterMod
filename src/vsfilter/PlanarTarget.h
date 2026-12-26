#pragma once
#include "PlaneBits.h"
#include <memory>
#include <new>

namespace vsfm {
// A script host provides one writable frame. AlphaBlt can use its 8-bit
// planes directly. High-depth input only needs temporary storage for
// the intersection with the subtitle, not a pair of full-frame copies.
struct PlanarTarget
{
    BYTE* data[3];
    int pitch[3];
    int width, height, type;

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
