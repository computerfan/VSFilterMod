#include "../subtitles/stdafx.h"
#include "AssText.h"
#include "Utf8.h"
#include "ass_shape.h"
#include "../subtitles/VerticalTable.h"
#include "../subtitles/BigBlocks.h"
#include "../subtitles/Refused.h"
#include <cmath>
#include <new>
#ifdef _WIN32
#include <dwrite.h>
#endif
extern "C" {
#include "../libass/libass/ass.h"
}

namespace vsfm {
namespace {

template<size_t N>
bool Contains(const vert::Range (&ranges)[N], unsigned c)
{
    for(const auto& r : ranges)
    {
        if(c < r.first) break;
        if(c <= r.last) return true;
    }
    return false;
}

struct Collector
{
    AssPath& path;
    const std::vector<int>& offsets;
    VmodMetrics& metrics;
    double angle, spacing;
    bool oriented, column, splitRules;
    bool failed = false;
    double ruleStart = 0;
    size_t ruleBegin = 0;
    int ruleIndex = 0;
    // Keep the pen on the baseline. In \frs the measured ink may extend
    // past either end of it, or be narrower than the advances.
    struct Extent
    {
        bool started = false;
        double first = 0, last = 0, low = 0, high = 0;

        // Project each end separately in the inverse text transform.
        static double Project(double pos, double component)
        {
            return round((float)(pos * component) * 16);
        }

        void Add(double center, double half, double left, double right, double cosine)
        {
            // The center can be between 28.4 grid points. Truncate the
            // half advance on the same grid before extending the bounds.
            half=floor(half*16)/16;
            if(!started)
            {
                first=center;
                low=left-half;
                high=right-half;
                started=true;
            }
            const double place=(Project(center,cosine)-Project(first,cosine))/16-half;
            low=min(low,place+left);
            high=max(high,place+right);
            last=center;
        }
        double Width() const { return started ? floor(high-low+1) : 0; }
        double Rise(double sine) const
        {
            return floor(fabs(Project(last,sine)-Project(first,sine))/16+.5);
        }
    } ink;
    double pen = 0, baseWidth = 0, spacedWidth = 0, runStart = 0;
    double columnStart = 0, columnShift = 0;
    bool horizontal = false, whole = false;
    std::vector<size_t> linkedClusters;
    bool ShellRun() const { return metrics.shell.ascent && !column && !spacing && !splitRules; }

    // The two parts of an advance are radii of the upper and lower
    // half-ellipses in that direction. Each uses half the advance across
    // and its part of the ink box down. The DC stores them in 28.4.
    static double Radius(const VmodOrigin& cell, double half, double extent)
    {
        const double h = extent + cell.ascent / 16.0;
        if(half<=0 || h<=0) return 0;
        const float x = cell.inverse_x / (float)half, y = cell.inverse_y / (float)h;
        return floor(16.f / vmod_vector_length(x, y)+.5)/16;
    }

    double Grow(double value) const { return floor(value * metrics.grow + .5); }
    bool Partial() const { return metrics.grow > 1 && (spacing || column); }

    // A spaced letter or upright cell is its own text path. Enlarge
    // that path before adding the pen offset in the destination grid.
    void Place(size_t begin, double offset=0, const VmodGlyph* upright=nullptr)
    {
        const int ascent=metrics.ascent;
        if(metrics.grow==1)
        {
            for(size_t i=begin; i<path.points.size(); ++i) path.points[i].y+=ascent;
        }
        else if(upright)
        {
            // Restore the local outline, then turn it about the enlarged
            // baseline. The two column offsets round independently.
            const double x=upright->x+columnShift, y=upright->y;
            const double dx=Grow(x-ascent), dy=Grow(y+ascent);
            const double x0=floor(x+.5)-ascent, y0=floor(y+.5);
            for(size_t i=begin; i<path.points.size(); ++i)
            {
                auto& p=path.points[i];
                p={ToInt(dx+Grow(p.x-x0)), ToInt(dy-Grow(y0-p.y))};
            }
        }
        else
        {
            const double dx=Grow(offset);
            for(size_t i=begin; i<path.points.size(); ++i)
            {
                auto& p=path.points[i];
                p={ToInt(dx+Grow(p.x)), ToInt(Grow(p.y+ascent))};
            }
        }
    }

