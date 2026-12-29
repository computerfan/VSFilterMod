#pragma once
#include <stdint.h>

namespace vsfm {

// The offsets from \rnd and \jitter are part of the picture. Use the
// Windows CRT sequence on every platform, without changing the player's
// rand() state or sharing a generator between paint workers.
class EffectRandom
{
    uint32_t state;

public:
    explicit EffectRandom(uint32_t seed) : state(seed) {}
    int next()
    {
        state = state * 214013u + 2531011u;
        return (state >> 16) & 32767u;
    }
    double operator()(double radius)
    {
        return radius > 0 ? radius * (1 - 2.0 * next() / 32767) : 0;
    }
};

} // namespace vsfm
