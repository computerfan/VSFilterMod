#include "stdafx.h"
#include "CanvasClient.h"
#if VSFM_CANVAS
#include "CanvasPasses.h"
#include "GlassProtocol.h"
#include "LensSteps.h"
#include "Rasterizer.h"
#if VSFM_WEB_CANVAS
#include "WebSession.h"
#else
#include "ComputeSession.h"
#endif
#include "Parallel.h"
#include <bitset>
#include <cstdarg>
#include <new>
#include <unordered_map>

namespace vsfm {
namespace gpu {

struct CanvasClient : Channel<canvas::Header>
{
    // A bitmap of a word, whose letters, border and shadow all take their coverage from it. used: the part they need
    struct Sheet { const BYTE* bits; int pitch; CRect used; uint32_t at; };
    // sheet: or -1 to -3, and piece.cover says which glow it is, which rays, or which of those behind a lens. -4: a layer.
    // picture: where it goes. of: which one the layer is
    struct Waiting { canvas::Piece piece; int sheet; CPoint from; int picture, of; };
    struct Glow : GlowShape
    {
        std::vector<int> pieces; // of lights
        float strength;          // of its first piece; the others are brought to it
        bool shares;
        Glow(const GlowShape& shape, float k, bool s) : GlowShape(shape), strength(k), shares(s) {}
        bool like(const Glow& g) const { return shares == g.shares && GlowShape::like(g); }
        RECT At() const { return region(box, pieces.size() > 1); }
        canvas::GlowPlan Plan() const
        {
            const RECT r = At();
            return canvas::GlowPlan{ r.right - r.left, r.bottom - r.top, N, kernel(), {} };
        }
    };
    struct Rays
    {
        canvas::RaysPlan plan;
        RaysPath path;
        CRect whole;            // where they can be
        int x, y;               // the first pixel of all cells, counted on the letters
        canvas::Box from;       // the pixels of the letters that count
        uint32_t steps;         // where they are in data[]
        size_t letters;         // the piece they are of
        bool lamp;              // they are those of a lamp behind the card, with these numbers
        float numbers[COverlayLit::RayNumbers];
        uint32_t lampAt;
        float u() const { return plan.u * plan.cell; } // the source, pixels from the corner
        float v() const { return plan.v * plan.cell; }
        void Light(Channel<canvas::Header>& to, size_t& at)
        {
            lampAt = lamp ? (uint32_t)at : 0;
            if(!lamp) return;
            memcpy(canvas::DataOf(to.hdr) + at, numbers, sizeof numbers);
            at += _countof(numbers);
        }
        uint32_t Plan(canvas::Stages& stages, uint32_t piece, uint32_t& field) const { return plan.Plan(stages, piece, x, y, from, steps, lampAt, field); }
    };
    // The rays of a word that a lens takes, all lamps in one
    struct Smeared
    {
        std::vector<Rays> rays;
        CRect box, seen;          // of the light before the lens, and what is seen of it after
        LensSteps steps;
        canvas::LensPlan lens;
        float gain, strength;
        int letters;              // of lights: the word without its lens
        CPoint corner;            // the box's first pixel, counted on them
        size_t piece;             // that they are drawn after
    };
    struct Glass
    {
        GlassPiece glass;
        size_t piece;
        double card[31];           // the bevel's tilt, and what COverlayLit::numbers gives
        std::vector<double> lamps;
        bool lit;
        int lens;
        uint32_t at;               // its canvas::Pane
        uint32_t planes;           // where its floats are in field[]
        unsigned round;            // it is drawn after the pieces of this one
        uint32_t under() const { return planes + 3u * glass.w * glass.h; }
        canvas::GlassPlan Plan() const { return canvas::GlassPlan{ glass.w, glass.h, glass.bevel > 0 ? glass.box() : 0 }; }
    };
    // what a glow, or several, rays or glass take: words of data[], floats of light, products
    struct Need
    {
        size_t words = 0;
        double floats = 0, work = 0;
        void operator+=(const Need& n) { words += n.words; floats += n.floats; work += n.work; }
    };

    bool ready = false, dead = false, waiting = false, trace = false, check = false, patient = false, tables = false;
    int64_t freq = 0, patience = 0; // how long a test still waits for another script to let go of the GPU
    unsigned samples = 0;
    // What a trip asks of the GPU: the modes, the shaders, and the ways that rays, glass and a lens go. proven: those that
    // the processor has drawn as well
    typedef std::bitset<256> Kinds;
    Kinds proven;
    unsigned trips = 0, tests = 0;       // in this frame; tests: those that the processor has drawn as well
    SubPicDesc to;                       // the size of them all
    std::vector<SubPicDesc> pictures;    // the frame, and layers of groups
    int picture = 0;                     // the one that the next piece goes to
    bool mapped = false;                 // something asks where the squares are
    uint32_t frame = 0;                  // squares of the frame that the session was started for
    size_t mostPictures = 8;             // fewer once there was no room for them all
    std::vector<Waiting> pieces, lights; // those of glows are in lights
    std::vector<Glow> open, glows;       // open: more light can still go to them, as nothing else has come after
    Need needs;                          // of glows
    const char* refused = nullptr;       // why the last piece could not be taken, if not for its size
    size_t held = 0;                     // floats that the processor would hold for the open ones
    std::vector<Rays> rays;
    std::vector<Smeared> smeared;
    std::unique_ptr<Smeared> next;       // those of the piece that comes next, and what they need
    Need nextNeeds;
    std::vector<std::unique_ptr<BYTE[]>> copies; // of coverage that is not a word's own bitmap
    std::vector<Glass> panes;
    canvas::Stages stages;
    // The pieces that are laid at once: all of a square up to the first glass that sees it, then up to the next
    struct Laid { size_t square; uint32_t piece; };
    std::vector<std::vector<Laid>> rounds;
    std::vector<unsigned> round, after; // of each square: the last one it was laid in, and the first that comes after its glass
    std::vector<Sheet> sheets;
    std::unordered_map<const BYTE*, int> known;
    size_t used = 0, later = 0;       // words that are written, and those that Draw will need besides
    int across = 0, down = 0;         // squares of the frame
    std::vector<uint32_t> count, slot, squares; // count, slot: of all pictures, one after another
    std::vector<int> owner;                     // of squares: the picture
    std::vector<size_t> own; // the squares of a round
    std::vector<canvas::Pass> order;

#if VSFM_WEB_CANVAS
    CanvasClient()
    {
        freq = 1000000;
        samples = 2; // (nothing is drawn twice)
        proven.set();
        trace = vmod::webFrameLog(nullptr);
    }
    void Log(const char* format, ...) const
    {
        if(!trace) return;
        char msg[320];
        va_list args;
        va_start(args, format);
        vsnprintf(msg, sizeof msg, format, args);
        va_end(args);
        vmod::webFrameLog(msg);
    }
#else
    CanvasClient()
    {
        wchar_t flag[8];
        const DWORD n = GetEnvironmentVariableW(L"VSFILTERMOD_CANVAS_TRACE", flag, _countof(flag));
        check = n && n < _countof(flag) && !wcscmp(flag, L"check");
        patient = check || (n && n < _countof(flag) && !wcscmp(flag, L"wait")); // for tests: the first frame waits for the GPU
        trace = patient || (n == 1 && flag[0] == L'1');
        freq = PerSecond();
        patience = patient ? freq / 4 : 0;
    }

    void Log(const char* format, ...) const
    {
        if(!trace) return;
        char msg[320] = "VSFM canvas ";
        va_list args;
        va_start(args, format);
        const int n = _vsnprintf_s(msg + 12, sizeof(msg) - 14, _TRUNCATE, format, args);
        va_end(args);
        strcat_s(msg, "\n");
        OutputDebugStringA(msg);
        const HANDLE err = GetStdHandle(STD_ERROR_HANDLE);
        DWORD written;
        if(n && err && err != INVALID_HANDLE_VALUE) WriteFile(err, msg, (DWORD)strlen(msg), &written, nullptr);
    }
#endif
    double Ms(int64_t t) const { return t * 1000. / freq; }

    static uint32_t SquaresOf(const SubPicDesc& d)
    {
        return (uint32_t)((d.w + canvas::Side - 1) / canvas::Side) * ((d.h + canvas::Side - 1) / canvas::Side);
    }

