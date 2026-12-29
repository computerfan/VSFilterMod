#include "Device.h"
#include "../libass-vmod.h"
#include <algorithm>
#include <atomic>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <vector>
#ifdef VMOD_VULKAN
#include <cmath>
#include "../../subtitles/NoiseShared.h"
#endif
#ifdef __EMSCRIPTEN__
#include <emscripten.h>
#ifdef VMOD_WEB_HELPERS
#include <emscripten/threading.h>
#include "../platform/WebPool.h"
#endif
#endif

namespace vmod {
namespace {

#ifdef __EMSCRIPTEN__
extern "C" int vmod_run_webgpu(uint32_t* data, size_t words, const Pass* passes, int count);
extern "C" int vmod_run_grid(const void* batch, int background);
#ifdef VMOD_PARTICLES
extern "C" int vmod_run_particles(const void* config, const void* jobs, const void* atlas,
                                  const void* bins, void* pixels, int background);
#endif
EM_JS(int, web_backend, (), {
    const gpu = Module['vmodGpu'];
    if (!gpu) return 0;
    if (!gpu.webgpu) return 1;
    // A cached pre-packing JS module still needs one word per sample.
    // Never send the extended picture layout to cached pre-crop JS.
    if (gpu.grid?.pictureWords === 14)
        return gpu.particles?.jobWords === 16 && gpu.particles.configWords === 15 ? 5 : 4;
    return gpu.pairedEdges ? 3 : 2;
});
EM_JS(int, run_webgl, (uint32_t* data, size_t words, const Pass* passes, int count), {
    const gpu = Module['vmodGpu'];
    if (!gpu) return 0;
    try {
        return gpu.run(HEAPU8, data, words, passes, count) ? 1 : 0;
    } catch (e) {
        gpu.error = String(e);
        return 0;
    }
});

// WebGPU edge jobs use two 12-bit samples per 32-bit storage word.
// Keep each row independent, with a zero in the unused high lane.
// Wasm is little-endian. memcpy allows unaligned reads on odd rows.
void packEdges(const Job& j, uint32_t* dst)
{
    const unsigned shift=j.plane*8;
    for(int y=0; y<j.h; ++y)
    {
        const size_t row=size_t(y)*j.w;
        int x=0;
        if(j.fine)
        {
            for(; x+1<j.w; x+=2)
            {
                uint32_t v;
                memcpy(&v,j.fine+row+x,sizeof(v));
                *dst++=((v+0x00080008u)>>4)&0x0fff0fffu;
            }
            if(x<j.w) *dst++=(j.fine[row+x]+8u)>>4;
        }
        else
        {
            for(; x+1<j.w; x+=2)
            {
                uint32_t v;
                memcpy(&v,j.pixels+2*(row+x),sizeof(v));
                *dst++=((v>>shift)&0x00ff00ffu)<<4;
            }
            if(x<j.w) *dst++=j.pixels[2*(row+x)+j.plane]<<4;
        }
    }
}

void unpackEdges(const Job& j, const uint32_t* src)
{
    const unsigned shift=j.plane*8, mask=0x00ff00ffu<<shift;
    for(int y=0; y<j.h; ++y)
    {
        const size_t row=size_t(y)*j.w;
        int x=0;
        for(; x+1<j.w; x+=2)
        {
            const uint32_t v=*src++;
            unsigned char* p=j.pixels+2*(row+x);
            uint32_t old;
            memcpy(&old,p,sizeof(old));
            const uint32_t value=(old&~mask)|((((v+0x00080008u)>>4)<<shift)&mask);
            memcpy(p,&value,sizeof(value));
            if(j.fine)
            {
                const uint32_t fine=v<<4;
                memcpy(j.fine+row+x,&fine,sizeof(fine));
            }
        }
        if(x<j.w)
        {
            const uint32_t v=*src++;
            j.pixels[2*(row+x)+j.plane]=(unsigned char)((v+8)>>4);
            if(j.fine) j.fine[row+x]=(unsigned short)(v<<4);
        }
    }
}

class WebDevice : public Device
{
    const int type;
#ifdef VMOD_PARTICLES
    std::unique_ptr<vsfm::particles::Job[]> jobs;
    std::unique_ptr<uint32_t[]> bins, pixels;
    size_t capacity = 0;
#endif
public:
    explicit WebDevice(int backend) : type(backend) {}
    const char* name() const override { return type>=2 ? "WebGPU" : "WebGL 2"; }
#ifdef VMOD_PARTICLES
    bool supportsParticles() const override { return type>=5; }
    bool mapParticles(vsfm::particles::Packet& d, size_t bytes) override
    {
        if(!supportsParticles() || !bytes || bytes>vsfm::particles::MaxPixels*4) return false;
        if(!jobs) jobs.reset(new vsfm::particles::Job[vsfm::particles::MaxJobs]);
        if(!bins) bins.reset(new uint32_t[vsfm::particles::MaxBins]);
        if(capacity<bytes)
        {
            pixels.reset(new uint32_t[bytes/4]);
            capacity=bytes;
        }
        d.jobs=jobs.get();
        d.bins=bins.get();
        d.pixels=pixels.get();
        d.screenBytes=capacity;
        return true;
    }
    bool particles(const vsfm::particles::Config& c, vsfm::particles::Packet& d, bool background,
                   const std::function<void()>&) override
    {
        if(c.rotated || c.side!=vsfm::particles::Side || d.jobs!=jobs.get() || d.bins!=bins.get() ||
           d.pixels!=pixels.get() || capacity<size_t(c.width)*c.height*4) return false;
        const int ok=vmod_run_particles(&c,d.jobs,d.atlas.get(),d.bins,d.pixels,background);
        if(ok<0) rejectParticles(ok==-2);
        return ok>0; // zero while compiling in automatic mode
    }
#endif
    bool run(uint32_t* data, size_t words, const Pass* p, int n) override
    {
        if(type>=2) return vmod_run_webgpu(data, words, p, n) != 0;
        return run_webgl(data, words, p, n) != 0;
    }
};
#endif

} // namespace

class Gpu
{
public:
    std::unique_ptr<Device> device;
    int mode;
    std::atomic<uint32_t> dispatched{0}, fallback{0};
    std::atomic<bool> failed{false};
#ifdef VMOD_PARTICLES
    std::atomic<bool> particlesFailed{false};
#endif
    std::mutex busy;
    std::vector<uint32_t> data;
#ifdef __EMSCRIPTEN__
    bool pairedEdges = false;
    bool grids = false;
    int firstGpuEdge() const { return pairedEdges ? 24 : 48; }
#endif

