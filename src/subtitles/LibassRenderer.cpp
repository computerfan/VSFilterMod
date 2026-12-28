#include "stdafx.h"
#include <emmintrin.h>
#include <string>
#include "LibassRenderer.h"
#include "Refused.h"
extern "C"
{
#include "../libass/libass/ass.h"
}

static std::string Utf8(const CStringW& s)
{
    std::string r;
    const int n = WideCharToMultiByte(CP_UTF8, 0, s, s.GetLength(), NULL, 0, NULL, NULL);
    if(n > 0)
    {
        r.resize(n);
        WideCharToMultiByte(CP_UTF8, 0, s, s.GetLength(), &r[0], n, NULL, NULL);
    }
    return r;
}

static void FromWide(std::vector<char>& b, const wchar_t* w, int n)
{
    std::vector<char> r;
    const int len = n > 0 ? WideCharToMultiByte(CP_UTF8, 0, w, n, NULL, 0, NULL, NULL) : 0;
    if(len > 0)
    {
        r.resize(len);
        WideCharToMultiByte(CP_UTF8, 0, w, n, &r[0], len, NULL, NULL);
    }
    b.swap(r);
}

// A file's bytes made UTF-8, which is all libass reads without iconv: from UTF-16 where it begins with its mark, and
// from the system's code page where it is not UTF-8 already.
static void MakeUtf8(std::vector<char>& b)
{
    const size_t n = b.size();
    const BYTE* p = n ? (const BYTE*)&b[0] : NULL;
    if(n >= 2 && ((p[0] == 0xff && p[1] == 0xfe) || (p[0] == 0xfe && p[1] == 0xff)))
    {
        std::vector<wchar_t> w(n / 2 - 1);
        for(size_t i = 0; i < w.size(); i++)
        {
            const BYTE* q = p + 2 + i * 2;
            w[i] = p[0] == 0xff ? (wchar_t)(q[0] | q[1] << 8) : (wchar_t)(q[1] | q[0] << 8);
        }
        FromWide(b, w.empty() ? NULL : &w[0], (int)w.size());
        return;
    }
    if(!n || (n >= 3 && p[0] == 0xef && p[1] == 0xbb && p[2] == 0xbf)) return;
    if(MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, &b[0], (int)n, NULL, 0) > 0) return;
    const int len = MultiByteToWideChar(CP_ACP, 0, &b[0], (int)n, NULL, 0);
    if(len <= 0) return;
    std::vector<wchar_t> w(len);
    MultiByteToWideChar(CP_ACP, 0, &b[0], (int)n, &w[0], len);
    FromWide(b, &w[0], len);
}

