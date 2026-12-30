#include "stdafx.h"
#include "GlassClient.h"
#if VSFM_NATIVE_GPU
#include "GlassProtocol.h"
#include "ComputeSession.h"
#include "Parallel.h"
#include <cstdarg>
#include <new>

namespace vsfm {
namespace gpu {
namespace {

enum Mode : unsigned { Processor, Always, Auto };
constexpr size_t Enough = 32768, Least = 6144; // pixels of glass in a frame, to open a session for them, and what a letter counts at least

Mode Preferred(bool allowed)
{
    wchar_t s[16];
    const DWORD n = Preference(L"VSFILTERMOD_GLASS_BACKEND", allowed, s);
    if(!n || n >= _countof(s)) return Processor;
    return !_wcsicmp(s, L"auto") ? Auto : !_wcsicmp(s, L"vulkan") ? Always : Processor;
}

struct KeptColours : COverlayGetter
{
    const GlassJob& job;
    explicit KeptColours(const GlassJob& j) : job(j) {}
    DWORD at(int x, int y) const { return ((const DWORD*)job.colours.get())[(size_t)job.piece.w * (job.piece.h - 1 - y) + x]; }
    DWORD getcolor1(int x, int y) { return job.colours ? at(x, y) : job.first; }
    DWORD getcolor2(int x, int y) { return job.colours ? at(x, y) : job.second; }
    bool plain() { return !job.colours; }
};

bool Meet(const RECT& a, const RECT& b)
{
    return a.left < b.right && b.left < a.right && a.top < b.bottom && b.top < a.bottom;
}

DWORD* Row(const GlassPiece& g, int x, int y) { return (DWORD*)((char*)g.bits + (ptrdiff_t)y * g.pitch) + x; }

// What is known of submissions of about one size
struct Kind
{
    unsigned samples = 0, slow = 0, rest = 0, wins = 0;
    int64_t device = 0, cpu = 0;
};

}

void GlassJob::Draw() const
{
    KeptColours colour(*this);
    DrawGlassPiece(piece, colour, sung, lit.get());
}

struct GlassClient : Channel<glass::Header>
{
    const Mode mode;
    bool ready = false, started = false, dead = false, waiting = false, trace = false;
    int64_t freq = 0;
    Kind kinds[2][5][6];
    unsigned idle = 0, away = 0;
    std::vector<int> part;           // the part of the picture a piece reads, by its first piece
    std::vector<CRect> area;         // of that part
    std::vector<size_t> begin;       // where it is in the packet
    std::vector<unsigned> wave;
    std::vector<double> lamps, last;

    explicit GlassClient(Mode m) : mode(m)
    {
        wchar_t flag[4];
        trace = GetEnvironmentVariableW(L"VSFILTERMOD_GLASS_TRACE", flag, _countof(flag)) == 1 && flag[0] == L'1';
        LARGE_INTEGER f;
        QueryPerformanceFrequency(&f);
        freq = f.QuadPart;
    }

    void Log(const char* format, ...) const
    {
        if(!trace) return;
        char msg[256] = "VSFM glass ";
        va_list args;
        va_start(args, format);
        const int n = _vsnprintf_s(msg + 11, sizeof(msg) - 12, _TRUNCATE, format, args);
        va_end(args);
        strcat_s(msg, "\n");
        OutputDebugStringA(msg);
        const HANDLE err = GetStdHandle(STD_ERROR_HANDLE);
        DWORD written;
        if(n && err && err != INVALID_HANDLE_VALUE) WriteFile(err, msg, (DWORD)strlen(msg), &written, nullptr);
    }
    double Ms(int64_t t) const { return t * 1000. / freq; }

    bool Start()
    {
        const bool opened = Open(Effect::Glass, 1);
        if(opened) Log("launch ");
        else if(busy && !waiting) Log("busy ");
        waiting = !opened && busy;
        return opened;
    }

    void Fail(const char* what)
    {
        if(Expired()) return Rest();
        Log(what);
        dead = true;
        Close();
    }

