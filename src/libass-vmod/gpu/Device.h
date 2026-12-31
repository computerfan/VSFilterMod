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

#ifdef VMOD_VULKAN
struct EdgeBatch
{
    unsigned tiles, words;
    // Number of active 32x16 groups after packing each prefix of passes.
    enum { Period = 8, MaxSteps = 256 };
    unsigned active[MaxSteps / Period] = {};
    std::function<void(uint32_t*)> pack;
    std::function<void(const uint32_t*)> unpack;
    // Only valid for this synchronous call, like pack and unpack.
    bool* contended = nullptr;
};
#endif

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
    int edgeWorkers = 0; // available vectorized CPU tile jobs
#ifdef VMOD_VULKAN
    const EdgeBatch* batch=nullptr;
#endif
    bool edgeBlur() const { return edges || side; }
    int passCount() const { return edgeBlur() ? edges + (side ? 2 : 0) : 2; }
};

struct Pass
{
    uint32_t w, h, src, dst, operation, radius, loss, fine;
    float scale;
    // Vulkan uses bit 1 of fine for two coverage samples per word.
    // This is independent of bit 0 (the optional high-precision plane).
    bool packed() const { return (fine & 2u) != 0; }
};

class Device
{
public:
    virtual ~Device() = default;
    virtual const char* name() const = 0;
#ifdef VMOD_VULKAN
    virtual bool integrated() const = 0;
    virtual bool supportsNoise() const = 0;
    // The result stays in the host mapping while NoisePixels holds busy.
    virtual const uint32_t* runNoise(const void* field, size_t words, const Pass& pass) = 0;
#endif
#ifdef VMOD_PARTICLES
    virtual bool supportsParticles() const = 0;
    virtual bool mapParticles(vsfm::particles::Packet&, size_t bytes) = 0;
#ifndef __EMSCRIPTEN__
    virtual bool mapParticleSurface(const vsfm::particles::Config&, vsfm::particles::Packet&) = 0;
#endif
    virtual bool particles(const vsfm::particles::Config&, vsfm::particles::Packet&, bool background,
                           const std::function<void()>& preserve) = 0;
#endif
    // The renderer owns the device lock until unpacking finishes. Let it
    // fill the staging buffer and read the result at the same address.
    virtual uint32_t* mapCoverage(size_t words) = 0;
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
#ifdef VMOD_VULKAN
bool preferStrips(int passes, int workers);
#endif
#ifdef VMOD_WEB_HELPERS
bool canPaintOnWorkers(double edgeStrength);
#endif
#ifdef VMOD_PARTICLES
int particleMode();
bool mapParticles(vsfm::particles::Packet&, size_t bytes);
#ifndef __EMSCRIPTEN__
bool mapParticleSurface(const vsfm::particles::Config&, vsfm::particles::Packet&);
#endif
bool runParticles(const vsfm::particles::Config&, vsfm::particles::Packet&,
                  const std::function<void()>& preserve);
void rejectParticles(bool lost=false);
#endif
#ifdef __EMSCRIPTEN__
// Compact Gaussian jobs use one input byte and two scratch bytes per
// pixel. Only enlarge the batch if its largest single job already needs
// that power-of-two allocation on WebGPU. reserve() creates a readback
// half as large, and one pair at a time uses the shared scratch plane.
// Keep the existing small-job budget and cap staging at three MiB.
inline bool webGaussianExtent(int w, int h)
{
    return w>0 && w<=2048 && h>0 && h<=1024 && ((w+3)/4)*h<=262144;
}
inline unsigned webGaussianBudget(unsigned plane)
{
    unsigned capacity=131072;
    while(capacity<3*plane) capacity*=2;
    // A compact dispatch can also stream pairs, reusing one input
    // and one scratch plane. Three planes and up to 129 tap words
    // must fit in the smaller storage half of the same allocation.
    if(plane>32768 && 3*plane+129<=3*capacity/4) return 3*capacity/4;
    const unsigned prefix=capacity-2*plane;
    return prefix<capacity/2 ? prefix : capacity/2;
}
bool webGaussianBatch();
int webGaussianCanvas();
bool webGaussianAuto();
bool packCanvasGaussian(const Job& job, uint32_t* dst);
bool runWebGaussians(const Job* jobs, int count);
// The light of glows and rays (web/light.mjs). Words of 32 bits; `field` is how many the device works in.
struct LightPass { uint32_t shader, x, y, spare, values[20]; };
struct LightJob
{
    const void* parts[2];         // what goes up, how many words, and where to
    uint32_t words[2], at[2];
    uint32_t field;
    const LightPass* passes;
    uint32_t count;
    uint32_t from, out;           // what comes back, and
    void* to;                     // where to
};
static_assert(sizeof(LightPass)==96 && sizeof(LightJob)==48,"layout of light.mjs");
// (the steps of a lens, for two and for four numbers to a pixel)
enum LensStep : uint32_t { LensPairs = 7, LensFours = 12 };
// cost: microseconds that the CPU would take, about
bool webLightAvailable(double cost);
bool runWebLight(const LightJob& job);
bool webGridAvailable(uint64_t work);
// Whole frames (web/frame.mjs). device: its number, another for each that is chosen, and 0 for none. always: every frame goes there
struct WebFrames { uint32_t device; bool always; };
WebFrames webFrames();
bool webFramesReady();            // with its shaders, which it begins to make when this is first asked
void restWebFrames();             // it gives its memory back until the next frame
// packet: a canvas::Header with so many passes. whole: it is all of the frame, which may stay there. film: over one of a film.
// 2: it stayed, and the CPU has no picture of it. 1: it is back. 0: not there
int runWebFrame(void* packet, uint32_t passes, bool whole, bool film);
bool webFrameKept();              // the last one stayed
bool webFrameLog(const char* text); // for a page that has set Module.vmodFrameLog. nullptr: is there one?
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
    const uint32_t* draw(const NoiseJob& job, const unsigned char* coverage, ptrdiff_t stride, bool vectorCPU);
};
#endif

} // namespace vmod
