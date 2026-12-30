#pragma once
#include "../ComputeSession.h"
#include "../GlassProtocol.h"
#include "../../../tools/compute/Vulkan.h"
#include <cstddef>

namespace vsfm {
namespace gpu {

struct Glass
{
    Compute vk;
    bool direct = false;
    enum { Pieces, Input, Picture, Planes, Drawn, Packet, Download };
    static constexpr auto storage = VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_SRC_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT;

    void init(glass::Header* packet, bool mapped)
    {
        if(Reuse(Effect::Glass, vk, mapped)) packet->available |= Reused;
        else vk.open("VSFilterMod Glass", true, glass::MostPicture * 4, 5, mapped);
        vk.create(Pieces, sizeof(glass::Tables), storage, vk.local);
        for(unsigned i = Input; i <= Drawn; ++i) vk.create(i, 1u << 20, storage, vk.local);
        direct = mapped && vk.importHost(Packet, packet, glass::MapBytes);
        if(!direct)
        {
            vk.create(Packet, glass::MapBytes, VK_BUFFER_USAGE_TRANSFER_SRC_BIT, vk.host);
            vk.create(Download, glass::MostPicture * 4, VK_BUFFER_USAGE_TRANSFER_DST_BIT, vk.host | VK_MEMORY_PROPERTY_HOST_CACHED_BIT);
        }
        vk.bind(5, 16);
        for(unsigned i = 0; i < 4; ++i) vk.pipeline(i, VSFM_GLASS_BLUR + i);
    }

    void between()
    {
        vk.barrier(VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
                   VK_ACCESS_SHADER_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT);
    }

    void step(unsigned pass, uint32_t at, uint32_t tiles, uint32_t across = 0, uint32_t from = 0, uint32_t to = 0)
    {
        const uint32_t values[] = {at, across, from, to};
        vk.constants(values, sizeof values);
        vk.dispatch(pass, tiles, 1);
        between();
    }

    void send(glass::Header& p, unsigned to, size_t bytes, size_t at)
    {
        if(!bytes) return;
        if(!direct) memcpy((char*)vk.buffers[Packet].map + at, (const char*)&p + at, bytes);
        vk.copy(Packet, to, bytes, at);
    }

    bool run(glass::Header& p)
    {
        using namespace glass;
        if(!p.tiles || p.bevelled > p.tiles || p.tiles > MostTiles || p.waves > MostPieces || p.lamps > LampDoubles || p.data > DataBytes / 4 ||
           !p.picture || p.picture > MostPicture || !p.pixels || p.pixels > MostPixels) return false;
        vk.grow(Input, p.data * 4u, storage);
        vk.grow(Picture, p.picture * 4u, storage);
        vk.grow(Planes, p.pixels * 12u, storage);
        vk.grow(Drawn, p.pixels * 4u, storage);
        vk.begin();
        send(p, Pieces, offsetof(Tables, lamps) + p.lamps * sizeof(double), TablesAt);
        send(p, Input, p.data * 4u, DataAt);
        send(p, Picture, p.picture * 4u, PictureAt);
        vk.barrier(VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_ACCESS_TRANSFER_WRITE_BIT,
                   VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT);
        if(p.bevelled)
        {
            // three times along the rows, from the coverage (3) on, then three times down the columns
            static const uint32_t passes[6][3] = {{1,3,0}, {1,0,1}, {1,1,2}, {0,2,0}, {0,0,1}, {0,1,0}};
            for(const auto& q : passes) step(0, p.tilesAt, p.bevelled, q[0], q[1], q[2]);
        }
        step(1, p.tilesAt, p.tiles);
        for(unsigned i = 0; i < p.waves; ++i)
        {
            if(!p.wave[i].tiles) continue;
            step(2, p.wave[i].at, p.wave[i].tiles);
            step(3, p.wave[i].at, p.wave[i].tiles);
        }
        if(direct) vk.read(Picture, Packet, p.picture * 4u, PictureAt);
        else
        {
            vk.read(Picture, Download, p.picture * 4u);
            memcpy(PictureOf(&p), vk.buffers[Download].map, p.picture * 4u);
        }
        return true;
    }
};

}
}