    // Host auto mode defers Vulkan until a job passes the CPU/GPU
    // thresholds. The public C API still probes availability immediately.
#ifdef VMOD_VULKAN
    std::atomic<bool> pending{false};

    // Caller owns busy. Publish the pointer only after a successful open.
    bool ensureLocked()
    {
        if(pending)
        {
            try { device=openVulkan(); }
            catch(...) {}
            if(!device) failed=true;
            pending=false;
        }
        return !failed && device;
    }

#else
    bool ensureLocked() const { return !failed && device; }
#endif

    bool active() const
    {
#ifdef VMOD_VULKAN
        if(pending) return false;
#endif
        return !failed && device;
    }

    explicit Gpu(int mode, bool defer=false) : mode(mode)
    {
#ifdef __EMSCRIPTEN__
        if(const int type=web_backend())
        {
            device.reset(new WebDevice(type));
            pairedEdges=type>=3;
            grids=type>=4;
        }
#elif defined(VMOD_VULKAN)
        if(defer) pending=true;
        else device=openVulkan();
#endif
    }

    bool eligible(const Job& j) const
    {
        if(failed.load(std::memory_order_relaxed) || j.w<=0 || j.h<=0 || j.w>32768 || j.h>32768 ||
           j.passCount()>256 || j.radius>128 || (!j.edgeBlur() && (!j.radius || j.divisor<=0))) return false;
        const uint32_t n = uint32_t(j.w)*j.h;
        if(n>16u*1024*1024) return false;
#ifdef __EMSCRIPTEN__
        // Packing reads each complete row. Keep cropped inputs on the CPU.
        if(pairedEdges && j.edgeBlur() && (j.from || j.to)) return false;
#endif
        // The CPU uses sliding box sums for Gaussian blur. A single
        // transfer round trip costs more than that filter on a desktop.
        // Amortize it over many edge passes in automatic mode.
        if(mode!=1) return true;
#ifdef __EMSCRIPTEN__
        // Count samples across the whole job. WebGPU sends half as much
        // data per row and has lower dispatch costs than WebGL readback.
        const uint64_t work=uint64_t(n)*j.edges;
        if(j.edges < firstGpuEdge()) return false;
#ifdef VMOD_WEB_HELPERS
        // The passes skip what is even and share out the rest. From four
        // threads on they are done before the GPU's result can be read.
        if(vsfm::WebWorkers().Capacity()>=4) return false;
#endif
        if(pairedEdges) return work>=24u*1024*1024;
        return n>=512u*1024 && work>=96u*1024*1024;
#else
        return j.edges>=24 && n>=(j.edges>=40 ? 65536u : 262144u);
#endif
    }

