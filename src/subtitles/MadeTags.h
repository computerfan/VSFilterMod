#pragma once

// Tags made by the script (section 16 of the vmoe ASS document): a tag's formulas are read here, turned into a list of
// operations on runs of pixels, and run. What a script can ask for is limited by counts, never by time, and no formula
// can fail while it runs, read outside a picture or reach anything but its own values. Points, which a tag's own code
// moves (MadeCode.h), are drawn into pictures for the formulas here.
//
// This file and MadeTags.cpp know nothing of the rest of the filter, so that they can be tested by themselves.

#include <stddef.h>
#include <map>
#include <memory>
#include <string>
#include <vector>
#include "KeyedHash.h"
#include "NativeBackend.h"

// The GPU can work the formulas out: in a browser (../libass-vmod/gpu/WebGrid.h) and on a PC (FormulaClient.h)
#if defined(__EMSCRIPTEN__) && defined(VMOD_ACCEL)
#define VMOD_WEB_GRID
#define MADE_GRID
#elif VSFM_NATIVE_GPU
#define MADE_NATIVE_GRID
#define MADE_GRID
#endif

// (the DirectX headers leave another packing set for what comes after them)
#pragma pack(push, 8)
namespace vsfm
{
namespace made
{
    // lets go of the simulations that are kept from frame to frame: the next frame makes them again
    void Forget();

    // the limits (16.8)
    const int kMostSteps = 4000;          // of a pixel in a pass
    const int kMostNodes = 200000;        // names, numbers and steps of a pass with every turn of sum() written out
    const int kMostParams = 16;
    const int kMostPasses = 12;
    const int kMostTurns = 256;           // of one sum()
    const int kMostDepth = 100;           // brackets within brackets
    const int kMostTags = 64;             // in a script
    const size_t kMostCode = 256 * 1024;  // in a script, characters
    const int kMostUses = 8;              // made tags on one word
    const float kMostNumber = 1e30f;
    const float kMostEased = 100;         // what a curve gives, either way
    const size_t kMostInline = 2000;      // a formula written in a line, characters
    const double kMostPixels = 8388608;   // of a pass; beyond that its pixels are made twice as wide until it fits
    const int kMostCells = 524288;        // of a sim; beyond that the cells of all of the tag's sims are made twice as wide
    const int kMostTimes = 1800;          // after so many a sim stays as it is
    const double kMostGlyphs = 67108864;  // pixels of a word that body() and edge() can read; in a bigger one they give 0

    const double kMostDots = 67108864;    // pixels under the points of a picture, where those are twice as wide too

    const int kRun = 128;                 // pixels worked on at a time

    // a picture that formulas read: floats, or a frame of 32-bit pixels
    struct Picture
    {
        const float* plane[4];     // a channel each; NULL: a frame
        const unsigned int* frame; // 0xXXRRGGBB
        ptrdiff_t pitch;           // from a row to the next, in floats or pixels
        int loX, hiX, loY, hiY;    // the first and last column and row that may be read. A picture that is 0 outside has
                                   // one more on each side, which holds 0
        float x0, y0;              // where the middle of pixel (0, 0) is, script pixels
        float sx, sy;              // its pixels in a script pixel
#if defined(__EMSCRIPTEN__) && defined(VMOD_ACCEL)
        // Conservative half-open bounds in plane coordinates. A negative
        // right edge means the producer cannot guarantee a zero exterior.
        int content[4] = {0, 0, -1, -1};
        // A point plane can store a subrectangle. Retain the full grid for
        // coordinate arithmetic. Subtract the origin only after snapping.
        int originX = 0, originY = 0, gridW = 0, gridH = 0;
#endif
        Picture() : frame(NULL), pitch(0), loX(0), hiX(0), loY(0), hiY(0), x0(0), y0(0), sx(1), sy(1)
        {
            for(int k = 0; k < 4; k++) plane[k] = NULL;
        }
    };