    // The session ended for want of work: the next one is measured and checked anew
    void Tidy()
    {
        if(Expired()) Rest();
    }

    void Rest()
    {
        Log("released ");
        Close();
        ready = started = false;
        for(auto& lit : kinds) for(auto& count : lit) for(Kind& k : count) k = Kind();
    }

    bool Ready()
    {
        if(dead || started) return !dead && ready;
        const DWORD status = PollStartup(freq);
        if(status == WAIT_TIMEOUT) return false;
        if(status != WAIT_OBJECT_0 || !hdr->available)
        {
            Fail("unavailable ");
            return false;
        }
        started = ready = true;
        if(hdr->available & Reused) Log("reuse ");
        Log("ready-%s %.0f ms", hdr->available & 2 ? "direct" : "staged", Ms(Now() - launch));
        return true;
    }

    bool Wants()
    {
        if(Expired()) Rest();
        if(!hdr || !Ready()) return false;
        if(!away) return true;
        --away;
        return false;
    }

    Kind& KindOf(const std::vector<GlassJob>& jobs)
    {
        size_t pixels = 0;
        bool lit = false;
        for(const GlassJob& j : jobs)
        {
            pixels += (size_t)j.piece.w * j.piece.h;
            lit = lit || j.lit;
        }
        int size = 0;
        while(size < 5 && pixels > (size_t)4096 << (2 * size)) ++size;
        const size_t n = jobs.size();
        return kinds[lit][n < 2 ? 0 : n < 4 ? 1 : n < 9 ? 2 : n < 21 ? 3 : 4][size];
    }

    // The parts of the picture: those that overlap are one, as what one piece draws there another may see
    bool Lay(const std::vector<GlassJob>& jobs)
    {
        const int n = (int)jobs.size();
        part.resize(n);
        area.resize(n);
        begin.assign(n, 0);
        for(int i = 0; i < n; ++i) { part[i] = i; area[i] = jobs[i].reads; }
        for(bool again = true; again;)
        {
            again = false;
            for(int i = 0; i < n; ++i)
            {
                if(part[i] != i) continue;
                for(int k = i + 1; k < n; ++k)
                {
                    if(part[k] != k || !Meet(area[i], area[k])) continue;
                    area[i] |= area[k];
                    part[k] = i;
                    again = true;
                }
            }
        }
        size_t at = 0;
        for(int i = 0; i < n; ++i)
        {
            while(part[i] != part[part[i]]) part[i] = part[part[i]];
            if(part[i] != i) continue;
            begin[i] = at;
            at += (size_t)area[i].Width() * area[i].Height();
            if(at > glass::MostPicture) return false;
        }
        hdr->picture = (uint32_t)at;
        for(int i = 0; i < n; ++i)
        {
            if(part[i] != i) continue;
            const CRect& a = area[i];
            uint32_t* const to = glass::PictureOf(hdr) + begin[i];
            const GlassPiece& g = jobs[i].piece;
            ParallelRows(a.Height(), a.Width(), [&](int r0, int r1)
            {
                for(int r = r0; r < r1; ++r) memcpy(to + (size_t)r * a.Width(), Row(g, a.left, a.top + r), (size_t)a.Width() * 4);
            }, 32, 131072);
        }
        return true;
    }

    // A piece comes after those that it sees and those that see it. The rest of them are drawn at once
    unsigned Waves(const std::vector<GlassJob>& jobs)
    {
        unsigned most = 0;
        wave.assign(jobs.size(), 0);
        for(size_t i = 0; i < jobs.size(); ++i)
        {
            const CRect at = jobs[i].piece.place();
            for(size_t k = 0; k < i; ++k)
                if(wave[k] >= wave[i] && (Meet(jobs[i].reads, jobs[k].piece.place()) || Meet(at, jobs[k].reads))) wave[i] = wave[k] + 1;
            most = max(most, wave[i] + 1);
        }
        return most;
    }

