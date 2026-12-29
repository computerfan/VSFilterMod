#pragma once
#include "Limits.h"
#include "../libass-vmod/AssText.h"
#include "../libass-vmod/ass_shape.h"
#ifndef VMOD_PORTABLE
#include "LetterSize.h"
#endif
#include <algorithm>
#include <cmath>
#include <vector>

// Time affects glyph outlines, never the measured advance, line wrapping or
// the normal text cache. The complete phase uses the unmodified font path.
namespace vsfm {
struct StaggerStep
{
    enum Mode { Pop, Rise, Drop, Left, Right, Type, Wave };
    enum Order { Forward, Reverse, Centre, Ends };
    int mode = Pop, order = Forward;
    double delay = 60, duration = 280, distance = 14, begin = 0;
    bool exit = false, enabled = false;

    bool Parse(const std::vector<CStringW>& args)
    {
        static const wchar_t* const modes[] = { L"pop", L"rise", L"drop", L"left", L"right", L"type", L"wave" };
        static const wchar_t* const orders[] = { L"forward", L"reverse", L"center", L"edges" };
        if(args.empty() || args.size() > 7) return false;
        for(size_t i=0; i<args.size(); i++)
        {
            const CStringW& a = args[i];
            if(a.IsEmpty()) continue;
            if(i == 0 || i == 5)
            {
                const int n = i ? _countof(orders) : _countof(modes);
                int k = 0;
                while(k<n && a.CompareNoCase(i ? orders[k] : modes[k])) k++;
                if(k == n) return false;
                (i ? order : mode) = k;
            }
            else if(i == 6)
            {
                if(a.CompareNoCase(L"out") == 0) exit = true;
                else if(a.CompareNoCase(L"in")) return false;
            }
            else
            {
                wchar_t* end;
                const double x = wcstod(a, &end);
                const double lo[] = {0, 0, 1, -2048, 0}, hi[] = {0, 60000, 3600000, 2048, 3600000};
                if(*end || !(x >= lo[i] && x <= hi[i])) return false;
                double* target[] = {NULL, &delay, &duration, &distance, &begin};
                *target[i] = x;
            }
        }
        return true;
    }
    int Rank(int i, int total) const
    {
        if(order == Reverse) return total-1-i;
        if(order == Centre) return abs(2*i-total+1)/2;
        if(order == Ends) return min(i,total-1-i);
        return i;
    }
};

// One independent slot per direction. Keep the last valid specification
// in each slot, so authoring order has no effect on an overlap.
struct Stagger
{
    StaggerStep steps[2];
    int total = -1;
    void Set(const StaggerStep& step)
    {
        StaggerStep& slot = steps[step.exit ? 1 : 0];
        slot = step;
        slot.enabled = true;
    }
};

class LetterMotion
{
    struct Part
    {
        int first, length, index;
        size_t start, end;
        double x, y, phase[2];
    };
    std::vector<Part> parts;
    std::vector<POINT> points;
    std::vector<BYTE> types;
    Stagger spec;
    int time = INT_MIN;
    bool active = false, visible = true, failed = false;