    bool process(const Job& j)
    {
        uint32_t n=uint32_t(j.w)*j.h;
#ifdef __EMSCRIPTEN__
        const bool paired=pairedEdges && j.edgeBlur();
        if(paired) n=uint32_t((j.w+1)/2)*j.h;
#endif
        const unsigned extra = j.edgeBlur() ? 0 : j.radius+1;
        data.resize(n+extra);
#ifdef __EMSCRIPTEN__
        if(paired) packEdges(j,data.data());
        else
#endif
        for(int y=0; y<j.h; ++y)
        {
            const size_t row=size_t(y)*j.w;
            uint32_t* dst=data.data()+row;
            int a=j.from ? std::max(0,std::min(j.w,j.from[y])) : 0;
            int b=j.to ? std::max(a,std::min(j.w,j.to[y])) : j.w;
            std::fill(dst,dst+a,0);
            std::fill(dst+b,dst+j.w,0);
            if(j.fine)
            {
                const unsigned short* in=j.fine+row;
                const unsigned shift=j.edgeBlur() ? 4 : 2, bias=1u<<(shift-1);
                for(int x=a; x<b; ++x) dst[x]=(in[x]+bias)>>shift;
            }
            else
            {
                const unsigned char* in=j.pixels+row*2+j.plane;
                const unsigned shift=j.edgeBlur() ? 4 : 0;
                for(int x=a; x<b; ++x) dst[x]=unsigned(in[2*x])<<shift;
            }
        }
        for(unsigned i=0; i<extra; ++i) data[n+i]=j.tap[i];
        const unsigned w=j.w, h=j.h, other=n+extra, fine=j.fine ? 1u : 0u;
        const int count=j.passCount();
        std::vector<Pass> passes(count);
        if(j.edgeBlur())
        {
            // The fractional pair runs after all whole passes, before
            // converting the intermediate coverage to 8-bit values.
            for(int i=0; i<count; ++i)
            {
                const unsigned op=i<j.edges ? 2u : 4u+(i-j.edges);
                passes[i]={w,h,i%2 ? other : 0,i%2 ? 0 : other,op,unsigned(j.side),unsigned(j.loss),fine,1.f};
            }
        }
        else
        {
            const unsigned rx=j.direction==2 ? 0 : j.radius, ry=j.direction==1 ? 0 : j.radius;
            passes[0]={w,h,0,other,0,rx,0,fine,(fine ? 1.f : 64.f)/(rx ? j.divisor : 1)};
            passes[1]={w,h,other,0,1,ry,0,fine,1.f/(64.f*(ry ? j.divisor : 1))};
        }
        if(!device->run(data.data(),data.size(),passes.data(),count))
        {
            failed=true;
            return false;
        }

#ifdef __EMSCRIPTEN__
        if(paired) unpackEdges(j,data.data());
        else
#endif
        for(uint32_t i=0; i<n; ++i)
        {
            const uint32_t v=data[i];
            j.pixels[2*i+j.plane]=(unsigned char)(j.edgeBlur() ? (v+8)>>4 : v);
            if(j.fine) j.fine[i]=(unsigned short)(j.edgeBlur() ? v<<4 : v>>8);
        }
        dispatched.fetch_add(count,std::memory_order_relaxed);
        return true;
    }
};

#ifdef VMOD_VULKAN
namespace {
// Fold the Z coordinate into four gradient nibbles per lattice entry, as
// in the VSFilterMod GPU worker. The DLL shares its normal Vulkan queue
// and buffers with the coverage passes. No helper process is required.
struct NoiseInput
{
    NoiseJob job;
    double depth[8][2];
    uint32_t pair[256], corners[8][256];