    bool Pack(const std::vector<GlassJob>& jobs)
    {
        using namespace glass;
        if(!Lay(jobs)) return false;
        Tables& tables = *TablesOf(hdr);
        uint32_t* const data = DataOf(hdr);
        size_t at = 0, place = 0, lamp = 0, lampAt = 0, tiles = 0;
        last.clear();
        for(size_t i = 0; i < jobs.size(); ++i)
        {
            const GlassJob& j = jobs[i];
            const GlassPiece& g = j.piece;
            Piece& p = tables.pieces[i];
            const CRect& a = area[part[i]];
            const size_t count = (size_t)g.w * g.h, stride = ((size_t)g.w + 7) / 8 * 8;
            tiles += (size_t)((g.w + 7) / 8) * ((g.h + 7) / 8);
            if(at + stride / 4 * g.h + (j.colours ? count : 0) + 2 * tiles > DataBytes / 4 || tiles > MostTiles) return false;
            memset(&p, 0, sizeof p);
            p.w = g.w;
            p.h = g.h;
            p.bw = j.reads.Width();
            p.bh = j.reads.Height();
            p.ox = g.fx - j.reads.left;
            p.oy = g.fy - j.reads.top;
            p.flags = (g.bevel > 0 ? Bevel : 0) | (j.lit ? Lit : 0) | (g.own ? Own : 0) | (g.group ? Group : 0) |
                      (g.share ? Share : 0) | (j.colours ? Colours : 0);
            if(g.bevel > 0)
            {
                p.box = g.box();
                p.rise = g.rise();
            }
            p.pitch = a.Width();
            p.picture = (uint32_t)(begin[part[i]] + (size_t)(j.reads.top - a.top) * a.Width() + j.reads.left - a.left);
            p.place = (uint32_t)place;
            place += count;
            p.bend = g.bend;
            p.light = g.light;
            p.body = g.body;
            p.hdr = g.hdr;
            p.cover = (uint32_t)at;
            for(int r = 0; r < g.h; ++r)
            {
                char* const to = (char*)(data + at) + stride * r;
                memcpy(to, g.cover + (size_t)g.w * r, g.w);
                memset(to + g.w, 0, stride - g.w);
            }
            at += stride / 4 * g.h;
            p.sung = j.sung;
            p.first = j.first;
            p.second = j.second;
            if(j.colours)
            {
                p.colours = (uint32_t)at;
                memcpy(data + at, j.colours.get(), count * 4);
                at += count;
            }
            if(!j.lit) continue;
            p.card[0] = g.tilt;
            j.lit->numbers(p.card + 1, lamps);
            p.lens = j.lit->lens();
            p.lamps = (int32_t)(lamps.size() / LampSize);
            if(lamps != last) // the letters of a line mostly have the same ones
            {
                if(lamp + lamps.size() > LampDoubles) return false;
                memcpy(tables.lamps + lamp, lamps.data(), lamps.size() * sizeof(double));
                lampAt = lamp;
                lamp += lamps.size();
                last.swap(lamps);
            }
            p.lampAt = (uint32_t)lampAt;
        }
        hdr->pixels = (uint32_t)place;
        hdr->lamps = (uint32_t)lamp;
        hdr->tiles = (uint32_t)tiles;
        hdr->tilesAt = (uint32_t)at;
        auto list = [&](size_t i, bool covered)
        {
            const Piece& p = tables.pieces[i];
            const size_t stride = ((size_t)p.w + 7) / 8;
            const uint64_t* const cover = (const uint64_t*)(data + p.cover);
            for(int y = 0; y < p.h; y += 8)
                for(size_t x = 0; x < stride; ++x)
                {
                    uint64_t any = !covered;
                    for(int r = y; r < min(y + 8, p.h) && !any; ++r) any = cover[stride * r + x];
                    if(any) data[at++] = (uint32_t)(i << 24 | y / 8 << 12 | x);
                }
        };
        // Only the preparation list can be reordered. The drawing waves
        // below retain the original dependencies between pieces.
        for(size_t i = 0; i < jobs.size(); ++i) if(tables.pieces[i].flags & Bevel) list(i, false);
        hdr->bevelled = (uint32_t)(at - hdr->tilesAt);
        for(size_t i = 0; i < jobs.size(); ++i) if(!(tables.pieces[i].flags & Bevel)) list(i, false);
        hdr->waves = Waves(jobs);
        for(unsigned k = 0; k < hdr->waves; ++k)
        {
            const size_t from = at;
            for(size_t i = 0; i < jobs.size(); ++i) if(wave[i] == k) list(i, true);
            hdr->wave[k].at = (uint32_t)from;
            hdr->wave[k].tiles = (uint32_t)(at - from);
        }
        hdr->data = (uint32_t)at;
        return true;
    }

