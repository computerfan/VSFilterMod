// Test double for the optional worker. Build ONLY in a disposable directory.
#include <windows.h>
#include <cwchar>
#include "../src/subtitles/NoiseProtocol.h"

int wmain(int argc, wchar_t** argv)
{
    using namespace vsfm::gpu;
    if(argc != 7) return 1;
    HANDLE ipc[5] = {};
    for(int i=0; i<5; i++) ipc[i] = (HANDLE)wcstoull(argv[i+2], nullptr, 10);
    Header* p = (Header*)MapViewOfFile(ipc[4], FILE_MAP_WRITE, 0, 0, MapBytes);
    if(!p || p->version != Protocol) return 2;
    p->available = p->requested;
    SetEvent(ipc[3]);
    if(WaitForMultipleObjects(3, ipc, FALSE, 10000) != WAIT_OBJECT_0+2) return 3;
    wchar_t m[16] = {};
    GetEnvironmentVariableW(L"VSFM_FAULT", m, 16);
    if(*m == 'e') return 4;
    if(*m == 't') { WaitForSingleObject(ipc[1], 2000); return 0; }
    LARGE_INTEGER at;
    QueryPerformanceCounter(&at);
    p->finished = at.QuadPart;
    p->success = *m != 's';
    p->completed = p->serial + (*m == 'b');
    SetEvent(ipc[3]);
    WaitForSingleObject(ipc[1], 1000);
    return 0;
}