    double Width() const
    {
        if(!oriented) return metrics.grow>1 ? Grow(metrics.width) : round(metrics.width);
        if(column)
        {
            const double runWidth = horizontal ? columnStart + (spacing ? pen : ink.Width()) : metrics.width;
            return Grow(runWidth + columnShift);
        }
        if(spacing) return spacedWidth;
        // A run measured by the script or font-link service already has
        // the line height. For a plain run include the projected rise.
        const double rise = whole || metrics.linked ? 0 : ink.Rise(metrics.primary.inverse_y);
        const double height = metrics.ascent + metrics.descent + rise;
        return trunc(Grow(baseWidth+ink.Width())*fabs(cos(angle)) + Grow(height)*fabs(sin(angle)));
    }

    // In a column a horizontal run is measured as one piece between
    // upright glyphs. Its advance is the unprojected text extent.
    void ColumnRun(bool rotate)
    {
        if(!column || rotate != horizontal) return;
        if(rotate)
            columnShift += columnStart + (spacing ? pen : ink.Width()) - metrics.width;
        else columnStart=metrics.width;
        horizontal=!rotate;
        ink={};
        pen=0;
    }

    // Append one continuous line unless the glyphs have individual
    // positions. Give each decoration the winding of its text.
    void Rules(int index, size_t begin, double l, double r, double x, double y, bool turned = false)
    {
        if(r<=l || (!metrics.line_size[0] && !metrics.line_size[1])) return;
        const double cosine = column ? 1 : metrics.cosine, sine = column ? 0 : metrics.sine;
        double area = 0;
        for(size_t i=begin+1; i<path.points.size(); ++i)
            if(!(path.types[i-1] & PT_CLOSEFIGURE))
            {
                const POINT a=path.points[i-1], b=path.points[i];
                area += double(a.x)*b.y-double(b.x)*a.y;
            }
        for(int k=0; k<2; ++k)
        {
            if(!metrics.line_size[k]) continue;
            const double t=metrics.line_y[k], b=t+metrics.line_size[k];
            const double xs[] = {l,r,r,l}, ys[] = {t,t,b,b};
            const size_t start=path.points.size();
            for(int j=0; j<4; ++j)
            {
                const int i=area<0 ? (4-j)%4 : j;
                path.types.push_back(j==0 ? PT_MOVETO : j==3 ? (PT_LINETO|PT_CLOSEFIGURE) : PT_LINETO);
                if(turned)
                {
                    const auto project = [&](int dim, double factor)
                    {
                        double edge = round((float)(l * factor) * 16);
                        if(i==1 || i==2) edge += round((float)((r-l) * factor) * 16);
                        return floor(edge/16+.5) + metrics.rule_origin[k][dim]
                               + (i>=2 ? metrics.rule_delta[k][dim] : 0);
                    };
                    path.points.push_back({ToInt(x+project(0,cosine)), ToInt(y+project(1,-sine))});
                }
                else
                {
                    path.points.push_back({ToInt(round(x+cosine*xs[i]+sine*ys[i])),
                                           ToInt(round(y+cosine*ys[i]-sine*xs[i]))});
                }
            }
            path.clusters.push_back({index, start, path.points.size()});
        }
    }

    // Negative vectors have a half-tick bias, including exact odd ticks.
    static double HalfShift(double v) { return floor(v*8 + (v<0 ? .5 : 0))/16; }

    void ShellRules(int index, double x, double width)
    {
        if(!metrics.line_size[0] && !metrics.line_size[1]) return;
        const size_t begin=path.points.size();
        if(oriented)
        {
            const auto& cell = metrics.primary;
            const auto& box = metrics.rule_box;
            const double before = Radius(cell,metrics.rule_advance*.5,0);
            Rules(index,begin,box.left,box.right,x+floor(before+cell.base_x-HalfShift(box.dx)+.5),
                  floor(cell.base_y-HalfShift(box.dy)+.5),true);
        }
        else Rules(index,begin,0,width,x,0);
    }

