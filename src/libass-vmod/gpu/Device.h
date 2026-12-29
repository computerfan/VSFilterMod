#pragma once
#include <cstdint>
#include <memory>
#if defined(VMOD_VULKAN) || defined(VMOD_PARTICLES)
#include <cstddef>
#include <functional>
#endif
#ifdef VMOD_PARTICLES
#include "ParticleData.h"
#endif

namespace vmod {

// The renderer lends its selected coverage plane only for this call.
// All offsets used by the device are in 32-bit words, not bytes.
struct Job
{
    unsigned char* pixels;
    unsigned short* fine;
    int plane, w, h;
    const int* tap;
    int radius, divisor, direction, edges, loss;
    const int *from, *to;
    // Neighbour weight in 256ths for the fractional part of \be.
    int side = 0;
    bool edgeBlur() const { return edges || side; }
    int passCount() const { return edgeBlur() ? edges + (side ? 2 : 0) : 2; }
};

struct Pass
{
    uint32_t w, h, src, dst, operation, radius, loss, fine;
    float scale;
};

class Device
{
public:
    virtual ~Device() = default;
    virtual const char* name() const = 0;
#ifdef VMOD_VULKAN
    virtual bool supportsNoise() const = 0;
    // The result stays in the host mapping while NoisePixels holds busy.
    virtual const uint32_t* runNoise(const void* field, size_t words, const Pass& pass) = 0;
#endif
#ifdef VMOD_PARTICLES
    virtual bool supportsParticles() const = 0;
    virtual bool mapParticles(vsfm::particles::Packet&, size_t bytes) = 0;
    virtual bool particles(const vsfm::particles::Config&, vsfm::particles::Packet&, bool background,
                           const std::function<void()>& preserve) = 0;
#endif
    // The input is followed by the Gaussian weights. Only a successful
    // readback may change what is painted by the shared CPU renderer.
    virtual bool run(uint32_t* data, size_t words, const Pass* passes, int count) = 0;
};

class Gpu;
std::shared_ptr<Gpu> openGpu(int mode);
std::shared_ptr<Gpu> hostGpu();
const char* gpuName(const Gpu* gpu);
uint32_t gpuFeatures(const Gpu* gpu);
uint32_t gpuPasses(const Gpu* gpu);
uint32_t gpuFallbacks(const Gpu* gpu);
Gpu* currentGpu();
bool accelerate(const Job& job);
#ifdef VMOD_WEB_HELPERS
bool canPaintOnWorkers(double edgeStrength);
#endif
#ifdef VMOD_PARTICLES
int particleMode();
bool mapParticles(vsfm::particles::Packet&, size_t bytes);
bool runParticles(const vsfm::particles::Config&, vsfm::particles::Packet&,
                  const std::function<void()>& preserve);
void rejectParticles(bool lost=false);
#endif
#ifdef __EMSCRIPTEN__
bool webGridAvailable(uint64_t work);
bool runWebGrid(const void* batch, int count, bool shortJob);
#endif
#ifdef VMOD_VULKAN
std::unique_ptr<Device> openVulkan();

// First 160 bytes of the std430 storage block in noise.comp.
struct NoiseJob
{
    uint32_t w, h, octaves, kind, stops, screen, opacity, fade;
    uint32_t colors[8];
    double x, y, cosine, sine, stretch, offset, scale, seedX, seedY, z, warp, contrast;
};

// Hold the readback buffer until all CPU compositing rows have joined.
class NoisePixels
{
    Gpu* locked = nullptr;
public:
    NoisePixels() = default;
    ~NoisePixels();
    NoisePixels(const NoisePixels&) = delete;
    NoisePixels& operator=(const NoisePixels&) = delete;
    const uint32_t* draw(const NoiseJob& job, const unsigned char* coverage, ptrdiff_t stride);
};
#endif

} // namespace vmod
