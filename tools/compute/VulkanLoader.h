#pragma once
#include "../../src/subtitles/gpu/Driver.h"
#define VK_NO_PROTOTYPES
#include "headers/vulkan_core.h"

namespace vsfm {
// Only core 1.0/1.1 loader exports here. The optional host import function
// is resolved from the device after enabling the corresponding extension.
struct VulkanLoader
{
    gpu::SystemLibrary library{L"vulkan-1.dll"};
#define LOAD(name) PFN_##name name = library.get<PFN_##name>(#name)
    LOAD(vkAllocateCommandBuffers);
    LOAD(vkAllocateDescriptorSets);
    LOAD(vkAllocateMemory);
    LOAD(vkBeginCommandBuffer);
    LOAD(vkBindBufferMemory);
    LOAD(vkCmdBindDescriptorSets);
    LOAD(vkCmdBindPipeline);
    LOAD(vkCmdCopyBuffer);
    LOAD(vkCmdDispatch);
    LOAD(vkCmdFillBuffer);
    LOAD(vkCmdPipelineBarrier);
    LOAD(vkCmdPushConstants);
    LOAD(vkCmdUpdateBuffer);
    LOAD(vkCreateBuffer);
    LOAD(vkCreateCommandPool);
    LOAD(vkCreateComputePipelines);
    LOAD(vkCreateDescriptorPool);
    LOAD(vkCreateDescriptorSetLayout);
    LOAD(vkCreateDevice);
    LOAD(vkCreateFence);
    LOAD(vkCreateInstance);
    LOAD(vkCreatePipelineLayout);
    LOAD(vkCreateShaderModule);
    LOAD(vkDestroyBuffer);
    LOAD(vkDestroyCommandPool);
    LOAD(vkDestroyDescriptorPool);
    LOAD(vkDestroyDescriptorSetLayout);
    LOAD(vkDestroyDevice);
    LOAD(vkDestroyFence);
    LOAD(vkDestroyInstance);
    LOAD(vkDestroyPipeline);
    LOAD(vkDestroyPipelineLayout);
    LOAD(vkDestroyShaderModule);
    LOAD(vkDeviceWaitIdle);
    LOAD(vkEndCommandBuffer);
    LOAD(vkEnumerateDeviceExtensionProperties);
    LOAD(vkEnumeratePhysicalDevices);
    LOAD(vkFreeMemory);
    LOAD(vkGetBufferMemoryRequirements);
    LOAD(vkGetDeviceProcAddr);
    LOAD(vkGetDeviceQueue);
    LOAD(vkGetPhysicalDeviceExternalBufferProperties);
    LOAD(vkGetPhysicalDeviceFeatures);
    LOAD(vkGetPhysicalDeviceMemoryProperties);
    LOAD(vkGetPhysicalDeviceProperties);
    LOAD(vkGetPhysicalDeviceProperties2);
    LOAD(vkGetPhysicalDeviceQueueFamilyProperties);
    LOAD(vkMapMemory);
    LOAD(vkQueueSubmit);
    LOAD(vkResetCommandBuffer);
    LOAD(vkResetFences);
    LOAD(vkUnmapMemory);
    LOAD(vkUpdateDescriptorSets);
    LOAD(vkWaitForFences);
#undef LOAD
};
}