    bool Start(const SubPicDesc& d)
    {
        // The picture, some layers of groups, and for the pieces twice as much as the picture again
        frame = SquaresOf(d);
        const uint32_t most = min(canvas::MostSquares, frame + min(2 * frame, 8192u)), words = (uint32_t)d.w * d.h * (VSFM_WEB_CANVAS ? 4 : 2) + (1u << 20) + (VSFM_WEB_CANVAS ? 2 * frame : 0);
        const bool opened = Open(Effect::Canvas, 1, words, most);
        if(opened) Log("launch");
        else if(busy && !waiting) Log("busy");
        waiting = !opened && busy;
        return opened;
    }

    void Rest(const char* why)
    {
        Log(why);
        Close();
        ready = tables = false;
#if !VSFM_WEB_CANVAS
        samples = 0;
        proven.reset();
#endif
    }

    // The session ended for want of work: the next one is checked anew
    void Tidy()
    {
        if(Expired()) Rest("released");
    }

    void Fail(const char* why)
    {
        if(Expired()) return Rest("released");
        Log(why);
        dead = true;
        Close();
    }

    bool Ready()
    {
        if(dead || ready) return !dead;
        const DWORD status = patient ? Wait(5000, 0) : PollStartup(freq);
        if(status == WAIT_TIMEOUT) return false;
        if(status != WAIT_OBJECT_0 || !hdr->available)
        {
            Fail("unavailable");
            return false;
        }
        ready = true;
        if(hdr->available & Reused) Log("reuse");
        Log("ready-%s %.0f ms", hdr->available & 2 ? "direct" : "staged", Ms(Now() - launch));
        return true;
    }

    void Clear()
    {
        pieces.clear();
        lights.clear();
        open.clear();
        glows.clear();
        rays.clear();
        smeared.clear();
        next.reset();
        copies.clear();
        panes.clear();
        sheets.clear();
        known.clear();
        pictures.clear();
        picture = 0;
        mapped = false;
        used = later = held = 0;
        needs = Need();
    }

    // Which one of the pictures it is, or it becomes one. -1: no more of them
    int PictureOf(const SubPicDesc& d)
    {
        for(size_t i = 0; i < pictures.size(); ++i)
            if(pictures[i].bits == d.bits && pictures[i].pitch == d.pitch) return (int)i;
        if(pictures.size() >= mostPictures) return -1;
        pictures.push_back(d);
        return (int)pictures.size() - 1;
    }
    bool Fits(const SubPicDesc& d) const { return d.bpp == 32 && d.w == to.w && d.h == to.h; }
    size_t Base(int of) const { return (size_t)of * across * down; } // its first square
    // The pieces that come go to d
    bool Goes(const SubPicDesc& d)
    {
        const int of = Fits(d) ? PictureOf(d) : -1;
        if(of < 0) return false;
        // (light that waits belongs to the one before)
        if(of != picture) CloseGlows();
        picture = of;
        return true;
    }
    // The words for the list of where the squares are, once
    size_t MapWords() const { return mapped ? 0 : 8 * (size_t)SquaresOf(to); }

    static size_t Squares(const RECT& r)
    {
        using canvas::Side;
        return (size_t)((r.right - 1) / (int)Side - r.left / (int)Side + 1) * ((r.bottom - 1) / (int)Side - r.top / (int)Side + 1);
    }

    static Need NeedOf(const Glow& g)
    {
        using namespace canvas;
        const GlowPlan plan = g.Plan();
        Need n;
        // (its squares of the picture, those of its light, the weights, and its passes)
        n.words = sizeof(Piece) / 4 + Squares(g.At()) * (1 + 2 * sizeof(Square) / 4) + 2 * plan.radius + 1 + 4 * plan.levels * sizeof(Pass) / 4;
        n.floats = plan.floats();
        n.work = plan.work();
        return n;
    }

    // Something else goes over them, so they are pieces like the others now
    void CloseGlows()
    {
        for(Glow& g : open)
        {
            needs += NeedOf(g);
            Waiting w = {};
            w.sheet = -1;
            w.picture = picture;
            w.piece.cover = (uint32_t)glows.size();
            w.piece.flags = canvas::Glow << canvas::ModeAt | (g.shares ? canvas::Share : 0);
            w.piece.strength = g.strength;
            pieces.push_back(w);
            glows.push_back(std::move(g));
        }
        open.clear();
        held = 0;
    }

    // The rays of a piece, those of each lamp behind it or of one place. False: they are not for the GPU
    bool RaysOf(const RasterizerNfo& info, COverlayGetter* clip, const COverlayLit* lit, bool body, const CRect& limit, std::vector<Rays>& got, Need& need)
    {
        using namespace canvas;
        const MOD_GRADIENT& m = info.mod_grad;
        RECT covered;
        if(!PieceBox(info, clip, body, covered)) return true;
        const int rim = vsfm::ToInt(m.raysEdge + 0.5f);
        refused = "rays from so wide an edge";
        if(rim > 12) return false;
        refused = nullptr;
        auto from = [&](double u, double v, const float* lamp) -> bool
        {
            const double Z = 1 + (double)m.raysL;
            Rays r;
            RaysPlace at;
            // (where it is this far off, floats are too coarse for the angles)
            refused = "rays from so far away";
            if(fabs(u) > 1e7 || fabs(v) > 1e7) return false;
            r.whole = RaysPlace::reach(limit, covered, info.fx, info.fy, u, v, Z);
            if(at.make(r.whole, covered, info.fx, info.fy, u, v))
            {
                if(fabs(at.U) > 20000 || fabs(at.V) > 20000) return false;
                if(r.path.make(at.cw, at.ch, at.ax0, at.ay0, at.ax1, at.ay1, at.U, at.V, Z))
                {
                    const RaysPath& p = r.path;
                    r.plan = RaysPlan{ { at.ax0, at.ay0, at.ax1, at.ay1 }, at.cw, at.ch, at.f, rim, (float)at.U, (float)at.V, (int)p.R0, p.nr, p.nt,
                                       (float)p.th0, (float)p.dth, p.L0, p.inside };
                    r.x = at.X0 - info.fx;
                    r.y = at.Y0 - info.fy;
                    r.from = Box{ at.cx0, at.ry0, at.cx1, at.ry1 };
                    r.lamp = lamp != nullptr;
                    if(lamp) memcpy(r.numbers, lamp, sizeof r.numbers);
                    // (the piece that they are, its squares, the lamp, the steps, and four passes)
                    need.words += sizeof(Piece) / 4 + Squares(r.whole) * (1 + sizeof(Square) / 4) + (lamp ? _countof(r.numbers) : 0) + 7 * (size_t)p.nr +
                                  4 * sizeof(Pass) / 4;
                    need.floats += r.plan.floats();
                    need.work += r.plan.work();
                    got.push_back(std::move(r));
                }
            }
            refused = nullptr;
            return true;
        };
        if(m.raysPt) return from(m.raysX, m.raysY, nullptr);
        if(!lit) return from(info.fx + (covered.left + covered.right) / 2.0, info.fy + (covered.top + covered.bottom) / 2.0, nullptr);
        for(size_t i = 0; i < lit->lightCount(); ++i)
        {
            double u, v, rgb[3];
            float numbers[COverlayLit::RayNumbers];
            if(!lit->raySource(i, u, v, rgb)) continue;
            if(!lit->rayNumbers(i, info.h, numbers))
            {
                refused = "rays of lamps under this lens";
                return false;
            }
            if(!from(u, v, numbers)) return false;
        }
        return true;
    }

    static bool TooMuch(const Need& n) { return n.floats > canvas::MostField || n.work > canvas::MostWork; }

