#include "NativeBackend.h"
#if VSFM_NATIVE_GPU
#define NOMINMAX
#define VSFM_EMBEDDED_COMPUTE
#include "ComputeSession.h"
#include "gpu/Drawings.h"
#include "gpu/Noise.h"
#include "gpu/Glass.h"
#include "gpu/Canvas.h"
#include "gpu/Formulas.h"
#include <new>
#ifdef VSFM_GPU_FAULT_TEST
#include "../../tests/ComputeFaults.h"
#endif

namespace vsfm {
namespace gpu {

std::wstring (*ChosenDevice)() = nullptr;

// Windows holds its loader lock while a thread ends, and the driver cleans up after the thread then, for which it takes
// locks of its own. Making a device it holds these, and may load a library, which takes the loader lock. If two threads
// do both at once, neither goes on, and soon the whole program stands still. So one thread at a time is let in here: to
// make a device, and from before it gives one up until it is gone. Then it does not leave: Windows frees the mutex when
// the thread is no more, which is after the driver's part.
struct Gate
{
    HANDLE mutex = CreateMutexW(nullptr, FALSE, nullptr);
    ~Gate() { if(mutex) CloseHandle(mutex); }

    static HANDLE Mutex()
    {
        static Gate gate;
        return gate.mutex;
    }

    // false: stop came first
    static bool Enter(HANDLE stop = nullptr)
    {
        const HANDLE waits[] = {Mutex(), stop};
        return WaitForMultipleObjects(stop ? 2 : 1, waits, FALSE, INFINITE) != WAIT_OBJECT_0+1;
    }
    static void Leave() { ReleaseMutex(Mutex()); }

    // Beside a renderer, declared after it: the last to come in before the renderer goes, and the thread with it
    struct Last
    {
        ~Last() { Enter(); }
    };
};

static std::string Wanted()
{
    wchar_t s[256];
    const DWORD n = GetEnvironmentVariableW(L"VSFILTERMOD_GPU_DEVICE", s, _countof(s));
    const std::wstring name = n && n < _countof(s) ? std::wstring(s) : ChosenDevice ? ChosenDevice() : std::wstring();
    std::string text(name.size()*3, 0); // UTF-8, as the driver writes it
    text.resize(name.empty() ? 0 : WideCharToMultiByte(CP_UTF8, 0, name.data(), (int)name.size(), &text[0], (int)text.size(), nullptr, nullptr));
    return text;
}

struct Question
{
    volatile LONG refs = 1;
    HANDLE done = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    HMODULE dll = nullptr;
    std::vector<std::string> names;

    static volatile LONG& Asking()
    {
        static volatile LONG asking = 0;
        return asking;
    }

    ~Question()
    {
        if(done) CloseHandle(done);
    }

    void Release()
    {
        if(!InterlockedDecrement(&refs)) delete this;
    }

    static DWORD WINAPI Entry(void* arg)
    {
        Question* q = static_cast<Question*>(arg);
        HMODULE dll = q->dll;
        Gate::Enter();
        try
        {
            Compute c;
            c.start("VSFilterMod");
            const size_t bytes = (std::max)((size_t)particles::MaskBytes, (size_t)MaxPixels*4);
            for(auto& gpu : c.suitable(true, bytes, 5)) q->names.push_back(gpu.label);
        }
        catch(...) {}
        InterlockedExchange(&Asking(), 0); // (first: whoever waits may ask again at once)
        SetEvent(q->done);
        q->Release();
        FreeLibraryAndExitThread(dll, 0);
    }
};

std::vector<std::wstring> DeviceNames()
{
    std::vector<std::wstring> names;
    if(InterlockedCompareExchange(&Question::Asking(), 1, 0)) return names; // it still waits for the driver
    Question* q = new(std::nothrow) Question;
    HANDLE thread = nullptr;
    if(q && q->done && GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS, reinterpret_cast<LPCWSTR>(&Question::Entry), &q->dll))
    {
        InterlockedIncrement(&q->refs);
        thread = CreateThread(nullptr, 0, &Question::Entry, q, 0, nullptr);
        if(!thread)
        {
            InterlockedDecrement(&q->refs);
            FreeLibrary(q->dll);
        }
    }
    if(!thread) InterlockedExchange(&Question::Asking(), 0);
    else
    {
        CloseHandle(thread);
        if(WaitForSingleObject(q->done, 3000) == WAIT_OBJECT_0)
            for(const std::string& name : q->names)
            {
                std::wstring wide(name.size(), 0);
                wide.resize(MultiByteToWideChar(CP_UTF8, 0, name.data(), (int)name.size(), &wide[0], (int)wide.size()));
                if(!wide.empty()) names.push_back(wide);
            }
    }
    if(q) q->Release();
    return names;
}

// Reopening a script must not keep spawning threads into an unresponsive
// driver. Once the late call and its teardown return, new scenes may retry.
struct Pending
{
    volatile LONG stalled = 0;
    volatile LONG closing = 0;
    volatile LONG open = 0; // 1: some script has the session of this effect
    volatile LONG wanted = 0; // 1: another one would have liked it since it was opened
};

static Pending& Counts(Effect kind)
{
    static Pending pending[Effects];
    return pending[(int)kind];
}

// Editors can close and reopen the same script for every change. Reuse
// only an idle logical device, never a queue in use or a scene's resources.
// A slot borrows the waiting worker's stack under its lock. No global
// destructor, timer callback, new thread or Vulkan call under that lock.
struct IdleDevice
{
    SRWLOCK lock = SRWLOCK_INIT;
    CONDITION_VARIABLE changed = CONDITION_VARIABLE_INIT;
    Compute* device = nullptr;
    bool mapped = false;

