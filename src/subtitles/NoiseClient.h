#pragma once
#include "NativeBackend.h"
#if VSFM_NATIVE_GPU
class MOD_GRADIENT;
namespace vsfm {
namespace gpu {

struct Client;
struct Host
{
    SRWLOCK lock = SRWLOCK_INIT;
    Client* client = nullptr;
    bool allowed = false; // by the setting of the script's host
    bool disabled = false;
    void Allow(bool on); // the setting was changed: begins anew, after a failure too
    void Tidy(); // for every frame: a session that ended for want of work leaves its buffers here
    ~Host();
    Host() = default;
    Host(const Host&) = delete;
    Host& operator=(const Host&) = delete;
};
Host* CurrentHost();

// The output remains borrowed until all the mixing threads have returned.
// Concurrent fills on the same script always have the existing CPU path.
class Fill
{
    Host* host = nullptr;
public:
    Fill() = default;
    Fill(const Fill&) = delete;
    Fill& operator=(const Fill&) = delete;
    ~Fill();
    const DWORD* Get(MOD_GRADIENT& g, int slot, int w, int h,
                     const BYTE* coverage, ptrdiff_t step);
};

}
}
#endif