    bool Smear(const RasterizerNfo& info, COverlayGetter& colour, COverlayGetter* clip, const COverlayLit* lit, const CRect& limit, const SharpCard& card)
    {
        using namespace canvas;
        next.reset(new Smeared);
        nextNeeds = Need();
        Smeared& s = *next;
        // the word without its lens, where its overlay is
        const size_t w = info.w, h = info.h;
        copies.emplace_back(new BYTE[2 * w * h]());
        BYTE* const own = copies.back().get();
        const CRect part = CRect(CPoint(info.xo, info.yo), CSize(info.w, info.h)) & card.box;
        for(int y = part.top; y < part.bottom; ++y)
        {
            const BYTE* const from = card.bits + 2 * ((ptrdiff_t)card.box.Width() * (y - card.box.top) + part.left - card.box.left);
            BYTE* const to = own + 2 * (w * (y - info.yo) + part.left - info.xo);
            for(int x = 0; x < part.Width(); ++x) to[2 * x] = from[2 * x];
        }
        RasterizerNfo sharp(info);
        sharp.src = sharp.s = own;
        sharp.overlayp = info.w;
        sharp.xo = sharp.yo = 0;
        sharp.mod_blendMode = BLEND_NORMAL;

        const int atx = info.fx - info.xo, aty = info.fy - info.yo;
        int across, down;
        CRect room(limit);
        card.word->SoftReach(room.Width(), room.Height(), room.left - atx, room.top - aty, across, down);
        room.InflateRect(across, down);
        if(!RaysOf(sharp, clip, lit, true, room, s.rays, nextNeeds)) return false;
        s.box.SetRectEmpty();
        for(const Rays& r : s.rays) s.box |= r.whole;
        s.seen = s.box;
        s.seen.InflateRect(across, down);
        s.seen &= limit;
        if(s.rays.empty() || s.seen.IsRectEmpty())
        {
            s.rays.clear();
            nextNeeds = Need();
            return true;
        }
        s.box |= s.seen;
        if(!card.word->SoftSteps(s.box.Width(), s.box.Height(), s.box.left - atx, s.box.top - aty, s.steps))
        {
            refused = "rays that move";
            return false;
        }
        s.lens.width = s.box.Width();
        s.lens.height = s.box.Height();
        size_t lists = 0;
        for(const LensSteps::Part& p : s.steps.parts)
        {
            LensPlan::Part q = { p.w, p.h, p.reach, p.even, p.scaled, p.share, { p.smaller[0].taps, p.smaller[1].taps, p.larger[0].taps, p.larger[1].taps } };
            s.lens.parts.push_back(q);
            lists += p.first.size() * 2 + p.weights.size();
            for(const LensSteps::Scale* a : { p.smaller, p.larger })
                for(int k = 0; k < 2; ++k) lists += a[k].from.size() + a[k].weights.size();
        }
        const double pixels = (double)s.lens.width * s.lens.height;
        nextNeeds.words += lists + sizeof(Piece) / 4 + Squares(s.seen) * (1 + sizeof(Square) / 4) + 5 * s.lens.parts.size() * sizeof(Pass) / 4;
        nextNeeds.floats += 3 * pixels + s.lens.floats();
        nextNeeds.work += 3 * pixels * s.rays.size() + s.lens.work();
        s.gain = card.word->SoftGain();
        s.strength = info.mod_grad.raysK / (s.rays[0].plan.rim >= 1 ? s.rays[0].plan.rim : 4);
        s.corner = s.box.TopLeft() - CPoint(info.fx, info.fy);
        Need all = needs;
        all += nextNeeds;
        if(TooMuch(all) || !AddPiece(sharp, own, s.rays[0].lamp ? nullptr : &colour, clip, true, lights, all)) return false;
        s.letters = (int)lights.size() - 1;
        return true;
    }

    // Glass, which looks at what lies under it
    bool AddGlass(const RasterizerNfo& info, const BYTE* bits, COverlayGetter& colour, COverlayGetter* clip, const COverlayLit* lit, bool body, const Need& besides)
    {
        using namespace canvas;
        Glass g;
        if(!GlassOf(info, lit, g.glass)) return true;
        g.lens = 0;
        g.lit = lit != nullptr;
        if(lit)
        {
            refused = lit->shaded() ? "glass with shadows on it" : lit->lightCount() > glass::MostLamps ? "glass under so many lamps" :
                      lit->lens() != 0 && lit->lens() != 4 ? "glass under this lens" : nullptr;
            if(refused) return false;
            lit->numbers(g.card + 1, g.lamps);
            g.card[0] = g.glass.tilt;
            g.lens = lit->lens();
        }
        const GlassPlan plan = g.Plan();
        Need all;
        // (what is known of it, its passes and the pieces' that come after, and, once, where the squares are)
        all.words = sizeof(Pane) / 4 + (lit ? 2 * (_countof(g.card) + g.lamps.size()) : 0) + 11 * sizeof(Pass) / 4 + MapWords();
        all.floats = plan.floats();
        all.work = plan.work();
        all += besides;
        if(TooMuch(all) || !AddPiece(info, bits, &colour, clip, body, pieces, all)) return false;
        needs = all;
        mapped = true;
        g.piece = pieces.size() - 1;
        panes.push_back(std::move(g));
        return true;
    }

    // What the group in the picture `of` holds goes onto the current one, within r. over: it lies over it, else by its mode
    bool AddLayer(int of, const CRect& r, MOD_BLEND mode, bool over, bool share)
    {
        using namespace canvas;
        CloseGlows();
        Need all = needs;
        all.words += sizeof(Piece) / 4 + Squares(r) * (1 + sizeof(Square) / 4) + 2 * sizeof(Pass) / 4 + MapWords();
        if(used + later + all.words + sizeof(Pass) / 4 > hdr->mostWords) return false;
        needs = all;
        mapped = true;
        Waiting w = {};
        w.sheet = -4;
        w.picture = picture;
        w.of = of;
        w.piece.x = r.left;
        w.piece.y = r.top;
        w.piece.w = r.Width();
        w.piece.h = r.Height();
        w.piece.flags = canvas::Layer << ModeAt | (share && !over ? Share : 0);
        w.piece.colours = over ? 0 : mode;
        pieces.push_back(w);
        return true;
    }

    bool Add(const RasterizerNfo& info, const BYTE* bits, COverlayGetter& colour, COverlayGetter* clip, const COverlayLit* lit, bool body, const CRect& limit,
             bool withRays, CRect& reach)
    {
        const bool glow = info.mod_blendMode == BLEND_BLOOM;
        if(!glow)
        {
            CloseGlows();
            reach = CRect(CPoint(info.fx, info.fy), CSize(info.w, info.h));
            std::vector<Rays> some;
            const std::unique_ptr<Smeared> soft = std::move(next);
            Need all;
            if(soft) all = nextNeeds;
            else if(withRays && !RaysOf(info, clip, lit, body, limit, some, all)) return false;
            all += needs;
            if(TooMuch(all)) return false;
            const size_t letters = pieces.size();
            if(info.mod_blendMode == BLEND_GLASS)
            {
                if(!AddGlass(info, bits, colour, clip, lit, body, all)) return false;
                if(pieces.size() == letters) return !withRays;
            }
            else
            {
                if(!AddPiece(info, bits, &colour, clip, body, pieces, all)) return false;
                needs = all;
            }
            auto light = [&](uint32_t mode, const CRect& place, size_t which, float strength) -> canvas::Piece&
            {
                Waiting w = {};
                w.sheet = mode == canvas::Rays ? -2 : -3;
                w.picture = picture;
                w.piece.x = place.left;
                w.piece.y = place.top;
                w.piece.w = place.Width();
                w.piece.h = place.Height();
                w.piece.cover = (uint32_t)which;
                w.piece.flags = mode << canvas::ModeAt | (info.share ? canvas::Share : 0);
                w.piece.strength = strength;
                pieces[letters].piece.flags |= canvas::Keep;
                pieces.push_back(w);
                reach |= place;
                return pieces.back().piece;
            };
            for(Rays& r : some)
            {
                r.letters = letters;
                canvas::Piece& p = light(canvas::Rays, r.whole, rays.size(), info.mod_grad.raysK / (r.plan.rim >= 1 ? r.plan.rim : 4));
                p.pitch = r.plan.width;
                p.first = r.plan.cell | r.plan.height << 8;
                const float u = r.u(), v = r.v();
                memcpy(&p.colours, &u, 4);
                memcpy(&p.mask, &v, 4);
                rays.push_back(std::move(r));
            }
            if(soft && !soft->rays.empty())
            {
                soft->piece = letters;
                light(canvas::Soft, soft->seen, smeared.size(), soft->gain).pitch = soft->box.Width();
                smeared.push_back(std::move(*soft));
            }
            return true;
        }
        // (as on the processor, whose matte may be the picture that light still waits for)
        if(info.mod_grad.maskOn == 2) CloseGlows();
        reach.SetRectEmpty();
        const float k = info.mod_grad.bloomK;
        if(!(k > 0) || !PieceLights(info, colour, clip, body)) return true;
        const size_t floats = (size_t)info.w * info.h * 3;
        if(held + floats > kMostGlowHeld) CloseGlows();
        const RECT box = { info.fx, info.fy, info.fx + info.w, info.fy + info.h };
        Glow g(GlowShape(info.mod_grad, limit, box), k, info.share);
        const size_t to = GlowFor(open, g);
        if(to < open.size())
        {
            g = open[to];
            g.box = GlowShape::both(g.box, box);
        }
        g.pieces.push_back((int)lights.size());
        Need all = needs;
        for(size_t i = 0; i < open.size(); ++i) all += NeedOf(i == to ? g : open[i]);
        if(to == open.size()) all += NeedOf(g);
        if(TooMuch(all)) return false;
        if(!AddPiece(info, bits, &colour, clip, body, lights, all)) return false;
        lights.back().piece.strength = k / g.strength;
        held += floats;
        reach = g.At();
        if(to < open.size()) open[to] = std::move(g);
        else open.push_back(std::move(g));
        return true;
    }