    // the values that are given to every formula, in this order, and then the tag's parameters, four floats each
    // (gFace: the nine numbers of the way from bx and by to the place on the letters, a row for lx, ly and what both are
    // divided by; then lw and lh)
    // From gK on: what the line says itself (Facts, Look). gColour: c1 to c4, four numbers each
    enum Given { gX, gY, gBx, gBy, gW, gH, gPx, gT, gNow, gDur, gDt, gWidth, gHeight, gFace, gLw = gFace + 9, gLh,
                 gK, gKt, gKdur, gKx, gLine, gWord, gFade, gPosX, gPosY, gFs, gBord, gShad, gColour, gCount = gColour + 16 };
    // the pictures: these, then the tag's passes
    enum Pictures { pBody, pEdge, pVideo, pPasses, pSdf = pPasses + kMostPasses, kPictures };

    // the blend modes a layer may name
    extern const char* const kBlends[];

    struct Ins;
    typedef void (*Kernel)(const Ins& i, float* m, const Picture* pics, int n);

    // one operation on a run of pixels. Where values lie is counted in cells of eight floats: a number that is the same
    // for the whole run has one cell, one that is not has kRun / 8
    struct Ins
    {
        Kernel fn;
        unsigned a, b, c;
        int d, d1, d2, d3;   // reading a picture gives up to four; -1: not wanted
        float imm;
        int aux;
    };

    // a pass's formulas, ready to run
    class Program
    {
    public:
        // numbers that hold for the whole picture: once before the rows. m: Cells() * 8 floats, 32-byte aligned
        void Start(float* m, const float* given, const float* params, const Picture* pics) const;
        // n <= kRun pixels of a row, from x on, dx apart; in: the paint so far, or NULL. The four results are kept
        // between -1e30 and 1e30
        void Run(float* m, const Picture* pics, float x, float dx, float y, float boxX, float boxY, int n,
                 const float* const in[4], float* const out[4]) const;

        size_t Cells() const { return cells; }
        size_t Operations() const { return pixel.size(); }
        bool Uses(int picture) const { return Channels(picture) != 0; }
        bool OnLetters() const;
        bool OnWord() const { return cellOf[gBx] >= 0 || cellOf[gBy] >= 0; }
        // which channels of a picture are read, a bit each
        int Channels(int picture) const { return picture < kPictures ? reads[picture] : 0; }
        // what it asks of the line: kLine, its Facts and Look; kEdge, where its words are too (kx)
        int Asks() const;
        int steps;           // as counted for the limit
        bool opaque;         // an opaque paint stays opaque
        // A recognised four-neighbour pressure update, if any. The dependencies
        // retain the same pass and channel indices as the ordinary reads.
        struct Jacobi { int field, rhs, gate; float threshold; };
        Jacobi jacobi = {-1, -1, -1, 0};
#ifdef MADE_GRID
        // Scalar operations on a grid. Whole-picture values still come
        // from Start(), including the original parameter and time rules.
        std::vector<int> gridCode, gridConstants;
#endif
#ifdef VMOD_WEB_GRID
        unsigned zeroMask = 0; // output channels that vanish outside direct picture reads
#endif
#ifdef MADE_NATIVE_GRID
        vsfm::Key128 gridKey = {}; // of gridCode
        double gridWork = 0;       // operations of a pixel, about: an octave of noise counts as 64
        unsigned gridStill = 0;    // the pictures that it reads at one place for all pixels, a bit each: the processor does that
#endif

    private:
        friend class Compiler;
        std::vector<Ins> whole, row, pixel;
        std::vector<std::pair<unsigned, float> > numbers; // plain numbers and the cells they are put in
        std::vector<std::pair<unsigned, int> > given;     // given values and parameters (from gCount on): cell, index
        int cellOf[gCount];  // x, y, bx, by: their cell, or -1
        int inCell[4], outCell[4];
        bool outRun[4];      // whether the result has a value for each pixel
        size_t cells;
        unsigned char reads[kPictures];
    };

    struct Param
    {
        std::string name;
        bool colour, fixed;
        float def[4];
        float lo, hi;
    };