    void Finish()
    {
        const size_t first=Partial() ? path.points.size() : 0;
        if(ShellRun() && ((!linkedClusters.empty() && linkedClusters.back()+1!=linkedClusters.size()) ||
                          metrics.line_size[0] || metrics.line_size[1]))
        {
            // The shell paints rules, associated glyphs, then the primary
            // glyphs. Keep the logical index of every cluster for stagger.
            // Point order also controls the random displacement sequence.
            AssPath text;
            std::swap(path,text);
            ShellRules(0,0,metrics.width);
            path.points.reserve(path.points.size()+text.points.size());
            path.types.reserve(path.types.size()+text.types.size());
            path.clusters.reserve(path.clusters.size()+text.clusters.size());
            const auto append = [&](size_t i)
            {
                const auto& c=text.clusters[i];
                const size_t start=path.points.size();
                path.points.insert(path.points.end(),text.points.begin()+c.begin,text.points.begin()+c.end);
                path.types.insert(path.types.end(),text.types.begin()+c.begin,text.types.begin()+c.end);
                path.clusters.push_back({c.index,start,path.points.size()});
            };
            for(size_t i : linkedClusters) append(i);
            size_t next=0;
            for(size_t i=0; i<text.clusters.size(); ++i)
                if(next<linkedClusters.size() && linkedClusters[next]==i) ++next;
                else append(i);
        }
        else if(column || (!oriented && !spacing && !splitRules))
            Rules(ruleIndex,ruleBegin,ruleStart,metrics.width,0,0);
        Place(first);
    }