    // colour: or nullptr, for one that nobody asks for its colour
    bool AddPiece(const RasterizerNfo& info, const BYTE* bits, COverlayGetter* colour, COverlayGetter* clip, bool body, std::vector<Waiting>& list,
                  const Need& besides)
    {
        using namespace canvas;
        const size_t area = (size_t)info.w * info.h, bytes = (area + 3) / 4;
        DWORD two[2] = {};
        if(info.dither && colour && info.mod_blendMode != BLEND_GLASS && info.mod_blendMode != BLEND_BLOOM)
            return AddFine(info, bits, *colour, clip, body, list, besides);
        // (the processor asks for each colour of glass on its own, as it does for those in a clip)
        const bool each = clip || info.mod_blendMode == BLEND_GLASS, plain = !colour || PlainColours(info, *colour, each, two);
        const auto found = known.find(bits);
        const CRect part(CPoint(info.xo, info.yo), CSize(info.w, info.h));
        const CRect was = found == known.end() ? CRect(0, 0, 0, 0) : sheets[found->second].used, all = was | part;
        auto words = [](const CRect& r) { return ((size_t)r.Width() * r.Height() + 1) / 2; };
        const size_t reaches = (size_t)((info.fx + info.w - 1) / Side - info.fx / Side + 1) * ((info.fy + info.h - 1) / Side - info.fy / Side + 1);
        const size_t now = (plain ? 0 : area) + (clip ? bytes : 0);
        const size_t then = words(all) - words(was) + sizeof(Piece) / 4 + reaches * (2 + sizeof(Square) / 4);
        if(used + now + later + then + besides.words + sizeof(Pass) / 4 > hdr->mostWords) return false;

        Waiting w = {};
        Piece& p = w.piece;
        p.x = info.fx;
        p.y = info.fy;
        p.w = info.w;
        p.h = info.h;
        p.flags = (!body ? Rim : info.s == info.src ? Fill : Outer) | (uint32_t)info.mod_blendMode << ModeAt |
                  (info.share && info.mod_blendMode != BLEND_NORMAL ? Share : 0) | (plain ? 0 : Colours) | (clip ? Mask : 0) |
                  (info.mod_blendMode != BLEND_NORMAL && BlendIsolated() ? Atop : 0);
        p.first = two[0];
        p.second = two[1];
        p.sung = info.Sung();
        p.colours = p.mask = 0;
        uint32_t* const data = DataOf(hdr);
        if(clip)
        {
            p.mask = (uint32_t)used;
            used += bytes;
            PieceClip(info, *clip, body, (BYTE*)(data + p.mask));
        }
        if(!plain)
        {
            p.colours = (uint32_t)used;
            used += area;
            PieceColours(info, *colour, each, body, (DWORD*)data + p.colours);
        }
        later += then;
        if(found == known.end())
        {
            w.sheet = (int)sheets.size();
            const Sheet s = { bits, info.overlayp, all, 0 };
            sheets.push_back(s);
            known.emplace(bits, w.sheet);
        }
        else sheets[w.sheet = found->second].used = all;
        w.from = part.TopLeft();
        w.picture = picture;
        list.push_back(w);
        return true;
    }

    // a piece with \dither
    bool AddFine(const RasterizerNfo& info, const BYTE* bits, COverlayGetter& colour, COverlayGetter* clip, bool body, std::vector<Waiting>& list, const Need& besides)
    {
        using namespace canvas;
        const int w = info.w, h = info.h, gran = info.Sung(), own = info.s != info.src ? 1 : 0;
        const size_t area = (size_t)w * h;
        const bool deep = clip || info.fine[0] || info.fine[1], plain = colour.plain();
        const size_t reaches = (size_t)((info.fx + w - 1) / Side - info.fx / Side + 1) * ((info.fy + h - 1) / Side - info.fy / Side + 1);
        const size_t now = plain ? 4 : 2 * area, least = (area + 1) / 2 + sizeof(Piece) / 4 + reaches * (2 + sizeof(Square) / 4);
        if(used + now + later + least + besides.words + sizeof(Pass) / 4 > hdr->mostWords) return false;
        RasterizerNfo as(info);
        as.dither = false;
        if(deep)
        {
            copies.emplace_back(new BYTE[2 * area]);
            unsigned short* const to = (unsigned short*)copies.back().get();
            vsfm::ParallelRows(h, w, [&](int r0, int r1)
            {
                for(int r = r0; r < r1; ++r)
                    for(int x = 0; x < w; ++x)
                    {
                        int cover = body ? info.cover(own, x, r) : info.cover(1, x, r) - info.cover(0, x, r);
                        if(cover > 0 && clip) cover = (int)(cover * (x < gran ? clip->getcolor1(x, h - 1 - r) : clip->getcolor2(x, h - 1 - r)) * (1 / 255.0f) + 0.5f);
                        to[(size_t)w * r + x] = (unsigned short)max(cover, 0);
                    }
            }, 4, 8192);
            bits = copies.back().get();
            as.src = as.s = copies.back().get();
            as.overlayp = w;
            as.xo = as.yo = 0;
        }
        // (no colours of its own yet)
        if(!AddPiece(as, bits, nullptr, nullptr, body, list, besides)) return false;
        Piece& p = list.back().piece;
        p.flags |= Fine | (deep ? Deep : 0) | (uint32_t)((info.ditherX - info.fx) & 7) << FineAt | (uint32_t)((info.ditherY - info.fy) & 7) << (FineAt + 3) |
                   (plain ? 0 : Colours);
        p.colours = (uint32_t)used;
        used += now;
        unsigned short* const to = (unsigned short*)(DataOf(hdr) + p.colours);
        auto put = [](unsigned short* at, const float* c) { for(int k = 0; k < 4; ++k) at[k] = (unsigned short)(min(max(c[k], 0.0f), 255.0f) * 257 + 0.5f); };
        if(plain)
        {
            float c[4];
            colour.fine1(0, 0, c);
            put(to, c);
            colour.fine2(0, 0, c);
            put(to + 4, c);
            return true;
        }
        vsfm::ParallelRows(h, w, [&](int r0, int r1)
        {
            float c[4];
            for(int r = r0; r < r1; ++r)
                for(int x = 0; x < w; ++x)
                {
                    unsigned short* const at = to + 4 * ((size_t)w * r + x);
                    if((body ? info.cover(own, x, r) : info.cover(1, x, r) - info.cover(0, x, r)) <= 0)
                    {
                        at[0] = at[1] = at[2] = at[3] = 0;
                        continue;
                    }
                    if(x < gran) colour.fine1(x, h - 1 - r, c);
                    else colour.fine2(x, h - 1 - r, c);
                    put(at, c);
                }
        }, 4, 2048);
        return true;
    }

