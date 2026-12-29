#pragma once

#ifdef _VSMOD
#include "OverlayMix.h"
#include <memory>

namespace vsfm {
// One surface per subtitle instance, shared only by a repeated draw.
// It contains noise colours, never the background or the glyph coverage.
struct StillNoise
{
    struct Signature
    {
        MOD_NOISE n;
        int w, h, left, bottom, offset, clip;
        double midX, midY;
        bool span;

        bool Same(Signature& q)
        {
            return w == q.w && h == q.h && left == q.left && bottom == q.bottom &&
                   offset == q.offset && clip == q.clip && midX == q.midX && midY == q.midY &&
                   span == q.span && n.cosa == q.n.cosa && n.sina == q.n.sina && n == q.n;
        }
    };
    SRWLOCK lock = SRWLOCK_INIT;
    Signature pending = {}, cached = {};
    std::unique_ptr<DWORD[]> sheet;
    bool Draw(COverlayMixer&, MOD_GRADIENT&, int slot, bool body);
};
StillNoise* CurrentStillNoise();
}
#endif
