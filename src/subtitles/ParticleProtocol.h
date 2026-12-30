#pragma once
#include <cstdint>
#include <cstddef>

// Private storage for one ordered run of vector drawings. No pointers, text,
// scripts or file names. The surface holds only the run's clipped rectangle.
namespace vsfm {
namespace particles {
constexpr uint32_t Protocol = 0x50430008;
constexpr unsigned MaxJobs = 131072, MaxWidth = 4096, MaxHeight = 2304;
constexpr unsigned Tile = 16, MaxTiles = (MaxWidth/Tile)*(MaxHeight/Tile);
constexpr unsigned MaxAtlas = 2u << 20; // words
constexpr unsigned MaxBins = MaxTiles+1+MaxJobs*9;
constexpr unsigned MaxPixels = MaxWidth*MaxHeight;
constexpr unsigned Side = 16, LargeSide = 24, MaxSide = 32;
constexpr unsigned MaskBytes = 128u << 20;
enum : uint32_t { Wide = 1, Full = 2, Motion = 4, Flat = 8 };
// Non-motion word tiles only. With a shutter this bit is part of the
// exposure count and must never be interpreted as a gradient.
constexpr uint32_t Corners = 128;
constexpr uint32_t ReuseShadow = 0x80000000u;

struct Job
{
    uint32_t xy;        // signed 16:16 origin of the cropped coverage
    uint32_t shape;     // width, height, blur radius + 16*reach, flags + 16*samples
    uint32_t color, outline;
    uint32_t src;       // atlas offset, 7-bit sharp x offset, reuse-shadow bit
    uint32_t center;    // first sharp pixel's centre in eighths, signed 16:16
    float half;         // shutter
    uint32_t maskRow;   // first 32-bit word in the exposure buffer
    // Before and after translations in x,z. The two halves have
    // opposite scale/spin. The cross terms occupy before.yw and
    // diagonal terms after.yw. One step denotes analytic axis exposure.
    float move[2][4];

    // A reused body reads the preceding shadow's mask. Leave the
    // shadow allocated even if its own colour happens to be transparent.
    unsigned MaskWords() const
    {
        if(!(shape & (Motion<<24)) || (src & ReuseShadow)) return 0;
        const unsigned pad = ((shape>>16)&15)+((shape>>20)&15);
        const unsigned height = ((shape>>8)&255)+2*pad;
        return height * ((((shape&255)+1)>>1)+pad);
    }
};
static_assert(sizeof(Job)==64, "particle compute job");

// Private surface plans do not return host pixels. Their unused pixel
// storage can carry a compact stream without changing the job layout.
// The original jobs remain available for ordered CPU recovery.
struct JobLayout
{
    uint32_t paired = 0;  // number of logical jobs, two per record
    uint32_t stride = 0;  // 0 = raw, 5 = plain, 12/16 words per pair
    float shutter = 0;
    uint32_t indices = 0; // first packed bin index after the tile offsets

    size_t bytes(unsigned n) const
    {
        return stride ? 2ull*stride*paired+20ull*(n-paired) : sizeof(Job)*n;
    }
    unsigned binWords(unsigned bins) const
    {
        if(!indices) return bins;
        const unsigned count = bins-indices;
        return indices+(count+1)/2+(count+31)/32;
    }
};
static_assert(sizeof(JobLayout)==16, "job push constants");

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
    uint32_t cached, rotated, maskRows; // atlas prefix, shader variant and live rows
};
static_assert(sizeof(Config)==60, "compute constants");
inline unsigned ExposurePipeline(const Config& p)
{
    return p.side==MaxSide ? 5 :
        p.rotated ? (p.side==Side ? 4 : 3) : (p.side==Side ? 0 : 2);
}

struct Packet
{
    // Keep the version field and the rest of the surface packet offsets.
    uint32_t version, prepare, available, pipelines, reserved, success;
    int64_t finished;
    Config config;
    // Keep DMA offsets page aligned. Unaligned copies can cost more than
    // staging, especially for a background that is not a single colour.
    uint32_t localKiB, pad[1000];
    Job jobs[MaxJobs];
    uint32_t atlas[MaxAtlas], bins[MaxBins];
    uint32_t padding[1024-MaxBins%1024];
    uint32_t pixels[MaxPixels];
};

static_assert(offsetof(Packet,jobs)%4096==0 && offsetof(Packet,pixels)%4096==0, "transfer alignment");
constexpr unsigned MapBytes = (sizeof(Packet)+65535u)&~65535u;
constexpr size_t SurfaceBytes = (offsetof(Packet,pixels)+32ull*MaxJobs+65535u)&~size_t(65535);
static_assert(SurfaceBytes<=MapBytes, "compact surface staging range");

inline bool Valid(const Config& p)
{
    return p.count && p.count <= MaxJobs && p.width && p.height &&
           p.width <= MaxWidth && p.height <= MaxHeight &&
           p.left <= MaxWidth-p.width && p.top <= MaxHeight-p.height &&
           p.left%Tile == 0 && p.top%Tile == 0 &&
           p.pitch >= (p.left+p.width+Tile-1)/Tile && p.pitch <= MaxWidth/Tile &&
           p.atlas && p.atlas <= MaxAtlas && p.cached <= p.atlas && p.rotated <= 1 &&
           p.bins > p.pitch*((p.top+p.height+Tile-1)/Tile) && p.bins <= MaxBins &&
           p.uniform <= 1 && p.moving <= p.count && (p.moving || !p.maskRows) &&
           (p.side == Side || p.side == LargeSide || p.side == MaxSide) &&
           p.maskRows <= p.count*p.side && p.maskRows <= MaskBytes/(2*p.side);
}
}
}
