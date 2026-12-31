#pragma once
#include "NativeBackend.h"
#if VSFM_NATIVE_GPU
#include "MadeTags.h"
#include "FormulaProtocol.h"
#include <algorithm>
#include <cstring>
#include <map>
#include <set>
#include <vector>

// The formulas of a script's own tags on the GPU. What the GPU makes is the same, bit for bit, as what the processor
// makes. Each kind of work, a tag on an area of about one size, is done by both at first: the results are compared, and
// from then on whichever is faster does it.
namespace vsfm {
namespace gpu {

struct FormulaClient;
// Of one script
struct FormulaHost
{
    FormulaClient* client = nullptr;
    bool allowed = false;     // by the setting of the script's host
    bool disabled = false;
    volatile long taken = 0;  // the words of a line are drawn by several threads: one of them has the GPU at a time
    class FormulaBatch* now = nullptr; // it does this with it
    unsigned long thread = 0;
    volatile double work = 0; // of formulas in this frame, while there is no session yet
    void Allow(bool on);      // the setting was changed: begins anew, after a failure too
    void Tidy();              // for every frame
    void Tell(const made::Tag& tag, bool steps); // the trace: why this one stays with the processor
    void Drop();              // it failed: the processor draws from here on
    std::set<std::pair<Key128, bool> > told;
    ~FormulaHost();
    FormulaHost() = default;
    FormulaHost(const FormulaHost&) = delete;
    FormulaHost& operator=(const FormulaHost&) = delete;
};
FormulaHost* CurrentFormulaHost();

// All that is worked out for one layer, one fill or some steps of a sim, in one submission: a pass of a tag stays on
// the device, where the next one reads it. For it to be drawn, first Need() for every program, then Go(). From there on
// the calls are added, and Run() does them. Where one of these gives false, the processor draws.
class FormulaBatch
{
public:
    enum What { Layer, Picture, Fill, Fine, Steps };

    // pixels: how many. frame: those of the whole video. dots: about how many operations it takes to draw the tag's particles
    FormulaBatch(const made::Tag& tag, What what, double pixels, double frame, double dots = 0);
    ~FormulaBatch();
    FormulaBatch(const FormulaBatch&) = delete;
    FormulaBatch& operator=(const FormulaBatch&) = delete;
    bool Open() const { return open; }

    void Need(const made::Program& p, unsigned mask);
    bool Go();

    // planes of floats that are known by the address of their first pixel on the processor. size: with the rim around
    // them, pad: from the start to that first pixel. Without upload they are 0
    uint32_t Plane(const float* first, size_t pad, size_t size, bool upload);
    void Bind(const float* first, size_t pitch, size_t size, bool upload) { Plane(first, pitch + 1, size, upload); }

    // A pass: its results go into planes with a pixel of nothing around them. x, y: the script's place of a column, asked
    // for at each run of kRun pixels, and of a row
    template<class X, class Y>
    void Add(const made::Program& p, const float* whole, const made::Picture* pics, int w, int h, float dx, float boxX, float boxY,
             X x, Y y, const float* const out[4])
    {
        unsigned mask = 0;
        for(int c = 0; c < 4; ++c) mask |= out[c] ? 1u << c : 0;
        uint32_t to[4] = {};
        const size_t pitch = (size_t)w + 2;
        for(int c = 0; c < 4; ++c) if(out[c] && held.erase(out[c])) known.erase(out[c]);
        for(int c = 0; c < 4; ++c) if(out[c]) to[c] = Plane(out[c], pitch + 1, pitch * (h + 2), false);
        uint32_t* const q = Call(p, mask, whole, pics, w, h, dx, boxX, boxY, 1);
        if(!q) return;
        memcpy(q + formulas::Out, to, sizeof to);
        q[formulas::Pitch] = (uint32_t)pitch;
        Origins(q, w, h, 1, [&](int k, int) { return x(k); }, [&](int r, int) { return y(r); });
    }