    // A layer's pixels: of each square of the frame only what is not empty, and squares beside each other as one piece
    bool AddPainted(const CRect& r, const unsigned short* px, MOD_BLEND mode, float opacity, bool share)
    {
        using namespace canvas;
        CloseGlows();
        const int side = (int)Side, x0 = r.left / side, x1 = (r.right - 1) / side + 1, y0 = r.top / side, y1 = (r.bottom - 1) / side + 1;
        std::vector<char> has((size_t)(x1 - x0) * (y1 - y0), 0);
        vsfm::ParallelRows(y1 - y0, r.Width() * side, [&](int a, int b)
        {
            for(int c = a; c < b; ++c)
                for(int y = max(r.top, (y0 + c) * side); y < min(r.bottom, (y0 + c + 1) * side); ++y)
                {
                    const unsigned short* const row = px + 4 * (size_t)r.Width() * (y - r.top);
                    for(int k = x0; k < x1; ++k)
                    {
                        char& on = has[(size_t)(x1 - x0) * c + k - x0];
                        for(int x = max(r.left, k * side); !on && x < min(r.right, (k + 1) * side); ++x) on = row[4 * (x - r.left) + 3] != 0;
                    }
                }
        }, 1, 65536);
        std::vector<CRect> runs;
        size_t words = 0;
        for(int c = y0; c < y1; ++c)
            for(int k = x0; k < x1; ++k)
            {
                const char* const row = &has[(size_t)(x1 - x0) * (c - y0)] - x0;
                if(!row[k]) continue;
                const int from = k;
                while(k < x1 && row[k]) ++k;
                const CRect part = CRect(from * side, c * side, k * side, (c + 1) * side) & r;
                runs.push_back(part);
                words += 2 * (size_t)part.Width() * part.Height();
            }
        Need all = needs;
        all.words += runs.size() * sizeof(Piece) / 4 + sizeof(Pass) / 4;
        for(const CRect& part : runs) all.words += Squares(part) * (2 + sizeof(Square) / 4);
        if(used + words + later + all.words > hdr->mostWords) return false;
        needs = all;
        uint32_t* const data = DataOf(hdr);
        for(const CRect& part : runs)
        {
            Waiting w = {};
            w.sheet = -5;
            w.picture = picture;
            w.piece.x = part.left;
            w.piece.y = part.top;
            w.piece.w = part.Width();
            w.piece.h = part.Height();
            w.piece.flags = Painted | (uint32_t)mode << ModeAt | (share && mode != BLEND_NORMAL ? Share : 0) | (mode != BLEND_NORMAL && BlendIsolated() ? Atop : 0);
            w.piece.colours = (uint32_t)used;
            w.piece.strength = opacity;
            for(int y = part.top; y < part.bottom; ++y, used += 2 * part.Width())
                memcpy(data + used, px + 4 * ((size_t)r.Width() * (y - r.top) + part.left - r.left), 8 * (size_t)part.Width());
            pieces.push_back(w);
        }
        return true;
    }

    // what(square), for each that r reaches into
    template<class F> void Each(const CRect& r, F what) const
    {
        using canvas::Side;
        const int x1 = (r.right - 1) / (int)Side, y1 = (r.bottom - 1) / (int)Side;
        for(int y = r.top / (int)Side; y <= y1; ++y)
            for(int x = r.left / (int)Side; x <= x1; ++x) what((size_t)across * y + x);
    }
    template<class F> void Each(const canvas::Piece& p, F what) const { Each(CRect(CPoint(p.x, p.y), CSize(p.w, p.h)), what); }

    // Where the coverage of w is, now that the sheets have their places. Writes it down at the word `at`
    void Write(Waiting& w, size_t& at)
    {
        if(w.sheet >= 0)
        {
            const Sheet& s = sheets[w.sheet];
            w.piece.pitch = s.used.Width();
            w.piece.cover = s.at + (uint32_t)((size_t)s.used.Width() * (w.from.y - s.used.top) + w.from.x - s.used.left);
        }
        memcpy(canvas::DataOf(hdr) + at, &w.piece, sizeof(canvas::Piece));
        at += sizeof(canvas::Piece) / 4;
    }

    // The steps along the rays, seven words for each
    void PackSteps(Rays& r, size_t& at)
    {
        const size_t n = r.path.nr;
        std::vector<float> v(6 * n);
        std::vector<int> from(n);
        r.path.steps(&v[0], &v[n], &v[2 * n], &v[3 * n], &v[4 * n], &v[5 * n], from.data());
        uint32_t* to = canvas::DataOf(hdr) + at;
        r.steps = (uint32_t)at;
        for(size_t k = 0; k < n; ++k, to += 7)
        {
            for(size_t q = 0; q < 6; ++q) memcpy(to + q, &v[q * n + k], 4);
            to[6] = from[k];
        }
        at += 7 * n;
    }

    // The lists of a lens
    void PackLens(Smeared& s, size_t& at)
    {
        uint32_t* const data = canvas::DataOf(hdr);
        auto put = [&](const void* from, size_t words)
        {
            memcpy(data + at, from, words * 4);
            at += words;
        };
        for(size_t k = 0; k < s.steps.parts.size(); ++k)
        {
            const LensSteps::Part& p = s.steps.parts[k];
            canvas::LensPlan::Part& q = s.lens.parts[k];
            q.table = (uint32_t)at;
            if(!p.even) put(p.weights.data(), p.weights.size());
            else for(size_t i = 0; i < p.first.size(); ++i)
            {
                put(&p.first[i], 1);
                put(&p.last[i], 1);
                put(&p.weights[2 * i], 2);
            }
            const LensSteps::Scale* const all[4] = { &p.smaller[0], &p.smaller[1], &p.larger[0], &p.larger[1] };
            for(int a = 0; a < 4 && p.scaled; ++a)
            {
                q.lists[a] = (uint32_t)at;
                for(size_t i = 0; i < all[a]->from.size(); ++i)
                {
                    put(&all[a]->from[i], 1);
                    put(&all[a]->weights[i * all[a]->taps], all[a]->taps);
                }
            }
        }
    }

    // The squares that the light of a glow has, each with the pieces that lie there, and the passes for it. Its place in the
    // picture's own pieces is known then
    void PackGlow(const Glow& g, size_t lightsAt, size_t& at, canvas::Piece& onPicture)
    {
        using namespace canvas;
        uint32_t* const data = DataOf(hdr);
        const RECT r = g.At();
        GlowPlan plan = g.Plan();
        CRect lit(0, 0, 0, 0);
        for(int i : g.pieces)
        {
            const Piece& p = lights[i].piece;
            lit |= CRect(CPoint(p.x, p.y), CSize(p.w, p.h));
        }
        lit &= CRect(r);
        plan.lit = Box{ lit.left - r.left, lit.top - r.top, lit.right - r.left, lit.bottom - r.top };
        const size_t weightsAt = at;
        const std::vector<float> weights = g.weights();
        memcpy(data + at, weights.data(), weights.size() * 4);
        at += weights.size();
        const int x0 = lit.left / (int)Side, y0 = lit.top / (int)Side, w = (lit.right - 1) / (int)Side - x0 + 1, h = (lit.bottom - 1) / (int)Side - y0 + 1;
        const size_t list = at;
        Square* const own = (Square*)(data + at);
        at += (size_t)w * h * (sizeof(Square) / 4);
        for(int y = 0; y < h; ++y)
            for(int x = 0; x < w; ++x) own[(size_t)w * y + x] = Square{ (uint32_t)((y0 + y) << 16 | (x0 + x)), 0, 0 };
        auto each = [&](auto what)
        {
            for(int i : g.pieces)
                Each(lights[i].piece, [&](size_t k)
                {
                    const int x = (int)(k % across) - x0, y = (int)(k / across) - y0;
                    if(x >= 0 && y >= 0 && x < w && y < h) what(own[(size_t)w * y + x], i);
                });
        };
        each([](Square& q, int) { ++q.count; });
        for(size_t k = 0; k < (size_t)w * h; ++k)
        {
            own[k].first = (uint32_t)at;
            at += 2 * (size_t)own[k].count;
            own[k].count = 0;
        }
        each([&](Square& q, int i)
        {
            uint32_t* const to = data + q.first + 2 * (size_t)q.count++;
            to[0] = (uint32_t)(lightsAt + i * (sizeof(Piece) / 4));
            memcpy(to + 1, &lights[i].piece.strength, 4);
        });
        Box seen;
        const uint32_t light = plan.Plan(stages, r.left, r.top, (uint32_t)list, (uint32_t)(w * h), (uint32_t)weightsAt,
                                         [&](int k) { return g.share(k); }, hdr->field, seen);
        onPicture.x = r.left + seen.x0;
        onPicture.y = r.top + seen.y0;
        onPicture.w = seen.width();
        onPicture.h = seen.height();
        onPicture.pitch = plan.width;
        onPicture.cover = light + 3u * (seen.y0 * plan.width + seen.x0);
    }

