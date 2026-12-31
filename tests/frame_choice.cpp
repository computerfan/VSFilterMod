// Who draws the next frame (FrameChoice.h), with times made up here: no GPU is needed.
//     cl /O2 /EHsc /std:c++17 tests\frame_choice.cpp && frame_choice.exe
#include "../src/subtitles/FrameChoice.h"
#include <cstdio>
#include <functional>
#include <random>
using vsfm::gpu::FrameChoice;

static int wrong = 0;
static void Check(bool good, const char* what, double a = 0, double b = 0)
{
    printf("%s %s (%.4g, %.4g)\n", good ? "ok   " : "WRONG", what, a, b);
    wrong += !good;
}

struct Run
{
    int gpu = 0, frames = 0, late = 0; // late: of the GPU, in the second half
    double time = 0;
    bool asked = false;
};
// n frames of which each takes cpu(i) or gpu(i). start: frames from the first wish until the GPU is there. The first two on it
// are drawn by both
static Run Play(FrameChoice& c, int n, std::function<double(int)> cpu, std::function<double(int)> gpu, int start = 12)
{
    Run r;
    int until = -1, both = 0;
    for(int i = 0; i < n; ++i)
    {
        if(c.Wanted() && until < 0) until = i + start;
        r.asked = r.asked || c.Wanted();
        const bool ready = until >= 0 && i >= until && c.Wanted(), g = c.Next(ready);
        if(g && !ready) Check(false, "a GPU that is not ready gets no frame", i);
        const bool first = g && both < 2;
        both += first;
        const double ms = g ? gpu(i) + (first ? cpu(i) : 0) : cpu(i);
        c.Done(ms, !first);
        r.gpu += g;
        r.late += g && i >= n / 2;
        r.time += ms;
        ++r.frames;
    }
    return r;
}

int main()
{
    std::mt19937 random(5);
    auto noisy = [&](double ms, double by) { return [&random, ms, by](int) { return ms * std::uniform_real_distribution<double>(1 - by, 1 + by)(random); }; };
    { FrameChoice c; const Run r = Play(c, 3000, noisy(2, .5), noisy(1, .5)); Check(!r.asked && !r.gpu, "light frames never ask for the GPU", r.gpu); }
    { FrameChoice c; const Run r = Play(c, 3000, [](int i) { return i % 100 < 2 ? 40. : 2.; }, noisy(1, .1)); Check(!r.asked, "two heavy frames now and then do not either", r.gpu); }
    { FrameChoice c; const Run r = Play(c, 2000, noisy(50, .2), noisy(29, .2)); Check(r.late > 960, "a GPU that is faster draws nearly all", r.late, 1000); Check(r.time < 2000 * 30.5, "... and the time is about its own", r.time / 2000, 29); }
    { FrameChoice c; const Run r = Play(c, 3000, noisy(10, .1), noisy(14, .1)); Check(r.gpu <= 3 * 7 + 2, "a GPU that is slower gets few frames", r.gpu); Check(r.time < 3000 * 10.1, "... which cost under 1 %", r.time / 3000, 10); }
    { FrameChoice c; const Run r = Play(c, 3000, noisy(10, .03), noisy(9.6, .03)); Check(r.late < 30, "a gain of 4 % is none", r.late); }
    { FrameChoice c; const Run r = Play(c, 600, noisy(20, .1), noisy(8, .1), 1 << 30); Check(r.asked && !r.gpu, "where the GPU never gets ready the processor draws all", r.gpu); }
    {
        // a heavy scene, then one that the processor draws faster, then the heavy one again
        FrameChoice c;
        auto cpu = [](int i) { return i < 500 || i >= 1000 ? 40. : 8.; };
        auto gpu = [](int i) { return i < 500 || i >= 1000 ? 20. : 9.5; };
        const Run r = Play(c, 1500, cpu, gpu);
        double best = 0;
        for(int i = 0; i < 1500; ++i) best += (std::min)(cpu(i), gpu(i));
        Check(r.time < best * 1.06, "it follows the scenes, and loses little by it", r.time, best);
    }
    {
        // one that gets heavier bit by bit, and the GPU is better from the middle on
        FrameChoice c;
        auto cpu = [](int i) { return 4 + i * .02; };
        auto gpu = [](int i) { return 10 + i * .008; };
        const Run r = Play(c, 2000, cpu, gpu);
        double best = 0;
        for(int i = 0; i < 2000; ++i) best += (std::min)(cpu(i), gpu(i));
        Check(r.time < best * 1.1 && r.late > 800, "it finds the point where the GPU gets better", r.time / best, r.late);
    }
    { FrameChoice c; const Run r = Play(c, 1200, noisy(30, .1), [](int) { return .1; }); Check(r.gpu < 1200, "frames with nothing on them end nothing", r.gpu); }
    {
        // the GPU has frames in which it can draw nothing: they never count
        FrameChoice c;
        int g = 0;
        for(int i = 0; i < 1000; ++i) { const bool gpu = c.Next(c.Wanted()); g += gpu; c.Done(20, !gpu); }
        Check(g < 60, "what it cannot draw is soon left alone", g);
    }
    {
        // it goes away, and comes back later
        FrameChoice c;
        Play(c, 300, noisy(50, .1), noisy(20, .1));
        int g = 0;
        for(int i = 0; i < 100; ++i) { g += c.Next(false); c.Done(50, true); }
        Check(!g, "no frame while it is gone", g);
        g = 0;
        for(int i = 0; i < 100; ++i) { const bool gpu = c.Next(c.Wanted()); g += gpu; c.Done(gpu ? 20 : 50, true); }
        Check(g > 90, "when it is back it goes on", g);
    }
    {
        // light frames after a heavy scene: the GPU may go
        FrameChoice c;
        Play(c, 300, noisy(50, .1), noisy(20, .1));
        int wanted = 0;
        for(int i = 0; i < 4000; ++i) { const bool gpu = c.Next(c.Wanted()); c.Done(gpu ? 3 : 2, true); wanted += i > 200 && c.Wanted(); }
        Check(!wanted, "light frames after a heavy scene let the GPU go", wanted);
    }
    printf("%d wrong\n", wrong);
    return wrong != 0;
}
