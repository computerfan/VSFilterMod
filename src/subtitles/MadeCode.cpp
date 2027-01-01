// Points moved by a script's own code: letting a module through, and running it. See MadeCode.h.

#include "MadeCode.h"
#include "../wamr/vsfm/vsfm_wamr.h"
#ifdef VMOD_PORTABLE
#include "../libass-vmod/platform/Compat.h"
#else
#include <windows.h>
#endif
#include <algorithm>
#include <cstdio>
#include <cstring>
#ifdef VMOD_SIMDE
#include "../libass-vmod/platform/Simd.h"
#else
#include <emmintrin.h>
#endif
#include <map>
#undef min
#undef max

#ifdef __EMSCRIPTEN__
// Each handle is local to one Emscripten instance. The guest never imports
// the host memory or functions. See web/points-library.js.
extern "C" {
int vmod_points_compile(const void*, const unsigned char*, unsigned);
void vmod_points_unload(const void*);
unsigned vmod_points_create(const void*, const void*);
void vmod_points_destroy(const void*);
int vmod_points_call(const void*, int, unsigned*, long long*);
void vmod_points_interpreted();
void vmod_points_read(const void*, unsigned, void*, unsigned);
void vmod_points_write(const void*, unsigned, const void*, unsigned);
void vmod_points_snapshot(const void*, unsigned char*, unsigned char*, unsigned, int);
}
#endif

namespace vsfm
{
namespace made
{

typedef std::vector<unsigned char> Bytes;

struct Wrong
{
    std::string why;
    Wrong(const std::string& s) : why(s) {}
};

// ---- reading and writing a module's bytes
class In
{
    const unsigned char* p;
    const unsigned char* e;
public:
    In(const unsigned char* a, size_t n) : p(a), e(a + n) {}
    bool End() const { return p == e; }
    size_t Left() const { return e - p; }
    unsigned Byte()
    {
        if(p == e) throw Wrong("the code ends too early");
        return *p++;
    }
    const unsigned char* Take(size_t n)
    {
        if(n > Left()) throw Wrong("the code ends too early");
        p += n;
        return p - n;
    }
    In Part(size_t n) { return In(Take(n), n); }
    unsigned U()
    {
        unsigned long long v = 0;
        for(int s = 0; s < 35; s += 7)
        {
            const unsigned b = Byte();
            v |= (unsigned long long)(b & 127) << s;
            if(b < 128)
            {
                if(v >> 32) break;
                return (unsigned)v;
            }
        }
        throw Wrong("the code has a number that is too large");
    }
    long long S(int bits)
    {
        unsigned long long v = 0;
        for(int s = 0; s < (bits + 6) / 7 * 7; s += 7)
        {
            const unsigned b = Byte();
            v |= (unsigned long long)(b & 127) << s;
            if(b >= 128) continue;
            if(s + 7 < 64 && b & 64) v |= ~0ULL << (s + 7);
            if(bits == 32 && (long long)v != (int)(long long)v) break;
            return (long long)v;
        }
        throw Wrong("the code has a number that is too large");
    }
};
static void PutU(Bytes& o, unsigned v)
{
    for(; v > 127; v >>= 7) o.push_back((unsigned char)(v | 128));
    o.push_back((unsigned char)v);
}
static void PutS(Bytes& o, long long v)
{
    for(;; v >>= 7)
    {
        const unsigned char b = v & 127;
        if((v >> 6) == 0 || (v >> 6) == -1) { o.push_back(b); return; }
        o.push_back(b | 128);
    }
}
static void Put(Bytes& o, const Bytes& b) { o.insert(o.end(), b.begin(), b.end()); }
static void Put(Bytes& o, const unsigned char* p, size_t n) { o.insert(o.end(), p, p + n); }

// ---- the gate: a module is read and written anew, with nothing in it but what is known here. That its values fit
// together is WAMR's to check
class Gate
{
    struct Type { Bytes in; int out; };
    std::vector<Type> types;
    std::vector<unsigned> functions;
    Bytes globals;                    // their types
#ifdef __EMSCRIPTEN__
    Bytes writable;
    // The host can copy linear memory directly. Save mutable globals as
    // raw bytes, too, without passing floats (including NaNs) through JS.
    // Neither helper is reachable by the guest. All calls and table entries
    // have already been checked against the original function count.
    void HostExports(Bytes* parts, unsigned pointType) const
    {
        const auto extend = [](Bytes& section, unsigned more) {
            In s(section.data(), section.size());
            const unsigned n = s.U();
            Bytes updated;
            PutU(updated, n + more);
            const size_t bytes = s.Left();
            Put(updated, s.Take(bytes), bytes);
            section.swap(updated);
        };
        extend(parts[7], 4);
        const auto expose = [&](char name, unsigned kind, unsigned index) {
            parts[7].push_back(1);
            parts[7].push_back(name);
            parts[7].push_back((unsigned char)kind);
            PutU(parts[7], index);
        };
        expose('m', 2, 0);              // fixed-size, private memory
        expose('w', 3, work);           // remaining budget
        extend(parts[3], 2);
        extend(parts[10], 2);
        for(int load = 0; load <= 1; load++)
        {
            PutU(parts[3], pointType);   // reuse () -> i32
            expose(load ? 'l' : 'd', 0, (unsigned)functions.size() + load);
            Bytes b(1, 0);              // no locals
            unsigned offset = 0;
            for(unsigned i = 0; i < globals.size(); i++)
            {
                const unsigned type = 0x7f - globals[i]; // i32, i64, f32, f64
                if(writable[i])
                {
                    b.push_back(0x41); PutS(b, 0);
                    if(!load) { b.push_back(0x23); PutU(b, i); }
                    b.push_back((unsigned char)((load ? 0x28 : 0x36) + type));
                    b.push_back(2); PutU(b, offset);
                    if(load) { b.push_back(0x24); PutU(b, i); }
                }
                offset += type & 1 ? 8 : 4;
            }
            b.push_back(0x41); b.push_back(0); b.push_back(0x0b);
            PutU(parts[10], (unsigned)b.size());
            Put(parts[10], b);
        }
    }
#endif
    int table, pages;
    unsigned work, spare;             // the globals that are added: what is left of the work, and a place for a number

