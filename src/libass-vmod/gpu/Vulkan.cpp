// Vulkan 1.0 compute backend. Resolve the loader on demand so a player
// without a Vulkan runtime can still use this exact library on the CPU.
#include "Device.h"
#include <algorithm>
#include <cstring>
#include <vector>
#define VK_NO_PROTOTYPES
#include <vulkan/vulkan_core.h>
#include "vmod_blur.h"
#include "vmod_noise.h"
#ifdef VMOD_PARTICLES
#include <future>
#include "vmod_particle0.h"
#include "vmod_particle1.h"
#include "vmod_particle2.h"
#include "vmod_particle3.h"
#include "vmod_particle4.h"
#include "vmod_particle5.h"
#include "vmod_particle6.h"
#endif
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#else
#include <dlfcn.h>
#endif

namespace vmod {
namespace {
static_assert(sizeof(Pass)==36, "GPU parameter layout");

struct Unavailable {};
void check(bool ok) { if(!ok) throw Unavailable(); }
void vkcheck(VkResult status) { check(status==VK_SUCCESS); }

struct Loader
{
#ifdef _WIN32
    HMODULE module = LoadLibraryExW(L"vulkan-1.dll",nullptr,LOAD_LIBRARY_SEARCH_SYSTEM32);
    ~Loader() { if(module) FreeLibrary(module); }
    PFN_vkGetInstanceProcAddr entry() const
    {
        return module ? reinterpret_cast<PFN_vkGetInstanceProcAddr>(GetProcAddress(module,"vkGetInstanceProcAddr")) : nullptr;
    }
#else
#ifdef __APPLE__
    void* module = dlopen("libvulkan.1.dylib", RTLD_NOW|RTLD_LOCAL);
#else
    void* module = dlopen("libvulkan.so.1", RTLD_NOW|RTLD_LOCAL);
#endif
    ~Loader() { if(module) dlclose(module); }
    PFN_vkGetInstanceProcAddr entry() const
    {
        return module ? reinterpret_cast<PFN_vkGetInstanceProcAddr>(dlsym(module,"vkGetInstanceProcAddr")) : nullptr;
    }
#endif
};

#define VMOD_VK_FUNCTIONS(X) \
    X(DestroyInstance) X(EnumeratePhysicalDevices) X(GetPhysicalDeviceProperties) \
    X(GetPhysicalDeviceFeatures) X(GetPhysicalDeviceMemoryProperties) X(GetPhysicalDeviceQueueFamilyProperties) \
    X(CreateDevice) X(DestroyDevice) X(GetDeviceQueue) X(QueueSubmit) X(QueueWaitIdle) \
    X(CreateBuffer) X(DestroyBuffer) X(GetBufferMemoryRequirements) X(AllocateMemory) \
    X(FreeMemory) X(MapMemory) X(UnmapMemory) X(BindBufferMemory) \
    X(CreateDescriptorSetLayout) X(DestroyDescriptorSetLayout) X(CreateDescriptorPool) \
    X(DestroyDescriptorPool) X(AllocateDescriptorSets) X(UpdateDescriptorSets) \
    X(CreatePipelineLayout) X(DestroyPipelineLayout) X(CreateShaderModule) \
    X(DestroyShaderModule) X(CreateComputePipelines) X(DestroyPipeline) \
    X(CreateCommandPool) X(DestroyCommandPool) X(AllocateCommandBuffers) \
    X(ResetCommandBuffer) X(BeginCommandBuffer) X(EndCommandBuffer) X(CmdCopyBuffer) \
    X(CmdPipelineBarrier) X(CmdBindPipeline) X(CmdBindDescriptorSets) X(CmdPushConstants) X(CmdDispatch)

class Vulkan final : public Device
{
    Loader loader;
#define DECLARE(name) PFN_vk##name vk##name = nullptr;
    VMOD_VK_FUNCTIONS(DECLARE)
#undef DECLARE
    VkInstance instance = VK_NULL_HANDLE;
    VkPhysicalDevice physical = VK_NULL_HANDLE;
    VkPhysicalDeviceProperties properties{};
    VkPhysicalDeviceMemoryProperties memory{};
    uint32_t family = 0;
    VkDevice device = VK_NULL_HANDLE;
    VkQueue queue = VK_NULL_HANDLE;
    VkPipeline noisePipeline = VK_NULL_HANDLE;
    VkDescriptorPool descriptorPool = VK_NULL_HANDLE;
    VkDescriptorSetLayout layout = VK_NULL_HANDLE;
    VkDescriptorSet set = VK_NULL_HANDLE;
    VkPipelineLayout pipelineLayout = VK_NULL_HANDLE;
    VkPipeline pipeline = VK_NULL_HANDLE;
    VkCommandPool commandPool = VK_NULL_HANDLE;
    VkCommandBuffer cmd = VK_NULL_HANDLE;
    struct Buffer
    {
        VkBuffer handle = VK_NULL_HANDLE;
        VkDeviceMemory allocation = VK_NULL_HANDLE;
        void* map = nullptr;
    } host, work;
    size_t capacity = 0;
#ifdef VMOD_PARTICLES
    enum { Jobs, Atlas, Bins, Masks, Screen, Staging, Surface, Upload, ParticleBufferCount };
    Buffer particleBuffers[ParticleBufferCount];
    size_t sizes[ParticleBufferCount] = {};
    VkPipeline kernels[6] = {};
    VkDescriptorSet particleSet = VK_NULL_HANDLE;
    std::weak_ptr<vsfm::particles::Packet::Owner> owner;
    size_t atlasBytes = 0;
    std::future<void> compiling;
#endif

