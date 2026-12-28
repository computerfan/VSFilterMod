// Child process for dense ASS drawing batches. One queue submission per run.
// Sharp stamps go up once per batch. Exposure and compositing share device
// memory and only the final clipped rectangle is copied back to the host.
#define NOMINMAX
#include <windows.h>
#include <cstdio>
#include <cwchar>
#include <cstring>
#include <algorithm>
#include <memory>
#include "Renderer.h"

using namespace vsfm::particles;
namespace {
struct Worker : Renderer
{
    void init(Packet* packet)
    {
        if(!LoadLibraryExW(L"vulkan-1.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32))
            throw std::runtime_error("Vulkan loader");
        constexpr size_t maskBytes = MaskBytes;
        const bool staged = vsfm::Compute::useStaging();
        vk.open("VSFilterMod Particles",true,maskBytes,5,!staged);
        vk.create(Screen,4096,surface,vk.local);
        direct = vk.importHost(Upload,packet,MapBytes);
        if(packet && !direct)
        {
            vk.create(Upload,sizeof(Packet),VK_BUFFER_USAGE_TRANSFER_SRC_BIT,vk.host|VK_MEMORY_PROPERTY_HOST_CACHED_BIT);
            vk.create(Download,sizeof(Packet::pixels),VK_BUFFER_USAGE_TRANSFER_DST_BIT,vk.host|VK_MEMORY_PROPERTY_HOST_CACHED_BIT);
        }
        initKernels();
    }

    bool run(Packet& packet)
    {
        // Never size a transfer from a result or a mutable header.
        const Config p = packet.config;
        if(packet.version != Protocol || !Valid(p)) return false;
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

int wmain(int argc, wchar_t** argv)
{
    SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX | SEM_NOOPENFILEERRORBOX);
    SetDefaultDllDirectories(LOAD_LIBRARY_SEARCH_SYSTEM32);
    // Release imported memory before unmapping the section.
    std::unique_ptr<void,decltype(&UnmapViewOfFile)> mapping(nullptr,&UnmapViewOfFile);
    Worker renderer;
    const bool probe = argc==2 && !wcscmp(argv[1],L"--probe");
    HANDLE handles[5]{};
    Packet* p = nullptr;
    if(!probe)
    {
        if(argc!=7 || wcscmp(argv[1],L"--ipc-v1")) return 2;
        for(int i=0; i<5; ++i)
        {
            wchar_t* end = nullptr;
            const auto n = wcstoull(argv[i+2],&end,10);
            DWORD flags;
            handles[i] = reinterpret_cast<HANDLE>(n);
            if(!n || *end || !GetHandleInformation(handles[i],&flags)) return 3;
            SetHandleInformation(handles[i],HANDLE_FLAG_INHERIT,0);
        }
        mapping.reset(MapViewOfFile(handles[4],FILE_MAP_WRITE,0,0,MapBytes));
        p = static_cast<Packet*>(mapping.get());
        if(!p || p->version != Protocol || p->requested != 1) return 4;
    }
    try
    {
        renderer.init(p);
        if(probe)
        {
            printf("Vulkan ready %s\n",renderer.vk.name.c_str());
            return 0;
        }
        p->available = renderer.direct ? 3 : 1;
        if(!SetEvent(handles[3])) return 5;
        while(WaitForMultipleObjects(3,handles,FALSE,INFINITE)==WAIT_OBJECT_0+2)
        {
            const uint32_t serial = p->serial;
            p->success = renderer.run(*p);
            LARGE_INTEGER t;
            QueryPerformanceCounter(&t);
            p->finished = t.QuadPart;
            p->completed = serial;
            if(!SetEvent(handles[3])) break;
        }
    }
    catch(const std::exception& e)
    {
        if(probe) fprintf(stderr,"Vulkan unavailable: %s\n",e.what());
        return 1;
    }
    return 0;
}
