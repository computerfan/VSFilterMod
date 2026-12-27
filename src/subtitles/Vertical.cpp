#include "stdafx.h"

#ifdef _VSMOD
#include "Vertical.h"
#include "VerticalTable.h"
#include "BigBlocks.h"
#include "LetterSize.h"
#include "../libass/harfbuzz/src/hb.h"
#include <algorithm>
#include <memory>
#include <unordered_map>

namespace vert
{
namespace
{
    // the context of the call under way on this thread: the font asked about is selected into it
    thread_local HDC s_dc = NULL;

    DWORD Swap(DWORD t) { return _byteswap_ulong(t); } // GDI wants a table's name the other way round

    int Get16(const BYTE* p) { return (short)(p[0] << 8 | p[1]); }
    unsigned GetU16(const BYTE* p) { return p[0] << 8 | p[1]; }
    unsigned Get32(const BYTE* p) { return (unsigned)p[0] << 24 | p[1] << 16 | p[2] << 8 | p[3]; }

    bool Read(hb_tag_t tag, DWORD at, void* p, DWORD n)
    {
        return GetFontData(s_dc, Swap(tag), at, p, n) == n;
    }

    hb_blob_t* Table(hb_tag_t tag)
    {
        // the outlines are drawn by GDI, and can be many megabytes
        if(tag == HB_TAG('g', 'l', 'y', 'f') || tag == HB_TAG('l', 'o', 'c', 'a') || tag == HB_TAG('C', 'F', 'F', ' ')
           || tag == HB_TAG('C', 'F', 'F', '2'))
            return NULL;
        const DWORD n = GetFontData(s_dc, Swap(tag), 0, NULL, 0);
        if(n == GDI_ERROR || !n) return NULL;
        char* p = (char*)malloc(n);
        if(!p) return NULL;
        if(GetFontData(s_dc, Swap(tag), 0, p, n) != n)
        {
            free(p);
            return NULL;
        }
        return hb_blob_create(p, n, HB_MEMORY_MODE_WRITABLE, p, free);
    }

    // a font's tables, whatever the size it is used in
    struct Face
    {
        LOGFONT lf;    // with no height
        BYTE sum[4];   // the checksum in its head: another font may come with the same name
        hb_font_t* own;  // as HarfBuzz reads it
        hb_font_t* font; // with the places below
        int upem;
        double axis;   // the middle of a column, above the baseline
        bool vorg, glyf, longLoca;
        std::vector<BYTE> vmtx;
        unsigned nLong; // glyphs with an advance of their own in vmtx
        SRWLOCK lock;
        std::unordered_map<unsigned, bool> forms;

        Face() : own(NULL), font(NULL), upem(0), axis(0), vorg(false), glyf(false), longLoca(false), nLong(0)
        {
            InitializeSRWLock(&lock);
        }
        ~Face()
        {
            hb_font_destroy(font);
            hb_font_destroy(own);
        }

        // how far down the column a glyph goes. One that says nothing sensible, or has no table, takes a full letter
        int Advance(unsigned g) const
        {
            if(!nLong) return upem;
            const size_t at = 4 * (size_t)(g < nLong ? g : nLong - 1);
            if(at + 2 > vmtx.size()) return upem;
            const int a = GetU16(&vmtx[at]);
            return a > 0 && a <= 2 * upem ? a : upem;
        }

        // the top of a glyph's place in the column, above the baseline
        int Top(unsigned g) const
        {
            const int box = (int)floor(axis + 0.5 * upem + 0.5);
            if(!glyf || !nLong) return box;
            const size_t at = g < nLong ? 4 * (size_t)g + 2 : 4 * (size_t)nLong + 2 * (size_t)(g - nLong);
            if(at + 2 > vmtx.size()) return box;
            BYTE l[8], h[10];
            unsigned a, b;
            if(longLoca)
            {
                if(!Read(HB_TAG('l', 'o', 'c', 'a'), 4 * g, l, 8)) return box;
                a = Get32(l), b = Get32(l + 4);
            }
            else
            {
                if(!Read(HB_TAG('l', 'o', 'c', 'a'), 2 * g, l, 4)) return box;
                a = 2 * GetU16(l), b = 2 * GetU16(l + 2);
            }
            if(b < a + 10 || !Read(HB_TAG('g', 'l', 'y', 'f'), a, h, 10)) return box;
            const int top = Get16(h + 8) + Get16(&vmtx[at]);
            return abs(top - box) <= upem ? top : box;
        }

    private:
        Face(const Face&);
        Face& operator=(const Face&);
    };

    hb_blob_t* OnTable(hb_face_t*, hb_tag_t tag, void*) { return Table(tag); }

