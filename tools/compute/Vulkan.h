#pragma once
#include <windows.h>
#include <vulkan/vulkan.h>
#include <cstdint>
#include <cstring>
#include <stdexcept>
#include <string>
#include <vector>

// Used in the optional workers and the separate CUDA surface adapter.
// The classic filter path keeps driver calls in the child processes.
namespace vsfm {
#define VK(x) do { VkResult r_=(x); if(r_!=VK_SUCCESS) throw std::runtime_error(std::string(#x)+" = "+std::to_string(r_)); } while(0)
struct Compute
{
    VkInstance instance{}; VkPhysicalDevice pd{}; VkDevice dev{}; VkQueue queue{};
    VkDescriptorSetLayout sl{}; VkDescriptorPool dp{}; VkDescriptorSet ds{};
    VkPipelineLayout layout{}; VkPipeline pipes[6]{};
    VkCommandPool pool{}; VkCommandBuffer cmd{}; VkFence fence{};
    static constexpr auto host = VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;
    static constexpr auto local = VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT;
    struct B { VkBuffer buf{}; VkDeviceMemory mem{}; void* map{}; VkDeviceSize size{}; };
    B buffers[10];
    std::string name;
    uint32_t family = ~0u;
    PFN_vkGetMemoryHostPointerPropertiesEXT hostProperties = nullptr;
    Compute() = default;
    Compute(const Compute&) = delete;
    Compute& operator=(const Compute&) = delete;

    static bool useStaging()
    {
        wchar_t flag[4]{};
        return GetEnvironmentVariableW(L"VSFILTERMOD_GPU_STAGING",flag,_countof(flag))==1 && flag[0]==L'1';
    }

    static void check(bool ok, const char* op) {
        if(!ok) throw std::runtime_error(op);
    }

