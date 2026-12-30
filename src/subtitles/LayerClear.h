#pragma once
#include <algorithm>
#include <cstddef>
#include <cstdint>
#if defined(_M_X64) && !defined(VMOD_SIMDE) && !defined(VSFM_DISABLE_GROUP_STREAM)
#include <emmintrin.h>
#endif

namespace vsfm
{
    // Independent rows of the previous frame's group bounds. Limit
    // non-temporal stores to whole cache lines inside the rectangle.
    template<class Pixel>
    inline void ClearLayerRows(Pixel* dst, int pitch, int w, int rows, bool stream)
    {
        static_assert(sizeof(Pixel) == 4, "32-bit overlay");
        const Pixel transparent = Pixel(0xff000000u);
#if defined(_M_X64) && !defined(VMOD_SIMDE) && !defined(VSFM_DISABLE_GROUP_STREAM)
        if(stream && w >= 128)
        {
            const __m128i fill = _mm_set1_epi32(int(transparent));
            for(int y = 0; y < rows; ++y)
            {
                Pixel* cur = dst + size_t(y) * pitch;
                Pixel* const end = cur + w;
                while(cur < end && (uintptr_t(cur) & 63)) *cur++ = transparent;
                while(end - cur >= 16)
                {
                    __m128i* line = reinterpret_cast<__m128i*>(cur);
                    _mm_stream_si128(line, fill);
                    _mm_stream_si128(line + 1, fill);
                    _mm_stream_si128(line + 2, fill);
                    _mm_stream_si128(line + 3, fill);
                    cur += 16;
                }
                std::fill(cur, end, transparent);
            }
            // Other threads can sample this layer after the workers join.
            _mm_sfence();
            return;
        }
#else
        (void)stream;
#endif
        for(int y = 0; y < rows; ++y) std::fill_n(dst + size_t(y) * pitch, w, transparent);
    }
}