    static bool IsType(unsigned b) { return b >= 0x7c && b <= 0x7f; }
    static unsigned Many(In& s, unsigned most, const char* what)
    {
        const unsigned n = s.U();
        if(n > most) throw Wrong(std::string("the code has too many ") + what);
        return n;
    }
    // a value that is known beforehand
    static void Constant(In& s, Bytes& o)
    {
        const unsigned op = s.Byte();
        o.push_back((unsigned char)op);
        if(op == 0x41) PutS(o, s.S(32));
        else if(op == 0x42) PutS(o, s.S(64));
        else if(op == 0x43) Put(o, s.Take(4), 4);
        else if(op == 0x44) Put(o, s.Take(8), 8);
        else throw Wrong("the code starts with a value that has to be calculated");
        if(s.Byte() != 0x0b) throw Wrong("the code starts with a value that has to be calculated");
        o.push_back(0x0b);
    }
    // stops the module once nothing is left
    void Check(Bytes& o) const
    {
        o.push_back(0x23); PutU(o, work);                    // global.get
        const unsigned char stop[] = { 0x42, 0, 0x53, 0x04, 0x40, 0x00, 0x0b }; // i64.const 0, i64.lt_s, if, unreachable, end
        Put(o, stop, sizeof(stop));
    }
    void Pay(Bytes& o, unsigned cost) const
    {
        o.push_back(0x23); PutU(o, work);
        o.push_back(0x42); PutS(o, cost);
        o.push_back(0x7d);                                   // i64.sub
        o.push_back(0x24); PutU(o, work);                    // global.set
    }
    // memory.copy and memory.fill pay by their length, which is on top
    void PayLength(Bytes& o) const
    {
        o.push_back(0x24); PutU(o, spare);
        o.push_back(0x23); PutU(o, work);
        o.push_back(0x23); PutU(o, spare);
        const unsigned char eighth[] = { 0xad, 0x42, 3, 0x88, 0x7d }; // i64.extend_i32_u, i64.const 3, i64.shr_u, i64.sub
        Put(o, eighth, sizeof(eighth));
        o.push_back(0x24); PutU(o, work);
        Check(o);
        o.push_back(0x23); PutU(o, spare);
    }

    static unsigned Cost(unsigned op)
    {
        // divisions and roots, calls, the others
        if((op >= 0x6d && op <= 0x70) || (op >= 0x7f && op <= 0x82) || op == 0x91 || op == 0x95 || op == 0x9f || op == 0xa3) return 8;
        return op == 0x10 || op == 0x11 ? 10 : 1;
    }