    void release(Buffer& b)
    {
        if(b.map) vkUnmapMemory(device,b.allocation);
        if(b.handle) vkDestroyBuffer(device,b.handle,nullptr);
        if(b.allocation) vkFreeMemory(device,b.allocation,nullptr);
        b=Buffer{};
    }

    void createBuffer(Buffer& b, size_t size, bool upload, bool storage=false)
    {
        VkBufferCreateInfo ci{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
        ci.size=size;
        ci.usage=VK_BUFFER_USAGE_TRANSFER_DST_BIT | VK_BUFFER_USAGE_TRANSFER_SRC_BIT;
        if(!upload || storage) ci.usage|=VK_BUFFER_USAGE_STORAGE_BUFFER_BIT;
        vkcheck(vkCreateBuffer(device,&ci,nullptr,&b.handle));
        VkMemoryRequirements req;
        vkGetBufferMemoryRequirements(device,b.handle,&req);
        const VkMemoryPropertyFlags must = upload ?
            VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT |
            (storage ? VK_MEMORY_PROPERTY_HOST_CACHED_BIT : 0) : VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT;
        VkMemoryAllocateInfo allocation{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
        allocation.allocationSize=req.size;
        allocation.memoryTypeIndex=UINT32_MAX;
        for(uint32_t i=0; i<memory.memoryTypeCount; i++)
        {
            const auto f=memory.memoryTypes[i].propertyFlags;
            if((req.memoryTypeBits & (1u<<i)) && (f & must)==must)
            {
                allocation.memoryTypeIndex=i;
                if(!upload || (f & VK_MEMORY_PROPERTY_HOST_CACHED_BIT)) break;
            }
        }
        check(allocation.memoryTypeIndex!=UINT32_MAX);
        vkcheck(vkAllocateMemory(device,&allocation,nullptr,&b.allocation));
        vkcheck(vkBindBufferMemory(device,b.handle,b.allocation,0));
        if(upload) vkcheck(vkMapMemory(device,b.allocation,0,VK_WHOLE_SIZE,0,&b.map));
    }

    void reserve(size_t bytes)
    {
        if(bytes<=capacity) return;
        release(host);
        release(work);
        capacity=0;
        const size_t size=(bytes+65535u)&~size_t(65535u);
        check(2*size<=properties.limits.maxStorageBufferRange);
        createBuffer(host,size,true);
        createBuffer(work,2*size,false);
        VkDescriptorBufferInfo info{work.handle,0,2*size};
        VkWriteDescriptorSet write{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
        write.dstSet=set;
        write.descriptorCount=1;
        write.descriptorType=VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
        write.pBufferInfo=&info;
        vkUpdateDescriptorSets(device,1,&write,0,nullptr);
        capacity=size;
    }

    void choose()
    {
        uint32_t count=0;
        vkcheck(vkEnumeratePhysicalDevices(instance,&count,nullptr));
        std::vector<VkPhysicalDevice> devices(count);
        vkcheck(vkEnumeratePhysicalDevices(instance,&count,devices.data()));
        int best=-1;
        for(auto pd:devices)
        {
            VkPhysicalDeviceProperties p;
            vkGetPhysicalDeviceProperties(pd,&p);
            if(p.deviceType==VK_PHYSICAL_DEVICE_TYPE_CPU || p.limits.maxComputeWorkGroupInvocations<256 ||
               p.limits.maxComputeWorkGroupSize[0]<16 || p.limits.maxComputeWorkGroupSize[1]<16) continue;
            uint32_t n=0;
            vkGetPhysicalDeviceQueueFamilyProperties(pd,&n,nullptr);
            std::vector<VkQueueFamilyProperties> queues(n);
            vkGetPhysicalDeviceQueueFamilyProperties(pd,&n,queues.data());
            for(uint32_t i=0; i<n; ++i)
            {
                const auto f=queues[i].queueFlags;
                if(!queues[i].queueCount || !(f & VK_QUEUE_COMPUTE_BIT)) continue;
                const int score=(p.deviceType==VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU ? 4 : 0)
                               +(!(f & VK_QUEUE_GRAPHICS_BIT) ? 1 : 0);
                if(score<=best) continue;
                best=score;
                family=i;
                properties=p;
                physical=pd;
            }
        }
        check(physical!=VK_NULL_HANDLE);
        vkGetPhysicalDeviceMemoryProperties(physical,&memory);
    }

    void barrier(VkPipelineStageFlags from, VkAccessFlags writes, VkPipelineStageFlags to, VkAccessFlags reads)
    {
        VkMemoryBarrier b{VK_STRUCTURE_TYPE_MEMORY_BARRIER};
        b.srcAccessMask=writes;
        b.dstAccessMask=reads;
        vkCmdPipelineBarrier(cmd,from,to,0,1,&b,0,nullptr,0,nullptr);
    }

    void beginCommands()
    {
        vkcheck(vkResetCommandBuffer(cmd,0));
        VkCommandBufferBeginInfo begin{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
        begin.flags=VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
        vkcheck(vkBeginCommandBuffer(cmd,&begin));
    }

    void submit(const std::function<void()>& preserve = {})
    {
        vkcheck(vkEndCommandBuffer(cmd));
        VkSubmitInfo si{VK_STRUCTURE_TYPE_SUBMIT_INFO};
        si.commandBufferCount=1;
        si.pCommandBuffers=&cmd;
        vkcheck(vkQueueSubmit(queue,1,&si,VK_NULL_HANDLE));
        // The GPU reads the staging snapshot, so the caller can save the
        // original CSRI rows while it runs. Always drain the submitted
        // commands, including when allocating the backup fails.
        if(preserve)
        {
            try { preserve(); }
            catch(...) { vkQueueWaitIdle(queue); throw; }
        }
        vkcheck(vkQueueWaitIdle(queue));
    }

    VkPipeline makePipeline(const uint32_t* code, size_t bytes)
    {
        VkShaderModuleCreateInfo module{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};
        module.pCode=code;
        module.codeSize=bytes;
        VkShaderModule shader = VK_NULL_HANDLE;
        if(vkCreateShaderModule(device,&module,nullptr,&shader)!=VK_SUCCESS) return VK_NULL_HANDLE;
        VkComputePipelineCreateInfo ci{VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO};
        ci.stage.sType=VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
        ci.stage.stage=VK_SHADER_STAGE_COMPUTE_BIT;
        ci.stage.module=shader;
        ci.stage.pName="main";
        ci.layout=pipelineLayout;
        VkPipeline result = VK_NULL_HANDLE;
        const VkResult status=vkCreateComputePipelines(device,VK_NULL_HANDLE,1,&ci,nullptr,&result);
        vkDestroyShaderModule(device,shader,nullptr);
        if(status==VK_SUCCESS) return result;
        if(result) vkDestroyPipeline(device,result,nullptr);
        return VK_NULL_HANDLE;
    }

public:
    ~Vulkan() override
    {
        if(device)
        {
            release(host);
            release(work);
#ifdef VMOD_PARTICLES
            if(compiling.valid()) compiling.wait();
            for(Buffer& b : particleBuffers) release(b);
            for(auto p : kernels) if(p) vkDestroyPipeline(device,p,nullptr);
#endif
            if(commandPool) vkDestroyCommandPool(device,commandPool,nullptr);
            if(pipeline) vkDestroyPipeline(device,pipeline,nullptr);
            if(noisePipeline) vkDestroyPipeline(device,noisePipeline,nullptr);
            if(pipelineLayout) vkDestroyPipelineLayout(device,pipelineLayout,nullptr);
            if(descriptorPool) vkDestroyDescriptorPool(device,descriptorPool,nullptr);
            if(layout) vkDestroyDescriptorSetLayout(device,layout,nullptr);
            vkDestroyDevice(device,nullptr);
        }
        if(instance && vkDestroyInstance) vkDestroyInstance(instance,nullptr);
    }

    void start()
    {
        auto get=loader.entry();
        check(get!=nullptr);
        auto create=reinterpret_cast<PFN_vkCreateInstance>(get(nullptr,"vkCreateInstance"));
        check(create!=nullptr);
        VkApplicationInfo app{VK_STRUCTURE_TYPE_APPLICATION_INFO};
        app.pApplicationName="libass-vmod";
        app.apiVersion=VK_API_VERSION_1_0;
        VkInstanceCreateInfo ic{VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO};
        ic.pApplicationInfo=&app;
        vkcheck(create(&ic,nullptr,&instance));
#define LOAD(name) vk##name=reinterpret_cast<PFN_vk##name>(get(instance,"vk" #name)); check(vk##name!=nullptr);
        VMOD_VK_FUNCTIONS(LOAD)
#undef LOAD
        choose();
        float priority=1;
        VkDeviceQueueCreateInfo qi{VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO};
        qi.queueFamilyIndex=family;
        qi.queueCount=1;
        qi.pQueuePriorities=&priority;
        VkDeviceCreateInfo d{VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO};
        d.queueCreateInfoCount=1;
        d.pQueueCreateInfos=&qi;
        VkPhysicalDeviceFeatures available{}, enabled{};
        vkGetPhysicalDeviceFeatures(physical,&available);
        enabled.shaderFloat64=available.shaderFloat64;
        d.pEnabledFeatures=&enabled;
        vkcheck(vkCreateDevice(physical,&d,nullptr,&device));
        vkGetDeviceQueue(device,family,0,&queue);

        uint32_t bindings=1, sets=1, constants=sizeof(Pass);
#ifdef VMOD_PARTICLES
        const auto& limits=properties.limits;
        if(enabled.shaderFloat64 && limits.maxPerStageDescriptorStorageBuffers>=5 &&
           limits.maxDescriptorSetStorageBuffers>=5 && limits.maxComputeWorkGroupSize[0]>=128 &&
           limits.maxComputeWorkGroupCount[0]>=32768 && limits.maxComputeSharedMemorySize>=16384)
        {
            bindings=5;
            sets=2;
            constants=sizeof(vsfm::particles::Config);
        }
#endif
        VkDescriptorSetLayoutBinding binding[5]{};
        for(uint32_t i=0; i<bindings; ++i)
        {
            binding[i].binding=i;
            binding[i].descriptorType=VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
            binding[i].descriptorCount=1;
            binding[i].stageFlags=VK_SHADER_STAGE_COMPUTE_BIT;
        }
        VkDescriptorSetLayoutCreateInfo l{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
        l.bindingCount=bindings;
        l.pBindings=binding;
        vkcheck(vkCreateDescriptorSetLayout(device,&l,nullptr,&layout));
        VkDescriptorPoolSize poolSize{VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,bindings*sets};
        VkDescriptorPoolCreateInfo pool{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
        pool.maxSets=sets;
        pool.poolSizeCount=1;
        pool.pPoolSizes=&poolSize;
        vkcheck(vkCreateDescriptorPool(device,&pool,nullptr,&descriptorPool));
        VkDescriptorSetAllocateInfo a{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
        a.descriptorPool=descriptorPool;
        a.descriptorSetCount=1;
        a.pSetLayouts=&layout;
        vkcheck(vkAllocateDescriptorSets(device,&a,&set));
#ifdef VMOD_PARTICLES
        if(sets==2) vkcheck(vkAllocateDescriptorSets(device,&a,&particleSet));
#endif

        VkPushConstantRange push{VK_SHADER_STAGE_COMPUTE_BIT,0,constants};
        VkPipelineLayoutCreateInfo pl{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
        pl.setLayoutCount=1;
        pl.pSetLayouts=&layout;
        pl.pushConstantRangeCount=1;
        pl.pPushConstantRanges=&push;
        vkcheck(vkCreatePipelineLayout(device,&pl,nullptr,&pipelineLayout));
        pipeline=makePipeline(vmodBlurCode,sizeof(vmodBlurCode));
        check(pipeline!=VK_NULL_HANDLE);
        if(enabled.shaderFloat64) noisePipeline=makePipeline(vmodNoiseCode,sizeof(vmodNoiseCode));
        VkCommandPoolCreateInfo cp{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};
        cp.flags=VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
        cp.queueFamilyIndex=family;
        vkcheck(vkCreateCommandPool(device,&cp,nullptr,&commandPool));
        VkCommandBufferAllocateInfo ca{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
        ca.commandPool=commandPool;
        ca.level=VK_COMMAND_BUFFER_LEVEL_PRIMARY;
        ca.commandBufferCount=1;
        vkcheck(vkAllocateCommandBuffers(device,&ca,&cmd));
    }

    const char* name() const override { return properties.deviceName; }

    bool integrated() const override { return properties.deviceType==VK_PHYSICAL_DEVICE_TYPE_INTEGRATED_GPU; }
    bool supportsNoise() const override { return noisePipeline!=VK_NULL_HANDLE; }

#ifdef VMOD_PARTICLES
#include "VulkanParticles.inl"
#endif

    const uint32_t* runNoise(const void* field, size_t words, const Pass& pass) override
    {
        return readback(field,words,&pass,1);
    }

    uint32_t* mapCoverage(size_t words) override
    {
        reserve(words*sizeof(uint32_t));
        return static_cast<uint32_t*>(host.map);
    }

    bool run(uint32_t* data, size_t words, const Pass* p, int count) override
    {
        // Coverage was packed straight into the coherent mapping. Read
        // only the final plane and leave it mapped for the CPU unpack.
        return readback(nullptr,words,p,count)==data;
    }

private:
    const uint32_t* readback(const void* data, size_t words, const Pass* p, int count)
    {
        const uint32_t width=p->operation!=3 && p->packed() ? (p->w+1)/2 : p->w;
        const bool sparse=p->operation==6;
        const size_t bytes=words*sizeof(uint32_t);
        // The first source starts just after all sparse tile descriptors.
        // Only the active prefix is dispatched on any one pass.
        const size_t result=(sparse ? words-p->src : size_t(width)*p->h)*sizeof(uint32_t);
        // A noise job uploads only its 9504-byte field and reads back
        // the colours. Coverage jobs ping-pong two full-sized planes.
        const auto kernel=p->operation==3 ? noisePipeline : pipeline;
        check(kernel!=VK_NULL_HANDLE);
        if(data)
        {
            reserve(std::max(bytes,result));
            memcpy(host.map,data,bytes);
        }
        else check(bytes<=capacity && result<=capacity);
        beginCommands();
        VkBufferCopy copy{0,0,bytes};
        vkCmdCopyBuffer(cmd,host.handle,work.handle,1,&copy);
        constexpr auto compute=VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT;
        constexpr auto transfer=VK_PIPELINE_STAGE_TRANSFER_BIT;
        if(sparse)
        {
            barrier(transfer,VK_ACCESS_TRANSFER_WRITE_BIT,transfer,VK_ACCESS_TRANSFER_READ_BIT);
            VkBufferCopy initial{bytes-result,bytes,result};
            vkCmdCopyBuffer(cmd,work.handle,work.handle,1,&initial);
        }
        barrier(transfer,VK_ACCESS_TRANSFER_WRITE_BIT,compute,VK_ACCESS_SHADER_READ_BIT|VK_ACCESS_SHADER_WRITE_BIT);
        vkCmdBindPipeline(cmd,VK_PIPELINE_BIND_POINT_COMPUTE,kernel);
        vkCmdBindDescriptorSets(cmd,VK_PIPELINE_BIND_POINT_COMPUTE,pipelineLayout,0,1,&set,0,nullptr);
        for(int i=0; i<count; ++i)
        {
            if(i) barrier(compute,VK_ACCESS_SHADER_WRITE_BIT,compute,VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT);
            vkCmdPushConstants(cmd,pipelineLayout,VK_SHADER_STAGE_COMPUTE_BIT,0,sizeof(Pass),p+i);
            if(sparse) vkCmdDispatch(cmd,p[i].radius,1,1);
            else vkCmdDispatch(cmd,(width+15)/16,(p[i].h+15)/16,1);
        }
        // Constant pixels in the two sparse halos were written by the
        // initial transfers rather than by a compute dispatch.
        barrier(sparse ? compute|transfer : compute,
                sparse ? VK_ACCESS_SHADER_WRITE_BIT|VK_ACCESS_TRANSFER_WRITE_BIT : VK_ACCESS_SHADER_WRITE_BIT,
                transfer,VK_ACCESS_TRANSFER_READ_BIT);
        copy.srcOffset=size_t(p[count-1].dst)*sizeof(uint32_t);
        copy.size=result;
        vkCmdCopyBuffer(cmd,work.handle,host.handle,1,&copy);
        barrier(transfer,VK_ACCESS_TRANSFER_WRITE_BIT,VK_PIPELINE_STAGE_HOST_BIT,VK_ACCESS_HOST_READ_BIT);
        submit();
        return static_cast<const uint32_t*>(host.map);
    }
};
} // namespace

std::unique_ptr<Device> openVulkan()
{
    std::unique_ptr<Vulkan> gpu(new Vulkan());
    gpu->start();
    return std::unique_ptr<Device>(gpu.release());
}
} // namespace vmod
