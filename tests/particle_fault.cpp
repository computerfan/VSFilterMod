// Disposable test worker. Never distribute this executable with a filter.
// A pre-rendered CPU rectangle can prime the host's three probes, testing
// failures during actual GPU use as well as during commissioning.
#define NOMINMAX
#include <windows.h>
#include <cstdio>
#include <cwchar>
#include <vector>
#include "../src/subtitles/ParticleProtocol.h"

int wmain(int argc, wchar_t** argv)
{
    using namespace vsfm::particles;
    if(argc!=7) return 1;
    HANDLE ipc[5] = {};
    for(int i=0; i<5; ++i) ipc[i] = (HANDLE)wcstoull(argv[i+2],nullptr,10);
    Packet* p = (Packet*)MapViewOfFile(ipc[4],FILE_MAP_WRITE,0,0,MapBytes);
    if(!p || p->version!=Protocol) return 2;
    wchar_t kind[32] = {};
    GetEnvironmentVariableW(L"VSFM_FAULT",kind,32);
    const bool late = !wcsncmp(kind,L"late-",5);
    const wchar_t* what = late ? kind+5 : kind;
    if(!wcscmp(kind,L"startup")) return 3;
    p->available = 1;
    if(!wcscmp(kind,L"version")) ++p->version;
    SetEvent(ipc[3]);
    std::vector<uint32_t> reference(1920*1080);
    FILE* f = nullptr;
    if(fopen_s(&f,"reference.bgra","rb")) return 4;
    const auto count = fread(reference.data(),4,reference.size(),f);
    fclose(f);
    if(count != reference.size()) return 5;
    for(int i=0; WaitForMultipleObjects(3,ipc,FALSE,10000)==WAIT_OBJECT_0+2; ++i)
    {
        const Config c = p->config;
        if(!Valid(c) || c.left+c.width>1920 || c.top+c.height>1080) return 6;
        const bool bad = !late || i>=4;
        if(bad && !wcscmp(what,L"exit")) return 7;
        if(bad && !wcscmp(what,L"timeout")) { WaitForSingleObject(ipc[1],3000); return 0; }
        for(unsigned y=0; y<c.height; ++y)
            memcpy(p->pixels+y*c.width,reference.data()+(c.top+y)*1920+c.left,4*c.width);
        if(bad) p->pixels[0] ^= 255;
        LARGE_INTEGER now;
        QueryPerformanceCounter(&now);
        p->finished = now.QuadPart;
        p->success = !(bad && !wcscmp(what,L"status"));
        p->completed = p->serial + (bad && !wcscmp(what,L"bad-id"));
        SetEvent(ipc[3]);
    }
    return 0;
}
