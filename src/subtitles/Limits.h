#pragma once

// Limits on what a script can ask for: a subtitle comes from anyone, and no value in one may make the filter fail or
// take the computer's memory.

#include <string.h>

namespace vsfm
{
    // a number a tag or a style may hold: 0 for one that is none, and at most 1e8 either way. (NaN and infinity by
    // their bits: the build's fast floating point may take a comparison with them either way.)
    inline double Bounded(double v)
    {
        unsigned long long b;
        memcpy(&b, &v, sizeof(b));
        if((b & 0x7ff0000000000000ULL) == 0x7ff0000000000000ULL)
            return (b & 0x000fffffffffffffULL) ? 0.0 : (b >> 63) ? -1e8 : 1e8;
        return v < -1e8 ? -1e8 : v > 1e8 ? 1e8 : v;
    }

    // a float that is a number and finite, told by its bits (whatever the build makes of comparing a NaN)
    inline bool IsNumber(float v)
    {
        unsigned b;
        memcpy(&b, &v, sizeof(b));
        return (b & 0x7f800000u) != 0x7f800000u;
    }

    // to whole numbers, those beyond them brought to +-1e9
    inline int ToInt(double v) { return v < -1e9 ? -1000000000 : v > 1e9 ? 1000000000 : (int)v; }

    // \t inside \t: the tags of one deeper than this are passed over (each level is read inside the one around it)
    const int kMostNested = 64;

    // a word's bitmap: 16384 x 16384 pixels, or as many in another shape, at most this wide and high. A bigger one is
    // not drawn.
    const double kMostPixels = 268435456.0;
    const int kMostWide = 1 << 24, kMostHigh = 1 << 17;
    // the edges of its outline, one for each scan line (an eighth of a pixel) each of its sides crosses
    const int kMostEdges = 1 << 26;
    // each thread keeps at most this many bytes per edge or scan-line buffer
    const size_t kScanBufferKeep = (size_t)16 << 20;
    // the bitmaps kept at one time, bytes
    const long long kMostKept = sizeof(void*) == 8 ? 4LL << 30 : 1LL << 30;
    // borders and blurs, pixels: a border covers a whole frame long before, and a blur leaves nothing to be seen
    const int kMostBorder = 5000;
    const double kMostBlur = 1000;
    // the steps of widening one outline (a span of it on one row of the border), and the pixels all the passes of \be go
    // over in one bitmap: some seconds' work, which no letters on a frame come near
    const long long kMostWidening = 250000000;
    const double kMostEdgeBlur = 4e9;
    // the layers of a frame's groups, bytes: each is as large as the frame (256 of them at 1920 x 1080, 32 in the
    // 32-bit filter). A group beyond that is drawn as plain lines, and one that is hidden not at all
    const long long kMostLayers = sizeof(void*) == 8 ? 2LL << 30 : 1LL << 28;
    // the lists of the lines on screen, one for each stretch of time between two starts or ends: the places in all of them
    // together, 4 bytes each. The largest scripts known, of a million lines, come to 23 million
    const long long kMostPlaces = sizeof(void*) == 8 ? 128LL << 20 : 48LL << 20;
    // a picture's pixels, and the bytes of all a script's pictures together (a small PNG can open into a large one)
    const double kMostPicture = 67108864.0;
    const double kMostPictures = sizeof(void*) == 8 ? 2147483648.0 : 402653184.0;
    // a packed piece once it is opened, and all the packed pieces of a script together (PackedLines.h), bytes of
    // text: as lines they take about three times as much. A few megabytes can ask for any amount
    const unsigned long long kMostPiece = 64ULL << 20;
    // and it opens to at most so many times the bytes of its data, and some more: the lines of effect scripts come to 7 to
    // 21 times, and what is past this is one line repeated
    const unsigned long long kMostTight = 256, kTightRoom = 4096;
    const unsigned long long kMostUnpacked = sizeof(void*) == 8 ? 1ULL << 30 : 192ULL << 20;
}