    void PackGlass(Glass& g, uint32_t piece, uint32_t map, size_t& at)
    {
        using namespace canvas;
        uint32_t* const data = DataOf(hdr);
        const GlassPiece& q = g.glass;
        const CRect r = q.reads();
        const GlassPlan plan = g.Plan();
        Pane p = {};
        p.piece = piece;
        p.x = r.left;
        p.y = r.top;
        p.w = r.Width();
        p.h = r.Height();
        p.flags = (plan.box ? glass::Bevel : 0) | (g.lit ? glass::Lit : 0) | (q.own ? glass::Own : 0) | (q.group ? glass::Group : 0) | (q.share ? glass::Share : 0);
        p.box = plan.box;
        p.lamps = (int32_t)(g.lamps.size() / glass::LampSize);
        p.lens = g.lens;
        p.bend = q.bend;
        p.light = q.light;
        p.body = q.body;
        p.hdr = q.hdr;
        p.rise = plan.box ? q.rise() : 0;
        p.planes = g.planes;
        p.drawn = g.under();
        p.map = map + (uint32_t)Base(pieces[g.piece].picture);
        p.across = across;
        if(g.lit)
        {
            p.card = (uint32_t)at;
            memcpy(data + at, g.card, sizeof g.card);
            at += sizeof(g.card) / 4;
            p.lampAt = (uint32_t)at;
            memcpy(data + at, g.lamps.data(), g.lamps.size() * sizeof(double));
            at += 2 * g.lamps.size();
        }
        g.at = (uint32_t)at;
        memcpy(data + at, &p, sizeof p);
        at += sizeof(p) / 4;
        plan.Plan(stages, g.at);
    }

    // In which round each piece is laid, and after which one each glass is drawn. A glass waits for the pieces in the squares
    // that it sees, and for glass that it sees or that sees it. What comes later into these squares waits for the glass. A
    // group's layer waits in each square for what the group holds there
    void Rounds(size_t piecesAt)
    {
        for(auto& r : rounds) r.clear();
        round.assign(count.size(), 0);
        after.assign(count.size(), 0);
        size_t pane = 0;
        for(size_t i = 0; i < pieces.size(); ++i)
        {
            const size_t base = Base(pieces[i].picture);
            if(pane == panes.size() || panes[pane].piece != i)
            {
                const uint32_t at = (uint32_t)(piecesAt + i * (sizeof(canvas::Piece) / 4));
                const bool layer = pieces[i].sheet == -4;
                const size_t its = Base(pieces[i].of);
                Each(pieces[i].piece, [&](size_t k)
                {
                    const size_t from = its + k;
                    k += base;
                    unsigned r = max(round[k], after[k]);
                    if(layer)
                    {
                        r = max(r, max(after[from], round[from] + count[from]));
                        after[from] = r + 1;
                        count[from] = 1;
                    }
                    count[k] = 1;
                    round[k] = r;
                    if(rounds.size() <= r) rounds.resize(r + 1);
                    rounds[r].push_back(Laid{ k, at });
                });
                continue;
            }
            Glass& g = panes[pane];
            const CRect sees = g.glass.reads(), place = g.glass.place();
            unsigned r = 0;
            Each(sees, [&](size_t k) { r = max(r, round[base + k]); });
            for(size_t k = 0; k < pane; ++k)
            {
                const Glass& o = panes[k];
                if(o.round >= r && pieces[o.piece].picture == pieces[i].picture && (!CRect(sees & o.glass.place()).IsRectEmpty() || !CRect(place & o.glass.reads()).IsRectEmpty())) r = o.round + 1;
            }
            g.round = r;
            Each(sees, [&](size_t k)
            {
                k += base;
                count[k] = 1;
                after[k] = max(after[k], r + 1);
            });
            ++pane;
        }
    }

    // The bitmaps, the pieces and the squares they reach into, each square with those that lie there. False: these are too many
    bool Pack()
    {
        using namespace canvas;
        uint32_t* const data = DataOf(hdr);
        size_t at = used;
        for(Sheet& s : sheets)
        {
            s.at = (uint32_t)(at * 2);
            const size_t w = s.used.Width();
            BYTE* const to = (BYTE*)(data + at);
            ParallelRows(s.used.Height(), (int)w, [&](int r0, int r1)
            {
                for(int r = r0; r < r1; ++r)
                    memcpy(to + 2 * w * r, s.bits + 2 * ((size_t)s.pitch * (s.used.top + r) + s.used.left), 2 * w);
            }, 32, 131072);
            at += (w * s.used.Height() + 1) / 2;
        }
        across = (to.w + Side - 1) / Side;
        down = (to.h + Side - 1) / Side;
        count.assign(Base((int)pictures.size()), 0);
        slot.assign(count.size(), 0);
        const size_t lightsAt = at;
        for(Waiting& w : lights) Write(w, at);
        stages.Clear();
        hdr->field = 0;
        for(Waiting& w : pieces)
            if(w.sheet == -1) PackGlow(glows[w.piece.cover], lightsAt, at, w.piece);
        auto pack = [&](Rays& r)
        {
            PackSteps(r, at);
            r.Light(*this, at);
        };
        for(Rays& r : rays) pack(r);
        for(Smeared& s : smeared)
        {
            for(Rays& r : s.rays) pack(r);
            PackLens(s, at);
        }
        const size_t piecesAt = at;
        auto placeOf = [](size_t from, size_t i) { return (uint32_t)(from + i * (sizeof(Piece) / 4)); };
        for(Glass& g : panes)
        {
            g.planes = hdr->field;
            hdr->field += 4u * g.glass.w * g.glass.h;
        }
        size_t pane = 0;
        for(size_t i = 0; i < pieces.size(); ++i)
        {
            const Waiting& w = pieces[i];
            if(w.sheet != -2 && w.sheet != -3) continue;
            Piece& p = pieces[i].piece;
            const size_t letters = w.sheet == -2 ? rays[p.cover].letters : smeared[p.cover].piece;
            p.second = placeOf(piecesAt, letters);
            // (glass has the picture that was under it. The rays of a second lamp go by what the first one has made of that)
            while(pane < panes.size() && panes[pane].piece < letters) ++pane;
            p.sung = i == letters + 1 && pane < panes.size() && panes[pane].piece == letters ? (int32_t)panes[pane].under() : 0;
            if(w.sheet == -2)
            {
                p.cover = rays[p.cover].Plan(stages, p.second, hdr->field);
                continue;
            }
            Smeared& s = smeared[p.cover];
            const CRect& b = s.box;
            const uint32_t light = hdr->field, sharp = placeOf(lightsAt, s.letters);
            hdr->field += 3u * b.Width() * b.Height();
            for(size_t i = 0; i < s.rays.size(); ++i)
            {
                const Rays& r = s.rays[i];
                const uint32_t cells = r.Plan(stages, sharp, hdr->field);
                const Box whole = { r.whole.left - b.left, r.whole.top - b.top, r.whole.right - b.left, r.whole.bottom - b.top };
                stages.Over(3 + i, RaysKeep, b.Width(), b.Height()) << cells << r.plan.width << r.plan.height << r.plan.cell << whole << light << (int)b.Width()
                    << (int)b.Height() << sharp << (int)s.corner.x << (int)s.corner.y << whole.x0 + r.u() << whole.y0 + r.v() << s.strength << (i ? 0 : 1);
            }
            p.cover = s.lens.Plan(stages, 3 + s.rays.size(), light, hdr->field) + 3u * ((s.seen.top - b.top) * b.Width() + s.seen.left - b.left);
        }
        const size_t mapAt = piecesAt + pieces.size() * (sizeof(Piece) / 4);
        for(Waiting& w : pieces)
        {
            if(w.sheet == -4)
            {
                w.piece.cover = (uint32_t)(mapAt + Base(w.of));
                w.piece.pitch = across;
            }
            Write(w, at);
        }
        Rounds(piecesAt);
        // which one of the submission's squares each of the pictures' is
        const size_t each = Base(1);
        squares.clear();
        owner.clear();
        for(size_t k = 0; k < count.size(); ++k)
        {
            if(!count[k]) continue;
            count[k] = 0;
            if(squares.size() == hdr->mostSquares) return false;
            if(mapped) data[mapAt + k] = (uint32_t)squares.size();
            slot[k] = (uint32_t)squares.size();
            squares.push_back((uint32_t)(k % each / across << 16 | k % across));
            owner.push_back((int)(k / each));
        }
        if(mapped) at += count.size();
        hdr->squares = (uint32_t)squares.size();
        for(Glass& g : panes) PackGlass(g, (uint32_t)(piecesAt + g.piece * (sizeof(Piece) / 4)), (uint32_t)mapAt, at);

        order.clear();
        auto put = [&](Pass pass, bool first)
        {
            pass.wait = first && !order.empty();
            order.push_back(pass);
        };
        for(const auto& s : stages.of)
            for(size_t i = 0; i < s.size(); ++i) put(s[i], !i);
        unsigned last = (unsigned)rounds.size();
        for(const Glass& g : panes) last = max(last, g.round + 1);
        for(unsigned r = 0; r < last; ++r)
        {
            if(r < rounds.size() && !rounds[r].empty())
            {
                // the squares of this round, each with its pieces in their order
                own.clear();
                for(const Laid& l : rounds[r])
                    if(!count[l.square]++) own.push_back(l.square);
                const size_t list = at;
                Square* const q = (Square*)(data + at);
                at += own.size() * (sizeof(Square) / 4);
                for(size_t i = 0; i < own.size(); ++i)
                {
                    const size_t k = own[i];
                    q[i] = Square{ squares[slot[k]], (uint32_t)at, count[k], slot[k] };
                    at += count[k];
                    count[k] = q[i].first;
                }
                for(const Laid& l : rounds[r]) data[count[l.square]++] = l.piece;
                for(size_t k : own) count[k] = 0;
                Pass lay = { Lay, 0, (uint32_t)own.size(), SquarePixels / 64 };
                lay.values[0] = (uint32_t)list;
                put(lay, true);
            }
            for(Shader s : { PaneDraw, PanePut })
            {
                bool first = true;
                for(const Glass& g : panes)
                {
                    if(g.round != r) continue;
                    Pass pass = { s, 0, (uint32_t)(g.glass.w + 7) / 8, (uint32_t)(g.glass.h + 7) / 8 };
                    pass.values[0] = g.at;
                    put(pass, first);
                    first = false;
                }
            }
        }
        hdr->passesAt = (uint32_t)at;
        hdr->passes = (uint32_t)order.size();
        memcpy(data + at, order.data(), order.size() * sizeof(Pass));
        at += order.size() * (sizeof(Pass) / 4);
#if VSFM_WEB_CANVAS
        // the squares of the frame itself, for one that stays there
        hdr->shown = 0;
        hdr->shownAt = (uint32_t)at;
        for(size_t k = 0; k < squares.size(); ++k)
        {
            if(owner[k]) continue;
            data[at++] = squares[k];
            data[at++] = (uint32_t)k;
            ++hdr->shown;
        }
#endif
        hdr->words = (uint32_t)at;
        hdr->tables = !tables;
        if(!tables) ModeTables(TablesOf(hdr));
        return true;
    }

