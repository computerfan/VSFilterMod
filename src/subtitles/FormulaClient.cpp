#include "stdafx.h"
#include "FormulaClient.h"
#if VSFM_NATIVE_GPU
#include "ComputeSession.h"
#include "Parallel.h"
#include <cfloat>
#include <cmath>
#include <cstdarg>
#include <new>
#include <xmmintrin.h>
#undef min
#undef max

namespace vsfm {
namespace gpu {

using namespace formulas;

namespace {

enum Mode : unsigned { Processor, Always, Auto };
// Operations of all pixels. A round trip to the GPU takes a quarter of a millisecond or so, in which all threads of a
// processor do some millions of them
constexpr double Enough = 24e6; // in a frame, for a session to be opened
constexpr double Least = 2e6;   // of one piece of work

Mode Preferred(bool allowed)
{
    wchar_t s[16];
    const DWORD n = Preference(L"VSFILTERMOD_FORMULA_BACKEND", allowed, s);
    if(!n || n >= _countof(s)) return Processor;
    return !_wcsicmp(s, L"auto") ? Auto : !_wcsicmp(s, L"vulkan") ? Always : Processor;
}

bool Trace()
{
    static const bool on = [] {
        wchar_t flag[4];
        return GetEnvironmentVariableW(L"VSFILTERMOD_FORMULA_TRACE", flag, _countof(flag)) == 1 && flag[0] == L'1';
    }();
    return on;
}

void Log(const char* format, ...)
{
    if(!Trace()) return;
    char msg[256] = "VSFM formula ";
    va_list args;
    va_start(args, format);
    const int n = _vsnprintf_s(msg + 13, sizeof(msg) - 14, _TRUNCATE, format, args);
    va_end(args);
    strcat_s(msg, "\n");
    OutputDebugStringA(msg);
    const HANDLE err = GetStdHandle(STD_ERROR_HANDLE);
    DWORD written;
    if(n && err && err != INVALID_HANDLE_VALUE) WriteFile(err, msg, (DWORD)strlen(msg), &written, nullptr);
}

// row by row, by several threads where there is much
void CopyRows(void* to, size_t step, const void* from, ptrdiff_t pitch, size_t bytes, int rows)
{
    ParallelRows(rows, (int)(bytes / 4 + 1), [&](int r0, int r1)
    {
        for(int r = r0; r < r1; ++r) memcpy((char*)to + step * r, (const char*)from + pitch * r, bytes);
    }, 32, 131072);
}

}

// What is known of one kind of work
struct FormulaKind
{
    unsigned samples = 0, slow = 0, rest = 0, wins = 0, alone = 0; // alone: times of the processor without a comparison
    unsigned lost = 0; // how often the processor has won
    int64_t device = 0, cpu = 0;
    bool never = false; // its formulas are not for the GPU
};

struct FormulaClient : Channel<Header>
{
    const Mode mode;
    bool started = false, dead = false, waiting = false, preparing = false;
    int64_t freq = 0;
    std::map<std::pair<Key128, unsigned>, uint32_t> ready; // the programs, by their operations and the results wanted
    std::vector<std::pair<Key128, unsigned> > asked;
    std::map<std::pair<Key128, unsigned>, FormulaKind> kinds;     // by the tag, and by what it does and how much of it
    std::vector<formulas::Dot> dots;
    std::vector<uint32_t> tiles;

    // (a batch works with them)
    using Session::Touch;
    using Session::Submit;
    using Session::Completed;

    explicit FormulaClient(Mode m) : mode(m)
    {
        LARGE_INTEGER f;
        QueryPerformanceFrequency(&f);
        freq = f.QuadPart;
    }

    double Ms(int64_t t) const { return t * 1000. / freq; }
    // Whether the GPU is worth it: faster by a tenth, and by 0.4 ms, as the frame around it waits for the GPU as well
    bool Gains(int64_t device, int64_t cpu) const { return device * 10 < cpu * 9 && (cpu - device) * 2500 > freq; }