    // Each libass contour ends at its first point. Convert quadratic curves
    // to cubics before applying any of the non-linear vmod transforms.
    void Add(const VmodGlyph& glyph)
    {
        struct XY { int32_t x, y; };
        const auto read = [&](size_t i)
        {
            XY p;
            memcpy(&p, (const char*)glyph.points + i * sizeof(XY), sizeof(XY));
            return p;
        };
        if(glyph.rule_break && !splitRules)
        {
            Rules(ruleIndex,ruleBegin,ruleStart,glyph.x,0,0);
            ruleIndex=offsets[glyph.index];
            ruleBegin=path.points.size();
            ruleStart=glyph.x;
        }
        const size_t cellBegin = path.points.size();
        const bool ownRules = glyph.associated && !column && (spacing || splitRules);
        const double cosine = metrics.cosine, sine = metrics.sine;
        const double half = glyph.advance * .5;
        double originX = glyph.x + half, originY = glyph.y;
        const bool partial=Partial();
        double offset=partial && spacing && !oriented ? metrics.width : 0;
        originX-=offset;
        double left = 0, right = glyph.advance;
        if(oriented)
        {
            ColumnRun(glyph.rotate!=0);
            double up=0, down=0;
            if(glyph.ink)
            {
                left=glyph.ink->left;
                right=glyph.ink->right;
                up=max(0.,-glyph.ink->top);
                down=max(0.,glyph.ink->bottom);
            }
            else
            {
                size_t count=0;
                for(size_t i=0; i<glyph.count; ++i) count+=glyph.segments[i]&3;
                for(size_t i=0; i<count; ++i)
                {
                    const XY pt=read(i);
                    const double x=double(pt.x)/glyph.grid, y=double(pt.y)/glyph.grid;
                    if(!i) left=right=x;
                    left=min(left,x);
                    right=max(right,x);
                    up=max(up,-y);
                    down=max(down,y);
                }
                if(!count) right=0;
            }
            const auto& cell = glyph.associated ? metrics.shell : metrics.primary;
            const double before=Radius(cell,half,sine>=0 ? up : down);
            const double after=Radius(cell,half,sine>=0 ? down : up);
            if(glyph.ink && glyph.ink->split)
            {
                baseWidth+=ink.Width();
                ink={};
                pen=floor(pen+.5);
                // Project ink relative to each script run. A previous
                // run's advance must not change the 28.4 rounding.
                runStart=pen;
            }
            const bool nominal=glyph.ink && glyph.ink->nominal;
            const double cursor=nominal || metrics.linked ? floor(pen+.5) : pen;
            originX=before+cell.base_x;
            originY=cell.base_y;
            if(!glyph.rotate)
            {
                if(partial) offset=(spacing ? cursor : 0)+columnStart+columnShift;
                originX+=cursor+columnStart+columnShift-offset;
                if(ownRules) ShellRules(offsets[glyph.index],cursor-offset,glyph.advance);
                if(nominal)
                {
                    // Native East Asian advances are measured in whole DC
                    // units. Linked runs keep their own rotated ink bounds.
                    baseWidth+=ink.Width()+floor(glyph.advance)+glyph.ink->kern;
                    whole=true;
                    ink={};
                }
                else ink.Add(pen-runStart+before,half,left,right,cell.inverse_x);
                if(spacing)
                {
                    // With spacing the alignment projects each cell. The
                    // pen advances by its width before that projection.
                    const double w=nominal ? floor(glyph.advance) : ceil(right)-floor(left)+1;
                    const double width=Grow(w), height=Grow(metrics.ascent+metrics.descent);
                    pen+=(width+trunc(spacing))/metrics.grow;
                    spacedWidth+=trunc(width*fabs(cos(angle))+height*fabs(sin(angle))+spacing);
                }
                else pen+=nominal ? floor(glyph.advance)+glyph.ink->kern : before+after;
            }
        }
        else if(ownRules) ShellRules(offsets[glyph.index],glyph.x-offset,glyph.advance);

        const size_t begin=path.points.size();
        // Truncate the projected half advance on the 28.4 grid.
        // Round the origin independently of the already fitted outline.
        double baseX=0, baseY=0;
        if(glyph.ink)
        {
            baseX=floor(originX-HalfShift(glyph.ink->dx)+.5);
            baseY=floor(originY-HalfShift(glyph.ink->dy)+.5);
        }
        const auto put = [&](BYTE type, double x, double y)
        {
            x /= glyph.grid;
            y /= glyph.grid;
            if(glyph.ink)
            {
                path.types.push_back(type);
                const double px=baseX+floor(x+.5), py=baseY+floor(y+.5);
                if(glyph.rotate)
                    path.points.push_back({ToInt(floor(glyph.x+columnShift+.5) + py),ToInt(floor(glyph.y+.5) - px)});
                else path.points.push_back({ToInt(px),ToInt(py)});
                return;
            }
            if(glyph.rotate && glyph.fixed)
            {
                // The original vertical path places an integer TextOut
                // outline at a separately rounded column origin.
                path.types.push_back(type);
                path.points.push_back({ToInt(floor(glyph.x+.5) + floor(y+.5)),
                                       ToInt(floor(glyph.y+.5) - floor(x+.5))});
                return;
            }
            if(glyph.rotate)
            {
                const double u = x;
                x = y;
                y = -u;
            }
            const double dx = x - half;
            const auto snap = [&](double v) { return ToInt(glyph.fixed ? floor(v+.5) : round(v)); };
            POINT pt = {snap(originX + cosine*dx + sine*y), snap(originY + cosine*y - sine*dx)};
            path.types.push_back(type);
            path.points.push_back(pt);
        };
        size_t start = 0, p = 0;
        for(size_t i = 0; i < glyph.count; ++i)
        {
            const int order = glyph.segments[i] & 3;
            const bool end = (glyph.segments[i] & 4) != 0;
            const XY a = read(p), b = read(end ? start : p + order);
            if(p == start) put(PT_MOVETO, a.x, a.y);
            if(order == 2)
            {
                const XY q = read(p + 1);
                // GDI converts the quadratic to signed fixed-point cubics
                // before rounding the path to integer DC coordinates.
                const auto control = [&](int32_t p, int32_t c) -> double {
                    if(glyph.fixed) return (p + 2*c + 2)/3;
                    return (p + 2.0*c)/3;
                };
                put(PT_BEZIERTO, control(a.x,q.x), control(a.y,q.y));
                put(PT_BEZIERTO, control(b.x,q.x), control(b.y,q.y));
            }
            if(order == 3)
            {
                const XY q = read(p + 1), r = read(p + 2);
                put(PT_BEZIERTO, q.x, q.y);
                put(PT_BEZIERTO, r.x, r.y);
            }
            // The text path ends with a line to the start even when a
            // quadratic already reached it. \rnd advances once per point.
            if(order != 1) put(PT_BEZIERTO, b.x, b.y);
            if(order == 1 || end) put(PT_LINETO | (end ? PT_CLOSEFIGURE : 0), b.x, b.y);
            p += order;
            if(end) start = p;
        }
        if(begin<path.points.size())
        {
            if(glyph.associated && ShellRun()) linkedClusters.push_back(path.clusters.size());
            path.clusters.push_back({offsets[glyph.index], begin, path.points.size()});
        }
        if(!column && !ShellRun() && !ownRules)
        {
            if(glyph.ink)
                Rules(offsets[glyph.index],begin,left,right,baseX,baseY,true);
            else if(oriented || spacing || splitRules)
                Rules(offsets[glyph.index],begin,left-half,right-half,originX,originY);
        }
        if(partial) Place(cellBegin,offset,glyph.rotate ? &glyph : nullptr);
    }

