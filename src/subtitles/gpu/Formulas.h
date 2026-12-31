#pragma once
#include "../ComputeSession.h"
#include "../FormulaProtocol.h"
#include "FormulaCode.h"
#include "../../../tools/compute/Vulkan.h"
#include <algorithm>
#include <memory>

namespace vsfm {
namespace made { extern __declspec(align(32)) int g_perm[512]; }
namespace gpu {

struct Formulas
{
    Compute vk;
    bool direct = false, noise = false; // noise: its table is on the device
    std::unique_ptr<formulas::Template> code;
    enum { Planes, Params, Table, Packet, Download };
    static constexpr auto storage = VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_SRC_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT;
    static_assert(formulas::MostPicture == formulas::PictureWords, "the numbers of a picture");
    static constexpr size_t Quantum = 16u << 20;
    // Operations of all the pixels between two answers of the device. A slow one takes a twentieth of a second for it,
    // so that the desktop, which it draws too, goes on, and Windows does not take it for dead
    static constexpr uint64_t Enough = 400000000;

    void init(formulas::Header* packet, bool mapped)
    {
        const size_t bytes = formulas::Bytes(packet->mostData);
        if(Reuse(Effect::Formulas, vk, mapped)) packet->available |= Reused;
        else vk.open("VSFilterMod Formulas", false, 128u << 20, 3, mapped);
        packet->mostPlanes = (std::min)(formulas::MostPlanes, vk.mostStorage() / 4);
        const Shader shader(VSFM_FORMULA);
        code.reset(new formulas::Template(static_cast<const uint32_t*>(shader.code), shader.bytes / 4));
        Compute::check(code->good, "formula template");
        vk.create(Planes, Quantum, storage, vk.local);
        vk.create(Params, 1u << 20, storage, vk.local);
        vk.create(Table, sizeof made::g_perm, storage, vk.local);
        direct = mapped && vk.importHost(Packet, packet, bytes);
        if(!direct)
        {
            vk.create(Packet, bytes, VK_BUFFER_USAGE_TRANSFER_SRC_BIT, vk.host);
            vk.create(Download, (size_t)packet->mostData * 4, VK_BUFFER_USAGE_TRANSFER_DST_BIT, vk.host | VK_MEMORY_PROPERTY_HOST_CACHED_BIT);
        }
        vk.bind(3, 8);
        const Shader dots(VSFM_DOTS);
        Compute::check(vk.add(static_cast<const uint32_t*>(dots.code), dots.bytes) == formulas::DotsSlot, "dots");
    }

    bool make(formulas::Header& p)
    {
        using namespace formulas;
        if(p.prepare > MostPrograms) return false;
        const ULONGLONG began = GetTickCount64();
        for(uint32_t i = 0; i < p.prepare; ++i)
        {
            Program& q = TablesOf(&p)->programs[i];
            // (long ones take the driver seconds. Then the others are asked for once more, so that no answer takes too long)
            q.slot = i && GetTickCount64() - began > 1500 ? Later : None;
            if(q.slot == Later) continue;
            if(q.at > MostParams || q.length > MostParams - q.at || vk.more.size() >= MostReady) continue;
            const std::vector<uint32_t> words = code->Make((const int*)ParamsOf(&p) + q.at, q.length, q.mask, ConstantsAt, PicturesAt, 0);
            if(!words.empty()) q.slot = vk.add(words.data(), words.size() * 4);
        }
        return true;
    }

    void between()
    {
        vk.barrier(VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
                   VK_ACCESS_SHADER_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT);
    }

    bool run(formulas::Header& p)
    {
        using namespace formulas;
        if(p.prepare) return make(p);
        const Tables& t = *TablesOf(&p);
        if(!p.calls || p.calls > MostCalls || p.ups > MostMoves || p.downs > MostMoves || !p.params || p.params > MostParams ||
           !p.planes || p.planes > p.mostPlanes || p.data > p.mostData) return false;
        for(uint32_t i = 0; i < p.ups + p.downs; ++i)
        {
            const Move& m = i < p.ups ? t.ups[i] : t.downs[i - p.ups];
            const bool fills = i < p.ups && m.data == None;
            if(!m.words || m.words > p.planes || m.plane > p.planes - m.words || (!fills && (m.words > p.data || m.data > p.data - m.words))) return false;
        }
        for(uint32_t i = 0; i < p.calls; ++i)
            if(t.calls[i].slot >= vk.more.size() || t.calls[i].at >= p.params || !t.calls[i].width || !t.calls[i].height) return false;
        vk.grow(Planes, p.planes * (size_t)4, storage, Quantum);
        vk.grow(Params, p.params * (size_t)4, storage);
        vk.begin();
        if(!noise) vk.update(Table, made::g_perm, sizeof made::g_perm);
        auto send = [&](unsigned to, size_t from, size_t at, size_t bytes)
        {
            if(!direct) memcpy((char*)vk.buffers[Packet].map + from, (const char*)&p + from, bytes);
            vk.copy(Packet, to, bytes, from, at);
        };
        send(Params, ParamsAt, 0, p.params * (size_t)4);
        for(uint32_t i = 0; i < p.ups; ++i)
        {
            const Move& m = t.ups[i];
            if(m.data == None) vk.fill(Planes, m.plane * (size_t)4, m.words * (size_t)4);
            else send(Planes, DataAt + m.data * (size_t)4, m.plane * (size_t)4, m.words * (size_t)4);
        }
        vk.barrier(VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_ACCESS_TRANSFER_WRITE_BIT,
                   VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT);
        uint64_t work = 0;
        for(uint32_t i = 0; i < p.calls; ++i)
        {
            const Call& c = t.calls[i];
            const uint64_t row = (uint64_t)c.width * (std::max)(c.cost, 1u);
            for(uint32_t y = 0; y < c.height; )
            {
                // whole groups of eight rows, as many as there is still time for
                const uint64_t room = work < Enough ? (Enough - work) / row : 0;
                const uint32_t rows = (uint32_t)(std::min)((uint64_t)(c.height - y), (std::max)(room / 8 * 8, (uint64_t)8));
                const uint32_t values[] = {c.at, y};
                vk.constants(values, sizeof values);
                vk.dispatch((unsigned)(17 + c.slot), (c.width + 15) / 16, (rows + 7) / 8);
                y += rows;
                work += row * rows;
                if(work >= Enough && (y < c.height || i + 1 < p.calls))
                {
                    between();
                    vk.submit();
                    vk.begin();
                    work = 0;
                }
            }
            between();
        }
        vk.barrier(VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_SHADER_WRITE_BIT, VK_ACCESS_TRANSFER_READ_BIT);
        for(uint32_t i = 0; i < p.downs; ++i)
        {
            const Move& m = t.downs[i];
            vk.copy(Planes, direct ? Packet : Download, m.words * (size_t)4, m.plane * (size_t)4, (direct ? DataAt : 0) + m.data * (size_t)4);
        }
        vk.barrier(VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_HOST_BIT, VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_HOST_READ_BIT);
        vk.submit();
        noise = true;
        for(uint32_t i = 0; i < p.downs && !direct; ++i)
            memcpy(DataOf(&p) + t.downs[i].data, (const uint32_t*)vk.buffers[Download].map + t.downs[i].data, t.downs[i].words * (size_t)4);
        return true;
    }
};

}
}