    // GDI knows the old fonts whose letters are numbered in Big5 or Shift-JIS as well
    hb_bool_t OnGlyph(hb_font_t* f, void*, hb_codepoint_t c, hb_codepoint_t* g, void*)
    {
        if(c > 0xffff) return hb_font_get_nominal_glyph(hb_font_get_parent(f), c, g);
        const wchar_t w = (wchar_t)c;
        WORD i = 0xffff;
        if(GetGlyphIndicesW(s_dc, &w, 1, &i, GGI_MARK_NONEXISTING_GLYPHS) == GDI_ERROR || i == 0xffff) return false;
        *g = i;
        return true;
    }

    hb_position_t OnAdvance(hb_font_t*, void* p, hb_codepoint_t g, void*) { return -((const Face*)p)->Advance(g); }

    hb_bool_t OnOrigin(hb_font_t* f, void* p, hb_codepoint_t g, hb_position_t* x, hb_position_t* y, void*)
    {
        const Face& face = *(const Face*)p;
        hb_font_t* const own = hb_font_get_parent(f);
        hb_position_t vx, vy;
        *x = hb_font_get_glyph_h_advance(own, g) / 2;
        *y = face.vorg && hb_font_get_glyph_v_origin(own, g, &vx, &vy) && abs(vy) <= 2 * face.upem ? vy : face.Top(g);
        return true;
    }

    hb_font_funcs_t* Funcs()
    {
        static hb_font_funcs_t* const funcs = []
        {
            hb_font_funcs_t* const f = hb_font_funcs_create();
            hb_font_funcs_set_nominal_glyph_func(f, OnGlyph, NULL, NULL);
            hb_font_funcs_set_glyph_v_advance_func(f, OnAdvance, NULL, NULL);
            hb_font_funcs_set_glyph_v_origin_func(f, OnOrigin, NULL, NULL);
            hb_font_funcs_make_immutable(f);
            return f;
        }();
        return funcs;
    }

    std::shared_ptr<Face> MakeFace(const LOGFONT& lf, const BYTE* head)
    {
        std::shared_ptr<Face> f(new Face);
        f->lf = lf;
        memcpy(f->sum, head + 8, 4);
        f->upem = GetU16(head + 18);
        if(f->upem < 16 || f->upem > 16384) return NULL;
        f->longLoca = Get16(head + 50) != 0;

        // where the middle of a kanji is: the font's typographic heights are those of its full letter
        BYTE os2[72], vhea[36];
        f->axis = 0.38 * f->upem;
        if(Read(HB_TAG('O', 'S', '/', '2'), 0, os2, sizeof(os2)))
        {
            const int up = Get16(os2 + 68), down = Get16(os2 + 70);
            if(up > down && up - down <= 2 * f->upem) f->axis = 0.5 * (up + down);
        }

        const DWORD n = GetFontData(s_dc, Swap(HB_TAG('v', 'm', 't', 'x')), 0, NULL, 0);
        if(n != GDI_ERROR && n && n <= 4 * 65536 && Read(HB_TAG('v', 'h', 'e', 'a'), 0, vhea, sizeof(vhea)))
        {
            f->vmtx.resize(n);
            f->nLong = Read(HB_TAG('v', 'm', 't', 'x'), 0, &f->vmtx[0], n) ? GetU16(vhea + 34) : 0;
            if(4 * (size_t)f->nLong > f->vmtx.size()) f->nLong = 0;
        }
        const auto has = [](hb_tag_t t)
        {
            const DWORD n = GetFontData(s_dc, Swap(t), 0, NULL, 0);
            return n != GDI_ERROR && n;
        };
        f->vorg = has(HB_TAG('V', 'O', 'R', 'G'));
        f->glyf = has(HB_TAG('g', 'l', 'y', 'f'));

        hb_face_t* const face = hb_face_create_for_tables(OnTable, NULL, NULL);
        hb_face_set_upem(face, f->upem);
        f->own = hb_font_create(face);
        hb_face_destroy(face);
        hb_font_set_scale(f->own, f->upem, f->upem);
        hb_font_make_immutable(f->own);
        f->font = hb_font_create_sub_font(f->own);
        hb_font_set_funcs(f->font, Funcs(), f.get(), NULL);
        hb_font_make_immutable(f->font);
        return f;
    }

    // the last faces used
    struct Kept
    {
        SRWLOCK lock;
        std::vector<std::shared_ptr<Face>> faces;
        Kept() { InitializeSRWLock(&lock); }
    };

    Kept& KeptFaces()
    {
        static Kept kept;
        return kept;
    }