    void create(unsigned index, VkDeviceSize bytes, VkBufferUsageFlags flags, VkMemoryPropertyFlags props){
        B& b=buffers[index];
        b.size=bytes;
        VkBufferCreateInfo ci{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
        ci.size=bytes; ci.usage=flags; ci.sharingMode=VK_SHARING_MODE_EXCLUSIVE;
        VK(vkCreateBuffer(dev,&ci,nullptr,&b.buf));
        VkMemoryRequirements req; vkGetBufferMemoryRequirements(dev,b.buf,&req);
        VkPhysicalDeviceMemoryProperties mp; vkGetPhysicalDeviceMemoryProperties(pd,&mp);
        unsigned i=0;
        while(i<mp.memoryTypeCount && (!(req.memoryTypeBits&(1u<<i)) ||
              (mp.memoryTypes[i].propertyFlags&props)!=props)) i++;
        // HOST_CACHED is a hint for the readback path, not a prerequisite.
        if(i==mp.memoryTypeCount && (props&VK_MEMORY_PROPERTY_HOST_CACHED_BIT))
        {
            props &= ~VK_MEMORY_PROPERTY_HOST_CACHED_BIT;
            i=0;
            while(i<mp.memoryTypeCount && (!(req.memoryTypeBits&(1u<<i)) ||
                  (mp.memoryTypes[i].propertyFlags&props)!=props)) i++;
        }
        check(i<mp.memoryTypeCount,"No suitable Vulkan memory type");
        VkMemoryAllocateInfo ai{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
        ai.memoryTypeIndex=i; ai.allocationSize=req.size;
        VK(vkAllocateMemory(dev,&ai,nullptr,&b.mem));
        VK(vkBindBufferMemory(dev,b.buf,b.mem,0));
        if(props&VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT) VK(vkMapMemory(dev,b.mem,0,bytes,0,&b.map));
    }

    void release(B& b)
    {
        if(b.map) vkUnmapMemory(dev,b.mem);
        vkDestroyBuffer(dev,b.buf,nullptr);
        vkFreeMemory(dev,b.mem,nullptr);
        b = {};
    }

    // The preceding submission is always fenced before this can be called.
    // Buffer contents are discarded. Callers with resident data (the sharp
    // atlas) must upload their whole prefix again after a resize.
    bool grow(unsigned slot, size_t bytes, VkBufferUsageFlags flags, size_t quantum = 1u << 20)
    {
        if(bytes<=buffers[slot].size) return false;
        release(buffers[slot]);
        create(slot,(bytes+quantum-1)/quantum*quantum,flags,local);
        VkDescriptorBufferInfo info{buffers[slot].buf,0,buffers[slot].size};
        VkWriteDescriptorSet update{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
        update.dstSet=ds; update.dstBinding=slot;
        update.descriptorType=VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
        update.descriptorCount=1; update.pBufferInfo=&info;
        vkUpdateDescriptorSets(dev,1,&update,0,nullptr);
        return true;
    }

    // Import the page-file-backed IPC mapping as a transfer buffer when
    // supported. The device never uses a host pointer as a shader address.
    // Only coherent mappings are eligible; otherwise use normal staging.
    bool importHost(unsigned index, void* address, size_t bytes)
    {
        if(!hostProperties || !address) return false;
        constexpr auto kind = VK_EXTERNAL_MEMORY_HANDLE_TYPE_HOST_ALLOCATION_BIT_EXT;
        VkPhysicalDeviceExternalMemoryHostPropertiesEXT hostInfo{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_EXTERNAL_MEMORY_HOST_PROPERTIES_EXT};
        VkPhysicalDeviceProperties2 info{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2};
        info.pNext=&hostInfo;
        vkGetPhysicalDeviceProperties2(pd,&info);
        const auto alignment=hostInfo.minImportedHostPointerAlignment;
        if(!alignment || (uintptr_t)address%alignment || bytes%alignment) return false;
        const auto usage = VK_BUFFER_USAGE_TRANSFER_SRC_BIT|VK_BUFFER_USAGE_TRANSFER_DST_BIT;
        VkPhysicalDeviceExternalBufferInfo query{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_EXTERNAL_BUFFER_INFO};
        query.usage=usage; query.handleType=kind;
        VkExternalBufferProperties external{VK_STRUCTURE_TYPE_EXTERNAL_BUFFER_PROPERTIES};
        vkGetPhysicalDeviceExternalBufferProperties(pd,&query,&external);
        const auto flags=external.externalMemoryProperties.externalMemoryFeatures;
        if(!(flags&VK_EXTERNAL_MEMORY_FEATURE_IMPORTABLE_BIT) || (flags&VK_EXTERNAL_MEMORY_FEATURE_DEDICATED_ONLY_BIT))
            return false;

        VkMemoryHostPointerPropertiesEXT ptr{VK_STRUCTURE_TYPE_MEMORY_HOST_POINTER_PROPERTIES_EXT};
        if(hostProperties(dev,kind,address,&ptr)!=VK_SUCCESS) return false;
        VkExternalMemoryBufferCreateInfo ext{VK_STRUCTURE_TYPE_EXTERNAL_MEMORY_BUFFER_CREATE_INFO};
        ext.handleTypes=kind;
        VkBufferCreateInfo ci{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
        ci.pNext=&ext; ci.size=bytes; ci.usage=usage; ci.sharingMode=VK_SHARING_MODE_EXCLUSIVE;
        B b;
        if(vkCreateBuffer(dev,&ci,nullptr,&b.buf)!=VK_SUCCESS) return false;
        VkMemoryRequirements req;
        vkGetBufferMemoryRequirements(dev,b.buf,&req);
        VkPhysicalDeviceMemoryProperties mp;
        vkGetPhysicalDeviceMemoryProperties(pd,&mp);
        VkImportMemoryHostPointerInfoEXT imp{VK_STRUCTURE_TYPE_IMPORT_MEMORY_HOST_POINTER_INFO_EXT};
        imp.handleType=kind; imp.pHostPointer=address;
        for(unsigned i=0; i<mp.memoryTypeCount && req.size<=bytes; ++i)
        {
            if(!(req.memoryTypeBits & ptr.memoryTypeBits & (1u<<i)) || (mp.memoryTypes[i].propertyFlags&host)!=host) continue;
            VkMemoryAllocateInfo ai{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
            ai.pNext=&imp; ai.allocationSize=bytes; ai.memoryTypeIndex=i;
            if(vkAllocateMemory(dev,&ai,nullptr,&b.mem)!=VK_SUCCESS) { b.mem = {}; break; }
            if(vkBindBufferMemory(dev,b.buf,b.mem,0)==VK_SUCCESS)
            {
                b.size=bytes;
                buffers[index]=b;
                return true;
            }
            break;
        }
        vkDestroyBuffer(dev,b.buf,nullptr);
        vkFreeMemory(dev,b.mem,nullptr);
        return false;
    }

    struct DeviceMatch {
        const unsigned char* uuid;
        const char* const* extensions;
        unsigned count;
    };
    void open(const char* title, bool fp64, size_t bytes, unsigned numBindings, bool mapped = false,
              const DeviceMatch* match = nullptr) {
        VkApplicationInfo app{VK_STRUCTURE_TYPE_APPLICATION_INFO};
        app.pApplicationName=title; app.apiVersion=VK_API_VERSION_1_1;
        VkInstanceCreateInfo ic{VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO}; ic.pApplicationInfo=&app;
        VK(vkCreateInstance(&ic,nullptr,&instance));
        unsigned count=0; VK(vkEnumeratePhysicalDevices(instance,&count,nullptr)); check(count>0,"Vulkan devices");
        std::vector<VkPhysicalDevice> devices(count); VK(vkEnumeratePhysicalDevices(instance,&count,devices.data()));
        for(auto d : devices){
            VkPhysicalDeviceProperties pr; vkGetPhysicalDeviceProperties(d,&pr);
            VkPhysicalDeviceFeatures features; vkGetPhysicalDeviceFeatures(d,&features);
            if(pr.apiVersion < VK_API_VERSION_1_1 || pr.deviceType==VK_PHYSICAL_DEVICE_TYPE_CPU || (fp64 && !features.shaderFloat64) ||
               bytes>pr.limits.maxStorageBufferRange || numBindings>pr.limits.maxPerStageDescriptorStorageBuffers ||
               numBindings>pr.limits.maxDescriptorSetStorageBuffers) continue;
            if(match)
            {
                VkPhysicalDeviceIDProperties id{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ID_PROPERTIES};
                VkPhysicalDeviceProperties2 props{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2};
                props.pNext=&id;
                vkGetPhysicalDeviceProperties2(d,&props);
                if(memcmp(id.deviceUUID,match->uuid,VK_UUID_SIZE)!=0) continue;
            }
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
        std::vector<const char*> extensions;
        if(match) extensions.assign(match->extensions,match->extensions+match->count);
        const char* extension=VK_EXT_EXTERNAL_MEMORY_HOST_EXTENSION_NAME;
        bool canImport=false;
        if(mapped)
        {
            uint32_t n=0;
            VK(vkEnumerateDeviceExtensionProperties(pd,nullptr,&n,nullptr));
            std::vector<VkExtensionProperties> names(n);
            VK(vkEnumerateDeviceExtensionProperties(pd,nullptr,&n,names.data()));
            for(const auto& p : names) if(!strcmp(p.extensionName,extension))
            {
                extensions.push_back(extension);
                canImport=true;
                break;
            }
        }
        dc.enabledExtensionCount=(uint32_t)extensions.size();
        dc.ppEnabledExtensionNames=extensions.data();
        VK(vkCreateDevice(pd,&dc,nullptr,&dev)); vkGetDeviceQueue(dev,family,0,&queue);
        if(canImport)
            hostProperties=(PFN_vkGetMemoryHostPointerPropertiesEXT)vkGetDeviceProcAddr(dev,"vkGetMemoryHostPointerPropertiesEXT");
    }

    // Bind the first n buffers as storage buffers. Remaining buffers are
    // staging only and never visible to a shader.
    void bind(unsigned n, unsigned pushBytes = 0) {
        check(n && n <= 10, "descriptor count");
        VkDescriptorSetLayoutBinding bindings[10]{};
        for(unsigned i=0;i<n;i++) {
            bindings[i].binding=i; bindings[i].descriptorType=VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
            bindings[i].descriptorCount=1; bindings[i].stageFlags=VK_SHADER_STAGE_COMPUTE_BIT;
        }
        VkDescriptorSetLayoutCreateInfo dsli{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
        dsli.bindingCount=n; dsli.pBindings=bindings; VK(vkCreateDescriptorSetLayout(dev,&dsli,nullptr,&sl));
        VkPipelineLayoutCreateInfo pli{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
        VkPushConstantRange range{VK_SHADER_STAGE_COMPUTE_BIT,0,pushBytes};
        if(pushBytes) { pli.pushConstantRangeCount=1; pli.pPushConstantRanges=&range; }
        pli.setLayoutCount=1; pli.pSetLayouts=&sl; VK(vkCreatePipelineLayout(dev,&pli,nullptr,&layout));
        VkDescriptorPoolSize ps{VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,n};
        VkDescriptorPoolCreateInfo pi{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
        pi.maxSets=1; pi.poolSizeCount=1; pi.pPoolSizes=&ps; VK(vkCreateDescriptorPool(dev,&pi,nullptr,&dp));
        VkDescriptorSetAllocateInfo ai{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
        ai.descriptorPool=dp; ai.descriptorSetCount=1; ai.pSetLayouts=&sl; VK(vkAllocateDescriptorSets(dev,&ai,&ds));
        VkDescriptorBufferInfo bi[10]{};
        VkWriteDescriptorSet writes[10]{};
        for(unsigned i=0;i<n;i++){
            bi[i]={buffers[i].buf,0,buffers[i].size};
            auto& w=writes[i]; w.sType=VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET; w.dstSet=ds; w.dstBinding=i;
            w.descriptorCount=1; w.descriptorType=VK_DESCRIPTOR_TYPE_STORAGE_BUFFER; w.pBufferInfo=&bi[i];
        }
        vkUpdateDescriptorSets(dev,n,writes,0,nullptr);
        VkCommandPoolCreateInfo cpi{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};
        cpi.flags=VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT; cpi.queueFamilyIndex=family;
        VK(vkCreateCommandPool(dev,&cpi,nullptr,&pool));
        VkCommandBufferAllocateInfo ca{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
        ca.commandPool=pool; ca.level=VK_COMMAND_BUFFER_LEVEL_PRIMARY; ca.commandBufferCount=1;
        VK(vkAllocateCommandBuffers(dev,&ca,&cmd));
        VkFenceCreateInfo fi{VK_STRUCTURE_TYPE_FENCE_CREATE_INFO}; VK(vkCreateFence(dev,&fi,nullptr,&fence));
    }

    template<size_t N> void pipeline(unsigned slot, const uint32_t (&words)[N], VkPipelineCache cache = VK_NULL_HANDLE) {
        VkShaderModule sh{};
        VkShaderModuleCreateInfo sci{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};
        sci.codeSize=sizeof(words); sci.pCode=words; VK(vkCreateShaderModule(dev,&sci,nullptr,&sh));
        VkComputePipelineCreateInfo ci{VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO}; ci.layout=layout;
        ci.stage.sType=VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
        ci.stage.stage=VK_SHADER_STAGE_COMPUTE_BIT; ci.stage.module=sh; ci.stage.pName="main";
        VkResult result=vkCreateComputePipelines(dev,cache,1,&ci,nullptr,&pipes[slot]);
        vkDestroyShaderModule(dev,sh,nullptr);
        VK(result);
    }

    void barrier(VkPipelineStageFlags from, VkPipelineStageFlags to, VkAccessFlags a, VkAccessFlags b){
        VkMemoryBarrier mb{VK_STRUCTURE_TYPE_MEMORY_BARRIER}; mb.srcAccessMask=a; mb.dstAccessMask=b;
        vkCmdPipelineBarrier(cmd,from,to,0,1,&mb,0,nullptr,0,nullptr);
    }
    void begin(){
        VK(vkResetCommandBuffer(cmd,0));
        VkCommandBufferBeginInfo cbi{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
        cbi.flags=VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
        VK(vkBeginCommandBuffer(cmd,&cbi));
        vkCmdBindDescriptorSets(cmd,VK_PIPELINE_BIND_POINT_COMPUTE,layout,0,1,&ds,0,nullptr);
    }
    void dispatch(unsigned slot, unsigned x, unsigned y){
        vkCmdBindPipeline(cmd,VK_PIPELINE_BIND_POINT_COMPUTE,pipes[slot]);
        vkCmdDispatch(cmd,x,y,1);
    }
    void copy(unsigned src, unsigned dst, VkDeviceSize bytes, VkDeviceSize from = 0, VkDeviceSize to = 0,
              VkCommandBuffer commands = VK_NULL_HANDLE){
        VkBufferCopy cp{from,to,bytes};
        vkCmdCopyBuffer(commands ? commands : cmd,buffers[src].buf,buffers[dst].buf,1,&cp);
    }
    void read(unsigned src, unsigned dst, size_t bytes, VkDeviceSize offset=0){
        barrier(VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,VK_PIPELINE_STAGE_TRANSFER_BIT,
                VK_ACCESS_SHADER_WRITE_BIT,VK_ACCESS_TRANSFER_READ_BIT);
        copy(src,dst,bytes,0,offset);
        barrier(VK_PIPELINE_STAGE_TRANSFER_BIT,VK_PIPELINE_STAGE_HOST_BIT,
                VK_ACCESS_TRANSFER_WRITE_BIT,VK_ACCESS_HOST_READ_BIT);
        VK(vkEndCommandBuffer(cmd));
        VkSubmitInfo si{VK_STRUCTURE_TYPE_SUBMIT_INFO}; si.commandBufferCount=1; si.pCommandBuffers=&cmd;
        VK(vkResetFences(dev,1,&fence)); VK(vkQueueSubmit(queue,1,&si,fence)); VK(vkWaitForFences(dev,1,&fence,VK_TRUE,3000000000ULL));
    }
    ~Compute(){
        if(dev) {
            vkDeviceWaitIdle(dev);
            vkDestroyFence(dev,fence,nullptr); vkDestroyCommandPool(dev,pool,nullptr);
            vkDestroyDescriptorPool(dev,dp,nullptr);
            for(auto p : pipes) vkDestroyPipeline(dev,p,nullptr);
            vkDestroyPipelineLayout(dev,layout,nullptr);
            vkDestroyDescriptorSetLayout(dev,sl,nullptr);
            for(B& b : buffers) release(b);
            vkDestroyDevice(dev,nullptr);
        }
        if(instance) vkDestroyInstance(instance,nullptr);
    }
};

#undef VK
}
