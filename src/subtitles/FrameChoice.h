#pragma once
#include <algorithm>

namespace vsfm {
namespace gpu {

// Who draws the next frame of a script: the processor, or the GPU with all that is on the frame in one go. It knows neither
// of them. All it goes by is how long whole frames have taken, in milliseconds.
//
//     if(choice.Wanted()) see that the GPU gets ready;
//     const bool gpu = choice.Next(it is ready);
//     draw the frame;
//     choice.Done(the time it took, it can be compared);
//
// Cold: the frames are light, and the GPU is left alone. Race: both draw by turns. Settled: one of them has won.
class FrameChoice
{
public:
    static constexpr double Heavy = 4;             // from here on a frame is worth the way to the GPU and back
    static constexpr double Share = .9, Least = .5; // the GPU has won when it needs less than this share, and this much less
    static constexpr double Nothing = .3;          // so short was a frame with nothing on it, which says nothing
    static constexpr int Turns = 3, First = 60, Longest = 1920;

    // (where the processor has won the GPU may go, until it is tried again)
    bool Wanted() const { return state == Race || Gpu(); }
    // The GPU draws the next frame
    bool Next(bool ready)
    {
        now = false;
        fair = ready;
        if(!ready || state == Cold) return false;
        return now = state == Settled ? winner : count[1] <= count[0] && count[1] < Turns;
    }
    // good: the time can be compared. Not so where the GPU's frame was drawn by both, or it had nothing to do
    void Done(double ms, bool good)
    {
        if(ms < Nothing) return;
        if(state == Cold)
        {
            heavy = heavy << 1 | (ms > Heavy);
            int n = 0;
            for(int k = 0; k < 8; ++k) n += heavy >> k & 1;
            if(n >= 3) Begin(First);
            return;
        }
        if(state == Race)
        {
            // (while the GPU is not ready the processor's frames may be of another scene)
            if(!fair) return;
            if(!good)
            {
                // what it cannot draw at all is not for it
                if(now && ++idle > 2 * Turns) Settle(false, ms);
                return;
            }
            if(count[now] < Turns) times[now][count[now]++] = ms;
            if(count[0] < Turns || count[1] < Turns) return;
            const double c = Middle(times[0], Turns), g = Middle(times[1], Turns);
            const bool gpu = g <= c * Share && c - g >= Least;
            Settle(gpu, gpu ? g : c);
            return;
        }
        if(!good || now != winner) return;
        last[seen++ % Last] = ms;
        const double m = seen < Last ? was : Middle(last, Last);
        // (light frames are the processor's, and it is not asked for them)
        if(!winner && m < Heavy) return;
        --left;
        const bool other = seen >= Calm && (m > 2 * was || m < was / 2);
        if(other || left <= 0) Begin(other ? First : (std::min)(2 * wait, Longest));
    }
    bool Gpu() const { return state == Settled && winner; }
    bool Racing() const { return state == Race; }

private:
    static constexpr int Last = 5, Calm = 24; // after a race, so many frames until another scene is believed
    enum { Cold, Race, Settled } state = Cold;
    bool now = false, fair = false, winner = false;
    unsigned heavy = 0;     // a bit for each of the last frames
    int count[2] = {}, idle = 0, wait = First, left = 0, seen = 0;
    double times[2][Turns] = {}, last[Last] = {}, was = 0;

    static double Middle(const double* v, int n)
    {
        double s[Last];
        std::copy(v, v + n, s);
        std::sort(s, s + n);
        return s[n / 2];
    }
    // then: how long the winner has it to itself
    void Begin(int then)
    {
        state = Race;
        count[0] = count[1] = idle = 0;
        wait = then;
    }
    void Settle(bool gpu, double ms)
    {
        if(gpu != winner) wait = First;
        state = Settled;
        winner = gpu;
        was = ms;
        left = wait;
        seen = 0;
    }
};

}
}