    void Function(In s, Bytes& o) const
    {
        Bytes head;
        const unsigned groups = Many(s, 5000, "local values");
        double locals = 0;
        PutU(head, groups);
        for(unsigned i = 0; i < groups; i++)
        {
            const unsigned n = s.U(), t = s.Byte();
            if(!IsType(t)) throw Wrong("the code uses a kind of value that is not allowed");
            locals += n;
            if(locals > 5000) throw Wrong("the code has too many local values");
            PutU(head, n);
            head.push_back((unsigned char)t);
        }
        // the parts between which a payment is put: a new one begins wherever the code may have come another way. Each
        // pays for its instructions. A small one is paid for by the part that is always gone through before it; at the
        // start and at the head of every loop it is seen whether anything is left
        struct Part { Bytes code; unsigned cost; int before; };
        std::vector<Part> parts;
        const auto begin = [&](int before)
        {
            parts.push_back(Part());
            parts.back().cost = 0;
            parts.back().before = before; // -1: the start or a loop
        };
        begin(-1);
        std::vector<int> blocks; // those that are open: the part that they began in
        for(;;)
        {
            Bytes& c = parts.back().code;
            const unsigned op = s.Byte();
            parts.back().cost += Cost(op);
            if(op == 0x0b || op == 0x05) // end, else
            {
                c.push_back((unsigned char)op);
                if(blocks.empty())
                {
                    if(op == 0x0b) break;
                    throw Wrong("the code cannot be read");
                }
                begin(blocks.back());
                if(op == 0x0b) blocks.pop_back();
                continue;
            }
            if(op == 0x02 || op == 0x03 || op == 0x04)
            {
                const unsigned t = s.Byte();
                if(t != 0x40 && !IsType(t)) throw Wrong("the code has a block that takes or gives several values");
                if(blocks.size() >= 1000) throw Wrong("the code has too many blocks within blocks");
                c.push_back((unsigned char)op);
                c.push_back((unsigned char)t);
                blocks.push_back((int)parts.size() - 1);
                if(op != 0x02) begin(op == 0x03 ? -1 : blocks.back());
                continue;
            }
            if(op == 0x1c) // select with its type, which is one of the four
            {
                if(s.U() != 1 || !IsType(s.Byte())) throw Wrong("the code uses a kind of value that is not allowed");
                c.push_back(0x1b);
                continue;
            }
            if(op == 0xfc)
            {
                const unsigned q = s.U();
                if(q == 10 || q == 11)
                {
                    if(s.Byte() || (q == 10 && s.Byte())) throw Wrong("the code uses a second memory");
                    PayLength(c);
                }
                else if(q > 7) throw Wrong("the code uses an instruction that is not allowed");
                c.push_back(0xfc);
                PutU(c, q);
                if(q == 10) c.push_back(0);
                if(q >= 10) c.push_back(0);
                continue;
            }
            c.push_back((unsigned char)op);
            switch(op)
            {
            case 0x00: case 0x01: case 0x0f: case 0x1a: case 0x1b: // unreachable, nop, return, drop, select
                break;
            case 0x0c: case 0x20: case 0x21: case 0x22: // br, local.get, set and tee
                PutU(c, s.U());
                break;
            case 0x0d: // br_if
                PutU(c, s.U());
                begin((int)parts.size() - 1);
                break;
            case 0x0e: // br_table
            {
                const unsigned n = Many(s, 65536, "ways of a jump");
                PutU(c, n);
                for(unsigned i = 0; i <= n; i++) PutU(c, s.U());
                break;
            }
            case 0x10: // call
            {
                const unsigned f = s.U();
                if(f >= functions.size()) throw Wrong("the code calls a function that is not there");
                PutU(c, f);
                break;
            }
            case 0x11: // call_indirect
            {
                const unsigned t = s.U();
                if(t >= types.size() || s.U() != 0 || table < 0) throw Wrong("the code calls a function that is not there");
                PutU(c, t);
                c.push_back(0);
                break;
            }
            case 0x23: case 0x24: // global.get, global.set
            {
                const unsigned g = s.U();
                if(g >= globals.size()) throw Wrong("the code uses a global value that is not there");
                PutU(c, g);
                break;
            }
            case 0x3f: case 0x40: // memory.size, memory.grow
                if(s.Byte()) throw Wrong("the code uses a second memory");
                c.push_back(0);
                break;
            case 0x41: PutS(c, s.S(32)); break;
            case 0x42: PutS(c, s.S(64)); break;
            case 0x43: Put(c, s.Take(4), 4); break;
            case 0x44: Put(c, s.Take(8), 8); break;
            default:
                if(op >= 0x28 && op <= 0x3e) // loads and stores
                {
                    const unsigned align = s.U();
                    if(align > 3) throw Wrong("the code uses a second memory");
                    PutU(c, align);
                    PutU(c, s.U());
                }
                else if(op == 0xfd) throw Wrong("the code uses SIMD instructions, which are not allowed");
                else if(op < 0x45 || op > 0xc4) throw Wrong("the code uses an instruction that is not allowed");
            }
        }
        if(!s.End()) throw Wrong("the code cannot be read");
        Bytes body;
        body.swap(head);
        for(size_t i = parts.size(); i-- > 0; )
            if(parts[i].before >= 0 && parts[i].cost < 16)
            {
                parts[parts[i].before].cost += parts[i].cost;
                parts[i].cost = 0;
            }
        for(size_t i = 0; i < parts.size(); i++)
        {
            if(parts[i].cost) Pay(body, parts[i].cost);
            if(parts[i].before < 0) Check(body);
            Put(body, parts[i].code);
        }
        PutU(o, (unsigned)body.size());
        Put(o, body);
    }