    struct Pass
    {
        std::string name;
        int part;            // 1 to 16: its pixels are this many of the frame's wide, a sim's cells this many script pixels
        bool sim;
        bool points;         // drawn from what the tag's code gives; its cells are this many script pixels
        bool stateless;      // ... which is asked for each frame's time alone, and goes in no steps
        int every, repeat;
        Pass() : part(1), sim(false), points(false), stateless(false), every(0), repeat(1) {}
    };

    struct Ast;
    class Module;

    class NativeLayer;
    // a tag that the script declares
    class Tag
    {
    public:
        enum On { None, Fill, Behind, Over, Shape, Curve };

        std::string name;
        On on;
        int fill;            // 0: the body, 2: the border, 3: the shadow
        std::string blend;   // of a layer: one of kBlends
        std::vector<Param> params;
        std::vector<Pass> passes;
        int samples;         // the places in each pixel where the last formulas are asked: 1, 4, 8 or 16
        bool logic;
        const NativeLayer* native = nullptr; // optional built-in, never supplied by the script

        // the formulas of pass i, or of the last one (i = passes.size()); NULL where the tag has a mistake
        const Program* Code(size_t i) const;
        // how far a layer draws beyond the word's box, script pixels
        float Reach(const float* params) const;
        // of a curve (on curve): how far a \t has brought its values, 0 for not at all and 1 for all the way, when p
        // of its time has gone, 0 to 1. span: the \t's length, t: the line's time, now: the script's, dur: the line's
        // length, ms. Kept within kMostEased either way
        // part: of a fade behind which the curve stands, 1 its way in and 2 its way out; 0 anywhere else
        double Eased(const float* params, double p, double span, double t, double now, double dur, int part = 0) const;
        // of a curve behind a move: whether its formulas set the place (x, y, or z) and not how far the move has come
        bool Places() const;
        // ... and the place then. place: x and y, script pixels, and z, as \z counts, as the move has them at p going
        // evenly; they come back as the formulas leave them. ends: the move's first and last place, x1 y1 x2 y2
        bool Placed(const float* params, double p, double span, double t, double now, double dur, double* place,
                    const double* ends) const;
        // whether one of its passes goes on from step to step: a sim or points
        bool Sims() const;
        // whether its formulas ask for the place on the letters (lx, ly, lw, lh)
        bool OnLetters() const { return !native && Error().empty() && letters; }
        // what they ask of the line (Program::Asks)
        enum { kLine = 1, kEdge = 2 };
        int Asks() const { return !native && Error().empty() ? asks : 0; }
#ifdef MADE_NATIVE_GRID
        // about how many operations each pixel of a picture takes, or each cell in a step of its sims. 0: they are not
        // for the GPU; why: what is in the way
        double Work(bool steps, std::string* why = NULL) const;
        // the pictures that the GPU makes itself then, a bit each: the processor has none of these
        unsigned There(bool steps) const;
#endif
        // whether they ask for the place in the word (bx, by, and so lx and ly too): what they paint goes along with it
        bool OnWord() const { return native || (Error().empty() && pinned); }
        const std::shared_ptr<const Module>& Points() const { return points; }
        // its code as a number: the same for the same code, and kept apart from other code by a key that changes from
        // process to process
        unsigned long long Id() const { return id.lo; }
        vsfm::Key128 Key() const { return id; }
        // what is wrong with the tag; empty: nothing
        const std::string& Error() const;
        // whether its formulas read a picture (Pictures), in the last ones or in a pass
        bool Reads(int picture) const;
        // what drawing it for another frame than the one at hand has shown of it (Scene::late), kept from then on
        enum { kTints = 1,   // it leaves more of one colour of the video than of another
               kTurns = 2 }; // more light in the video gives less in what it makes of it
        int OnFilm() const { return shown; }
        void NoteOnFilm(int what) const { shown = shown | what; }

