#include "../platform/FramePixels.h"
#include <algorithm>

int main()
{
    for(unsigned y=0; y<256; ++y)
        for(unsigned x=0; x<256; ++x)
        {
            uint32_t pixels[4], actual[4], expected[4];
            for(unsigned i=0; i<4; ++i)
            {
                const unsigned a = (y+i*41)&255;
                pixels[i] = expected[i] = (255-a)<<24;
                for(unsigned k=0; k<3; ++k)
                {
                    const unsigned c = (x+k*103+i*53)&255;
                    const unsigned e = a ? std::min(255u,(c*255+a/2)/a) : c;
                    pixels[i] |= c<<(8*k);
                    expected[i] |= e<<(8*k);
                }
            }
            wasm_v128_store(actual,vmod::StraightPixels(wasm_v128_load(pixels),pixels));
            for(unsigned i=0; i<4; ++i)
                if(actual[i]!=expected[i]) return 1;
        }
    return 0;
}