// The HTML tags of the other formats, which this filter's own renderer reads as it draws, as ASS tags. style: the line's.
static CStringW HtmlToTags(const CStringW& s, const STSStyle* style)
{
    static const struct { LPCWSTR tag, on, off; } simple[] =
    {
        {L"b", L"{\\b1}", L"{\\b}"}, {L"strong", L"{\\b1}", L"{\\b}"}, {L"i", L"{\\i1}", L"{\\i}"}, {L"em", L"{\\i1}", L"{\\i}"},
        {L"u", L"{\\u1}", L"{\\u}"}, {L"s", L"{\\s1}", L"{\\s}"}, {L"strike", L"{\\s1}", L"{\\s}"}, {L"del", L"{\\s1}", L"{\\s}"},
        {L"font", L"", L"{\\fn\\fs\\1c\\3c\\4c\\bord\\shad}"}, {L"text", L"", L""},
    };
    CStringW out;
    double size = style ? (double)style->fontSize : 18;
    for(int i = 0, n = s.GetLength(); i < n; )
    {
        const wchar_t c = s[i];
        const int end = c == L'{' ? s.Find(L'}', i) : c == L'<' ? s.Find(L'>', i) : -1;
        if(end < 0)
        {
            out += c;
            i++;
            continue;
        }
        const int start = i;
        const CStringW whole = s.Mid(i, end + 1 - i);
        i = end + 1;
        CStringW t = whole.Mid(1, whole.GetLength() - 2);
        if(c == L'{' || t.IsEmpty())
        {
            out += whole;
            continue;
        }
        if(!t.Left(3).Compare(L"!--")) continue;
        const bool closing = t[0] == L'/';
        t.Trim(L" /");
        int k = t.Find(L' ');
        if(k < 0) k = t.GetLength();
        const CStringW name = t.Left(k).MakeLower();
        t = t.Mid(k).Trim();
        int m = 0;
        while(m < _countof(simple) && name != simple[m].tag) m++;
        if(m == _countof(simple)) // no tag: a mere <
        {
            out += c;
            i = start + 1;
            continue;
        }
        out += closing ? simple[m].off : simple[m].on;
        if(name != L"font" || closing)
        {
            if(name == L"font" && style) size = style->fontSize;
            continue;
        }
        while((k = t.Find(L'=')) > 0)
        {
            const CStringW attrib = t.Left(k).Trim().MakeLower();
            t = t.Mid(k + 1).TrimLeft();
            const bool quoted = !t.IsEmpty() && t[0] == L'"';
            if(quoted) t = t.Mid(1);
            k = t.Find(quoted ? L'"' : L' ');
            if(k < 0) k = t.GetLength();
            const CStringW value = t.Left(k).Trim();
            t = t.Mid(k + 1);
            if(value.IsEmpty()) continue;

            CStringW tag;
            const wchar_t* color = attrib == L"color" ? L"1c" : attrib == L"outline-color" ? L"3c" : attrib == L"shadow-color" ? L"4c" : NULL;
            if(attrib == L"face") tag.Format(L"{\\fn%s}", (LPCWSTR)value);
            else if(attrib == L"size")
            {
                const long v = wcstol(value, NULL, 10);
                size = value[0] == L'+' || value[0] == L'-' ? size + v : v;
                if(size > 0) tag.Format(L"{\\fs%g}", size);
            }
            else if(attrib == L"outline-level") tag.Format(L"{\\bord%ld}", wcstol(value, NULL, 10));
            else if(attrib == L"shadow-level") tag.Format(L"{\\shad%ld}", wcstol(value, NULL, 10));
            else if(color)
            {
                const CString key = CString(value).TrimLeft('#');
                DWORD v;
                if(!g_colors.Lookup(CString(key).MakeLower(), v) && !(v = _tcstoul(key, NULL, 16))) v = 0xffffff;
                tag.Format(L"{\\%s&H%02X%02X%02X&}", color, v & 0xff, v >> 8 & 0xff, v >> 16 & 0xff);
            }
            out += tag;
        }
    }
    return out;
}

static void Quiet(int, const char*, va_list, void*)
{
}

CLibassRenderer::CLibassRenderer()
    : m_library(NULL), m_renderer(NULL), m_track(NULL), m_fromText(false), m_stale(true), m_given(0), m_inText(0)
    , m_again(false), m_frame(0, 0), m_video(0, 0, 0, 0), m_storage(0, 0)
{
}

CLibassRenderer::~CLibassRenderer()
{
    Stop();
}

void CLibassRenderer::Stop()
{
    if(m_track) ass_free_track(m_track);
    if(m_renderer) ass_renderer_done(m_renderer);
    if(m_library) ass_library_done(m_library);
    m_track = NULL;
    m_renderer = NULL;
    m_library = NULL;
    m_frame = CSize(0, 0);
}

void CLibassRenderer::Forget()
{
    if(m_renderer) ass_renderer_done(m_renderer);
    m_renderer = NULL;
    m_frame = CSize(0, 0);
}

