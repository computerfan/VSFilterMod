#pragma once
#include "NativeBackend.h"
#if VSFM_NATIVE_GPU
#include "OverlayMix.h"
#include <functional>
#include <memory>
struct SharpCard;

namespace vsfm {
namespace gpu {

struct CanvasClient;

// The pieces of words that the GPU puts onto the frame. The drawing list (DrawList.h) hands them over one by one and then
// has them drawn, all in one go. The picture goes to the GPU and back for that, but only the squares of it that a piece
// reaches into.
//
// Of one script. Its frames are drawn one at a time. For now this is only there where the environment variable
// VSFILTERMOD_CANVAS_BACKEND says `vulkan`, whatever the setting: some of what a frame can hold still has to come back to
// the processor in between.
class CanvasHost
{
    std::unique_ptr<CanvasClient> client;
    bool disabled = false; // it failed: the processor draws from here on
public:
    static bool Wanted();
    CanvasHost();
    ~CanvasHost();
    CanvasHost(const CanvasHost&) = delete;
    CanvasHost& operator=(const CanvasHost&) = delete;

    void Tidy();                       // for every frame
    bool Begin(const SubPicDesc& to);  // the GPU is ready for pieces that go there
    bool Empty() const;
    bool Holds(const void* bits) const; // pieces that wait go to the picture there
    // sheet: the bitmap of the word, which has to stay until Draw. Colours and clip are asked here and now. limit: nothing
    // outside is drawn on. reach: what of the picture can change.
    // False: there is no room, or it goes to one picture too many
    // lit: the lights on its card, for glass. rays: with those of \rays, from a point or from its middle
    bool Add(const SubPicDesc& to, const RasterizerNfo& info, const BYTE* sheet, COverlayGetter& colour, COverlayGetter* clip, const COverlayLit* lit,
             bool body, const CRect& limit, bool rays, CRect& reach);
    // The rays of the piece that comes next, which goes through a lens: what LayRays would draw after it. card, colour: without
    // the lens. False: not here. Then the piece itself cannot go here either
    bool Smear(const RasterizerNfo& info, COverlayGetter& colour, COverlayGetter* clip, const COverlayLit* lit, const CRect& limit, const SharpCard& card);
    // What a group holds goes onto `to`, within r: over it, or by its mode. share: SetBlendShare. False: the processor lays it
    bool AddLayer(const SubPicDesc& to, const SubPicDesc& layer, const CRect& r, MOD_BLEND mode, bool over, bool share);
    // processor: draws the same pieces there, for when the GPU does not answer or is checked
    void Draw(const std::function<void()>& processor);
    // The processor draws a piece instead. For the trace. NULL: Add refused it, for what refused says, or as it is too much
    void Left(const char* why);
    const char* refused = nullptr;
};
CanvasHost* CurrentCanvasHost();

}
}
#endif
