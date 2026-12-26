#pragma once

#include "ShapeMemo.h"

// A solid side face, from a sweep of the combined coverage. Each diagonal
// carries a sliding maximum; increasing the depth does not redraw the word
// once per pixel. Equal samples prefer the nearest copy for the shade.
namespace vsfm {
namespace made {
class ExtrudePreset final : public Preset
{
    enum { Dx=0, Dy=4, Tint=8, Shade=12, Body=16, MaxSteps=2048 };
    struct Sample { int index, alpha; };
    struct Path
    {
        double x, y;
        Path(const Use& u, const Scene& s)
        {
            x = u.value[Dx]*s.sx;
            y = u.value[Dy]*s.sy;
            const double most = max(fabs(x),fabs(y));
            if(most > MaxSteps)
            {
                x *= MaxSteps/most;
                y *= MaxSteps/most;
            }
        }
    };
public:
    ExtrudePreset() : Preset("extrude", Tag::Behind)
    {
        static const wchar_t* const sources[] = { L"outline", L"body" };
        Number("dx", 9, -2048, 2048);
        Number("dy", 14, -2048, 2048);
        Colour("tint", .23f, .12f, .32f);
        Number("shade", .6f, 0, 2);
        Choice("source", sources);
    }
    void Area(const Use& u, const Scene& s, const Word& word, int box[4]) const override
    {
        const Path p(u,s);
        if(!word.cover || (!p.x && !p.y) || u.value[Tint+3] <= 0)
        {
            box[0] = box[1] = box[2] = box[3] = 0;
            return;
        }
        Bounds(box,word.x+min(0.,floor(p.x)),word.y+min(0.,floor(p.y)),
               word.x+word.w+max(0.,ceil(p.x)),word.y+word.h+max(0.,ceil(p.y)));
    }
    bool Paint(const Use& u, const Scene& s, const Word& word, int x, int y, int w, int h, Rows& out) const override
    {
        if(!word.cover || (double)w*h > kMostGlyphs/4) return false;
        const Path p(u,s);
        const float* v = u.value;
        const bool horizontal = fabs(p.x) >= fabs(p.y), body = v[Body] != 0;
        const double depth = max(fabs(p.x),fabs(p.y));
        if(!(depth > 0)) return true;
        const int steps = min((int)MaxSteps, (int)ceil(depth));
        const double slope = min(fabs(p.x),fabs(p.y))/depth;
        const int passes = slope == 0 || slope == 1 ? 1 : 4;
        using Memo = ShapeMemo<unsigned,7>;
        static thread_local Memo memo;
        const Memo::Key key = {x-(double)word.x, y-(double)word.y, (double)w, (double)h, p.x, p.y, (double)body};
        const unsigned* field = memo.Find(word,key);
        std::vector<unsigned> scratch;
        if(!field)
        {
            const int lastWeight = (int)((depth-(steps-1))*255+.5);
            const int sx = p.x < 0 ? -1 : 1, sy = p.y < 0 ? -1 : 1;
            const int left = sx > 0 ? x : 1-w-x, top = sy > 0 ? y : 1-h-y;
            const int first = horizontal ? left : top, low = horizontal ? top : left;
            const int length = horizontal ? w : h, breadth = horizontal ? h : w;
            const int anchor = horizontal ? sx*word.x : sy*word.y;
            // High ten bits: sum of four coverages. Low 22: coverage times
            // distance, at most 4 * 255 * 2048. Each ray owns disjoint pixels.
            scratch.resize((size_t)w*h);
            std::vector<int> offset(length+steps);
            for(int phase=0; phase<passes; phase++)
            {
                for(int i=0; i<length+steps; i++)
                    offset[i] = (int)floor((first-(double)anchor+i-steps)*slope+(phase+.5)/passes);
                const int begin = low-offset.back(), end = low+breadth-offset[steps];
                ParallelRows(end-begin,length,[&](int a, int b)
                {
                    std::vector<Sample> queue(length+steps);
                    for(int z=begin+a; z<begin+b; z++)
                    {
                        // Seed the queue just before the clipped part of the ray.
                        // A glyph outside the clip may still cast into it.
                        const int l = (int)(std::lower_bound(offset.begin()+steps,offset.end(),low-z)-offset.begin());
                        const int r = (int)(std::lower_bound(offset.begin()+l,offset.end(),low+breadth-z)-offset.begin());
                        if(r <= l) continue;
                        int head = 0, tail = 0;
                        for(int i=l-steps; i<r; i++)
                        {
                            const int along = first+i-steps, across = z+offset[i];
                            const int px = sx*(horizontal ? along : across), py = sy*(horizontal ? across : along);
                            if(head < tail && queue[head].index < i-steps) head++;
                            if((unsigned)(px-word.x) < (unsigned)word.w && (unsigned)(py-word.y) < (unsigned)word.h)
                            {
                                const BYTE* q = word.cover+(py-word.y)*word.pitch+2*(px-word.x);
                                const int alpha = body ? q[0] : max(q[0],q[1]);
                                if(alpha)
                                {
                                    while(head < tail && queue[tail-1].alpha <= alpha) tail--;
                                    queue[tail++] = {i,alpha};
                                }
                            }
                            if(i < l || head == tail) continue;
                            Sample best = queue[head];
                            if(lastWeight < 255 && best.index == i-steps)
                            {
                                best.alpha = (best.alpha*lastWeight+127)/255;
                                if(head+1 < tail && queue[head+1].alpha >= best.alpha) best = queue[head+1];
                            }
                            scratch[(size_t)(py-y)*w+(px-x)] += (best.alpha<<22) + best.alpha*(i-best.index);
                        }
                    }
                },8,65536);
            }
            field = memo.Keep(word,key,scratch);
        }

        ParallelRows(h,w,[&](int a,int b)
        {
            float rgba[4][kRun];
            const float* row[4] = {rgba[0],rgba[1],rgba[2],rgba[3]};
            for(int j=a; j<b; j++)
            {
                const unsigned* line = field+(size_t)w*j;
                for(int k=0; k<w; k+=kRun)
                {
                    const int n = min(kRun,w-k);
                    bool any = false;
                    for(int i=0; i<n; i++)
                    {
                        const unsigned f = line[k+i], alpha = f>>22;
                        rgba[3][i] = alpha*(v[Tint+3]/(255*passes));
                        if(!alpha) continue;
                        any = true;
                        const float t = (f&0x3fffff) / (float)(alpha*steps);
                        const float scale = 1+t*(v[Shade]-1);
                        for(int c=0; c<3; c++) rgba[c][i] = Unit(v[Tint+c]*scale);
                    }
                    if(any) out.Run(x+k,y+j,n,row);
                }
            }
        },8,65536);
        return true;
    }
};
}
}
