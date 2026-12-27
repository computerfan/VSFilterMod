// Text that runs from top to bottom with the font's own vertical letters (\vert).
//
// A line is laid out from left to right as ever, and the script turns it to the right (\frz270). So a letter that is to
// stand is laid on its back here, and one that is to lie on its side is written as in any line.
#pragma once

#include <windows.h>
#include <vector>

namespace vert
{
    // a piece of a text, in device units: x along the line, y down
    struct Part
    {
        size_t at, n;  // its characters in the text
        int glyph;     // the glyph of the font to draw, or -1: the characters, as GDI writes them
        bool stands;   // drawn at 0, 0 its point (a, b) goes to (x + b, y - a); one that lies goes to (x + a, y + b)
        double x, y;
        double from, to; // what it takes of the line
    };

    // Lays out a text in the font selected into the context, which is the upright one (without @). mode is \vert's
    // value, 1 or 2. grow: the font is that many times smaller than the letters are to be; the places are for the large ones.
    // False if the font has no tables to read, as an old bitmap font: the text is then written as any line.
    bool Place(HDC dc, int mode, const wchar_t* s, size_t n, double spacing, double grow, std::vector<Part>& parts, double& width);

    // lets go of the fonts' tables that are kept
    void Forget();
}
