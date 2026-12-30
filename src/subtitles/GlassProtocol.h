#pragma once
#include <cstdint>

namespace vsfm {
namespace gpu {
namespace glass {

// The pieces of one submission, their lights, their pixels and the parts of the picture they read, as tools/glass
// takes them. The device leaves the parts of the picture as they are with the glass on them.
enum Flags : int32_t { Bevel = 1, Lit = 2, Own = 4, Group = 8, Share = 16, Colours = 32 };

struct Piece
{
    int32_t w, h, bw, bh;
    int32_t ox, oy, flags, box;
    uint32_t cover, colours;
    int32_t sung;
    uint32_t first;
    uint32_t second, picture, pitch, place;
    float bend, light, body, hdr;
    float rise;
    int32_t lamps;
    uint32_t lampAt;
    int32_t lens;
    double card[32]; // the bevel's tilt, and what COverlayLit::Numbers gives
};
static_assert(sizeof(Piece) == 352, "glass shader layout");

constexpr unsigned MostPieces = 256, MostLamps = 16, LampSize = 16, MostTiles = 65535;
constexpr uint32_t LampDoubles = 65536; // for all the pieces
constexpr uint32_t MostPixels = 1536 * 1024;    // of the pieces
constexpr uint32_t MostPicture = 4096 * 1024;   // of the parts of the picture

struct Tables
{
    Piece pieces[MostPieces];
    double lamps[LampDoubles];
};

struct Header
{
    uint32_t available, success;
    int64_t finished;
    uint32_t lamps, data, picture, pixels; // how much of each there is: doubles, words, pixels, pixels
    uint32_t bevelled;                     // length of the bevel prefix in the preparation tile list
    uint32_t tiles, tilesAt;               // all of them: a list in data[]
    uint32_t waves;                        // one after another, as a later one sees what an earlier one drew
    struct Wave { uint32_t tiles, at; } wave[MostPieces]; // the tiles that something covers
};
static_assert(sizeof(Header) <= 4096, "glass header");

constexpr uint32_t TablesAt = 4096;
constexpr uint32_t DataAt = TablesAt + ((sizeof(Tables) + 4095) & ~4095u);
constexpr uint32_t DataBytes = 9 << 20;
constexpr uint32_t PictureAt = DataAt + DataBytes;
constexpr uint32_t MapBytes = PictureAt + MostPicture * 4;

inline Tables* TablesOf(Header* h) { return reinterpret_cast<Tables*>(reinterpret_cast<char*>(h) + TablesAt); }
inline uint32_t* DataOf(Header* h) { return reinterpret_cast<uint32_t*>(reinterpret_cast<char*>(h) + DataAt); }
inline uint32_t* PictureOf(Header* h) { return reinterpret_cast<uint32_t*>(reinterpret_cast<char*>(h) + PictureAt); }

}
}
}
