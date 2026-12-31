#include "stdafx.h"
#include "DrawList.h"
#include "OverlayMix.h"
#include "MadeTags.h"
#include "CanvasClient.h"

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
        if(n && n < _countof(s) && !wcscmp(s, L"trace")) return 2;
        if(n && n < _countof(s) && !wcscmp(s, L"1")) return 1;
        return 0;
    }();
    return mode;
#endif
}

DrawList* DrawList::Current() { return s_list; }
bool DrawList::Wanted()
{
#if VSFM_CANVAS
    // (the GPU gets a frame's pieces from the list)
    const vsfm::gpu::CanvasHost* const canvas = vsfm::gpu::CurrentCanvasHost();
    if(canvas && canvas->Turn()) return true;
#endif
    return Mode() != 0;
}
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
    : m_lineBegins(std::move(lineBegins)), m_newLine(false), m_madeOf(NULL), m_left(0), m_pieces(0), m_others(0), m_direct(0), m_alone(true), m_was(s_list)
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
#if VSFM_WEB_CANVAS
    if(paint.maskOn == 2)
    {
        const void* const matte = Rasterizer::LayerOf(paint.matteName);
        Early(matte);
        if(matte && std::find(m_read.begin(), m_read.end(), matte) == m_read.end()) m_read.push_back(matte);
    }
#endif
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

void DrawList::Then(std::function<void()> what, std::function<bool(vsfm::gpu::CanvasHost&)> onCanvas, const SubPicDesc* onto)
{
    // (it is not of the line that comes next)
    const bool newLine = m_newLine;
    m_newLine = false;
    Entry& e = Add();
    e.then = std::move(what);
    e.onCanvas = std::move(onCanvas);
    if(onto) e.onto.reset(new SubPicDesc(*onto));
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

#if VSFM_CANVAS
// What of it the GPU cannot draw, or NULL where it is worth a look if it can
const char* DrawList::Entry::OffCanvas() const
{
    if(!piece) return onCanvas ? NULL : "a step of its own";
    const Piece& p = *piece;
#if !VSFM_WEB_CANVAS
    if(p.paint.dither) return "dither";
#endif
    // (it is read from the picture before the line)
    if(p.paint.maskOn == 2 && p.paint.matteCard) return "a matte on a card";
    return NULL;
}

// The canvas of the script, if there is one that is ready, for the picture of the first piece it can take
vsfm::gpu::CanvasHost* DrawList::OnCanvas(const std::deque<Entry>& work)
{
    for(const Entry& e : work)
    {
        const SubPicDesc* const to = e.piece ? &e.piece->to : e.onto.get();
        if(!to || e.OffCanvas()) continue;
        vsfm::gpu::CanvasHost* const canvas = vsfm::gpu::CurrentCanvasHost();
        return canvas && canvas->Begin(*to) ? canvas : NULL;
    }
    return NULL;
}
#endif

#if VSFM_WEB_CANVAS
void DrawList::Early(const void* matte)
{
    auto its = [=](const Entry& e) { const SubPicDesc* const to = e.piece ? &e.piece->to : e.onto.get(); return to && to->bits == matte; };
    if(!matte || std::none_of(m_entries.begin(), m_entries.end(), its)) return;
    if(std::find(m_read.begin(), m_read.end(), matte) != m_read.end())
    {
        WorkOff(Layers); // (somebody is still to read it as it was)
        return;
    }
    const Around now = Around::Now();
    const vsfm::made::Scene* const made = Rasterizer::s_madeScene;
    const unsigned dither = Rasterizer::s_ditherAt;
    std::deque<Entry> work, rest;
    bool line = false;
    for(Entry& e : m_entries)
    {
        const bool mine = its(e);
        if(!mine && line) e.newLine = true;
        line = mine && (line || e.newLine);
        (mine ? work : rest).push_back(std::move(e));
    }
    if(line) m_newLine = true;
    m_entries.swap(rest);
    s_list = NULL;
    for(Entry& e : work)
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
        const CRect got = p.word->DrawNow(p.to, p.clip, p.mask, p.at.x, p.at.y, p.colours, p.body, p.border, p.typ, p.paint, p.maskAt, p.blend, p.dither);
        *e.around.glow |= got;
    }
    DrawGlows();
    work.clear();
    m_lineBegins();
    now.Set();
    Rasterizer::s_madeScene = made;
    Rasterizer::s_ditherAt = dither;
    s_list = this;
}
#endif

void DrawList::WorkOff(Reason why)
{
#if VSFM_WEB_CANVAS
    m_read.clear();
#endif
    if(why != End) m_alone = false;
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
        // canvas: where the piece goes in place of the frame. False: it cannot go there
        auto draw = [this](Entry& e, vsfm::gpu::CanvasHost* canvas) -> bool
        {
            if(e.newLine) m_lineBegins();
            e.around.Set();
            if(!e.piece)
            {
#if VSFM_CANVAS
                if(canvas) return e.onCanvas(*canvas);
#endif
                e.then();
                return true;
            }
            Piece& p = *e.piece;
            Rasterizer::s_madeScene = p.made.get();
            const Rasterizer::Borrow with(*p.word, *p.stamp);
            bool done = true;
            const CRect got = p.word->DrawNow(p.to, p.clip, p.mask, p.at.x, p.at.y, p.colours, p.body, p.border, p.typ, p.paint,
                                              p.maskAt, p.blend, p.dither, canvas, &done);
            if(done) *e.around.glow |= got;
            return done;
        };
#if VSFM_CANVAS
        // The pieces that the GPU can draw wait on the canvas until one comes that it cannot, or that looks at the picture
        vsfm::gpu::CanvasHost* const canvas = OnCanvas(back.work);
        size_t first = 0; // of those that wait there
        auto finish = [&](size_t end)
        {
            if(canvas && !canvas->Empty()) canvas->Draw([&]() { for(size_t k = first; k < end; k++) draw(back.work[k], NULL); }, m_alone && end == back.work.size());
            m_alone = false;
            first = end;
        };
        for(size_t i = 0; i < back.work.size(); i++)
        {
            Entry& e = back.work[i];
            const char* off = canvas ? e.OffCanvas() : NULL;
            if(canvas && !off)
            {
                if(e.piece && e.piece->paint.maskOn == 2)
                {
                    // (the matte is read when the piece goes to the canvas)
                    if(canvas->Holds(Rasterizer::LayerOf(e.piece->paint.matteName))) finish(i);
                    DrawGlows();
                }
                if(canvas->Empty()) first = i;
                if(draw(e, canvas)) continue;
                // it may be too much for what waits already
                if(!canvas->Empty())
                {
                    finish(i);
                    if(draw(e, canvas)) continue;
                }
            }
            finish(i);
            m_alone = false;
            if(canvas) canvas->Left(off);
            draw(e, NULL);
        }
        finish(back.work.size());
#else
        for(Entry& e : back.work) draw(e, NULL);
#endif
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
