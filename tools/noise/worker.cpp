// The child process exclusively owns the graphics contexts and all driver calls.
#include "../../src/subtitles/NoiseProtocol.h"
#include "noise_code.h"
#define NOMINMAX
#include <windows.h>
#include <gl/GL.h>
#include <vulkan/vulkan.h>
#include <memory>
#include <vector>
#include <string>
#include <stdexcept>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <cwchar>
#include <cmath>

#ifndef _WIN64
#error Build this file only for x64
#endif

using namespace vsfm::gpu;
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
        for(int i=0; i<256; ++i) pair[i] = lattice[i] | (lattice[i+1]<<8);
        double base;
        memcpy(&base,p+34,sizeof base);
        double z = base;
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
                const unsigned a = lattice[i]+cell, b = lattice[i+1]+cell;
                corners[k][i] = (lattice[a]&15) | ((lattice[b]&15)<<4) |
                    ((lattice[a+1]&15)<<8) | ((lattice[b+1]&15)<<12);
            }
            z = z*1.6+5.3;
        }
    }
};
static_assert(sizeof(NoiseInput)==9504,"noise shader layout");
struct Device {
    std::string name;
    virtual void init(size_t size) = 0;
    virtual void run(const NoiseInput& params, void* out) = 0;
    virtual ~Device() {}
};
static void check(bool ok, const char* op) {
    if (!ok) throw std::runtime_error(op);
}

struct Gl : Device {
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
        const char* src = glsl;
        window = CreateWindowExW(0, L"STATIC", L"", WS_POPUP, 0,0,1,1, nullptr,nullptr,GetModuleHandleW(NULL),nullptr);
        check(window && (dc=GetDC(window)), "offscreen DC");
        PIXELFORMATDESCRIPTOR fmt = {};
        fmt.nSize=sizeof(fmt); fmt.nVersion=1; fmt.dwFlags=PFD_DRAW_TO_WINDOW|PFD_SUPPORT_OPENGL;
        fmt.iPixelType=PFD_TYPE_RGBA; fmt.cColorBits=24;
        auto id = ChoosePixelFormat(dc,&fmt);
        check(id && SetPixelFormat(dc,id,&fmt), "pixel format");
        ctx=wglCreateContext(dc);
        check(ctx && wglMakeCurrent(dc,ctx), "WGL");
        const auto renderer=glGetString(GL_RENDERER), version=glGetString(GL_VERSION);
        check(renderer && version, "GL version");
        name = std::string((const char*)renderer)+" / "+(const char*)version;
#define GET(N) N=(decltype(N))wglGetProcAddress("gl" #N); check((uintptr_t)N>3 && (intptr_t)N!=-1, #N)
        GET(CreateShader); GET(ShaderSource); GET(CompileShader); GET(GetShaderiv); GET(GetShaderInfoLog); GET(DeleteShader);
        GET(CreateProgram); GET(AttachShader); GET(LinkProgram); GET(GetProgramiv); GET(GetProgramInfoLog);
        GET(UseProgram); GET(DeleteProgram); GET(GenBuffers); GET(DeleteBuffers); GET(BindBuffer); GET(BindBufferBase);
        GET(BufferData); GET(BufferSubData); GET(GetBufferSubData); GET(DispatchCompute); GET(MemoryBarrier);
#undef GET
        auto sh=CreateShader(compute);
        auto n=(GLint)sizeof(glsl)-1;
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
        glFinish();
        check(glGetError()==GL_NO_ERROR,"OpenGL init");
    }
    void run(const NoiseInput& input, void* out) override {
        const auto* p = input.p;
        BindBuffer(ssbo,buffers[0]); BufferSubData(ssbo,0,sizeof input,&input);
        DispatchCompute((p[0]+15)/16,(p[1]+7)/8,1);
        MemoryBarrier(0x200); // GL_BUFFER_UPDATE_BARRIER_BIT, includes glGetBufferSubData
        BindBuffer(ssbo,buffers[1]);
        GetBufferSubData(ssbo,0,4ULL*p[0]*p[1],out);
        check(glGetError()==GL_NO_ERROR,"OpenGL compute");
    }
    ~Gl() {
        if(ctx && wglGetCurrentContext()==ctx) {
            if(buffers[0] && DeleteBuffers) DeleteBuffers(2,buffers);
            if(prog && DeleteProgram) DeleteProgram(prog);
            wglMakeCurrent(nullptr,nullptr);
        }
        if(ctx) wglDeleteContext(ctx);
        if(dc) ReleaseDC(window,dc);
        if(window) DestroyWindow(window);
    }
};