    explicit NoiseInput(const NoiseJob& j) : job(j)
    {
        for(int i=0; i<256; ++i) pair[i]=s_perm[i] | (s_perm[i+1]<<8);
        double z=j.z;
        for(int k=0; k<8; ++k)
        {
            if(k==6) z=j.z+1.9;
            const double f=floor(z), t=z-f;
            const unsigned cell=int(f)&255;
            depth[k][0]=t;
            depth[k][1]=nfade(t);
            for(int i=0; i<256; ++i)
            {
                const unsigned a=s_perm[i]+cell, b=s_perm[i+1]+cell;
                corners[k][i]=(s_perm[a]&15) | ((s_perm[b]&15)<<4) |
                              ((s_perm[a+1]&15)<<8) | ((s_perm[b+1]&15)<<12);
            }
            z=z*1.6+5.3;
        }
    }
};
static_assert(sizeof(NoiseJob)==160 && sizeof(NoiseInput)==9504,"noise.comp storage layout");

bool dense(const NoiseJob& j, const unsigned char* coverage, ptrdiff_t pitch)
{
    int count=0;
    for(int y=0; y<16; ++y)
    {
        const auto* row=coverage + pitch*((2*y+1)*j.h/32);
        for(int x=0; x<32; ++x) count+=row[2*((2*x+1)*j.w/64)]!=0;
    }
    return count>=192;
}
} // namespace

NoisePixels::~NoisePixels()
{
    if(locked) locked->busy.unlock();
}

const uint32_t* NoisePixels::draw(const NoiseJob& j, const unsigned char* coverage, ptrdiff_t stride)
{
    Gpu* gpu=currentGpu();
    if(!gpu || gpu->failed || !j.w || !j.h ||
       j.w>32768 || j.h>32768 || j.w*j.h>16u*1024*1024 ||
       j.stops<2 || j.stops>8 || j.kind>1 || j.screen>1 ||
       !j.octaves || j.octaves>6 || !(j.scale>=.5) || !j.stretch) return nullptr;
    // Keep the floor -> int conversions in every octave in range.
    const double radius=fabs(j.x)+j.w+fabs(j.y)+j.h;
    const double bound=(radius*(1+1/fabs(j.stretch))+fabs(j.offset))/j.scale +
       fabs(j.seedX)+fabs(j.seedY)+fabs(j.z)+2*fabs(j.warp)+64;
    if(!(bound<=25000000) || !std::isfinite(j.cosine+j.sine+j.contrast)) return nullptr;
    // Sparse text and a small number of unwarped AVX2 octaves finish
    // before a round trip. Prefer the GPU for the more expensive fields.
    if(gpu->mode==1)
    {
        const uint32_t pixels=j.w*j.h;
        if(pixels<65536) return nullptr;
        if(j.scale>=40 && !j.warp)
        {
            if(j.octaves<3 || (j.octaves==3 && pixels<786432)) return nullptr;
        }
        if(!dense(j,coverage,stride)) return nullptr;
    }

    if(locked) return nullptr;
    std::unique_lock<std::mutex> guard(gpu->busy,std::try_to_lock);
    if(!guard.owns_lock() || !gpu->ensureLocked() || !gpu->device->supportsNoise()) return nullptr;
    try
    {
        constexpr uint32_t words=sizeof(NoiseInput)/sizeof(uint32_t);
        const NoiseInput input(j);
        const Pass pass{j.w,j.h,0,words,3,0,0,0,1.f};
        if(const auto* pixels=gpu->device->runNoise(&input,words,pass))
        {
            gpu->dispatched.fetch_add(1,std::memory_order_relaxed);
            locked=gpu;
            guard.release(); // NoisePixels keeps this buffer until the mixer returns.
            return pixels;
        }
        gpu->failed=true;
    }
    catch(...) {}
    gpu->fallback.fetch_add(1,std::memory_order_relaxed);
    return nullptr;
}
#endif

#ifdef VMOD_PARTICLES
int particleMode()
{
    Gpu* gpu = currentGpu();
    if(!gpu || gpu->failed || gpu->particlesFailed) return 0;
#ifdef VMOD_VULKAN
    // Client::Begin checks density before mapParticles opens a device.
    if(gpu->pending) return gpu->mode;
#endif
    return gpu->device && gpu->device->supportsParticles() ? gpu->mode : 0;
}

void rejectParticles(bool lost)
{
    Gpu* gpu = currentGpu();
    if(!gpu) return;
    if(lost) gpu->failed=true;
    if(!gpu->particlesFailed.exchange(true)) gpu->fallback.fetch_add(1,std::memory_order_relaxed);
}

bool mapParticles(vsfm::particles::Packet& packet, size_t bytes)
{
    Gpu* gpu = currentGpu();
    if(!particleMode()) return false;
    std::unique_lock<std::mutex> guard(gpu->busy,std::try_to_lock);
    if(!guard.owns_lock() || !gpu->ensureLocked() || !gpu->device->supportsParticles()) return false;
    try { return gpu->device->mapParticles(packet,bytes); }
    catch(...) { rejectParticles(); return false; }
}

bool runParticles(const vsfm::particles::Config& config, vsfm::particles::Packet& packet,
                  const std::function<void()>& preserve)
{
    Gpu* gpu = currentGpu();
    if(!particleMode() || !vsfm::particles::Valid(config)) return false;
    std::unique_lock<std::mutex> guard(gpu->busy,std::try_to_lock);
    if(!guard.owns_lock() || !gpu->ensureLocked() || !gpu->device->supportsParticles()) return false;
    try
    {
        if(!gpu->device->particles(config,packet,gpu->mode==VMOD_GPU_AUTO,preserve)) return false;
        gpu->dispatched.fetch_add(config.maskRows ? 2 : 1,std::memory_order_relaxed);
        return true;
    }
    catch(...) { rejectParticles(); }
    return false;
}
#endif

std::shared_ptr<Gpu> openGpu(int mode)
{
    if(!mode) return {};
    try
    {
        auto gpu=std::make_shared<Gpu>(mode);
        if(gpu->device) return gpu;
    }
    catch(...) {}
    return {};
}

std::shared_ptr<Gpu> hostGpu()
{
    const char* mode=std::getenv("LIBASS_VMOD_GPU");
    if(!mode) return {};
#ifdef VMOD_VULKAN
    if(!strcmp(mode,"auto"))
    {
        try { return std::make_shared<Gpu>(VMOD_GPU_AUTO,true); }
        catch(...) { return {}; }
    }
#else
    if(!strcmp(mode,"auto")) return openGpu(1);
#endif
    if(!strcmp(mode,"on")) return openGpu(2);
    return {};
}
const char* gpuName(const Gpu* gpu) { return gpu && gpu->active() ? gpu->device->name() : "CPU"; }
uint32_t gpuFeatures(const Gpu* gpu)
{
    if(!gpu || !gpu->active()) return 0;
    uint32_t features=VMOD_GPU_BLUR | VMOD_GPU_EDGES;
#ifdef __EMSCRIPTEN__
    if(gpu->grids) features|=VMOD_GPU_GRID;
#endif
#ifdef VMOD_VULKAN
    if(gpu->device->supportsNoise()) features|=VMOD_GPU_NOISE;
#endif
#ifdef VMOD_PARTICLES
    if(!gpu->particlesFailed && gpu->device->supportsParticles()) features|=VMOD_GPU_PARTICLES;
#endif
    return features;
}
uint32_t gpuPasses(const Gpu* gpu) { return gpu ? gpu->dispatched.load() : 0; }
uint32_t gpuFallbacks(const Gpu* gpu) { return gpu ? gpu->fallback.load() : 0; }

#ifdef __EMSCRIPTEN__
bool webGridAvailable(uint64_t work)
{
    Gpu* gpu=currentGpu();
    return gpu && gpu->grids && !gpu->failed &&
        (gpu->mode!=1 || work>=4u*1024*1024);
}

bool runWebGrid(const void* batch, int count, bool shortJob)
{
    Gpu* gpu=currentGpu();
    if(!gpu || !gpu->grids || gpu->failed) return false;
    const int result=vmod_run_grid(batch, shortJob && gpu->mode==1);
    if(result>0) gpu->dispatched.fetch_add(count,std::memory_order_relaxed);
    else if(result<0)
    {
        gpu->fallback.fetch_add(1,std::memory_order_relaxed);
        gpu->grids=false;
        // A failed formula leaves the coverage pipeline usable. Device
        // loss invalidates both and must only count as one fallback.
        if(result == -2) gpu->failed=true;
    }
    return result>0;
}
#endif

#ifdef VMOD_WEB_HELPERS
// Forced coverage and any possible automatic dispatch stay on the
// owner. Only it has the JSPI stack and the device's JavaScript objects.
bool canPaintOnWorkers(double edgeStrength)
{
    Gpu* gpu = currentGpu();
    return !gpu || gpu->failed || (gpu->mode==1 && edgeStrength<gpu->firstGpuEdge());
}
#endif

bool accelerate(const Job& job)
{
#ifdef VMOD_WEB_HELPERS
    if(!emscripten_is_main_runtime_thread()) return false;
#endif
    Gpu* gpu=currentGpu();
    if(!gpu || !gpu->eligible(job)) return false;
    std::unique_lock<std::mutex> lock(gpu->busy,std::try_to_lock);
    if(!lock.owns_lock() || !gpu->ensureLocked()) return false;
    try { if(gpu->process(job)) return true; }
    catch(...) {}
    gpu->fallback.fetch_add(1,std::memory_order_relaxed);
    return false;
}
} // namespace vmod