    // the face of the font in s_dc
    std::shared_ptr<Face> GetFace()
    {
        Kept& kept = KeptFaces();
        LOGFONT lf;
        BYTE head[54];
        memset(&lf, 0, sizeof(lf));
        if(!GetObject(GetCurrentObject(s_dc, OBJ_FONT), sizeof(lf), &lf) || !Read(HB_TAG('h', 'e', 'a', 'd'), 0, head, sizeof(head)))
            return NULL;
        lf.lfHeight = lf.lfWidth = lf.lfEscapement = lf.lfOrientation = 0;
        lf.lfUnderline = lf.lfStrikeOut = 0;

        vsfm::Held held(kept.lock);
        for(size_t i = 0; i < kept.faces.size(); i++)
        {
            const std::shared_ptr<Face> f = kept.faces[i];
            if(memcmp(&f->lf, &lf, sizeof(lf)) || memcmp(f->sum, head + 8, 4)) continue;
            kept.faces.erase(kept.faces.begin() + i);
            kept.faces.push_back(f);
            return f;
        }
        const std::shared_ptr<Face> f = MakeFace(lf, head);
        if(!f) return NULL;
        if(kept.faces.size() >= 32) kept.faces.erase(kept.faces.begin());
        kept.faces.push_back(f);
        return f;
    }

    struct Buffer
    {
        hb_buffer_t* const b;
        Buffer() : b(hb_buffer_create()) {}
        ~Buffer() { hb_buffer_destroy(b); }
    };

    void Shape(const Face& f, hb_buffer_t* b, const wchar_t* s, size_t n, size_t at, size_t len)
    {
        hb_buffer_add_utf16(b, (const uint16_t*)s, (int)n, (unsigned)at, (int)len);
        hb_buffer_guess_segment_properties(b);
        hb_buffer_set_direction(b, HB_DIRECTION_TTB); // brings in the font's 'vert'
        hb_buffer_set_language(b, hb_language_from_string("und", -1)); // not that of the computer
        hb_shape(f.font, b, NULL, 0);
    }

    // whether the font has another form of the character for vertical text
    bool HasForm(Face& f, unsigned c, const wchar_t* s, size_t len)
    {
        {
            vsfm::HeldShared held(f.lock);
            const auto it = f.forms.find(c);
            if(it != f.forms.end()) return it->second;
        }
        hb_codepoint_t plain;
        bool has = false;
        if(hb_font_get_nominal_glyph(f.font, c, &plain))
        {
            Buffer b;
            Shape(f, b.b, s, len, 0, len);
            unsigned n = 0;
            const hb_glyph_info_t* const g = hb_buffer_get_glyph_infos(b.b, &n);
            has = n == 1 && g[0].codepoint != plain;
        }
        vsfm::Held held(f.lock);
        f.forms[c] = has;
        return has;
    }

    template<size_t N> bool In(const Range (&r)[N], unsigned c)
    {
        const Range* const e = r + N;
        const Range* const i = std::upper_bound(r, e, c, [](unsigned v, const Range& q) { return v < q.first; });
        return i != r && c <= (i - 1)->last;
    }

    bool Stands(Face& f, int mode, unsigned c, const wchar_t* s, size_t len)
    {
        if(In(kStand, c)) return true;
        if(In(kForm, c)) return HasForm(f, c, s, len);
        if(mode != 2 || c == L'~' || c == 0x2025 || c == 0x2026) return false;
        hb_unicode_funcs_t* const u = hb_unicode_funcs_get_default();
        switch(hb_unicode_general_category(u, c))
        {
        // what opens, closes or joins goes along the line, and there is nothing to see of a space
        case HB_UNICODE_GENERAL_CATEGORY_OPEN_PUNCTUATION:
        case HB_UNICODE_GENERAL_CATEGORY_CLOSE_PUNCTUATION:
        case HB_UNICODE_GENERAL_CATEGORY_INITIAL_PUNCTUATION:
        case HB_UNICODE_GENERAL_CATEGORY_FINAL_PUNCTUATION:
        case HB_UNICODE_GENERAL_CATEGORY_DASH_PUNCTUATION:
        case HB_UNICODE_GENERAL_CATEGORY_SPACE_SEPARATOR:
        case HB_UNICODE_GENERAL_CATEGORY_LINE_SEPARATOR:
        case HB_UNICODE_GENERAL_CATEGORY_PARAGRAPH_SEPARATOR:
        case HB_UNICODE_GENERAL_CATEGORY_CONTROL:
        case HB_UNICODE_GENERAL_CATEGORY_FORMAT:
            return false;
        default:
            break;
        }
        // letters that join, such as the Arabic ones, cannot stand one under the other
        const hb_script_t script = hb_unicode_script(u, c);
        return script != HB_SCRIPT_MONGOLIAN && script != HB_SCRIPT_PHAGS_PA
               && hb_script_get_horizontal_direction(script) != HB_DIRECTION_RTL;
    }