#include "../compute/Vulkan.h"
struct Vk : Device {
    vsfm::Compute v;
    Header* packet;
    static constexpr auto output = VK_BUFFER_USAGE_STORAGE_BUFFER_BIT|VK_BUFFER_USAGE_TRANSFER_SRC_BIT;
    explicit Vk(Header* h) : packet(h) {}
    void init(size_t bytes) override {
        const bool mapped = packet && (packet->requested & Aligned) &&
            !vsfm::Compute::useStaging();
        v.open("VSFilterMod Noise",true,bytes,2,mapped);
        name=v.name;
        v.create(0,sizeof(NoiseInput),VK_BUFFER_USAGE_STORAGE_BUFFER_BIT,v.host);
        v.create(1,4096,output,v.local);
        const bool direct = mapped && v.importHost(2,packet,MapBytes);
        if(packet && !direct) v.create(2,bytes,VK_BUFFER_USAGE_TRANSFER_DST_BIT,v.host|VK_MEMORY_PROPERTY_HOST_CACHED_BIT);
        v.bind(2);
        v.pipeline(0,spirv);
        if(direct) packet->available |= Aligned;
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

namespace {
struct Workers
{
    std::unique_ptr<Device> gpu[2];

    bool prepare(unsigned k, char (&name)[256], Header* packet = nullptr)
    {
        try
        {
            std::unique_ptr<Device> d;
            const size_t bytes = MaxPixels * 4;
            if(k == 0)
            {
                // Vulkan is delay-loaded. An absent runtime must not disable GL.
                check(!!LoadLibraryExW(L"vulkan-1.dll", NULL, LOAD_LIBRARY_SEARCH_SYSTEM32), "Vulkan loader");
                d.reset(new Vk(packet));
            }
            else
            {
                d.reset(new Gl);
            }
            d->init(bytes);
            strncpy_s(name, d->name.c_str(), _TRUNCATE);
            gpu[k] = std::move(d);
            return true;
        }
        catch(const std::exception& e)
        {
            strncpy_s(name, e.what(), _TRUNCATE);
            return false;
        }
    }

    bool draw(Header& h)
    {
        if(h.backend != Vulkan && h.backend != OpenGL) return false;
        auto& d = gpu[h.backend == Vulkan ? 0 : 1];
        // Work from a private copy. Never size a transfer using mutable IPC data.
        uint32_t p[Params];
        memcpy(p, h.data, sizeof(p));
        if(!d || h.version != Protocol || !Dimensions(p[0],p[1]) ||
           p[2] < 1 || p[2] > 6 || p[3] > 1 || p[4] < 2 || p[4] > 8 ||
           p[5] > 1 || p[6] > 255 || p[7] > 255) return false;
        try
        {
            d->run(NoiseInput(p), Output(&h));
            return true;
        }
        catch(const std::exception&) { return false; }
    }
};
}

int wmain(int argc, wchar_t** argv)
{
    SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX | SEM_NOOPENFILEERRORBOX);
    SetDefaultDllDirectories(LOAD_LIBRARY_SEARCH_SYSTEM32);
    std::unique_ptr<void,decltype(&UnmapViewOfFile)> mapping(nullptr,&UnmapViewOfFile);
    Workers devices;
    if(argc == 2 && !wcscmp(argv[1], L"--probe"))
    {
        int count = 0;
        for(unsigned k=0; k<2; k++)
        {
            char name[256] = {};
            const bool ok = devices.prepare(k, name);
            printf("%s %s %s\n", k == 0 ? "Vulkan" : "OpenGL", ok ? "ready" : "failed", name);
            count += ok;
        }
        return count ? 0 : 1;
    }
    if(argc != 7 || wcscmp(argv[1], L"--ipc-v1")) return 2;
    HANDLE handles[5];
    for(int i=0; i<5; i++)
    {
        wchar_t* end = nullptr;
        const auto n = wcstoull(argv[i+2], &end, 10);
        DWORD flags;
        handles[i] = reinterpret_cast<HANDLE>(n);
        if(!n || *end || !GetHandleInformation(handles[i], &flags)) return 3;
        SetHandleInformation(handles[i], HANDLE_FLAG_INHERIT, 0);
    }
    // parent, stop, request, completion, mapping. Both the process and a
    // single scene may end while the driver is still initializing.
    mapping.reset(MapViewOfFile(handles[4], FILE_MAP_WRITE, 0, 0, LegacyBytes));
    Header* h = static_cast<Header*>(mapping.get());
    if(!h || h->version != Protocol) return 4;
    if(h->requested & Aligned)
    {
        mapping.reset(MapViewOfFile(handles[4], FILE_MAP_WRITE, 0, 0, MapBytes));
        h = static_cast<Header*>(mapping.get());
        if(!h || h->version != Protocol) return 4;
    }
    for(unsigned k=0; k<2; k++)
    {
        if(WaitForMultipleObjects(2, handles, FALSE, 0) != WAIT_TIMEOUT) return 0;
        if((h->requested & (1u << k)) && devices.prepare(k, h->names[k], h))
            h->available |= 1u << k;
    }
    if(!SetEvent(handles[3]) || !h->available) return 5;
    for(;;)
    {
        const DWORD w = WaitForMultipleObjects(3, handles, FALSE, INFINITE);
        if(w != WAIT_OBJECT_0+2) break;
        h->success = devices.draw(*h);
        LARGE_INTEGER at;
        QueryPerformanceCounter(&at);
        h->finished = at.QuadPart;
        h->completed = h->serial;
        if(!SetEvent(handles[3])) break;
    }
    return 0;
}
