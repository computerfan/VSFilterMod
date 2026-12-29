// MotionStamp and SpreadPlane check CPU and OS support for AVX2.
// Keep the runtime check and the rest of Rasterizer at the baseline ISA.
#include "../../subtitles/stdafx.h"
#include "../../subtitles/Rasterizer.h"
#include "../../subtitles/Blur.h"
#include "../../subtitles/MotionRows.inl"

template void MotionRow_AVX2(const MotionBand&, const byte*, int, int, int, double, double, double, double, float);
template void MotionRow_AVX2(const MotionBand&, const float*, int, int, int, double, double, double, double, float);