    static int Emit(void* context, const VmodGlyph* g)
    {
        auto& self = *static_cast<Collector*>(context);
        if(g->index < 0 || size_t(g->index) >= self.offsets.size() || g->grid < 1 ||
           self.path.points.size() > 1048576 || g->count > (1048576 - self.path.points.size()) / 5)
            return 0;
        try { self.Add(*g); }
        catch(...) { self.failed = true; return 0; }
        return 1;
    }
};

void Quiet(int, const char*, va_list, void*) {}

} // namespace

bool AssPath::Copy(BYTE*& flags, POINT*& pts, size_t& n) const
{
    free(flags);
    free(pts);
    flags = nullptr;
    pts = nullptr;
    n = 0;
    if(points.empty()) return false;
    flags = (BYTE*)malloc(points.size());
    pts = (POINT*)malloc(points.size() * sizeof(POINT));
    if(!flags || !pts) throw std::bad_alloc();
    n = points.size();
    memcpy(flags, types.data(), n);
    memcpy(pts, points.data(), n * sizeof(POINT));
    return true;
}

AssText::~AssText() { Clear(); }

void AssText::Clear()
{
    paths.clear();
#ifdef _WIN32
    hostFonts.clear();
    hostBytes = 0;
#endif
    bytes = 0;
    vmod_shaper_destroy(renderer);
    if(library) ass_library_done(library);
    renderer = nullptr;
    library = nullptr;
    ready = false;
}

void AssText::Start(const CSimpleTextSubtitle& script)
{
    Clear();
    library = ass_library_init();
    if(!library) throw std::bad_alloc();
    ass_set_message_cb(library, Quiet, nullptr);
    for(const auto& font : script.m_assFonts)
        ass_add_font(library, font.first.c_str(), (const char*)font.second->data(), (int)font.second->size());
    renderer = vmod_shaper_create(library, script.m_assFamily.empty() ? nullptr : script.m_assFamily.c_str());
    if(!renderer) throw std::bad_alloc();
#ifdef _WIN32
    // Explicit host choices and attached fonts take precedence over a
    // local substitute. Only a system-only track follows GDI's mapper.
    hostFallback = script.m_assFamily.empty() && script.m_assFonts.empty();
#ifndef _WIN64
    // The first DirectWrite font lookup and the first HarfBuzz run may
    // grow the host thread's stack. Prime them while opening the track,
    // before an active frame has allocated its large intermediate images.
    STSStyle* style = nullptr;
    if(script.m_styles.Lookup(L"Default",style) && style)
    {
        STSStyle base = *style;
        base.fontSize *= 64;
        Shape(base, CStringW(L" "));
    }
#endif
#endif
    ready = true;
}

#ifdef _WIN32
template<class T> struct Interface
{
    T* p = nullptr;
    ~Interface() { if(p) p->Release(); }
    T* operator->() const { return p; }
};

// Whether GDI has a font under this name, of a family or in full. libass
// finds the fonts of the system the same way.
static bool Listed(const wchar_t* family)
{
    const HDC dc = CreateCompatibleDC(NULL);
    if(!dc) return true;
    bool found = false;
    EnumFontFamiliesW(dc,family,[](const LOGFONTW*, const TEXTMETRICW*, DWORD, LPARAM seen) -> int
    {
        *reinterpret_cast<bool*>(seen) = true;
        return 0;
    },reinterpret_cast<LPARAM>(&found));
    DeleteDC(dc);
    return found;
}

// An editor may register a private font with AddFontMemResourceEx. Such a
// font is invisible to the system DirectWrite collection. Import only an
// exact private match. For a missing system family, ask the same mapper
// as the original host and pass the resolved family to libass. DirectWrite
// also knows families by names that GDI does not have, such as "Noto Sans
// CJK SC" where each weight is a family of its own to GDI. These are
// missing too.
void AssText::TryHostFont(const wchar_t* family, const STSStyle& style, std::string& name)
{
    if(!*family || wcslen(family)>=LF_FACESIZE) return;
    HostKey key(family,style.fontWeight,style.fItalic,style.charSet);
    const auto cached = hostFonts.find(key);
    if(cached != hostFonts.end())
    {
        if(!cached->second.empty()) name = cached->second;
        return;
    }
    if(hostFonts.size()>=512) return;
    auto& substitute = hostFonts[std::move(key)];
    const HMODULE dll = GetModuleHandleW(L"dwrite.dll");
    if(!dll) return;
    auto create = reinterpret_cast<decltype(&DWriteCreateFactory)>(GetProcAddress(dll,"DWriteCreateFactory"));
    Interface<IDWriteFactory> factory;
    Interface<IDWriteFontCollection> fonts;
    UINT32 index=0;
    BOOL exists=FALSE;
    if(!create || FAILED(create(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory),
                              reinterpret_cast<IUnknown**>(&factory.p))) ||
       FAILED(factory->GetSystemFontCollection(&fonts.p)) ||
       FAILED(fonts->FindFamilyName(family,&index,&exists)) || (exists && Listed(family))) return;

