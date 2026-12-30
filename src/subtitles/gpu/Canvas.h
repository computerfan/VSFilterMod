#pragma once
#include "../ComputeSession.h"
#include "../CanvasProtocol.h"
#include "../../../tools/compute/Vulkan.h"

namespace vsfm {
namespace gpu {

struct Canvas
{
    Compute vk;
    bool direct = false;
    enum { Input, Picture, Tables, Field, Packet, Download };
    static constexpr auto storage = VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_SRC_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT;

    void init(canvas::Header* packet, bool mapped)
    {
        using namespace canvas;
        const size_t words = packet->mostWords * 4ull, picture = packet->mostSquares * 4ull * SquarePixels;
        const size_t bytes = Bytes(packet->mostWords, packet->mostSquares);
        if(Reuse(Effect::Canvas, vk, mapped)) packet->available |= Reused;
        else vk.open("VSFilterMod Canvas", true, (std::max)((std::max)(words, picture), (size_t)MostField * 4), 4, mapped);
        vk.create(Input, 1u << 20, storage, vk.local);
        vk.create(Picture, 1u << 20, storage, vk.local);
        vk.create(Tables, TableBytes, storage, vk.local);
        vk.create(Field, 1u << 20, storage, vk.local);
        direct = mapped && vk.importHost(Packet, packet, (bytes + 4095) & ~(size_t)4095);
        if(!direct)
        {
            vk.create(Packet, bytes, VK_BUFFER_USAGE_TRANSFER_SRC_BIT, vk.host);
            vk.create(Download, picture, VK_BUFFER_USAGE_TRANSFER_DST_BIT, vk.host | VK_MEMORY_PROPERTY_HOST_CACHED_BIT);
        }
        vk.bind(4, sizeof Pass::values);
        for(unsigned i = 0; i < Shaders; ++i) vk.pipeline(i, VSFM_CANVAS + i);
    }

    void send(canvas::Header& p, unsigned to, size_t bytes, size_t at)
    {
        if(!direct) memcpy((char*)vk.buffers[Packet].map + at, (const char*)&p + at, bytes);
        vk.copy(Packet, to, bytes, at);
    }

    void between()
    {
        vk.barrier(VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
                   VK_ACCESS_SHADER_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT);
    }

    bool run(canvas::Header& p)
    {
        using namespace canvas;
        if(!p.passes || !p.squares || p.squares > p.mostSquares || p.squares > MostSquares || !p.words || p.words > p.mostWords ||
           p.field > MostField || p.passesAt > p.words || (uint64_t)p.passes * sizeof(Pass) > (p.words - p.passesAt) * 4ull) return false;
        const size_t picture = p.squares * 4ull * SquarePixels;
        vk.grow(Input, p.words * 4ull, storage);
        vk.grow(Picture, picture, storage);
        vk.grow(Field, p.field * 4ull, storage, 16u << 20);
        vk.begin();
        if(p.tables) send(p, Tables, TableBytes, TablesAt);
        send(p, Input, p.words * 4ull, DataAt);
        send(p, Picture, picture, PictureAt(&p));
        vk.barrier(VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_ACCESS_TRANSFER_WRITE_BIT,
                   VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT);
        const Pass* const list = reinterpret_cast<const Pass*>(DataOf(&p) + p.passesAt);
        for(uint32_t i = 0; i < p.passes; ++i)
        {
            const Pass& q = list[i];
            if(q.shader >= Shaders) return false;
            if(q.wait) between();
            vk.constants(q.values, sizeof q.values);
            vk.dispatch(q.shader, q.x, q.y);
        }
        if(direct) vk.read(Picture, Packet, picture, PictureAt(&p));
        else
        {
            vk.read(Picture, Download, picture);
            memcpy(PictureOf(&p), vk.buffers[Download].map, picture);
        }
        return true;
    }
};

}
}
