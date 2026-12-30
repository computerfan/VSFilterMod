#pragma once
#include "../ComputeSession.h"
#include "../NoiseProtocol.h"
#include "../NoiseShared.h"
#include "../../../tools/compute/Vulkan.h"
#include <gl/GL.h>
#include <cmath>
#include <memory>

namespace vsfm {
namespace gpu {
// Z is constant across the image. Fold both lookups through Z into a
// per-octave table. Each word contains the four Y/Z gradient nibbles at
// one X, so the shader needs just one X pair and two corner words.
struct NoiseInput
{
    uint32_t p[Params];
    double depth[8][2]; // z fraction and its fade
    uint32_t pair[256];
    uint32_t corners[8][256];

    explicit NoiseInput(const uint32_t* values)
    {
        memcpy(p,values,sizeof p);
        for(int i=0; i<256; ++i) pair[i] = s_perm[i] | (s_perm[i+1]<<8);
        double base;
        memcpy(&base,p+34,sizeof base);
        double z = base;
        // The two exceptional gradients y+x and y-x equal x+y and
        // -x+y for finite operands. Encode once, outside the pixel loop.
        auto code = [](unsigned v) {
            const unsigned h = s_perm[v]&15;
            return h == 12 ? 0u : h == 14 ? 1u : h;
        };
        for(int k=0; k<8; ++k)
        {
            if(k==6) z = base+1.9; // Y warp has two independent octaves
            if(!std::isfinite(z) || fabs(z)>2147483646.) throw std::runtime_error("noise depth");
            const double f = floor(z), t = z-f;
            const unsigned cell = (int)f & 255;
            depth[k][0] = t;
            depth[k][1] = t*t*t*(t*(t*6-15)+10);
            for(int i=0; i<256; ++i)
            {
                const unsigned a = s_perm[i]+cell, b = s_perm[i+1]+cell;
                corners[k][i] = code(a) | (code(b)<<4) |
                    (code(a+1)<<8) | (code(b+1)<<12);
            }
            z = z*1.6+5.3;
        }
    }
};
static_assert(sizeof(NoiseInput)==9504,"noise shader layout");
struct Device {
    virtual void init(size_t size) = 0;
    virtual void run(const NoiseInput& params, void* out) = 0;
    virtual const char* name() const = 0;
    virtual ~Device() {}
};
static void check(bool ok, const char* op) {
    if (!ok) throw std::runtime_error(op);
}

struct Gl : Device {
    std::string wanted, renderer;
    explicit Gl(const std::string& gpu) : wanted(gpu) {}
    const char* name() const override { return renderer.c_str(); }
    SystemLibrary gl{L"opengl32.dll"};
#define WGL(fn) decltype(&::fn) p##fn = gl.get<decltype(&::fn)>(#fn)
    WGL(wglCreateContext);
    WGL(wglMakeCurrent);
    WGL(wglGetCurrentContext);
    WGL(wglDeleteContext);
    WGL(wglGetProcAddress);
    WGL(glGetString);
    WGL(glFinish);
    WGL(glGetError);
#undef WGL
    HWND window = nullptr; HDC dc = nullptr; HGLRC ctx = nullptr;
    GLuint buffers[2] = {}, prog = 0;
    static constexpr GLenum ssbo = 0x90D2, compute = 0x91B9;
#define FN(T,N,...) T (APIENTRY *N)(__VA_ARGS__) = nullptr
    FN(GLuint, CreateShader, GLenum);
    FN(void, ShaderSource, GLuint, GLsizei, const char* const*, const GLint*);
    FN(void, CompileShader, GLuint);
    FN(void, GetShaderiv, GLuint, GLenum, GLint*);
    FN(void, GetShaderInfoLog, GLuint, GLsizei, GLsizei*, char*);
    FN(void, DeleteShader, GLuint);
    FN(GLuint, CreateProgram);
    FN(void, AttachShader, GLuint, GLuint);
    FN(void, LinkProgram, GLuint);
    FN(void, GetProgramiv, GLuint, GLenum, GLint*);
    FN(void, GetProgramInfoLog, GLuint, GLsizei, GLsizei*, char*);
    FN(void, UseProgram, GLuint);
    FN(void, DeleteProgram, GLuint);
    FN(void, GenBuffers, GLsizei, GLuint*);
    FN(void, DeleteBuffers, GLsizei, const GLuint*);
    FN(void, BindBuffer, GLenum, GLuint);
    FN(void, BindBufferBase, GLenum, GLuint, GLuint);
    FN(void, BufferData, GLenum, intptr_t, const void*, GLenum);
    FN(void, BufferSubData, GLenum, intptr_t, intptr_t, const void*);
    FN(void, GetBufferSubData, GLenum, intptr_t, intptr_t, void*);
    FN(void, DispatchCompute, GLuint, GLuint, GLuint);
    FN(void, MemoryBarrier, GLbitfield);
#undef FN
    void init(size_t size) override {
        const Shader shader(VSFM_NOISE_GL);
        const char* src = static_cast<const char*>(shader.code);
        window = CreateWindowExW(0, L"STATIC", L"", WS_POPUP, 0,0,1,1, nullptr,nullptr,GetModuleHandleW(NULL),nullptr);
        check(window && (dc=GetDC(window)), "offscreen DC");
        PIXELFORMATDESCRIPTOR fmt = {};
        fmt.nSize=sizeof(fmt); fmt.nVersion=1; fmt.dwFlags=PFD_DRAW_TO_WINDOW|PFD_SUPPORT_OPENGL;
        fmt.iPixelType=PFD_TYPE_RGBA; fmt.cColorBits=24;
        auto id = ChoosePixelFormat(dc,&fmt);
        check(id && SetPixelFormat(dc,id,&fmt), "pixel format");
        ctx=pwglCreateContext(dc);
        check(ctx && pwglMakeCurrent(dc,ctx), "WGL");
        const auto device=pglGetString(GL_RENDERER), version=pglGetString(GL_VERSION);
        check(device && version, "GL version");
        renderer=(const char*)device;
        // Windows decides which GPU this is. When one was chosen, it has to be that one.
        check(renderer.find(wanted.substr(0,wanted.rfind(" #")))==0, "another GPU");

#define GET(N) N=(decltype(N))pwglGetProcAddress("gl" #N); check((uintptr_t)N>3 && (intptr_t)N!=-1, #N)
        GET(CreateShader); GET(ShaderSource); GET(CompileShader); GET(GetShaderiv); GET(GetShaderInfoLog); GET(DeleteShader);
        GET(CreateProgram); GET(AttachShader); GET(LinkProgram); GET(GetProgramiv); GET(GetProgramInfoLog);
        GET(UseProgram); GET(DeleteProgram); GET(GenBuffers); GET(DeleteBuffers); GET(BindBuffer); GET(BindBufferBase);
        GET(BufferData); GET(BufferSubData); GET(GetBufferSubData); GET(DispatchCompute); GET(MemoryBarrier);
#undef GET
        auto sh=CreateShader(compute);
        auto n=static_cast<GLint>(shader.bytes);
        ShaderSource(sh,1,&src,&n); CompileShader(sh);
        GLint ok=0; char log[2048]={};
        GetShaderiv(sh,0x8B81,&ok);
        if(!ok){ GetShaderInfoLog(sh,sizeof log-1,nullptr,log); throw std::runtime_error(log); }
        prog=CreateProgram(); AttachShader(prog,sh); LinkProgram(prog); DeleteShader(sh);
        GetProgramiv(prog,0x8B82,&ok);
        if(!ok){ GetProgramInfoLog(prog,sizeof log-1,nullptr,log); throw std::runtime_error(log); }
        UseProgram(prog);
        GenBuffers(2,buffers);
        BindBuffer(ssbo,buffers[0]); BufferData(ssbo,sizeof(NoiseInput),nullptr,0x88E8);
        BindBufferBase(ssbo,0,buffers[0]);
        BindBuffer(ssbo,buffers[1]); BufferData(ssbo,(intptr_t)size,nullptr,0x88E9); BindBufferBase(ssbo,1,buffers[1]);
        pglFinish();
        check(pglGetError()==GL_NO_ERROR,"OpenGL init");
    }
    void run(const NoiseInput& input, void* out) override {
        const auto* p = input.p;
        BindBuffer(ssbo,buffers[0]); BufferSubData(ssbo,0,sizeof input,&input);
        DispatchCompute((p[0]+15)/16,(p[1]+7)/8,1);
        MemoryBarrier(0x200); // GL_BUFFER_UPDATE_BARRIER_BIT, includes glGetBufferSubData
        BindBuffer(ssbo,buffers[1]);
        GetBufferSubData(ssbo,0,4ULL*p[0]*p[1],out);
        check(pglGetError()==GL_NO_ERROR,"OpenGL compute");
    }
    ~Gl() {
        if(ctx && pwglGetCurrentContext()==ctx) {
            if(buffers[0] && DeleteBuffers) DeleteBuffers(2,buffers);
            if(prog && DeleteProgram) DeleteProgram(prog);
            pwglMakeCurrent(nullptr,nullptr);
        }
        if(ctx) pwglDeleteContext(ctx);
        if(dc) ReleaseDC(window,dc);
        if(window) DestroyWindow(window);
    }
};

struct Vk : Device {
    vsfm::Compute v;
    Header* packet;
    bool mapped;
    static constexpr auto output = VK_BUFFER_USAGE_STORAGE_BUFFER_BIT|VK_BUFFER_USAGE_TRANSFER_SRC_BIT;
    Vk(Header* h, bool wantImport, const std::string& gpu) : packet(h), mapped(wantImport) { v.wanted = gpu; }
    const char* name() const override { return v.name.c_str(); }
    void init(size_t bytes) override {
        if(Reuse(Effect::Noise,v,mapped)) packet->available |= Reused;
        else v.open("VSFilterMod Noise",true,bytes,2,mapped);
        v.create(0,sizeof(NoiseInput),VK_BUFFER_USAGE_STORAGE_BUFFER_BIT,v.host);
        v.create(1,4096,output,v.local);
        const bool direct = mapped && v.importHost(2,packet,MapBytes);
        if(!direct) v.create(2,bytes,VK_BUFFER_USAGE_TRANSFER_DST_BIT,v.host|VK_MEMORY_PROPERTY_HOST_CACHED_BIT);
        v.bind(2);
        v.pipeline(0,VSFM_NOISE_VK);
        if(direct) packet->available |= Aligned;
        if(v.discrete()) packet->available |= Discrete;
    }
    void run(const NoiseInput& input, void* out) override {
        const auto* p = input.p;
        const size_t bytes=4ULL*p[0]*p[1];
        v.grow(1,bytes,output);
        memcpy(v.buffers[0].map,&input,sizeof input);
        v.begin();
        v.dispatch(0,(p[0]+15)/16,(p[1]+7)/8);
        if(v.buffers[2].map)
        {
            v.read(1,2,bytes);
            memcpy(out,v.buffers[2].map,bytes);
        }
        else v.read(1,2,bytes,Offset);
    }
};

struct Noise
{
    std::unique_ptr<Device> gpu[2];
    bool triedGL = false;
    const bool mapped;
    const std::string wanted;
    Noise(bool wantImport, const std::string& gpu) : mapped(wantImport), wanted(gpu) {}