    void Offer(Compute& old, bool direct)
    {
        AcquireSRWLockExclusive(&lock);
        if(!device)
        {
            mapped = direct;
            device = &old;
            // An early or spurious wake just expires the offer. A new
            // offer can replace this one before the old thread resumes.
            SleepConditionVariableSRW(&changed, &lock, 800, 0);
            if(device == &old) device = nullptr;
        }
        ReleaseSRWLockExclusive(&lock);
    }

    bool Take(Compute& fresh, bool direct)
    {
        AcquireSRWLockExclusive(&lock);
        const bool taken = device && direct == mapped && fresh.takeDevice(*device);
        if(taken)
        {
            device = nullptr;
            WakeAllConditionVariable(&changed);
        }
        ReleaseSRWLockExclusive(&lock);
        return taken;
    }
};

static IdleDevice& Slot(Effect effect)
{
    // Separate device requirements, one idle slot per effect per plugin.
    static IdleDevice slots[Effects];
    return slots[(int)effect];
}

bool Reuse(Effect effect, Compute& fresh, bool mapped)
{
    return Slot(effect).Take(fresh, mapped);
}

// The scene and the driver thread each own a reference. A timeout or a
// closing host releases the scene immediately. Even a delayed driver can
// only touch this allocation, which also outlives any Vulkan host import.
struct Session::State
{
    volatile LONG refs = 1;
    HANDLE stop = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    HANDLE work = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    HANDLE done = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    HMODULE dll = nullptr;
    Effect effect;
    volatile LONG open = 1; // this one is the session that Pending::open tells of
    enum { Idle, Given, Over };
    volatile LONG phase = Idle; // the host gives work, or the thread ends for want of it, never both
    volatile LONG64 touched = Now();
    int64_t second;
    bool timedOut = false, closing = false, recycle = false;
    unsigned requested;
    void* memory;
#ifdef VSFM_GPU_FAULT_TEST
    std::unique_ptr<ComputeFaults> faults;
#endif

    State(Effect kind, unsigned mode, size_t bytes)
        : effect(kind), requested(mode),
          memory(VirtualAlloc(nullptr, bytes, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE))
    {
        LARGE_INTEGER f;
        QueryPerformanceFrequency(&f);
        second = f.QuadPart;
    }

    ~State()
    {
        GiveBack();
        if(memory) VirtualFree(memory, 0, MEM_RELEASE);
        if(stop) CloseHandle(stop);
        if(work) CloseHandle(work);
        if(done) CloseHandle(done);
        if(timedOut) InterlockedDecrement(&Counts(effect).stalled);
        if(closing) InterlockedDecrement(&Counts(effect).closing);
    }

    void Release()
    {
        if(!InterlockedDecrement(&refs)) delete this;
    }

    // Another script may have the session from here on
    void GiveBack()
    {
        if(InterlockedExchange(&open, 0)) InterlockedExchange(&Counts(effect).open, 0);
    }

