#pragma once

#include "Smoke.h"

// \ink(amount[,speed[,life[,size[,sink[,spread]]]]]): ink the glyphs give off into the water about them (see Ink.cpp).
// Its tags are kept as \smoke's are (SmokeOp), and a line is told as for \smoke (SmokeLine), its colour being the
// line's \1c and its opacity \1a with the line's fade.

// draws a line's ink onto the frame (32 bits a pixel, the top byte transparency as the subtitles draw), as it is at
// L.time; returns the box it touched
RECT InkDraw(void* bits, int pitch, int fw, int fh, const SmokeLine& L);