    bool IsMark(unsigned c)
    {
        const hb_unicode_general_category_t g = hb_unicode_general_category(hb_unicode_funcs_get_default(), c);
        return g == HB_UNICODE_GENERAL_CATEGORY_NON_SPACING_MARK || g == HB_UNICODE_GENERAL_CATEGORY_SPACING_MARK
               || g == HB_UNICODE_GENERAL_CATEGORY_ENCLOSING_MARK || c == 0x200c || c == 0x200d
               || (c >= 0x1f3fb && c <= 0x1f3ff);
    }

    struct InDC
    {
        InDC(HDC dc) { s_dc = dc; }
        ~InDC() { s_dc = NULL; }
    };
}

void Forget()
{
    Kept& kept = KeptFaces();
    vsfm::Held held(kept.lock);
    kept.faces.clear();
}

bool Place(HDC dc, int mode, const wchar_t* s, size_t n, double spacing, double grow, std::vector<Part>& parts, double& width)
{
    parts.clear();
    width = 0;
    const InDC in(dc);
    const std::shared_ptr<Face> face = GetFace();
    TEXTMETRIC tm;
    if(!face || !GetTextMetrics(dc, &tm)) return false;
    Face& f = *face;
    const double em = (tm.tmHeight - tm.tmInternalLeading) * grow, k = em / f.upem, ascent = tm.tmAscent * grow;

    // the letters, each with the marks on it, and which of them stand
    struct Letter { size_t at, n; bool stands; };
    std::vector<Letter> letters;
    for(size_t i = 0; i < n;)
    {
        size_t len = 1;
        unsigned c = s[i];
        if(IS_HIGH_SURROGATE(s[i]) && i + 1 < n && IS_LOW_SURROGATE(s[i + 1]))
        {
            len = 2;
            c = 0x10000 + ((s[i] - 0xd800) << 10) + (s[i + 1] - 0xdc00);
        }
        if(!letters.empty() && IsMark(c)) letters.back().n += len;
        else
        {
            const Letter l = { i, len, Stands(f, mode, c, s + i, len) };
            letters.push_back(l);
        }
        i += len;
    }

    double x = 0; // along the line, which is down the column
    for(size_t i = 0; i < letters.size();)
    {
        size_t j = i + 1;
        while(j < letters.size() && letters[j].stands == letters[i].stands) j++;
        const size_t at = letters[i].at, end = letters[j - 1].at + letters[j - 1].n;
        if(!letters[i].stands)
        {
            // as in a line without the tag: in one go, or letter by letter where there is a spacing
            for(size_t q = i; q < j; q = spacing ? q + 1 : j)
            {
                const size_t a = letters[q].at, len = spacing ? letters[q].n : end - at;
                SIZE extent;
                if(!GetTextExtentPoint32W(dc, s + a, (int)len, &extent)) return false;
                const double to = x + vsfm::Grown(extent.cx, grow) + (int)spacing;
                const Part p = { a, len, -1, false, x, 0, x, to };
                parts.push_back(p);
                x = to;
            }
            i = j;
            continue;
        }

        Buffer b;
        Shape(f, b.b, s, n, at, end - at);
        unsigned count = 0;
        const hb_glyph_info_t* const g = hb_buffer_get_glyph_infos(b.b, &count);
        const hb_glyph_position_t* const p = hb_buffer_get_glyph_positions(b.b, NULL);
        if(!hb_buffer_allocation_successful(b.b)) return false;
        for(unsigned q = 0; q < count;)
        {
            unsigned r = q + 1;
            while(r < count && g[r].cluster == g[q].cluster) r++;
            const size_t a = g[q].cluster, next = r < count ? g[r].cluster : end;
            const size_t len = next > a ? next - a : 1;
            bool missing = false;
            for(unsigned v = q; v < r; v++) missing = missing || !g[v].codepoint;
            if(missing)
            {
                // GDI may still find it in another font
                SIZE extent;
                if(!GetTextExtentPoint32W(dc, s + a, (int)len, &extent)) return false;
                const Part t = { a, len, -1, true, x + (f.axis + 0.5 * f.upem) * k - ascent,
                                 ascent - f.axis * k + 0.5 * vsfm::Grown(extent.cx, grow), x, x + em };
                parts.push_back(t);
                x += em;
            }
            else
                for(unsigned v = q; v < r; v++)
                {
                    const double to = x - p[v].y_advance * k;
                    const Part t = { a, len, (int)g[v].codepoint, true, x - p[v].y_offset * k - ascent,
                                     ascent - (f.axis + p[v].x_offset) * k, x, to };
                    parts.push_back(t);
                    x = to;
                }
            x += (int)spacing;
            if(spacing) parts.back().to = x;
            q = r;
        }
        i = j;
    }
    width = x;
    return true;
}
}
#endif
