// Adapted from qwe7989199/VSFilterMod, PR #11 (608d2d9), GPL-2.0-or-later.
#pragma once
#include <cstdint>
#include <cstddef>
#include <memory>

// Job and Config contain only the numeric data sent to the shaders. Packet
// owns the CPU-side state for one ordered run and its clipped surface.
namespace vsfm {
namespace particles {
constexpr unsigned MaxJobs = 131072, MaxWidth = 4096, MaxHeight = 2304;
constexpr unsigned Tile = 16, MaxTiles = (MaxWidth/Tile)*(MaxHeight/Tile);
constexpr unsigned MaxAtlas = 2u << 20; // words
constexpr unsigned MaxBins = MaxTiles+1+MaxJobs*9;
constexpr unsigned MaxPixels = MaxWidth*MaxHeight;
constexpr unsigned Side = 16, LargeSide = 24, MaxSide = 32;
constexpr unsigned MaskBytes = 128u << 20;
enum : uint32_t { Wide = 1, Full = 2, Motion = 4, Flat = 8 };
constexpr uint32_t ReuseShadow = 0x80000000u;

struct Job
{
    uint32_t xy;        // signed 16:16 origin of the cropped coverage
    uint32_t shape;     // width, height, blur radius + 16*reach, flags + 16*samples
    uint32_t color, outline;
    uint32_t src;       // atlas offset, 7-bit sharp x offset, reuse-shadow bit
    uint32_t center;    // Vulkan: sharp centre in eighths. Web: step or flat offsets.
#ifdef __EMSCRIPTEN__
    uint32_t extra;     // optional atlas offset for vertical coefficients
#else
    float half;         // shutter
#endif
    uint32_t maskRow;   // start in 32-bit mask words (WebGPU: rows)
#ifdef __EMSCRIPTEN__
    // WebMotion packs the first nonempty lanes and vertical shifts.
    float move[8];
#else
    // Before and after translations in x,z. The two halves have
    // opposite scale/spin. The cross terms occupy before.yw and
    // diagonal terms after.yw. One step denotes analytic axis exposure.
    float move[2][4];
#endif

    // A reused body reads the preceding shadow's mask. Leave the
    // shadow allocated even if its own colour happens to be transparent.
    // A shadow and its reused body still refer to the same span.
    // Vulkan pairs two 16-bit coverages in each row. Unused high
    // halves of odd-width rows are never read by the compositor.
    unsigned MaskUnits() const
    {
#ifdef __EMSCRIPTEN__
        return Rows();
#else
        const unsigned rows = Rows();
        if(!rows) return 0;
        const unsigned pad = ((shape>>16)&15) + ((shape>>20)&15);
        return rows * ((((shape&255)+1)>>1) + pad);
#endif
    }
    unsigned Rows() const
    {
        if(!(shape & (Motion<<24)) || (src & ReuseShadow)) return 0;
        return ((shape>>8)&255)+2*(((shape>>16)&15)+((shape>>20)&15));
    }
};
static_assert(sizeof(Job)==64, "particle job");

// The high nibble of the flags byte holds the sample count. Each atlas
// record begins with the symmetric Gaussian and the two CPU scale factors.
struct Filter
{
    uint32_t tap[6];
    float horizontal, vertical;
};
static_assert(sizeof(Filter)==32, "particle filter");

struct Config
{
    uint32_t count, width, height, pitch; // pitch in tiles of the original frame
    uint32_t left, top, atlas, bins;      // clipped origin, used atlas and bin words
    uint32_t uniform, background, moving, side;
    uint32_t rotated, maskRows; // shader variant and live rows
#ifdef __EMSCRIPTEN__
    uint32_t stillWidth; // nonzero only for an exact match to the uploaded still
#else
    uint32_t patches, pixels; // optional packed Vulkan surface, in tiles and RGBA words
#endif
};
#ifdef __EMSCRIPTEN__
static_assert(sizeof(Config)==60, "WebGPU compute constants");
#else
static_assert(sizeof(Config)==64, "compute constants");
#endif
inline unsigned ExposurePipeline(const Config& p)
{
    return p.side==MaxSide ? 5 :
        p.rotated ? (p.side==Side ? 4 : 3) : (p.side==Side ? 0 : 2);
}

// One track owns the mapping while preparing and drawing an ordered
// run. Only the atlas must also survive a resize of the Vulkan buffers.
struct Packet
{
    Job* jobs = nullptr;
    uint32_t* bins = nullptr;
    uint32_t* pixels = nullptr;
    std::unique_ptr<uint32_t[]> atlas;
    struct Owner {};
    std::shared_ptr<Owner> owner;
#ifndef __EMSCRIPTEN__
    uint32_t output=0;
#endif
    unsigned persistent = 0; // append-only atlas prefix, in words
    size_t screenBytes = 0;
    unsigned jobCount = MaxJobs, binCapacity = MaxBins;
};

inline bool Valid(const Config& p)
{
#ifndef __EMSCRIPTEN__
    if(p.patches || p.pixels)
    {
        if(!p.patches || p.patches>MaxTiles || p.patches*2>=p.bins ||
           p.bins-2*p.patches<=p.pitch*((p.top+p.height+Tile-1)/Tile) ||
           p.pixels<p.patches || p.pixels>p.patches*Tile*Tile ||
           p.pixels>size_t(p.width)*p.height || p.uniform) return false;
    }
#endif
    return p.count && p.count <= MaxJobs && p.width && p.height &&
           p.width <= MaxWidth && p.height <= MaxHeight &&
           p.left <= MaxWidth-p.width && p.top <= MaxHeight-p.height &&
           p.left%Tile == 0 && p.top%Tile == 0 &&
           p.pitch >= (p.left+p.width+Tile-1)/Tile && p.pitch <= MaxWidth/Tile &&
           p.atlas && p.atlas <= MaxAtlas && p.rotated <= 1 &&
           p.bins > p.pitch*((p.top+p.height+Tile-1)/Tile) && p.bins <= MaxBins &&
           p.uniform <= 1 && p.moving <= p.count && (p.moving || !p.maskRows) &&
           (p.side == Side || p.side == LargeSide || p.side == MaxSide) &&
           p.maskRows <= p.count*p.side && p.maskRows <= MaskBytes/(2*p.side);
}
}
}
