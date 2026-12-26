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

#ifndef _WIN64
#error Build this file only for x64
#endif

using namespace vsfm::gpu;
constexpr size_t params = Params * 4, full = params + sizeof(lattice);
struct Device {
    std::string name;
    virtual void init(bool fp64, const char* shader, size_t len, const void* perm, size_t size) = 0;
    virtual void run(const unsigned* p, void* out) = 0;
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
    void init(bool, const char* src, size_t len, const void* perm, size_t size) override {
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
        auto n=(GLint)len;
        ShaderSource(sh,1,&src,&n); CompileShader(sh);
        GLint ok=0; char log[2048]={};
        GetShaderiv(sh,0x8B81,&ok);
        if(!ok){ GetShaderInfoLog(sh,sizeof log-1,nullptr,log); throw std::runtime_error(log); }
        prog=CreateProgram(); AttachShader(prog,sh); LinkProgram(prog); DeleteShader(sh);
        GetProgramiv(prog,0x8B82,&ok);
        if(!ok){ GetProgramInfoLog(prog,sizeof log-1,nullptr,log); throw std::runtime_error(log); }
        UseProgram(prog);
        GenBuffers(2,buffers);
        BindBuffer(ssbo,buffers[0]); BufferData(ssbo,full,nullptr,0x88E8);
        BufferSubData(ssbo,params,full-params,perm); BindBufferBase(ssbo,0,buffers[0]);
        BindBuffer(ssbo,buffers[1]); BufferData(ssbo,(intptr_t)size,nullptr,0x88E9); BindBufferBase(ssbo,1,buffers[1]);
        glFinish();
        check(glGetError()==GL_NO_ERROR,"OpenGL init");
    }
    void run(const unsigned* p, void* out) override {
        BindBuffer(ssbo,buffers[0]); BufferSubData(ssbo,0,params,p);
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

#define VK(x) do { VkResult r_=(x); if(r_!=VK_SUCCESS) throw std::runtime_error(std::string(#x)+" = "+std::to_string(r_)); } while(0)
struct Vk : Device {
    VkInstance instance{}; VkPhysicalDevice pd{}; VkDevice dev{}; VkQueue queue{};
    VkShaderModule sh{}; VkPipelineLayout layout{}; VkPipeline pipe{};
    VkDescriptorSetLayout sl{}; VkDescriptorPool dp{}; VkDescriptorSet ds{};
    VkCommandPool pool{}; VkCommandBuffer cmd{}; VkFence fence{};
    struct B { VkBuffer buf{}; VkDeviceMemory mem{}; void* map{}; } input, result, staging;
    void create(B& b, VkDeviceSize bytes, VkBufferUsageFlags flags, VkMemoryPropertyFlags props){
        VkBufferCreateInfo ci{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
        ci.size=bytes; ci.usage=flags; ci.sharingMode=VK_SHARING_MODE_EXCLUSIVE;
        VK(vkCreateBuffer(dev,&ci,nullptr,&b.buf));
        VkMemoryRequirements req; vkGetBufferMemoryRequirements(dev,b.buf,&req);
        VkPhysicalDeviceMemoryProperties mp; vkGetPhysicalDeviceMemoryProperties(pd,&mp);
        unsigned i=0;
        while(i<mp.memoryTypeCount && (!(req.memoryTypeBits&(1u<<i)) ||
              (mp.memoryTypes[i].propertyFlags&props)!=props)) i++;
        check(i<mp.memoryTypeCount,"No suitable Vulkan memory type");
        VkMemoryAllocateInfo ai{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
        ai.memoryTypeIndex=i; ai.allocationSize=req.size;
        VK(vkAllocateMemory(dev,&ai,nullptr,&b.mem));
        VK(vkBindBufferMemory(dev,b.buf,b.mem,0));
        if(props&VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT) VK(vkMapMemory(dev,b.mem,0,bytes,0,&b.map));
    }
    void init(bool fp64, const char* spv, size_t len, const void* perm, size_t bytes) override {
        VkApplicationInfo app{VK_STRUCTURE_TYPE_APPLICATION_INFO};
        app.pApplicationName="VSFilterMod Noise"; app.apiVersion=VK_API_VERSION_1_1;
        VkInstanceCreateInfo ic{VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO}; ic.pApplicationInfo=&app;
        VK(vkCreateInstance(&ic,nullptr,&instance));
        unsigned count=0; VK(vkEnumeratePhysicalDevices(instance,&count,nullptr)); check(count>0,"Vulkan devices");
        std::vector<VkPhysicalDevice> devices(count); VK(vkEnumeratePhysicalDevices(instance,&count,devices.data()));
        uint32_t family=~0u;
        for(auto d : devices){
            VkPhysicalDeviceProperties pr; vkGetPhysicalDeviceProperties(d,&pr);
            VkPhysicalDeviceFeatures features; vkGetPhysicalDeviceFeatures(d,&features);
            if(pr.apiVersion < VK_API_VERSION_1_1 || pr.deviceType==VK_PHYSICAL_DEVICE_TYPE_CPU || (fp64 && !features.shaderFloat64) ||
               bytes>pr.limits.maxStorageBufferRange) continue;
            unsigned nc=0; vkGetPhysicalDeviceQueueFamilyProperties(d,&nc,nullptr);
            std::vector<VkQueueFamilyProperties> fam(nc);
            vkGetPhysicalDeviceQueueFamilyProperties(d,&nc,fam.data());
            for(unsigned k=0;k<nc;k++) if(fam[k].queueFlags&VK_QUEUE_COMPUTE_BIT){
                family=k; pd=d; name=pr.deviceName; break;
            }
            if(pd) break;
        }
        check(pd!=nullptr,"Vulkan compute capability");
        float priority=0.5f;
        VkDeviceQueueCreateInfo qi{VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO};
        qi.queueFamilyIndex=family; qi.queueCount=1; qi.pQueuePriorities=&priority;
        VkPhysicalDeviceFeatures enabled{}; enabled.shaderFloat64=fp64;
        VkDeviceCreateInfo dc{VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO};
        dc.queueCreateInfoCount=1; dc.pQueueCreateInfos=&qi; dc.pEnabledFeatures=&enabled;
        VK(vkCreateDevice(pd,&dc,nullptr,&dev)); vkGetDeviceQueue(dev,family,0,&queue);
        auto host=VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT|VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;
        create(input, full,VK_BUFFER_USAGE_STORAGE_BUFFER_BIT,host); memcpy((char*)input.map+params,perm,full-params);
        create(result, bytes,VK_BUFFER_USAGE_STORAGE_BUFFER_BIT|VK_BUFFER_USAGE_TRANSFER_SRC_BIT,VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
        create(staging, bytes,VK_BUFFER_USAGE_TRANSFER_DST_BIT,host|VK_MEMORY_PROPERTY_HOST_CACHED_BIT);
        VkDescriptorSetLayoutBinding bindings[2]{};
        for(unsigned i=0;i<2;i++) {
            bindings[i].binding=i; bindings[i].descriptorType=VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
            bindings[i].descriptorCount=1; bindings[i].stageFlags=VK_SHADER_STAGE_COMPUTE_BIT;
        }
        VkDescriptorSetLayoutCreateInfo dsli{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
        dsli.bindingCount=2; dsli.pBindings=bindings; VK(vkCreateDescriptorSetLayout(dev,&dsli,nullptr,&sl));
        VkPipelineLayoutCreateInfo pli{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
        pli.setLayoutCount=1; pli.pSetLayouts=&sl; VK(vkCreatePipelineLayout(dev,&pli,nullptr,&layout));
        VkShaderModuleCreateInfo sci{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};
        sci.codeSize=len; sci.pCode=(const uint32_t*)spv; VK(vkCreateShaderModule(dev,&sci,nullptr,&sh));
        VkComputePipelineCreateInfo ci{VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO}; ci.layout=layout;
        ci.stage.sType=VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
        ci.stage.stage=VK_SHADER_STAGE_COMPUTE_BIT; ci.stage.module=sh; ci.stage.pName="main";
        VK(vkCreateComputePipelines(dev,VK_NULL_HANDLE,1,&ci,nullptr,&pipe));
        VkDescriptorPoolSize ps{VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,2};
        VkDescriptorPoolCreateInfo pi{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
        pi.maxSets=1; pi.poolSizeCount=1; pi.pPoolSizes=&ps; VK(vkCreateDescriptorPool(dev,&pi,nullptr,&dp));
        VkDescriptorSetAllocateInfo ai{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
        ai.descriptorPool=dp; ai.descriptorSetCount=1; ai.pSetLayouts=&sl; VK(vkAllocateDescriptorSets(dev,&ai,&ds));
        VkDescriptorBufferInfo bi[2]={{input.buf,0,full},{result.buf,0,bytes}};
        VkWriteDescriptorSet writes[2]{};
        for(unsigned i=0;i<2;i++){
            auto& w=writes[i]; w.sType=VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET; w.dstSet=ds; w.dstBinding=i;
            w.descriptorCount=1; w.descriptorType=VK_DESCRIPTOR_TYPE_STORAGE_BUFFER; w.pBufferInfo=&bi[i];
        }
        vkUpdateDescriptorSets(dev,2,writes,0,nullptr);
        VkCommandPoolCreateInfo cpi{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};
        cpi.flags=VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT; cpi.queueFamilyIndex=family;
        VK(vkCreateCommandPool(dev,&cpi,nullptr,&pool));
        VkCommandBufferAllocateInfo ca{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
        ca.commandPool=pool; ca.level=VK_COMMAND_BUFFER_LEVEL_PRIMARY; ca.commandBufferCount=1;
        VK(vkAllocateCommandBuffers(dev,&ca,&cmd));
        VkFenceCreateInfo fi{VK_STRUCTURE_TYPE_FENCE_CREATE_INFO}; VK(vkCreateFence(dev,&fi,nullptr,&fence));
    }
    void barrier(VkPipelineStageFlags from, VkPipelineStageFlags to, VkAccessFlags a, VkAccessFlags b){
        VkMemoryBarrier mb{VK_STRUCTURE_TYPE_MEMORY_BARRIER}; mb.srcAccessMask=a; mb.dstAccessMask=b;
        vkCmdPipelineBarrier(cmd,from,to,0,1,&mb,0,nullptr,0,nullptr);
    }
    void run(const unsigned* p, void* out) override {
        memcpy(input.map,p,params);
        VkDeviceSize bytes=4ULL*p[0]*p[1];
        VK(vkResetCommandBuffer(cmd,0));
        VkCommandBufferBeginInfo cbi{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
        cbi.flags=VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
        VK(vkBeginCommandBuffer(cmd,&cbi));
        vkCmdBindPipeline(cmd,VK_PIPELINE_BIND_POINT_COMPUTE,pipe);
        vkCmdBindDescriptorSets(cmd,VK_PIPELINE_BIND_POINT_COMPUTE,layout,0,1,&ds,0,nullptr);
        vkCmdDispatch(cmd,(p[0]+15)/16,(p[1]+7)/8,1);
        barrier(VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,VK_PIPELINE_STAGE_TRANSFER_BIT,VK_ACCESS_SHADER_WRITE_BIT,VK_ACCESS_TRANSFER_READ_BIT);
        VkBufferCopy cp{0,0,bytes}; vkCmdCopyBuffer(cmd,result.buf,staging.buf,1,&cp);
        barrier(VK_PIPELINE_STAGE_TRANSFER_BIT,VK_PIPELINE_STAGE_HOST_BIT,VK_ACCESS_TRANSFER_WRITE_BIT,VK_ACCESS_HOST_READ_BIT);
        VK(vkEndCommandBuffer(cmd));
        VkSubmitInfo si{VK_STRUCTURE_TYPE_SUBMIT_INFO}; si.commandBufferCount=1; si.pCommandBuffers=&cmd;
        VK(vkResetFences(dev,1,&fence)); VK(vkQueueSubmit(queue,1,&si,fence)); VK(vkWaitForFences(dev,1,&fence,VK_TRUE,3000000000ULL));
        memcpy(out,staging.map,bytes);
    }
    ~Vk(){
        if(dev) {
            vkDeviceWaitIdle(dev);
            vkDestroyFence(dev,fence,nullptr); vkDestroyCommandPool(dev,pool,nullptr);
            vkDestroyDescriptorPool(dev,dp,nullptr); vkDestroyPipeline(dev,pipe,nullptr);
            vkDestroyShaderModule(dev,sh,nullptr); vkDestroyPipelineLayout(dev,layout,nullptr);
            vkDestroyDescriptorSetLayout(dev,sl,nullptr);
            for(B* b : {&input,&result,&staging}){
                if(b->map) vkUnmapMemory(dev,b->mem);
                vkDestroyBuffer(dev,b->buf,nullptr); vkFreeMemory(dev,b->mem,nullptr);
            }
            vkDestroyDevice(dev,nullptr);
        }
        if(instance) vkDestroyInstance(instance,nullptr);
    }
};

namespace {
struct Workers
{
    std::unique_ptr<Device> gpu[2];

    bool prepare(unsigned k, char (&name)[256])
    {
        try
        {
            std::unique_ptr<Device> d;
            const size_t bytes = MaxPixels * 4;
            if(k == 0)
            {
                // Vulkan is delay-loaded. An absent runtime must not disable GL.
                check(!!LoadLibraryExW(L"vulkan-1.dll", NULL, LOAD_LIBRARY_SEARCH_SYSTEM32), "Vulkan loader");
                d.reset(new Vk);
                d->init(true, reinterpret_cast<const char*>(spirv), sizeof(spirv), lattice, bytes);
            }
            else
            {
                d.reset(new Gl);
                d->init(true, glsl, sizeof(glsl)-1, lattice, bytes);
            }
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
            d->run(p, &h+1);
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
    Header* h = (Header*)MapViewOfFile(handles[4], FILE_MAP_WRITE, 0, 0, MapBytes);
    if(!h || h->version != Protocol) return 4;
    for(unsigned k=0; k<2; k++)
    {
        if(WaitForMultipleObjects(2, handles, FALSE, 0) != WAIT_TIMEOUT) return 0;
        if((h->requested & (1u << k)) && devices.prepare(k, h->names[k]))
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
    UnmapViewOfFile(h);
    return 0;
}