    // The last formulas: the results themselves, one after another of those in mask, w * h each
    template<class X, class Y>
    void Last(const made::Program& p, unsigned mask, const float* whole, const made::Picture* pics, int w, int h, float dx, float boxX, float boxY,
              int samples, X x, Y y)
    {
        const size_t size = (size_t)w * h;
        uint32_t to[4] = {};
        for(int c = 0; c < 4; ++c) if(mask >> c & 1) to[c] = Room(size);
        uint32_t* const q = Call(p, mask, whole, pics, w, h, dx, boxX, boxY, samples);
        if(!q) return;
        memcpy(q + formulas::Out, to, sizeof to);
        q[formulas::Pitch] = (uint32_t)w;
        Origins(q, w, h, samples, x, y);
        for(int c = 0; c < 4; ++c) if(mask >> c & 1) Back(to[c], size);
    }
    // ... onto a picture
    template<class X, class Y>
    void Last(const made::Program& p, const made::Under& under, const float* whole, const made::Picture* pics, int w, int h, float dx,
              float boxX, float boxY, int samples, X x, Y y)
    {
        const uint32_t to = Pixels(under.bits, under.pitch * 4, (size_t)w * 4, h);
        uint32_t* const q = Call(p, 15, whole, pics, w, h, dx, boxX, boxY, samples);
        if(!q) return;
        q[formulas::Into] = formulas::ToPicture;
        q[formulas::Own] = to;
        q[formulas::Pitch] = (uint32_t)w;
        q[formulas::Blend] = (uint32_t)under.mix;
        memcpy(q + formulas::Opacity, &under.opacity, 4);
        memcpy(q + formulas::Light, &under.light, 4);
        memcpy(q + formulas::Clip, under.clip, 16);
        memcpy(q + formulas::Dither, under.dither, 64);
        Origins(q, w, h, samples, x, y);
        Back(to, (size_t)w * h);
    }
    // ... in place of colours of eight or sixteen bits, bytes of them to a pixel; pitch in bytes
    template<class X, class Y>
    void Last(const made::Program& p, const void* colours, ptrdiff_t pitch, int bytes, const float* whole, const made::Picture* pics, int w, int h,
              float dx, float boxX, float boxY, int samples, X x, Y y)
    {
        const uint32_t to = Pixels(colours, pitch, (size_t)w * bytes, h);
        uint32_t* const q = Call(p, 15, whole, pics, w, h, dx, boxX, boxY, samples);
        if(!q) return;
        q[formulas::Into] = bytes == 8 ? formulas::ToFine : formulas::ToColours;
        q[formulas::Own] = to;
        q[formulas::Pitch] = (uint32_t)w;
        Origins(q, w, h, samples, x, y);
        Back(to, (size_t)w * h * bytes / 4);
    }

    // The dots of particles, onto planes with a pixel of nothing around them. columns and rows of a dot: up to 65535
    void Dots(int w, int h, const float* const out[4]);
    std::vector<formulas::Dot>& DotList(size_t room); // empty, for the dots that Dots() draws

    // The plane that is known by this address now comes back too: Result() counts them in this order. A later pass that
    // writes there gets another place on the device
    void Copy(const float* first, size_t pitch, size_t size);

    // true: the results are there, and are to be used; Done() after that. Or Checking() says that they are there to be
    // compared with what the processor makes now; Checked() after that
    bool Run();
    // ticks that are no part of the comparison
    void Skip(int64_t ticks) { start += ticks; }
    bool Checking() const { return checking; }
    // the processor does this one alone, and its time is taken until the batch ends: of all the steps of a sim
    bool Timing() const { return timing; }
    const uint32_t* Result(size_t k) const;
    size_t Words(size_t k) const { return backs[k].second; }
    // whether they are the same as numbers: what is too small for all its digits is 0 there, and there is one 0
    bool Same(size_t k, const float* made, size_t from, size_t n) const;
    void Done();
    void Checked(bool same);

private:
    FormulaHost* host = nullptr;
    FormulaClient* client = nullptr;
    struct FormulaKind* kind = nullptr;
    FormulaBatch* outer = nullptr; // a layer that has not begun yet: its sims go first
    bool open = false, checking = false, ready = false, timing = false;
    int64_t start = 0, device = 0;
    double pixels;
    uint32_t planes = 1, data = 0, params = 0, calls = 0, ups = 0; // plane 0 stands for a picture that is not there
    std::map<const void*, uint32_t> known;
    std::set<const void*> held; // that come back
    std::vector<std::pair<const made::Program*, unsigned> > need;
    std::vector<std::pair<uint32_t, size_t> > backs;

    void Stop() { open = false; }
    void Large(); // it does not fit
    uint32_t Room(size_t words);
    uint32_t Pixels(const void* from, ptrdiff_t pitch, size_t bytes, int rows); // rows of pixels, one right after another then
    void Back(uint32_t plane, size_t words);
    uint32_t* Call(const made::Program& p, unsigned mask, const float* whole, const made::Picture* pics, int w, int h,
                   float dx, float boxX, float boxY, int samples);
    uint32_t* More(size_t words); // of params
    // the places are worked out here, as the processor does it: each run of pixels begins at a place of its own
    template<class X, class Y>
    void Origins(uint32_t* q, int w, int h, int samples, X x, Y y)
    {
        const int runs = (w + made::kRun - 1) / made::kRun;
        const uint32_t at = params;
        uint32_t* to = More((size_t)samples * (runs + h));
        if(!to) return;
        q[formulas::Origins] = at - (uint32_t)(q - Params());
        auto put = [&](float v) { memcpy(to++, &v, 4); };
        for(int n = 0; n < samples; ++n) for(int k = 0; k < runs; ++k) put(x(k * made::kRun, n));
        for(int n = 0; n < samples; ++n) for(int r = 0; r < h; ++r) put(y(r, n));
    }
    uint32_t* Params() const;
};

}
}
#endif