    private:
        friend class Library;
        friend class NativeLayer;
        Tag() : on(None), fill(0), blend("normal"), samples(1), logic(false), declared(false), own(false), lock(NULL), done(false), asks(0), letters(false), pinned(false), places(false), shown(0), id() {}
        void Read();
        void Declare(const std::string& s);

        std::string decl, reachText, module; // its code, base64
        bool declared;
        bool own;            // the filter's: a formula written in a line, \~vmoe~curve(...)
        std::map<std::string, std::vector<std::string> > lines; // by the pass's name; "" for the last
        mutable void* lock;  // an SRWLOCK (<mutex> does not go with the project's stdint.h)
        mutable bool done;
        mutable int asks;
        mutable bool letters, pinned;
        mutable bool places; // of a curve: its formulas set x, y or z
        mutable volatile int shown;
        bool RunCurve(const float* params, double p, double span, double t, double now, double dur, int part,
                      const double* in, float* o) const;
        mutable std::string error;
        mutable vsfm::Key128 id;
        mutable std::vector<std::shared_ptr<Program> > code;
        mutable std::shared_ptr<Program> reach;
        std::shared_ptr<const Module> points;
    };

    // the tags of a script
    class Library
    {
    public:
        Library() : size(0), modules(0) {}
        // a line "vmoe KIND NAME [PASS]: TEXT" of the script; key is what stands before the colon. False: not one
        bool Add(const std::string& key, const std::string& text);
        const Tag* Find(const std::string& name) const;
        // the same, to keep
        std::shared_ptr<const Tag> Share(const std::string& name) const;
        // a curve from a formula written in a line, \~vmoe~curve(...): what "out" gets, or formulas of which one sets
        // it. No script's: whoever asks keeps it. None: empty or too long
        static std::shared_ptr<const Tag> Inline(const std::string& formula);
        bool Empty() const { return tags.empty(); }
        // every tag with a mistake, "name: reason"
        std::vector<std::string> Errors() const;

    private:
        std::map<std::string, std::shared_ptr<Tag> > tags;
        size_t size, modules;
    };

    // a tag as a word has it
    // values given to a tag, at once or by \t: a sim goes through the line's time from its start
    struct Change
    {
        bool anim;
        int t1, t2;           // as \t has them; 0 and 0: the whole line
        double accel;
        std::shared_ptr<const Tag> curve;       // the curve the \t goes by, in place of accel; none: by accel
        std::vector<float> curveValue;          // ... its values, four each
        std::vector<std::pair<int, float> > to; // places in Use::value
        Change() : anim(false), t1(0), t2(0), accel(1) {}
        bool operator==(const Change& c) const
        {
            return anim == c.anim && t1 == c.t1 && t2 == c.t2 && accel == c.accel && to == c.to
                   && (curve ? curve->Id() : 0) == (c.curve ? c.curve->Id() : 0) && curveValue == c.curveValue;
        }
    };
    struct Use
    {
        const Tag* tag;
        float value[kMostParams * 4];
        float light[kMostParams] = {}; // of a built-in layer's colours: the light one names, times SDR white; 0: none
        std::vector<Change> changes; // of a tag with sims
        bool operator==(const Use& u) const;
    };
    // the values the tag starts with
    void Defaults(const Tag& tag, Use& u);
    // brings a parameter into its range
    void Bound(const Param& p, float* v);

    // The way a tag takes a line (\pos, \move, \mover, \moves3, \moves4), the point it turns about (\org) or its vector
    // clip (\movevc). At says where that has it at a time; nothing else works it out
    struct Move
    {
        enum Kind { Straight, Round, Spline3, Spline4 }; // Effect::param[0] of the line's move

        bool moving;                      // false: there is no way, and At says 0, 0
        int x1, y1, x2, y2, t1, t2;       // whole numbers, as many in a pixel of the frame as the tag counts; ms
        std::shared_ptr<const Tag> curve; // the curve behind the tag: how it goes (none: evenly)
        std::vector<float> curveValue;    // ... its values
        double start, dur;                // the line's start in the script's time and its length, ms, for the curve
        double ux, uy;                    // of those whole numbers, how many in a script pixel, across and down
        Kind kind;
        int x3, y3, x4, y4;               // of a spline its other points; Round: the angles and the radii at both ends
        double depth;                     // the card's depth as \z counts it, for a curve that lays its way (0: none)

