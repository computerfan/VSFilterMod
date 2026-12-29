#include "../platform/Compat.h"
#include "../platform/FramePixels.h"
#include "../../subtitles/SeparableFilter.h"
#include <random>

// Scalar oracle uses integer division, independent of the lookup table.
// Exercise every possible pair, including non-premultiplied source bytes.
int main()
{
    if(!vsfm::HasAVX2()) return 77;
    std::mt19937 rng(78453);
    for(int n=1; n<=81; ++n)
    {
        std::vector<uint8_t> src(4*n+3);
        for(auto& value : src) value = uint8_t(rng());
        for(int i=0; i<n; ++i) src[4*i+6]=255;
        if(!vmod::opaqueAVX2(src.data()+3,n)) return 3;
        for(int i=0; i<n; ++i)
        {
            src[4*i+6] ^= 1u<<(i&7);
            if(vmod::opaqueAVX2(src.data()+3,n)) return 4;
            src[4*i+6]=255;
        }
    }
    for(int layout=0; layout<37; ++layout)
    {
        const int w=layout ? layout : 256, h=layout ? 23 : 256;
        const int input=4*w+7, output=4*w+13;
        std::vector<uint8_t> pixels(input*h+11);
        for(int y=0; y<h; ++y)
        for(int x=0; x<w; ++x)
        {
            uint8_t* in=pixels.data()+y*input+3+4*x;
            in[0]=layout ? uint8_t(rng()) : uint8_t(x);
            in[1]=uint8_t(rng());
            in[2]=uint8_t(255-in[0]);
            in[3]=layout ? uint8_t(rng()) : uint8_t(255-y);
        }
        for(int mask=0; mask<16; ++mask)
        {
            const bool rgba=mask&1, video=mask&2, straight=mask&4, csri=mask&8;
            std::vector<uint8_t> expected(output*h+17,197), actual=expected;
            for(int y=0; y<h; ++y)
            for(int x=0; x<w; ++x)
            {
                const uint8_t* in=pixels.data()+y*input+3+4*x;
                uint8_t* out=expected.data()+y*output+9+4*x;
                const unsigned a=csri ? in[3] : video ? 255 : 255-in[3];
                out[3]=uint8_t(a);
                for(int k=0; k<3; ++k)
                {
                    unsigned c=in[rgba ? 2-k : k];
                    if(!csri && straight && a && a<255) c=std::min(255u,(c*255+a/2)/a);
                    out[k]=uint8_t(c);
                }
            }
            vmod::convertAVX2(actual.data()+9,output,pixels.data()+3,input,w,h,rgba,video,straight,csri);
            if(actual!=expected) return 1;
            // Region packing reads from the same allocation it writes into.
            for(int offset : {0,1,4,7,8,31})
            {
                std::vector<uint8_t> row(w*4+offset);
                memcpy(row.data()+offset,pixels.data()+3,w*4);
                vmod::convertAVX2(row.data(),4*w,row.data()+offset,4*w,w,1,rgba,video,straight,csri);
                if(memcmp(row.data(),expected.data()+9,4*w)) return 2;
            }
        }
    }
    return 0;
}
