#pragma once
#include <windows.h>
#include <cstdint>
#include <string>
#include <vector>

namespace vsfm {
struct Compute;
namespace gpu {

// What the script's host has set (CRenderedTextSubtitle::UseGpu) holds unless a variable names a backend: the one of
// the effect, or else the one for all effects.
inline DWORD Preference(const wchar_t* variable, bool allowed, wchar_t (&s)[16])
{
    DWORD n = GetEnvironmentVariableW(variable,s,_countof(s));
    if(!n) n = GetEnvironmentVariableW(L"VSFILTERMOD_GPU_BACKEND",s,_countof(s));
    if(!n)
    {
        wcscpy_s(s, allowed ? L"auto" : L"cpu");
        n = (DWORD)wcslen(s);
    }
    return n;
}

// The setting for which GPU to use, by its name in the list below: the plugin says where it is kept. Asked at every
// start of a session, so a choice made in another program counts here too.
extern std::wstring (*ChosenDevice)();

// The names of the GPUs that can do this work, the best one first. Asks the driver, on a thread of its own: one that
// does not answer costs 3 seconds, and the list is empty then.
std::vector<std::wstring> DeviceNames();

inline int64_t Now()
{
    LARGE_INTEGER t;
    QueryPerformanceCounter(&t);
    return t.QuadPart;
}
inline int64_t PerSecond()
{
    LARGE_INTEGER f;
    QueryPerformanceFrequency(&f);
    return f.QuadPart;
}

enum class Effect { Drawings, Noise, Glass, Canvas, Formulas };
constexpr unsigned Effects = 5;
constexpr unsigned Reused = 1u << 17;
bool Reuse(Effect effect, Compute& fresh, bool mapped);

// One host producer and one driver thread. A signal hands off the private
// buffers. The thread never has pointers to the host frame or renderer.
//
// There is one session for each effect in the whole plugin, however many scripts, or copies of one, draw at once: a
// player has several threads that draw frames ahead, and a device takes 100 to 200 MB. Whoever comes first has it, and
// the others draw on the processor meanwhile. A session that gets no work for IdleTime, or for WaitedTime while another
// script would like to have it, ends by itself, on its own thread, and the next one that has work may begin.
class Session
{
    struct State;
    State* state = nullptr;
    HANDLE thread = nullptr;
protected:
    static constexpr DWORD IdleTime = 20000, WaitedTime = 3000; // ms
    int64_t launch = 0;
    bool rejected = false;
    bool busy = false; // the last start was refused for now: another script has the session, two are still closing, or memory is short
    // words, squares: the room that a canvas has (CanvasProtocol.h); of formulas the words that go there and back
    void* StartThread(Effect effect, unsigned requested, uint32_t words = 0, uint32_t squares = 0);
    bool Submit();
    void Touch();         // work is being prepared: the time without work counts from here
    bool Expired() const; // it ended for want of work; what was in the buffers of the device is gone
    DWORD Wait(DWORD milliseconds, int64_t frequency, int seconds = 10);
    DWORD PollStartup(int64_t frequency, int seconds = 10) { return Wait(0, frequency, seconds); }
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
    bool Open(Effect effect, unsigned requested, uint32_t words = 0, uint32_t squares = 0)
    {
        hdr = static_cast<Packet*>(StartThread(effect, requested, words, squares));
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
