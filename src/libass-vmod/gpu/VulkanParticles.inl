// Part of Vulkan. Record the entire sorted run on the same queue and
// command buffer as blur and noise. No device allocations on CPU-only tracks.
    bool supportsParticles() const override { return particleSet!=VK_NULL_HANDLE; }

private:
    // The transfer source is host-coherent and preferably host-cached.
    // Write the sorted jobs, tile indices and clipped frame directly into
    // it. The device copies the completed frame back to that same slice.
    struct Upload
    {
        vsfm::particles::Job jobs[vsfm::particles::MaxJobs];
        uint32_t atlas[vsfm::particles::MaxAtlas];
        uint32_t bins[vsfm::particles::MaxBins];
    };
    static constexpr size_t screenOffset=(sizeof(Upload)+4095)&~size_t(4095);

    void particleBuffer(unsigned slot, size_t bytes)
    {
        auto& b=particleBuffers[slot];
        const size_t size=(std::max<size_t>(1,bytes)+65535)&~size_t(65535);
        if(size<=sizes[slot]) return;
        if(slot==Atlas) atlasBytes=0;
        release(b);
        sizes[slot]=0;
        if(slot!=Staging) check(size<=properties.limits.maxStorageBufferRange);
        createBuffer(b,size,slot==Staging);
        if(slot!=Staging)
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
        sizes[slot]=size;
    }

    VkPipeline particleKernel(unsigned key)
    {
        if(!kernels[key])
        {
            static const struct { const uint32_t* code; size_t bytes; } shaders[] = {
                {vmodParticle0,sizeof(vmodParticle0)}, {vmodParticle1,sizeof(vmodParticle1)},
                {vmodParticle2,sizeof(vmodParticle2)}, {vmodParticle3,sizeof(vmodParticle3)},
                {vmodParticle4,sizeof(vmodParticle4)}, {vmodParticle5,sizeof(vmodParticle5)}
            };
            kernels[key]=makePipeline(shaders[key].code,shaders[key].bytes);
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
        check(bytes<=size_t(MaxPixels)*4);
        particleBuffer(Staging,screenOffset+bytes);
        auto* base=static_cast<char*>(particleBuffers[Staging].map);
        auto* upload=new (base) Upload;
        data.jobs=upload->jobs;
        data.bins=upload->bins;
        data.pixels=reinterpret_cast<uint32_t*>(base+screenOffset);
        data.screenBytes=bytes;
        return true;
    }

    bool particles(const vsfm::particles::Config& p, vsfm::particles::Packet& data, bool background,
                   const std::function<void()>& preserve) override
    {
        using namespace vsfm::particles;
        check(Valid(p) && supportsParticles() && data.owner && owner.lock()==data.owner &&
              data.atlas && data.persistent<=p.atlas && data.screenBytes>=size_t(p.width)*p.height*4);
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
        const size_t atlas=p.atlas*4, bins=p.bins*4, pixels=size_t(p.width)*p.height*4;
        particleBuffer(Jobs,jobs);
        particleBuffer(Atlas,atlas);
        particleBuffer(Bins,bins);
        particleBuffer(Masks,size_t(p.maskRows)*p.side*2);
        particleBuffer(Screen,pixels);
        auto& staging=particleBuffers[Staging];
        auto* input=static_cast<Upload*>(staging.map);
        // Sharp masks are immutable until the track clears its stamp
        // cache. Temporary CPU exceptions are replaced on every frame.
        const size_t cached=std::min(atlasBytes,size_t(data.persistent)*4);
        if(cached<atlas) memcpy(input->atlas+cached/4,data.atlas.get()+cached/4,atlas-cached);

        beginCommands();
        const auto upload=[&](unsigned slot, size_t offset, size_t n) {
            VkBufferCopy copy{offset,0,n};
            vkCmdCopyBuffer(cmd,staging.handle,particleBuffers[slot].handle,1,&copy);
        };
        upload(Jobs,offsetof(Upload,jobs),jobs);
        if(cached<atlas)
        {
            VkBufferCopy copy{offsetof(Upload,atlas)+cached,cached,atlas-cached};
            vkCmdCopyBuffer(cmd,staging.handle,particleBuffers[Atlas].handle,1,&copy);
        }
        upload(Bins,offsetof(Upload,bins),bins);
        if(!p.uniform) upload(Screen,screenOffset,pixels);
        constexpr auto compute=VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT;
        constexpr auto transfer=VK_PIPELINE_STAGE_TRANSFER_BIT;
        barrier(transfer,VK_ACCESS_TRANSFER_WRITE_BIT,compute,VK_ACCESS_SHADER_READ_BIT|VK_ACCESS_SHADER_WRITE_BIT);
        vkCmdBindDescriptorSets(cmd,VK_PIPELINE_BIND_POINT_COMPUTE,pipelineLayout,0,1,&particleSet,0,nullptr);
        vkCmdPushConstants(cmd,pipelineLayout,VK_SHADER_STAGE_COMPUTE_BIT,0,sizeof(p),&p);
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
        vkCmdDispatch(cmd,(p.width+Tile-1)/Tile,(p.height+Tile-1)/Tile,1);
        barrier(compute,VK_ACCESS_SHADER_WRITE_BIT,transfer,VK_ACCESS_TRANSFER_READ_BIT);
        VkBufferCopy download{0,screenOffset,pixels};
        vkCmdCopyBuffer(cmd,particleBuffers[Screen].handle,staging.handle,1,&download);
        barrier(transfer,VK_ACCESS_TRANSFER_WRITE_BIT,VK_PIPELINE_STAGE_HOST_BIT,VK_ACCESS_HOST_READ_BIT);
        submit(preserve);
        atlasBytes=size_t(data.persistent)*4;
        return true;
    }
