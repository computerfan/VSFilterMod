#pragma once

#ifndef VMOD_SIMDE
#include <intrin.h>
#endif

namespace vsfm
{
// whether the processor and the system run AVX2 (asked once)
inline bool HasAVX2()
{
#ifdef VMOD_SIMDE
    return false;
#else
    static const bool has = []
    {
        int r[4];
        __cpuid(r, 0);
        if(r[0] < 7) return false;
        __cpuid(r, 1);
        if(!(r[2] & (1 << 27)) || !(r[2] & (1 << 28))) return false; // OSXSAVE, AVX
        if((_xgetbv(0) & 6) != 6) return false;                      // the system saves the ymm registers
        __cpuidex(r, 7, 0);
        return (r[1] & (1 << 5)) != 0;
    }();
    return has;
#endif
}
}