bool CLibassRenderer::Start()
{
    if(m_renderer) return true;
    if(!m_library)
    {
        if(!(m_library = ass_library_init())) return false;
        ass_set_message_cb(m_library, Quiet, NULL);
        ass_set_extract_fonts(m_library, 1); // the fonts in the script
    }
    if(!(m_renderer = ass_renderer_init(m_library))) return false;
    // a font that is not there becomes Arial, as in this filter's own renderer
    ass_set_fonts(m_renderer, NULL, "Arial", ASS_FONTPROVIDER_AUTODETECT, NULL, 0);
    return true;
}

void CLibassRenderer::Clear()
{
    Stop(); // the script's fonts go with the library
    m_text.clear();
    m_fromText = false;
    m_stale = true;
    m_given = m_inText = 0;
    m_again = false;
}

void CLibassRenderer::SetFile(LPCTSTR path, size_t count)
{
    Clear();
    const HANDLE f = CreateFile(path, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, NULL,
                                OPEN_EXISTING, FILE_FLAG_SEQUENTIAL_SCAN, NULL);
    if(f == INVALID_HANDLE_VALUE) return;
    LARGE_INTEGER size;
    if(GetFileSizeEx(f, &size) && size.QuadPart > 0 && size.QuadPart < 0x7fff0000)
    {
        std::vector<char> b((size_t)size.QuadPart);
        DWORD got = 0;
        if(ReadFile(f, &b[0], (DWORD)b.size(), &got, NULL) && got == b.size())
        {
            MakeUtf8(b);
            m_text.swap(b);
            m_fromText = !m_text.empty();
            m_inText = m_fromText ? count : 0;
        }
    }
    CloseHandle(f);
}

void CLibassRenderer::Changed(size_t count)
{
    if(!m_fromText) m_stale = true;
    if(count < m_given) m_again = true; // (more may have come by the next frame)
}

// The track, with what the file holds; or, for a script that is not ASS, with the script object's styles
bool CLibassRenderer::MakeTrack(CSimpleTextSubtitle& sts)
{
    if(m_track) ass_free_track(m_track);
    m_track = NULL;
    if(m_fromText)
    {
        const long was = vsfm::Refused();
        m_track = ass_read_memory(m_library, &m_text[0], m_text.size(), NULL);
        if(vsfm::Refused() != was) return false; // it may lack lines: read again for the next frame
        std::vector<char>().swap(m_text);
        m_given = m_inText;
        return m_track != NULL;
    }

    CStringW s;
    s.Format(L"[Script Info]\nScriptType: v4.00+\nPlayResX: %d\nPlayResY: %d\nWrapStyle: %d\nScaledBorderAndShadow: %s\n"
             L"\n[V4+ Styles]\nFormat: Name, Fontname, Fontsize, PrimaryColour, SecondaryColour, OutlineColour, BackColour, "
             L"Bold, Italic, Underline, StrikeOut, ScaleX, ScaleY, Spacing, Angle, BorderStyle, Outline, Shadow, Alignment, "
             L"MarginL, MarginR, MarginV, Encoding\n",
             sts.m_dstScreenSize.cx, sts.m_dstScreenSize.cy, sts.m_defaultWrapStyle, sts.m_fScaledBAS ? L"yes" : L"no");
    std::string head = Utf8(s);
    POSITION pos = sts.m_styles.GetStartPosition();
    while(pos)
    {
        CString key;
        STSStyle* y;
        sts.m_styles.GetNextAssoc(pos, key, y);
        DWORD c[4];
        for(int i = 0; i < 4; i++) c[i] = (y->colors[i] & 0xffffff) | (DWORD)y->alpha[i] << 24;
        s.Format(L"Style: %s,%s,%g,&H%08X,&H%08X,&H%08X,&H%08X,%d,%d,%d,%d,%g,%g,%g,%g,%d,%g,%g,%d,%d,%d,%d,%d\n",
                 (LPCWSTR)CStringW(key), (LPCWSTR)CStringW(y->fontName), (double)y->fontSize, c[0], c[1], c[2], c[3],
                 y->fontWeight > FW_NORMAL ? -1 : 0, y->fItalic ? -1 : 0, y->fUnderline ? -1 : 0, y->fStrikeOut ? -1 : 0,
                 (double)y->fontScaleX, (double)y->fontScaleY, (double)y->fontSpacing, (double)y->fontAngleZ,
                 y->borderStyle == 1 ? 3 : 1, (double)y->outlineWidthY, (double)y->shadowDepthY, y->scrAlignment,
                 (int)y->marginRect.left, (int)y->marginRect.right, (int)(y->marginRect.top + y->marginRect.bottom) / 2,
                 y->charSet);
        head += Utf8(s);
    }
    head += "\n[Events]\nFormat: Layer, Start, End, Style, Name, MarginL, MarginR, MarginV, Effect, Text\n";
    m_track = ass_read_memory(m_library, &head[0], head.size(), NULL);
    m_given = 0;
    return m_track != NULL;
}

