#pragma once

#include "MadeTags.h"
#include "Limits.h"
#include "Parallel.h"
#include <algorithm>
#include <cmath>

// The script supplies only values. The layer itself is an immutable object
// owned by this DLL, shared even by renders running on different threads.
namespace vsfm {
namespace made {
class Preset : public NativeLayer
{
    const wchar_t* const* names[kMostParams] = {};

protected:
    Preset(const char* name, Tag::On order) : NativeLayer(name, order) {}

    void Number(const char* name, float d, float lo, float hi, bool fixed = false)
    {
        Param p = {name, false, fixed, {d,d,d,d}, lo, hi};
        tag.params.push_back(p);
    }
    template<size_t N>
    void Choice(const char* name, const wchar_t* const (&list)[N])
    {
        names[tag.params.size()] = list;
        Number(name, 0, 0, (float)(N-1), true);
    }
    void Colour(const char* name, float r, float g, float b, float opacity = 1)
    {
        // Use four independent components, including ASS transparency.
        Param p = {name, false, false, {r,g,b,opacity}, 0, 1};
        p.colour = true;
        tag.params.push_back(p);
    }
    static float Unit(float f) { return f <= 0 ? 0 : f >= 1 ? 1 : f; }
    static float Smooth(float f)
    {
        const float t = Unit(f);
        return t * t * (3 - 2 * t);
    }
    static void Bounds(int box[4], double left, double top, double right, double bottom)
    {
        box[0] = vsfm::ToInt(floor(left));
        box[1] = vsfm::ToInt(floor(top));
        box[2] = vsfm::ToInt(ceil(right));
        box[3] = vsfm::ToInt(ceil(bottom));
    }
    // A pixel of the frame in the plane of a turned line (Word::Plane): the place there, and how it changes from pixel
    // to pixel, across the frame and down
    struct Look
    {
        double u, v, ux, uy, vx, vy, wx, wy;
        bool At(const double m[9], double x, double y)
        {
            const double w = m[6]*x+m[7]*y+m[8];
            if(!(w > 1e-9)) return false; // behind the camera
            u = (m[0]*x+m[1]*y+m[2])/w;
            v = (m[3]*x+m[4]*y+m[5])/w;
            ux = (m[0]-u*m[6])/w; uy = (m[1]-u*m[7])/w;
            vx = (m[3]-v*m[6])/w; vy = (m[4]-v*m[7])/w;
            wx = m[6]/w; wy = m[7]/w;
            return true;
        }
        // how much of the distance d to an edge, which grows in the direction (a, b) of the plane, is a pixel of the frame.
        // The distance times the third row is what grows evenly on the frame: so d divided by this is exact for a
        // straight edge, however far away it is, and nothing shows at the horizon
        double Along(double a, double b, double d) const
        {
            const double x = a*ux+b*vx+d*wx, y = a*uy+b*vy+d*wy;
            return max(1e-6,sqrt(x*x+y*y));
        }
        // ... and at most, in any direction
        double Most() const { return sqrt(ux*ux+uy*uy+vx*vx+vy*vy); }
    };
    // what a run of pixels covers of the plane, as a run is a straight stretch there too
    struct Stretch
    {
        double left, top, right, bottom, reach;
        Stretch(const double m[9], double x, double y, int n)
        {
            Look a, b;
            if(a.At(m,x,y) && b.At(m,x+n-1,y))
            {
                left = min(a.u,b.u); right = max(a.u,b.u);
                top = min(a.v,b.v); bottom = max(a.v,b.v);
                reach = max(a.Most(),b.Most());
            }
            else
            {
                left = top = -1e30;
                right = bottom = 1e30;
                reach = 0;
            }
        }
        bool Meets(double l, double t, double r, double b, double more) const
        {
            more += reach;
            return left <= r+more && right >= l-more && top <= b+more && bottom >= t-more;
        }
    };
    // a box of the plane, as it is seen on the frame
    static void Seen(int box[4], const Word::Plane& plane, const Scene& s, double left, double top, double right, double bottom)
    {
        double lo[2] = {1e30,1e30}, hi[2] = {-1e30,-1e30};
        for(int k=0; k<4; k++)
        {
            const double u = k&1 ? right : left, v = k&2 ? bottom : top, *m = plane.from;
            const double w = m[6]*u+m[7]*v+m[8];
            if(!(w > 1e-6))
            {
                // it goes past the camera
                box[0] = box[1] = 0;
                box[2] = s.frameW;
                box[3] = s.frameH;
                return;
            }
            for(int n=0; n<2; n++)
            {
                const double q = (m[3*n]*u+m[3*n+1]*v+m[3*n+2])/w;
                lo[n] = min(lo[n],q);
                hi[n] = max(hi[n],q);
            }
        }
        Bounds(box,lo[0]-1,lo[1]-1,hi[0]+1,hi[1]+1);
    }

public:
    bool Read(size_t i, const CStringW& text, float v[4]) const
    {
        const Param& p = tag.params[i];
        if(p.colour)
        {
            CStringW s = text;
            if(s.Left(2).CompareNoCase(L"&H") == 0) s = s.Mid(2);
            if(s.Right(1) == L"&") s.Truncate(s.GetLength() - 1);
            const int n = s.GetLength();
            if((n != 6 && n != 8) || wcsspn(s, L"0123456789abcdefABCDEF") != n) return false;
            const DWORD c = wcstoul(s, nullptr, 16);
            for(int k = 0; k < 3; k++) v[k] = ((c >> (8 * k)) & 255) / 255.f;
            v[3] = (255 - (c >> 24)) / 255.f;
            return true;
        }
        if(names[i])
        {
            for(int k = 0; k <= (int)p.hi; k++)
                if(text.CompareNoCase(names[i][k]) == 0)
                {
                    v[0] = v[1] = v[2] = v[3] = (float)k;
                    return true;
                }
            return false;
        }
        wchar_t* end;
        const float q = (float)wcstod(text, &end);
        if(*end || !vsfm::IsNumber(q) || q < p.lo || q > p.hi) return false;
        v[0] = v[1] = v[2] = v[3] = q;
        return true;
    }
};
}
}
#include "ExtrudePreset.h"
#include "MarkerPreset.h"
#include "PlatePreset.h"
#include "ShinePreset.h"
#include "StickerPreset.h"

// The tag owns immutable metadata. Its use on a particular line holds the values.
namespace vsfm {
namespace made {
// Keep full and short spellings together and compare the entire token.
inline const Preset* FindPreset(const CStringW& token)
{
    const wchar_t* name = token;
    if(*name == '~' && !wcsncmp(name, L"~vmoe~", 6)) name += 6;
    if(!wcscmp(name, L"marker"))
    {
        static const MarkerPreset marker;
        return &marker;
    }
    if(!wcscmp(name, L"plate") || !wcscmp(name, L"tail"))
    {
        static const PlatePreset plate;
        return &plate;
    }
    if(!wcscmp(name, L"extrude"))
    {
        static const ExtrudePreset extrude;
        return &extrude;
    }
    if(!wcscmp(name, L"sticker"))
    {
        static const StickerPreset sticker;
        return &sticker;
    }
    if(!wcscmp(name, L"shine"))
    {
        static const ShinePreset shine;
        return &shine;
    }

    // Unknown names belong to the normal tag parser.
    return nullptr;
}
}
}
