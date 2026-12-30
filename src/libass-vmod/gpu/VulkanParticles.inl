// Part of Vulkan. Record the entire sorted run on the same queue and
// command buffer as blur and noise. No device allocations on CPU-only tracks.
    bool supportsParticles() const override { return particleSet!=VK_NULL_HANDLE; }

private:
    // Keep the planning map stable when the clipped output changes.
    // A coherent and cached output can be used directly for pure writes.
    size_t binOffset=0;
    bool mappedScreen=true, usingSurface=false;

    void bindParticles(unsigned slot, const Buffer& b, size_t size)
    {
        VkDescriptorBufferInfo info{b.handle,0,size};
        VkWriteDescriptorSet write{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
        write.dstSet=particleSet;
        write.dstBinding=slot;
        write.descriptorCount=1;
        write.descriptorType=VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
        write.pBufferInfo=&info;
        vkUpdateDescriptorSets(device,1,&write,0,nullptr);
    }

    void particleBuffer(unsigned slot, size_t bytes)
    {
        auto& b=particleBuffers[slot];
        const size_t size=(std::max<size_t>(1,bytes)+65535)&~size_t(65535);
        if(size<=sizes[slot]) return;
        if(slot==Atlas) atlasBytes=0;
        release(b);
        sizes[slot]=0;
        const bool hostVisible=slot==Staging || slot==Surface || slot==Upload;
        if(!hostVisible) check(size<=properties.limits.maxStorageBufferRange);
        if(slot==Surface && mappedScreen)
        {
            try { createBuffer(b,size,true,true); }
            catch(const Unavailable&)
            {
                release(b);
                mappedScreen=false;
                createBuffer(b,size,true);
            }
        }
        else createBuffer(b,size,hostVisible);
        if(!hostVisible) bindParticles(slot,b,size);
        sizes[slot]=size;
    }

    VkPipeline particleKernel(unsigned key)
    {
        if(!kernels[key])
        {
            static const struct { const uint32_t* code; size_t bytes; } shaders[] = {
                {vmodParticle0,sizeof(vmodParticle0)}, {vmodParticle1,sizeof(vmodParticle1)},
                {vmodParticle2,sizeof(vmodParticle2)}, {vmodParticle3,sizeof(vmodParticle3)},
                {vmodParticle4,sizeof(vmodParticle4)}, {vmodParticle5,sizeof(vmodParticle5)},
                {vmodParticle6,sizeof(vmodParticle6)}
            };
            // The 32-wide rotation kernel can exchange a barrier for 1936
            // bytes less workgroup memory. Only build one pipeline per slot.
            // The barrier costs more than it saves on discrete GPUs.
            const bool compact=key==5 && integrated() && properties.vendorID==0x1002;
            const auto& shader=shaders[compact ? 6 : key];
            kernels[key]=makePipeline(shader.code,shader.bytes);
            check(kernels[key]!=VK_NULL_HANDLE);
        }
        return kernels[key];
    }

public:
    bool mapParticles(vsfm::particles::Packet& data, size_t bytes) override
    {
        using namespace vsfm::particles;
        if(compiling.valid())
        {
            if(compiling.wait_for(std::chrono::seconds(0))!=std::future_status::ready) return false;
            compiling.get();
        }
        if(auto current=owner.lock())
        {
            if(current!=data.owner) return false;
        }
        else atlasBytes=0;
        if(!data.owner) data.owner=std::make_shared<Packet::Owner>();
        owner=data.owner;
        check(bytes<=size_t(MaxPixels)*4 && data.jobCount && data.jobCount<=MaxJobs);
        // A job covers at most 32x32 pixels, or nine tiles. The prefix
        // also needs one offset and up to two compact words per tile.
        data.binCapacity=std::min(MaxBins,3*MaxTiles+1+9*data.jobCount);
        binOffset=size_t(data.jobCount)*sizeof(vsfm::particles::Job);
        particleBuffer(Staging,binOffset+data.binCapacity*4);
        auto* base=static_cast<char*>(particleBuffers[Staging].map);
        data.jobs=new (base) vsfm::particles::Job[data.jobCount];
        data.bins=new (base+binOffset) uint32_t[data.binCapacity];
        data.pixels=nullptr;
        data.screenBytes=0;
        return true;
    }

    bool mapParticleSurface(const vsfm::particles::Config& p,vsfm::particles::Packet& data) override
    {
        check(data.owner && owner.lock()==data.owner && p.count==data.jobCount &&
              p.bins<=data.binCapacity && data.jobs==particleBuffers[Staging].map);
        const size_t bytes=(p.patches ? p.pixels : size_t(p.width)*p.height)*4;
        particleBuffer(Surface,bytes);
        data.pixels=static_cast<uint32_t*>(particleBuffers[Surface].map);
        data.screenBytes=bytes;
        return true;
    }

    bool particles(const vsfm::particles::Config& p, vsfm::particles::Packet& data, bool background,
                   const std::function<void()>& preserve) override
    {
        using namespace vsfm::particles;
        check(Valid(p) && supportsParticles() && data.owner && owner.lock()==data.owner &&
              data.atlas && data.persistent<=p.atlas && p.count==data.jobCount && p.bins<=data.binCapacity &&
              data.jobs==particleBuffers[Staging].map && data.pixels==particleBuffers[Surface].map);
        const unsigned slot=p.maskRows ? ExposurePipeline(p) : 1;
        if(background && (!kernels[slot] || !kernels[1]))
        {
            // Only immutable shader code and the device are referenced.
            // Preparation polls completion before touching the kernels.
            compiling=std::async(std::launch::async,[this,slot] {
                particleKernel(1);
                particleKernel(slot);
            });
            return false;
        }
        const auto expose=p.maskRows ? particleKernel(slot) : VK_NULL_HANDLE;
        const auto composite=particleKernel(1);
        const size_t jobs=size_t(p.count)*sizeof(vsfm::particles::Job);
        const size_t atlas=p.atlas*4, bins=p.bins*4;
        const size_t pixels=(p.patches ? p.pixels : size_t(p.width)*p.height)*4;
        check(pixels==data.screenBytes && pixels<=sizes[Surface] && jobs==binOffset && binOffset+bins<=sizes[Staging]);
        particleBuffer(Jobs,jobs);
        particleBuffer(Atlas,atlas);
        particleBuffer(Bins,bins);
        particleBuffer(Masks,size_t(p.maskRows)*p.side*2);
        auto& staging=particleBuffers[Staging];
        auto& surface=particleBuffers[Surface];
        const bool direct=p.uniform && mappedScreen && pixels<=properties.limits.maxStorageBufferRange;
        if(direct) bindParticles(Screen,surface,pixels);
        else
        {
            particleBuffer(Screen,pixels);
            if(usingSurface) bindParticles(Screen,particleBuffers[Screen],sizes[Screen]);
        }
        usingSurface=direct;
        // Sharp masks are immutable until the track clears its stamp
        // cache. Temporary CPU exceptions are replaced on every frame.
        const size_t cached=std::min(atlasBytes,size_t(data.persistent)*4);
        // Growing the small atlas must not replace a whole mapped frame.
        // Bins are complete at this point. Use their unused staging tail,
        // falling back to a separate upload only for a larger delta.
        auto* source=&staging;
        size_t offset=binOffset+bins;
        if(cached<atlas)
        {
            if(atlas-cached>sizes[Staging]-offset)
            {
                particleBuffer(Upload,atlas-cached);
                source=&particleBuffers[Upload];
                offset=0;
            }
            memcpy(static_cast<char*>(source->map)+offset,data.atlas.get()+cached/4,atlas-cached);
        }

        beginCommands();
        const auto upload=[&](unsigned slot, size_t offset, size_t n) {
            VkBufferCopy copy{offset,0,n};
            vkCmdCopyBuffer(cmd,staging.handle,particleBuffers[slot].handle,1,&copy);
        };
        upload(Jobs,0,jobs);
        if(cached<atlas)
        {
            VkBufferCopy copy{offset,cached,atlas-cached};
            vkCmdCopyBuffer(cmd,source->handle,particleBuffers[Atlas].handle,1,&copy);
        }
        upload(Bins,binOffset,bins);
        if(!p.uniform)
        {
            VkBufferCopy copy{0,0,pixels};
            vkCmdCopyBuffer(cmd,surface.handle,particleBuffers[Screen].handle,1,&copy);
        }
        constexpr auto compute=VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT;
        constexpr auto transfer=VK_PIPELINE_STAGE_TRANSFER_BIT;
        barrier(transfer,VK_ACCESS_TRANSFER_WRITE_BIT,compute,VK_ACCESS_SHADER_READ_BIT|VK_ACCESS_SHADER_WRITE_BIT);
        vkCmdBindDescriptorSets(cmd,VK_PIPELINE_BIND_POINT_COMPUTE,pipelineLayout,0,1,&particleSet,0,nullptr);
        auto push=p;
        if(data.output) { check(p.uniform && !p.patches); push.uniform=data.output; }
        vkCmdPushConstants(cmd,pipelineLayout,VK_SHADER_STAGE_COMPUTE_BIT,0,sizeof(push),&push);
        if(expose)
        {
            vkCmdBindPipeline(cmd,VK_PIPELINE_BIND_POINT_COMPUTE,expose);
            // Balance rows so the last row leaves at most three idle
            // groups, even on tracks with just over 32768 jobs.
            const unsigned height=(p.count+32767u)/32768u;
            vkCmdDispatch(cmd,(p.count+height-1)/height,height,1);
            barrier(compute,VK_ACCESS_SHADER_WRITE_BIT,compute,VK_ACCESS_SHADER_READ_BIT);
        }
        vkCmdBindPipeline(cmd,VK_PIPELINE_BIND_POINT_COMPUTE,composite);
        if(p.patches) vkCmdDispatch(cmd,p.patches,1,1);
        else vkCmdDispatch(cmd,(p.width+Tile-1)/Tile,(p.height+Tile-1)/Tile,1);
        if(direct)
            barrier(compute,VK_ACCESS_SHADER_WRITE_BIT,VK_PIPELINE_STAGE_HOST_BIT,VK_ACCESS_HOST_READ_BIT);
        else
        {
            barrier(compute,VK_ACCESS_SHADER_WRITE_BIT,transfer,VK_ACCESS_TRANSFER_READ_BIT);
            VkBufferCopy download{0,0,pixels};
            vkCmdCopyBuffer(cmd,particleBuffers[Screen].handle,surface.handle,1,&download);
            barrier(transfer,VK_ACCESS_TRANSFER_WRITE_BIT,VK_PIPELINE_STAGE_HOST_BIT,VK_ACCESS_HOST_READ_BIT);
        }
        submit(preserve);
        atlasBytes=size_t(data.persistent)*4;
        return true;
    }