// The lines the track does not have yet: all of a script that is not ASS, and those that come while a film plays
void CLibassRenderer::GiveLines(CSimpleTextSubtitle& sts, double fps)
{
    const size_t n = sts.GetCount();
    if(m_again || n < m_given)
    {
        ass_flush_events(m_track);
        m_given = 0;
        m_again = false;
    }
    for(; m_given < n; m_given++)
    {
        const STSEntry& e = sts.GetAt(m_given);
        const int start = sts.TranslateStart((int)m_given, fps), end = sts.TranslateEnd((int)m_given, fps);
        if(end <= start) continue;
        const int id = ass_alloc_event(m_track);
        if(id < 0) return;

        std::string style = Utf8(CStringW(e.style));
        style.erase(0, min(style.find_first_not_of('*'), style.size()));
        int k = m_track->n_styles - 1;
        while(k >= 0 && _stricmp(m_track->styles[k].Name, style.c_str())) k--;
        if(k < 0) k = m_track->default_style;

        CStringW text = sts.GetStrW((int)m_given, true);
        text.Replace(L"\r", L"");
        text.Replace(L"\n", L"\\N");
        if(!m_fromText)
        {
            STSStyle* y = NULL;
            if(!sts.m_styles.Lookup(e.style, y)) y = NULL;
            text = HtmlToTags(text, y);
        }

        ASS_Event& v = m_track->events[id];
        v.Start = start;
        v.Duration = end - start;
        v.ReadOrder = e.readorder;
        v.Layer = e.layer;
        v.Style = k;
        v.MarginL = e.marginRect.left;
        v.MarginR = e.marginRect.right;
        v.MarginV = (e.marginRect.top + e.marginRect.bottom) / 2;
        v.Name = _strdup(Utf8(CStringW(e.actor)).c_str());
        v.Effect = _strdup(Utf8(CStringW(e.effect)).c_str());
        v.Text = _strdup(Utf8(text).c_str());
    }
}

// (x, 16 bits) / 255, rounded; x up to 255 * 255
static __forceinline __m128i Div255(__m128i x)
{
    x = _mm_add_epi16(x, _mm_set1_epi16(128));
    return _mm_srli_epi16(_mm_add_epi16(x, _mm_srli_epi16(x, 8)), 8);
}