        // deeper: how much deeper such a curve has the card then; it stays as it was where there is none
        void At(double t, int& x, int& y, double* deeper = NULL) const;

    private:
        void Along(double f, double& x, double& y) const; // the place when f of the way is done, not cut to whole numbers
    };
    // where and when a word is drawn
    // What a line says by its own tags, for the names from k to word in a formula. Its words in their order, those of
    // spaces alone left out
    struct Facts
    {
        struct Part { int start, end, type; double left, right; }; // \k: ms from the line's start, and its kind (1: \kf);
                                                                    // the word's place on the frame, pixels
        std::vector<Part> parts;
        int line;                     // its number in the script
        float fade;                   // what \fad leaves of it, 0 to 1
        double posX, posY;            // where it stands, script pixels
    };
    // ... and a word's style
    struct Look
    {
        float colour[4][4];           // red, green, blue and opacity of the four colours, 0 to 1
        float fs, bord, shad;
        int part;                     // which one of the line's words
    };
    struct Scene
    {
        double sx, sy;                // the frame's pixels in a script pixel
        int width, height;            // PlayRes
        int frameW, frameH;           // the frame, pixels
        float t, now, dur;            // ms
        const unsigned int* video;    // the frame as it was before the line, or NULL
        ptrdiff_t videoPitch;         // pixels
        int videoW, videoH;
        Move move;
        // The drawing is for another frame than the one the video is known of: a tag that reads the video is asked over
        // a black and over a white one, which tells how much it leaves of a pixel under it and what it adds there
        bool late;
        std::shared_ptr<const Facts> facts; // NULL: no tag asks for them
        // the same scene over a video of one colour (it keeps no copy of it)
        Scene Over(const unsigned int& colour) const;
    };
    // a part of the glyphs for the sims: its place is the one at the line's start, and the same in every frame
    struct Piece
    {
        const unsigned char* cover;   // as in Word
        ptrdiff_t pitch;
        int w, h, x8, y8;             // pixels; eighths of a pixel
    };
    struct Word
    {
        const unsigned char* cover;   // two bytes a pixel, 0 to 255: the body, and body and border
        ptrdiff_t pitch;              // bytes
        int x, y, w, h;               // where they lie on the frame, pixels
        double left, top, across, down; // the box around the outline, which bx, by, w and h go by, pixels
        const Piece* pieces;          // for sims; NULL: the cover above is the only one
        int npieces;
        // the way from the frame to the glyphs before they were scaled and turned (Rasterizer::FrameFace), pixels
        // there, and the size of their box; false: not known
        bool letters;
        double face[9], faceSize[2];
        // Optional screen-space glyph boxes after actual line breaking.
        struct LineBox { double bounds[4]; };
        const LineBox* lines;
        size_t nlines;
        // A line that is turned (\frz, \frx, \fry, \3d): the way from the frame into the plane of its letters, where
        // they are as if they were not turned, and back, pixels both; the boxes of the lines and the one around them
        // are given there. NULL: it is not turned. seen: false where the plane is seen from its edge
        struct Plane { bool seen; double to[9], from[9], box[4]; };
        const Plane* plane;
        const Look* look; // NULL: no tag asks for it. Of a layer: that of the line's first word
        bool whole;       // it is the whole line: k and the like are those of the syllable that is being sung
    };

    // on fill: changes w * h colours (0xAARRGGBB, not multiplied) from (x, y) of the frame on, by one tag. Those that the
    // word does not cover may stay as they are
    void PaintFill(const Use& u, const Scene& s, const Word& word, int x, int y, int w, int h, unsigned int* colours,
                   ptrdiff_t pitch);
    // the same for colours of 16 bits: red, green, blue and opacity, 65535 the most, pitch of them to a row. All of them
    // are changed, as a soft edge goes on where the word's cover has less than half a level
    void PaintFill(const Use& u, const Scene& s, const Word& word, int x, int y, int w, int h, unsigned short* colours,
                   ptrdiff_t pitch);

