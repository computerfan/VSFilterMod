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
