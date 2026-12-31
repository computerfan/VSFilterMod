#pragma once
#include <emscripten.h>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include "../libass-vmod/gpu/Device.h"

// ComputeSession.h for a browser: the device is that of the Worker (libass-vmod/web/frame.mjs), so there is no thread, nobody
// to share it with, and nothing that ends by itself. Submit comes back when the picture has, or stays there.
namespace vsfm {
namespace gpu {

enum class Effect { Canvas };
constexpr unsigned Reused = 1u << 17;
constexpr DWORD WAIT_OBJECT_0 = 0, WAIT_TIMEOUT = 258;
inline int64_t Now() { return (int64_t)(emscripten_get_now() * 1000); }
inline int64_t PerSecond() { return 1000000; }

template<class Packet>
struct Channel
{
    Packet* hdr = nullptr;
    int64_t launch = 0;
    bool rejected = false, busy = false;
    bool whole = false, film = false; // what is submitted is all of the frame, and the frame is one of a film
    int result = 0;

    bool Open(Effect, unsigned, uint32_t words, uint32_t squares)
    {
        launch = Now();
        hdr = (Packet*)malloc(canvas::Bytes(words, squares));
        if(!hdr) return false;
        memset(hdr, 0, sizeof(Packet));
        hdr->available = 1;
        hdr->mostWords = words;
        hdr->mostSquares = squares;
        return true;
    }
    void Close()
    {
        free(hdr);
        hdr = nullptr;
    }
    ~Channel() { free(hdr); }
    bool Submit()
    {
        result = vmod::runWebFrame(hdr, hdr->passes, whole, film);
        hdr->success = result > 0;
        return true;
    }
    bool Completed() const { return true; }
    bool Expired() const { return false; }
    void Touch() {}
    DWORD Wait(DWORD, int64_t) const { return WAIT_OBJECT_0; }
    // (the shaders are made while the CPU goes on)
    DWORD PollStartup(int64_t) const { return vmod::webFramesReady() ? WAIT_OBJECT_0 : WAIT_TIMEOUT; }
};

}
}
