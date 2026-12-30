#pragma once
#include <cstdint>

namespace vsfm {
namespace gpu {

constexpr uint32_t MaxPixels = 4096 * 2304;
constexpr unsigned Params = 40;
enum Backend : uint32_t { Cpu = 0, Vulkan = 1, OpenGL = 2, Both = 3 };

struct Header
{
    uint32_t available, backend, success, prepare;
    int64_t finished;
    uint32_t data[Params];
};

constexpr uint32_t Aligned = 0x10000, Discrete = 0x40000, Offset = 4096;
constexpr uint32_t MapBytes = Offset + MaxPixels * 4;
static_assert(sizeof(Header) <= Offset, "noise output offset");
inline void* Output(Header* h)
{
    return reinterpret_cast<char*>(h) + Offset;
}

inline bool Dimensions(uint32_t w, uint32_t h)
{
    return w && h && w <= 8192 && h <= 8192 && w * h <= MaxPixels;
}

}
}
