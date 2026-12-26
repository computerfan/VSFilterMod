#pragma once
#include <cstdint>

// Private x64 IPC. Shared data is values only. The worker never receives
// video frames, path names, user programs or addresses in the host process.
namespace vsfm {
namespace gpu {

constexpr uint32_t Protocol = 0x564e0001;
constexpr uint32_t MaxPixels = 4096 * 2304;
constexpr unsigned Params = 40;
enum Backend : uint32_t { Cpu = 0, Vulkan = 1, OpenGL = 2, Both = 3 };

struct Header
{
    uint32_t version, requested, available, backend;
    uint32_t serial, completed, success, unused;
    int64_t finished;
    uint32_t data[Params];
    char names[2][256];
};
static_assert(sizeof(Header) == 712, "noise protocol ABI");
constexpr uint32_t MapBytes = sizeof(Header) + MaxPixels * 4;

inline bool Dimensions(uint32_t w, uint32_t h)
{
    return w && h && w <= 8192 && h <= 8192 && w * h <= MaxPixels;
}

}
}