    Compute* idleDevice() const
    {
        // A WGL attempt may mean Vulkan failed validation. Never hand
        // off such a device or park a worker with a window to service.
        if(triedGL || !gpu[0]) return nullptr;
        return &static_cast<Vk&>(*gpu[0]).v;
    }

    bool prepare(unsigned k, Header* packet)
    {
        try
        {
            std::unique_ptr<Device> d;
            const size_t bytes = MaxPixels * 4;
            if(k == 0)
            {
                d.reset(new Vk(packet, mapped, wanted));
            }
            else
            {
                triedGL = true;
                d.reset(new Gl(wanted));
            }
            d->init(bytes);
            gpu[k] = std::move(d);
            return true;
        }
        catch(const std::exception&)
        {
            return false;
        }
    }

    bool draw(Header& h)
    {
        if(h.backend != Vulkan && h.backend != OpenGL) return false;
        auto& d = gpu[h.backend == Vulkan ? 0 : 1];
        uint32_t p[Params];
        memcpy(p, h.data, sizeof(p));
        if(!d || !Dimensions(p[0],p[1]) ||
           p[2] < 1 || p[2] > 6 || p[3] > 1 || p[4] < 2 || p[4] > 8 ||
           p[5] > 1 || p[6] > 255 || p[7] > 255) return false;
        try
        {
            d->run(NoiseInput(p), Output(&h));
            return true;
        }
        catch(const std::exception&)
        {
            // Retire the failed device before another backend can write
            // into the same output buffer, even after a delayed submission.
            d.reset();
            return false;
        }
    }
};
}
}
