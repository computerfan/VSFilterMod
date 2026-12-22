#pragma once

#include <vector>

// \smoke(amount[,rise[,life[,swirl[,wind[,glow]]]]]): smoke given off by a line's glyphs (see Smoke.cpp)

// one \smoke tag of a line, in the order written: its values set (anim 0), or reached by a \t (anim 1) that runs from
// t1 to t2 (ms from the line's start; 0 and 0: the whole line) with the \t's acceleration
struct SmokeOp
{
    int anim;
    int t1, t2;
    double accel;
    int n;          // values given, the first n of the six
    float v[6];
};

// a glyph's coverage as painted at a whole pixel (64: full), and where that bitmap lies on the frame now
struct SmokePiece
{
    const unsigned char* cov;
    int w, h, pitch, step;      // pixels; bytes a row, bytes a pixel
    double x, y;                // its top left corner, video pixels (the body's eighths of a pixel added)
};

// a line with smoke in the frame being drawn
struct SmokeLine
{
    unsigned long long key;     // the line: its place in the script, text, length and the frame's size
    unsigned seed;              // of its pattern: the same for lines laid over each other (see PatternSeed in RTS.cpp)
    int time, duration;         // ms from the line's start; its length
    const std::vector<SmokeOp>* ops;
    int start;                  // the line's start in the script, ms
    double scalex, scaley;      // video pixels per script pixel
    const SmokePiece* pieces;   // the glyphs
    int npieces;
    int moving;                 // a \move: from (mx1, my1) at mt1 to (mx2, my2) at mt2, eighths of a video pixel and ms
    int mx1, my1, mx2, my2;
    int mt1, mt2;
    int r, g, b;                // the smoke's colour (the line's \4c)
    double opacity;             // 0..1: \4a and the line's fade
};

// draws a line's smoke onto the frame (32 bits a pixel, the top byte transparency as the subtitles draw), as it is at
// L.time; returns the box it touched
RECT SmokeDraw(void* bits, int pitch, int fw, int fh, const SmokeLine& L);
