#pragma once

#include <algorithm>
#include <cstdint>
#include <wasm_simd128.h>

// Offscreen WebGL only. The header and index fit in the same allocation
// as the ordinary region. A zero index means the base colour, otherwise
// its low 24 bits are a pixel offset. Rows within a tile are 32 pixels
// apart, or 32 times the high byte for interleaved tiles.
namespace vmod::tiles
{
    constexpr int MaxWidth=4096, Pitch=2048, W=32, H=8, Size=W*H;

    inline bool supported(int w, int h)
    {
        return w<=MaxWidth && !(w%W || h%H) &&
               size_t(w)*h>=512*1024 && size_t(w)*h<=MaxWidth*MaxWidth;
    }

    struct Layout
    {
        int end, prefix, limit;
        Layout(int w, int h)
            : end(4+w*h/Size), prefix((end+Size-1)&~(Size-1)),
              limit((std::min)(Pitch*4096,(w*h/Pitch)*Pitch)) {}

        void finish(uint32_t* frame, int words, uint32_t base) const
        {
            frame[0]=Pitch;
            frame[1]=(words+Pitch-1)/Pitch;
            frame[2]=base;
            frame[3]=0;
            std::fill(frame+end,frame+prefix,0);
            std::fill(frame+words,frame+Pitch*frame[1],0);
        }
    };

    inline bool unchanged(const uint32_t* p, int w, v128_t base)
    {
        for(int y=0; y<H; ++y)
        {
            const auto* row=p+w*y;
            auto changed=wasm_i32x4_splat(0);
            for(int dx=0; dx<W; dx+=4)
                changed=wasm_v128_or(changed,wasm_v128_xor(wasm_v128_load(row+dx),base));
            if(wasm_v128_any_true(changed)) return false;
        }
        return true;
    }
}
