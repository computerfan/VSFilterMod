#pragma once
#include "Compat.h"
#include <cmath>
#define SIMDE_ENABLE_NATIVE_ALIASES
#include <simde/x86/avx2.h>
#ifndef _MM_FROUND_NO_EXC
#define _MM_FROUND_NO_EXC SIMDE_MM_FROUND_NO_EXC
#endif
#ifndef _mm256_zeroupper
#define _mm256_zeroupper() ((void)0)
#endif
#ifndef _CMP_EQ_OQ
#define _CMP_EQ_OQ SIMDE_CMP_EQ_OQ
#endif
#ifndef _CMP_GE_OQ
#define _CMP_GE_OQ SIMDE_CMP_GE_OQ
#endif
#ifndef _CMP_GT_OQ
#define _CMP_GT_OQ SIMDE_CMP_GT_OQ
#endif
#ifndef _CMP_LE_OQ
#define _CMP_LE_OQ SIMDE_CMP_LE_OQ
#endif
#ifndef _CMP_LE_OS
#define _CMP_LE_OS SIMDE_CMP_LE_OS
#endif
#ifndef _CMP_LT_OQ
#define _CMP_LT_OQ SIMDE_CMP_LT_OQ
#endif
#ifndef _CMP_LT_OS
#define _CMP_LT_OS SIMDE_CMP_LT_OS
#endif
#ifndef _CMP_NEQ_UQ
#define _CMP_NEQ_UQ SIMDE_CMP_NEQ_UQ
#endif
#ifndef _CMP_NLE_UQ
#define _CMP_NLE_UQ SIMDE_CMP_NLE_UQ
#endif
#ifndef _CMP_NLT_UQ
#define _CMP_NLT_UQ SIMDE_CMP_NLT_UQ
#endif

namespace vsfm
{
    // For positive dimensions and kernel sums, reproduce the x86 RCPPS estimate
    // used by the desktop renderer. Wasm divides exactly. Use the midpoint of
    // the 11-bit mantissa interval and round to 12 fraction bits in [0.5, 1).
    inline float ReciprocalEstimate(float value)
    {
        if (!(value > 0) || !std::isfinite(value)) return 1.f / value;
        int exponent;
        const float fraction = std::frexp(value, &exponent);
        const int midpoint = 2 * int(fraction * 4096) + 1;
        const int rounded = (8192 * 4096 + midpoint / 2) / midpoint;
        return std::ldexp(float(rounded), -12 - exponent);
    }
}
