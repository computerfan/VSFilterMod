#pragma once

#include <vector>

// \liquid(melt[,firm[,gravity[,viscosity[,floor]]]]): the glyphs as a liquid that holds their shape until it melts
// (see Liquid.cpp)

// one \liquid tag of a line, in the order written: its values set (anim 0), or reached by a \t (anim 1) that runs from
// t1 to t2 (ms from the line's start; 0 and 0: the whole line) with the \t's acceleration
struct LiquidOp
{
    int anim;
    int t1, t2;
    double accel;
    int n;          // values given, the first n of the five
    float v[5];
};

// a word of the line: its body's coverage as painted at a whole pixel (64: full), where that bitmap lies on the frame
// now; and, filled in, its outline as the liquid has it now
struct LiquidWord
{
    const unsigned char* cov;
    int w, h, pitch, step;      // pixels; bytes a row, bytes a pixel
    double x, y;                // the bitmap's top left corner, video pixels (the word's eighths of a pixel added)
    // out: the outline, in 64ths of a video pixel from the frame's corner, figures begun by PT_MOVETO; left empty
    // while the word keeps its own shape
    std::vector<POINT> pts;
    std::vector<BYTE> types;
    bool changed;               // out: the outline above takes the word's place (empty: nothing of it is left)
};

// a line with \liquid in the frame being drawn
struct LiquidLine
{
    unsigned long long key;     // the line: its place in the script, text, length and the frame's size
    unsigned seed;              // of its pattern: the same for lines laid over each other (see PatternSeed in RTS.cpp)
    int time, duration;         // ms from the line's start; its length
    const std::vector<LiquidOp>* ops;
    double scalex, scaley;      // video pixels per script pixel
    LiquidWord* words;          // the line's words that have glyphs, in order
    int nwords;
    int moving;                 // a \move: from (mx1, my1) at mt1 to (mx2, my2) at mt2, eighths of a video pixel and ms
    int mx1, my1, mx2, my2;
    int mt1, mt2;
};

// works out the line's words' outlines at L.time; returns whether any word's shape changed
bool LiquidShape(int fw, int fh, LiquidLine& L);

// whether the line's \liquid tags leave its glyphs as they are throughout (melt 0, firm 100 at every time)
bool LiquidIdle(const std::vector<LiquidOp>& ops);
