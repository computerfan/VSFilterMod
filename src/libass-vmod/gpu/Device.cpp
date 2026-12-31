#include "Device.h"
#include "../../subtitles/EdgeSamples.h"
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
#ifdef __wasm_simd128__
#include <wasm_simd128.h>
#endif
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
extern "C" int vmod_run_light(const void* job, int background);
extern "C" int vmod_run_frame(void* packet, int whole, int film);
EM_JS(int, web_frames, (), {
    const f = Module['vmodGpu']?.frame;
    if(!f || f.error || f.lost || f.use === false) return 0;
    f.kept = null;
    return 2 * f.id + (f.use === true);
});
EM_JS(int, web_frames_ready, (), {
    const f = Module['vmodGpu'].frame;
    f.prepare();
    return f.ready || f.use === true ? 1 : 0;
});
EM_JS(void, web_frames_rest, (), { Module['vmodGpu']?.frame?.rest(); });
EM_JS(int, web_kept, (), { return Module['vmodGpu']?.frame?.kept ? 1 : 0; });
EM_JS(int, web_log, (const char* text), { const f = Module['vmodFrameLog']; if(f && text) f(UTF8ToString(text)); return f ? 1 : 0; });
EM_JS(int, web_light, (), { return Module['vmodGpu']?.light ? 1 : 0; });
#ifdef VMOD_PARTICLES
extern "C" int vmod_run_particles(const void* config, const void* jobs, const void* atlas,
                                  const void* bins, void* pixels, int background);
