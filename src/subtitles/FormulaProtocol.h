#pragma once
#include <cstddef>
#include <cstdint>

namespace vsfm {
namespace gpu {
namespace formulas {

// One submission. Either programs that are to be made ready, or calls of programs that are: what they read is copied to
// the device first, then they run one after another, as a later one reads what an earlier one made, and at the end what
// is asked for is copied back.
//
// Where a pixel goes: into planes of floats, one for each result; into the picture, over what is there; or into the
// place of the colour it was given, of eight or of sixteen bits a channel.
enum Way : uint32_t { ToPlanes, ToPicture, ToColours, ToFine };
enum Mix : uint32_t { LaidOver, Added, Screened }; // into the picture

// The numbers of a call, as tools/formulas/formula.comp has them: these words, then the pictures, then the constants
enum CallWord : uint32_t {
    Width, Height, Into, Runs, Samples, Out, StepX = Out + 4, BoxX, BoxY, Own, Pitch, Opacity, Origins, Dither,
    Blend = Dither + 16, Light, Clip, Zero = Clip + 4, CallWords = 40 // Zero: always 0. The compiler does not know that
};
enum PictureWord : uint32_t {
    PicPlane, PicPitch = PicPlane + 4, PicLow, PicHigh, PicPlace = PicHigh + 2, PicScale = PicPlace + 2,
    PicOrigin = PicScale + 2, PictureWords = PicOrigin + 2
};
constexpr uint32_t Pictures = 16, PicturesAt = CallWords, ConstantsAt = PicturesAt + Pictures * PictureWords;

// The dots of particles, by tools/formulas/dots.comp: the numbers of such a call, and those of a dot. Its slot is DotsSlot.
// Tiles: for each tile of 16 x 16, where its list begins in the planes, and at the end where the last one ends. A list holds
// the numbers of its dots, in the order in which they are added
enum DotsWord : uint32_t { DotsWidth, DotsHeight, DotsOut, DotsPitch = DotsOut + 4, DotsAt, DotsTiles, DotsAcross, DotsZero, DotsWords }; // DotsZero: as Zero
struct Dot
{
    uint32_t columns, rows; // the first and the last one that it is on, 16 bits each
    float x, y, ix, iy;     // ix, iy: 1 / its radius
    float amount, unused, value[4];
};
static_assert(sizeof(Dot) == 48, "the dot of tools/formulas/dots.comp");
constexpr uint32_t DotsSlot = 0;

struct Program
{
    uint32_t at, length, mask; // its operations: whole numbers in params[]; which of the four results are wanted
    uint32_t slot;             // the answer: the program's number from now on, or None
};
struct Call
{
    uint32_t slot, at;         // where its numbers are in params[]
    uint32_t width, height, cost; // cost: operations of a pixel, about
};
struct Move
{
    uint32_t plane, data, words; // data: None to fill the planes with 0
};
constexpr uint32_t None = ~0u, Later = None - 1; // as the slot of a program: it cannot be made; it was not its turn yet
constexpr unsigned MostPrograms = 4, MostCalls = 512, MostMoves = 4096; // of a submission
constexpr unsigned MostReady = 256;             // programs of a session
constexpr uint32_t MostParams = 1u << 20;       // words
constexpr uint32_t LeastData = 8u << 20, MostData = 40u << 20; // words: the room for what goes there and back
constexpr uint32_t MostPlanes = 64u << 20;      // words of the device

struct Tables
{
    Program programs[MostPrograms];
    Call calls[MostCalls];
    Move ups[MostMoves], downs[MostMoves];
};

struct Header
{
    uint32_t available, success;
    int64_t finished;
    uint32_t prepare;          // programs to make; 0: there are calls
    uint32_t mostData;         // words, set before the session starts
    uint32_t mostPlanes;       // words, the device's answer at the start
    uint32_t calls, ups, downs, params, planes, data;
};
static_assert(sizeof(Header) <= 4096, "formulas header");

constexpr size_t TablesAt = 4096;
constexpr size_t ParamsAt = TablesAt + ((sizeof(Tables) + 4095) & ~(size_t)4095);
constexpr size_t DataAt = ParamsAt + (size_t)MostParams * 4;
inline size_t Bytes(uint32_t data) { return (DataAt + (size_t)data * 4 + 4095) & ~(size_t)4095; }

inline Tables* TablesOf(Header* h) { return reinterpret_cast<Tables*>(reinterpret_cast<char*>(h) + TablesAt); }
inline uint32_t* ParamsOf(Header* h) { return reinterpret_cast<uint32_t*>(reinterpret_cast<char*>(h) + ParamsAt); }
inline uint32_t* DataOf(Header* h) { return reinterpret_cast<uint32_t*>(reinterpret_cast<char*>(h) + DataAt); }

}
}
}
