#pragma once
#include "RimRows.h"
#include "StampMix.h"
#include <algorithm>

namespace vsfm {
// A solid run reads two narrow edge strips, with the same coverage
// interpolation as a dense run. The interval between them is exactly
// opaque in the body plane. Ink opacity still applies there.
struct FlatRange
{
    const RimRow* rows;
    int origin;

    template<class Pixel, class F>
    bool blit(int y, Pixel* dst, int w, unsigned color, F edge) const
    {
        static_assert(sizeof(Pixel) == 4, "32-bit frame");
        if(!rows) return false;
        const RimRow& row = rows[y];
        row.paint(origin, 0, w, edge);
        int x = (std::max)(0, int(row.left) - origin);
        const int end = (std::min)(w, int(row.right) - origin);
        if(x >= end || !(color >> 24)) return true;
        if((color >> 24) == 255)
        {
            std::fill(dst + x, dst + end, Pixel(color & 0xffffff));
            return true;
        }
        const StampInk ink(color);
        for(; x + 8 <= end; x += 8)
        {
            auto* d = (__m256i*)(dst + x);
            _mm256_storeu_si256(d,ink.Blend(_mm256_loadu_si256(d),ink.opacity));
        }
        if(x != end)
        {
            const __m256i mask = _mm256_cmpgt_epi32(_mm256_set1_epi32(end-x),_mm256_setr_epi32(0,1,2,3,4,5,6,7));
            auto* d = (int*)(dst + x);
            _mm256_maskstore_epi32(d,mask,ink.Blend(_mm256_maskload_epi32(d,mask),ink.opacity));
        }
        return true;
    }
};
}
