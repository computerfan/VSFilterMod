#pragma once
#include <algorithm>
#include <cstring>
#include "../../src/subtitles/ParticleProtocol.h"
#include "../compute/Vulkan.h"
#ifndef VSFM_EMBEDDED_COMPUTE
#include "particle_code.h"
#endif

namespace vsfm {
namespace particles {
// Common GPU work. Each owner sets up its own output, synchronization,
// and lifetime. No download is recorded here.
struct Renderer
{
    vsfm::Compute vk;
    enum { Jobs, Atlas, Bins, Masks, Screen, Upload, Download };
    bool direct = false;
    JobLayout layout;
    struct Dispatch { Config config; JobLayout jobs; };
    static_assert(sizeof(Dispatch)==sizeof(Config)+sizeof(JobLayout),"particle dispatch layout");
    static constexpr auto upload = VK_BUFFER_USAGE_STORAGE_BUFFER_BIT|VK_BUFFER_USAGE_TRANSFER_DST_BIT;
    static constexpr auto surface = upload|VK_BUFFER_USAGE_TRANSFER_SRC_BIT;
    static unsigned variant(const Config& p)
    {
        return ExposurePipeline(p);
    }

    void ensure(unsigned slot,VkPipelineCache cache)
    {
#ifdef VSFM_EMBEDDED_COMPUTE
        constexpr unsigned expose=VSFM_EXPOSE, composite=VSFM_COMPOSITE, exposeLarge=VSFM_LARGE;
        constexpr unsigned exposeRotated=VSFM_ROTATE, exposeSmallRotated=VSFM_SMALL_ROTATE, exposeExtended=VSFM_EXTENDED;
#endif
        if(vk.pipes[slot]) return;
        switch(slot)
        {
        case 0: vk.pipeline(0,expose,cache); break;
        case 1: vk.pipeline(1,composite,cache); break;
        case 2: vk.pipeline(2,exposeLarge,cache); break;
        case 3: vk.pipeline(3,exposeRotated,cache); break;
        case 4: vk.pipeline(4,exposeSmallRotated,cache); break;
        case 5: vk.pipeline(5,exposeExtended,cache); break;
        }
    }

    // Start with one requested variant, or precompile all when probing.
    void initKernels(const Config* first=nullptr,VkPipelineCache cache=VK_NULL_HANDLE)
    {
        // Small initial bindings keep probing cheap. Grow in MiB increments
        // once the clipped size and the number of moving masks are known.
        for(unsigned i=Jobs; i<=Bins; ++i) vk.create(i,4096,upload,vk.local);
        vk.create(Masks,4096,VK_BUFFER_USAGE_STORAGE_BUFFER_BIT,vk.local);
        vk.bind(5,sizeof(Dispatch));
        if(!first) for(unsigned i=0;i<6;i++) ensure(i,cache);
        else
        {
            ensure(1,cache);
            if(first->maskRows) ensure(variant(*first),cache);
        }
    }

    // Do this only after the previous submission's fence has signaled.
    void prepare(const Config& p,JobLayout form={})
    {
        layout=form;
        vk.grow(Jobs,layout.bytes(p.count),upload);
        const bool newAtlas = vk.grow(Atlas,p.atlas*4ULL,upload);
        cached = newAtlas ? 0 : p.cached;
        vk.grow(Bins,layout.binWords(p.bins)*4ULL,upload);
        if(p.maskRows)
            vk.grow(Masks,p.maskRows*2ULL*p.side,VK_BUFFER_USAGE_STORAGE_BUFFER_BIT,4u<<20);
    }

    size_t cached = 0;
    struct Traffic {
        uint64_t jobs=0, atlas=0, bins=0;
    } traffic;
    void transfers(const Packet& packet, const Config& p, VkCommandBuffer commands)
    {
        traffic={};
        size_t offset = 0;
        auto put = [&](unsigned slot, const void* data, size_t size, size_t to=0)
        {
            if(slot==Jobs) traffic.jobs+=size;
            else if(slot==Atlas) traffic.atlas+=size;
            else if(slot==Bins) traffic.bins+=size;
            if(direct) offset = static_cast<const char*>(data)-reinterpret_cast<const char*>(&packet);
            else memcpy(static_cast<char*>(vk.buffers[Upload].map)+offset,data,size);
            vk.copy(Upload,slot,size,offset,to,commands);
            offset += (size+4095u)&~size_t(4095);
        };
        const void* data=layout.stride ? static_cast<const void*>(packet.pixels) : packet.jobs;
        put(Jobs,data,layout.bytes(p.count));
        if(p.atlas!=cached)
            put(Atlas,packet.atlas+cached,(p.atlas-cached)*4,cached*4);
        put(Bins,packet.bins,layout.binWords(p.bins)*4ULL);
        if(!p.uniform) put(Screen,packet.pixels,size_t(p.width)*p.height*4);
    }

    void record(const Packet& packet, Config p, bool transferred=false, bool underlay=false)
    {
        if(!transferred) transfers(packet,p,vk.cmd);
        // The surface may have seeded the output directly with earlier
        // events. Only the shader needs the non-uniform flag in this case.
        if(underlay) p.uniform=0;
        vk.barrier(VK_PIPELINE_STAGE_TRANSFER_BIT,VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
                   VK_ACCESS_TRANSFER_WRITE_BIT,VK_ACCESS_SHADER_READ_BIT|VK_ACCESS_SHADER_WRITE_BIT);
        const Dispatch dispatch{p,layout};
        vk.constants(&dispatch,sizeof dispatch);
        if(p.maskRows)
        {
            const unsigned count=layout.paired ? layout.paired : p.count;
            const unsigned rows = (count+32767u)/32768u;
            vk.dispatch(variant(p),(count+rows-1)/rows,rows);
            vk.barrier(VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
                       VK_ACCESS_SHADER_WRITE_BIT,VK_ACCESS_SHADER_READ_BIT);
        }
        vk.dispatch(1,(p.width+Tile-1)/Tile,(p.height+Tile-1)/Tile);
    }
};
}
}