    struct Selected
    {
        HDC dc = CreateCompatibleDC(NULL);
        HFONT font = NULL;
        HGDIOBJ old = NULL;
        ~Selected()
        {
            if(old) SelectObject(dc,old);
            if(font) DeleteObject(font);
            if(dc) DeleteDC(dc);
        }
    } picked;
    LOGFONTW lf = {};
    lf.lfCharSet = (BYTE)style.charSet;
    lf.lfOutPrecision = OUT_TT_PRECIS;
    lf.lfQuality = ANTIALIASED_QUALITY;
    lf.lfWeight = style.fontWeight;
    lf.lfItalic = style.fItalic;
    wcscpy_s(lf.lfFaceName, family);
    if(!picked.dc || !(picked.font = CreateFontIndirectW(&lf)) ||
       !(picked.old = SelectObject(picked.dc,picked.font))) return;
    wchar_t face[LF_FACESIZE] = {};
    if(!GetTextFaceW(picked.dc,LF_FACESIZE,face) || !*face) return;
    if(_wcsicmp(family,face))
    {
        if(hostFallback) name = substitute = Utf8String(face,(int)wcslen(face));
        return;
    }
    // Offsets in a TTC are relative to its collection header. Requesting
    // only the selected face loses that header and any shared tables.
    DWORD table = 't' | ('t' << 8) | ('c' << 16) | ('f' << 24);
    DWORD length = GetFontData(picked.dc,table,0,nullptr,0);
    if(length == GDI_ERROR)
    {
        table = 0;
        length = GetFontData(picked.dc,table,0,nullptr,0);
    }
    if(!length || length > (128u<<20)-hostBytes) return;
    std::vector<char> data(length);
    if(GetFontData(picked.dc,table,0,data.data(),length)!=length) return;
    ass_add_font(library,Utf8String(face,(int)wcslen(face)).c_str(),data.data(),(int)length);
    hostBytes += length;
}
#endif