    // what(row of its picture, the same row of the square, bytes, where that is, which picture), for each row of the squares from a to b
    template<class F> void Rows(int a, int b, F what) const
    {
        using namespace canvas;
        for(int k = a; k < b; ++k)
        {
            const int x = (squares[k] & 0xffff) * Side, y = (squares[k] >> 16) * Side;
            const int w = min((int)Side, to.w - x), h = min((int)Side, to.h - y);
            uint32_t* const own = canvas::PictureOf(hdr) + (size_t)k * SquarePixels;
            const SubPicDesc& d = pictures[owner[k]];
            for(int r = 0; r < h; ++r)
                what((DWORD*)((char*)d.bits + (ptrdiff_t)d.pitch * (y + r)) + x, own + (size_t)r * Side, (size_t)w * 4, CPoint(x, y + r), owner[k]);
        }
    }
    template<class F> void AllRows(F what) const
    {
        ParallelRows((int)squares.size(), canvas::SquarePixels, [&](int a, int b) { Rows(a, b, what); }, 16, 131072);
    }

    Kinds Asked() const
    {
        using namespace canvas;
        Kinds k;
        for(const std::vector<Waiting>* list : { &pieces, &lights })
            for(const Waiting& w : *list)
            {
                const uint32_t mode = w.piece.flags >> ModeAt & 255;
                k.set(min(mode, 127u));
                for(int i = 0; i < (int)ModeAt; ++i)
                    if(w.piece.flags >> i & 1) k.set(128 + i);
                if(mode == Layer) k.set(200 + min(w.piece.colours, 55u));
            }
        for(const Pass& p : order) k.set(136 + p.shader);
        for(const Rays& r : rays) k.set(160 + r.lamp);
        for(const Smeared& s : smeared)
        {
            for(const Rays& r : s.rays) k.set(160 + r.lamp);
            // (both irises of a soft lens, or one alone, each on a smaller picture or not)
            const auto& parts = s.steps.parts;
            for(size_t i = 0; i < parts.size(); ++i) k.set(164 + 8 * (parts.size() > 1) + 4 * (i > 0) + 2 * parts[i].even + parts[i].scaled);
        }
        for(const Glass& g : panes)
        {
            const GlassPiece& q = g.glass;
            k.set(180 + max(0, min(g.lens, 7)));
            const bool ways[] = { g.lit, q.bevel > 0, q.own != 0, q.group != 0, q.share != 0, q.hdr > 0 };
            for(int i = 0; i < _countof(ways); ++i)
                if(ways[i]) k.set(188 + i);
        }
        k.set(194, pictures.size() > 1);
        return k;
    }