    // How long the thread still waits for work, in milliseconds
    DWORD Rest() const
    {
        const int64_t patience = InterlockedCompareExchange(&Counts(effect).wanted, 0, 0) ? WaitedTime : IdleTime;
        const int64_t left = patience-(Now()-touched)*1000/second;
        return left <= 0 ? 0 : (DWORD)left;
    }

    bool Next(bool window)
    {
        const HANDLE waits[] = {stop, work};
        // The private WGL window belongs to this thread. Keep it responsive
        // to broadcasts without ever pumping the editor's own message queue.
        for(;;)
        {
            const DWORD rest = (std::min)(Rest(), 500ul); // (another script may come to want it meanwhile)
            const DWORD w = !window ? WaitForMultipleObjects(2, waits, FALSE, rest)
                : MsgWaitForMultipleObjectsEx(2, waits, rest, QS_ALLINPUT, MWMO_INPUTAVAILABLE);
            if(w == WAIT_TIMEOUT)
            {
                if(Rest()) continue;
                // Nothing to draw for so long. If work comes at this very moment, it is done.
                if(InterlockedCompareExchange(&phase, Over, Idle) == Idle) return false;
                InterlockedExchange64(&touched, Now());
                continue;
            }
            if(w != WAIT_OBJECT_0+2) return w == WAIT_OBJECT_0+1;
            MSG m;
            if(PeekMessageW(&m, nullptr, 0, 0, PM_REMOVE))
            {
                if(m.message == WM_QUIT) return false;
                DispatchMessageW(&m);
            }
        }
    }

    // Which GPU it is, for the trace
    void Tell(const char* name) const
    {
        static const struct { const wchar_t* variable; const char* title; } names[] = {
            {L"VSFILTERMOD_PARTICLE_TRACE", "particles"}, {L"VSFILTERMOD_NOISE_TRACE", "noise"}, {L"VSFILTERMOD_GLASS_TRACE", "glass"},
            {L"VSFILTERMOD_CANVAS_TRACE", "canvas"}, {L"VSFILTERMOD_FORMULA_TRACE", "formula"}};
        const auto& mine = names[(int)effect];
        wchar_t flag[4];
        const DWORD n = GetEnvironmentVariableW(mine.variable, flag, _countof(flag));
        if(!n || (n == 1 && flag[0] != L'1')) return;
        const std::string msg = std::string("VSFM ")+mine.title+" device "+name+"\n";
        OutputDebugStringA(msg.c_str());
        const HANDLE err = GetStdHandle(STD_ERROR_HANDLE);
        DWORD written;
        if(err && err != INVALID_HANDLE_VALUE) WriteFile(err, msg.data(), (DWORD)msg.size(), &written, nullptr);
    }

    static bool NeedsWindow(const particles::Packet&) { return false; }
    static bool NeedsWindow(const glass::Header&) { return false; }
    static bool NeedsWindow(const canvas::Header&) { return false; }
    static bool NeedsWindow(const formulas::Header&) { return false; }
    static bool NeedsWindow(const Header& packet) { return (packet.available & OpenGL) != 0; }

    template<class Packet, class Draw>
    void Serve(Packet& packet, Draw draw)
    {
        if(!SetEvent(done)) return;
        while(Next(NeedsWindow(packet)))
        {
#ifdef VSFM_GPU_FAULT_TEST
            packet.success = faults->run(packet, draw);
#else
            packet.success = draw();
#endif
            packet.finished = Now();
            InterlockedExchange64(&touched, packet.finished);
            InterlockedExchange(&phase, Idle);
            if(!SetEvent(done)) return;
        }
    }

    void Retire(Compute& device, bool mapped)
    {
        // A failed channel closes without offering its device. Wait for
        // the host's stop before reading the final disposition. Drop the
        // entire packet before the bounded wait on this worker thread.
        if(WaitForSingleObject(stop, 0) != WAIT_OBJECT_0 || !recycle) return;
        Gate::Enter();
        const bool idle = device.releaseWork();
        Gate::Leave();
        if(!idle) return;
        if(!VirtualFree(memory, 0, MEM_RELEASE)) return;
        memory = nullptr;
        // No unbounded driver call is pending while the slot is idle.
        InterlockedDecrement(&Counts(effect).closing);
        Slot(effect).Offer(device, mapped);
        InterlockedIncrement(&Counts(effect).closing);
    }

