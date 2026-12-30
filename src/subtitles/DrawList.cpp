#include "stdafx.h"
#include "DrawList.h"
#include "OverlayMix.h"
#include "MadeTags.h"

static thread_local DrawList* s_list = NULL;
static const long long kMostLeft = 256LL << 20; // of bitmaps that words have left to a list, bytes

// 0: off, 1: on, 2: on and counted
static int Mode()
{
#ifdef VMOD_PORTABLE
    return 0;
#else
    static const int mode = []()
    {
        wchar_t s[8];
        const DWORD n = GetEnvironmentVariableW(L"VSFILTERMOD_LIST", s, _countof(s));
        if(!n || n >= _countof(s)) return 0;
        return !wcscmp(s, L"1") ? 1 : !wcscmp(s, L"trace") ? 2 : 0;
    }();
    return mode;
#endif
}

DrawList* DrawList::Current() { return s_list; }
bool DrawList::Wanted() { return Mode() != 0; }
DrawList::Pause::Pause() : was(s_list) { s_list = NULL; }
DrawList::Pause::~Pause() { s_list = was; }

void DrawList::Around::Set() const
{
    Rasterizer::s_hdrPass = hdrPass;
    SetBlendIsolated(isolated);
    SetGlowBox(glow);
}

DrawList::Around DrawList::Around::Now()
{
    const Around a = { Rasterizer::s_hdrPass, BlendIsolated(), GlowBox() };
    return a;
}

DrawList::DrawList(std::function<void()> lineBegins)
    : m_lineBegins(std::move(lineBegins)), m_newLine(false), m_madeOf(NULL), m_left(0), m_pieces(0), m_others(0), m_direct(0), m_was(s_list)
{
    for(unsigned& n : m_early) n = 0;
    s_list = this;
}

DrawList::~DrawList()
{
    s_list = m_was;
#ifndef VMOD_PORTABLE
    if(Mode() != 2) return;
    static const char* const why[Reasons] = { "", "layers", "video", "softclip", "drawings", "caster", "memory" };
    char text[320];
    int n = sprintf_s(text, "VSFM list pieces=%u others=%u direct=%u", (unsigned)m_pieces, (unsigned)m_others, (unsigned)m_direct);
    for(int k = End + 1; k < Reasons; k++)
        if(m_early[k]) n += sprintf_s(text + n, sizeof(text) - n, " %s=%u", why[k], m_early[k]);
    n += sprintf_s(text + n, sizeof(text) - n, "\n");
    OutputDebugStringA(text);
    const HANDLE err = GetStdHandle(STD_ERROR_HANDLE);
    DWORD written;
    if(err && err != INVALID_HANDLE_VALUE) WriteFile(err, text, (DWORD)n, &written, NULL);
#endif
}

DrawList::Entry& DrawList::Add()
{
    m_entries.emplace_back();
    Entry& e = m_entries.back();
    e.around = Around::Now();
    e.newLine = m_newLine;
    m_newLine = false;
    return e;
}

bool DrawList::Put(Rasterizer& word, const SubPicDesc& to, const CRect& clip, BYTE* mask, CPoint at, const DWORD* colours, bool body,
                   bool border, int typ, const MOD_GRADIENT& paint, const MOD_MOVEVC& maskAt, MOD_BLEND blend, unsigned dither)
{
    const vsfm::made::Scene* const scene = Rasterizer::s_madeScene;
    const Reason early = maskAt.tiles ? SoftClip : scene && (scene->video || scene->late) ? Video : m_left > kMostLeft ? Memory : End;
    if(early != End) WorkOff(early);
    if(early == SoftClip || early == Video)
    {
        m_direct++;
        return false;
    }
    if(scene && scene != m_madeOf)
    {
        m_made = std::make_shared<vsfm::made::Scene>(*scene);
        m_madeOf = scene;
    }
    std::unique_ptr<Piece> p(new Piece);
    p->word = &word;
    p->stamp = word.Lend();
    p->to = to;
    p->clip = clip;
    p->mask = mask;
    p->at = at;
    memcpy(p->colours, colours, sizeof(p->colours));
    p->body = body;
    p->border = border;
    p->typ = typ;
    p->paint = paint;
    p->maskAt = maskAt;
    p->blend = blend;
    p->dither = dither;
    if(scene) p->made = m_made;
    Add().piece = std::move(p);
    m_pieces++;
    return true;
}

void DrawList::Then(std::function<void()> what)
{
    // (it is not of the line that comes next)
    const bool newLine = m_newLine;
    m_newLine = false;
    Add().then = std::move(what);
    m_newLine = newLine;
    m_others++;
}

void DrawList::NextLine()
{
    m_madeOf = NULL;
    m_made.reset();
    if(m_entries.empty()) m_lineBegins();
    else m_newLine = true;
}

void DrawList::WorkOff(Reason why)
{
    if(!m_entries.empty())
    {
        if(why != End) m_early[why]++;
        // what holds now holds again after it, also where the memory runs out
        struct Back
        {
            DrawList& list;
            const Around now;
            const vsfm::made::Scene* const made;
            const unsigned dither;
            std::deque<Entry> work;
            explicit Back(DrawList& l) : list(l), now(Around::Now()), made(Rasterizer::s_madeScene), dither(Rasterizer::s_ditherAt)
            {
                work.swap(l.m_entries);
                s_list = NULL;
            }
            ~Back()
            {
                work.clear();
                list.m_left = 0;
                now.Set();
                Rasterizer::s_madeScene = made;
                Rasterizer::s_ditherAt = dither;
                s_list = &list;
            }
        } back(*this);
        for(Entry& e : back.work)
        {
            if(e.newLine) m_lineBegins();
            e.around.Set();
            if(!e.piece)
            {
                e.then();
                continue;
            }
            Piece& p = *e.piece;
            Rasterizer::s_madeScene = p.made.get();
            const Rasterizer::Borrow with(*p.word, *p.stamp);
            *e.around.glow |= p.word->DrawNow(p.to, p.clip, p.mask, p.at.x, p.at.y, p.colours, p.body, p.border, p.typ, p.paint,
                                              p.maskAt, p.blend, p.dither);
        }
    }
    if(m_newLine)
    {
        m_newLine = false;
        m_lineBegins();
    }
}

void DrawList::Drop()
{
    m_entries.clear();
    m_newLine = false;
    m_left = 0;
}
