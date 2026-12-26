#pragma once

namespace vsfm {
namespace made {
// A highlighter follows the measured line boxes. It does not require a
// glyph bitmap. Waviness and bristles are fixed in script coordinates.
class MarkerPreset final : public Preset
{
    enum { Thickness=0, Anchor=4, Extend=8, Ink=12, Rise=16, Slant=20,
           Rough=24, Start=28, Duration=32, Direction=36, Layout=40,
           Delay=44, Grain=48 };
    struct Column { float middle, half; };
    struct Strip
    {
        double left, right, cy, half, tilt, rough, bottom, top;
        float phase;
    };

    static bool GetStrip(Strip& strip,const float* v,const Scene& s,const Word& w,size_t i,bool lines)
    {
        const double local = s.t - v[Start] - (double)i*v[Delay];
        if(local<0 || !(v[Thickness]>0) || !(v[Ink+3]>0)) return false;
        const float t = v[Duration]>0 ? Smooth((float)(local/v[Duration])) : 1;
        if(t<=0) return false;
        const double* b = lines ? w.lines[i].bounds : nullptr;
        const double x0 = b ? b[0] : w.left, y0 = b ? b[1] : w.top;
        const double x1 = b ? b[2] : x0+w.across, y1 = b ? b[3] : y0+w.down;
        strip.left = x0-v[Extend]*s.sx;
        strip.right = x1+v[Extend]*s.sx;
        if(!(strip.right>strip.left)) return false;
        strip.cy = y0+v[Anchor]*(y1-y0);
        strip.half = .5*v[Thickness]*s.sy;
        strip.tilt = v[Rise]*s.sy;
        strip.rough = min(.45*strip.half,v[Rough]*s.sy);
        const double pad = strip.half+.5*fabs(strip.tilt)+2*strip.rough+1;
        strip.top = strip.cy-pad;
        strip.bottom = strip.cy+pad;
        strip.phase = t;
        return true;
    }

public:
    MarkerPreset() : Preset("marker", Tag::Behind)
    {
        static const wchar_t* const ways[] = { L"right", L"left", L"center" };
        static const wchar_t* const layouts[] = { L"line", L"block" };
        Number("thickness",36,0,2048);
        Number("anchor",.82f,-2,3);
        Number("extend",18,-2048,2048);
        Colour("ink",1,.87f,.19f,.95f);
        Number("rise",6,-2048,2048);
        Number("slant",12,-2048,2048);
        Number("rough",2,0,100);
        Number("begin",0,0,3600000,true);
        Number("duration",340,0,3600000,true);
        Choice("direction",ways);
        Choice("layout",layouts);
        Number("delay",0,0,3600000,true);
        Number("grain",.15f,0,1);
    }
    bool BoxesOnly() const override { return true; }
    void Area(const Use& u,const Scene& s,const Word& word,int box[4]) const override
    {
        const float* v = u.value;
        const bool lines = !v[Layout] && word.lines && word.nlines && word.nlines<=128;
        double l=1e30,r=-1e30,t=1e30,b=-1e30;
        for(size_t i=0; i<(lines ? word.nlines : 1); ++i)
        {
            Strip q;
            if(!GetStrip(q,v,s,word,i,lines)) continue;
            l = min(l,q.left); r = max(r,q.right);
            t = min(t,q.top); b = max(b,q.bottom);
        }
        const double pad = .5*fabs(v[Slant])*s.sx+1;
        if(l<r) Bounds(box,l-pad,t,r+pad,b);
        else box[0]=box[1]=box[2]=box[3]=0;
    }
    bool Paint(const Use& u,const Scene& s,const Word& word,int x,int y,int w,int h,Rows& out) const override
    {
        if(!(s.sx>0 && s.sy>0) || w<=0 || w>65536 || (double)w*h > kMostGlyphs) return false;
        const float* v = u.value;
        const bool lines = !v[Layout] && word.lines && word.nlines && word.nlines<=128;
        std::vector<Column> cols(w);
        for(size_t i=0; i<(lines ? word.nlines : 1); ++i)
        {
            Strip q;
            if(!GetStrip(q,v,s,word,i,lines)) continue;
            const double length = q.right-q.left, cut = length*(1-q.phase);
            const double left = q.left + (v[Direction]==1 ? cut : v[Direction]==2 ? .5*cut : 0);
            const double right = q.right - (v[Direction]==0 ? cut : v[Direction]==2 ? .5*cut : 0);
            const double slant = v[Slant]*s.sx;
            const int first = max(x,ToInt(floor(left-.5*fabs(slant)-1)));
            const int last = min(x+w,ToInt(ceil(right+.5*fabs(slant)+1)));
            const int top = max(y,ToInt(floor(q.top))), bottom = min(y+h,ToInt(ceil(q.bottom)));
            if(first>=last || top>=bottom) continue;
            for(int c=first; c<last; ++c)
            {
                const double d = c+.5-q.left;
                const double a = d/s.sx + 123*i;
                cols[c-x].middle = (float)(q.cy+(.5-d/length)*q.tilt+
                    q.rough*(.58*sin(.035*a)+.32*sin(.11*a)+.1*sin(.33*a)));
                cols[c-x].half = (float)(q.half+q.rough*(.36*sin(.062*a)+.28*cos(.25*a)));
            }
            ParallelRows(bottom-top,last-first,[&](int a,int b)
            {
                float rgba[4][kRun];
                const float* row[4] = {rgba[0],rgba[1],rgba[2],rgba[3]};
                for(int c=0; c<3; ++c) std::fill(rgba[c],rgba[c]+kRun,v[Ink+c]);
                for(int yy=top+a; yy<top+b; ++yy)
                    for(int start=first; start<last; start+=kRun)
                    {
                        const int n = min(kRun,last-start);
                        bool any = false;
                        for(int k=0; k<n; ++k)
                        {
                            const Column& col = cols[start+k-x];
                            const float dy = (yy+.5f)-col.middle;
                            const double at = start+k+.5+slant*max(-.5,min(.5,dy/(2*q.half)));
                            const float d = min(col.half-fabsf(dy),(float)min(at-left,right-at));
                            float alpha = Unit(d+.5f)*v[Ink+3];
                            if(alpha>0 && v[Grain]>0)
                            {
                                const unsigned j = (unsigned)ToInt(floor(dy/s.sy)) * 2654435761u;
                                alpha *= 1-v[Grain]*((j>>24)/255.f);
                            }
                            any = any || alpha>0;
                            rgba[3][k] = alpha;
                        }
                        if(any) out.Run(start,yy,n,row);
                    }
            },8,65536);
        }
        return true;
    }
};
}
}