    // a layer: how far on the frame it may draw, pixels: left, top, right, bottom (they may lie outside the frame)
    void LayerArea(const Use& u, const Scene& s, const Word& word, int box[4]);
#if defined(__EMSCRIPTEN__) && defined(VMOD_ACCEL)
    // A simple layer may be composited into its destination on the device.
    struct WebTarget
    {
        unsigned int* pixels;
        unsigned pitch;
        float opacity;
        const float (*dither)[4];
    };
#endif
#ifdef MADE_NATIVE_GRID
    // the picture that a layer goes onto, where nothing else has a say in it. w * h pixels
    struct Under
    {
        const unsigned int* bits;
        ptrdiff_t pitch;              // pixels
        float opacity, light;
        int mix;                      // 0: over it, 1: added, 2: screened
        int clip[4];                  // left, top, right, bottom: only there
        const float (*dither)[4];     // of the first pixel's row and column on
    };
#endif
    // Takes straight red, green, blue and opacity, up to kRun pixels at a time.
    // PaintLayer may deliver different rows in parallel. Runs within a
    // single row must not overlap in time (CSRI saves one span per row).
    class Rows
    {
    public:
        virtual void Run(int x, int y, int n, const float* const colour[4]) = 0;
#ifdef MADE_NATIVE_GRID
        // Whether the GPU can put the pixels onto the picture too, and what it takes to know for that
        virtual bool Plain(int, int, int, int, Under&) { return false; }
        // Then this is where they lie when they are drawn
        virtual unsigned int* Row(int, int) { return nullptr; }
#endif
#if defined(__EMSCRIPTEN__) && defined(VMOD_ACCEL)
        virtual bool Target(int, int, int, int, WebTarget&) { return false; }
        // Optional direct output for a scalar field with a one-pixel border.
        virtual float* Field(int, int, int, int) { return nullptr; }
        virtual void Blank(int x, int y, int n)
        {
            static const float zero[kRun] = {};
            const float* const c[] = {zero, zero, zero, zero};
            for(int i = 0; i < n; i += kRun) Run(x + i, y, n - i < kRun ? n - i : kRun, c);
        }
#endif
    protected:
        ~Rows() {}
    };

    // Built-in layers use the same line coverage, clip, named mask, timing,
    // group blend and HDR pass as made tags. Only the source of the rows differs.
    class NativeLayer
    {
    public:
        Tag tag;
        NativeLayer(const char* name, Tag::On order)
        {
            tag.name = name;
            tag.on = order;
            tag.native = this;
            tag.done = true;
        }
        NativeLayer(const NativeLayer&) = delete;
        NativeLayer& operator=(const NativeLayer&) = delete;
        virtual void Area(const Use&, const Scene&, const Word&, int box[4]) const = 0;
        virtual bool BoxesOnly() const { return false; }
        virtual bool Paint(const Use&, const Scene&, const Word&, int x, int y, int w, int h, Rows&) const = 0;
    protected:
        ~NativeLayer() {}
    };
    // the layer's pixels from (x, y) of the frame on. False: nothing was drawn, as the tag's code has failed
    bool PaintLayer(const Use& u, const Scene& s, const Word& word, int x, int y, int w, int h, Rows& to);

    // on shape: the outline where a field passes a half, from the values at the middles of w * h pixels, the first at
    // (x, y) of the frame, a pixel of nothing all round them included. 64ths of a pixel; first: where each closed line
    // begins
    void Trace(const float* field, int x, int y, int w, int h, std::vector<std::pair<int, int> >& points, std::vector<char>& first);

    // for the tests: how the operations run. 0: the best the processor has, 1: SSE2
    void SetPlain(int plain);
}
}
#pragma pack(pop)
