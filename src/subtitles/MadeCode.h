#pragma once

// Points moved by a script's own code (section 16 of the vmoe ASS document): a WebAssembly module that a tag brings
// along moves particles, and the filter draws them. A module reaches nothing but its own memory: it cannot import
// anything, only plain instructions are let through, and what it does in a step is limited by count. On x64 it is
// compiled when the script is opened. Web builds may compile the same metered bytecode in the host engine.
// The interpreter remains available on all platforms.
//
// This file and MadeCode.cpp know nothing of the rest of the filter.

#include <stddef.h>
#include <memory>
#include <string>
#include <vector>

#pragma pack(push, 8)
namespace vsfm
{
namespace made
{
    // the limits
    const size_t kMostModules = 16 << 20;     // in a script, characters: with the data that the programs carry
    const size_t kMostInstructions = 1 << 20; // of a program, bytes: its functions, without its data
    const int kMostPages = 256;               // of a module's memory, 64 KB each
    const long long kMostWork = 500000000;    // of a step: instructions, the slow ones more than once
    const long long kMostLine = 50000000000;  // of all steps of a line
    const int kMostPoints = 65536;

    const int kPoint = 8;    // floats of a point: x, y, radius, 0, and its four values
    // what the filter tells the module: these floats, and then how much the letters cover each cell, the body first and
    // then the body with its border
    enum Told
    {
        tVersion, tCols, tRows, tCell,        // 1; the cells and their width, script pixels
        tX0, tY0,                             // the middle of the first cell where the line starts
        tWidth, tHeight, tW, tH,              // PlayRes; the word's box
        tDt, tDur,                            // a step, seconds; the line, ms
        tLeft, tTop, tRight, tBottom,         // where points are drawn
        tT, tNow, tBoxX, tBoxY, tGoneX, tGoneY, // of the step: the times, the box's corner, how far the word has gone
        tValues = 32,                         // the tag's values, four floats each
        tCount = 96
    };

    class Module
    {
    public:
        // from its text, base64. NULL: why says what is wrong with it
        static std::shared_ptr<const Module> Read(const std::string& text, std::string& why);
        ~Module();
        bool Compiled() const { return compiled; }

    private:
        friend class Mover;
        Module() : module(NULL), compiled(false), work(0) {}
        Module(const Module&);
        void operator=(const Module&);
        std::vector<unsigned char> bytes; // as it was let through; WAMR reads on in it
        void* module;
        bool compiled;
        unsigned work;                    // where in the globals the count is kept
    };

    // for the tests: modules that are read from now on are interpreted
    void SetInterpreted(bool all);

    // a module at work on one word
    class Mover
    {
    public:
        // all that a module has made, after one of its steps
        struct State
        {
            std::vector<unsigned> pages;     // those of 4 KB that hold anything
            std::vector<unsigned char> data, globals;
            int points;
            unsigned at;
            size_t Bytes() const { return pages.size() * 4 + data.size() + globals.size(); }
        };

        Mover(const std::shared_ptr<const Module>& m);
        ~Mover();
        // room for tCount + 2 * cols * rows floats in its memory; NULL: it has none for so many cells. most: the work
        // it may do to find it
        float* Cells(int cols, int rows, long long most = kMostWork);
        // the work that the last call had left
        long long Left() const;
        // false: it has failed, and Error() says how
        bool Step(int n);
        // the points after the last step, kPoint floats each
        void Points(std::vector<float>& to) const;
        // how many, and where they are, until the next step. NULL: ask for them with Points()
        size_t Count() const { return (size_t)count; }
        const float* Here() const
        {
#ifdef __EMSCRIPTEN__
            if(browser) return NULL;
#endif
            return (const float*)(memory + at);
        }
        const unsigned char* Memory() const { return memory; } // for the tests
        void Save(State& to) const;
        void Load(const State& from);
        size_t Bytes() const {
#ifdef __EMSCRIPTEN__
            return size + inputSize;
#else
            return size;
#endif
        }
        const std::string& Error() const { return error; }
        long long Spent() const { return spent; } // by the last step

    private:
        Mover(const Mover&);
        void operator=(const Mover&);
        bool Call(int which, unsigned* v, int n, long long most);
        std::shared_ptr<const Module> code;
        void* inst;
        void* calls[3];
        unsigned char* memory;
        unsigned char* globals;
        unsigned size, globalSize, at;
#ifdef __EMSCRIPTEN__
        // The host module has its own memory. Only the header and initial
        // glyph coverage are written by the renderer.
        bool browser = false;
        unsigned inputAt = 0, inputSize = 0;
        long long left = 0;
        std::unique_ptr<float[]> input;
#endif
        int count;
        long long spent;
        long long Work() const;
        std::string error;
    };
}
}
#pragma pack(pop)