#endif
EM_JS(int, web_gaussian_canvas, (), {
    const p = Module['vmodPresenter'];
    const gpu = Module['vmodGpu'];
    if (!p?.webgpu || p.error || !gpu?.webgpu || gpu.error) return 0;
    // Compile on the first eligible automatic opportunity only. That
    // frame stays on the CPU and does not wait for setup or readback.
    if (!p.gaussian && !p.requested && !gpu.direct && p.prepare) {
        p.requested = true;
        p.prepare(gpu,true).catch(() => {});
    }
    const gaussian=p.gaussian;
    return gaussian ? (gaussian.upload ? 2 : 1) : 0;
});
EM_JS(int, web_backend, (), {
    const gpu = Module['vmodGpu'];
    if (!gpu) return 0;
    if (!gpu.webgpu) return 1;
    // A cached pre-packing JS module still needs one word per sample.
    // Never send the extended picture layout to cached pre-crop JS.
    if (gpu.grid?.pictureWords === 14) {
        if (gpu.particles?.jobWords !== 16 || gpu.particles.configWords !== 15) return 4;
        return gpu.gaussianBytes === 1 ? (gpu.gaussianBatch === 1 ? 7 : 6) : 5;
    }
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

#endif

#if defined(__EMSCRIPTEN__) || defined(VMOD_VULKAN)
// WebGPU and little-endian Vulkan edge jobs use two 12-bit samples per 32-bit storage word.
// Keep each row independent, with a zero in the unused high lane.
void packEdges(const Job& j, uint32_t* dst)
{
    const size_t pitch=(j.w+1)/2;
    for(int y=0; y<j.h; ++y, dst+=pitch)
    {
        const size_t row=size_t(y)*j.w;
        if(j.w&1) dst[pitch-1]=0;
        vsfm::PackEdgeRow(dst,j.pixels+2*row,j.fine ? j.fine+row : nullptr,j.plane,j.w);
    }
}

void unpackEdges(const Job& j, const uint32_t* src)
{
    const size_t pitch=(j.w+1)/2;
    for(int y=0; y<j.h; ++y, src+=pitch)
    {
        const size_t row=size_t(y)*j.w;
        vsfm::UnpackEdgeRow(j.pixels+2*row,j.fine ? j.fine+row : nullptr,src,j.plane,j.w);
    }
}

#endif

#ifdef __EMSCRIPTEN__
// WebGPU ordinary Gaussian masks need only one byte per sample in
// either direction. Match the scalar path's row bounds and zero padding.
// Unpack only after successful execution, leaving CPU fallback intact.
template<bool pack> void gaussianBytes(const Job& j, uint32_t* data)
{
    const int pitch=(j.w+3)/4;
    for(int y=0; y<j.h; ++y)
    {
        auto* row=reinterpret_cast<unsigned char*>(data+size_t(y)*pitch);
        auto* pixels=j.pixels+size_t(y)*j.w*2;
        int x=0, end=j.w;
        if(pack)
        {
            if(j.from) x=std::max(0,std::min(j.w,j.from[y]));
            if(j.to) end=std::max(x,std::min(j.w,j.to[y]));
            std::memset(row,0,x);
            std::memset(row+end,0,4*pitch-end);
        }
#ifdef __wasm_simd128__
        for(; x+16<=end; x+=16)
        {
            auto* p=pixels+2*x;
            const auto a=wasm_v128_load(p), b=wasm_v128_load(p+16);
            if(pack)
                wasm_v128_store(row+x,j.plane ?
                    wasm_i8x16_shuffle(a,b,1,3,5,7,9,11,13,15,17,19,21,23,25,27,29,31) :
                    wasm_i8x16_shuffle(a,b,0,2,4,6,8,10,12,14,16,18,20,22,24,26,28,30));
            else
            {
                const auto v=wasm_v128_load(row+x);
                const auto mask=wasm_i16x8_splat(j.plane ? -256 : 255);
                const auto lo=wasm_i8x16_shuffle(v,v,0,0,1,1,2,2,3,3,4,4,5,5,6,6,7,7);
                const auto hi=wasm_i8x16_shuffle(v,v,8,8,9,9,10,10,11,11,12,12,13,13,14,14,15,15);
                wasm_v128_store(p,wasm_v128_bitselect(lo,a,mask));
                wasm_v128_store(p+16,wasm_v128_bitselect(hi,b,mask));
            }
        }
#endif
        for(; x<end; ++x)
        {
            if(pack) row[x]=pixels[2*x+j.plane];
            else pixels[2*x+j.plane]=row[x];
        }
    }
}

class WebDevice : public Device
{
    const int type;
    std::vector<uint32_t> data;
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
    uint32_t* mapCoverage(size_t words) override
    {
        data.resize(words);
        return data.data();
    }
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
    bool pairedEdges = false;
#ifdef __EMSCRIPTEN__
    bool lights = false, grids = false, byteGaussian = false, batchGaussian = false;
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
            lights=grids && web_light();
            byteGaussian=type>=6;
            batchGaussian=type>=7;
        }
#elif defined(VMOD_VULKAN)
        const uint16_t one=1;
        const char* pack=std::getenv("LIBASS_VMOD_PACKED_EDGES");
        pairedEdges=*reinterpret_cast<const unsigned char*>(&one)==1 && (!pack || strcmp(pack,"0")!=0);
        if(defer) pending=true;
        else device=openVulkan();
#endif
    }

    bool eligible(const Job& j, bool presenter=false) const
    {
        if(failed.load(std::memory_order_relaxed) || j.w<=0 || j.h<=0 || j.w>32768 || j.h>32768 ||
           j.passCount()>256 || j.radius>128 || (!j.edgeBlur() && (!j.radius || j.divisor<=0))) return false;
        const uint32_t n = uint32_t(j.w)*j.h;
        if(n>16u*1024*1024) return false;
        // Packing reads each complete row. Keep cropped inputs on the CPU.
        if(pairedEdges && j.edgeBlur() && (j.from || j.to)) return false;
        // The CPU uses sliding box sums for Gaussian blur. A single
        // transfer round trip costs more than that filter on a desktop.
        // Amortize it over many edge passes in automatic mode.
        if(mode!=1 || presenter) return true;
#ifdef __EMSCRIPTEN__
        // Count samples across the whole job. WebGPU sends half as much
        // data per row and has lower dispatch costs than WebGL readback.
        const uint64_t work=uint64_t(n)*j.edges;
        if(j.edges < firstGpuEdge()) return false;
        // Browser dispatch and readback include a fixed round trip
        // even on a small mask. Keep short chains on a full tile pool.
        if(j.edgeWorkers>=4 && j.edges<=64) return false;
        if(pairedEdges) return work>=24u*1024*1024;
        return n>=512u*1024 && work>=96u*1024*1024;
#else
        return j.edges>=24 && n>=(j.edges>=40 ? 65536u : 262144u);
#endif
    }

    bool process(const Job& j)
    {
        uint32_t n=uint32_t(j.w)*j.h;
        const bool paired=pairedEdges && j.edgeBlur();
#ifdef VMOD_VULKAN
        if(j.batch)
        {
            const EdgeBatch& b=*j.batch;
            const unsigned meta=b.tiles*5, other=meta+b.words;
            auto* data=device->mapCoverage(other);
            if(!data) return false;
            b.pack(data);
            std::vector<Pass> seq(j.edges);
            for(int i=0; i<j.edges; ++i)
                seq[i]={unsigned(j.w),unsigned(j.h),i%2 ? other : meta,i%2 ? meta : other,
                        6u,b.active[i/EdgeBatch::Period],unsigned(j.loss),2u,1.f};
            if(!device->run(data,other,seq.data(),j.edges)) { failed=true; return false; }
            b.unpack(data);
            dispatched.fetch_add(j.edges,std::memory_order_relaxed);
            return true;
        }
#endif
        if(paired) n=uint32_t((j.w+1)/2)*j.h;
#ifdef __EMSCRIPTEN__
        const bool compact=byteGaussian && !j.edgeBlur() && !j.fine;
        if(compact) n=uint32_t((j.w+3)/4)*j.h;
#endif
        const unsigned extra = j.edgeBlur() ? 0 : j.radius+1;
        uint32_t* const data=device->mapCoverage(n+extra);
        if(!data) return false;
#if defined(__EMSCRIPTEN__) || defined(VMOD_VULKAN)
        if(paired) packEdges(j,data);
#ifdef __EMSCRIPTEN__
        else if(compact) gaussianBytes<true>(j,data);
#endif
        else
#endif
        for(int y=0; y<j.h; ++y)
        {
            const size_t row=size_t(y)*j.w;
            uint32_t* dst=data+row;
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
        const unsigned w=j.w, h=j.h, other=n+extra;
        unsigned fine=j.fine ? 1u : 0u;
#ifdef VMOD_VULKAN
        if(paired) fine|=2u;
#endif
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
#ifdef __EMSCRIPTEN__
            if(compact) passes[0].fine=passes[1].fine=4u;
#endif
        }
        if(!device->run(data,n+extra,passes.data(),count))
        {
            failed=true;
            return false;
        }

#if defined(__EMSCRIPTEN__) || defined(VMOD_VULKAN)
        if(paired) unpackEdges(j,data);
#ifdef __EMSCRIPTEN__
        else if(compact) gaussianBytes<false>(j,data);
#endif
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

int coveredSites(const NoiseJob& j, const unsigned char* coverage, ptrdiff_t pitch)
{
    int count=0;
    for(int y=0; y<16; ++y)
    {
        const auto* row=coverage + pitch*((2*y+1)*j.h/32);
        for(int x=0; x<32; ++x) count+=row[2*((2*x+1)*j.w/64)]!=0;
    }
    return count;
}
} // namespace

NoisePixels::~NoisePixels()
{
    if(locked) locked->busy.unlock();
}

const uint32_t* NoisePixels::draw(const NoiseJob& j, const unsigned char* coverage, ptrdiff_t stride, bool vectorCPU)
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
    bool preferHostOnIntegrated=false;
    if(gpu->mode==VMOD_GPU_AUTO)
    {
        const uint32_t pixels=j.w*j.h;
        if(pixels<65536) return nullptr;
        const bool smooth=j.scale>=40 && !j.warp;
        if(smooth && (j.octaves<3 || (j.octaves==3 && pixels<786432))) return nullptr;
        const int sites=coveredSites(j,coverage,stride);
        if(sites<192) return nullptr;
        if(vectorCPU && smooth && j.octaves==4)
        {
            // Estimate how quickly a horizontal group crosses lattice
            // cells after rotation and stretch. Shared cells are cheap
            // on AVX2, and a sparse row can skip entire groups.
            const double step=fabs(j.cosine/j.stretch)+fabs(j.sine);
            if(sites<448 && pixels<786432 && j.scale>=96*step) return nullptr;
            preferHostOnIntegrated=j.scale>=192*step;
        }
    }

    if(locked) return nullptr;
    std::unique_lock<std::mutex> guard(gpu->busy,std::try_to_lock);
    if(!guard.owns_lock() || !gpu->ensureLocked() || !gpu->device->supportsNoise()) return nullptr;
    if(preferHostOnIntegrated && gpu->device->integrated()) return nullptr;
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

#ifndef __EMSCRIPTEN__
// The planner has finished writing the sorted bins at this point. Only
// now is the exact size of the host-visible colour plane known.
bool mapParticleSurface(const vsfm::particles::Config& config, vsfm::particles::Packet& packet)
{
    Gpu* gpu = currentGpu();
    if(!particleMode() || !vsfm::particles::Valid(config)) return false;
    std::unique_lock<std::mutex> guard(gpu->busy,std::try_to_lock);
    if(!guard.owns_lock() || !gpu->ensureLocked() || !gpu->device->supportsParticles()) return false;
    try { return gpu->device->mapParticleSurface(config,packet); }
    catch(...) { rejectParticles(); return false; }
}
#endif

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
bool webGaussianBatch()
{
#ifdef VMOD_WEB_HELPERS
    if(!emscripten_is_main_runtime_thread()) return false;
#endif
    const auto* gpu=currentGpu();
    return gpu && gpu->batchGaussian && gpu->mode!=1 && !gpu->failed;
}

bool webGaussianAuto()
{
#ifdef VMOD_WEB_HELPERS
    if(!emscripten_is_main_runtime_thread()) return false;
#endif
    const auto* gpu=currentGpu();
    return gpu && gpu->batchGaussian && gpu->mode==1 && !gpu->failed;
}

int webGaussianCanvas()
{
    return (webGaussianBatch() || webGaussianAuto()) ? web_gaussian_canvas() : 0;
}

bool packCanvasGaussian(const Job& j, uint32_t* dst)
{
    const auto* gpu=currentGpu();
    if(!gpu || !gpu->eligible(j,true) || j.fine || j.direction || j.edgeBlur() || !webGaussianExtent(j.w,j.h))
        return false;
    gaussianBytes<true>(j,dst);
    std::copy_n(j.tap,j.radius+1,dst+((j.w+3)/4)*j.h);
    return true;
}

// A single round trip, still two independent dispatches per mask. Keep
// the original coverage untouched until the whole readback succeeds.
bool runWebGaussians(const Job* jobs, int count)
{
    if(!webGaussianBatch() || count<1 || count>64) return false;
    auto* gpu=currentGpu();
    std::unique_lock<std::mutex> lock(gpu->busy,std::try_to_lock);
    if(!lock.owns_lock()) return false;
    unsigned words=0, rows=0, largest=0;
    for(int i=0;i<count;++i)
    {
        const Job& j=jobs[i];
        if(!gpu->eligible(j) || j.fine || j.direction || j.edgeBlur() || !webGaussianExtent(j.w,j.h))
            return false;
        const unsigned plane=((j.w+3)/4)*j.h;
        largest=std::max(largest,plane);
        words+=plane+j.radius+1;
        rows+=j.h;
    }
    if(words>webGaussianBudget(largest) || rows>8192) return false;
    try
    {
        auto* data=gpu->device->mapCoverage(words);
        if(!data) return false;
        std::vector<Pass> passes(2*count);
        unsigned pos=0;
        for(int i=0;i<count;++i)
        {
            const Job& j=jobs[i];
            const unsigned w=j.w, h=j.h, r=j.radius, n=((w+3)/4)*h;
            gaussianBytes<true>(j,data+pos);
            std::copy_n(j.tap,r+1,data+pos+n);
            passes[2*i]={w,h,pos,words,0,r,0,4u,64.f/j.divisor};
            passes[2*i+1]={w,h,words,pos,1,r,0,4u,1.f/(64.f*j.divisor)};
            pos+=n+r+1;
        }
        if(gpu->device->run(data,words,passes.data(),2*count))
        {
            for(int i=0;i<count;++i) gaussianBytes<false>(jobs[i],data+passes[2*i].src);
            gpu->dispatched.fetch_add(2*count,std::memory_order_relaxed);
            return true;
        }
        gpu->failed=true;
        gpu->fallback.fetch_add(1,std::memory_order_relaxed);
    }
    catch(...) {} // A staging allocation can retry as individual jobs.
    return false;
}

WebFrames webFrames()
{
#ifndef VMOD_WEB_HELPERS
    const Gpu* gpu=currentGpu();
    if(gpu && gpu->grids && !gpu->failed)
    {
        const uint32_t there=web_frames();
        return {there>>1,(there&1)!=0};
    }
#endif
    return {0,false};
}
bool webFramesReady() { return web_frames_ready()!=0; }
void restWebFrames() { web_frames_rest(); }
bool webFrameKept() { return web_kept()!=0; }
bool webFrameLog(const char* text) { return web_log(text)!=0; }

int runWebFrame(void* packet, uint32_t passes, bool whole, bool film)
{
    Gpu* gpu=currentGpu();
    const int result=vmod_run_frame(packet,whole,film);
    if(result>0) gpu->dispatched.fetch_add(passes,std::memory_order_relaxed);
    else if(result<0)
    {
        gpu->fallback.fetch_add(1,std::memory_order_relaxed);
        if(result==-2) gpu->failed=true;
    }
    return result;
}

bool webLightAvailable(double cost)
{
#ifdef VMOD_WEB_HELPERS
    if(!emscripten_is_main_runtime_thread()) return false;
#endif
    const Gpu* gpu=currentGpu();
    return gpu && gpu->lights && !gpu->failed && cost>=(gpu->mode==1 ? 3000. : 300.);
}

bool runWebLight(const LightJob& job)
{
    Gpu* gpu=currentGpu();
    // (as with the grids: the shaders are made while the CPU goes on, unless the caller has asked for the GPU)
    const int result=vmod_run_light(&job,gpu->mode==1);
    if(result>0) gpu->dispatched.fetch_add(job.count,std::memory_order_relaxed);
    else if(result<0)
    {
        gpu->fallback.fetch_add(1,std::memory_order_relaxed);
        gpu->lights=false;
        if(result==-2) gpu->failed=true;
    }
    return result>0;
}

bool webGridAvailable(uint64_t work)
{
#ifdef VMOD_WEB_HELPERS
    if(!emscripten_is_main_runtime_thread()) return false;
#endif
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

#ifdef VMOD_VULKAN
bool preferStrips(int passes, int workers)
{
    Gpu* gpu = currentGpu();
    if(!gpu || gpu->failed) return true;
#ifndef VMOD_DISABLE_AUTO_STRIPS
    if(gpu->mode == VMOD_GPU_AUTO && workers >= 4 && passes <= 64) return true;
#endif
    return false;
}
#endif

bool accelerate(const Job& job)
{
#ifdef VMOD_WEB_HELPERS
    if(!emscripten_is_main_runtime_thread()) return false;
#endif
    Gpu* gpu=currentGpu();
    if(!gpu || !gpu->eligible(job)) return false;
#ifdef VMOD_VULKAN
    if(job.batch && !gpu->pairedEdges) return false;
#endif
    std::unique_lock<std::mutex> lock(gpu->busy,std::try_to_lock);
    if(!lock.owns_lock())
    {
#ifdef VMOD_VULKAN
        if(job.batch && job.batch->contended) *job.batch->contended = true;
#endif
        return false;
    }
    if(!gpu->ensureLocked()) return false;
#ifdef VMOD_VULKAN
    // The CPU tiles skip flat interiors and can run independent outlines
    // concurrently. A shared-memory GPU still has to drain each full
    // coverage plane. Leave longer chains and explicit requests alone.
    if(gpu->mode==VMOD_GPU_AUTO && job.edgeWorkers>=2 && job.edges<=64 && gpu->device->integrated())
        return false;
#endif
    try { if(gpu->process(job)) return true; }
    catch(...) {}
    gpu->fallback.fetch_add(1,std::memory_order_relaxed);
    return false;
}
} // namespace vmod
