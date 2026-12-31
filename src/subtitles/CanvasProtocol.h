#pragma once
#include <cstdint>

namespace vsfm {
namespace gpu {
namespace canvas {

// One submission, as tools/canvas takes it: the part of the picture that is drawn on, cut into squares, and the pieces that
// go onto it. The layers of groups are pictures too, as large as the frame, and lie among its squares. The pieces, the squares and the lists all lie in data[], and say by a number of words where something else is.
// How a frame is made is a list of passes, which the device goes through as it is: first the light of glows and rays and the
// slopes of glass, which do not need the picture, then by turns pieces that are laid onto it and glass that looks at it.

constexpr unsigned Side = 32, SquarePixels = Side * Side;

// Keep: the picture under it, for the rays that follow. Atop: a mode in a group, on what the group holds alone
enum Flags : uint32_t { Fill = 0, Outer = 1, Rim = 2, Share = 4, Colours = 8, Mask = 16, Keep = 32, Atop = 64, ModeAt = 8 };
// The modes of finished light: cover is where it is in field[], pitch how wide that is.
// Rays: they are those of the letters at `second` in data[]. first: pixels to a cell, and rows of cells times 256. colours,
// mask: the source, floats, from the corner (x, y). sung: where in field[] the picture under the letters is, if they are glass and
// these are their first rays, or 0
// Soft: rays that went through a lens, finished for each pixel. second and sung likewise
// Layer: what a group holds, in the same place of another picture. cover: where the list of that one's squares is in data[], by
// which each square of a frame is found, pitch: squares in a row of the frame. colours: the mode, 0 to lie over what is there
constexpr uint32_t Glow = 101, Rays = 102, Soft = 103, Layer = 104;
// Fine: \dither, mixed in floats. The mode has 8 bits; above it are three for where across in the pattern the picture begins
// and three for how far down. Its colours are four numbers of 16 bits: one such for each pixel, or the first and the second.
// Deep: its coverage is one number of 16 bits, of which the clip is taken already. Painted: a layer's own pixels, four numbers
// of 16 bits, red first, times the opacity, which strength changes; it has no coverage
constexpr uint32_t Fine = 128, FineAt = 16, Deep = 1u << 22, Painted = 1u << 23;

struct Piece
{
    int32_t x, y, w, h;      // on the picture
    uint32_t cover, pitch;   // where its coverage is, in pixels of two bytes, and those of a row
    uint32_t flags;          // which of the two bytes, and the mode
    uint32_t colours;        // a colour for each pixel, or else
    uint32_t first, second;  // the first up to the column `sung`, then the second
    int32_t sung;
    uint32_t mask;           // a byte for each pixel, what the clip leaves of the coverage
    float strength;          // of a glow, rays or what is left of them behind a lens
};
static_assert(sizeof(Piece) == 52, "canvas shader layout");

// at: which one it is, x and y, 16 bits each. first, count: the list of its pieces, each by where it is in data[]. place:
// which one of the picture's
struct Square { uint32_t at, first, count, place; };
static_assert(sizeof(Square) == 16, "canvas shader layout");

// A piece of glass, as tools/glass/glass.comp takes it here
struct Pane
{
    uint32_t piece;               // its coverage, its colours and its place
    int32_t x, y, w, h;           // the part of the frame that it reads
    uint32_t flags;               // as those of glass::Piece
    int32_t box, lamps, lens;
    float bend, light, body, hdr, rise;
    uint32_t planes, drawn;       // in field[], three floats for each of its pixels and one more, which later is the picture under it
    uint32_t map;                 // for each square of the frame, which one of the picture's it is
    int32_t across;               // squares in a row of the frame
    uint32_t card, lampAt;        // doubles, two words each, as GlassProtocol.h has them
};
static_assert(sizeof(Pane) == 80, "canvas shader layout");

// The shaders. Lay puts pieces on the picture, those of one round
enum Shader : uint32_t { Lay, GlowLight, GlowHalf, GlowBlur, GlowSum, RaysLight, RaysAlong, RaysBack, PaneBlur, PaneSlope, PaneDraw, PanePut,
                         RaysKeep, LensScale, LensRun, LensEven, LensFall, Shaders };

// wait: until the passes before it are done. x, y: groups of 8 x 8. values: what the shader is told
struct Pass { uint32_t shader, wait, x, y, values[20]; };
static_assert(sizeof(Pass) == 96, "canvas pass");

// Of light that is worked on at once, floats, and of products in all blurs of a frame. More goes to the processor. A glow with
// light all over the frame has room up to a radius of 81 at 1280 x 720, and of 36 at 1920 x 1080
#ifdef __EMSCRIPTEN__
constexpr uint32_t MostField = 32u << 20; // (WebGPU: 128 MB to a buffer)
#else
constexpr uint32_t MostField = 64u << 20;
#endif
constexpr double MostWork = 4.2e9;

// The modes that are worked out by a table: for each of them a byte for every light below and every colour
constexpr uint32_t Tables = 4, TableBytes = Tables << 16;

struct Header
{
    uint32_t available, success;
    int64_t finished;
    uint32_t mostWords, mostSquares; // what there is room for
    uint32_t tables;                 // 1: the tables are new
    uint32_t words, squares;         // squares: of the picture
    uint32_t passes, passesAt;       // in data[] too, though no shader reads them
    uint32_t field;                  // floats
    uint32_t shown, shownAt;         // the squares of the frame itself, in data[], for a picture that stays on the GPU (a browser)
};
static_assert(sizeof(Header) <= 4096, "canvas header");

constexpr uint32_t TablesAt = 4096, DataAt = TablesAt + TableBytes;
constexpr uint32_t MostSquares = 65535;

inline size_t PictureAt(const Header* h) { return DataAt + (size_t)h->mostWords * 4; }
inline size_t Bytes(uint32_t words, uint32_t squares) { return DataAt + ((size_t)words + (size_t)squares * SquarePixels) * 4; }
inline uint8_t* TablesOf(Header* h) { return reinterpret_cast<uint8_t*>(h) + TablesAt; }
inline uint32_t* DataOf(Header* h) { return reinterpret_cast<uint32_t*>(reinterpret_cast<char*>(h) + DataAt); }
inline uint32_t* PictureOf(Header* h) { return reinterpret_cast<uint32_t*>(reinterpret_cast<char*>(h) + PictureAt(h)); }

}
}
}
