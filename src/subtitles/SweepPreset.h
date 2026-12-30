#pragma once

namespace vsfm {
namespace made {
// A time-local specular band. Its coordinates belong to the entire word,
// including parts outside the frame or clip. Only intersected runs are sent
// to the ordinary screen mixer. It does not need a copy of the video.
class SweepPreset final : public Preset
{
    enum { Start=0, Duration=4, Width=8, Angle=12, Tint=16, Source=20,
           Softness=24, Passes=28, Gap=32, Profile=36 };

    static double Phase(const float* v, double t)
    {
        t -= v[Start];
        const double period = (double)v[Duration] + v[Gap];
        if(t <= 0 || t >= period*(int)v[Passes]) return -1;
        const double local = fmod(t,period);
        return local <= 0 || local >= v[Duration] ? -1 : local/v[Duration];
    }

public:
    SweepPreset() : Preset("sweep",Tag::Over)
    {
        static const wchar_t* const sources[] = {L"body",L"outline",L"rim"};
        static const wchar_t* const profiles[] = {L"single",L"twin"};
        tag.blend = "scr";
        Number("begin",0,0,3600000,true);
        Number("duration",720,1,3600000,true);
        Number("width",70,.25f,4096);
        Number("angle",16,-3600,3600);
        Colour("tint",1,1,1,223.f/255);
        Choice("source",sources);
        Number("soft",.85f,0,1);
        Number("passes",1,1,64,true);
        Number("gap",280,0,3600000,true);
        Choice("profile",profiles);
    }
    void Area(const Use& u, const Scene& s, const Word& word, int box[4]) const override
    {
        if(!word.cover || u.value[Tint+3] <= 0 || Phase(u.value,s.t) < 0)
        {
            box[0] = box[1] = box[2] = box[3] = 0;
            return;
        }
        Bounds(box,word.x,word.y,word.x+(double)word.w,word.y+(double)word.h);
    }
    bool Paint(const Use& u, const Scene& s, const Word& word, int x, int y, int w, int h, Rows& out) const override
    {
        if(!word.cover || !(s.sx > 0 && s.sy > 0) || (double)w*h > kMostGlyphs) return false;
        const float* v = u.value;
        const double phase = Phase(v,s.t);
        if(phase < 0) return true;
        const int source = (int)v[Source];
        const bool twin = v[Profile] != 0;
        const double angle = v[Angle]*(3.14159265358979323846/180.);
        const double ax = cos(angle)/s.sx, ay = sin(angle)/s.sy;
        const double pixel = fabs(ax)+fabs(ay);
        const double half = .5*v[Width], lag = twin ? 1.55*half : 0;
        const double feather = max(pixel,half*v[Softness]);
        const bool face = word.across > 0 && word.down > 0;
        const double cx = face ? word.left+word.across*.5 : word.x+word.w*.5;
        const double cy = face ? word.top+word.down*.5 : word.y+word.h*.5;
        // The storage rectangle has asymmetric raster padding. Anchor
        // every source to the same optical centre, even with a thick rim.
        const double rx = !source && face ? word.across*.5 : max(cx-word.x,word.x+word.w-cx);
        const double ry = !source && face ? word.down*.5 : max(cy-word.y,word.y+word.h-cy);
        const double span = rx*fabs(ax)+ry*fabs(ay);
        const double extent = span+half+lag+pixel;
        const double center = (2*phase-1)*extent;
        const double lo = -half-lag-pixel, hi = half+pixel;
        ParallelRows(h,w,[&](int begin,int end)
        {
            float rgba[4][kRun];
            for(int c=0; c<3; ++c) std::fill(rgba[c],rgba[c]+kRun,v[Tint+c]);
            const float* row[4] = {rgba[0],rgba[1],rgba[2],rgba[3]};
            for(int r=begin; r<end; ++r)
            {
                const int Y = y+r;
                const double origin = (Y+.5-cy)*ay-center;
                int left = x, right = x+w;
                if(fabs(ax) > 1e-9)
                {
                    const double a = cx+(lo-origin)/ax, b = cx+(hi-origin)/ax;
                    left = max(left,vsfm::ToInt(floor(min(a,b))));
                    right = min(right,vsfm::ToInt(ceil(max(a,b))));
                }
                for(int first=left; first<right; first+=kRun)
                {
                    const int count = min(kRun,right-first);
                    const BYTE* p = word.cover + (ptrdiff_t)(Y-word.y)*word.pitch + 2*(first-word.x);
                    bool any = false;
                    for(int i=0; i<count; ++i)
                    {
                        const int body = p[i*2], total = max(body,(int)p[i*2+1]);
                        const int level = !source ? body : source == 1 ? total : total-body;
                        rgba[3][i] = 0;
                        if(!level) continue;
                        const double d = (first+i+.5-cx)*ax + origin;
                        float strength = Smooth((float)((half+.5*pixel-fabs(d))/feather));
                        if(twin)
                        {
                            const double edge = .26*half+.5*pixel-fabs(d+lag);
                            const float echo = Smooth((float)(edge/max(pixel,feather*.48)));
                            strength = max(strength,.65f*echo);
                        }
                        rgba[3][i] = strength*(level*(1.f/255))*v[Tint+3];
                        any = any || strength > 0;
                    }
                    if(any) out.Run(first,Y,count,row);
                }
            }
        },8,65536);
        return true;
    }
};
}
}