    void Run()
    {
        if(WaitForSingleObject(stop, 0) != WAIT_TIMEOUT) return;
#ifdef VSFM_GPU_FAULT_TEST
        faults.reset(new ComputeFaults);
#endif
        const bool mapped = !Compute::useStaging();
        if(!Gate::Enter(stop)) return;
        if(effect == Effect::Drawings)
        {
            auto& packet = *static_cast<particles::Packet*>(memory);
            particles::Drawings renderer;
            const Gate::Last last;
            packet.available = 0;
            renderer.vk.wanted = Wanted();
            renderer.init(&packet, mapped);
            Gate::Leave();
            packet.available |= renderer.direct ? 3 : 1;
            Tell(renderer.vk.name.c_str());
            Serve(packet, [&] {
                if(!packet.prepare) return renderer.run(packet);
                if(!Gate::Enter(stop)) return false;
                const bool made = renderer.run(packet);
                Gate::Leave();
                return made;
            });
            Retire(renderer.vk, mapped);
        }
        else if(effect == Effect::Glass)
        {
            auto& packet = *static_cast<glass::Header*>(memory);
            Glass renderer;
            const Gate::Last last;
            renderer.vk.wanted = Wanted();
            renderer.init(&packet, mapped);
            Gate::Leave();
            packet.available |= renderer.direct ? 3 : 1;
            Tell(renderer.vk.name.c_str());
            Serve(packet, [&] { return renderer.run(packet); });
            Retire(renderer.vk, mapped);
        }
        else if(effect == Effect::Canvas)
        {
            auto& packet = *static_cast<canvas::Header*>(memory);
            Canvas renderer;
            const Gate::Last last;
            renderer.vk.wanted = Wanted();
            renderer.init(&packet, mapped);
            Gate::Leave();
            packet.available |= renderer.direct ? 3 : 1;
            Tell(renderer.vk.name.c_str());
            Serve(packet, [&] { return renderer.run(packet); });
            Retire(renderer.vk, mapped);
        }
        else if(effect == Effect::Formulas)
        {
            auto& packet = *static_cast<formulas::Header*>(memory);
            Formulas renderer;
            const Gate::Last last;
            renderer.vk.wanted = Wanted();
            renderer.init(&packet, mapped);
            Gate::Leave();
            packet.available |= renderer.direct ? 3 : 1;
            Tell(renderer.vk.name.c_str());
            Serve(packet, [&] {
                if(!packet.prepare) return renderer.run(packet);
                if(!Gate::Enter(stop)) return false;
                const bool made = renderer.run(packet);
                Gate::Leave();
                return made;
            });
            Retire(renderer.vk, mapped);
        }
        else
        {
            auto& packet = *static_cast<Header*>(memory);
            Noise noise(mapped, Wanted());
            const Gate::Last last;
            for(unsigned k=0; k<2; k++)
            {
                if(WaitForSingleObject(stop, 0) != WAIT_TIMEOUT) return;
                if((requested & (1u<<k)) && noise.prepare(k, &packet))
                {
                    packet.available |= 1u<<k;
                    Tell(noise.gpu[k]->name());
                    break;
                }
            }
            Gate::Leave();
            if(packet.available & Both)
                Serve(packet, [&] {
                    if(!packet.prepare) return noise.draw(packet);
                    // Only initialize WGL on this thread. The renderer keeps
                    // using CPU colours until the second candidate is ready.
                    if(packet.prepare != OpenGL || requested != Both || (packet.available & OpenGL) || !Gate::Enter(stop)) return false;
                    const bool made = noise.prepare(1, &packet);
                    Gate::Leave();
                    if(!made) return false;
                    packet.available |= OpenGL;
                    Tell(noise.gpu[1]->name());
                    return true;
                });
            if(Compute* idle = noise.idleDevice()) Retire(*idle, mapped);
        }
    }