    static unsigned Code(const CStringW& text, int& pos)
    {
        unsigned c = text[pos++];
        if(c>=0xd800 && c<=0xdbff && pos<text.GetLength())
        {
            const unsigned low = text[pos];
            if(low>=0xdc00 && low<=0xdfff)
            {
                pos++;
                c = 0x10000 + ((c-0xd800)<<10) + low-0xdc00;
            }
        }
        return c;
    }
public:
    LetterMotion(const CStringW& text, int& next)
    {
        // Keep surrogate pairs, marks, variation selectors, joined emoji
        // and flag pairs together. Leave contextual scripts in one run.
        const int n = text.GetLength();
#ifndef VMOD_PORTABLE
        std::vector<WORD> kind(n);
        if(!n || !GetStringTypeW(CT_CTYPE3,text,n,kind.data())) return;
#endif
        bool group = false;
        for(int i=0; i<n; i++)
            if((text[i]>=0x590 && text[i]<=0x109f) || (text[i]>=0x1780 && text[i]<=0x17ff))
                group = true;
        if(group)
        {
            parts.push_back({0,n,next++});
            return;
        }
        for(int i=0; i<n; )
        {
            const int first = i;
            unsigned c = Code(text,i);
            if(c<=32 || c==0xa0 || c==0x3000) continue;
            bool flag = c>=0x1f1e6 && c<=0x1f1ff;
            while(i<n)
            {
                int end = i;
                const unsigned q = Code(text,end);
#ifdef VMOD_PORTABLE
                const bool mark = vmod_mark(q) ||
#else
                const bool mark = (kind[i] & (C3_NONSPACING|C3_DIACRITIC|C3_VOWELMARK)) ||
#endif
                    (q>=0xfe00 && q<=0xfe0f) || (q>=0xe0100 && q<=0xe01ef) ||
                    (q>=0x1f3fb && q<=0x1f3ff) || (q>=0xe0020 && q<=0xe007f);
                if(!mark && q!=0x200d && c!=0x200d && !(flag && q>=0x1f1e6 && q<=0x1f1ff)) break;
                flag = false;
                c = q;
                i = end;
            }
            parts.push_back({first,i-first,next++});
        }
    }
    bool Seek(const Stagger& setting, int t)
    {
        if(time==t || failed || parts.empty()) return false;
        time = t;
        spec = setting;
        const bool previous = active, had = visible;
        // A typewriter or a held gap can keep the same glyphs for many
        // frames. Reuse their outlines until a phase really changes.
        bool changed = false;
        active = visible = false;
        for(Part& p : parts)
        {
            bool seen = true;
            for(int k=0; k<2; k++)
            {
                const StaggerStep& step = spec.steps[k];
                if(!step.enabled) continue;
                const double offset = t-step.begin-step.delay*step.Rank(p.index,spec.total);
                double q = offset<=0 ? 0 : offset>=step.duration ? 1 : offset/step.duration;
                if(step.mode == StaggerStep::Type) q = offset>=0 ? 1 : 0;
                const double next = step.exit ? 1-q : q;
                changed = changed || p.phase[k] != next;
                p.phase[k] = next;
                if(step.mode == StaggerStep::Wave) active = active || (q>0 && q<1);
                else
                {
                    active = active || next<1;
                    seen = seen && next>0;
                }
            }
            visible = visible || seen;
        }
        return (previous || active) && (had || visible) && (previous != active || changed);
    }
    bool Custom() const { return active && !failed; }
    bool Visible() const { return visible; }
    bool Ready() const { return !points.empty(); }