    bool Start(double frame)
    {
        // room for some pictures of the video's size there and back
        const double words = frame * 8;
        const bool opened = Open(Effect::Formulas, 1, (uint32_t)std::min(std::max(words, (double)LeastData), (double)MostData));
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

    // The driver gave no result, or a wrong one: this device is not used for formulas again
    void Refuse()
    {
        rejected = true;
        Log("error ");
        Fail("fallback ");
    }
    void Mismatch()
    {
        rejected = true;
        Fail("mismatch ");
    }

    // The session ended for want of work: the next one makes the programs again, and is measured and checked anew.
    // What the processor does better is still known, so that no session is opened for that alone
    void Tidy()
    {
        if(Expired()) Rest();
    }

    void Rest()
    {
        Log("released ");
        Close();
        started = preparing = false;
        ready.clear();
        for(auto k = kinds.begin(); k != kinds.end();)
        {
            FormulaKind known;
            known.never = k->second.never;
            known.lost = k->second.lost;
            known.rest = known.lost ? k->second.rest : 0;
            if(known.never || known.lost) (k++)->second = known;
            else k = kinds.erase(k);
        }
    }

    bool Ready()
    {
        if(dead || !hdr) return false;
        if(!started)
        {
            const DWORD status = PollStartup(freq);
            if(status == WAIT_TIMEOUT) return false;
            if(status != WAIT_OBJECT_0 || !hdr->available)
            {
                Fail("unavailable ");
                return false;
            }
            started = true;
            if(hdr->available & Reused) Log("reuse ");
            Log("ready-%s %.0f ms", hdr->available & 2 ? "direct" : "staged", Ms(Now() - launch));
        }
        if(preparing)
        {
            // the driver translates the programs, while the processor draws. A very long one can take it many seconds
            const DWORD status = PollStartup(freq, 30);
            if(status == WAIT_TIMEOUT) return false;
            if(status != WAIT_OBJECT_0 || !hdr->success)
            {
                rejected = true;
                Fail("fallback no programs");
                return false;
            }
            preparing = false;
            for(size_t i = 0; i < asked.size(); ++i)
            {
                const uint32_t slot = TablesOf(hdr)->programs[i].slot;
                if(slot == Later) continue;
                ready[asked[i]] = slot;
                Log(slot == None ? "refused %u operations" : "made %u operations", (TablesOf(hdr)->programs[i].length - 5) / 5);
            }
            Log("prepared %zu in %.0f ms", asked.size(), Ms(Now() - launch));
        }
        return true;
    }

    // the first of those that are not there yet
    void Prepare(const std::vector<std::pair<const made::Program*, unsigned> >& need)
    {
        asked.clear();
        uint32_t at = 0;
        for(const auto& n : need)
        {
            const auto key = std::make_pair(n.first->gridKey, n.second);
            if(ready.count(key) || std::find(asked.begin(), asked.end(), key) != asked.end()) continue;
            const std::vector<int>& code = n.first->gridCode;
            if(asked.size() == MostPrograms || code.size() > MostParams - at) break;
            formulas::Program& p = TablesOf(hdr)->programs[asked.size()];
            p.at = at;
            p.length = (uint32_t)code.size();
            p.mask = n.second;
            p.slot = None;
            memcpy(ParamsOf(hdr) + at, code.data(), code.size() * 4);
            at += p.length;
            asked.push_back(key);
        }
        if(asked.empty()) return;
        hdr->prepare = (uint32_t)asked.size();
        hdr->success = 0;
        launch = Now(); // (it may take as long as a start)
        Touch();
        if(Submit())
        {
            preparing = true;
            Log("preparing %zu", asked.size());
        }
        else Fail("fallback no answer");
    }

    // A kind of work has been done, by both or by the GPU alone
    void Note(FormulaKind& k, bool probe, int64_t device, int64_t cpu, double pixels)
    {
        if(probe)
        {
            k.cpu = k.samples ? std::min(k.cpu, cpu) : cpu;
            k.device = k.samples ? std::min(k.device, device) : device; // the first one may still set the device up
            k.samples++;
        }
        else if(!Gains(k.device, k.cpu))
        {
            // on trial: two of three draws have to be worth it
            ++k.samples;
            if(Gains(device, k.cpu) && ++k.wins == 2) k.device = device;
        }
        else if(mode == Auto)
        {
            k.slow = device * 10 > k.cpu * 14 ? k.slow + 1 : 0;
            if(k.slow >= 3)
            {
                Log("slow %.3f ms, processor %.3f ms", Ms(device), Ms(k.cpu));
                k = FormulaKind();
                k.rest = 45;
            }
        }
        Log("%s %.0f pixels, %u calls, processor %.3f ms, GPU %.3f ms", probe ? "verified" : "render", pixels, hdr->calls, Ms(cpu), Ms(device));
    }
};

FormulaHost::~FormulaHost() { delete client; }

void FormulaHost::Allow(bool on)
{
    delete client;
    client = nullptr;
    disabled = false;
    allowed = on;
}

void FormulaHost::Tidy()
{
    work = 0;
    if(client) client->Tidy();
}

void FormulaHost::Tell(const made::Tag& tag, bool steps)
{
    std::string why;
    if(!Trace() || !tag.Error().empty() || tag.Work(steps, &why) > 0 || why.empty()) return;
    if(told.insert(std::make_pair(tag.Key(), steps)).second) Log("cpu \\~%s, %s", tag.name.c_str(), why.c_str());
}

void FormulaHost::Drop()
{
    delete client;
    client = nullptr;
    disabled = true;
}

FormulaBatch::FormulaBatch(const made::Tag& tag, What what, double n, double frame, double dots)
    : pixels(n)
{
    FormulaHost* const h = CurrentFormulaHost();
    if(!h || h->disabled || !(pixels > 0) || tag.native) return;
    const double each = tag.Work(what == Steps), work = each > 0 ? pixels * each + dots : 0;
    if(InterlockedCompareExchange(&h->taken, 1, 0))
    {
        if(what != Steps || h->thread != GetCurrentThreadId() || h->now->ups || h->now->calls || h->now->checking) return;
        outer = h->now;
    }
    host = h;
    h->now = this;
    h->thread = GetCurrentThreadId();
    if(!(work > 0))
    {
        h->Tell(tag, what == Steps);
        return;
    }
    // (pixels: by half of an octave; dots: by a whole one)
    const auto kindOf = std::make_pair(tag.Key(), what | (unsigned)(2 * std::log2(pixels)) << 3 | (dots > 1 ? (unsigned)std::log2(dots) + 1 : 0) << 16);
    if(h->client)
    {
        const auto known = h->client->kinds.find(kindOf);
        if(known != h->client->kinds.end())
        {
            if(known->second.never) return;
            if(known->second.rest)
            {
                --known->second.rest;
                return;
            }
        }
    }
    if(!h->client || !h->client->hdr)
    {
        const Mode mode = h->client ? h->client->mode : Preferred(h->allowed);
        if(mode == Processor)
        {
            h->disabled = true;
            return;
        }
        h->work = h->work + work;
        if(mode == Auto && h->work < Enough) return;
        if(!h->client) h->client = new(std::nothrow) FormulaClient(mode);
        if(h->client && (h->client->Start(frame) || h->client->waiting)) return;
        if(h->client) Log("unavailable ");
        h->Drop();
        return;
    }
    FormulaClient& c = *h->client;
    if(!outer) c.Tidy();
    if(!c.Ready() || (c.mode == Auto && work < Least)) return;
    if(!outer && c.kinds.size() > 4096) c.kinds.clear();
    FormulaKind& k = c.kinds[kindOf];
    if(c.mode == Auto && k.alone >= 2 && !c.Gains(k.device, k.cpu) && (k.device * 10 > k.cpu * 14 || k.samples >= 5))
    {
        // The processor does this. Its work or its clock may change, so that is looked at again later. Both draw then, so each time
        // it is after twice as many draws, or four times as many if the GPU was far behind
        Log("cpu %.3f ms, GPU %.3f ms", c.Ms(k.cpu), c.Ms(k.device));
        const unsigned lost = std::min(k.lost + (k.device > k.cpu * 2 ? 2u : 1u), 9u);
        k = FormulaKind();
        k.lost = lost;
        k.rest = 125u << lost;
        return;
    }
    client = &c;
    kind = &k;
    // (what the comparison takes is part of the first times of the processor)
    timing = c.mode == Auto && k.samples >= 2 && k.alone < 2;
    open = !timing;
    start = Now();
    c.Touch();
}

FormulaBatch::~FormulaBatch()
{
    if(!host) return;
    if(timing && !client->dead)
    {
        const int64_t cpu = Now() - start;
        kind->cpu = std::min(kind->cpu, cpu);
        kind->alone++;
        Log("isolate processor %.3f ms", client->Ms(cpu));
    }
    if(outer)
    {
        host->now = outer;
        // (that one's session is gone, or is at work on the programs of this)
        const bool gone = !host->client || host->client->dead || !host->client->hdr;
        if(gone || host->client->preparing) outer->open = false;
        if(gone) outer->timing = false;
        return;
    }
    host->now = nullptr;
    host->thread = 0;
    if(host->client && host->client->dead) host->Drop();
    InterlockedExchange(&host->taken, 0);
}

uint32_t* FormulaBatch::Params() const { return ParamsOf(client->hdr); }

void FormulaBatch::Large()
{
    if(open) Log("too large ");
    if(open) kind->rest = 250;
    open = false;
}

void FormulaBatch::Need(const made::Program& p, unsigned mask)
{
    if(!open) return;
    if(p.gridCode.empty())
    {
        kind->never = true;
        open = false;
        return;
    }
    need.push_back(std::make_pair(&p, mask));
}

bool FormulaBatch::Go()
{
    if(!open) return false;
    bool all = true;
    for(const auto& n : need)
    {
        const auto r = client->ready.find(std::make_pair(n.first->gridKey, n.second));
        if(r == client->ready.end()) all = false;
        else if(r->second == None)
        {
            kind->never = true;
            open = false;
            return false;
        }
    }
    if(!all)
    {
        client->Prepare(need);
        open = false;
    }
    return ready = open;
}

uint32_t FormulaBatch::Room(size_t words)
{
    if(!open) return 0;
    if(words > client->hdr->mostPlanes - planes)
    {
        Large();
        return 0;
    }
    const uint32_t at = planes;
    planes += (uint32_t)words;
    return at;
}

uint32_t FormulaBatch::Plane(const float* first, size_t pad, size_t size, bool upload)
{
    if(!open || !first) return 0;
    const auto there = known.find(first);
    if(there != known.end()) return there->second;
    const uint32_t at = Room(size);
    if(!open) return 0;
    if(ups == MostMoves || (upload && size > client->hdr->mostData - data))
    {
        Large();
        return 0;
    }
    TablesOf(client->hdr)->ups[ups++] = {at, upload ? data : None, (uint32_t)size};
    if(upload)
    {
        const size_t part = 16384;
        CopyRows(DataOf(client->hdr) + data, part * 4, first - pad, (ptrdiff_t)part * 4, part * 4, (int)(size / part));
        const size_t whole = size / part * part;
        memcpy(DataOf(client->hdr) + data + whole, first - pad + whole, (size - whole) * 4);
        data += (uint32_t)size;
    }
    return known[first] = at + (uint32_t)pad;
}

uint32_t FormulaBatch::Pixels(const void* from, ptrdiff_t pitch, size_t bytes, int rows)
{
    const size_t size = bytes / 4 * rows;
    const uint32_t at = Room(size);
    if(!open) return 0;
    if(ups == MostMoves || size > client->hdr->mostData - data)
    {
        Large();
        return 0;
    }
    TablesOf(client->hdr)->ups[ups++] = {at, data, (uint32_t)size};
    CopyRows(DataOf(client->hdr) + data, bytes, from, pitch, bytes, rows);
    data += (uint32_t)size;
    return at;
}

void FormulaBatch::Back(uint32_t plane, size_t words)
{
    if(!open) return;
    if(backs.size() == MostMoves || words > client->hdr->mostData - data) return Large();
    TablesOf(client->hdr)->downs[backs.size()] = {plane, data, (uint32_t)words};
    backs.push_back(std::make_pair(data, words));
    data += (uint32_t)words;
}

void FormulaBatch::Copy(const float* first, size_t pitch, size_t size)
{
    if(!open) return;
    const auto there = known.find(first);
    if(there == known.end()) return Stop();
    held.insert(first);
    Back(there->second - (uint32_t)(pitch + 1), size);
}

uint32_t* FormulaBatch::More(size_t words)
{
    if(!open) return nullptr;
    if(words > MostParams - params)
    {
        Large();
        return nullptr;
    }
    uint32_t* const to = Params() + params;
    params += (uint32_t)words;
    return to;
}

std::vector<Dot>& FormulaBatch::DotList(size_t room)
{
    client->dots.clear();
    client->dots.reserve(room);
    return client->dots;
}

void FormulaBatch::Dots(int w, int h, const float* const out[4])
{
    if(!open) return;
    const std::vector<Dot>& dots = client->dots;
    const size_t pitch = (size_t)w + 2;
    uint32_t to[4] = {};
    for(int c = 0; c < 4; ++c) if(out[c]) to[c] = Plane(out[c], pitch + 1, pitch * (h + 2), false);
    if(dots.empty() || !open) return;

    // the dots, and then the lists: how long each is, then where it begins, then what is on it
    const int across = (w + 15) / 16, down = (h + 15) / 16;
    const size_t tiles = (size_t)across * down;
    std::vector<uint32_t>& begin = client->tiles;
    begin.assign(tiles + 1, 0);
    auto each = [&](const Dot& d, auto f)
    {
        for(uint32_t y = (d.rows & 0xffff) / 16; y <= (d.rows >> 16) / 16; ++y)
            for(uint32_t x = (d.columns & 0xffff) / 16; x <= (d.columns >> 16) / 16; ++x) f(begin[(size_t)y * across + x]);
    };
    size_t all = 0;
    for(const Dot& d : dots) each(d, [&](uint32_t& n) { ++n; ++all; });
    const size_t numbers = dots.size() * (sizeof(Dot) / 4), words = 3 + numbers + tiles + 1 + all;
    if(all > MostPlanes || ups == MostMoves || calls == MostCalls || words > client->hdr->mostData - data) return Large();
    // (the shader reads a dot by fours)
    const uint32_t room = Room(words), first = (room + 3) & ~3u, at = first + (uint32_t)numbers;
    uint32_t* const q = More(DotsWords);
    if(!open || !q) return;
    memcpy(DataOf(client->hdr) + data, dots.data(), numbers * 4);
    uint32_t* const table = DataOf(client->hdr) + data + numbers;
    uint32_t place = at + (uint32_t)(tiles + 1);
    for(size_t t = 0; t <= tiles; ++t)
    {
        const uint32_t n = begin[t];
        table[t] = begin[t] = place;
        place += n;
    }
    for(size_t k = 0; k < dots.size(); ++k) each(dots[k], [&](uint32_t& n) { table[n++ - at] = (uint32_t)k; });
    TablesOf(client->hdr)->ups[ups++] = {first, data, (uint32_t)(words - 3)};
    data += (uint32_t)(words - 3);

    q[DotsWidth] = (uint32_t)w;
    q[DotsHeight] = (uint32_t)h;
    memcpy(q + DotsOut, to, sizeof to);
    q[DotsPitch] = (uint32_t)pitch;
    q[DotsAt] = first / 4;
    q[DotsTiles] = at;
    q[DotsAcross] = (uint32_t)across;
    q[DotsZero] = 0;
    // (about 25 operations for a dot at a pixel)
    const uint32_t cost = (uint32_t)(std::min)(1e6, 10 + 25. * 256 * all / ((double)w * h));
    TablesOf(client->hdr)->calls[calls++] = {DotsSlot, (uint32_t)(q - Params()), (uint32_t)w, (uint32_t)h, cost};
}

uint32_t* FormulaBatch::Call(const made::Program& p, unsigned mask, const float* whole, const made::Picture* pics, int w, int h,
                             float dx, float boxX, float boxY, int samples)
{
    if(!open) return nullptr;
    const auto slot = client->ready.find(std::make_pair(p.gridKey, mask));
    if(!ready || slot == client->ready.end() || slot->second == None)
    {
        Stop();
        return nullptr;
    }
    if(calls == MostCalls)
    {
        Large();
        return nullptr;
    }
    const uint32_t at = params;
    uint32_t* const q = More(ConstantsAt + p.gridConstants.size());
    if(!q) return nullptr;
    memset(q, 0, ConstantsAt * 4);
    q[Width] = (uint32_t)w;
    q[Height] = (uint32_t)h;
    q[Into] = ToPlanes;
    q[Runs] = (uint32_t)((w + made::kRun - 1) / made::kRun);
    q[Samples] = (uint32_t)samples;
    memcpy(q + StepX, &dx, 4);
    memcpy(q + BoxX, &boxX, 4);
    memcpy(q + BoxY, &boxY, 4);
    static_assert(Pictures == made::kPictures, "the pictures of a formula");
    for(int i = 0; i < made::kPictures; ++i)
    {
        const made::Picture& o = pics[i];
        const int channels = p.Channels(i);
        if(!channels || (!o.frame && !o.plane[0])) continue;
        uint32_t* const r = q + PicturesAt + i * PictureWords;
        const int rows = o.hiY - o.loY + 1, across = o.hiX - o.loX + 1;
        if(o.frame)
        {
            const auto there = known.find(o.frame);
            uint32_t film = there == known.end() ? 0 : there->second;
            if(!film)
            {
                film = Pixels(o.frame, o.pitch * 4, (size_t)across * 4, rows);
                known[o.frame] = film;
            }
            for(int c = 0; c < 4; ++c) r[PicPlane + c] = film;
            r[PicPitch] = (uint32_t)across;
        }
        else
        {
            const size_t pad = (size_t)(-(o.loY * o.pitch + o.loX)), size = o.pitch * (rows - 1) + across;
            for(int c = 0; c < 4; ++c)
                if(channels >> c & 1) r[PicPlane + c] = Plane(o.plane[c] ? o.plane[c] : o.plane[0], pad, size, true);
            r[PicPitch] = (uint32_t)o.pitch;
        }
        r[PicLow] = (uint32_t)o.loX; // (loY is the same)
        r[PicHigh] = (uint32_t)o.hiX;
        r[PicHigh + 1] = (uint32_t)o.hiY;
        const float place[] = {o.x0, o.y0, o.sx, o.sy};
        memcpy(r + PicPlace, place, sizeof place);
    }
    for(size_t k = 0; k < p.gridConstants.size(); ++k)
    {
        // (what is too small for all its digits is 0 for the processor here)
        const float v = whole[(size_t)p.gridConstants[k] * 8];
        const float z = std::fabs(v) < FLT_MIN ? 0.f : v;
        memcpy(q + ConstantsAt + k, &z, 4);
    }
    if(!open) return nullptr;
    TablesOf(client->hdr)->calls[calls++] = {slot->second, at, (uint32_t)w, (uint32_t)h, (uint32_t)(p.gridWork * samples)};
    return q;
}

const uint32_t* FormulaBatch::Result(size_t k) const { return DataOf(client->hdr) + backs[k].first; }

bool FormulaBatch::Run()
{
    if(!open) return false;
    open = false;
    if(!calls) return false;
    Header& p = *client->hdr;
    p.prepare = 0;
    p.success = 0;
    p.calls = calls;
    p.ups = ups;
    p.downs = (uint32_t)backs.size();
    p.params = params;
    p.planes = planes;
    p.data = data;
    if(!client->Submit() || !client->Completed())
    {
        client->Fail("fallback no answer");
        return false;
    }
    if(!p.success)
    {
        client->Refuse();
        return false;
    }
    if(kind->samples >= 2) return true;
    device = Now() - start;
    start = Now();
    checking = true;
    return false;
}

bool FormulaBatch::Same(size_t k, const float* made, size_t from, size_t n) const
{
    const unsigned was = _mm_getcsr();
    _mm_setcsr(0x9fc0); // as the formulas have it
    const float* const back = (const float*)Result(k) + from;
    size_t i = 0;
    int off = 0;
    for(; i + 4 <= n && !off; i += 4) off = _mm_movemask_ps(_mm_cmpneq_ps(_mm_loadu_ps(made + i), _mm_loadu_ps(back + i)));
    for(; i < n && !off; ++i) off = _mm_ucomineq_ss(_mm_load_ss(made + i), _mm_load_ss(back + i));
    if(off)
    {
        i = i < 4 ? 0 : i - 4;
        while(i + 1 < n && made[i] == back[i]) ++i;
        Log("differs in result %zu of %zu at %zu: %.9g, GPU %.9g", k, backs.size(), from + i, made[i], back[i]);
    }
    _mm_setcsr(was);
    return !off;
}

void FormulaBatch::Done()
{
    client->Note(*kind, false, Now() - start, 0, pixels);
}

void FormulaBatch::Checked(bool same)
{
    if(!checking) return;
    checking = false;
    if(same) client->Note(*kind, true, device, Now() - start, pixels);
    else client->Mismatch();
}

}
}
#endif