    static DWORD WINAPI Entry(void* arg)
    {
        State* s = static_cast<State*>(arg);
        HMODULE dll = s->dll;
        // A failed initialization/dispatch signals thread exit. No renderer
        // callback, forced thread termination or host-wide error handler.
        try { s->Run(); }
        catch(...) {}
        s->GiveBack(); // its device is gone by now
        s->Release();
        FreeLibraryAndExitThread(dll, 0);
    }
};

// A driver takes 100 to 200 MB while it starts, and may end the whole program where it does not get them. In pieces, as it
// need not be there in one
static bool RoomForDriver()
{
    void* got[8];
    unsigned n = 0;
    while(n < _countof(got) && (got[n] = VirtualAlloc(nullptr, 32u << 20, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE)) != nullptr) ++n;
    const bool all = n == _countof(got);
    while(n) VirtualFree(got[--n], 0, MEM_RELEASE);
    return all;
}

void* Session::StartThread(Effect effect, unsigned requested, uint32_t words, uint32_t squares)
{
    // A one-frame edit can close before startup is polled even once.
    // Allow overlapping cleanup, but bound repeated abandoned starts.
    Pending& pending = Counts(effect);
    busy = false;
    if(state || InterlockedCompareExchange(&pending.stalled, 0, 0)) return nullptr;
    // The setting changed back and forth, or a script opened again and again: the next frames ask once more.
    busy = InterlockedCompareExchange(&pending.closing, 0, 0) >= 2;
    if(busy) return nullptr;
    busy = InterlockedCompareExchange(&pending.open, 1, 0) != 0;
    InterlockedExchange(&pending.wanted, busy);
    if(busy) return nullptr;
    busy = !RoomForDriver();
    if(busy)
    {
        InterlockedExchange(&pending.open, 0);
        return nullptr;
    }
    const size_t bytes = effect == Effect::Noise ? MapBytes : effect == Effect::Glass ? glass::MapBytes :
        effect == Effect::Canvas ? (canvas::Bytes(words, squares) + 4095) & ~(size_t)4095 :
        effect == Effect::Formulas ? formulas::Bytes(words) : particles::MapBytes;
    std::unique_ptr<State> s(new(std::nothrow) State(effect, requested, bytes));
    if(!s) InterlockedExchange(&pending.open, 0);
    if(!s || !s->stop || !s->work || !s->done || !s->memory) return nullptr;
    // VirtualAlloc supplies zeroed, page-aligned storage. Start the lifetime
    // of the trivial packet before handing it to either thread.
    if(effect == Effect::Noise) ::new(s->memory) Header{};
    else if(effect == Effect::Glass) ::new(s->memory) glass::Header{};
    else if(effect == Effect::Canvas)
    {
        auto packet = ::new(s->memory) canvas::Header{};
        packet->mostWords = words;
        packet->mostSquares = squares;
    }
    else if(effect == Effect::Formulas) (::new(s->memory) formulas::Header{})->mostData = words;
    else
    {
        auto packet = ::new(s->memory) particles::Packet;
        packet->version = particles::Protocol;
        packet->prepare = 0;
    }
    // Take an actual module reference before scheduling any background code.
    // FreeLibraryAndExitThread drops it atomically with thread exit.
    if(!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS,
                           reinterpret_cast<LPCWSTR>(&State::Entry), &s->dll)) return nullptr;
    InterlockedIncrement(&s->refs);
    launch = Now();
    thread = CreateThread(nullptr, 0, &State::Entry, s.get(), 0, nullptr);
    if(!thread)
    {
        FreeLibrary(s->dll);
        return nullptr;
    }
    state = s.release();
    return state->memory;
}

bool Session::Submit()
{
    return state && InterlockedCompareExchange(&state->phase, State::Given, State::Idle) == State::Idle &&
        SetEvent(state->work);
}

void Session::Touch()
{
    if(state) InterlockedExchange64(&state->touched, Now());
}

bool Session::Expired() const
{
    return state && InterlockedCompareExchange(&state->phase, 0, 0) == State::Over;
}

DWORD Session::Wait(DWORD milliseconds, int64_t frequency, int seconds)
{
    if(!state) return WAIT_FAILED;
    const HANDLE waits[] = {state->done, thread};
    const DWORD status = WaitForMultipleObjects(2, waits, FALSE, milliseconds);
    if(status == WAIT_TIMEOUT && (milliseconds || Now()-launch > seconds*frequency))
    {
        if(!state->timedOut)
        {
            state->timedOut = true;
            InterlockedIncrement(&Counts(state->effect).stalled);
        }
        return WAIT_FAILED;
    }
    return status;
}

void Session::Stop(bool recycle)
{
    if(!state) return;
    state->recycle = recycle && !state->timedOut && !rejected;
    InterlockedIncrement(&Counts(state->effect).closing);
    state->closing = true;
    // A script that is opened again right after can start at once, and take over the device this one leaves.
    state->GiveBack();
    SetEvent(state->stop);
    CloseHandle(thread);
    thread = nullptr;
    state->Release();
    state = nullptr;
}

}
}
#endif