    // False: the processor has to draw the pieces
    bool Draw(const std::function<void()>& processor)
    {
        if(Expired())
        {
            Rest("released");
            return false;
        }
        Touch();
        CloseGlows();
        if(pieces.empty()) return true;
        const int64_t t0 = Now();
        if(!Pack())
        {
            Log("more layers than there is room for");
            mostPictures = max((size_t)1, pictures.size() / 2);
            return false;
        }
        AllRows([](const DWORD* from, uint32_t* own, size_t bytes, CPoint, int) { memcpy(own, from, bytes); });
        hdr->success = 0;
        const int64_t t1 = Now();
        if(!Submit() || !Completed())
        {
            Fail("fallback, no answer");
            return false;
        }
        if(!hdr->success)
        {
            rejected = true;
            Fail("fallback, error");
            return false;
        }
        tables = true;
        ++trips;
#if VSFM_WEB_CANVAS
        if(result == 2)
        {
            Log("kept %zu pieces, %zu sheets, %zu squares, %u KB, pack %.3f ms, GPU %.3f ms, %zu glows of %zu, %zu rays, %zu through a lens, %zu of glass, %u passes, %u MB, %zu pictures", pieces.size(),
                sheets.size(), squares.size(), hdr->words / 256, Ms(t1 - t0), Ms(Now() - t1), glows.size(), lights.size(), rays.size(), smeared.size(), panes.size(), hdr->passes, hdr->field >> 18, pictures.size());
            return true;
        }
#endif
        const int64_t t2 = Now();
        const Kinds asked = Asked();
        if(check || samples < 2 || (asked & ~proven).any())
        {
            proven |= asked;
            ++samples;
            ++tests;
            processor();
            DrawGlowsAlone();
            DrawGlass();
            const int64_t t3 = Now();
            int worst = 0, shown = 0; // of the colours, and of how much of the film still shows
            size_t others = 0;
            CPoint where; // the pixel that differs most, and what it is in both
            int which = 0;
            uint32_t was = 0, there = 0;
            Rows(0, (int)squares.size(), [&](const DWORD* theirs, const uint32_t* own, size_t bytes, CPoint at, int of)
            {
                if(!memcmp(theirs, own, bytes)) return;
                for(size_t x = 0; x < bytes / 4; ++x)
                {
                    others += theirs[x] != own[x];
                    for(int k = 0; k < 24; k += 8)
                    {
                        const int off = abs((int)(theirs[x] >> k & 255) - (int)(own[x] >> k & 255));
                        if(off <= worst) continue;
                        worst = off;
                        where = at + CPoint((int)x, 0);
                        which = of;
                        was = theirs[x];
                        there = own[x];
                    }
                    shown = max(shown, abs((int)(theirs[x] >> 24) - (int)(own[x] >> 24)));
                }
            });
            Log("checked %zu pieces, %zu glows, %zu of glass, %zu squares, %zu pixels differ by up to %d and %d, processor %.3f ms, GPU %.3f + %.3f ms", pieces.size(), glows.size(), panes.size(),
                squares.size(), others, worst, shown, Ms(t3 - t2), Ms(t1 - t0), Ms(t2 - t1));
            if(worst > 1) Log("the worst at %d, %d of picture %d: %08x, by the GPU %08x", (int)where.x, (int)where.y, which, was, there);
            // (the light of glows and rays is worked out in floats. What still shows is a quotient of two colours, and beside black
            // or white one level of these is a third of it)
            const bool floats = !glows.empty() || !rays.empty() || !smeared.empty();
            if(worst > (floats ? 2 : 1) || shown > (floats ? 85 : 1))
            {
                rejected = true;
                Fail("mismatch");
            }
            return true;
        }
        AllRows([](DWORD* back, const uint32_t* own, size_t bytes, CPoint, int) { memcpy(back, own, bytes); });
        Log("render %zu pieces, %zu sheets, %zu squares, %u KB, pack %.3f ms, GPU %.3f ms, back %.3f ms, %zu glows of %zu, %zu rays, %zu through a lens, %zu of glass, %u passes, %u MB, %zu pictures", pieces.size(),
            sheets.size(), squares.size(), hdr->words / 256, Ms(t1 - t0), Ms(t2 - t1), Ms(Now() - t2), glows.size(), lights.size(), rays.size(), smeared.size(), panes.size(), hdr->passes, hdr->field >> 18, pictures.size());
        return true;
    }
};

void CanvasHost::Left(const char* why)
{
    if(client) client->Log("left to the processor: %s", why ? why : refused ? refused : "too much of it");
}

CanvasHost::CanvasHost() = default;
CanvasHost::~CanvasHost() = default;

void CanvasHost::Allow(bool on)
{
    client.reset();
    choice = FrameChoice();
    mode = Unknown;
    allowed = on;
    disabled = turn = false;
}

void CanvasHost::Frame(const SubPicDesc& to)
{
    if(client) client->Tidy();
    turn = false;
#if VSFM_WEB_CANVAS
    const vmod::WebFrames there = vmod::webFrames();
    if(there.device != device)
    {
        Allow(there.device != 0);
        device = there.device;
    }
    mode = !device ? Processor : there.always ? Always : Auto;
#else
    if(mode == Unknown)
    {
        wchar_t s[16];
        const DWORD n = Preference(L"VSFILTERMOD_CANVAS_BACKEND", allowed, s);
        mode = !n || n >= _countof(s) ? Processor : !_wcsicmp(s, L"auto") ? Auto : !_wcsicmp(s, L"vulkan") ? Always : Processor;
    }
#endif
    if(mode == Processor || disabled) return;
    if(mode == Always)
    {
        turn = true;
        return;
    }
    const bool ready = choice.Wanted() && Ready(to);
    if(disabled) return;
#if VSFM_WEB_CANVAS
    // (no session ends here by itself)
    if(client && !choice.Wanted())
    {
        client.reset();
        vmod::restWebFrames();
    }
#endif
    turn = choice.Next(ready);
    if(client) client->trips = client->tests = 0;
    begun = Now();
}

void CanvasHost::Done()
{
    if(mode != Auto || disabled) return;
    const double ms = (Now() - begun) * 1000. / PerSecond();
    const bool racing = choice.Racing();
    choice.Done(ms, !turn || (client && client->trips && !client->tests));
    if(racing && !choice.Racing() && client) client->Log(choice.Gpu() ? "selected" : "cpu");
}

bool CanvasHost::Ready(const SubPicDesc& to)
{
    if(disabled || to.bpp != 32 || to.w <= 0 || to.h <= 0 || CanvasClient::SquaresOf(to) > canvas::MostSquares) return false;
    if(!client) client.reset(new(std::nothrow) CanvasClient);
    if(!client) return false;
    client->Tidy();
    // (a picture larger than those before)
    if(client->hdr && client->frame < CanvasClient::SquaresOf(to)) client->Rest("resize");
    if(!client->hdr)
    {
        bool started = client->Start(to);
        while(!started && client->waiting && client->patience > 0)
        {
#if !VSFM_WEB_CANVAS
            const int64_t t = Now();
            Sleep(5);
            started = client->Start(to);
            client->patience -= Now() - t;
#endif
        }
        if(!started && !client->waiting)
        {
            client->Log("unavailable");
            disabled = true;
        }
        if(!started || !(client->patient || VSFM_WEB_CANVAS))
        {
            if(disabled) client.reset();
            return false;
        }
    }
    if(client->Ready()) return true;
    if(client->dead)
    {
        disabled = true;
        client.reset();
    }
    return false;
}

bool CanvasHost::Begin(const SubPicDesc& to)
{
    if(!turn) return false;
    if(client) client->Clear();
    if(!Ready(to)) return false;
    client->to = to;
    return true;
}

bool CanvasHost::Holds(const void* bits) const
{
    if(Empty()) return false;
    for(const SubPicDesc& d : client->pictures) if(d.bits == bits) return true;
    return false;
}

bool CanvasHost::Empty() const { return !client || (client->pieces.empty() && client->open.empty()); }

bool CanvasHost::Add(const SubPicDesc& to, const RasterizerNfo& info, const BYTE* sheet, COverlayGetter& colour, COverlayGetter* clip, const COverlayLit* lit, bool body,
                     const CRect& limit, bool rays, CRect& reach)
{
    if(!client || !client->hdr) return false;
    if(Empty())
    {
        if(!client->next) client->Clear(); // (what was refused may have left something)
        if(to.bpp != 32 || CanvasClient::SquaresOf(to) > client->hdr->mostSquares) return false;
        client->to = to;
    }
    if(!client->Goes(to)) return false;
    client->refused = nullptr;
    const bool taken = client->Add(info, sheet, colour, clip, lit, body, limit, rays, reach);
    refused = client->refused;
    return taken;
}

bool CanvasHost::AddPainted(const SubPicDesc& to, const CRect& r, const unsigned short* pixels, MOD_BLEND mode, float opacity, bool share)
{
    if(!client || !client->hdr) return false;
    if(Empty())
    {
        if(!client->next) client->Clear();
        if(to.bpp != 32 || CanvasClient::SquaresOf(to) > client->hdr->mostSquares) return false;
        client->to = to;
    }
    refused = nullptr;
    return client->Goes(to) && client->AddPainted(r, pixels, mode, opacity, share);
}

bool CanvasHost::AddLayer(const SubPicDesc& to, const SubPicDesc& layer, const CRect& r, MOD_BLEND mode, bool over, bool share)
{
    // (alone it is not worth the way there and back)
    refused = "a layer by itself";
    if(Empty() || !client->hdr || !client->Fits(layer)) return false;
    refused = "more layers than there is room for";
    if(!client->Goes(to)) return false;
    const int of = client->PictureOf(layer);
    if(of < 0) return false;
    refused = nullptr;
    return client->AddLayer(of, r, mode, over, share);
}

bool CanvasHost::Smear(const RasterizerNfo& info, COverlayGetter& colour, COverlayGetter* clip, const COverlayLit* lit, const CRect& limit, const SharpCard& card)
{
    if(!client || !client->hdr) return false;
    if(Empty()) client->Clear();
    client->refused = nullptr;
    const bool taken = client->Smear(info, colour, clip, lit, limit, card);
    refused = client->refused;
    if(!taken) client->next.reset();
    return taken;
}

void CanvasHost::Draw(const std::function<void()>& processor, bool whole)
{
    // what was drawn before these, and waits
    DrawGlowsAlone();
    DrawGlass();
#if VSFM_WEB_CANVAS
    if(client)
    {
        client->whole = whole;
        client->film = !BlendShare();
    }
#endif
    if(!client || !client->hdr || !client->Draw(processor)) processor();
    if(!client) return;
    client->Clear();
    if(!client->dead) return;
    disabled = true;
    client.reset();
}

}
}
#endif