    // Build immutable outlines once per laid-out run. Use prefix advances
    // measured on the whole string so spaces and kerning retain their places.
    bool Build(const AssPath& run)
    {
        // Preserve the shaper's positions, including combined marks, spaces
        // and contextual forms. The stagger timeline follows logical order.
        for(Part& p : parts)
        {
            p.start = points.size();
            for(const auto& c : run.clusters)
            {
                if(c.index < p.first || c.index >= p.first + p.length) continue;
                points.insert(points.end(), run.points.begin()+c.begin, run.points.begin()+c.end);
                types.insert(types.end(), run.types.begin()+c.begin, run.types.begin()+c.end);
            }
            p.end = points.size();
            if(p.end == p.start) continue;
            double l=1e30, r=-1e30, t=1e30, b=-1e30;
            for(size_t j=p.start; j<p.end; ++j)
            {
                const POINT& pt = points[j];
                l = min(l,(double)pt.x); r = max(r,(double)pt.x);
                t = min(t,(double)pt.y); b = max(b,(double)pt.y);
            }
            p.x = (l+r)*.5;
            p.y = (t+b)*.5;
        }
        failed = points.empty();
        return !failed;
    }
#ifndef VMOD_PORTABLE
    // grow: the font is that many times smaller than the letters are to be.
    // False if Windows does not give the text in the font's size.
    bool Build(HDC dc, const CStringW& text, int spacing, double grow)
    {
        failed = true;
        points.clear();
        types.clear();
        std::vector<int> advance(text.GetLength());
        SIZE extent;
        int fit = 0;
        if(!GetTextExtentExPointW(dc,text,text.GetLength(),INT_MAX,&fit,advance.data(),&extent)) return false;
        std::vector<BYTE> flags;
        for(Part& p : parts)
        {
            const double x = (p.first ? vsfm::Grown(advance[p.first-1],grow) : 0) + (double)spacing*p.first;
            struct PathScope
            {
                HDC dc;
                ~PathScope() { ::AbortPath(dc); }
            } scope = { dc };
            if(!::BeginPath(dc) || !TextOutW(dc,0,0,(LPCWSTR)text+p.first,p.length)) return false;
            ::CloseFigure(dc);
            if(!::EndPath(dc)) return false;
            const int n = ::GetPath(dc,NULL,NULL,0);
            if(n<0) return false;
            if(points.size()+(size_t)n > 1048576) return true; // in no size
            p.start = points.size();
            p.end = p.start+n;
            if(!n) continue;
            points.resize(p.end);
            // The byte offset of a glyph in the combined buffer need not be
            // DWORD aligned. GetPath requires an aligned destination.
            flags.resize(n);
            if(::GetPath(dc,&points[p.start],flags.data(),n)!=n) return false;
            types.insert(types.end(),flags.begin(),flags.end());
            double l=1e30, r=-1e30, t=1e30, b=-1e30;
            for(size_t j=p.start; j<p.end; j++)
            {
                POINT& pt = points[j];
                pt.x = ToInt(vsfm::Grown(pt.x,grow)+x);
                pt.y = vsfm::Grown(pt.y,grow);
                l = min(l,pt.x); r = max(r,pt.x);
                t = min(t,pt.y); b = max(b,pt.y);
            }
            p.x = (l+r)*.5;
            p.y = (t+b)*.5;
        }
        failed = points.empty();
        return true;
    }
#endif
    bool Path(BYTE*& dstTypes, POINT*& dstPoints, size_t& count, double sx, double sy) const
    {
        free(dstTypes); free(dstPoints);
        count = 0;
        dstTypes = (BYTE*)malloc(types.size());
        dstPoints = (POINT*)malloc(points.size()*sizeof(POINT));
        if(!dstTypes || !dstPoints)
        {
            free(dstTypes); free(dstPoints);
            dstTypes = NULL; dstPoints = NULL;
            return false;
        }
        for(const Part& p : parts)
        {
            if(p.start==p.end) continue;
            // Multiply both centre-relative scales and add displacements.
            // Apply the result once, without rounding intermediate points.
            double scale=1, dx=0, dy=0;
            for(int k=0; k<2; k++)
            {
                const StaggerStep& step = spec.steps[k];
                if(!step.enabled) continue;
                const double q = p.phase[k];
                if(q<=0 && step.mode!=StaggerStep::Wave)
                {
                    scale = 0;
                    break;
                }
                const double a=1-q, amount=step.distance*a*a;
                switch(step.mode)
                {
                case StaggerStep::Pop:
                    scale *= 1+a*a*(2.7*q-1);
                    dy += amount;
                    break;
                case StaggerStep::Rise: case StaggerStep::Drop:
                    scale *= 1-a*a*a;
                    dy += step.mode == StaggerStep::Rise ? amount : -amount;
                    break;
                case StaggerStep::Left: case StaggerStep::Right:
                    scale *= 1-a*a*a;
                    dx += step.mode == StaggerStep::Left ? -amount : amount;
                    break;
                case StaggerStep::Wave:
                    if(q>0 && q<1) dy -= step.distance*sin(q*3.141592653589793);
                    break;
                }
            }
            if(scale==0) continue;
            const double x = p.x*(1-scale) + dx*sx*64, y = p.y*(1-scale) + dy*sy*64;
            memcpy(dstTypes+count,&types[p.start],p.end-p.start);
            for(size_t i=p.start; i<p.end; i++,count++)
            {
                dstPoints[count].x = ToInt(round(points[i].x*scale+x));
                dstPoints[count].y = ToInt(round(points[i].y*scale+y));
            }
        }
        return count>0;
    }
};
}