    // a function that the filter calls
    unsigned Known(unsigned f, const char* in) const
    {
        const Type& t = types[functions[f]];
        if(t.out != 0x7f || t.in.size() != strlen(in)) throw Wrong("a vmoe_ function of the code has other values");
        for(size_t i = 0; i < t.in.size(); i++) if(t.in[i] != 0x7f) throw Wrong("a vmoe_ function of the code has other values");
        return f;
    }

public:
    size_t WorkAt() const
    {
        size_t n = 0;
        for(size_t i = 0; i < globals.size(); i++) n += globals[i] == 0x7f || globals[i] == 0x7d ? 4 : 8;
        return n;
    }

    Gate(const Bytes& from, Bytes& to, Bytes* host = NULL) : table(-1), pages(0)
    {
        static const unsigned char head[] = { 0, 'a', 's', 'm', 1, 0, 0, 0 };
        In s(from.empty() ? head : &from[0], from.size());
        if(from.size() < 8 || memcmp(s.Take(8), head, 8)) throw Wrong("the code is not a WebAssembly module");
        Bytes parts[13];
        bool have[13] = {};
        int last = 0;
        long exports[3] = { -1, -1, -1 };
        while(!s.End())
        {
            const unsigned id = s.Byte();
            In q = s.Part(s.U());
            if(id == 0) continue;  // names and notes
            if(id > 12) throw Wrong("the code has a part that is not known");
            // the count of data stands before the code
            const int place = id == 12 ? 10 : id >= 10 ? (int)id + 1 : (int)id;
            if(place <= last) throw Wrong("the parts of the code are out of order");
            last = place;
            Bytes& o = parts[id];
            have[id] = true;
            switch(id)
            {
            case 1:
            {
                const unsigned n = Many(q, 1000, "types");
                PutU(o, n);
                for(unsigned i = 0; i < n; i++)
                {
                    if(q.Byte() != 0x60) throw Wrong("the code uses a kind of value that is not allowed");
                    Type t;
                    t.out = 0;
                    o.push_back(0x60);
                    for(int k = 0; k < 2; k++)
                    {
                        const unsigned m = Many(q, k ? 1 : 100, k ? "results of a function" : "values for a function");
                        PutU(o, m);
                        for(unsigned a = 0; a < m; a++)
                        {
                            const unsigned v = q.Byte();
                            if(!IsType(v)) throw Wrong("the code uses a kind of value that is not allowed");
                            o.push_back((unsigned char)v);
                            if(k) t.out = v;
                            else t.in.push_back((unsigned char)v);
                        }
                    }
                    types.push_back(t);
                }
                break;
            }
            case 2:
                if(q.U()) throw Wrong("the code asks for functions from outside, and there are none");
                break;
            case 3:
            {
                const unsigned n = Many(q, 5000, "functions");
                PutU(o, n);
                for(unsigned i = 0; i < n; i++)
                {
                    const unsigned t = q.U();
                    if(t >= types.size()) throw Wrong("the code cannot be read");
                    functions.push_back(t);
                    PutU(o, t);
                }
                break;
            }
            case 4: case 5:
            {
                const unsigned n = Many(q, 1, id == 4 ? "tables" : "memories");
                if(!n)
                {
                    have[id] = false;
                    break;
                }
                if(id == 4 && q.Byte() != 0x70) throw Wrong("the code uses a kind of value that is not allowed");
                const unsigned flag = q.U(), least = q.U();
                if(flag > 1) throw Wrong("the code uses a kind of memory that is not allowed");
                if(flag) q.U();
                if(id == 4 ? least > 10000 : least > (unsigned)kMostPages)
                    throw Wrong(id == 4 ? "the code has too large a table" : "the code asks for more than 16 MB of memory");
                (id == 4 ? table : pages) = (int)least;
                // neither of them grows
                PutU(o, 1);
                if(id == 4) o.push_back(0x70);
                o.push_back(1);
                PutU(o, least);
                PutU(o, least);
                break;
            }
            case 6:
            {
                const unsigned n = Many(q, 1000, "global values");
                for(unsigned i = 0; i < n; i++)
                {
                    const unsigned t = q.Byte(), change = q.Byte();
                    if(!IsType(t) || change > 1) throw Wrong("the code uses a kind of value that is not allowed");
                    globals.push_back((unsigned char)t);
#ifdef __EMSCRIPTEN__
                    writable.push_back((unsigned char)change);
#endif
                    o.push_back((unsigned char)t);
                    o.push_back((unsigned char)change);
                    Constant(q, o);
                }
                break;
            }
            case 7:
            {
                const unsigned n = Many(q, 10000, "exports");
                for(unsigned i = 0; i < n; i++)
                {
                    const unsigned m = q.U();
                    const std::string name((const char*)q.Take(m), m);
                    const unsigned kind = q.Byte(), k = q.U();
                    if(kind) continue;
                    if(k >= functions.size()) throw Wrong("the code cannot be read");
                    if(name == "vmoe_cells") exports[0] = Known(k, "ii");
                    if(name == "vmoe_step") exports[1] = Known(k, "i");
                    // (r5.3.1-vmod called it vmoe_points)
                    if(name == "vmoe_particles" || (name == "vmoe_points" && exports[2] < 0)) exports[2] = Known(k, "");
                }
                break;
            }
            case 8: throw Wrong("the code has a function that runs by itself, which is not allowed");
            case 9:
            {
                const unsigned n = Many(q, 10000, "parts of its table");
                PutU(o, n);
                for(unsigned i = 0; i < n; i++)
                {
                    if(q.U()) throw Wrong("the code uses a kind of table that is not allowed");
                    o.push_back(0);
                    Constant(q, o);
                    const unsigned m = Many(q, 10000, "functions in its table");
                    PutU(o, m);
                    for(unsigned k = 0; k < m; k++)
                    {
                        const unsigned f = q.U();
                        if(f >= functions.size()) throw Wrong("the code cannot be read");
                        PutU(o, f);
                    }
                }
                break;
            }
            case 10:
            {
                if(q.Left() > kMostInstructions) throw Wrong("the code has more than 1 MB of instructions");
                work = (unsigned)globals.size();
                spare = work + 1;
                const unsigned n = q.U();
                if(n != functions.size()) throw Wrong("the code cannot be read");
                PutU(o, n);
                for(unsigned i = 0; i < n; i++)
                {
                    const unsigned m = q.U();
                    Function(q.Part(m), o);
                }
                break;
            }
            case 11:
            {
                const unsigned n = Many(q, 10000, "parts of its data");
                PutU(o, n);
                for(unsigned i = 0; i < n; i++)
                {
                    if(q.U()) throw Wrong("the code uses a kind of data that is not allowed");
                    o.push_back(0);
                    Constant(q, o);
                    const unsigned m = q.U();
                    PutU(o, m);
                    Put(o, q.Take(m), m);
                }
                break;
            }
            default: // the count of data, which only instructions need that are not let through
                q.U();
                have[id] = false;
            }
            if(!q.End()) throw Wrong("the code cannot be read");
        }
        if(!have[5] || !pages) throw Wrong("the code has no memory");
        if(exports[0] < 0 || exports[1] < 0 || exports[2] < 0) throw Wrong("the code lacks vmoe_cells, vmoe_step or vmoe_particles");
        if(!have[10]) throw Wrong("the code cannot be read");
        // the two globals more, and the three functions
        Bytes g;
        PutU(g, (unsigned)globals.size() + 2);
        Put(g, parts[6]);
        const unsigned char more[] = { 0x7e, 1, 0x42, 0, 0x0b, 0x7f, 1, 0x41, 0, 0x0b };
        Put(g, more, sizeof(more));
        parts[6].swap(g);
        have[6] = have[7] = true;
        parts[7].push_back(3);
        for(int k = 0; k < 3; k++)
        {
            parts[7].push_back(1);
            parts[7].push_back((unsigned char)("csp"[k]));
            parts[7].push_back(0);
            PutU(parts[7], (unsigned)exports[k]);
        }
        const auto emit = [&](Bytes& out)
        {
            Put(out, head, 8);
            for(int id = 1; id < 12; id++)
            {
                if(!have[id] || parts[id].empty()) continue;
                out.push_back((unsigned char)id);
                PutU(out, (unsigned)parts[id].size());
                Put(out, parts[id]);
            }
        };
        emit(to);
#ifdef __EMSCRIPTEN__
        if(host)
        {
            HostExports(parts, functions[exports[2]]);
            emit(*host);
        }
#else
        (void)host;
#endif
    }
};

static bool Base64(const std::string& s, Bytes& to)
{
    unsigned v = 0;
    int n = 0, end = 0;
    to.reserve(s.size() / 4 * 3 + 3);
    for(size_t i = 0; i < s.size(); i++)
    {
        const char c = s[i];
        if(c == ' ' || c == '\t' || c == '\r' || c == '\n') continue;
        if(c == '=')
        {
            end++;
            continue;
        }
        const int k = c >= 'A' && c <= 'Z' ? c - 'A' : c >= 'a' && c <= 'z' ? c - 'a' + 26 : c >= '0' && c <= '9' ? c - '0' + 52
                      : c == '+' ? 62 : c == '/' ? 63 : -1;
        if(k < 0 || end) return false;
        v = v << 6 | k;
        if(++n < 4) continue;
        to.push_back((unsigned char)(v >> 16));
        to.push_back((unsigned char)(v >> 8));
        to.push_back((unsigned char)v);
        v = n = 0;
    }
    if(n == 1 || end > 2) return false;
    if(n > 1) to.push_back((unsigned char)(v >> (n * 6 - 8)));
    if(n == 3) to.push_back((unsigned char)(v >> 2));
    return true;
}

// ---- WAMR. Modules run at the same time, but not while another one is loaded or thrown away: the memory of the compiled
// code can only be written while it cannot run
static SRWLOCK s_code = SRWLOCK_INIT;
static int s_users = 0, s_way = 0;
static bool s_interpreted = false;
struct Writing
{
    Writing() { AcquireSRWLockExclusive(&s_code); }
    ~Writing() { ReleaseSRWLockExclusive(&s_code); }
};
#ifndef MADE_FLOATS
#define MADE_FLOATS 0x9fc0 // as for the formulas: numbers below 1.2e-38 are 0, no traps
#endif
static const unsigned kFloats = MADE_FLOATS;
struct Running
{
    unsigned was;
    Running() : was(_mm_getcsr())
    {
        AcquireSRWLockShared(&s_code);
        _mm_setcsr(kFloats);
    }
    ~Running()
    {
        _mm_setcsr(was);
        ReleaseSRWLockShared(&s_code);
    }
};

// the modules that are in use, by their text: a script that is opened again, as with each change in an editor, has its
// code at hand
static SRWLOCK s_knownLock = SRWLOCK_INIT;
static std::map<std::string, std::weak_ptr<const Module> > s_known;

void SetInterpreted(bool all)
{
    AcquireSRWLockExclusive(&s_knownLock);
    // The mode belongs to a loaded module. Existing movers keep their
    // module, but a new load must not inherit a previous mode by text.
    if(all != s_interpreted) s_known.clear();
    s_interpreted = all;
    ReleaseSRWLockExclusive(&s_knownLock);
}

std::shared_ptr<const Module> Module::Read(const std::string& text, std::string& why)
{
    struct Hold
    {
        Hold() { AcquireSRWLockExclusive(&s_knownLock); }
        ~Hold() { ReleaseSRWLockExclusive(&s_knownLock); }
    } hold;
    for(std::map<std::string, std::weak_ptr<const Module> >::iterator i = s_known.begin(); i != s_known.end(); )
        if(i->second.expired()) i = s_known.erase(i);
        else ++i;
    std::shared_ptr<const Module> r;
    const std::map<std::string, std::weak_ptr<const Module> >::const_iterator f = s_known.find(text);
    if(f != s_known.end()) r = f->second.lock();
    if(r) return r;

    const std::shared_ptr<Module> m(new Module());
    try
    {
        Bytes raw;
        if(!Base64(text, raw)) throw Wrong("the code is not base64");
        Bytes host;
        m->work = (unsigned)Gate(raw, m->bytes, &host).WorkAt();
        char err[160] = "";
        Writing writing;
        if(!s_users)
        {
            s_way = vsfm_wamr_start();
            if(!s_way) throw Wrong("code cannot run here");
        }
        vsfm_wamr_write();
        m->module = wasm_runtime_load(&m->bytes[0], (unsigned)m->bytes.size(), err, sizeof(err));
        m->compiled = m->module && vsfm_wamr_compiled((wasm_module_t)m->module);
        if(s_way == 2 && !vsfm_wamr_run()) s_way = 1;
        if(m->module) s_users++;
        else if(!s_users) vsfm_wamr_stop();
        if(!m->module) throw Wrong(std::string("the code is not right: ") + err);
        if(s_way != 2 || s_interpreted) m->compiled = false;
#ifdef __EMSCRIPTEN__
        // WAMR checks the original type/stack rules before the host sees
        // any module, and keeps its own representation for fallback.
        m->compiled = !s_interpreted && vmod_points_compile(m.get(), host.data(), (unsigned)host.size());
#endif
    }
    catch(const Wrong& w)
    {
        why = w.why;
        return std::shared_ptr<const Module>();
    }
    s_known[text] = m;
    return m;
}

Module::~Module()
{
    if(!module) return;
#ifdef __EMSCRIPTEN__
    if(compiled) vmod_points_unload(this);
#endif
    Writing writing;
    vsfm_wamr_write();
    wasm_runtime_unload((wasm_module_t)module);
    if(!--s_users) vsfm_wamr_stop();
    else if(s_way == 2 && !vsfm_wamr_run()) s_way = 1;
}

// ---- running
static const unsigned kPage = 4096;

Mover::Mover(const std::shared_ptr<const Module>& m)
    : code(m), inst(NULL), memory(NULL), globals(NULL), size(0), globalSize(0), at(0), count(0), spent(0)
{
#ifdef __EMSCRIPTEN__
    if((size = vmod_points_create(this, m.get())) != 0)
    {
        browser = true;
        globalSize = m->work;
        return;
    }
#endif
    char err[160] = "";
    Writing writing;
    const wasm_module_inst_t i = wasm_runtime_instantiate((wasm_module_t)m->module, 0, 0, err, sizeof(err));
    calls[0] = calls[1] = calls[2] = NULL;
    if(!i)
    {
        if(strstr(err, "alloc")) throw std::bad_alloc(); // no memory for its own: not a mistake in it
        error = err;
        return;
    }
    inst = i;
    if(s_way == 2 && m->compiled && !wasm_runtime_set_running_mode(i, Mode_Fast_JIT) &&
       !wasm_runtime_set_running_mode(i, Mode_Interp)) error = "it cannot run";
    memory = vsfm_wamr_memory(i, &size);
    globals = vsfm_wamr_globals(i, &globalSize);
    calls[0] = wasm_runtime_lookup_function(i, "c");
    calls[1] = wasm_runtime_lookup_function(i, "s");
    calls[2] = wasm_runtime_lookup_function(i, "p");
    if(!memory || !globals || m->work + 8 > globalSize || !calls[0] || !calls[1] || !calls[2]) error = "it cannot run";
}

Mover::~Mover()
{
#ifdef __EMSCRIPTEN__
    if(browser) vmod_points_destroy(this);
#endif
    if(!inst) return;
    Writing writing;
    wasm_runtime_deinstantiate((wasm_module_inst_t)inst);
}

bool Mover::Call(int which, unsigned* v, int n, long long most)
{
    if(!error.empty()) return false;
#ifdef __EMSCRIPTEN__
    if(browser)
    {
        left = most;
        if(vmod_points_call(this, which, v, &left)) return true;
        error = left < 0 ? "it does more than 500 million instructions in a step" : "the particle program trapped";
        return false;
    }
#endif
    Running running;
    // All live modules share one code cache. If it could not be made
    // executable after a later load/unload, existing instances must also
    // stop using it before their next call. Running holds the reader lock.
    if(s_way != 2 && code->compiled &&
       wasm_runtime_get_running_mode((wasm_module_inst_t)inst) != Mode_Interp &&
       !wasm_runtime_set_running_mode((wasm_module_inst_t)inst, Mode_Interp))
    {
        error = "it cannot run";
        return false;
    }
    // (made for each call: it belongs to the thread)
    const wasm_exec_env_t env = wasm_runtime_create_exec_env((wasm_module_inst_t)inst, 256 * 1024);
    if(!env) throw std::bad_alloc();
    memcpy(globals + code->work, &most, 8);
    const bool good = wasm_runtime_call_wasm(env, (wasm_function_inst_t)calls[which], n, v);
    wasm_runtime_destroy_exec_env(env);
    if(good) return true;
    long long left;
    memcpy(&left, globals + code->work, 8);
    const char* const e = wasm_runtime_get_exception((wasm_module_inst_t)inst);
    error = left < 0 ? "it does more than 500 million instructions in a step" : e ? e : "it failed";
    return false;
}

long long Mover::Left() const
{
#ifdef __EMSCRIPTEN__
    if(browser) return left;
#endif
    long long left;
    memcpy(&left, globals + code->work, 8);
    return left;
}

float* Mover::Cells(int cols, int rows, long long most)
{
    unsigned v[2] = { (unsigned)cols, (unsigned)rows };
    if(!Call(0, v, 2, most) || !v[0]) return NULL;
    const unsigned long long room = (tCount + 2ULL * cols * rows) * 4;
    if(v[0] % 4 || v[0] + room > size)
    {
        error = "vmoe_cells gives a place outside its memory";
        return NULL;
    }
#ifdef __EMSCRIPTEN__
    if(browser)
    {
        inputAt = v[0];
        inputSize = (unsigned)room;
        input.reset(new float[inputSize / sizeof(float)]);
        return input.get();
    }
#endif
    return (float*)(memory + v[0]);
}

bool Mover::Step(int n)
{
#ifdef __EMSCRIPTEN__
    if(browser && input)
        vmod_points_write(this, inputAt, input.get(), n ? tCount * sizeof(float) : inputSize);
#endif
    unsigned v[2] = { (unsigned)n, 0 };
    if(!Call(1, v, 1, kMostWork)) return false;
#ifdef __EMSCRIPTEN__
    if(!browser) vmod_points_interpreted();
#endif
    spent = Work();
    count = std::min(std::max((int)v[0], 0), kMostPoints);
    v[0] = 0;
    if(!Call(2, v, 0, 1000000)) return false;
    at = v[0];
    if(at % 4 || at + (unsigned long long)count * kPoint * 4 > size)
    {
        error = "vmoe_particles gives a place outside its memory";
        return false;
    }
    return true;
}

long long Mover::Work() const
{
    return kMostWork - Left();
}

void Mover::Points(std::vector<float>& to) const
{
    to.resize((size_t)count * kPoint);
#ifdef __EMSCRIPTEN__
    if(browser)
    {
        if(count) vmod_points_read(this, at, to.data(), (unsigned)to.size() * sizeof(float));
        return;
    }
#endif
    if(count) memcpy(&to[0], memory + at, to.size() * sizeof(float));
}

void Mover::Save(State& to) const
{
#ifdef __EMSCRIPTEN__
    std::unique_ptr<unsigned char[]> snapshot;
    const unsigned char* memory = this->memory;
    if(browser)
    {
        snapshot.reset(new unsigned char[size]);
        to.globals.resize(globalSize);
        vmod_points_snapshot(this, snapshot.get(), to.globals.data(), globalSize, 0);
        memory = snapshot.get();
    }
#endif
    to.pages.clear();
    to.data.clear();
    for(unsigned p = 0; p < size; p += kPage)
    {
        const __m128i* const d = (const __m128i*)(memory + p);
        for(unsigned k = 0; k < kPage / 16; k += 8)
        {
            const __m128i a = _mm_or_si128(_mm_loadu_si128(d+k),   _mm_loadu_si128(d+k+1));
            const __m128i b = _mm_or_si128(_mm_loadu_si128(d+k+2), _mm_loadu_si128(d+k+3));
            const __m128i c = _mm_or_si128(_mm_loadu_si128(d+k+4), _mm_loadu_si128(d+k+5));
            const __m128i e = _mm_or_si128(_mm_loadu_si128(d+k+6), _mm_loadu_si128(d+k+7));
            const __m128i any = _mm_or_si128(_mm_or_si128(a,b), _mm_or_si128(c,e));
            if(_mm_movemask_epi8(_mm_cmpeq_epi8(any, _mm_setzero_si128())) == 0xffff) continue;
            to.pages.push_back(p);
            break;
        }
    }
    // One allocation of the exact size. Insert adjacent nonempty pages
    // together rather than growing a copy of the entire heap as we scan.
    to.data.reserve(to.pages.size() * kPage);
    for(size_t i = 0; i < to.pages.size(); )
    {
        const unsigned start = to.pages[i++];
        while(i < to.pages.size() && to.pages[i-1]+kPage == to.pages[i]) i++;
        to.data.insert(to.data.end(), memory+start, memory+to.pages[i-1]+kPage);
    }
    if(globals) to.globals.assign(globals, globals + globalSize);
    to.points = count;
    to.at = at;
}

void Mover::Load(const State& from)
{
#ifdef __EMSCRIPTEN__
    std::unique_ptr<unsigned char[]> snapshot;
    unsigned char* memory = this->memory;
    if(browser)
    {
        snapshot.reset(new unsigned char[size]);
        memory = snapshot.get();
    }
#endif
    // Every byte has to be restored, but none needs both a clear and a copy.
    unsigned atByte = 0;
    for(size_t i = 0; i < from.pages.size(); )
    {
        const size_t first = i;
        const unsigned start = from.pages[i++];
        if(start > atByte) memset(memory+atByte, 0, start-atByte);
        while(i < from.pages.size() && from.pages[i-1]+kPage == from.pages[i]) i++;
        atByte = from.pages[i-1]+kPage;
        memcpy(memory+start, from.data.data()+first*kPage, atByte-start);
    }
    if(atByte < size) memset(memory+atByte, 0, size-atByte);
    if(globals && globalSize) memcpy(globals, &from.globals[0], globalSize);
    count = from.points;
    at = from.at;
    error.clear();
#ifdef __EMSCRIPTEN__
    if(browser)
    {
        vmod_points_snapshot(this, memory, const_cast<unsigned char*>(from.globals.data()), globalSize, 1);
        return;
    }
#endif
    wasm_runtime_clear_exception((wasm_module_inst_t)inst);
}

}
}