// One picture of libass's, a mask in one colour, onto the frame: its alpha, like this filter's own renderer's, tells
// how much of what is behind still shows
static void Blend(const SubPicDesc& spd, const ASS_Image* p, bool black, CRect& box)
{
    CRect r(p->dst_x, p->dst_y, p->dst_x + p->w, p->dst_y + p->h);
    r &= CRect(0, 0, spd.w, spd.h);
    const int op = 255 - (p->color & 0xff);
    if(r.IsRectEmpty() || !op) return;
    box |= r;

    const BYTE cr = black ? 0 : (BYTE)(p->color >> 24), cg = black ? 0 : (BYTE)(p->color >> 16),
               cb = black ? 0 : (BYTE)(p->color >> 8);
    const __m128i zero = _mm_setzero_si128(), full = _mm_set1_epi16(255), opacity = _mm_set1_epi16((short)op);
    const __m128i color = _mm_set_epi16(0, cr, cg, cb, 0, cr, cg, cb);
    for(int y = r.top; y < r.bottom; y++)
    {
        const BYTE* m = p->bitmap + (ptrdiff_t)(y - p->dst_y) * p->stride + (r.left - p->dst_x);
        BYTE* d = (BYTE*)spd.bits + (ptrdiff_t)y * spd.pitch + (ptrdiff_t)r.left * 4;
        const int w = r.Width();
        int x = 0;
        for(; x + 4 <= w; x += 4)
        {
            int four;
            memcpy(&four, m + x, 4);
            if(!four) continue;
            __m128i a = Div255(_mm_mullo_epi16(_mm_unpacklo_epi8(_mm_cvtsi32_si128(four), zero), opacity));
            a = _mm_unpacklo_epi16(a, a);
            const __m128i a0 = _mm_unpacklo_epi32(a, a), a1 = _mm_unpackhi_epi32(a, a);
            const __m128i o = _mm_loadu_si128((const __m128i*)(d + x * 4));
            const __m128i o0 = _mm_add_epi16(_mm_mullo_epi16(_mm_unpacklo_epi8(o, zero), _mm_sub_epi16(full, a0)),
                                             _mm_mullo_epi16(color, a0));
            const __m128i o1 = _mm_add_epi16(_mm_mullo_epi16(_mm_unpackhi_epi8(o, zero), _mm_sub_epi16(full, a1)),
                                             _mm_mullo_epi16(color, a1));
            _mm_storeu_si128((__m128i*)(d + x * 4), _mm_packus_epi16(Div255(o0), Div255(o1)));
        }
        for(; x < w; x++)
        {
            if(!m[x]) continue;
            const __m128i a = _mm_shufflelo_epi16(Div255(_mm_mullo_epi16(_mm_cvtsi32_si128(m[x]), opacity)), 0);
            const __m128i o = _mm_unpacklo_epi8(_mm_cvtsi32_si128(*(const int*)(d + x * 4)), zero);
            const __m128i n = _mm_add_epi16(_mm_mullo_epi16(o, _mm_sub_epi16(full, a)), _mm_mullo_epi16(color, a));
            *(int*)(d + x * 4) = _mm_cvtsi128_si32(_mm_packus_epi16(Div255(n), zero));
        }
    }
}

HRESULT CLibassRenderer::Render(CSimpleTextSubtitle& sts, SubPicDesc& spd, REFERENCE_TIME rt, double fps, bool black,
                                RECT& bbox, CSize film)
{
    CRect box(0, 0, 0, 0);
    bbox = box;
    if(spd.bpp != 32 || !spd.bits) return E_INVALIDARG; // (whatever its type: a subpicture for YUV video is made of RGB first)
    if(!Start()) return E_OUTOFMEMORY;
    if(m_stale || !m_track)
    {
        if(!MakeTrack(sts)) return E_FAIL;
        m_stale = false;
    }
    const long was = vsfm::Refused();
    GiveLines(sts, fps);
    if(vsfm::Refused() != was) m_again = true;

    const CSize frame(spd.w, spd.h);
    const CRect video(spd.vidrect);
    // libass counts blurs in pixels of the video itself
    const CSize storage = film.cx > 0 ? film : video.Size();
    if(frame != m_frame || video != m_video || storage != m_storage)
    {
        ass_set_frame_size(m_renderer, frame.cx, frame.cy);
        ass_set_margins(m_renderer, video.top, frame.cy - video.bottom, video.left, frame.cx - video.right);
        ass_set_storage_size(m_renderer, storage.cx, storage.cy);
        m_frame = frame;
        m_video = video;
        m_storage = storage;
    }

    for(const ASS_Image* p = ass_render_frame(m_renderer, m_track, rt / 10000, NULL); p; p = p->next)
        Blend(spd, p, black, box);
    bbox = box;
    return box.IsRectEmpty() ? S_FALSE : S_OK;
}