    // What a piece covers of the packet's picture, row by row, with where that is on the real one
    template<class F> bool Rows(const std::vector<GlassJob>& jobs, F each) const
    {
        for(size_t i = 0; i < jobs.size(); ++i)
        {
            const GlassPiece& g = jobs[i].piece;
            const CRect& a = area[part[i]];
            const uint32_t* from = glass::PictureOf(hdr) + begin[part[i]] + (size_t)(g.fy - a.top) * a.Width() + g.fx - a.left;
            for(int r = 0; r < g.h; ++r, from += a.Width())
                if(!each(Row(g, g.fx, g.fy + r), from, (size_t)g.w * 4)) return false;
        }
        return true;
    }

    bool Draw(const std::vector<GlassJob>& jobs)
    {
        if(Expired()) Rest();
        if(!hdr || !Ready()) return false;
        Kind& k = KindOf(jobs);
        const bool probe = k.samples < 2;
        if(k.rest)
        {
            --k.rest;
            return Pass();
        }
        // CPU comparisons interrupt consecutive GPU submissions. If the
        // first two timings are close, let the device warm up before
        // committing to 250 CPU draws. Clearly slower devices skip the trial.
        const bool trial = !probe && mode == Auto && k.device * 10 >= k.cpu * 9;
        if(trial && (k.device * 10 > k.cpu * 14 || k.samples >= 5))
        {
            // The processor draws these. Its work or its clock may change, so that is looked at again later
            Log("cpu %.3f ms, GPU %.3f ms", Ms(k.cpu), Ms(k.device));
            k = Kind();
            k.rest = 250;
            return Pass();
        }
        Touch();
        const int64_t start = Now();
        if(!Pack(jobs)) return false;
        hdr->success = 0;
        if(!Submit() || !Completed())
        {
            Fail("fallback no answer");
            return false;
        }
        if(!hdr->success)
        {
            rejected = true;
            Log("error ");
            Fail("fallback ");
            return false;
        }
        int64_t cpu = 0, device = Now() - start;
        if(probe)
        {
            const int64_t before = Now();
            for(const GlassJob& j : jobs) j.Draw();
            cpu = Now() - before;
            if(!Rows(jobs, [](const DWORD* to, const uint32_t* from, size_t bytes) { return !memcmp(to, from, bytes); }))
            {
                rejected = true;
                Fail("mismatch ");
                return true; // the processor has drawn it
            }
        }
        const int64_t back = Now();
        Rows(jobs, [](DWORD* to, const uint32_t* from, size_t bytes) { memcpy(to, from, bytes); return true; });
        device += Now() - back;
        idle = 0;
        if(probe)
        {
            k.cpu = k.samples ? min(k.cpu, cpu) : cpu;
            k.device = k.samples ? min(k.device, device) : device; // the first one may still set the device up
            k.samples++;
        }
        else if(trial)
        {
            // Require the usual 10% margin in two of up to three normal
            // draws. Both pixel checks already passed for this kind.
            ++k.samples;
            if(device * 10 < k.cpu * 9 && ++k.wins == 2) k.device = device;
        }
        else if(mode == Auto)
        {
            k.slow = device * 10 > k.cpu * 14 ? k.slow + 1 : 0;
            if(k.slow >= 3)
            {
                Log("slow %.3f ms, processor %.3f ms", Ms(device), Ms(k.cpu));
                k = Kind();
                k.rest = 45;
            }
        }
        Log("%s %zu pieces, %u pixels, %u waves, processor %.3f ms, GPU %.3f ms", probe ? "verified" : "render", jobs.size(), hdr->pixels,
            hdr->waves, Ms(cpu), Ms(device));
        return true;
    }

