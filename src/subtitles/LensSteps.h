#pragma once
#include <vector>

// The lens blur of \dof as a list of steps, for one that does them elsewhere (tools/canvas/lens.comp): what LensPlane in
// Rasterizer.cpp makes of a picture of w x h floats. One or two parts are worked out on their own and added up
struct LensSteps
{
    // A new row or column is made of `taps` old ones from its first one on, each times its weight. Where there is none, the
    // one at that end counts
    struct Scale
    {
        int taps;
        std::vector<int> from;
        std::vector<float> weights; // taps of them for each new one
        Scale() : taps(0) {}
    };
    struct Part
    {
        int w, h, reach;            // of the picture it works on, and of the iris there, rows and columns to either side
        bool even;                  // the iris lets through as much everywhere, or falls off
        bool scaled;                // it works on a smaller picture: smaller[] makes that, larger[] goes back
        float share;                // times this
        Scale smaller[2], larger[2]; // across, down
        std::vector<int> first, last; // even: for each row the pixels its span begins and ends in (last < first: none),
        std::vector<float> weights; // and how much of those two is covered. Or else all weights, row by row
    };
    std::vector<Part> parts;        // none: the picture stays as it is
};
