#pragma once

#include "ShapeMemo.h"

namespace vsfm {
namespace made {
// A single cut line around the typeset word. Expand the silhouette past
// small counters and gaps, then erode it back to the requested thickness.
// Distances and memory do not grow quadratically with the brush radius.
class StickerPreset final : public Preset
{
    enum { Width=0, Join=4, Fill=8, Stroke=12, Tint=16, Body=20, Soft=24 };
    struct Site { int y; float cost; double first; };
    static void Distance(float* a, int w, int h, float threshold)
    {
        // Squared Euclidean distance. Each row first gets its nearest
        // foreground x on either side. Each column is then a lower envelope
        // of parabolas with those horizontal distances as their costs.
        const float inf = 1e30f;
        ParallelRows(h,w,[&](int start,int end)
        {
            for(int y=start; y<end; y++)
            {
                float* f = a+(size_t)y*w;
                int last = -1;
                for(int x=0; x<w; x++)
                {
                    if(f[x] > threshold) last = x;
                    const float d = (float)(x-last);
                    f[x] = last>=0 ? d*d : inf;
                }
                last = w;
                for(int x=w-1; x>=0; x--)
                {
                    if(f[x] == 0) last = x;
                    if(last == w) continue;
                    const float d = (float)(x-last);
                    f[x] = min(f[x],d*d);
                }
            }
        },8,49152);
        ParallelRows(w,h,[&](int start,int end)
        {
            std::vector<Site> sites(h);
            for(int x=start; x<end; x++)
            {
                int n = 0;
                for(int y=0; y<h; y++)
                {
                    const float cost = a[(size_t)y*w+x];
                    if(cost >= inf) continue;
                    double first = -1e30;
                    while(n)
                    {
                        const Site& p = sites[n-1];
                        first = .5*((y+(double)p.y)+(cost-(double)p.cost)/(y-p.y));
                        if(first > p.first) break;
                        n--;
                    }
                    sites[n] = {y,cost,n ? first : -1e30};
                    n++;
                }
                int k = 0;
                for(int y=0; y<h; y++)
                {
                    while(k+1<n && sites[k+1].first <= y) k++;
                    float& f = a[(size_t)y*w+x];
                    if(!n) f = inf;
                    else
                    {
                        const float d = (float)(y-sites[k].y);
                        f = sites[k].cost+d*d;
                    }
                }
            }
        },16,49152);
    }
public:
    StickerPreset() : Preset("sticker", Tag::Behind)
    {
        static const wchar_t* const sources[] = { L"outline", L"body" };
        Number("width", 7, 0, 256);
        Number("join", 10, 0, 256);
        Colour("fill", 1, 1, 1);
        Number("stroke", 0, 0, 128);
        Colour("tint", .14f, .09f, .23f);
        Choice("source", sources);
        Number("soft", 0, 0, 64);
    }
    void Area(const Use& u, const Scene& s, const Word& word, int box[4]) const override
    {
        const float* v = u.value;
        const double r = (v[Width]+v[Stroke]+v[Soft])*sqrt(s.sx*s.sy)+2;
        Bounds(box,word.x-r,word.y-r,word.x+word.w+r,word.y+word.h+r);
    }
    bool Paint(const Use& u, const Scene& s, const Word& word, int x, int y, int w, int h, Rows& out) const override
    {
        if(!word.cover || !(s.sx>0 && s.sy>0)) return false;
        const float* v = u.value;
        const float scale = (float)sqrt(s.sx*s.sy);
        const float width = v[Width]*scale, stroke = v[Stroke]*scale, soften = v[Soft]*scale;
#ifdef VMOD_PORTABLE
        // The Windows release groups join and soft before scaling. A one-ulp
        // change at an integer moves both distance passes by a whole pixel.
        const float limit = (v[Join] + v[Soft])*scale + (stroke + width);
#else
        const float limit = width + stroke + v[Join]*scale + soften;
#endif
        if(!(limit <= 2048)) return false;
        const bool close = v[Join] > 0;
        const int radius = (int)ceil(limit)+1;
        // Include source material outside a screen or clip. The second pass
        // can see as far as one radius beyond the first pass's output.
        const int padding = (close ? 2 : 1)*(radius+2);
        const int left = max(x-padding,word.x-radius-2);
        const int top = max(y-padding,word.y-radius-2);
        const int right = min(x+w+padding,word.x+word.w+radius+2);
        const int bottom = min(y+h+padding,word.y+word.h+radius+2);
        const int W = right-left, H = bottom-top;
        if(W <= 0 || H <= 0 || (double)W*H > kMostGlyphs/4 || W > 65536 || H > 65536) return false;
        const bool body = v[Body] != 0;
        const int x0 = max(left,word.x), x1 = min(right,word.x+word.w);
        if(x0 >= x1) return true;
        const int y0 = max(top,word.y), y1 = min(bottom,word.y+word.h);
        using Memo = ShapeMemo<float,7>;
        static thread_local Memo memo;
        const Memo::Key key = {left-(double)word.x, top-(double)word.y, (double)W, (double)H,
                               (double)radius, (double)close, (double)body};
        const float* field = memo.Find(word,key);
        std::vector<float> a;
        if(!field)
        {
            a.resize((size_t)W*H);
            for(int r=y0; r<y1; r++)
            {
                const BYTE* p = word.cover+(r-word.y)*word.pitch+2*(x0-word.x);
                float* d = a.data()+(size_t)(r-top)*W+(x0-left);
                for(int c=0; c<x1-x0; c++) d[c] = (float)(body ? p[2*c] : max(p[2*c],p[2*c+1]));
            }
            Distance(a.data(),W,H,127);
            if(close) Distance(a.data(),W,H,(float)(radius*radius));
            field = memo.Keep(word,key,a);
        }
        const float inv = 1.f/max(1.f,soften*2);
        ParallelRows(h,w,[&](int start,int end)
        {
            float rgba[4][kRun];
            const float* row[4] = {rgba[0],rgba[1],rgba[2],rgba[3]};
            for(int j=start; j<end; j++)
            {
                const float* line = field+(size_t)(y+j-top)*W+(x-left);
                for(int k=0; k<w; k+=kRun)
                {
                    const int n = min(kRun,w-k);
                    bool any = false;
                    for(int i=0; i<n; i++)
                    {
                        const float d = sqrtf(line[k+i]);
                        const float signedInside = close ? d+width-radius-.5f : width+.5f-d;
                        const float inner = Unit(.5f+signedInside*inv);
                        const float fill = inner*v[Fill+3];
                        const float edge = (Unit(.5f+(signedInside+stroke)*inv)-inner)*v[Tint+3];
                        const float alpha = fill+edge;
                        rgba[3][i] = alpha;
                        if(alpha <= 0) continue;
                        const float scaleRGB = 1.f/alpha;
                        for(int c=0; c<3; c++) rgba[c][i] = (v[Fill+c]*fill+v[Tint+c]*edge)*scaleRGB;
                        any = true;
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
