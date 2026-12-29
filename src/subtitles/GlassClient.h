#pragma once
#include "NativeBackend.h"
#if VSFM_NATIVE_GPU
#include "OverlayMix.h"
#include "BigBlocks.h"
#include <memory>
#include <vector>

namespace vsfm {
namespace gpu {

typedef std::unique_ptr<void, decltype(&vsfm::BigFree)> BigBlock;

// A piece of glass that waits, with all it takes to draw it
struct GlassJob
{
    GlassPiece piece;
    BigBlock cover, colours;      // colours: of every covered pixel, or none where the two below are all there are
    DWORD first, second;
    int sung;
    std::unique_ptr<COverlayLit> lit;
    CRect reads;

    GlassJob() : cover(nullptr, &vsfm::BigFree), colours(nullptr, &vsfm::BigFree), first(0), second(0), sung(0) {}
    void Draw() const; // on the processor
};

struct GlassClient;
// Of one script. Its frames are drawn one at a time
struct GlassHost
{
    GlassClient* client = nullptr;
    bool allowed = false;    // by the setting of the script's host
    bool disabled = false;
    size_t pixels = 0;       // of glass in this frame, while there is no session yet
    void Allow(bool on);     // the setting was changed: begins anew, after a failure too
    void Tidy();             // for every frame
    bool Wants(size_t more); // the GPU is ready for glass
    void Drop();             // it failed: the processor draws from here on
    ~GlassHost();
    GlassHost() = default;
    GlassHost(const GlassHost&) = delete;
    GlassHost& operator=(const GlassHost&) = delete;
};
GlassHost* CurrentGlassHost();

// A round trip to the GPU costs about as much as the glass of one letter, so letters wait here until something is drawn
// or read where one of them lies, and then go there together. One that sees another through itself is drawn after it.
class GlassQueue
{
    std::vector<GlassJob> jobs;
    size_t pixels = 0, picture = 0;
public:
    // false: it is not for the GPU. Else the queue has its coverage from here on
    bool Take(const GlassPiece& piece, BigBlock& cover, COverlayGetter& colour, int sung, const COverlayLit* lit);
    // is there any, or any that sees a pixel of area on the picture bits?
    bool Touches(const DWORD* bits, const RECT* area) const;
    void Draw();
    void Drop() { jobs.clear(); pixels = picture = 0; }
};

}
}
#endif