void AssText::Begin()
{
#ifndef _WIN64
    if(!ready) Start(owner);
#endif
    missing = false;
}

std::shared_ptr<const AssPath> AssText::Shape(const STSStyle& st, const CStringW& text, bool splitRules)
{
    vsfm::Held held(shapeLock);
#ifdef _WIN64
    // Empty frames and valid drawings need no font. Set up the per-track
    // shaper once, under the same lock as glyph lookup and attachment use.
    if(!ready) Start(owner);
#endif
    // During a stagger animation each cluster carries its own piece of
    // the rule. At rest keep the continuous run and its normal cache key.
    splitRules = splitRules && (st.fUnderline || st.fStrikeOut) && !st.fontSpacing &&
                 !st.mod_vert && !st.mod_fontOrient;
    const int flags = (int)st.fItalic | st.fUnderline << 1 | st.fStrikeOut << 2 | int(splitRules) << 3;
    Key key((LPCWSTR)st.fontName, (LPCWSTR)text, st.fontSize, st.fontSpacing, st.fontWeight,
            flags, st.mod_vert, st.mod_fontOrient, st.charSet);
    auto existing = paths.find(key);
    if(existing != paths.end()) return existing->second;
    if(bytes > (32u << 20) || paths.size() >= 8192) { paths.clear(); bytes = 0; }

    const int n = text.GetLength();
    const bool at = st.fontName.GetLength() > 0 && st.fontName[0] == L'@';
    std::string name = Utf8String((LPCWSTR)st.fontName + at, st.fontName.GetLength() - at);
#ifdef _WIN32
    TryHostFont((LPCWSTR)st.fontName + at, st, name);
#endif
    std::vector<VmodLetter> letters;
    std::vector<int> offsets;
    for(int i = 0; i < n;)
    {
        offsets.push_back(i);
        const unsigned c = NextChar(text, i, n);
        int stands = at && c >= 0x02f1;
        if(st.mod_vert)
        {
            stands = Contains(vert::kStand,c) ? 1 : Contains(vert::kForm,c) ? 2 :
                st.mod_vert == 2 && c != '~' && c != 0x2025 && c != 0x2026 && vmod_stands(c);
            if(!letters.empty() && vmod_mark(c)) stands = letters.back().upright;
        }
        letters.push_back({c, stands});
    }

    const int orientation = st.mod_fontOrient % 3600;
    // Match the projection in CText::CText, including its truncation.
    const double angle = orientation * 3.1415926 / 1800;
    AssPath result;
    VmodMetrics metrics = {};
    Collector sink{result, offsets, metrics, angle, st.fontSpacing, orientation!=0, st.mod_vert!=0, splitRules};
    const VmodRun run = {name.c_str(), st.fontSize / 64, st.fontSpacing, (unsigned)st.fontWeight,
                         st.fItalic, st.fUnderline, st.fStrikeOut, at && !st.mod_vert, 0, st.mod_vert, orientation};
    if(st.fontSize > 0 && st.fontSize <= 16384 * 64.0 &&
       vmod_shape(renderer, &run, letters.data(), (int)letters.size(), &metrics, Collector::Emit, &sink))
    {
        sink.Finish();
        result.width = ToInt(sink.Width());
        result.ascent = (ToInt(sink.Grow(metrics.ascent)) + 4) >> 3;
        result.descent = (ToInt(sink.Grow(metrics.descent)) + 4) >> 3;
    }
    else
    {
        if(sink.failed) throw std::bad_alloc();
        if(st.fontSize > 0 && st.fontSize <= 16384 * 64.0)
        {
            missing = true;
#ifndef VMOD_PORTABLE
            vsfm::NoteRefused();
#endif
        }
        return std::make_shared<AssPath>();
    }
    bytes += sizeof(Key) + sizeof(AssPath) + (n + name.size()) * sizeof(wchar_t)
           + result.points.capacity() * sizeof(POINT) + result.types.capacity()
           + result.clusters.capacity() * sizeof(AssPath::Cluster);
    return paths.emplace(std::move(key), std::make_shared<AssPath>(std::move(result))).first->second;
}

} // namespace vsfm
