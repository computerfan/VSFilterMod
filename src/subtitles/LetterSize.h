// Letters larger than Windows makes them.
//
// The outlines come from GDI in 64ths of a pixel, and GDI keeps the places within a letter in 16 bits. A font of a
// line height above 32767 (512 pixels) is folded over at the edge of what they hold: widths come back too small or
// negative, and outlines in pieces. Many fonts are refused before that. An .otf is when the box round all its letters
// gets wider than 32767, whichever letter is written (Noto Serif CJK from 294 pixels on), and some .ttf refuse single
// wide letters. So a text that GDI does not give in its size is asked for in half of it, or a quarter, and so on, and
// what comes is made larger here. The grid it lies on is still a 32nd of a pixel or finer up to 512 pixels, and a
// 16000th of the letter above.
#pragma once

#include <windows.h>
#include <algorithm>
#include <cmath>

namespace vsfm
{
    // the widest and highest that GDI can tell
    const LONG kMostTold = 32767;
    // the line height a text is asked for in where the full one is too much
    const LONG kSureHeight = 16384;
    // up to this line height no letter is wider than GDI can tell
    const LONG kPlainHeight = 8192;
    // letters are drawn up to this line height, which is 16384 pixels
    const LONG kMostHeight = 1 << 20;
    // the smallest part of its size a text is asked for in
    const int kMostParts = 1024;

    // a place or a length in a font that is `grow` times smaller than the letters are to be
    inline LONG Grown(LONG v, double grow)
    {
        if(grow == 1) return v;
        return (LONG)floor((std::max)(-1e9, (std::min)(1e9, v * grow)) + 0.5);
    }
}