    // The processor draws this. If it has long drawn all of them, glass does not wait for a while
    bool Pass()
    {
        if(++idle >= 100)
        {
            idle = 0;
            away = 1000;
        }
        return false;
    }
};

GlassHost::~GlassHost() { delete client; }

void GlassHost::Allow(bool on)
{
    delete client;
    client = nullptr;
    disabled = false;
    allowed = on;
}

void GlassHost::Tidy()
{
    pixels = 0;
    if(client) client->Tidy();
}

void GlassHost::Drop()
{
    delete client;
    client = nullptr;
    disabled = true;
}

bool GlassHost::Wants(size_t more)
{
    if(disabled) return false;
    if(client && client->hdr)
    {
        const bool now = client->Wants();
        if(client->dead) Drop();
        return now;
    }
    const Mode mode = client ? client->mode : Preferred(allowed);
    if(mode == Processor)
    {
        disabled = true;
        return false;
    }
    pixels += max(more, Least);
    if(mode == Auto && pixels < Enough) return false;
    if(!client) client = new(std::nothrow) GlassClient(mode);
    if(client && (client->Start() || client->waiting)) return false;
    if(client) client->Log("unavailable ");
    Drop();
    return false;
}

bool GlassQueue::Take(const GlassPiece& g, BigBlock& cover, COverlayGetter& colour, int sung, const COverlayLit* lit)
{
    const size_t count = (size_t)g.w * g.h;
    const CRect reads = g.reads();
    const size_t seen = (size_t)reads.Width() * reads.Height();
    if(g.w > 32760 || g.h > 32760 || count > glass::MostPixels || seen > glass::MostPicture) return false;
    if(lit && (lit->shaded() || lit->lightCount() > glass::MostLamps || (lit->lens() != 0 && lit->lens() != 4))) return false;
    GlassHost* const host = CurrentGlassHost();
    if(!host || !host->Wants(count)) return false;
    if(!jobs.empty() && (jobs.size() == glass::MostPieces || pixels + count > glass::MostPixels ||
                         picture + seen > glass::MostPicture || jobs.back().piece.bits != g.bits)) Draw();
    GlassJob j;
    j.piece = g;
    j.reads = reads;
    j.sung = sung;
    if(colour.plain())
    {
        j.first = colour.getcolor1(0, 0);
        j.second = colour.getcolor2(0, 0);
    }
    else
    {
        j.colours.reset(BigAlloc(count * 4));
        if(!j.colours) return false;
        DWORD* const to = (DWORD*)j.colours.get();
        ParallelRows(g.h, colour.costly() ? g.w * 8 : g.w, [&](int r0, int r1)
        {
            for(int r = r0; r < r1; ++r)
                for(int c = 0; c < g.w; ++c)
                {
                    const size_t at = (size_t)g.w * r + c;
                    to[at] = !g.cover[at] ? 0 : c < sung ? colour.getcolor1(c, g.h - 1 - r) : colour.getcolor2(c, g.h - 1 - r);
                }
        });
    }
    if(lit) j.lit.reset(new COverlayLit(*lit));
    j.cover = std::move(cover);
    jobs.push_back(std::move(j));
    pixels += count;
    picture += seen;
    return true;
}

bool GlassQueue::Touches(const DWORD* bits, const RECT* area) const
{
    if(!area) return !jobs.empty();
    for(const GlassJob& j : jobs)
        if(j.piece.bits == bits && Meet(j.reads, *area)) return true;
    return false;
}

void GlassQueue::Draw()
{
    std::vector<GlassJob> now;
    now.swap(jobs);
    pixels = picture = 0;
    GlassHost* const host = CurrentGlassHost();
    bool drawn = false;
    if(host && host->client)
    {
        drawn = host->client->Draw(now);
        if(host->client->dead) host->Drop();
    }
    if(!drawn) for(const GlassJob& j : now) j.Draw();
}

}
}
#endif
