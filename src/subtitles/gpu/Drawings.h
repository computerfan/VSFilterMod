#pragma once
#include "../ComputeSession.h"
#include "../../../tools/particles/Renderer.h"

namespace vsfm {
namespace particles {
struct Drawings : Renderer
{
    void init(Packet* packet, bool mapped)
    {
        constexpr size_t maskBytes = MaskBytes;
        if(gpu::Reuse(gpu::Effect::Drawings,vk,mapped)) packet->available |= gpu::Reused;
        else vk.open("VSFilterMod Particles",true,maskBytes,5,mapped);
        vk.create(Screen,4096,surface,vk.local);
        direct = vk.importHost(Upload,packet,MapBytes);
        if(!direct)
        {
            vk.create(Upload,sizeof(Packet),VK_BUFFER_USAGE_TRANSFER_SRC_BIT,vk.host|VK_MEMORY_PROPERTY_HOST_CACHED_BIT);
            vk.create(Download,sizeof(Packet::pixels),VK_BUFFER_USAGE_TRANSFER_DST_BIT,vk.host|VK_MEMORY_PROPERTY_HOST_CACHED_BIT);
        }
        // Start with composite and the small non-rotating pipeline. Driver
        // compilation of rarer variants also stays off the render thread.
        Config common{};
        common.side = Side;
        common.maskRows = 1;
        initKernels(&common);
        packet->pipelines = (1u << variant(common)) | (1u << 1);
    }

    bool run(Packet& packet)
    {
        if(packet.prepare)
        {
            const unsigned slot = packet.prepare;
            if(slot < 2 || slot >= 6) return false;
            ensure(slot, VK_NULL_HANDLE);
            packet.pipelines |= 1u << slot;
            return true;
        }
        const Config p = packet.config;
        if(!Valid(p)) return false;
        const size_t pixels = size_t(p.width)*p.height*4;
        prepare(p);
        vk.grow(Screen,pixels,surface);
        uint32_t total = 0;
        for(unsigned i=Jobs; i<=Screen; ++i) total += (uint32_t)(vk.buffers[i].size/1024);
        packet.localKiB = total;
        vk.begin();
        record(packet,p);
        if(direct) vk.read(Screen,Upload,pixels,offsetof(Packet,pixels));
        else
        {
            vk.read(Screen,Download,pixels);
            memcpy(packet.pixels,vk.buffers[Download].map,pixels);
        }
        return true;
    }
};
}
}
