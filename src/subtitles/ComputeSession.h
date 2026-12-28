#pragma once
#include <windows.h>
#include <cstdint>

namespace vsfm {
struct Compute;
namespace gpu {

// An explicit per-effect preference overrides the global choice.
inline DWORD Preference(const wchar_t* variable, wchar_t (&s)[16])
{
    DWORD n = GetEnvironmentVariableW(variable,s,_countof(s));
    if(!n) n = GetEnvironmentVariableW(L"VSFILTERMOD_GPU_BACKEND",s,_countof(s));
    if(!n)
    {
        wcscpy_s(s, L"auto");
        return 4;
    }
    return n;
}

inline int64_t Now()
{
    LARGE_INTEGER t;
    QueryPerformanceCounter(&t);
    return t.QuadPart;
}

enum class Effect { Drawings, Noise };
constexpr unsigned Reused = 1u << 17;
bool Reuse(Effect effect, Compute& fresh, bool mapped);

// One host producer and one driver thread. A signal hands off the private
// buffers. The thread never has pointers to the host frame or renderer.
class Session
{
    struct State;
    State* state = nullptr;
    HANDLE thread = nullptr;
protected:
    int64_t launch = 0;
    bool rejected = false;
    void* StartThread(Effect effect, unsigned requested);
    bool Submit();
    DWORD Wait(DWORD milliseconds, int64_t frequency);
    DWORD PollStartup(int64_t frequency) { return Wait(0, frequency); }
    bool Completed() { return Wait(500, 0) == WAIT_OBJECT_0; }
    void Stop(bool recycle);
    Session() = default;
    ~Session() { Stop(true); }
    Session(const Session&) = delete;
    Session& operator=(const Session&) = delete;
};

template<class Packet>
struct Channel : Session
{
    Packet* hdr = nullptr;
    bool Open(Effect effect, unsigned requested)
    {
        hdr = static_cast<Packet*>(StartThread(effect, requested));
        return hdr != nullptr;
    }
    void Close()
    {
        Stop(false);
        hdr = nullptr;
    }
};

}
}
