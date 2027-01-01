// Tags made by the script: reading the formulas, making them ready to run, and running them. See MadeTags.h.

#include "MadeTags.h"
#include "MadeCode.h"
#include "MadeKernels.h"
#include "Limits.h"
#include "Parallel.h"
#include "BigBlocks.h"
#ifdef VMOD_WEB_GRID
#include "../libass-vmod/gpu/WebGrid.h"
#endif
#ifdef MADE_NATIVE_GRID
#include "FormulaClient.h"
#endif
#ifndef DNew // of the project's headers, which this file goes without
#define DNew new
#endif
#include "SeparableFilter.h"
#include <algorithm>
#include <cfloat>
#include <cmath>
#include <limits>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <unordered_map>
#undef min
#undef max
#include "DistanceField.h" // (after these two: it has std::min in it)

namespace vsfm
{
namespace made
{

__declspec(align(32)) int g_perm[512] =
{
#define MADE_PERM \
    151,160,137,91,90,15,131,13,201,95,96,53,194,233,7,225,140,36,103,30,69,142,8,99,37,240,21,10,23,190,6,148, \
    247,120,234,75,0,26,197,62,94,252,219,203,117,35,11,32,57,177,33,88,237,149,56,87,174,20,125,136,171,168,68,175, \
    74,165,71,134,139,48,27,166,77,146,158,231,83,111,229,122,60,211,133,230,220,105,92,41,55,46,245,40,244,102,143,54, \
    65,25,63,161,1,216,80,73,209,76,132,187,208,89,18,169,200,196,135,130,116,188,159,86,164,100,109,198,173,186,3,64, \
    52,217,226,250,124,123,5,202,38,147,118,126,255,82,85,212,207,206,59,227,47,16,58,17,182,189,28,42,223,183,170,213, \
    119,248,152,2,44,154,163,70,221,153,101,155,167,43,172,9,129,22,39,253,19,98,108,110,79,113,224,232,178,185,112,104, \
    218,246,97,228,251,34,242,193,238,210,144,12,191,179,162,241,81,51,145,235,249,14,239,107,49,192,214,31,181,199,106,157, \
    184,84,204,176,115,121,50,45,127,4,150,254,138,236,205,93,222,114,67,29,24,72,243,141,128,195,78,66,215,61,156,180
    MADE_PERM, MADE_PERM
};

// ---- the operations
enum Op
{
    oNum, oGiven, oIn, oRead, // numbers, given values and parameters, the paint so far, pictures
    oAdd, oSub, oMul, oDiv, oMin, oMax, oLt, oLe, oEq, oNe, oAnd, oOr, oPow, oAtan2,          // of two
    oNeg, oNot, oAbs, oSign, oFloor, oSqrt, oExp, oLog, oSin, oCos, oLimit, oCopy,            // of one
    oPick, oNoise, oRand,                                                                     // of three
    oCount
};
inline bool Two(int op) { return op >= oAdd && op <= oAtan2; }
inline bool One(int op) { return op >= oNeg && op <= oCopy; }
inline bool Three(int op) { return op >= oPick && op <= oRand; }

static int s_plain = 0;
void SetPlain(int plain) { s_plain = plain; }

struct Kernels
{
    Kernel two[oCount][3]; // both differ from pixel to pixel; the first; the second
    Kernel one[oCount], spread, pick, noise, rnd, read;
    void (*end)();

    template<class V, class F> void Put2(int op)
    {
        two[op][0] = Kernel2<V, F, true, true>;
        two[op][1] = Kernel2<V, F, true, false>;
        two[op][2] = Kernel2<V, F, false, true>;
    }
    template<class V> void Fill()
    {
        memset(this, 0, sizeof(*this));
        Put2<V, FAdd>(oAdd); Put2<V, FSub>(oSub); Put2<V, FMul>(oMul); Put2<V, FDiv>(oDiv); Put2<V, FMin>(oMin);
        Put2<V, FMax>(oMax); Put2<V, FLt>(oLt); Put2<V, FLe>(oLe); Put2<V, FEq>(oEq); Put2<V, FNe>(oNe);
        Put2<V, FAnd>(oAnd); Put2<V, FOr>(oOr); Put2<V, FPow>(oPow); Put2<V, FAtan2>(oAtan2);
        one[oNeg] = Kernel1<V, FNeg>; one[oNot] = Kernel1<V, FNot>; one[oAbs] = Kernel1<V, FAbs>;
        one[oSign] = Kernel1<V, FSign>; one[oFloor] = Kernel1<V, FFloor>; one[oSqrt] = Kernel1<V, FSqrt>;
        one[oExp] = Kernel1<V, FExp>; one[oLog] = Kernel1<V, FLog>; one[oSin] = Kernel1<V, FSin>;
        one[oCos] = Kernel1<V, FCos>; one[oLimit] = Kernel1<V, FLimit>; one[oCopy] = Kernel1<V, FCopy>;
        spread = KernelSpread<V>; pick = KernelPick<V>; noise = KernelNoise<V>; rnd = KernelRand<V>; read = KernelRead<V>;
        end = &V::end;
    }
};
static const Kernels& K(bool plain)
{
    static const Kernels k4 = [] { Kernels k; k.Fill<V4>(); return k; }();
    static const Kernels k8 = [] { Kernels k; if(HasAVX2()) k.Fill<V8>(); else k.Fill<V4>(); return k; }();
    return plain ? k4 : k8;
}
static const Kernels& K() { return K(s_plain == 1); }

// the processor's rules for floats while formulas run: rounding to nearest, numbers below 1.2e-38 are 0, no traps
class Floats
{
    unsigned was;
public:
    Floats() : was(_mm_getcsr()) { _mm_setcsr(0x9fc0); }
    ~Floats() { _mm_setcsr(was); }
};

// The values of a pass or a picture. They come and go with each frame, so their memory is kept for the next one
struct FreePlane { void operator()(float* p) const { vsfm::BigFree(p); } };
typedef std::unique_ptr<float[], FreePlane> Plane;
static float* NewPlane(size_t n)
{
    float* const p = n > ((size_t)-1 >> 3) ? NULL : (float*)vsfm::BigAlloc(n * sizeof(float));
    if(!p) throw std::bad_alloc();
    return p;
}

struct Bad
{
    std::string why;
    Bad(const std::string& s) : why(s) {}
};

// ---- the parser: text to a tree
struct Token
{
    char kind; // n: number, c: colour, w: word, o: operator, 0: the end
    std::string text;
    double num;
};

static bool IsDigit(char c) { return c >= '0' && c <= '9'; }
static bool IsLetter(char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_'; }
static bool IsHex(char c) { return IsDigit(c) || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F'); }
static int HexOf(char c) { return IsDigit(c) ? c - '0' : (c | 32) - 'a' + 10; }

static std::string Shown(const std::string& s, size_t at)
{
    std::string r;
    for(size_t i = at; i < s.size() && r.size() < 12; i++) r += s[i] >= ' ' && s[i] < 127 ? s[i] : '?';
    return r;
}

// a number as it is written in a script, wherever the computer is set to. False: none at s
static bool ReadNumber(const char*& s, double& v)
{
    const char* p = s;
    double m = 0;
    int e = 0, digits = 0;
    while(IsDigit(*p)) { if(m < 1e18) m = m * 10 + (*p - '0'); else e++; p++; digits++; }
    if(*p == '.' && !(p[1] == '.'))
    {
        p++;
        while(IsDigit(*p)) { if(m < 1e18) { m = m * 10 + (*p - '0'); e--; } p++; digits++; }
    }
    if(!digits) return false;
    if((*p == 'e' || *p == 'E') && (IsDigit(p[1]) || ((p[1] == '+' || p[1] == '-') && IsDigit(p[2]))))
    {
        const bool minus = p[1] == '-';
        p += IsDigit(p[1]) ? 1 : 2;
        int x = 0;
        while(IsDigit(*p)) { if(x < 10000) x = x * 10 + (*p - '0'); p++; }
        e += minus ? -x : x;
    }
    v = m == 0 ? 0 : e > 400 ? 1e30 : e < -400 ? 0 : m * pow(10.0, e);
    if(!(v < 1e30)) v = 1e30;
    s = p;
    return true;
}

static void Tokens(const std::string& s, std::vector<Token>& out)
{
    for(size_t i = 0; i < s.size(); )
    {
        const char c = s[i], d = i + 1 < s.size() ? s[i + 1] : 0;
        if(c == ' ' || c == '\t') { i++; continue; }
        if(c == '/' && d == '/') break;
        Token t;
        t.num = 0;
        const char* p = s.c_str() + i;
        if(ReadNumber(p, t.num))
        {
            t.kind = 'n';
            t.text = s.substr(i, p - s.c_str() - i);
        }
        else if(c == '&' && (d == 'H' || d == 'h'))
        {
            size_t k = i + 2;
            while(k < s.size() && IsHex(s[k])) k++;
            if(k != i + 8 || k >= s.size() || s[k] != '&') throw Bad("cannot read \"" + Shown(s, i) + "\"");
            t.kind = 'c';
            t.text = s.substr(i + 2, 6);
            i = k + 1;
            out.push_back(t);
            continue;
        }
        else if(IsLetter(c))
        {
            size_t k = i;
            while(k < s.size() && (IsLetter(s[k]) || IsDigit(s[k]))) k++;
            t.kind = 'w';
            t.text = s.substr(i, k - i);
        }
        else
        {
            t.kind = 'o';
            if((c == '|' && d == '|') || (c == '&' && d == '&') || (d == '=' && (c == '=' || c == '!' || c == '<' || c == '>')))
                t.text = s.substr(i, 2);
            else if(c && strchr("+-*/%^<>!?:(),.=;", c)) t.text = std::string(1, c);
            else throw Bad("cannot read \"" + Shown(s, i) + "\"");
        }
        i += t.text.size();
        out.push_back(t);
    }
}

static void ColourOf(const std::string& bgr, float* c)
{
    for(int k = 0; k < 3; k++) c[2 - k] = (HexOf(bgr[k * 2]) * 16 + HexOf(bgr[k * 2 + 1])) / 255.0f;
    c[3] = 1;
}

// the functions: how many values they take, and their steps
struct Function { const char* name; int least, most, steps; };
static const Function s_functions[] =
{
    { "abs", 1, 1, 1 }, { "sign", 1, 1, 1 }, { "floor", 1, 1, 1 }, { "fract", 1, 1, 1 }, { "round", 1, 1, 1 },
    { "sqrt", 1, 1, 1 }, { "exp", 1, 1, 3 }, { "log", 1, 1, 3 }, { "sin", 1, 1, 3 }, { "cos", 1, 1, 3 },
    { "atan2", 2, 2, 4 }, { "min", 2, 9, 1 }, { "max", 2, 9, 1 }, { "clamp", 3, 3, 2 }, { "mix", 3, 3, 2 },
    { "step", 2, 2, 1 }, { "smoothstep", 3, 3, 4 }, { "length", 2, 3, 2 }, { "noise", 3, 4, 25 }, { "rand", 1, 3, 8 },
    { "rgba", 4, 4, 0 }, { "sum", 4, 4, 1 },
    // ready-made curves (Compiler::Function makes them of the operations above)
    { "ease", 1, 2, 8 }, { "easein", 1, 2, 4 }, { "easeout", 1, 2, 4 }, { "back", 1, 2, 6 }, { "spring", 1, 3, 12 },
    { "bounce", 1, 2, 24 }, { "steps", 2, 2, 4 }, { "cubicbezier", 5, 5, 180 }, { "bezier", 3, 9, 60 },
    { "spline", 3, 9, 150 },
};
static const Function* FindFunction(const std::string& s)
{
    for(int i = 0; i < _countof(s_functions); i++)
        if(s == s_functions[i].name) return &s_functions[i];
    return NULL;
}
static const char* const s_given[gCount] = { "x", "y", "bx", "by", "w", "h", "px", "t", "now", "dur", "dt", "width", "height" };
static int FindGiven(const std::string& s)
{
    for(int i = 0; i < gCount; i++)
        if(s_given[i] && s == s_given[i]) return i;
    return -1;
}
// the place on the letters. A tag that has these names for something of its own keeps them (they came with r5.3.1-vmod.1)
static bool IsLetters(const std::string& s) { return s == "lx" || s == "ly" || s == "lw" || s == "lh"; }
// pictures that came later than r5.3.1-vmod: a value may have the same name, as nothing else is written NAME(x,y)
static bool IsLatePicture(const std::string& s) { return s == "outline" || s == "sdf"; }
// what the line says itself. A tag's own names go before these too
struct LineName { const char* name; int at; bool sims; double lo, hi; }; // sims: known at every step of a sim
static const LineName s_line[] =
{
    { "k", gK, true, 0, 1 }, { "kt", gKt, true, -1e8, 1e8 }, { "kdur", gKdur, true, 0, 1e8 }, { "kx", gKx, true, -1e8, 1e8 },
    { "line", gLine, true, 0, 1e8 }, { "word", gWord, true, 0, 1e8 }, { "fade", gFade, false, 0, 1 },
    { "posx", gPosX, false, -1e8, 1e8 }, { "posy", gPosY, false, -1e8, 1e8 }, { "fs", gFs, false, -1e8, 1e8 },
    { "bord", gBord, false, -1e8, 1e8 }, { "shad", gShad, false, -1e8, 1e8 },
    { "c1", gColour, false, 0, 1 }, { "c2", gColour + 4, false, 0, 1 }, { "c3", gColour + 8, false, 0, 1 }, { "c4", gColour + 12, false, 0, 1 },
};
static const LineName* FindLine(const std::string& s)
{
    for(int i = 0; i < _countof(s_line); i++)
        if(s == s_line[i].name) return &s_line[i];
    return NULL;
}

enum { aNum, aColour, aName, aChannel, aPick, aNeg, aNot, aSum, aCall, aPicture, aTwo };
struct Ast
{
    int kind, op;           // op: of two values, the channel or the picture
    double num, num2;       // a number; the first and last turn of a sum
    float colour[4];
    const Function* fn;
    std::string name;
    int kid[9], kids;
};
struct Statement { std::string name; int e; };

static const char* const s_two[] = { "+", "-", "*", "/", "%", "<", "<=", ">", ">=", "==", "!=", "&&", "||", "^" };
enum { tAdd, tSub, tMul, tDiv, tMod, tLt, tLe, tGt, tGe, tEq, tNe, tAnd, tOr, tPow };

class Parser
{
public:
    std::vector<Ast> tree;
    std::vector<Statement> all;
    double steps;

    bool place; // of a curve: x and y, the line's place there, may be given a value
    bool letters; // lx, ly, lw and lh are there, and what the line says
    bool sim;     // of a sim: not all of that is
    Parser(const std::map<std::string, int>& pics) : steps(0), place(false), letters(false), sim(false), m_pics(pics), m_i(0), m_mul(1), m_depth(0) {}
    void Known(const std::string& s) { m_names[s]++; }

    // the statements of a line
    void Line(const std::string& s)
    {
        std::vector<Token> t;
        Tokens(s, t);
        m_t.clear();
        for(size_t k = 0; k <= t.size(); k++)
            if(k == t.size() || (t[k].kind == 'o' && t[k].text == ";"))
            {
                if(!m_t.empty())
                {
                    m_i = 0;
                    One();
                    if(m_i < m_t.size()) throw Bad("\"" + m_t[m_i].text + "\" is out of place");
                }
                m_t.clear();
            }
            else m_t.push_back(t[k]);
    }
    // an expression alone
    int Alone(const std::string& s)
    {
        Tokens(s, m_t);
        m_i = 0;
        const int e = Expression();
        if(m_i < m_t.size()) throw Bad("\"" + m_t[m_i].text + "\" is out of place");
        return e;
    }

private:
    const std::map<std::string, int>& m_pics;
    std::map<std::string, int> m_names;
    std::vector<Token> m_t;
    size_t m_i;
    double m_mul;
    int m_depth;

    struct Deeper
    {
        int& d;
        Deeper(int& v) : d(v) { if(++d > kMostDepth) { --d; throw Bad("too many brackets within brackets"); } }
        ~Deeper() { --d; }
    };

    bool Has(const char* s)
    {
        if(m_i < m_t.size() && m_t[m_i].kind == 'o' && m_t[m_i].text == s) { m_i++; return true; }
        return false;
    }
    void Need(const char* s) { if(!Has(s)) throw Bad("\"" + std::string(s) + "\" expected"); }
    const Token& Take()
    {
        if(m_i >= m_t.size()) throw Bad("the line ends too soon");
        return m_t[m_i++];
    }
    void Pay(double n)
    {
        steps += n * m_mul;
        if(steps > 1e12) steps = 1e12;
    }
    int Put(Ast& a) { tree.push_back(a); return (int)tree.size() - 1; }
    static Ast Make(int kind)
    {
        Ast a;
        a.kind = kind;
        a.op = a.kids = 0;
        a.num = a.num2 = 0;
        a.fn = NULL;
        memset(a.colour, 0, sizeof(a.colour));
        memset(a.kid, 0, sizeof(a.kid));
        return a;
    }
    int Pair(int op, int l, int r)
    {
        Ast a = Make(aTwo);
        a.op = op;
        a.kid[0] = l;
        a.kid[1] = r;
        a.kids = 2;
        return Put(a);
    }

    void One()
    {
        const Token n = Take();
        if(n.kind != 'w' || FindFunction(n.text) || (m_pics.count(n.text) && !IsLatePicture(n.text))
           || (FindGiven(n.text) >= 0 && !(place && (n.text == "x" || n.text == "y"))))
            throw Bad("\"" + n.text + "\" cannot be given a value");
        Need("=");
        Statement s;
        s.name = n.text;
        s.e = Expression();
        m_names[s.name]++;
        all.push_back(s);
    }
    int Expression()
    {
        Deeper d(m_depth);
        const int a = Binary(0);
        if(!Has("?")) return a;
        Ast p = Make(aPick);
        p.kid[0] = a;
        p.kid[1] = Expression();
        Need(":");
        p.kid[2] = Expression();
        p.kids = 3;
        Pay(1);
        return Put(p);
    }
    int Binary(int level)
    {
        // the weakest first
        static const int ops[6][4] = { { tOr, -1, -1, -1 }, { tAnd, -1, -1, -1 }, { tEq, tNe, -1, -1 }, { tLt, tLe, tGt, tGe },
                                       { tAdd, tSub, -1, -1 }, { tMul, tDiv, tMod, -1 } };
        if(level == 6) return Unary();
        int a = Binary(level + 1);
        for(;;)
        {
            int op = -1;
            for(int k = 0; k < 4 && op < 0; k++)
                if(ops[level][k] >= 0 && Has(s_two[ops[level][k]])) op = ops[level][k];
            if(op < 0) return a;
            const int b = Binary(level + 1);
            a = Pair(op, a, b);
            Pay(1);
        }
    }
    int Unary()
    {
        Deeper d(m_depth);
        const bool minus = Has("-");
        if(minus || Has("!"))
        {
            Pay(1);
            Ast a = Make(minus ? aNeg : aNot);
            a.kid[0] = Unary();
            a.kids = 1;
            return Put(a);
        }
        const int a = Atom();
        if(!Has("^")) return a;
        Pay(4);
        const int b = Unary();
        return Pair(tPow, a, b);
    }
    int Atom()
    {
        const Token t = Take();
        int e;
        if(t.kind == 'n')
        {
            Ast a = Make(aNum);
            a.num = t.num;
            e = Put(a);
        }
        else if(t.kind == 'c')
        {
            Ast a = Make(aColour);
            ColourOf(t.text, a.colour);
            e = Put(a);
        }
        else if(t.kind == 'o' && t.text == "(")
        {
            e = Expression();
            Need(")");
        }
        else if(t.kind == 'w' && Has("(")) e = Call(t.text);
        else if(t.kind == 'w')
        {
            const std::map<std::string, int>::const_iterator f = m_names.find(t.text);
            if(FindGiven(t.text) < 0 && (f == m_names.end() || f->second <= 0))
            {
                const LineName* const l = FindLine(t.text);
                if(!letters || !(l || IsLetters(t.text))) throw Bad("\"" + t.text + "\" is not known");
                if(l && sim && !l->sims) throw Bad("\"" + t.text + "\" is not there in a sim");
                Pay(t.text == "lx" || t.text == "ly" ? 9 : 0);
            }
            Ast a = Make(aName);
            a.name = t.text;
            e = Put(a);
        }
        else throw Bad("\"" + t.text + "\" is out of place");
        while(Has("."))
        {
            const Token c = Take();
            const char* const at = c.kind == 'w' && c.text.size() == 1 ? strchr("rgba", c.text[0]) : NULL;
            if(!at) throw Bad("no channel \"" + c.text + "\"");
            Ast a = Make(aChannel);
            a.op = c.text[0] == 'r' ? 0 : c.text[0] == 'g' ? 1 : c.text[0] == 'b' ? 2 : 3;
            a.kid[0] = e;
            a.kids = 1;
            e = Put(a);
        }
        return e;
    }
    // a plain whole number, or one with a minus
    bool Fixed(int e, double& v) const
    {
        const Ast& a = tree[e];
        if(a.kind == aNum) v = a.num;
        else if(a.kind == aNeg && tree[a.kid[0]].kind == aNum) v = -tree[a.kid[0]].num;
        else return false;
        return v == floor(v) && fabs(v) < 1e6;
    }
    int Call(const std::string& f)
    {
        if(f == "sum")
        {
            const Token n = Take();
            if(n.kind != 'w' || FindFunction(n.text) || (m_pics.count(n.text) && !IsLatePicture(n.text)) || FindGiven(n.text) >= 0)
                throw Bad("\"" + n.text + "\" cannot be given a value");
            Ast a = Make(aSum);
            a.name = n.text;
            Need(",");
            const int lo = Expression();
            Need(",");
            const int hi = Expression();
            Need(",");
            if(!Fixed(lo, a.num) || !Fixed(hi, a.num2) || a.num2 < a.num || a.num2 - a.num >= kMostTurns)
                throw Bad("sum needs two fixed whole numbers, 256 turns at most");
            const double mul = m_mul;
            m_mul *= a.num2 - a.num + 1;
            if(m_mul > 1e12) m_mul = 1e12;
            m_names[a.name]++;
            a.kid[0] = Expression();
            a.kids = 1;
            m_names[a.name]--;
            Pay(1);
            m_mul = mul;
            Need(")");
            return Put(a);
        }
        const std::map<std::string, int>::const_iterator pic = m_pics.find(f);
        const Function* const fn = pic == m_pics.end() ? FindFunction(f) : NULL;
        Ast a = Make(fn ? aCall : aPicture);
        if(!Has(")"))
            for(;;)
            {
                const int e = Expression();
                if(a.kids == 9) throw Bad("\"" + f + "\" has the wrong number of values");
                a.kid[a.kids++] = e;
                if(Has(")")) break;
                Need(",");
            }
        if(pic == m_pics.end() && !fn) throw Bad("\"" + f + "\" is not known");
        if(fn ? a.kids < fn->least || a.kids > fn->most : a.kids != 2) throw Bad("\"" + f + "\" has the wrong number of values");
        if(!fn)
        {
            a.op = pic->second;
            Pay(8);
            return Put(a);
        }
        a.fn = fn;
        a.num = 1;
        if(f == "noise" && a.kids == 4 && !(Fixed(a.kid[3], a.num) && a.num >= 1 && a.num <= 8))
            throw Bad("noise takes 1 to 8 octaves, as a plain number");
        Pay(fn->steps * a.num);
        return Put(a);
    }
};

// ---- the compiler: a tree to operations. Every value is had once, however often it is written, and what is the same for
// all pixels of a picture or a row is worked out once for them
struct Value { bool colour; int v[4]; };
struct Node
{
    int op, a, b, c, aux;
    float num;
    int level;       // 0: a plain number, 1: the same for the picture, 2: for the row, 3: another for each pixel
    double lo, hi;   // what it lies between
};
}
}

namespace std
{
template<> struct hash<vsfm::made::Node>
{
    size_t operator()(const vsfm::made::Node& n) const
    {
        unsigned h = 2166136261u, q[6] = { (unsigned)n.op, (unsigned)n.a, (unsigned)n.b, (unsigned)n.c, (unsigned)n.aux, 0 };
        memcpy(&q[5], &n.num, 4);
        for(int k = 0; k < 6; k++) h = (h ^ q[k]) * 16777619u, h ^= h >> 13;
        return h;
    }
};
template<> struct equal_to<vsfm::made::Node>
{
    bool operator()(const vsfm::made::Node& m, const vsfm::made::Node& n) const
    {
        return m.op == n.op && m.a == n.a && m.b == n.b && m.c == n.c && m.aux == n.aux && !memcmp(&m.num, &n.num, 4);
    }
};
}

namespace vsfm
{
namespace made
{
class Compiler
{
public:
    Compiler(const std::vector<Ast>& t, const std::vector<Param>& params, bool opaqueIn)
        : m_t(t), m_params(params), m_opaque(opaqueIn), m_seen(0) {}

    // the paint so far may be used under the name of out
    void Paint()
    {
        Value v;
        v.colour = true;
        for(int k = 0; k < 4; k++) v.v[k] = k == 3 && m_opaque ? Num(1) : Leaf(oIn, k, 3, 0, 1);
        m_env["out"] = v;
    }
    void Do(const Statement& s)
    {
        // (built first: x = x + 100, in a curve, reads the x that is given)
        const Value v = Build(s.e);
        m_env[s.name] = v;
    }
    bool Get(const char* name, Value& v)
    {
        const std::map<std::string, Value>::const_iterator f = m_env.find(name);
        if(f == m_env.end()) return false;
        v = f->second;
        if(!v.colour) v.v[1] = v.v[2] = v.v[3] = v.v[0];
        return true;
    }
    Value Expression(int e) { return Build(e); }
    // what a name stands for now: what the formulas have given it, or what it is given as
    Value Named(const std::string& s) { return Name(s); }
    // whether a value is a plain number of at least v
    bool AtLeast(int n, float v) const { return m_n[n].op == oNum && m_n[n].num >= v; }

    // Recognise the five reads and their exact order in the common Jacobi
    // update. Match the compiled expression, never a tag name or source text.
    // A centre sample may gate the result with step(constant, sample).
    void FindJacobi(const Value& out, Program& p) const
    {
        auto given = [&](int id, int name) { return m_n[id].op == oGiven && m_n[id].aux == name; };
        auto centre = [&](int id) -> int
        {
            const Node& r = m_n[id];
            return r.op == oRead && r.aux >= 4*pPasses && given(r.a, gX) && given(r.b, gY) ? r.aux : -1;
        };
        int q = out.v[0], gate = -1;
        float threshold = 0;
        if(m_n[q].op == oMul)
        {
            const Node& test = m_n[m_n[q].b];
            if(test.op != oLe || m_n[test.a].op != oNum || (gate = centre(test.b)) < 0) return;
            threshold = m_n[test.a].num;
            q = m_n[q].a;
        }
        if(m_n[q].op != oDiv || !Is(m_n[q].b, 4)) return;
        // Each read is bounded at both ends, so the compiler inserts a
        // saturation after every sum and difference. Preserve those steps.
        q = m_n[q].a;
        if(m_n[q].op != oLimit) return;
        const Node& sub = m_n[m_n[q].a];
        if(sub.op != oSub) return;
        const int rhs = centre(sub.b);
        if(rhs < 0) return;
        int taps[4];
        q = sub.a;
        for(int i = 3; i > 0; i--)
        {
            if(m_n[q].op != oLimit) return;
            q = m_n[q].a;
            if(m_n[q].op != oAdd) return;
            taps[i] = m_n[q].b;
            q = m_n[q].a;
        }
        taps[0] = q;
        const int field = m_n[q].aux;
        if(field < 4*pPasses || (field & 3) != 0) return;
        for(int i = 0; i < 4; i++)
        {
            const Node& r = m_n[taps[i]];
            if(r.op != oRead || r.aux != field || !given(i<2 ? r.b : r.a, i<2 ? gY : gX)) return;
            const Node& off = m_n[i<2 ? r.a : r.b];
            if(off.op != (i%2 ? oAdd : oSub) || !given(off.a, i<2 ? gX : gY) || !given(off.b, gPx)) return;
        }
        p.jacobi = {field/4-pPasses, rhs, gate, threshold};
    }

    void Emit(const Value& out, Program& p)
    {
        FindJacobi(out, p);
        // what the result needs
        std::vector<int> last(m_n.size(), -1);
        std::vector<char> live(m_n.size(), 0);
        for(int k = 0; k < 4; k++) live[out.v[k]] = 1;
        for(int i = (int)m_n.size() - 1; i >= 0; i--)
        {
            if(!live[i]) continue;
            const Node& n = m_n[i];
            if(n.a >= 0) live[n.a] = 1;
            if(n.b >= 0) live[n.b] = 1;
            if(n.c >= 0) live[n.c] = 1;
        }
        // channels of one reading are read at once, where the first of them stands
        std::map<std::vector<int>, std::vector<int> > reads;
        std::vector<int> first(m_n.size(), -1);
        for(int i = 0; i < (int)m_n.size(); i++)
            if(live[i] && m_n[i].op == oRead)
            {
                const int key[3] = { m_n[i].aux >> 2, m_n[i].a, m_n[i].b };
                std::vector<int>& r = reads[std::vector<int>(key, key + 3)];
                r.push_back(i);
                first[i] = r[0];
            }
        for(int i = 0; i < (int)m_n.size(); i++)
        {
            if(!live[i]) continue;
            const Node& n = m_n[i];
            const int at = n.op == oRead ? first[i] : i; // where it is worked out
            if(n.a >= 0) last[n.a] = std::max(last[n.a], at);
            if(n.b >= 0) last[n.b] = std::max(last[n.b], at);
            if(n.c >= 0) last[n.c] = std::max(last[n.c], at);
            last[i] = std::max(last[i], i);
        }
        for(int k = 0; k < 4; k++) last[out.v[k]] = INT_MAX;

        // cells: first the numbers that stay, then room for runs of pixels, used again once a value is no longer needed
        std::vector<int> cell(m_n.size(), -1);
        int next = 0;
        for(int i = 0; i < (int)m_n.size(); i++)
            if(live[i] && m_n[i].level < 3) cell[i] = next++;
        next = (next + 1) & ~1;
        const int wide = kRun / 8;
        std::vector<int> spare;
        auto room = [&]() -> int
        {
            if(spare.empty()) { next += wide; return next - wide; }
            const int r = spare.back();
            spare.pop_back();
            return r;
        };
        std::vector<std::vector<int> > ends(m_n.size());
        for(int i = 0; i < (int)m_n.size(); i++)
            if(live[i] && m_n[i].level == 3 && last[i] != INT_MAX) ends[last[i]].push_back(i);

        // the places that go along with the pixels: x and bx, and what is added to them or taken away for the whole run
        std::vector<char> along(m_n.size(), 0);
        for(int i = 0; i < (int)m_n.size(); i++)
        {
            const Node& n = m_n[i];
            if(n.op == oGiven) along[i] = n.aux == gX || n.aux == gBx;
            else if(n.op == oAdd) along[i] = (along[n.a] && m_n[n.b].level < 3) || (along[n.b] && m_n[n.a].level < 3);
            else if(n.op == oSub) along[i] = along[n.a] && m_n[n.b].level < 3;
        }

        const Kernels& k = K();
        for(int i = 0; i < gCount; i++) p.cellOf[i] = -1;
        for(int i = 0; i < 4; i++) p.inCell[i] = -1;
        memset(p.reads, 0, sizeof(p.reads));
        for(int i = 0; i < (int)m_n.size(); i++)
        {
            if(!live[i]) continue;
            const Node& n = m_n[i];
            if(n.op == oNum) p.numbers.push_back(std::make_pair((unsigned)cell[i], n.num));
            else if(n.op == oGiven)
            {
                if(n.level == 3) cell[i] = room();
                if(n.aux < 4) p.cellOf[n.aux] = cell[i];
                else p.given.push_back(std::make_pair((unsigned)cell[i], n.aux));
            }
            else if(n.op == oIn) p.inCell[n.aux] = cell[i] = room();
        }
        std::vector<int> spread;
        for(int i = 0; i < (int)m_n.size(); i++)
        {
            if(live[i] && m_n[i].op != oNum && m_n[i].op != oGiven && m_n[i].op != oIn)
            {
                const Node& n = m_n[i];
                Ins ins;
                memset(&ins, 0, sizeof(ins));
                ins.d = ins.d1 = ins.d2 = ins.d3 = -1;
                std::vector<Ins>& to = n.level == 3 ? p.pixel : n.level == 2 ? p.row : p.whole;
                auto level = [&](int q) { return q < 0 ? 0 : m_n[q].level; };
                // an operation of three values, and reading, take a run of each
                auto run = [&](int q) -> unsigned
                {
                    if(q < 0) return 0;
                    if(n.level < 3 || m_n[q].level == 3) return cell[q];
                    Ins s;
                    memset(&s, 0, sizeof(s));
                    s.fn = k.spread;
                    s.a = cell[q];
                    s.d = room();
                    s.d1 = s.d2 = s.d3 = -1;
                    spread.push_back(s.d);
                    to.push_back(s);
                    return s.d;
                };
                if(n.op == oRead)
                {
                    if(first[i] == i)
                    {
                        const int key[3] = { n.aux >> 2, n.a, n.b };
                        const std::vector<int>& r = reads[std::vector<int>(key, key + 3)];
                        ins.a = run(n.a);
                        ins.b = run(n.b);
                        ins.aux = n.aux >> 2;
                        ins.fn = k.read;
                        ins.imm = along[n.a] && m_n[n.b].level < 3 ? 1.0f : 0.0f;
                        int* const d[4] = { &ins.d, &ins.d1, &ins.d2, &ins.d3 };
                        for(size_t q = 0; q < r.size(); q++)
                        {
                            p.reads[ins.aux] |= 1 << (m_n[r[q]].aux & 3);
                            if(n.level == 3) cell[r[q]] = room();
                            *d[m_n[r[q]].aux & 3] = cell[r[q]];
                        }
                        to.push_back(ins);
                    }
                }
                else
                {
                    ins.imm = n.num;
                    ins.aux = n.aux;
                    if(Two(n.op))
                    {
                        const bool wa = n.level < 3 || level(n.a) == 3, wb = n.level < 3 || level(n.b) == 3;
                        ins.fn = k.two[n.op][wa && wb ? 0 : wa ? 1 : 2];
                        ins.a = cell[n.a];
                        ins.b = cell[n.b];
                    }
                    else if(One(n.op))
                    {
                        ins.fn = k.one[n.op];
                        ins.a = cell[n.a];
                    }
                    else
                    {
                        ins.fn = n.op == oPick ? k.pick : n.op == oNoise ? k.noise : k.rnd;
                        ins.a = run(n.a);
                        ins.b = run(n.b);
                        ins.c = run(n.c);
                    }
                    // a result never goes where one of its values is still read from
                    if(n.level == 3) cell[i] = room();
                    ins.d = cell[i];
                    to.push_back(ins);
                }
            }
            spare.insert(spare.end(), spread.begin(), spread.end());
            spread.clear();
            for(size_t q = 0; q < ends[i].size(); q++)
                if(cell[ends[i][q]] >= 0) spare.push_back(cell[ends[i][q]]);
        }
        for(int q = 0; q < 4; q++)
        {
            p.outCell[q] = cell[out.v[q]];
            p.outRun[q] = m_n[out.v[q]].level == 3;
        }
        p.cells = next + wide;
#ifdef MADE_GRID
        Grid(out, p, live, cell, along);
#endif
    }

private:
#ifdef MADE_GRID
    // Preserve the checked scalar DAG before the CPU reuses its scratch
    // registers. No source text, identifiers or user code go to the driver.
    void Grid(const Value& out, Program& p, const std::vector<char>& live,
              const std::vector<int>& cell, const std::vector<char>& along) const
    {
        std::vector<int> id(m_n.size(), -1), code(5), constants;
        int count = 0;
#ifdef VMOD_WEB_GRID
        bool allAlong = true;
        const int most = 512;
#else
        double work = 0;
        unsigned still = 0;
        const int most = kMostSteps + 1024;
        // of what is the same for all pixels, only the ends that a pixel's own operations take: Start() does the rest
        std::vector<char> taken(m_n.size(), 0);
        for(int c = 0; c < 4; ++c) if(out.v[c] >= 0) taken[out.v[c]] = 1;
        for(size_t i = m_n.size(); i-- > 0; )
        {
            const Node& n = m_n[i];
            if(!taken[i] || n.level < 2) continue;
            if(n.a >= 0) taken[n.a] = 1;
            if(n.b >= 0) taken[n.b] = 1;
            if(n.c >= 0 && n.op != oRead) taken[n.c] = 1;
        }
#endif
        for(size_t i = 0; i < m_n.size(); ++i)
        {
            if(!live[i]) continue;
            const Node& n = m_n[i];
#ifdef VMOD_WEB_GRID
            if(n.op == oIn || (n.op == oRead && (n.level < 2 || n.aux / 4 == pVideo || n.aux / 4 == pSdf))) return;
#else
            if(n.op == oRead && n.level < 2) still |= 1u << (n.aux / 4);
            if(!taken[i]) continue;
            if(n.level >= 2) work += n.op == oNoise ? 64.0 * n.aux : 1;
#endif
            if(++count > most) return;
            id[i] = count - 1;
            if(n.level < 2)
            {
                const int pixelSize = n.op == oGiven && n.aux == gPx;
                code.insert(code.end(), {oNum, (int)constants.size(), 0, 0, pixelSize});
                constants.push_back(cell[i]);
                continue;
            }
            const auto ref = [&](int q) { return q < 0 ? -1 : id[q]; };
            const int c = n.op == oRead ? (along[n.a] && m_n[n.b].level < 3) : ref(n.c);
#ifdef VMOD_WEB_GRID
            if(n.op == oRead && !c) allAlong = false;
#endif
            code.insert(code.end(), {n.op, ref(n.a), ref(n.b), c, n.aux});
        }
        for(int c = 0; c < 4; ++c) code[c] = id[out.v[c]];
        code[4] = (int)constants.size();
#ifndef VMOD_WEB_GRID
        vsfm::KeyedHash h;
        h.Add(code.data(), code.size() * sizeof(int));
        p.gridKey = h.Done();
        p.gridWork = work;
        p.gridStill = still;
#endif
        p.gridCode.swap(code);
        p.gridConstants.swap(constants);
#ifdef VMOD_WEB_GRID
        // WebRuns assumes the same snapped run origins as ReadAlong.
        p.zeroMask = allAlong ? ZeroOutside(out, live) : 0;
#endif
    }
#endif

#ifdef VMOD_WEB_GRID
    // Evaluate only facts that hold wherever all directly sampled
    // pictures are empty. Unknown inputs stay unknown. In particular no
    // inference is made from a sample at a representative time or place.
    unsigned ZeroOutside(const Value& out, const std::vector<char>& live) const
    {
        const float unknown = std::numeric_limits<float>::quiet_NaN();
        std::vector<float> value(m_n.size(), unknown);
        bool reads = false;
        for(size_t i = 0; i < m_n.size(); ++i)
        {
            if(!live[i]) continue;
            const Node& n = m_n[i];
            if(n.op == oNum) { value[i] = n.num; continue; }
            if(n.op == oRead)
            {
                if(n.aux / 4 == pVideo || m_n[n.a].op != oGiven || m_n[n.a].aux != gX ||
                   m_n[n.b].op != oGiven || m_n[n.b].aux != gY) return 0;
                value[i] = 0;
                reads = true;
                continue;
            }
            const float a = n.a < 0 ? unknown : value[n.a];
            const float b = n.b < 0 ? unknown : value[n.b];
            // As in Of(), formula operands are bounded before use.
            if(n.op == oMul && (a == 0 || b == 0)) value[i] = 0;
            else if(n.op == oNeg) value[i] = -a;
            else if(n.op == oCopy || n.op == oLimit) value[i] = a;
            else if(std::isfinite(a) && std::isfinite(b))
            {
                switch(n.op)
                {
                case oAdd: value[i] = a + b; break;
                case oSub: value[i] = a - b; break;
                case oMul: value[i] = a * b; break;
                case oDiv: value[i] = b == 0 ? 0 : a / b; break;
                case oMin: value[i] = std::min(a, b); break;
                case oMax: value[i] = std::max(a, b); break;
                }
            }
            if(!(std::abs(value[i]) <= kMostNumber)) value[i] = unknown;
        }
        unsigned mask = 0;
        if(reads) for(int c = 0; c < 4; ++c) if(value[out.v[c]] == 0) mask |= 1u << c;
        return mask;
    }
#endif
    const std::vector<Ast>& m_t;
    const std::vector<Param>& m_params;
    bool m_opaque;
    int m_seen;
    std::vector<Node> m_n;
    std::unordered_map<Node, int> m_known;
    std::map<std::string, Value> m_env;

    int Put(const Node& n)
    {
        const std::unordered_map<Node, int>::const_iterator f = m_known.find(n);
        if(f != m_known.end()) return f->second;
        m_n.push_back(n);
        m_known[n] = (int)m_n.size() - 1;
        return (int)m_n.size() - 1;
    }
    static Node Make(int op, int a = -1, int b = -1, int c = -1, int aux = 0)
    {
        Node n;
        memset(&n, 0, sizeof(n));
        n.op = op;
        n.a = a;
        n.b = b;
        n.c = c;
        n.aux = aux;
        return n;
    }
    int Num(double v)
    {
        Node n = Make(oNum);
        n.num = v > kMostNumber ? kMostNumber : v < -kMostNumber ? -kMostNumber : (float)v;
        if(n.num == 0) n.num = 0; // not -0
        n.lo = n.hi = n.num;
        return Put(n);
    }
    int Leaf(int op, int aux, int level, double lo, double hi)
    {
        Node n = Make(op, -1, -1, -1, aux);
        n.level = level;
        n.lo = lo;
        n.hi = hi;
        return Put(n);
    }
    bool Is(int n, float v) const { return m_n[n].op == oNum && m_n[n].num == v; }

    // an operation; between lo and hi, or beyond the greatest number, to which it is then brought back
    int Do(Node n, double lo, double hi)
    {
        n.level = 0;
        const int from[3] = { n.a, n.b, n.c };
        for(int k = 0; k < 3; k++)
            if(from[k] >= 0) n.level = std::max(n.level, m_n[from[k]].level);
        if(n.level == 0)
        {
            // of plain numbers: worked out now, by the kernel that would do it later
            __declspec(align(32)) float m[4 * 8];
            for(int k = 0; k < 3; k++)
                for(int q = 0; q < 8; q++) m[k * 8 + q] = from[k] >= 0 ? m_n[from[k]].num : 0;
            Ins ins;
            memset(&ins, 0, sizeof(ins));
            ins.a = 0;
            ins.b = 1;
            ins.c = 2;
            ins.d = 3;
            ins.d1 = ins.d2 = ins.d3 = -1;
            ins.aux = n.aux;
            const Kernels& k = K();
            const Kernel fn = Two(n.op) ? k.two[n.op][0] : One(n.op) ? k.one[n.op] : n.op == oPick ? k.pick
                              : n.op == oNoise ? k.noise : k.rnd;
            fn(ins, m, NULL, 8);
            k.end();
            return Num(m[24]);
        }
        const bool beyond = !(lo >= -kMostNumber && hi <= kMostNumber);
        n.lo = beyond ? std::max(lo, -FLT_MAX * 1.0) : lo;
        n.hi = beyond ? std::min(hi, FLT_MAX * 1.0) : hi;
        const int r = Put(n);
        if(!beyond) return r;
        Node l = Make(oLimit, r);
        l.level = n.level;
        l.lo = std::max(n.lo, -1.0 * kMostNumber);
        l.hi = std::min(n.hi, 1.0 * kMostNumber);
        return Put(l);
    }
    int Of(int op, int a, int b = -1)
    {
        const Node x = m_n[a], y = b >= 0 ? m_n[b] : x;
        double lo = 0, hi = 1;
        auto four = [&](double p, double q, double r, double s)
        {
            lo = std::min(std::min(p, q), std::min(r, s));
            hi = std::max(std::max(p, q), std::max(r, s));
        };
        switch(op)
        {
        case oAdd:
            if(Is(a, 0)) return b;
            if(Is(b, 0)) return a;
            lo = x.lo + y.lo; hi = x.hi + y.hi;
            break;
        case oSub:
            if(Is(b, 0)) return a;
            if(a == b) return Num(0);
            lo = x.lo - y.hi; hi = x.hi - y.lo;
            break;
        case oMul:
            if(Is(a, 0) || Is(b, 0)) return Num(0);
            if(Is(a, 1)) return b;
            if(Is(b, 1)) return a;
            four(x.lo * y.lo, x.lo * y.hi, x.hi * y.lo, x.hi * y.hi);
            break;
        case oDiv:
            if(Is(a, 0) || Is(b, 0)) return Num(0);
            if(Is(b, 1)) return a;
            if(y.lo > 0 || y.hi < 0) four(x.lo / y.lo, x.lo / y.hi, x.hi / y.lo, x.hi / y.hi);
            else lo = -DBL_MAX, hi = DBL_MAX;
            break;
        case oMin:
            if(a == b || x.hi <= y.lo) return a;
            if(y.hi <= x.lo) return b;
            lo = std::min(x.lo, y.lo); hi = std::min(x.hi, y.hi);
            break;
        case oMax:
            if(a == b || x.lo >= y.hi) return a;
            if(y.lo >= x.hi) return b;
            lo = std::max(x.lo, y.lo); hi = std::max(x.hi, y.hi);
            break;
        case oPow:
            if(Is(b, 0)) return Num(1);
            if(Is(b, 1)) return a;
            // whole powers by multiplying
            if(y.op == oNum && y.num > 1 && y.num <= 16 && y.num == floorf(y.num))
            {
                int r = -1, sq = a;
                for(int e = (int)y.num; e; e >>= 1)
                {
                    if(e & 1) r = r < 0 ? sq : Of(oMul, r, sq);
                    if(e > 1) sq = Of(oMul, sq, sq);
                }
                return r;
            }
            lo = x.lo < 0 ? -kMostNumber : 0; hi = kMostNumber;
            break;
        case oAtan2: lo = -181; hi = 181; break;
        case oNeg: lo = -x.hi; hi = -x.lo; break;
        case oAbs:
            if(x.lo >= 0) return a;
            lo = 0; hi = std::max(-x.lo, x.hi);
            break;
        case oSign: lo = -1; break;
        case oFloor:
            if(x.op == oFloor) return a;
            lo = floor(x.lo); hi = floor(x.hi);
            break;
        case oSqrt: hi = sqrt(std::max(x.hi, 0.0)) * 1.001; break;
        case oExp: hi = x.hi < 69 ? exp(x.hi) * 1.001 : 1e30; break;
        case oLog: lo = -100; hi = 100; break;
        case oSin: case oCos: lo = -1.001; hi = 1.001; break;
        default: break; // a comparison: 0 or 1
        }
        return Do(Make(op, a, b), lo, hi);
    }
    int Pick(int a, int b, int c)
    {
        if(m_n[a].op == oNum) return m_n[a].num != 0 ? b : c;
        if(b == c) return b;
        return Do(Make(oPick, a, b, c), std::min(m_n[b].lo, m_n[c].lo), std::max(m_n[b].hi, m_n[c].hi));
    }
    int Mod(int a, int b) { return Of(oSub, a, Of(oMul, b, Of(oFloor, Of(oDiv, a, b)))); }
    int Two(int t, int a, int b)
    {
        switch(t)
        {
        case tAdd: return Of(oAdd, a, b);
        case tSub: return Of(oSub, a, b);
        case tMul: return Of(oMul, a, b);
        case tDiv: return Of(oDiv, a, b);
        case tMod: return Mod(a, b);
        case tLt: return Of(oLt, a, b);
        case tLe: return Of(oLe, a, b);
        case tGt: return Of(oLt, b, a);
        case tGe: return Of(oLe, b, a);
        case tEq: return Of(oEq, a, b);
        case tNe: return Of(oNe, a, b);
        case tAnd: return Of(oAnd, a, b);
        case tOr: return Of(oOr, a, b);
        default: return Of(oPow, a, b);
        }
    }
    static bool Two(int op) { return made::Two(op); }
    static bool One(int op) { return made::One(op); }

    static int At(const Value& v, int k) { return v.v[v.colour ? k : 0]; }
    template<class F> static Value Each(const Value* v, int n, F f)
    {
        Value r;
        r.colour = false;
        for(int k = 0; k < n; k++) r.colour = r.colour || v[k].colour;
        for(int c = 0; c < (r.colour ? 4 : 1); c++)
        {
            int q[9];
            for(int k = 0; k < n; k++) q[k] = At(v[k], c);
            r.v[c] = f(q);
        }
        if(!r.colour) r.v[1] = r.v[2] = r.v[3] = r.v[0];
        return r;
    }
    static Value Plain(int n)
    {
        Value v;
        v.colour = false;
        v.v[0] = v.v[1] = v.v[2] = v.v[3] = n;
        return v;
    }

    Value Name(const std::string& s)
    {
        const std::map<std::string, Value>::const_iterator f = m_env.find(s);
        if(f != m_env.end()) return f->second;
        const int g = FindGiven(s);
        if(g >= 0) return Plain(Leaf(oGiven, g, g == gX || g == gBx ? 3 : g == gY || g == gBy ? 2 : 1, -1e8, 1e8));
        for(size_t i = 0; i < m_params.size(); i++)
        {
            if(m_params[i].name != s) continue;
            const Param& p = m_params[i];
            Value v;
            v.colour = p.colour;
            for(int k = 0; k < 4; k++)
                v.v[k] = p.colour && k == 3 ? Num(1)
                         : p.colour || k == 0 ? Leaf(oGiven, gCount + (int)i * 4 + k, 1, p.colour ? 0 : p.lo, p.colour ? 1 : p.hi)
                         : v.v[0];
            return v;
        }
        if(IsLetters(s))
        {
            auto given = [&](int q) { return Leaf(oGiven, q, 1, -1e8, 1e8); };
            if(s == "lw") return Plain(given(gLw));
            if(s == "lh") return Plain(given(gLh));
            const int bx = Leaf(oGiven, gBx, 3, -1e8, 1e8), by = Leaf(oGiven, gBy, 2, -1e8, 1e8);
            auto row = [&](int q) { return Of(oAdd, Of(oMul, given(q), bx), Of(oAdd, Of(oMul, given(q + 1), by), given(q + 2))); };
            const int up = row(s == "ly" ? gFace + 3 : gFace);
            return Plain(Of(oDiv, up, row(gFace + 6)));
        }
        if(const LineName* const l = FindLine(s))
        {
            Value v;
            v.colour = l->at >= gColour;
            for(int k = 0; k < 4; k++) v.v[k] = v.colour || !k ? Leaf(oGiven, l->at + k, 1, l->lo, l->hi) : v.v[0];
            return v;
        }
        throw Bad("\"" + s + "\" is not known"); // the parser has seen to it
    }

    Value Build(int e)
    {
        // a row of operators, or of channels, leans to the left as deep as it is long: down it first, then back up
        std::vector<int> up;
        while(m_t[e].kind == aTwo || m_t[e].kind == aChannel)
        {
            if(++m_seen > kMostNodes) throw Bad("too long with every turn of sum written out");
            up.push_back(e);
            e = m_t[e].kid[0];
        }
        Value v = Bottom(e);
        while(!up.empty())
        {
            const Ast& a = m_t[up.back()];
            up.pop_back();
            if(a.kind == aChannel) v = Plain(At(v, a.op));
            else
            {
                const Value q[2] = { v, Build(a.kid[1]) };
                const int op = a.op;
                v = Each(q, 2, [&](const int* s) { return Two(op, s[0], s[1]); });
            }
        }
        return v;
    }
    Value Bottom(int e)
    {
        if(++m_seen > kMostNodes) throw Bad("too long with every turn of sum written out");
        const Ast& a = m_t[e];
        switch(a.kind)
        {
        case aNum: return Plain(Num(a.num));
        case aColour:
        {
            Value v;
            v.colour = true;
            for(int k = 0; k < 4; k++) v.v[k] = Num(a.colour[k]);
            return v;
        }
        case aName: return Name(a.name);
        case aNeg:
        {
            const Value q = Build(a.kid[0]);
            return Each(&q, 1, [&](const int* s) { return Of(oNeg, s[0]); });
        }
        case aNot:
        {
            const Value q = Build(a.kid[0]);
            return Each(&q, 1, [&](const int* s) { return Of(oNot, s[0]); });
        }
        case aPick:
        {
            const Value c = Build(a.kid[0]), t = Build(a.kid[1]), f = Build(a.kid[2]);
            const Value q[3] = { c, t, f };
            return Each(q, 3, [&](const int* s) { return Pick(s[0], s[1], s[2]); });
        }
        case aSum:
        {
            const std::map<std::string, Value>::const_iterator f = m_env.find(a.name);
            const bool had = f != m_env.end();
            const Value was = had ? f->second : Plain(0);
            Value t = Plain(Num(0));
            for(int i = (int)a.num; i <= (int)a.num2; i++)
            {
                m_env[a.name] = Plain(Num(i));
                const Value q[2] = { t, Build(a.kid[0]) };
                t = Each(q, 2, [&](const int* s) { return Of(oAdd, s[0], s[1]); });
            }
            if(had) m_env[a.name] = was;
            else m_env.erase(a.name);
            return t;
        }
        case aPicture:
        {
            const int x = Number(Build(a.kid[0])), y = Number(Build(a.kid[1]));
            const bool one = a.op == pBody || a.op == pEdge || a.op == pSdf;
            Value v;
            v.colour = !one;
            for(int k = 0; k < 4; k++)
                if(k && one) v.v[k] = v.v[0];
                else if(k == 3 && a.op == pVideo) v.v[k] = Num(1);
                else
                {
                    Node n = Make(oRead, x, y, -1, a.op << 2 | k);
                    n.level = std::max(m_n[x].level, m_n[y].level);
                    if(n.level < 1) n.level = 1;
                    n.lo = a.op < pPasses ? 0 : -kMostNumber;
                    n.hi = a.op < pPasses ? 1 : kMostNumber;
                    v.v[k] = Put(n);
                }
            return v;
        }
        default: return Function(a);
        }
    }
    // a place, and what else is asked of one number, is that of the first channel
    static int Number(const Value& v) { return v.v[0]; }

    Value Function(const Ast& a)
    {
        const std::string f = a.fn->name;
        Value q[9];
        const int n = a.kids;
        for(int k = 0; k < n; k++) q[k] = Build(a.kid[k]);
        if(f == "rgba")
        {
            Value v;
            v.colour = true;
            for(int k = 0; k < 4; k++) v.v[k] = Number(q[k]);
            return v;
        }
        const int octaves = (int)a.num;
        return Each(q, n, [&](const int* s) -> int
        {
            if(f == "abs") return Of(oAbs, s[0]);
            if(f == "sign") return Of(oSign, s[0]);
            if(f == "floor") return Of(oFloor, s[0]);
            if(f == "fract") return Of(oSub, s[0], Of(oFloor, s[0]));
            if(f == "round") return Of(oFloor, Of(oAdd, s[0], Num(0.5)));
            if(f == "sqrt") return Of(oSqrt, s[0]);
            if(f == "exp") return Of(oExp, s[0]);
            if(f == "log") return Of(oLog, s[0]);
            if(f == "sin") return Of(oSin, s[0]);
            if(f == "cos") return Of(oCos, s[0]);
            if(f == "atan2") return Of(oAtan2, s[0], s[1]);
            if(f == "min" || f == "max")
            {
                int r = s[0];
                for(int k = 1; k < n; k++) r = Of(f == "min" ? oMin : oMax, r, s[k]);
                return r;
            }
            if(f == "clamp") return Of(oMin, Of(oMax, s[0], s[1]), s[2]);
            if(f == "mix") return Of(oAdd, s[0], Of(oMul, Of(oSub, s[1], s[0]), s[2]));
            if(f == "step") return Of(oLe, s[0], s[1]);
            if(f == "smoothstep")
            {
                const int t = Of(oMin, Of(oMax, Of(oDiv, Of(oSub, s[2], s[0]), Of(oSub, s[1], s[0])), Num(0)), Num(1));
                return Of(oMul, Of(oMul, t, t), Of(oSub, Num(3), Of(oMul, Num(2), t)));
            }
            if(f == "length")
            {
                int r = Of(oMul, s[0], s[0]);
                for(int k = 1; k < n; k++) r = Of(oAdd, r, Of(oMul, s[k], s[k]));
                return Of(oSqrt, r);
            }
            // ---- ready-made curves. Each is made of the operations a formula would spell out, so what is a plain
            // number is worked out here and what is the same for a whole picture once for it, as in any formula
            if(f == "bezier")
            {
                // de Casteljau: each value goes towards its neighbour by p, until one is left
                int v[8];
                for(int k = 1; k < n; k++) v[k - 1] = s[k];
                for(int left = n - 1; left > 1; left--)
                    for(int k = 0; k + 1 < left; k++) v[k] = Of(oAdd, v[k], Of(oMul, Of(oSub, v[k + 1], v[k]), s[0]));
                return v[0];
            }
            if(f == "spline")
            {
                // Catmull-Rom through the values, the first at 0 and the last at 1. The end values stand in for the
                // neighbours that are missing, and beyond 0 and 1 the first and the last piece go on
                const int count = n - 1, pieces = count - 1, u = Of(oMul, s[0], Num(pieces));
                int r = -1;
                for(int k = pieces - 1; k >= 0; k--)
                {
                    const int p0 = s[1 + std::max(k - 1, 0)], p1 = s[1 + k], p2 = s[2 + k], p3 = s[1 + std::min(k + 2, count - 1)];
                    const int t = Of(oSub, u, Num(k));
                    // p1 + t/2 * ((p2 - p0) + t * ((2 p0 - 5 p1 + 4 p2 - p3) + t * (3 (p1 - p2) + p3 - p0)))
                    const int c1 = Of(oSub, p2, p0);
                    const int c2 = Of(oSub, Of(oAdd, Of(oMul, Num(2), p0), Of(oMul, Num(4), p2)), Of(oAdd, Of(oMul, Num(5), p1), p3));
                    const int c3 = Of(oAdd, Of(oMul, Num(3), Of(oSub, p1, p2)), Of(oSub, p3, p0));
                    const int v = Of(oAdd, p1, Of(oMul, Of(oMul, Num(0.5), t), Of(oAdd, c1, Of(oMul, t, Of(oAdd, c2, Of(oMul, t, c3))))));
                    r = r < 0 ? v : Pick(Of(oLt, u, Num(k + 1)), v, r);
                }
                return r;
            }
            if(f == "ease" || f == "easein" || f == "easeout" || f == "back" || f == "spring" || f == "bounce" || f == "steps"
               || f == "cubicbezier")
            {
                // ways of going from 0 to 1 while p goes from 0 to 1; p is held there
                const int zero = Num(0), one = Num(1), two = Num(2), three = Num(3), half = Num(0.5);
                auto held = [&](int v, double lo, double hi) { return Of(oMin, Of(oMax, v, Num(lo)), Num(hi)); };
                const int q = held(s[0], 0, 1), left = Of(oSub, one, q);
                if(f == "easein") return Of(oPow, q, n > 1 ? held(s[1], 0.01, 100) : two);
                if(f == "easeout") return Of(oSub, one, Of(oPow, left, n > 1 ? held(s[1], 0.01, 100) : two));
                if(f == "ease")
                {
                    const int k = n > 1 ? held(s[1], 0.01, 100) : two;
                    return Pick(Of(oLt, q, half), Of(oMul, half, Of(oPow, Of(oMul, two, q), k)),
                                Of(oSub, one, Of(oMul, half, Of(oPow, Of(oMul, two, left), k))));
                }
                if(f == "back")
                {
                    // Robert Penner's: 1 + (pull + 1) u^3 + pull u^2, u from -1 to 0. A pull of 1.70158 goes a tenth too far
                    const int pull = n > 1 ? held(s[1], 0, 100) : Num(1.70158), u = Of(oSub, q, one), uu = Of(oMul, u, u);
                    return Of(oAdd, one, Of(oAdd, Of(oMul, Of(oAdd, pull, one), Of(oMul, uu, u)), Of(oMul, pull, uu)));
                }
                if(f == "spring")
                {
                    // a swing that dies away, and is at rest at the end whatever the damping
                    const int swings = n > 1 ? held(s[1], 0, 1000) : two, damp = n > 2 ? held(s[2], 0, 1000) : Num(5);
                    const int swing = Of(oCos, Of(oMul, Of(oMul, Num(360), swings), q));
                    return Of(oSub, one, Of(oMul, Of(oMul, Of(oExp, Of(oNeg, Of(oMul, damp, q))), swing), left));
                }
                if(f == "steps")
                {
                    const int count = Of(oMax, Of(oFloor, s[1]), one);
                    return Of(oDiv, Of(oFloor, Of(oMul, q, count)), count);
                }
                if(f == "bounce")
                {
                    // a fall that takes one unit of time, then bounce j, which takes 2^(1-j) and rises 4^-j: each half
                    // as long and a quarter as high as the one before. All of it takes 3 - 2^(1-count)
                    const int count = n > 1 ? held(Of(oFloor, s[1]), 0, 8) : three;
                    const int u = Of(oMul, q, Of(oSub, three, Of(oMul, two, Of(oPow, two, Of(oNeg, count)))));
                    // the bounce u is in: bounce j lasts from 3 - 2^(2-j) to 3 - 2^(1-j)
                    const int j = Of(oMin, Of(oMax, Of(oFloor, Of(oSub, two, Of(oDiv, Of(oLog, Of(oSub, three, u)), Num(0.6931471805599453)))), one),
                                     Of(oMax, count, one));
                    const int h = Of(oPow, two, Of(oNeg, j)), d = Of(oSub, u, Of(oSub, three, Of(oMul, three, h)));
                    return Pick(Of(oLt, u, one), Of(oMul, u, u), Of(oAdd, Of(oSub, one, Of(oMul, h, h)), Of(oMul, d, d)));
                }
                // cubicbezier(p, x1, y1, x2, y2), the cubic-bezier() of CSS: the curve through (0,0), (x1,y1), (x2,y2),
                // (1,1). Its x never goes back for x1 and x2 within 0..1, so the place where x is p is found by halving,
                // and two steps of Newton's bring it to the float's precision where the curve is not flat
                const int x1 = held(s[1], 0, 1), x2 = held(s[3], 0, 1);
                const int cx = Of(oMul, three, x1), bx = Of(oSub, Of(oMul, three, Of(oSub, x2, x1)), cx), ax = Of(oSub, Of(oSub, one, cx), bx);
                const int cy = Of(oMul, three, s[2]), by = Of(oSub, Of(oMul, three, Of(oSub, s[4], s[2])), cy), ay = Of(oSub, Of(oSub, one, cy), by);
                auto at = [&](int a, int b, int c, int t) { return Of(oMul, Of(oAdd, Of(oMul, Of(oAdd, Of(oMul, a, t), b), t), c), t); };
                int lo = zero, hi = one;
                for(int k = 0; k < 14; k++)
                {
                    const int mid = Of(oMul, half, Of(oAdd, lo, hi)), less = Of(oLt, at(ax, bx, cx, mid), q);
                    lo = Pick(less, mid, lo);
                    hi = Pick(less, hi, mid);
                }
                int t = Of(oMul, half, Of(oAdd, lo, hi));
                for(int k = 0; k < 2; k++)
                {
                    const int slope = Of(oAdd, Of(oMul, Of(oAdd, Of(oMul, Of(oMul, three, ax), t), Of(oMul, two, bx)), t), cx);
                    t = Of(oMin, Of(oMax, Of(oSub, t, Of(oDiv, Of(oSub, at(ax, bx, cx, t), q), slope)), lo), hi);
                }
                return Pick(Of(oLe, q, zero), zero, Pick(Of(oLe, one, q), one, at(ay, by, cy, t)));
            }
            if(f == "noise") return Do(Make(oNoise, s[0], s[1], s[2], octaves), -2, 2);
            const int none = Num(0);
            return Do(Make(oRand, s[0], n > 1 ? s[1] : none, n > 2 ? s[2] : none), 0, 1);
        });
    }
};

// ---- running
static float Held(float v, float most)
{
    // (a number that is none does not compare; the build of this file keeps to that)
    return v != v ? 0 : v < -most ? -most : v > most ? most : v;
}

void Program::Start(float* m, const float* g, const float* params, const Picture* pics) const
{
    for(size_t i = 0; i < numbers.size(); i++)
        for(int k = 0; k < 8; k++) m[(size_t)numbers[i].first * 8 + k] = numbers[i].second;
    for(size_t i = 0; i < given.size(); i++)
    {
        const int q = given[i].second;
        const float v = Held(q < gCount ? g[q] : params[q - gCount], 1e8f);
        for(int k = 0; k < 8; k++) m[(size_t)given[i].first * 8 + k] = v;
    }
    for(size_t i = 0; i < whole.size(); i++) whole[i].fn(whole[i], m, pics, 8);
    K().end();
}

bool Program::OnLetters() const
{
    for(size_t i = 0; i < given.size(); i++)
        if(given[i].second >= gFace && given[i].second <= gLh) return true;
    return false;
}

int Program::Asks() const
{
    int asks = 0;
    for(size_t i = 0; i < given.size(); i++)
        if(given[i].second >= gK && given[i].second < gCount) asks |= Tag::kLine | (given[i].second == gKx ? Tag::kEdge : 0);
    return asks;
}

// the place on the letters for a word: from bx and by, script pixels both, to lx and ly
static void GiveLetters(float* given, const Scene& s, const Word& word)
{
    double m[9] = { 1, 0, 0, 0, 1, 0, 0, 0, 1 };
    given[gLw] = given[gW];
    given[gLh] = given[gH];
    if(word.letters)
    {
        const double* const f = word.face;
        for(int k = 0; k < 9; k += 3)
        {
            const double by = k == 0 ? 1 / s.sx : k == 3 ? 1 / s.sy : 1;
            m[k] = f[k] * s.sx * by;
            m[k + 1] = f[k + 1] * s.sy * by;
            m[k + 2] = (f[k] * word.left + f[k + 1] * word.top + f[k + 2]) * by;
        }
        given[gLw] = (float)(word.faceSize[0] / s.sx);
        given[gLh] = (float)(word.faceSize[1] / s.sy);
        // about 1 below the line at the word's middle, for the floats' digits
        const double w = m[6] * given[gW] / 2 + m[7] * given[gH] / 2 + m[8];
        if(w > 0) for(int k = 0; k < 9; k++) m[k] /= w;
    }
    for(int k = 0; k < 9; k++) given[gFace + k] = (float)m[k];
}

// what the line says, `time` ms after its start. boxX: where the word's box begins then, script pixels
static void GiveLine(float* given, const Scene& s, const Word& word, double time, float boxX)
{
    given[gK] = given[gFade] = 1;
    given[gKt] = (float)time;
    for(int k = 0; k < 16; k++) given[gColour + k] = 1;
    if(word.look)
    {
        memcpy(&given[gColour], word.look->colour, sizeof(word.look->colour));
        given[gFs] = word.look->fs;
        given[gBord] = word.look->bord;
        given[gShad] = word.look->shad;
    }
    if(!s.facts) return;
    const Facts& f = *s.facts;
    given[gLine] = (float)f.line;
    given[gFade] = f.fade;
    given[gPosX] = (float)f.posX;
    given[gPosY] = (float)f.posY;
    if(f.parts.empty()) return;
    int now = -1; // the last word that has begun
    for(size_t i = 0; i < f.parts.size(); i++)
        if(f.parts[i].start <= time) now = (int)i;
    const auto sung = [&](const Facts::Part& p)
    {
        return time < p.start ? 0 : time >= p.end ? 1 : (time - p.start) / ((double)p.end - p.start);
    };
    const Facts::Part& e = f.parts[std::max(now, 0)];
    const double edge = now < 0 ? e.left : e.type == 1 ? e.left + (e.right - e.left) * sung(e) : e.right;
    given[gKx] = (float)(boxX + (edge - word.left) / s.sx);
    const int own = word.whole || !word.look ? std::max(now, 0) : std::min(std::max(word.look->part, 0), (int)f.parts.size() - 1);
    const Facts::Part& p = f.parts[own];
    given[gWord] = (float)own;
    given[gK] = (float)sung(p);
    given[gKt] = (float)(time - p.start);
    given[gKdur] = (float)std::max(p.end - p.start, 0);
}

void Program::Run(float* m, const Picture* pics, float x, float dx, float y, float boxX, float boxY, int n,
                  const float* const in[4], float* const out[4]) const
{
    const float at[4] = { x, y, x - boxX, y - boxY };
    for(int i = 0; i < 4; i++)
    {
        if(cellOf[i] < 0) continue;
        float* const d = m + (size_t)cellOf[i] * 8;
        const bool run = i == gX || i == gBx;
        for(int k = 0; k < (run ? kRun : 8); k++) d[k] = run ? at[i] + k * dx : at[i];
    }
    const int up = (n + 7) & ~7;
    for(int c = 0; c < 4; c++)
        if(inCell[c] >= 0)
        {
            float* const d = m + (size_t)inCell[c] * 8;
            for(int k = 0; k < up; k++) d[k] = in && k < n ? in[c][k] : 0;
        }
    for(size_t i = 0; i < row.size(); i++) row[i].fn(row[i], m, pics, 8);
    for(size_t i = 0; i < pixel.size(); i++) pixel[i].fn(pixel[i], m, pics, up);
    K().end();
    for(int c = 0; c < 4; c++)
    {
        float* const d = out[c];
        if(!d) continue; // intermediate passes ask only for channels that are read
        const float* const s = m + (size_t)outCell[c] * 8;
        if(!outRun[c])
        {
            std::fill(d, d+n, Held(s[0], kMostNumber));
            continue;
        }
        const __m128 lo = _mm_set1_ps(-kMostNumber), hi = _mm_set1_ps(kMostNumber);
        int k = 0;
        for(; k + 4 <= n; k += 4)
        {
            const __m128 q = _mm_load_ps(s + k);
            const __m128 z = _mm_and_ps(q, _mm_cmpord_ps(q, q));
            _mm_storeu_ps(d + k, _mm_min_ps(hi, _mm_max_ps(lo, z)));
        }
        for(; k < n; k++) d[k] = Held(s[k], kMostNumber);
    }
}

// ---- a tag
static std::string Trim(const std::string& s)
{
    size_t a = 0, b = s.size();
    while(a < b && (s[a] == ' ' || s[a] == '\t' || s[a] == '\r')) a++;
    while(b > a && (s[b - 1] == ' ' || s[b - 1] == '\t' || s[b - 1] == '\r')) b--;
    return s.substr(a, b - a);
}
static std::vector<std::string> Words(const std::string& s)
{
    std::vector<std::string> r;
    for(size_t i = 0; i < s.size(); )
    {
        while(i < s.size() && (s[i] == ' ' || s[i] == '\t')) i++;
        const size_t a = i;
        while(i < s.size() && s[i] != ' ' && s[i] != '\t') i++;
        if(i > a) r.push_back(s.substr(a, i - a));
    }
    return r;
}
static bool IsName(const std::string& s)
{
    if(s.empty() || !IsLetter(s[0]) || s.size() > 32) return false;
    for(size_t i = 1; i < s.size(); i++)
        if(!IsLetter(s[i]) && !IsDigit(s[i])) return false;
    return true;
}
// a whole text that is a number, with a minus or without
static bool Whole(const std::string& t, double& v)
{
    const std::string s = Trim(t);
    const char* p = s.c_str();
    const bool minus = *p == '-';
    if(minus) p++;
    if(!ReadNumber(p, v) || *p) return false;
    if(minus) v = -v;
    return true;
}
static bool WholeColour(const std::string& t, float* c)
{
    const std::string s = Trim(t);
    if(s.size() != 9 || s[0] != '&' || (s[1] | 32) != 'h' || s[8] != '&') return false;
    for(int k = 2; k < 8; k++)
        if(!IsHex(s[k])) return false;
    ColourOf(s.substr(2, 6), c);
    return true;
}

const char* const kBlends[] = { "normal", "over", "add", "sub", "mult", "scr", "diff", "rsub", "isub", "soft", "hard",
                                "color", "lum", "dodge", "burn", NULL };

void Tag::Declare(const std::string& s)
{
    // namespace~tag
    const size_t w = name.find('~');
    bool good = w != std::string::npos && w > 0 && w + 1 < name.size() && name.size() <= 64
                && name[0] >= 'a' && name[0] <= 'z' && name[w + 1] >= 'a' && name[w + 1] <= 'z' && name.substr(0, w) != "vmoe";
    for(size_t i = 0; i < name.size() && good; i++)
        good = (name[i] >= 'a' && name[i] <= 'z') || IsDigit(name[i]) || name[i] == '_' || i == w || (name[i] == '-' && i < w);
    if(!good && !own) throw Bad("the name is not allowed");
    const char* forLayer = NULL;
    bool sampled = false;

    for(size_t a = 0; a <= s.size(); )
    {
        const size_t b = std::min(s.find(';', a), s.size());
        const std::string q = Trim(s.substr(a, b - a));
        a = b + 1;
        if(q.empty()) continue;
        const std::vector<std::string> t = Words(q);
        const Bad unread("cannot read \"" + Shown(q, 0) + "\"");
        if(t[0] == "on" && t.size() > 1 && t[1] != "=")
        {
            if(on != None) throw Bad("it says twice what it is on");
            if(t[1] == "fill" && t.size() == 2) on = Fill;
            else if(t[1] == "fill" && t.size() == 3 && (t[2] == "1" || t[2] == "3" || t[2] == "4"))
            {
                on = Fill;
                fill = t[2][0] - '1';
            }
            else if(t[1] == "layer" && t.size() == 3 && (t[2] == "behind" || t[2] == "over")) on = t[2] == "over" ? Over : Behind;
            else if(t[1] == "shape" && t.size() == 2) on = Shape;
            else if(t[1] == "curve" && t.size() == 2) on = Curve;
            else throw unread;
        }
        else if(t[0] == "blend" && t.size() == 2)
        {
            int k = 0;
            while(kBlends[k] && t[1] != kBlends[k]) k++;
            if(!kBlends[k]) throw Bad("no blend \"" + Shown(t[1], 0) + "\"");
            blend = t[1];
            forLayer = "blend";
        }
        else if(t[0] == "samples" && t.size() == 2 && t[1] != "=")
        {
            if(sampled) throw Bad("it says twice how many samples");
            if(t[1] != "1" && t[1] != "4" && t[1] != "8" && t[1] != "16") throw Bad("samples are 1, 4, 8 or 16");
            samples = atoi(t[1].c_str());
            sampled = true;
        }
        else if((t[0] == "pass" || t[0] == "sim" || t[0] == "particles" || t[0] == "points") && t.size() > 1 && t[1] != "=")
        {
            Pass p;
            p.sim = t[0] == "sim";
            p.points = t[0] == "particles" || t[0] == "points"; // (r5.3.1-vmod called them points)
            if(t.size() < 3 || !IsName(t[1])) throw unread;
            p.name = t[1];
            double part = 1;
            if(t[2] != "1" && (t[2].compare(0, 2, "1/") || !Whole(t[2].substr(2), part) || part != floor(part) || part < 2 || part > 16))
                throw unread;
            p.part = (int)part;
            if(p.points && t.size() == 4 && t[3] == "stateless") p.stateless = true;
            for(size_t k = 3; k < t.size() && !p.stateless; k += 2)
            {
                double v = 0;
                if((!p.sim && !p.points) || k + 1 >= t.size() || !Whole(t[k + 1], v) || v != floor(v)) throw unread;
                if(t[k] == "every" && v >= 16 && v <= 10000) p.every = (int)v;
                else if(t[k] == "repeat" && v >= 1 && v <= 100 && p.sim) p.repeat = (int)v;
                else throw unread;
            }
            if((p.sim || p.points) && !p.every && !p.stateless)
                throw Bad(t[0] + " needs \"every\" and a time of 16 ms or more" + (p.points ? ", or \"stateless\"" : ""));
            for(size_t k = 0; k < passes.size(); k++)
            {
                if(p.sim && passes[k].sim && passes[k].every != p.every) throw Bad("all sims of a tag go by the same time");
                if(p.points && passes[k].points) throw Bad("a tag has particles once");
            }
            if((int)passes.size() == kMostPasses) throw Bad("12 passes and sims at most");
            passes.push_back(p);
        }
        else
        {
            const size_t e = q.find('=');
            if(e == std::string::npos) throw unread;
            const std::string n = Trim(q.substr(0, e));
            std::string v = Trim(q.substr(e + 1));
            if(!IsName(n)) throw unread;
            if(n == "reach")
            {
                reachText = v;
                forLayer = "reach";
                continue;
            }
            Param p;
            p.name = n;
            p.fixed = false;
            p.lo = -1e8f;
            p.hi = 1e8f;
            const std::vector<std::string> u = Words(v);
            size_t k = 1;
            double d = 0;
            if(u.empty()) throw unread;
            p.colour = WholeColour(u[0], p.def);
            if(!p.colour)
            {
                if(!Whole(u[0], d)) throw unread;
                p.def[0] = p.def[1] = p.def[2] = p.def[3] = (float)d;
            }
            if(k + 1 < u.size() && u[k] == "in" && !p.colour)
            {
                const size_t dots = u[k + 1].find("..");
                double lo = 0, hi = 0;
                if(dots == std::string::npos || !Whole(u[k + 1].substr(0, dots), lo) || !Whole(u[k + 1].substr(dots + 2), hi)
                   || lo > hi) throw unread;
                p.lo = (float)std::max(lo, -1e8);
                p.hi = (float)std::min(hi, 1e8);
                k += 2;
            }
            if(k < u.size() && u[k] == "fixed") p.fixed = true, k++;
            if(k != u.size()) throw unread;
            Bound(p, p.def);
            if((int)params.size() == kMostParams) throw Bad("16 parameters at most");
            params.push_back(p);
        }
    }
    if(on == None) throw Bad("it does not say what it is on");
    if(forLayer && on != Behind && on != Over && (on != Shape || blend != "normal")) throw Bad(std::string(forLayer) + " is for layers");
    if(on == Curve && !passes.empty()) throw Bad("a curve has no passes");
    if(sampled && (on == Shape || on == Curve)) throw Bad("samples are for fills and layers");

    // no name twice, and none that means something else
    std::map<std::string, int> used;
    for(size_t i = 0; i < params.size() + passes.size(); i++)
    {
        const std::string& n = i < params.size() ? params[i].name : passes[i - params.size()].name;
        if(FindFunction(n) || FindGiven(n) >= 0 || n == "out" || n == "body" || n == "edge" || n == "video"
           || (on == Curve && (n == "p" || n == "span" || n == "part" || n == "x1" || n == "y1" || n == "x2" || n == "y2" || n == "z")) || used[n]++)
            throw Bad("\"" + n + "\" is taken");
    }
}

void Tag::Read()
{
    Floats rules;
    if(!declared) throw Bad("it is not declared");
    Declare(decl);
    std::map<std::string, int> known;
    for(size_t i = 0; i < passes.size(); i++) known[passes[i].name] = 1;
    known[""] = 1;
    bool moved = false;
    for(size_t i = 0; i < passes.size(); i++)
    {
        if(!passes[i].points) continue;
        moved = true;
        if(lines.count(passes[i].name)) throw Bad("\"" + passes[i].name + "\" comes from the tag's code, not from formulas");
    }
    if(moved && module.empty()) throw Bad("its particles have no code");
    if(!moved && !module.empty()) throw Bad("its code needs \"particles\" and a name");
    for(std::map<std::string, std::vector<std::string> >::const_iterator i = lines.begin(); i != lines.end(); ++i)
        if(!known.count(i->first)) throw Bad("\"" + i->first + "\" is not one of its passes");

    if(!reachText.empty())
    {
        const std::map<std::string, int> none;
        Parser p(none);
        for(size_t i = 0; i < params.size(); i++) p.Known(params[i].name);
        const int e = p.Alone(reachText);
        for(size_t i = 0; i < p.tree.size(); i++)
            if(p.tree[i].kind == aName && FindGiven(p.tree[i].name) >= 0) throw Bad("reach takes the parameters alone");
        if(p.steps > kMostSteps) throw Bad("reach takes too many steps");
        Compiler c(p.tree, params, false);
        Value v = c.Expression(e);
        if(!v.colour) v.v[1] = v.v[2] = v.v[3] = v.v[0];
        std::shared_ptr<Program> r(new Program());
        r->steps = (int)p.steps;
        r->opaque = false;
        c.Emit(v, *r);
        reach = r;
    }
    if(on == Curve)
    {
        // formulas of the time, and of the place where the curve stands behind a move. p, span and part stand behind
        // the tag's values as more of them, then the move's first and last place (x1 y1 x2 y2) and a card's depth (z)
        if(!module.empty()) throw Bad("a curve has no code");
        std::vector<Param> with = params;
        Param more;
        more.colour = more.fixed = false;
        more.def[0] = more.def[1] = more.def[2] = more.def[3] = 0;
        more.lo = 0;
        more.name = "p", more.hi = 1;
        with.push_back(more);
        more.name = "span", more.hi = 1e8f;
        with.push_back(more);
        more.name = "part", more.hi = 2;
        with.push_back(more);
        more.lo = -1e8f, more.hi = 1e8f;
        static const char* const ends[5] = { "x1", "y1", "x2", "y2", "z" };
        for(int k = 0; k < 5; k++) more.name = ends[k], with.push_back(more);
        const std::map<std::string, int> none;
        Parser p(none);
        p.place = true;
        for(size_t k = 0; k < with.size(); k++) p.Known(with[k].name);
        const std::vector<std::string>& text = lines[""];
        for(size_t k = 0; k < text.size(); k++) p.Line(text[k]);
        bool sets = false;
        places = false;
        for(size_t k = 0; k < p.all.size(); k++)
        {
            const std::string& n = p.all[k].name;
            const bool place = n == "x" || n == "y" || n == "z";
            sets = sets || place || n == "out";
            places = places || place;
            for(size_t q = 0; q < with.size(); q++)
                if(n == with[q].name && !place) throw Bad("\"" + n + "\" cannot be given a value");
        }
        if(!sets) throw Bad("neither out nor a place (x, y, z) gets a value");
        for(size_t i = 0; i < p.tree.size(); i++)
        {
            const int given = p.tree[i].kind == aName ? FindGiven(p.tree[i].name) : -1;
            if(given >= 0 && given != gT && given != gNow && given != gDur && given != gX && given != gY)
                throw Bad("\"" + p.tree[i].name + "\" means nothing in a curve");
        }
        if(p.steps > kMostSteps)
        {
            char s[96];
            sprintf_s(s, "%.0f steps, %d at most", p.steps, kMostSteps);
            throw Bad(s);
        }
        std::shared_ptr<Program> r(new Program());
        r->steps = (int)p.steps;
        r->opaque = false;
        Compiler c(p.tree, with, false);
        for(size_t k = 0; k < p.all.size(); k++) c.Do(p.all[k]);
        // what it gives: out (p, where the formulas set none: evenly), and the place as the formulas leave it
        static const char* const gives[4] = { "out", "x", "y", "z" };
        Value v, one;
        v.colour = true;
        for(int k = 0; k < 4; k++)
        {
            if(!c.Get(gives[k], one)) one = c.Named(k ? gives[k] : "p");
            v.v[k] = one.v[0];
        }
        c.Emit(v, *r);
        code.push_back(r);
        return;
    }
    for(size_t i = 0; i <= passes.size(); i++)
    {
        const bool end = i == passes.size(), sim = !end && passes[i].sim;
        std::map<std::string, int> pics;
        pics["body"] = pBody;
        pics["edge"] = pics["outline"] = pEdge; // (r5.3.1-vmod had edge alone)
        if(!sim) pics["video"] = pVideo;
        if(!sim) pics["sdf"] = pSdf;
        for(size_t k = 0; k < passes.size(); k++)
            if(!sim || passes[k].sim) pics[passes[k].name] = pPasses + (int)k; // passes are made after the sims and points
        // (points have no formulas; an empty program stands in their place)
        const std::vector<std::string> nothing(1, "out = 0");
        const std::vector<std::string>& text = !end && passes[i].points ? nothing : lines[end ? "" : passes[i].name];
        Parser p(pics);
        p.letters = true;
        p.sim = sim;
        for(size_t k = 0; k < params.size(); k++) p.Known(params[k].name);
        const bool paint = end && on == Fill;
        if(paint) p.Known("out");
        for(size_t k = 0; k < text.size(); k++) p.Line(text[k]);
        bool sets = false;
        for(size_t k = 0; k < p.all.size(); k++)
        {
            sets = sets || p.all[k].name == "out";
            for(size_t q = 0; q < params.size(); q++)
                if(p.all[k].name == params[q].name) throw Bad("\"" + p.all[k].name + "\" cannot be given a value");
        }
        if(!sets) throw Bad("out gets no value");
        const double asked = p.steps * (end ? samples : 1);
        if(asked > kMostSteps)
        {
            char s[96];
            sprintf_s(s, "%.0f steps a pixel, %d at most", asked, kMostSteps);
            throw Bad(s);
        }
        std::shared_ptr<Program> r(new Program());
        r->steps = (int)p.steps;
        r->opaque = false;
        Value v;
        if(paint)
        {
            // is a paint without holes left without holes?
            Compiler c(p.tree, params, true);
            c.Paint();
            for(size_t k = 0; k < p.all.size(); k++) c.Do(p.all[k]);
            c.Get("out", v);
            r->opaque = c.AtLeast(v.v[3], 1);
        }
        Compiler c(p.tree, params, false);
        if(paint) c.Paint();
        for(size_t k = 0; k < p.all.size(); k++) c.Do(p.all[k]);
        c.Get("out", v);
        c.Emit(v, *r);
        code.push_back(r);
        letters = letters || r->OnLetters();
        asks |= r->Asks();
        pinned = pinned || r->OnWord();
    }
    if(!moved) return;
    std::string why;
    points = Module::Read(module, why);
    if(!points) throw Bad(why);
}

bool Tag::Reads(int picture) const
{
    if(native) return false;
    for(size_t i = 0; i <= passes.size(); i++)
        if(Code(i) && Code(i)->Uses(picture)) return true;
    return false;
}

bool Tag::Sims() const
{
    for(size_t i = 0; i < passes.size(); i++) if(passes[i].sim || passes[i].points) return true;
    return false;
}

const std::string& Tag::Error() const
{
#if defined(VMOD_PORTABLE) && !defined(_WIN32)
    static std::mutex compile;
    std::lock_guard<std::mutex> hold(compile);
#else
    struct Hold
    {
        PSRWLOCK l;
        Hold(void*& p) : l((PSRWLOCK)&p) { AcquireSRWLockExclusive(l); }
        ~Hold() { ReleaseSRWLockExclusive(l); }
    } hold(lock);
#endif
    if(!done)
    {
        done = true;
        // every string with its length, and the lines of each pass with their number
        vsfm::KeyedHash h;
        h.AddString(name.data(), name.size());
        h.AddString(decl.data(), decl.size());
        h.AddString(module.data(), module.size());
        for(std::map<std::string, std::vector<std::string> >::const_iterator i = lines.begin(); i != lines.end(); ++i)
        {
            h.AddString(i->first.data(), i->first.size());
            const unsigned long long count = i->second.size();
            h.Add(&count, sizeof(count));
            for(size_t q = 0; q < i->second.size(); q++) h.AddString(i->second[q].data(), i->second[q].size());
        }
        id = h.Done();
        try { if(error.empty()) const_cast<Tag*>(this)->Read(); }
        catch(const Bad& b) { error = b.why; }
        if(!error.empty())
        {
            code.clear();
            reach.reset();
            const_cast<Tag*>(this)->points.reset();
        }
    }
    return error;
}
const Program* Tag::Code(size_t i) const { return Error().empty() && i < code.size() ? code[i].get() : NULL; }

#ifdef MADE_NATIVE_GRID
unsigned Tag::There(bool steps) const
{
    unsigned r = 0;
    for(size_t i = 0; i < passes.size(); i++) if(!passes[i].points && passes[i].sim == steps) r |= 1u << (pPasses + i);
    return r;
}

double Tag::Work(bool steps, std::string* why) const
{
    if(native || !Error().empty()) return 0;
    double all = 0;
    const unsigned there = There(steps);
    for(size_t i = 0; i < code.size(); i++)
    {
        const bool last = i == passes.size();
        if(!last && (passes[i].points || passes[i].sim != steps)) continue;
        if(last && steps) break;
        const Program* const p = code[i].get();
        if(!p) continue;
        if(p->gridCode.empty() || p->gridStill & there)
        {
            if(why) *why = (last ? "the last formulas" : passes[i].name) + (p->gridCode.empty() ? ": too long" : ": a pass is read at one place for all pixels");
            return 0;
        }
        all += p->gridWork * (last ? samples : steps ? passes[i].repeat : 1 / (double)(passes[i].part * passes[i].part));
    }
    return all;
}
#endif

// floats that start where a run of eight may
class Memory
{
    std::vector<float> v;
public:
    Memory(size_t n) : v(n + 8) {}
    float* get() { return (float*)(((size_t)&v[0] + 31) & ~(size_t)31); }
};

float Tag::Reach(const float* values) const
{
    if(!Error().empty() || !reach) return 0;
    Floats rules;
    Memory m(reach->Cells() * 8);
    const float given[gCount] = {};
    float o[4][8];
    float* const out[4] = { o[0], o[1], o[2], o[3] };
    reach->Start(m.get(), given, values, NULL);
    reach->Run(m.get(), NULL, 0, 0, 0, 0, 0, 1, NULL, out);
    return std::min(std::max(o[0][0], 0.0f), 1000.0f);
}

// runs a curve. in: where it stands behind a move, the place there and the move's ends (x y z, x1 y1 x2 y2), within
// 1e8; NULL anywhere else. o: out, x, y and z
bool Tag::RunCurve(const float* values, double p, double span, double t, double now, double dur, int part, const double* in,
                   float* o) const
{
    const Program* const c = Code(0);
    if(!c || on != Curve) return false;
    Floats rules;
    // Curves execute once per placement, often hundreds per frame.
    // Preserve Memory's alignment and zero initialization, and use no
    // shared state: the ordinary and the worker paths may run together.
    constexpr size_t localCells = 64;
    alignas(32) float local[localCells * 8];
    const size_t count = c->Cells() * 8;
    std::vector<float> spill;
    float* m = local;
    if(c->Cells() <= localCells)
        std::fill_n(local,count,0.0f);
    else
    {
        spill.resize(count + 8);
        m = (float*)(((size_t)spill.data() + 31) & ~(size_t)31);
    }
    float given[gCount] = {};
    given[gT] = (float)t;
    given[gNow] = (float)now;
    given[gDur] = (float)dur;
    // the tag's values, then p, span and part, the ends of the move, and the depth
    float v[(kMostParams + 8) * 4] = {};
    const size_t n = std::min(params.size(), (size_t)kMostParams);
    if(values) memcpy(v, values, n * 4 * sizeof(float));
    const float more[8] = { (float)(p > 0 ? std::min(p, 1.0) : 0), (float)(span > 0 ? std::min(span, 1e8) : 0), (float)part,
                            in ? (float)in[3] : 0, in ? (float)in[4] : 0, in ? (float)in[5] : 0, in ? (float)in[6] : 0,
                            in ? (float)in[2] : 0 };
    for(int q = 0; q < 8; q++)
        for(int k = 0; k < 4; k++) v[(n + q) * 4 + k] = more[q];
    float r[4][8];
    float* const out[4] = { r[0], r[1], r[2], r[3] };
    c->Start(m, given, v, NULL);
    c->Run(m, NULL, in ? (float)in[0] : 0, 0, in ? (float)in[1] : 0, 0, 0, 1, NULL, out);
    for(int k = 0; k < 4; k++) o[k] = r[k][0];
    return true;
}

double Tag::Eased(const float* values, double p, double span, double t, double now, double dur, int part) const
{
    float o[4];
    if(!RunCurve(values, p, span, t, now, dur, part, NULL, o)) return p;
    return std::min(std::max(o[0], -kMostEased), kMostEased);
}

bool Tag::Places() const { return Code(0) && on == Curve && places; }

bool Tag::Placed(const float* values, double p, double span, double t, double now, double dur, double* place,
                 const double* ends) const
{
    if(!Places()) return false;
    double in[7];
    for(int k = 0; k < 3; k++) in[k] = std::min(std::max(place[k], -1e8), 1e8);
    for(int k = 0; k < 4; k++) in[3 + k] = std::min(std::max(ends[k], -1e8), 1e8);
    float o[4];
    if(!RunCurve(values, p, span, t, now, dur, 0, in, o)) return false;
    for(int k = 0; k < 3; k++)
    {
        unsigned bits;
        memcpy(&bits, &o[1 + k], sizeof(bits));
        if((bits & 0x7f800000u) == 0x7f800000u) continue; // not a number: as it was
        place[k] = std::min(std::max((double)o[1 + k], -1e8), 1e8);
    }
    return true;
}

// ---- the tags of a script
bool Library::Add(const std::string& key, const std::string& text)
{
    const std::vector<std::string> w = Words(key);
    if(w.size() < 3 || w[0] != "vmoe" || (w[1] != "tag" && w[1] != "formula" && w[1] != "code" && w[1] != "logic")) return false;
    std::shared_ptr<Tag>& t = tags[w[2]];
    if(!t)
    {
        if((int)tags.size() > kMostTags)
        {
            tags.erase(w[2]);
            return true;
        }
        t.reset(new Tag());
        t->name = w[2];
    }
    if(w[1] == "code")
    {
        if(w.size() > 3) t->error = "cannot read \"" + Shown(w[3], 0) + "\"";
        modules += text.size();
        if(modules > kMostModules) t->error = "more than 16 MB of programs in the script";
        else t->module += text;
        return true;
    }
    size += text.size() + 2; // and what joins it to the line before: a line counts even when it is empty
    if(size > kMostCode)
    {
        t->error = "more than 256 KB of code in the script";
        return true;
    }
    if(w[1] == "tag")
    {
        // several lines are one declaration; what may be said once only is found out there
        if(w.size() > 3) t->error = "cannot read \"" + Shown(w[3], 0) + "\"";
        if(!t->declared) t->decl = text;
        else t->decl += "; ", t->decl += text; // in place: many lines take no longer than one long one
        t->declared = true;
    }
    else if(w[1] == "formula")
    {
        if(w.size() > 4) t->error = "cannot read \"" + Shown(w[4], 0) + "\"";
        t->lines[w.size() > 3 ? w[3] : ""].push_back(text);
    }
    else
    {
        t->logic = true;
        t->error = "logic is not there yet";
    }
    return true;
}
const Tag* Library::Find(const std::string& name) const
{
    const std::map<std::string, std::shared_ptr<Tag> >::const_iterator f = tags.find(name);
    return f == tags.end() ? NULL : f->second.get();
}
std::shared_ptr<const Tag> Library::Share(const std::string& name) const
{
    const std::map<std::string, std::shared_ptr<Tag> >::const_iterator f = tags.find(name);
    return f == tags.end() ? std::shared_ptr<const Tag>() : std::shared_ptr<const Tag>(f->second);
}
namespace
{
    // The formulas written in lines, read: one for all the lines that write the same. A script may write any number of
    // them, so what is kept has a size, and is emptied when it grows beyond it; a line that is drawn holds its own
    struct Inlines
    {
        SRWLOCK lock;
        std::unordered_map<std::string, std::shared_ptr<Tag> > read;
        size_t bytes;
        Inlines() : bytes(0) { InitializeSRWLock(&lock); }
    };
    Inlines& TheInlines()
    {
        static Inlines all;
        return all;
    }
#ifdef _WIN64
    const size_t kInlineBytes = (size_t)32 << 20;
#else
    const size_t kInlineBytes = (size_t)8 << 20;
#endif
}
std::shared_ptr<const Tag> Library::Inline(const std::string& formula)
{
    if(formula.size() > kMostInline || formula.find_first_not_of(" \t") == std::string::npos) return std::shared_ptr<const Tag>();
    Inlines& all = TheInlines();
    std::shared_ptr<Tag> t;
    AcquireSRWLockShared(&all.lock);
    const std::unordered_map<std::string, std::shared_ptr<Tag> >::const_iterator had = all.read.find(formula);
    if(had != all.read.end()) t = had->second;
    ReleaseSRWLockShared(&all.lock);
    if(!t)
    {
        // does a formula set out, or a place? Otherwise the text is what out gets
        bool sets = false;
        static const char* const names[4] = { "out", "x", "y", "z" };
        for(int q = 0; q < 4 && !sets; q++)
            for(size_t i = formula.find(names[q]); i != std::string::npos && !sets; i = formula.find(names[q], i + 1))
            {
                const char b = i ? formula[i - 1] : ' ';
                if((b >= 'a' && b <= 'z') || (b >= 'A' && b <= 'Z') || IsDigit(b) || b == '_' || b == '.') continue;
                size_t k = i + strlen(names[q]);
                while(k < formula.size() && (formula[k] == ' ' || formula[k] == '\t')) k++;
                sets = k < formula.size() && formula[k] == '=' && (k + 1 == formula.size() || formula[k + 1] != '=');
            }
        t.reset(new Tag());
        t->name = "vmoe~curve";
        t->own = true;
        t->decl = "on curve";
        t->declared = true;
        t->lines[""].push_back(sets ? formula : "out = " + formula);
        // read here, by one thread: a mistake is told once, and remembered as the formula is
        if(!t->Error().empty()) OutputDebugStringA(("VSFilterMod: \\~vmoe~curve(" + formula + "): " + t->Error() + "\n").c_str());
        const size_t cost = 4096 + formula.size() * 64;
        AcquireSRWLockExclusive(&all.lock);
        if(all.bytes + cost > kInlineBytes)
        {
            all.read.clear();
            all.bytes = 0;
        }
        const std::pair<std::unordered_map<std::string, std::shared_ptr<Tag> >::iterator, bool> put = all.read.insert(std::make_pair(formula, t));
        if(put.second) all.bytes += cost;
        else t = put.first->second;
        ReleaseSRWLockExclusive(&all.lock);
    }
    return t->Error().empty() ? std::shared_ptr<const Tag>(t) : std::shared_ptr<const Tag>();
}
std::vector<std::string> Library::Errors() const
{
    std::vector<std::string> r;
    for(std::map<std::string, std::shared_ptr<Tag> >::const_iterator i = tags.begin(); i != tags.end(); ++i)
        if(!i->second->Error().empty()) r.push_back(Shown(i->first, 0) + ": " + i->second->Error());
    return r;
}

bool Use::operator==(const Use& u) const
{
    return tag == u.tag && !memcmp(value, u.value, tag ? tag->params.size() * 4 * sizeof(float) : 0)
           && !memcmp(light, u.light, sizeof(light)) && changes == u.changes;
}
void Defaults(const Tag& tag, Use& u)
{
    tag.Error(); // reads it
    u.tag = &tag;
    memset(u.value, 0, sizeof(u.value));
    for(size_t i = 0; i < tag.params.size(); i++) memcpy(u.value + i * 4, tag.params[i].def, 4 * sizeof(float));
}
void Bound(const Param& p, float* v)
{
    for(int k = 0; k < 4; k++)
    {
        const float q = Held(v[k], 1e8f);
        v[k] = p.colour ? std::min(std::max(q, 0.0f), 1.0f) : std::min(std::max(q, p.lo), p.hi);
    }
    if(p.colour) v[3] = 1;
}

// ---- moves
// \mover keeps its angles in degrees times 10000
static double Radians(int angle) { return angle * 3.14159265358979323846 / 1800000; }

void Move::Along(double f, double& x, double& y) const
{
    const double g = 1 - f;
    switch(kind)
    {
    case Round: // the middle goes straight, and the line round it
    {
        const double angle = g * Radians(x3) + f * Radians(y3), radius = g * x4 + f * y4;
        x = g * x1 + f * x2 + cos(angle) * radius;
        y = g * y1 + f * y2 - sin(angle) * radius;
        break;
    }
    case Spline3:
        x = g * g * x1 + 2 * f * g * x2 + f * f * x3;
        y = g * g * y1 + 2 * f * g * y2 + f * f * y3;
        break;
    case Spline4:
        x = g * g * g * x1 + 3 * f * g * g * x2 + 3 * f * f * g * x3 + f * f * f * x4;
        y = g * g * g * y1 + 3 * f * g * g * y2 + 3 * f * f * g * y3 + f * f * f * y4;
        break;
    default:
        x = g * x1 + f * x2;
        y = g * y1 + f * y2;
    }
}

void Move::At(double t, int& x, int& y, double* deeper) const
{
    x = y = 0;
    if(!moving) return;
    const double f = t <= t1 ? 0 : t < t2 ? (t - t1) / (double)(t2 - t1) : 1;
    const float* const values = curveValue.empty() ? NULL : &curveValue[0];
    double fx, fy;
    if(curve && curve->Places())
    {
        // the curve lays the way itself: x and y, and for a card z
        const double sx = ux > 0 ? ux : 8, sy = uy > 0 ? uy : 8;
        double ax, ay, bx, by;
        Along(f, fx, fy);
        Along(0, ax, ay);
        Along(1, bx, by);
        double place[3] = { fx / sx, fy / sy, depth };
        const double ends[4] = { ax / sx, ay / sy, bx / sx, by / sy };
        curve->Placed(values, f, t2 - t1, t, start + t, dur, place, ends);
        fx = place[0] * sx;
        fy = place[1] * sy;
        if(deeper) *deeper = place[2] - depth;
    }
    else // along the tag's own way, evenly or as far as the curve says (not a number: 0)
        Along(curve ? vsfm::Bounded(curve->Eased(values, f, t2 - t1, t, start + t, dur)) : f, fx, fy);
    // What is less than a whole number is cut off, once. The little by which rounding on the way leaves a whole number
    // short does not count, or a place that stands still would twitch: 13.9999999 would be 13. (Behind a curve it is more,
    // since its p is a single-precision number. Masaiki's fork of VSFilterMod met this in \movevc, 14ec2a76)
    const double little = curve ? 0.004 : 1e-6;
    x = vsfm::ToInt(fx + (fx < 0 ? -little : little));
    y = vsfm::ToInt(fy + (fy < 0 ? -little : little));
}

// ---- simulations
// the tag's values at t ms of the line, as \t brings them there; most: the first so many changes, all at their ends,
// but the last of them, where it goes by a curve, part of its way
// one \t's change on the values v. along: as far as p, on the change's own way (part of the line's time aside); else
// as the change stands at t
static void ApplyChange(const Use& u, const Scene& s, const Use& d, const Change& c, float* v, double t, bool along, double p)
{
    const double dur = s.dur, start = (double)s.now - s.t;
    double f = 1;
    if(!c.anim) memcpy(v, d.value, sizeof(d.value));
    else if(c.curve)
    {
        const double a = c.t1, b = c.t2 ? c.t2 : dur;
        if(!along) p = t < a ? 0 : t < b ? (t - a) / (b - a) : 1;
        const double at = along ? a + (b - a) * p : t;
        f = c.curve->Eased(c.curveValue.empty() ? NULL : &c.curveValue[0], p, b - a, at, start + at, dur);
    }
    else if(!along)
    {
        const double a = c.t1, b = c.t2 ? c.t2 : dur;
        f = t < a ? 0 : t < b ? pow((t - a) / (b - a), c.accel) : 1;
    }
    for(size_t q = 0; q < c.to.size(); q++)
    {
        float& x = v[c.to[q].first];
        x = (float)(x + (c.to[q].second - x) * f);
    }
    for(size_t q = 0; q < u.tag->params.size(); q++) Bound(u.tag->params[q], v + q * 4);
}

static void ValuesAt(const Use& u, double t, const Scene& s, float* v, int most = -1, double part = 1)
{
    Use d;
    Defaults(*u.tag, d);
    memcpy(v, d.value, sizeof(d.value));
    for(size_t k = 0; k < u.changes.size() && (most < 0 || (int)k < most); k++)
        ApplyChange(u, s, d, u.changes[k], v, t, most >= 0, (int)k == most - 1 ? part : 1);
}

// where a line's word has been since the line's start, pixels
static void Gone(const Scene& s, double t, double& x, double& y)
{
    int ax, ay, bx, by;
    s.move.At(0, ax, ay);
    s.move.At(t, bx, by);
    x = (bx - ax) / 8.0;
    y = (by - ay) / 8.0;
}

// the sims' area, script pixels: the word's box over its whole way, as far around it as the tag reaches at most, and
// no further than the frame
static void SimArea(const Use& u, const Scene& s, const Word& word, double box[4])
{
    double nx, ny, hx = 0, hy = 0, lx = 0, ly = 0;
    Gone(s, s.t, nx, ny);
    if(s.move.moving)
    {
        int ax, ay;
        s.move.At(0, ax, ay);
        lx = std::min(s.move.x1, s.move.x2) - ax;
        hx = std::max(s.move.x1, s.move.x2) - ax;
        ly = std::min(s.move.y1, s.move.y2) - ay;
        hy = std::max(s.move.y1, s.move.y2) - ay;
        // a curve may take the line beyond the two places
        for(int k = 0; s.move.curve && k <= 64; k++)
        {
            int qx, qy;
            s.move.At(s.move.t1 + (s.move.t2 - s.move.t1) * (k / 64.0), qx, qy);
            lx = std::min(lx, (double)qx - ax);
            hx = std::max(hx, (double)qx - ax);
            ly = std::min(ly, (double)qy - ay);
            hy = std::max(hy, (double)qy - ay);
        }
    }
    float reach = 0;
    if(u.tag->on != Tag::Fill)
    {
        // as each change leaves the values, and on its way: one that goes by a curve may be furthest along it. The
        // changes before are made once, not again for each
        Use d;
        Defaults(*u.tag, d);
        float before[kMostParams * 4];
        memcpy(before, d.value, sizeof(before));
        reach = u.tag->Reach(before);
        for(size_t k = 0; k < u.changes.size(); k++)
        {
            const Change& c = u.changes[k];
            const int parts = c.curve ? 8 : 1;
            for(int q = 1; q <= parts; q++)
            {
                float v[kMostParams * 4];
                memcpy(v, before, sizeof(v));
                ApplyChange(u, s, d, c, v, 0, true, (double)q / parts);
                reach = std::max(reach, u.tag->Reach(v));
            }
            ApplyChange(u, s, d, c, before, 0, true, 1);
        }
    }
    box[0] = std::max(0.0, (word.left - nx + lx / 8) / s.sx - reach);
    box[1] = std::max(0.0, (word.top - ny + ly / 8) / s.sy - reach);
    box[2] = std::min((double)s.width, (word.left + word.across - nx + hx / 8) / s.sx + reach);
    box[3] = std::min((double)s.height, (word.top + word.down - ny + hy / 8) / s.sy + reach);
}

struct Lock
{
    PSRWLOCK l;
    Lock(SRWLOCK& p) : l(&p) { AcquireSRWLockExclusive(l); }
    ~Lock() { ReleaseSRWLockExclusive(l); }
};

// the cells' cover at the line's start
struct Glyphs { int part, w, h; double x0, y0; std::vector<float> body, edge; };
// (most: with more cells than that only their number is found out)
static void Cover(Glyphs& g, const Scene& s, const Piece* pieces, int npieces, double most = 1e30);

// Short effects can fit more than one checkpoint per second. Space them
// over the whole event using the actual state size and the old 64 MiB cap.
// A points module may grow after step zero; both paths still thin the marks
// when the measured total reaches the cap.
static const size_t kMostMarks = (size_t)64 << 20;
static int MarkStride(float duration, int every, size_t bytes, int least)
{
    if(!bytes || !(duration > 0) || every <= 0) return 60;
    const int steps = (int)std::min((double)kMostTimes, ceil((double)duration / every) + 1);
    const int capacity = std::max(1, std::min(256, (int)(kMostMarks / bytes)) - 1);
    return std::min(60, std::max(least, (steps + capacity - 1) / capacity));
}

// the sims of a tag on a word, kept from frame to frame. Their cells lie on a grid from the frame's corner. A state is
// known by its step alone, so a frame has the same picture however it was come to
class SimRun
{
public:
    SimRun(const Use& u, const Scene& s, const Word& word, const Piece* pieces, int npieces);
    // the picture of the frame's time, between the last whole step and the next: each sim's channels that are shown
    void Show(const Use& u, const Scene& s, const Word& word, const int* shown, Plane* stores, Picture* pics);
    size_t Bytes() const { return bytes; }

    SRWLOCK lock;
    unsigned long long used;

private:
    typedef std::vector<float> Floats1;
    struct One
    {
        int part, c0, r0, w, h;      // script pixels; cells
        size_t pitch, size;          // with a cell of nothing around them
        int kept, carried, shown;    // channels that are read at all, by a step after it was made, and by the picture
        bool self;
        Floats1 now, next;           // the kept channels, one after another
        int glyphs;                  // which of the pictures below
    };
    std::vector<One> sims;           // by pass; w = 0: not a sim, or nothing of it on the frame
    std::vector<Glyphs> glyphs;
    int every, step;
    int between;                 // steps from mark to mark
    bool broken;
    std::vector<std::pair<int, Floats1> > marks, seen; // the carried channels every so many steps; the shown of the last few
    size_t bytes;

    static int Count(int mask) { return (mask & 1) + (mask >> 1 & 1) + (mask >> 2 & 1) + (mask >> 3 & 1); }
    static size_t At(const One& o, int mask, int c) { return o.size * Count(mask & ((1 << c) - 1)); }
    Picture Pic(const One& o, const float* from, int mask) const;
    bool Jacobi(size_t i, const Program& p, int repeat);
    void Inputs(const Use& u, const Scene& s, const Word& word, int number, float* v, float* given,
                double& x, double& y, float& boxX, float& boxY) const;
    void CoverPics(const Program& p, const One& o, const Scene& s, double x, double y, Picture* pics) const;
#ifdef VMOD_WEB_GRID
    typedef WebGrid Grid;
    // Only consecutive GPU steps can reuse the carried state. CPU steps
    // and checkpoint restores both replace the contents of the same arrays.
    uint64_t gridState = 0;
#endif
#ifdef MADE_NATIVE_GRID
    typedef vsfm::gpu::FormulaBatch Grid;
    double Cells() const; // of a step, about: so many that Tag::Work times them is what the step takes
    // what a batch of steps came to: into the state and the last steps that are shown, or compared with these
    void Take(const Grid& grid, int count, int keepFrom);
    bool SameSteps(const Grid& grid, int first, int count, int keepFrom) const;
#endif
#ifdef MADE_GRID
    bool GridSteps(const Use& u, const Scene& s, const Word& word, int count, int keepFrom, Grid& grid);
#endif
    static const int kLast = 8;
    Floats1& Remember(int number);
    void Step(const Use& u, const Scene& s, const Word& word);
    void Save(Floats1& to, int One::* mask) const;
    const Floats1* Seen(int k) const
    {
        for(size_t i = 0; i < seen.size(); i++) if(seen[i].first == k) return &seen[i].second;
        return NULL;
    }
};

SimRun::SimRun(const Use& u, const Scene& s, const Word& word, const Piece* pieces, int npieces)
    : used(0), every(16), step(0), between(60), broken(false), bytes(0)
{
    InitializeSRWLock(&lock);
    const Tag& t = *u.tag;
    double box[4];
    SimArea(u, s, word, box);
    sims.resize(t.passes.size());
    int wider = 1;
    for(;; wider *= 2)
    {
        double most = 0;
        for(size_t i = 0; i < sims.size(); i++)
        {
            One& o = sims[i];
            o.part = t.passes[i].part * wider;
            o.w = o.h = o.c0 = o.r0 = 0;
            o.glyphs = 0;
            if(!t.passes[i].sim || !(box[2] > box[0]) || !(box[3] > box[1])) continue;
            o.c0 = (int)floor(box[0] / o.part);
            o.r0 = (int)floor(box[1] / o.part);
            o.w = (int)ceil(box[2] / o.part) - o.c0;
            o.h = (int)ceil(box[3] / o.part) - o.r0;
            most = std::max(most, (double)o.w * o.h);
        }
        if(most <= kMostCells) break;
    }
    for(size_t i = 0; i < sims.size(); i++)
    {
        One& o = sims[i];
        o.pitch = (size_t)o.w + 2;
        o.size = o.pitch * (o.h + 2);
        o.kept = o.carried = o.shown = 0;
        o.self = false;
        if(!o.w) continue;
        every = t.passes[i].every;
        const int q = pPasses + (int)i;
        for(size_t j = 0; j <= sims.size(); j++)
        {
            const int c = t.Code(j)->Channels(q);
            o.kept |= c;
            if(j == sims.size() || !t.passes[j].sim) o.shown |= c;
            else if(j <= i) o.carried |= c;
            if(j == i) o.self = c != 0;
        }
        o.now.assign(o.size * Count(o.kept), 0.0f);
        if(o.self) o.next = o.now;
        if(!t.Code(i)->Uses(pBody) && !t.Code(i)->Uses(pEdge)) continue;
        for(; o.glyphs < (int)glyphs.size() && glyphs[o.glyphs].part != o.part; o.glyphs++) {}
        if(o.glyphs < (int)glyphs.size()) continue;
        glyphs.push_back(Glyphs());
        glyphs.back().part = o.part;
        Cover(glyphs.back(), s, pieces, npieces);
    }
    size_t carried = 0;
    for(const One& o : sims) carried += o.size * Count(o.carried) * sizeof(float);
    between = MarkStride(s.dur, every, carried, 6);
    Floats1 none;
    Save(none, &One::shown);
    seen.push_back(std::make_pair(0, none));
}

// how much of each cell the glyphs cover where they are at the line's start
static void Cover(Glyphs& g, const Scene& s, const Piece* pieces, int npieces, double most)
{
    g.w = g.h = 0;
    const double cx = g.part * s.sx, cy = g.part * s.sy; // a cell, pixels
    double x0 = 1e30, y0 = 1e30, x1 = -1e30, y1 = -1e30;
    for(int k = 0; k < npieces; k++)
    {
        const Piece& p = pieces[k];
        x0 = std::min(x0, p.x8 / 8.0);
        y0 = std::min(y0, p.y8 / 8.0);
        x1 = std::max(x1, p.x8 / 8.0 + p.w);
        y1 = std::max(y1, p.y8 / 8.0 + p.h);
    }
    if(!(x1 > x0) || !(y1 > y0) || (x1 - x0) / cx * ((y1 - y0) / cy) > 16.0 * kMostCells) return;
    const double c0 = floor(x0 / cx) - 1, r0 = floor(y0 / cy) - 1;
    g.w = (int)(ceil(x1 / cx) - c0) + 1;
    g.h = (int)(ceil(y1 / cy) - r0) + 1;
    if((double)g.w * g.h > most) return;
    g.x0 = (c0 + 0.5) * g.part;
    g.y0 = (r0 + 0.5) * g.part;
    g.body.assign((size_t)g.w * g.h, 0.0f);
    g.edge.assign((size_t)g.w * g.h, 0.0f);
    std::vector<double> sum, line(g.w);
    for(int k = 0; k < npieces; k++)
    {
        const Piece& p = pieces[k];
        sum.resize(p.w + 2);
        for(int c = 0; c < 2; c++)
        {
            std::vector<float>& to = c ? g.edge : g.body;
            for(int y = 0; y < p.h; y++)
            {
                const unsigned char* const row = p.cover + p.pitch * y;
                int any = 0;
                sum[0] = 0;
                for(int x = 0; x < p.w; x++)
                {
                    const int v = c ? std::max(row[x * 2], row[x * 2 + 1]) : row[x * 2];
                    any |= v;
                    sum[x + 1] = sum[x] + v;
                }
                if(!any) continue;
                sum[p.w + 1] = sum[p.w];
                auto upTo = [&](double e) -> double
                {
                    if(!(e > 0)) return 0;
                    if(e >= p.w) return sum[p.w];
                    const int i = (int)e;
                    return sum[i] + (sum[i + 1] - sum[i]) * (e - i);
                };
                double last = upTo(c0 * cx - p.x8 / 8.0);
                for(int i = 0; i < g.w; i++)
                {
                    const double here = upTo((c0 + i + 1) * cx - p.x8 / 8.0);
                    line[i] = (here - last) / (255 * cx * cy);
                    last = here;
                }
                const double top = p.y8 / 8.0 + y;
                for(int j = std::max(0, (int)(floor(top / cy) - r0)); j < g.h; j++)
                {
                    const double part = std::min(top + 1, (r0 + j + 1) * cy) - std::max(top, (r0 + j) * cy);
                    if((r0 + j) * cy >= top + 1) break;
                    if(!(part > 0)) continue;
                    float* const d = &to[(size_t)g.w * j];
                    for(int i = 0; i < g.w; i++) d[i] += (float)(line[i] * part);
                }
            }
        }
    }
    for(size_t i = 0; i < g.body.size(); i++)
    {
        g.body[i] = std::min(1.0f, g.body[i]);
        g.edge[i] = std::min(1.0f, g.edge[i]);
    }
    // (the outermost cells are empty: outside there is nothing)
}

Picture SimRun::Pic(const One& o, const float* from, int mask) const
{
    Picture q;
    if(!o.w || !mask) return q;
    const float* some = NULL;
    for(int c = 0; c < 4; c++)
        if(mask >> c & 1) q.plane[c] = some = from + At(o, mask, c) + o.pitch + 1;
    for(int c = 0; c < 4; c++) if(!q.plane[c]) q.plane[c] = some;
    q.pitch = o.pitch;
    q.loX = q.loY = -1;
    q.hiX = o.w;
    q.hiY = o.h;
    q.x0 = (float)((o.c0 + 0.5) * o.part);
    q.y0 = (float)((o.r0 + 0.5) * o.part);
    q.sx = q.sy = 1.0f / o.part;
    return q;
}

// some of the kept channels of every sim, one after another
void SimRun::Save(Floats1& to, int One::* mask) const
{
    size_t n = 0;
    for(size_t i = 0; i < sims.size(); i++) n += sims[i].size * Count(sims[i].*mask);
    to.resize(n);
    n = 0;
    for(size_t i = 0; i < sims.size(); i++)
        for(int c = 0; c < 4; c++)
            if(sims[i].*mask >> c & 1)
            {
                memcpy(&to[n], &sims[i].now[At(sims[i], sims[i].kept, c)], sims[i].size * sizeof(float));
                n += sims[i].size;
            }
}

// A pressure solve on matching simulation grids. Each strip owns its
// destination and recomputes a shrinking halo, so the iterations do not
// need a thread-pool round trip and a global barrier after every pass.
bool SimRun::Jacobi(size_t i, const Program& p, int repeat)
{
    const auto& j = p.jacobi;
    One& o = sims[i];
    if(j.field != (int)i || o.kept != 1 || !o.self || repeat < 3 || repeat > 64) return false;
    // ReadAlong snaps exact grid centres to an integer. Limit the maximum
    // coordinate and difference so even the reciprocal of 3, 5, ... does.
    if(o.w > 4096 || o.h > 4096 || o.c0 < 0 || o.r0 < 0 ||
       (o.c0 + (double)o.w + 1)*o.part > 4194304 || (o.r0 + (double)o.h + 1)*o.part > 4194304)
        return false;
    auto plane = [&](int aux) -> const float*
    {
        const int idx = aux / 4 - pPasses, c = aux & 3;
        if(idx < 0 || idx == (int)i || idx >= (int)sims.size()) return NULL;
        const One& q = sims[idx];
        if(q.w != o.w || q.h != o.h || q.c0 != o.c0 || q.r0 != o.r0 ||
           q.part != o.part || !(q.kept & (1<<c))) return NULL;
        return q.now.data() + At(q, q.kept, c) + q.pitch + 1;
    };
    const float* const rhs = plane(j.rhs);
    const float* const gate = j.gate < 0 ? NULL : plane(j.gate);
    if(!rhs || (j.gate >= 0 && !gate)) return false;

    const int pitch = (int)o.pitch, w = o.w, h = o.h;
    const float* const src = o.now.data() + pitch + 1;
    float* const dst = o.next.data() + pitch + 1;
    ParallelRows(h, w*repeat, [&](int a, int b)
    {
        Floats rules;
        // Include a zero frame around each strip. Input and output are
        // always distinct, even after an even number of iterations.
        const int first = std::max(0, a-repeat+1), last = std::min(h, b+repeat-1);
        const int cells = (last-first+2)*pitch;
        Floats1 memory((size_t)cells*2, 0);
        float* const buf = memory.data() + pitch + 1;
        const __m128 quarter = _mm_set1_ps(.25f), threshold = _mm_set1_ps(j.threshold);
        const __m128 lo = _mm_set1_ps(-kMostNumber), hi = _mm_set1_ps(kMostNumber);
        auto limit = [&](const __m128& f) { return _mm_max_ps(_mm_min_ps(f, hi), lo); };
        for(int turn = 0; turn < repeat; turn++)
        {
            const int pad = repeat - 1 - turn;
            for(int r = std::max(0, a-pad), end = std::min(h, b+pad); r < end; r++)
            {
                const float* f = turn == 0 ? src+r*pitch : buf+((turn-1)&1)*cells+(r-first)*pitch;
                float* d = pad == 0 ? dst+r*pitch : buf+(turn&1)*cells+(r-first)*pitch;
                const float* g = rhs+r*pitch;
                int k = 0;
                for(; k+4 <= w; k+=4)
                {
                    // Keep the same rounding points as the formula interpreter.
                    __m128 q = limit(_mm_add_ps(_mm_loadu_ps(f+k-1), _mm_loadu_ps(f+k+1)));
                    q = limit(_mm_add_ps(q, _mm_loadu_ps(f+k-pitch)));
                    q = limit(_mm_add_ps(q, _mm_loadu_ps(f+k+pitch)));
                    q = _mm_mul_ps(limit(_mm_sub_ps(q, _mm_loadu_ps(g+k))), quarter);
                    if(gate)
                        q = _mm_mul_ps(q, _mm_and_ps(_mm_cmple_ps(threshold,
                            _mm_loadu_ps(gate+r*pitch+k)), _mm_set1_ps(1)));
                    _mm_storeu_ps(d+k, q);
                }
                for(; k < w; k++)
                {
                    float q = Held(f[k-1] + f[k+1], kMostNumber);
                    q = Held(q + f[k-pitch], kMostNumber);
                    q = Held(q + f[k+pitch], kMostNumber);
                    q = Held(q - g[k], kMostNumber) * .25f;
                    if(gate) q *= gate[r*pitch+k] >= j.threshold ? 1.f : 0.f;
                    d[k] = Held(q, kMostNumber);
                }
            }
        }
    }, std::max(24, repeat*2), 150000);
    o.now.swap(o.next);
    return true;
}

void SimRun::Inputs(const Use& u, const Scene& s, const Word& word, int number, float* v, float* given,
                    double& x, double& y, float& boxX, float& boxY) const
{
    const double time = (double)number * every;
    double nx, ny;
    Gone(s, time, x, y);
    Gone(s, s.t, nx, ny);
    ValuesAt(u, time, s, v);
    memset(given, 0, gCount * sizeof(float));
    given[gW] = (float)(word.across / s.sx);
    given[gH] = (float)(word.down / s.sy);
    given[gT] = (float)time;
    given[gNow] = (float)((double)s.now - s.t + time);
    given[gDur] = s.dur;
    given[gDt] = every * 0.001f;
    given[gWidth] = (float)s.width;
    given[gHeight] = (float)s.height;
    Word start = word; // a sim knows the line as it stood at its start: the letters' place is the word's there
    start.letters = false;
    GiveLetters(given, s, start);
    boxX = (float)((word.left - nx + x) / s.sx);
    boxY = (float)((word.top - ny + y) / s.sy);
    GiveLine(given, s, word, time, boxX);
}

void SimRun::CoverPics(const Program& p, const One& o, const Scene& s, double x, double y, Picture* pics) const
{
    for(int k = 0; k < 2; k++)
    {
        Picture& q = pics[k ? pEdge : pBody];
        q = Picture();
        if(!p.Uses(k ? pEdge : pBody)) continue;
        const Glyphs& g = glyphs[o.glyphs];
        if(!g.w) continue;
        q.plane[0] = k ? &g.edge[0] : &g.body[0];
        q.pitch = g.w;
        q.hiX = g.w - 1;
        q.hiY = g.h - 1;
        q.x0 = (float)(g.x0 + x / s.sx);
        q.y0 = (float)(g.y0 + y / s.sy);
        q.sx = q.sy = 1.0f / g.part;
    }
}

void SimRun::Step(const Use& u, const Scene& s, const Word& word)
{
#ifdef VMOD_WEB_GRID
    gridState = 0;
#endif
    const Tag& t = *u.tag;
    float v[kMostParams * 4], given[gCount], boxX, boxY;
    double x, y;
    Inputs(u, s, word, step + 1, v, given, x, y, boxX, boxY);
    std::vector<Picture> pics(pPasses + kMostPasses);
    for(size_t i = 0; i < sims.size(); i++)
        if(sims[i].kept && sims[i].w) pics[pPasses + i] = Pic(sims[i], &sims[i].now[0], sims[i].kept);
    for(size_t i = 0; i < sims.size(); i++)
    {
        One& o = sims[i];
        if(!o.w || !o.kept) continue;
        const Program& p = *t.Code(i);
        if(p.jacobi.field == (int)i && Jacobi(i, p, t.passes[i].repeat))
        {
            pics[pPasses + i] = Pic(o, o.now.data(), o.kept);
            continue;
        }
        given[gPx] = (float)o.part;
        CoverPics(p, o, s, x, y, pics.data());
        Memory whole(p.Cells() * 8);
        const int band = std::max(4, o.h / std::max(1, 2 * CpuCount()));
        for(int turn = 0; turn < t.passes[i].repeat; turn++)
        {
            p.Start(whole.get(), given, v, &pics[0]);
            float* const to = &(o.self ? o.next : o.now)[0];
            ParallelRows(o.h, o.w * std::max(1, (int)p.Operations()), [&](int a, int b)
            {
                Floats rules;
                Memory m(p.Cells() * 8);
                memcpy(m.get(), whole.get(), p.Cells() * 8 * sizeof(float));
                for(int r = a; r < b; r++)
                    for(int k = 0; k < o.w; k += kRun)
                    {
                        float* out[4];
                        for(int c = 0; c < 4; c++)
                            out[c] = o.kept >> c & 1 ? to + At(o, o.kept, c) + o.pitch * (r + 1) + 1 + k : NULL;
                        p.Run(m.get(), &pics[0], (float)((o.c0 + k + 0.5) * o.part), (float)o.part,
                              (float)((o.r0 + r + 0.5) * o.part), boxX, boxY, std::min(kRun, o.w - k), NULL, out);
                    }
            }, band, 800000);
            if(!o.self) continue;
            o.now.swap(o.next);
            pics[pPasses + i] = Pic(o, &o.now[0], o.kept);
        }
    }
    step++;
}

#ifdef MADE_NATIVE_GRID
double SimRun::Cells() const
{
    double most = 0;
    for(size_t i = 0; i < sims.size(); i++) if(sims[i].kept) most = std::max(most, (double)sims[i].w * sims[i].h);
    return most;
}

// The planes of a batch come in the order in which GridSteps() asks for them: those shown of each step that is kept, and
// at the last one those that are carried on as well
void SimRun::Take(const Grid& grid, int count, int keepFrom)
{
    size_t k = 0;
    for(int b = 0; b < count; ++b)
    {
        const bool last = b + 1 == count, keep = step + b + 1 >= keepFrom;
        if(!last && !keep) continue;
        Floats1* const to = last ? nullptr : &Remember(step + b + 1);
        if(to) to->clear();
        for(size_t i = 0; i < sims.size(); ++i)
        {
            One& o = sims[i];
            const int mask = (last ? o.carried : 0) | (keep ? o.shown : 0);
            for(int c = 0; c < 4; ++c)
            {
                if(!(mask >> c & 1)) continue;
                const float* const from = (const float*)grid.Result(k++);
                if(to) to->insert(to->end(), from, from + o.size);
                else memcpy(o.now.data() + At(o, o.kept, c), from, o.size * sizeof(float));
            }
        }
    }
}

bool SimRun::SameSteps(const Grid& grid, int first, int count, int keepFrom) const
{
    size_t k = 0;
    for(int b = 0; b < count; ++b)
    {
        const bool last = b + 1 == count, keep = first + b + 1 >= keepFrom;
        if(!last && !keep) continue;
        const Floats1* const was = last ? nullptr : Seen(first + b + 1);
        size_t n = 0;
        for(size_t i = 0; i < sims.size(); ++i)
        {
            const One& o = sims[i];
            const int mask = (last ? o.carried : 0) | (keep ? o.shown : 0);
            for(int c = 0; c < 4; ++c)
            {
                if(!(mask >> c & 1)) continue;
                const float* const made = last ? o.now.data() + At(o, o.kept, c) : was ? was->data() + n : nullptr;
                if(made && !grid.Same(k, made, 0, o.size)) return false;
                ++k;
                n += o.size;
            }
        }
    }
    return true;
}
#endif

#ifdef MADE_GRID
// Advance only to the next checkpoint. The CPU retains the same carried
// data and history on success, and can retry from the same step on failure.
bool SimRun::GridSteps(const Use& u, const Scene& s, const Word& word, int count, int keepFrom, Grid& grid)
{
    const Tag& t = *u.tag;
    uint64_t work = 0;
    int passes = 0;
    size_t shown = 0;
    for(size_t i = 0; i < sims.size(); ++i)
    {
        const One& o = sims[i];
        if(!o.kept) continue;
        const Program& p = *t.Code(i);
        if(p.gridCode.empty()) return false;
#ifdef MADE_NATIVE_GRID
        if(o.w) grid.Need(p, (unsigned)o.kept);
        else continue;
#endif
        work += (uint64_t)o.w * o.h * p.Operations() * t.passes[i].repeat;
        passes += t.passes[i].repeat;
        shown += o.size * Count(o.shown);
    }
#ifdef MADE_NATIVE_GRID
    if(!passes || count * passes > (int)vsfm::gpu::formulas::MostCalls || !grid.Go()) return false;
    (void)work, (void)shown;
#else
    if(!passes || passes > 512 || !vmod::webGridAvailable(work)) return false;
    count = std::min(count, 512 / passes);
#endif
    Picture pics[kPictures];
    float* now[kMostPasses], *next[kMostPasses];
    for(size_t i = 0; i < sims.size(); ++i)
    {
        One& o = sims[i];
        if(!o.kept) continue;
        now[i] = o.now.data();
        next[i] = o.self ? o.next.data() : now[i];
        pics[pPasses + i] = Pic(o, now[i], o.kept);
        for(int c = 0; c < 4; ++c)
            if(o.kept >> c & 1)
                grid.Bind(pics[pPasses + i].plane[c], o.pitch, o.size, step && (o.carried >> c & 1));
    }
#ifdef VMOD_WEB_GRID
    std::vector<Floats1> previous(count-1);
#endif
    for(int b = 0; b < count; ++b)
    {
        float v[kMostParams * 4], given[gCount], boxX, boxY;
        double x, y;
        Inputs(u, s, word, step + b + 1, v, given, x, y, boxX, boxY);
        for(size_t i = 0; i < sims.size(); ++i)
        {
            const One& o = sims[i];
            if(!o.kept) continue;
            const Program& p = *t.Code(i);
            given[gPx] = (float)o.part;
            CoverPics(p, o, s, x, y, pics);
#ifdef VMOD_WEB_GRID
            // The same grid-centre bounds as Jacobi. Reads at the current
            // cell and its immediate neighbours have an exact integer index.
            uint32_t aligned = 0;
            if(o.w <= 4096 && o.h <= 4096 && o.c0 >= 0 && o.r0 >= 0 &&
               (o.c0 + (double)o.w + 1)*o.part <= 4194304 && (o.r0 + (double)o.h + 1)*o.part <= 4194304)
                for(size_t j = 0; j < sims.size(); ++j)
                {
                    const One& q = sims[j];
                    if(p.Uses(pPasses + j) && q.kept && q.w == o.w && q.h == o.h &&
                       q.part == o.part && q.c0 == o.c0 && q.r0 == o.r0)
                        aligned |= 1u << (pPasses + j);
                }
#endif
            Memory whole(p.Cells() * 8);
            p.Start(whole.get(), given, v, pics);
            for(int turn = 0; turn < t.passes[i].repeat; ++turn)
            {
                float* out[4] = {};
                for(int c = 0; c < 4; ++c)
                    if(o.kept >> c & 1) out[c] = next[i] + At(o, o.kept, c) + o.pitch + 1;
                grid.Add(p, whole.get(), pics, o.w, o.h, (float)o.part, boxX, boxY,
                    [&](int k) { return (float)((o.c0 + k + 0.5) * o.part); },
                    [&](int r) { return (float)((o.r0 + r + 0.5) * o.part); }, out
#ifdef VMOD_WEB_GRID
                    , aligned
#endif
                    );
                std::swap(now[i], next[i]);
                pics[pPasses + i] = Pic(o, now[i], o.kept);
            }
        }
        const bool last = b + 1 == count;
        const bool keep = step + b + 1 >= keepFrom;
        if(!last && !keep) continue;
#ifdef MADE_NATIVE_GRID
        for(size_t i = 0; i < sims.size(); ++i)
            for(int c = 0; c < 4; ++c)
                if(((last ? sims[i].carried : 0) | (keep ? sims[i].shown : 0)) >> c & 1)
                    grid.Copy(pics[pPasses + i].plane[c], sims[i].pitch, sims[i].size);
    }
    if(!grid.Run()) return false;
    Take(grid, count, keepFrom);
    grid.Done();
#else
        if(!last) previous[b].resize(shown);
        size_t n = 0;
        for(size_t i = 0; i < sims.size(); ++i)
        {
            One& o = sims[i];
            const int mask = (last ? o.carried : 0) | (keep ? o.shown : 0);
            for(int c = 0; c < 4; ++c)
                if(mask >> c & 1)
                {
                    float* dest = last ? o.now.data() + At(o, o.kept, c) : previous[b].data() + n;
                    grid.Copy(pics[pPasses + i].plane[c], o.pitch, o.size, dest);
                    n += o.size;
                }
        }
    }
    if(!grid.Run(count <= 2, &gridState)) return false;
    for(int b = 0; b < count-1; ++b)
        if(step + b + 1 >= keepFrom) Remember(step + b + 1).swap(previous[b]);
#endif
    step += count;
    return true;
}
#endif

SimRun::Floats1& SimRun::Remember(int number)
{
    if(seen.size() >= (size_t)kLast)
    {
        std::rotate(seen.begin(), seen.begin() + 1, seen.end());
        seen.back().first = number;
    }
    else seen.push_back(std::make_pair(number, Floats1()));
    return seen.back().second;
}

void SimRun::Show(const Use& u, const Scene& s, const Word& word, const int* shown, Plane* stores, Picture* pics)
{
    const double at = std::max(0.0, std::min((double)s.t / every, (double)kMostTimes));
    const int k = std::min((int)at + 1, kMostTimes);
    const float share = (float)(at - (k - 1));
    if(broken || !Seen(k) || !Seen(k - 1))
    {
        Floats rules;
        if(broken) marks.clear();
        // A previous seek may have left a checkpoint ahead of the live
        // state. Only carried channels are saved; both shown steps must run.
        const bool rewind = broken || step > k - 1 || (step == k - 1 && !Seen(k - 1));
        int best = -1;
        if(rewind || (!marks.empty() && step + 2 <= k - 2))
            for(size_t i = 0; i < marks.size(); i++)
                if(marks[i].first <= k - 2 && (best < 0 || marks[i].first > marks[best].first)) best = (int)i;
        if(rewind || (best >= 0 && marks[best].first > step + 1))
        {
            // back to a mark from which both are made, or to the start
#ifdef VMOD_WEB_GRID
            gridState = 0;
#endif
            size_t n = 0;
            step = best < 0 ? 0 : marks[best].first;
            for(size_t i = 0; i < sims.size(); i++)
            {
                One& o = sims[i];
                std::fill(o.now.begin(), o.now.end(), 0.0f);
                std::fill(o.next.begin(), o.next.end(), 0.0f);
                for(int c = 0; c < 4 && best >= 0; c++)
                    if(o.carried >> c & 1)
                    {
                        memcpy(&o.now[At(o, o.kept, c)], &marks[best].second[n], o.size * sizeof(float));
                        n += o.size;
                    }
            }
            seen.clear();
            if(step == 0)
            {
                seen.push_back(std::make_pair(0, Floats1()));
                Save(seen.back().second, &One::shown);
            }
        }
        broken = true; // should memory run out on the way
        while(step < k)
        {
#ifdef MADE_GRID
            const int count = std::min(k - step, std::min(16, between - step % between));
#endif
#ifdef VMOD_WEB_GRID
            WebGrid grid;
            if(!GridSteps(u, s, word, count, k - kLast + 1, grid))
#endif
#ifdef MADE_NATIVE_GRID
            Grid grid(*u.tag, Grid::Steps, Cells() * count, (double)s.frameW * s.frameH);
            if(!grid.Open() || !GridSteps(u, s, word, count, k - kLast + 1, grid))
            {
                // (step by step, all of them where both are to do the same)
                const int first = step;
                Step(u, s, word);
                while((grid.Checking() || grid.Timing()) && step < first + count)
                {
                    if(step > k - kLast) Save(Remember(step), &One::shown);
                    Step(u, s, word);
                }
                if(grid.Checking()) grid.Checked(SameSteps(grid, first, count, k - kLast + 1));
            }
#else
                Step(u, s, word);
#endif
            if(step > k - kLast)
                Save(Remember(step), &One::shown);
            if(step % between) continue;
            bool have = false;
            for(size_t i = 0; i < marks.size(); i++) have = have || marks[i].first == step;
            if(have) continue;
            marks.push_back(std::make_pair(step, Floats1()));
            Save(marks.back().second, &One::carried);
            size_t all = 0;
            for(size_t i = 0; i < marks.size(); i++) all += marks[i].second.size() * sizeof(float);
            if(all <= kMostMarks || marks.size() < 3) continue;
            // every second one is enough, as for points
            between *= 2;
            size_t n = 0;
            for(size_t i = 0; i < marks.size(); i++)
                if(marks[i].first % between == 0)
                {
                    if(n != i) std::swap(marks[n], marks[i]);
                    n++;
                }
            marks.resize(n);
        }
        broken = false;
        bytes = 0;
        for(size_t i = 0; i < marks.size(); i++) bytes += marks[i].second.size() * sizeof(float);
        for(size_t i = 0; i < seen.size(); i++) bytes += seen[i].second.size() * sizeof(float);
        for(size_t i = 0; i < sims.size(); i++) bytes += (sims[i].now.size() + sims[i].next.size()) * sizeof(float);
    }
    const Floats1& a = *Seen(k - 1);
    const Floats1& b = *Seen(k);
    size_t n = 0;
    for(size_t i = 0; i < sims.size(); i++)
    {
        const One& o = sims[i];
        const size_t all = o.size * Count(o.shown), from = n;
        n += all;
        if(!all || !shown[pPasses + i]) continue;
        stores[i].reset(NewPlane(all));
        float* const d = stores[i].get();
        ParallelRows((int)((all + 4095) / 4096), 4096, [&](int r0, int r1)
        {
            for(size_t q = (size_t)r0 * 4096, e = std::min(all, (size_t)r1 * 4096); q < e; q++)
                d[q] = a[from + q] + (b[from + q] - a[from + q]) * share;
        }, 8, 262144);
        pics[pPasses + i] = Pic(o, d, o.shown);
    }
}

// the points of a tag on a word: the tag's code goes on from step to step. What it has made is known by the step alone, as
// with the sims, so a frame has the same picture however it was come to
class PointRun
{
public:
    PointRun(const Use& u, const Scene& s, const Word& word, const Piece* pieces, int npieces);
    typedef std::shared_ptr<const std::vector<float> > Points; // kPoint floats each, those that are drawn
    // the points of the frame's time, on their way from the last whole step to the next. NULL: the code has failed by then
    Points Show(const Use& u, const Scene& s, const Word& word);
    size_t Bytes() const { return bytes; }
    // the first step it cannot make; beyond kMostTimes: none yet
    int Failed() const { return failed; }
    // a run made again for one that failed is off from the start: its work up to the failure is not done twice
    void Off() { if(step < 0) failed = 0; }

    SRWLOCK lock;
    unsigned long long used;

private:
    typedef std::vector<float> Floats1;
    void Tell(const Use& u, int n) const;
    bool Within(int n);
    bool Step(const Use& u, const Scene& s, const Word& word, int n) { return Step(u, s, word, n, (double)n * every); }
    bool Step(const Use& u, const Scene& s, const Word& word, int n, double time);
    Points ShowFree(const Use& u, const Scene& s, const Word& word);
    void Begin(const Use& u, const Scene& s, const Word& word);
    const Floats1* Seen(int k) const
    {
        for(size_t i = 0; i < seen.size(); i++) if(seen[i].first == k) return &seen[i].second;
        return NULL;
    }
    Glyphs glyphs;               // the letters, in the code's cells
    std::unique_ptr<Mover> mover;
    float* told;                 // in its memory
    int pass, every, step;
    int failed;                  // the first step that it cannot make
    int between;                 // steps from mark to mark
    bool broken;
    bool stateless;              // no steps: the state after step 0, and from there right to a frame
    std::vector<std::pair<float, std::shared_ptr<Floats1> > > frames; // of a stateless one, by their time
    std::vector<std::pair<int, Mover::State> > marks;
    std::vector<std::pair<int, Floats1> > seen;
    std::vector<long long> work; // up to each step
    size_t bytes;
};

PointRun::PointRun(const Use& u, const Scene& s, const Word& word, const Piece* pieces, int npieces)
    : used(0), told(NULL), pass(0), every(16), step(-1), failed(kMostTimes + 1), between(60), broken(false), stateless(false), bytes(0)
{
    InitializeSRWLock(&lock);
    while(!u.tag->passes[pass].points) pass++;
    every = u.tag->passes[pass].every;
    stateless = u.tag->passes[pass].stateless;
    // where the code has no room for so many cells, they are made twice as wide; all the sizes tried have one step's
    // work between them
    long long allowance = kMostWork;
    for(int part = u.tag->passes[pass].part; !told && part <= 256; part *= 2)
    {
        glyphs.part = part;
        glyphs.body.clear();
        glyphs.edge.clear();
        Cover(glyphs, s, pieces, npieces, kMostCells);
        if(!glyphs.w || (double)glyphs.w * glyphs.h > kMostCells) continue;
        mover.reset(new Mover(u.tag->Points()));
        told = mover->Cells(glyphs.w, glyphs.h, allowance);
        if(!mover->Error().empty()) break;
        allowance = mover->Left();
    }
    if(told) return;
    failed = 0;
    Tell(u, 0);
}

// whether a line's work up to a step just made is no more than it may be, so that a jump to a late frame ends in time
bool PointRun::Within(int n)
{
    if((int)work.size() <= n) work.push_back((n ? work[n - 1] : 0) + mover->Spent());
    return work[n] <= kMostLine;
}

// a tag that is off from a step on says why to those who look at it with a debugger or DebugView
void PointRun::Tell(const Use& u, int n) const
{
    const std::string why = !mover ? "no letters, or too many cells" : !mover->Error().empty() ? mover->Error() : n ? "more than 50 billion instructions in a line" : "it has no room for the letters";
    OutputDebugStringA(("VSFilterMod: the code of \\~" + u.tag->name + ", step " + std::to_string((long long)n) + ": " + why + "\n").c_str());
}

// makes a step; what the code is told of it stands in its memory
bool PointRun::Step(const Use& u, const Scene& s, const Word& word, int n, double time)
{
    double x, y, nx, ny, box[4];
    Gone(s, time, x, y);
    Gone(s, s.t, nx, ny);
    SimArea(u, s, word, box);
    float f[tCount] = {};
    f[tVersion] = 1;
    f[tCols] = (float)glyphs.w;
    f[tRows] = (float)glyphs.h;
    f[tCell] = (float)glyphs.part;
    f[tX0] = (float)glyphs.x0;
    f[tY0] = (float)glyphs.y0;
    f[tWidth] = (float)s.width;
    f[tHeight] = (float)s.height;
    f[tW] = (float)(word.across / s.sx);
    f[tH] = (float)(word.down / s.sy);
    f[tDt] = every * 0.001f;
    f[tDur] = s.dur;
    for(int k = 0; k < 4; k++) f[tLeft + k] = (float)box[k];
    f[tT] = (float)time;
    f[tNow] = (float)((double)s.now - s.t + time);
    f[tBoxX] = (float)((word.left - nx + x) / s.sx);
    f[tBoxY] = (float)((word.top - ny + y) / s.sy);
    f[tGoneX] = (float)(x / s.sx);
    f[tGoneY] = (float)(y / s.sy);
    ValuesAt(u, time, s, f + tValues);
    memcpy(told, f, sizeof(f));
    return mover->Step(n);
}

void PointRun::Begin(const Use& u, const Scene& s, const Word& word)
{
    marks.clear();
    seen.clear();
    step = -1;
    mover.reset(new Mover(u.tag->Points()));
    told = mover->Cells(glyphs.w, glyphs.h);
    if(!told)
    {
        failed = 0;
        return;
    }
    memcpy(told + tCount, &glyphs.body[0], glyphs.body.size() * sizeof(float));
    memcpy(told + tCount + glyphs.body.size(), &glyphs.edge[0], glyphs.edge.size() * sizeof(float));
}

// a point as it is drawn goes to "to", and the next one's place comes back. One without light adds nothing to the picture
static inline float* AddPoint(float* to, const float* v)
{
    static_assert(kPoint == 8, "a point");
    if(!(v[2] > 0)) return to;
    const __m128 a = _mm_loadu_ps(v), b = _mm_loadu_ps(v + 4), most = _mm_set1_ps(1e6f), sign = _mm_set1_ps(-0.0f);
    // (a value that is no number is not less than anything)
    if(_mm_movemask_ps(_mm_and_ps(_mm_cmple_ps(_mm_andnot_ps(sign, a), most), _mm_cmple_ps(_mm_andnot_ps(sign, b), most))) != 15 ||
       !_mm_movemask_ps(_mm_cmpneq_ps(b, _mm_setzero_ps()))) return to;
    _mm_storeu_ps(to, a);
    _mm_storeu_ps(to + 4, b);
    return to + kPoint;
}

// A frame of a code that needs only the time. Its memory is as step 0 has left it each time, so that a frame is the same
// however it was come to
PointRun::Points PointRun::ShowFree(const Use& u, const Scene& s, const Word& word)
{
    const size_t kLast = 4; // frames at hand: the GPU and the processor may draw the same one, or a line with \shutter several
    const float time = std::max(0.0f, s.t);
    size_t k = 0;
    while(k < frames.size() && frames[k].first != time) k++;
    if(k < frames.size()) return frames[k].second;
    if(!failed) return Points();
    bool good;
    if(broken || marks.empty())
    {
        broken = true; // should memory run out on the way
        Begin(u, s, word);
        good = told && Step(u, s, word, 0);
        if(good)
        {
            marks.push_back(std::make_pair(0, Mover::State()));
            mover->Save(marks.back().second);
            broken = false;
        }
    }
    else
    {
        mover->Load(marks[0].second);
        good = true;
    }
    good = good && Step(u, s, word, 1, time);
    if(!good)
    {
        Tell(u, marks.empty() ? 0 : 1);
        failed = 0;
        return Points();
    }
    Floats1 all;
    const float* from = mover->Here();
    if(!from)
    {
        mover->Points(all);
        from = all.data();
    }
    const size_t n = mover->Count();
    const Plane lit(NewPlane(n * kPoint + 1));
    float* to = lit.get();
    for(size_t i = 0; i < n; i++) to = AddPoint(to, from + i * kPoint);
    std::shared_ptr<Floats1> shown;
    if(frames.size() == kLast)
    {
        // (the oldest one's memory, unless somebody still draws it)
        if(frames[0].second.use_count() == 1) shown.swap(frames[0].second);
        frames.erase(frames.begin());
    }
    if(!shown) shown = std::make_shared<Floats1>();
    shown->assign(lit.get(), to);
    frames.push_back(std::make_pair(time, shown));
    bytes = mover->Bytes() + (glyphs.body.size() + glyphs.edge.size()) * sizeof(float) + marks[0].second.Bytes();
    for(size_t i = 0; i < frames.size(); i++) bytes += frames[i].second->capacity() * sizeof(float);
    return shown;
}

PointRun::Points PointRun::Show(const Use& u, const Scene& s, const Word& word)
{
    if(stateless) return ShowFree(u, s, word);
    const int kLast = 8; // how many of the last steps are at hand
    const double at = std::max(0.0, std::min((double)s.t / every, (double)kMostTimes));
    const int k = std::min((int)at + 1, kMostTimes);
    const float share = (float)(at - (k - 1));
    if(k < failed && (broken || !Seen(k) || !Seen(k - 1)))
    {
        if(broken || step < 0) Begin(u, s, word);
        broken = true; // should memory run out on the way
        // Point states include the displayed points. A mark at k-1 is
        // enough, on a forward jump as well as on a rewind.
        size_t best = 0;
        if(!marks.empty() && (step > k - 1 || marks.back().first > step + 1))
        {
            for(size_t i = 1; i < marks.size(); i++)
                if(marks[i].first <= k - 1 && marks[i].first > marks[best].first) best = i;
        }
        const bool load = !marks.empty() && (step > k - 1 || marks[best].first > step + 1);
        if(load)
        {
            step = marks[best].first;
            mover->Load(marks[best].second);
        }
        // the steps at hand are those up to the one it goes on from. After a failure (below) they are later ones
        if(load || (!seen.empty() && seen.back().first != step))
        {
            seen.clear();
            seen.push_back(std::make_pair(step, Floats1()));
            mover->Points(seen.back().second);
        }
        while(step < k && step + 1 < failed)
        {
            if(!Step(u, s, word, step + 1) || !Within(step + 1))
            {
                failed = step + 1;
                Tell(u, failed);
                break;
            }
            step++;
            if(step > k - kLast)
            {
                if(seen.size() >= (size_t)kLast)
                {
                    std::rotate(seen.begin(), seen.begin() + 1, seen.end());
                    seen.back().first = step;
                }
                else seen.push_back(std::make_pair(step, Floats1()));
                mover->Points(seen.back().second);
            }
            if(step % between || (!marks.empty() && marks.back().first >= step)) continue;
            marks.push_back(std::make_pair(step, Mover::State()));
            mover->Save(marks.back().second);
            if(step == 0) between = MarkStride(s.dur, every, marks.back().second.Bytes(), 10);
            size_t all = 0;
            for(size_t i = 0; i < marks.size(); i++) all += marks[i].second.Bytes();
            if(all <= kMostMarks || marks.size() < 3) continue;
            // every second one is enough
            between *= 2;
            size_t n = 0;
            for(size_t i = 0; i < marks.size(); i++)
                if(marks[i].first % between == 0)
                {
                    if(n != i) std::swap(marks[n], marks[i]);
                    n++;
                }
            marks.resize(n);
        }
        // (a module that has failed is good again from a mark on)
        if(failed == step + 1 && !marks.empty())
        {
            mover->Load(marks[0].second);
            step = 0;
            // the steps that were seen last stay at hand, in case the frame before the failure is drawn again
            std::vector<std::pair<int, Floats1> > first(1);
            mover->Points(first[0].second);
            first[0].first = 0;
            if(!Seen(0)) seen.insert(seen.begin(), first[0]);
        }
        broken = false;
        bytes = mover->Bytes() + (glyphs.body.size() + glyphs.edge.size()) * sizeof(float);
        for(size_t i = 0; i < marks.size(); i++) bytes += marks[i].second.Bytes();
        for(size_t i = 0; i < seen.size(); i++) bytes += seen[i].second.capacity() * sizeof(float);
    }
    if(k >= failed) return Points();
    const Floats1& a = *Seen(k - 1);
    const Floats1& b = *Seen(k);
    const std::shared_ptr<Floats1> points = std::make_shared<Floats1>(std::max(a.size(), b.size()));
    float* to = points->data();
    for(size_t i = 0; i < std::max(a.size(), b.size()); i += kPoint)
    {
        const float* const p = i < a.size() && a[i + 2] > 0 ? &a[i] : NULL;
        const float* const q = i < b.size() && b[i + 2] > 0 ? &b[i] : NULL;
        if(!p && !q) continue;
        // one that comes or goes does so where it is, and grows or shrinks
        float v[kPoint];
        for(int c = 0; c < kPoint; c++)
            v[c] = !p ? c == 2 ? q[c] * share : q[c] : !q ? c == 2 ? p[c] * (1 - share) : p[c] : p[c] + (q[c] - p[c]) * share;
        to = AddPoint(to, v);
    }
    points->resize(to - points->data());
    return points;
}

// the runs that are kept, by what makes them
#ifdef _M_X64
static const size_t kMostSims = (size_t)560 << 20, kMostPointRuns = (size_t)208 << 20;
#else
static const size_t kMostSims = (size_t)112 << 20, kMostPointRuns = (size_t)48 << 20;
#endif
template<class R> class Kept
{
    SRWLOCK lock;
    std::map<vsfm::Key128, std::shared_ptr<R> > runs;
    unsigned long long clock;
    size_t most; // bytes
public:
    explicit Kept(size_t bytes) : clock(0), most(bytes) { InitializeSRWLock(&lock); }
    // a run is made outside the lock, so that one being made holds up no other; should two threads make the same, the
    // first one kept is the one used
    std::shared_ptr<R> Get(const vsfm::Key128& h, const Use& u, const Scene& s, const Word& word, const Piece* pieces, int np)
    {
        {
            Lock hold(lock);
            const typename std::map<vsfm::Key128, std::shared_ptr<R> >::iterator i = runs.find(h);
            if(i != runs.end())
            {
                i->second->used = ++clock;
                return i->second;
            }
        }
        const std::shared_ptr<R> made = std::make_shared<R>(u, s, word, pieces, np);
        Lock hold(lock);
        std::shared_ptr<R>& r = runs[h];
        if(!r) r = made;
        r->used = ++clock;
        return r;
    }
    // lets go of those that were used longest ago
    void Trim(const std::shared_ptr<R>& run)
    {
        Lock hold(lock);
        for(;;)
        {
            size_t total = 0;
            typename std::map<vsfm::Key128, std::shared_ptr<R> >::iterator oldest = runs.end();
            for(typename std::map<vsfm::Key128, std::shared_ptr<R> >::iterator i = runs.begin(); i != runs.end(); ++i)
            {
                total += i->second->Bytes();
                if(i->second != run && (oldest == runs.end() || i->second->used < oldest->second->used)) oldest = i;
            }
            if((total <= most && runs.size() <= 256) || oldest == runs.end()) break;
            runs.erase(oldest);
        }
    }
    void Forget()
    {
        Lock hold(lock);
        runs.clear();
    }
};
static Kept<SimRun> s_sims(kMostSims);
static Kept<PointRun> s_points(kMostPointRuns);
// the points runs that have failed (on too much work, or a mistake), which stay so when they are let go of
static SRWLOCK s_failedLock = SRWLOCK_INIT;
static std::map<vsfm::Key128, int> s_failed;

void Forget()
{
    s_sims.Forget();
    s_points.Forget();
    Lock hold(s_failedLock);
    s_failed.clear();
}

// the glyphs that a run starts from, and a number for all that it depends on: every part of a length that can change
// comes after that length, so that the same bytes cannot stand for two runs
static vsfm::Key128 RunOf(const Use& u, const Scene& s, const Word& word, Piece& whole, const Piece*& pieces, int& np)
{
    pieces = word.pieces;
    np = word.npieces;
    if(!pieces)
    {
        double x, y;
        Gone(s, s.t, x, y);
        const Piece all = { word.cover, word.pitch, word.w, word.h, word.x * 8 - (int)floor(x * 8 + 0.5), word.y * 8 - (int)floor(y * 8 + 0.5) };
        whole = all;
        pieces = &whole;
        np = word.cover ? 1 : 0;
    }

    vsfm::KeyedHash h;
    const vsfm::Key128 tag = u.tag->Key();
    h.Add(&tag, sizeof(tag));
    const float start = s.now - s.t;
    double nx, ny;
    Gone(s, s.t, nx, ny);
    const double nums[] = { s.sx, s.sy, (double)s.width, (double)s.height, (double)s.frameW, (double)s.frameH, start, s.dur,
                            floor((word.left - nx) * 64 + 0.5), floor((word.top - ny) * 64 + 0.5), floor(word.across * 64 + 0.5),
                            floor(word.down * 64 + 0.5), (double)s.move.moving, (double)s_plain };
    h.Add(nums, sizeof(nums));
    const int way[] = { s.move.x1, s.move.y1, s.move.x2, s.move.y2, s.move.t1, s.move.t2 };
    if(s.move.moving) h.Add(way, sizeof(way));
    if(s.move.moving && s.move.curve)
    {
        const vsfm::Key128 curve = s.move.curve->Key();
        const unsigned long long nv = s.move.curveValue.size();
        h.Add(&curve, sizeof(curve));
        h.Add(&nv, sizeof(nv));
        if(nv) h.Add(&s.move.curveValue[0], nv * sizeof(float));
    }
    const unsigned long long nc = u.changes.size();
    h.Add(&nc, sizeof(nc));
    for(size_t i = 0; i < u.changes.size(); i++)
    {
        const Change& c = u.changes[i];
        const double q[] = { c.anim ? 1.0 : 0.0, (double)c.t1, (double)c.t2, c.accel, c.curve ? 1.0 : 0.0,
                             (double)c.curveValue.size(), (double)c.to.size() };
        h.Add(q, sizeof(q));
        if(c.curve)
        {
            const vsfm::Key128 curve = c.curve->Key();
            h.Add(&curve, sizeof(curve));
        }
        if(!c.curveValue.empty()) h.Add(&c.curveValue[0], c.curveValue.size() * sizeof(float));
        for(size_t k = 0; k < c.to.size(); k++) h.Add(&c.to[k], sizeof(c.to[k]));
    }
    if(u.tag->Asks() && s.facts)
    {
        const bool edge = (u.tag->Asks() & Tag::kEdge) != 0;
        const int own = word.whole || !word.look ? -1 : word.look->part;
        const int q[] = { s.facts->line, own, (int)s.facts->parts.size() };
        h.Add(q, sizeof(q));
        for(const Facts::Part& p : s.facts->parts)
        {
            const double a[] = { (double)p.start, (double)p.end, (double)p.type, edge ? floor((p.left - word.left) * 64 + 0.5) : 0,
                                 edge ? floor((p.right - word.left) * 64 + 0.5) : 0 };
            h.Add(a, sizeof(a));
        }
    }
    h.Add(&np, sizeof(np));
    for(int k = 0; k < np; k++)
    {
        const Piece& p = pieces[k];
        const int q[] = { p.x8, p.y8, p.w, p.h };
        h.Add(q, sizeof(q));
        for(int y = 0; y < p.h; y++) h.Add(p.cover + p.pitch * y, (size_t)p.w * 2);
    }
    return h.Done();
}

static void ShowSims(const Use& u, const Scene& s, const Word& word, const int* shown, Plane* stores, Picture* pics)
{
    Piece whole;
    const Piece* pieces;
    int np;
    const vsfm::Key128 h = RunOf(u, s, word, whole, pieces, np);
    const std::shared_ptr<SimRun> run = s_sims.Get(h, u, s, word, pieces, np);
    {
        Lock hold(run->lock);
        run->Show(u, s, word, shown, stores, pics);
    }
    s_sims.Trim(run);
}

static PointRun::Points ShowPoints(const Use& u, const Scene& s, const Word& word)
{
    Piece whole;
    const Piece* pieces;
    int np;
    const vsfm::Key128 h = RunOf(u, s, word, whole, pieces, np);
    const std::shared_ptr<PointRun> run = s_points.Get(h, u, s, word, pieces, np);
    bool known;
    {
        Lock hold(s_failedLock);
        known = s_failed.count(h) > 0;
    }
    PointRun::Points points;
    int failed;
    {
        Lock hold(run->lock);
        if(known) run->Off();
        points = run->Show(u, s, word);
        failed = run->Failed();
    }
    if(failed <= kMostTimes && !known)
    {
        Lock hold(s_failedLock);
        if(s_failed.size() >= 65536) s_failed.clear();
        s_failed[h] = failed;
    }
    s_points.Trim(run);
    return points;
}

// The points of a tag for one drawing. Its code is asked for them once, also where the GPU and the processor both draw them
class Flock
{
    PointRun::Points points;
    bool asked = false;
public:
    const std::vector<float>* Get(const Use& u, const Scene& s, const Word& word)
    {
        if(!asked) points = ShowPoints(u, s, word);
        asked = true;
        return points.get();
    }
    // about how many operations it takes to draw them on a picture of so many pixels
    double Work(const Use& u, const Scene& s, const Word& word, double pixels)
    {
        size_t i = 0;
        while(i < u.tag->passes.size() && !u.tag->passes[i].points) i++;
        if(i == u.tag->passes.size() || !Get(u, s, word)) return 0;
        const double part = u.tag->passes[i].part, across = 2 * s.sx / part, down = 2 * s.sy / part;
        double all = 0;
        for(size_t k = 0; k < points->size(); k += kPoint)
        {
            const double r = (*points)[k + 2];
            all += std::min(std::max(r * across, 3.0) * std::max(r * down, 3.0), pixels / (part * part));
        }
        return 20 * all; // (a dot at a pixel)
    }
};


// ---- drawing
// what a tag's formulas are given and read for a word: the values, the glyphs, the frame and the passes, which are made here
class Made
{
public:
    Made(const Use& u, const Scene& s, const Word& word, Flock& flock, const int area[4], int marginX, int marginY, bool layer = false
#ifdef MADE_NATIVE_GRID
         , vsfm::gpu::FormulaBatch* gpu = nullptr, unsigned mask = 15 // which of the last results are wanted
#endif
         );
    // the formulas that make the picture, made ready; NULL: nothing is drawn
    const Program* last;
    float ix, iy;       // a pixel in script pixels
    float boxX, boxY;   // the word's box
    const Picture* Pics() const { return &pics[0]; }
    const float* Still() const { return still->get(); } // the numbers that hold for the whole picture
#ifdef VMOD_WEB_GRID
    std::unique_ptr<WebGrid> pending;
    void Materialize(const Use& u, const Scene& s, const Word& word, const int area[4]);
#endif

private:
#ifdef VMOD_WEB_GRID
    int defer = -1, deferredChannels = 0;
#endif
    float given[gCount];
    std::vector<Picture> pics;
    Plane glyphs[2], far_, stores[kMostPasses];
    std::unique_ptr<Memory> still;
#ifdef MADE_NATIVE_GRID
public:
    long long apart = 0; // ticks of the clock for what the processor does in any case: letters, sims, the particles' program
private:
    vsfm::gpu::FormulaBatch* gpu = nullptr;
    long long drawn = 0; // ... and for the dots, which the GPU can draw
#endif
    void Glyphs(int q, const Scene& s, const Word& word);
    void Distances(const Scene& s, const Word& word, const int area[4]);
    void Make(int i, const Use& u, const Scene& s, const int area[4], int marginX, int marginY, int wanted);
    bool Dots(int i, const Use& u, const Scene& s, const Word& word, Flock& flock, const int area[4], int marginX, int marginY, int wanted);
};

Made::Made(const Use& u, const Scene& s, const Word& word, Flock& flock, const int area[4], int marginX, int marginY, bool layer
#ifdef MADE_NATIVE_GRID
           , vsfm::gpu::FormulaBatch* batch, unsigned mask
#endif
           )
    : last(NULL), pics(kPictures)
{
    const Program* const end = u.tag ? u.tag->Code(u.tag->passes.size()) : NULL;
    if(!end || !(s.sx > 0) || !(s.sy > 0)) return;
    const int n = (int)u.tag->passes.size();
    ix = (float)(1 / s.sx);
    iy = (float)(1 / s.sy);
    boxX = (float)(word.left / s.sx);
    boxY = (float)(word.top / s.sy);
    memset(given, 0, sizeof(given));
    given[gW] = (float)(word.across / s.sx);
    given[gH] = (float)(word.down / s.sy);
    given[gPx] = iy;
    given[gT] = s.t;
    given[gNow] = s.now;
    given[gDur] = s.dur;
    given[gWidth] = (float)s.width;
    given[gHeight] = (float)s.height;
    GiveLetters(given, s, word);
    GiveLine(given, s, word, s.t, boxX);

    // what is read by the last formulas and by the passes that lead to them; a pass that comes later is still empty
    int wanted[kPictures];
    for(int q = 0; q < kPictures; q++) wanted[q] = q < pPasses + n || q == pSdf ? end->Channels(q) : 0;
    for(int i = n - 1; i >= 0; i--)
    {
        if(!wanted[pPasses + i] || u.tag->passes[i].sim || u.tag->passes[i].points) continue;
        const Program* const p = u.tag->Code(i);
        for(int q = 0; q < pPasses + i; q++) wanted[q] |= p->Channels(q);
        wanted[pSdf] |= p->Channels(pSdf);
    }
#ifdef MADE_NATIVE_GRID
    if(batch)
    {
        gpu = batch;
        for(int i = 0; i < n; i++)
            if(wanted[pPasses + i] && !u.tag->passes[i].sim && !u.tag->passes[i].points) gpu->Need(*u.tag->Code(i), wanted[pPasses + i]);
        gpu->Need(*end, mask);
        if(!gpu->Go()) return;
    }
    LARGE_INTEGER began, ready;
    QueryPerformanceCounter(&began);
#endif
    for(int q = 0; q < 2; q++)
        if(wanted[q] && word.cover && (double)(word.w + 2) * (word.h + 2) <= kMostGlyphs) Glyphs(q, s, word);
    if(wanted[pSdf]) Distances(s, word, area);
    if(wanted[pVideo] && s.video && s.videoW > 0 && s.videoH > 0)
    {
        Picture& p = pics[pVideo];
        p.frame = s.video;
        p.pitch = s.videoPitch;
        p.hiX = s.videoW - 1;
        p.hiY = s.videoH - 1;
        p.x0 = 0.5f * ix;
        p.y0 = 0.5f * iy;
        p.sx = (float)s.sx;
        p.sy = (float)s.sy;
    }
    bool sims = false;
    for(int i = 0; i < n; i++) sims = sims || (u.tag->passes[i].sim && wanted[pPasses + i]);
    if(sims) ShowSims(u, s, word, wanted, stores, &pics[0]);
    for(int i = 0; i < n; i++)
        if(wanted[pPasses + i] && u.tag->passes[i].points && !Dots(i, u, s, word, flock, area, marginX, marginY, wanted[pPasses + i])) return;
#ifdef VMOD_WEB_GRID
    // Only the final formula may see an unmaterialized plane. Grid() rules
    // out reads in Start(), and WebArea uses just the picture geometry.
    if(layer && n && u.tag->on != Tag::Shape && u.tag->samples == 1 &&
       !end->gridCode.empty() && end->Uses(pPasses + n - 1))
        defer = n - 1;
#else
    (void)layer;
#endif
#ifdef MADE_NATIVE_GRID
    QueryPerformanceCounter(&ready);
    apart = ready.QuadPart - began.QuadPart - drawn;
    if(gpu) gpu->Skip(apart);
#endif
    for(int i = 0; i < n; i++)
        if(wanted[pPasses + i] && !u.tag->passes[i].sim && !u.tag->passes[i].points)
            Make(i, u, s, area, marginX, marginY, wanted[pPasses + i]);
    still.reset(new Memory(end->Cells() * 8));
    Floats rules;
    end->Start(still->get(), given, u.value, &pics[0]);
    last = end;
}

Scene Scene::Over(const unsigned int& colour) const
{
    Scene s = *this;
    s.video = &colour;
    s.videoPitch = 0;
    s.videoW = s.videoH = 1;
    return s;
}

// how far every place is from the letters, script pixels: as far as the tag draws, and on from there with the last value
void Made::Distances(const Scene& s, const Word& word, const int area[4])
{
    Picture& p = pics[pSdf];
    static const float nothing = 10000; // without a letter anywhere
    p.plane[0] = &nothing;
    // (a pixel around the word at least, so that its edge is in it)
    const int x0 = std::min(area[0], word.x) - 1, y0 = std::min(area[1], word.y) - 1;
    const int w = std::max(area[2], word.x + word.w) + 1 - x0, h = std::max(area[3], word.y + word.h) + 1 - y0;
    if(!word.cover || w <= 0 || h <= 0 || (double)w * h > kMostPixels) return;
    far_.reset(NewPlane((size_t)w * h));
    if(!DistanceField::Make(word.cover, word.pitch, 2, word.w, word.h, word.x - x0, word.y - y0, w, h, ix, iy, far_.get())) return;
    p.plane[0] = far_.get();
    p.pitch = w;
    p.hiX = w - 1;
    p.hiY = h - 1;
    p.x0 = (float)((x0 + 0.5) / s.sx);
    p.y0 = (float)((y0 + 0.5) / s.sy);
    p.sx = (float)s.sx;
    p.sy = (float)s.sy;
}

// the glyphs, with a pixel of nothing around them
void Made::Glyphs(int q, const Scene& s, const Word& word)
{
    const ptrdiff_t gp = word.w + 2;
    glyphs[q].reset(NewPlane((size_t)gp * (word.h + 2)));
    float* const g = glyphs[q].get();
    ParallelRows(word.h + 2, word.w, [&](int r0, int r1)
    {
        for(int r = r0; r < r1; r++)
        {
            float* const d = g + (size_t)gp * r;
            if(r == 0 || r > word.h)
            {
                memset(d, 0, gp * sizeof(float));
                continue;
            }
            const unsigned char* const c = word.cover + word.pitch * (r - 1);
            d[0] = d[gp - 1] = 0;
            if(q == 0) for(int k = 0; k < word.w; k++) d[k + 1] = c[k * 2] * (1.0f / 255);
            else for(int k = 0; k < word.w; k++) d[k + 1] = std::max(c[k * 2], c[k * 2 + 1]) * (1.0f / 255);
        }
    }, 16, 65536);
    Picture& p = pics[q == 0 ? pBody : pEdge];
    p.plane[0] = g + gp + 1;
    p.pitch = gp;
    p.loX = p.loY = -1;
    p.hiX = word.w;
    p.hiY = word.h;
    p.x0 = (float)((word.x + 0.5) / s.sx);
    p.y0 = (float)((word.y + 0.5) / s.sy);
    p.sx = (float)s.sx;
    p.sy = (float)s.sy;
#ifdef VMOD_WEB_GRID
    p.content[2] = word.w;
    p.content[3] = word.h;
#endif
}

// a pass: over the area, but no further beyond the frame than the margins; its pixels are counted from the area's corner,
// so that they go along with a word that moves
void Made::Make(int i, const Use& u, const Scene& s, const int area[4], int marginX, int marginY, int wanted)
{
    const Program* const p = u.tag->Code(i);
    double part = u.tag->passes[i].part, c0, c1, r0, r1;
    for(;; part *= 2)
    {
        c0 = marginX < 0 ? 0 : floor(std::max(0.0, -(double)marginX - area[0]) / part);
        r0 = marginY < 0 ? 0 : floor(std::max(0.0, -(double)marginY - area[1]) / part);
        c1 = ceil((marginX < 0 ? (double)area[2] - area[0] : std::min((double)area[2], (double)s.frameW + marginX) - area[0]) / part);
        r1 = ceil((marginY < 0 ? (double)area[3] - area[1] : std::min((double)area[3], (double)s.frameH + marginY) - area[1]) / part);
        if(c1 <= c0 || r1 <= r0) return;
        if((c1 - c0) * (r1 - r0) <= kMostPixels) break;
    }
    const int w = (int)(c1 - c0), h = (int)(r1 - r0);
#ifdef VMOD_WEB_GRID
    // A pass that only selects channels of an existing grid can borrow
    // its planes, provided every row and SIMD run is an exact ReadAlong.
    const auto alias = [&]()
    {
        const auto& code = p->gridCode;
        if(code.empty() || (p->zeroMask & wanted) != (unsigned)wanted) return false;
        const Picture* source = nullptr;
        const float* selected[4] = {};
        for(int c = 0; c < 4; ++c)
        {
            if(!(wanted & (1 << c))) continue;
            const int* node = code.data() + 5 + 5 * code[c];
            if(node[0] != oRead || !node[3]) return false;
            const Picture& pic = pics[node[4] / 4];
            if(!pic.plane[0] || pic.frame || (source && source != &pic)) return false;
            source = &pic;
            selected[c] = pic.plane[node[4] & 3] ? pic.plane[node[4] & 3] : pic.plane[0];
        }
        if(!source || source->loX != -1 || source->loY != -1 ||
           (source->gridW ? source->gridW : source->hiX) != w ||
           (source->gridH ? source->gridH : source->hiY) != h ||
           source->sx != (float)(s.sx / part) || source->sy != (float)(s.sy / part) ||
           source->x0 != (float)((area[0] + (c0 + .5) * part) / s.sx) ||
           source->y0 != (float)((area[1] + (r0 + .5) * part) / s.sy)) return false;
        const auto exact = [](float u, int k) {
            const float near_ = 1.0f / 1024;
            return std::abs(u) < 1e6f && (int)(u + near_ + 1048576) - 1048576 == k && u - k < near_;
        };
        for(int a = 0; a < w; a += kRun)
        {
            const float x = (float)((area[0] + (c0 + a + .5) * part) / s.sx);
            const float step = ((x + 7 * (float)(part / s.sx)) - x) * source->sx * (1.0f / 7);
            if(!(step > .998f && step < 1.002f) || !exact((x - source->x0) * source->sx, a)) return false;
        }
        for(int r = 0; r < h; ++r)
        {
            const float y = (float)((area[1] + (r0 + r + .5) * part) / s.sy);
            if(!exact((y - source->y0) * source->sy, r)) return false;
        }
        Picture& q = pics[pPasses + i];
        q = *source;
        const float* some = nullptr;
        for(const float* plane : selected) if(plane) some = plane;
        for(int c = 0; c < 4; ++c) q.plane[c] = selected[c] ? selected[c] : some;
        return true;
    };
    if(alias()) return;
#endif
    const size_t pitch = (size_t)w + 2, size = pitch * (h + 2);
    int planes = 0;
    for(int c = 0; c < 4; c++) planes += wanted >> c & 1;
    Plane store(NewPlane(size * planes));
    float* to[4] = {};
    for(int c = 0, k = 0; c < 4; c++)
        if(wanted >> c & 1) to[c] = store.get() + size * k++;

    Memory whole(p->Cells() * 8);
    {
        Floats rules;
        float own[gCount];
        memcpy(own, given, sizeof(own));
        own[gPx] = (float)(part / s.sy);
        p->Start(whole.get(), own, u.value, &pics[0]);
    }
    const float* const from = whole.get();
#ifdef MADE_NATIVE_GRID
    if(gpu)
    {
        float* out[4] = {};
        for(int c = 0; c < 4; ++c) if(to[c]) out[c] = to[c] + pitch + 1;
        gpu->Add(*p, from, pics.data(), w, h, (float)(part / s.sx), boxX, boxY,
            [&](int k) { return (float)((area[0] + (c0 + k + .5) * part) / s.sx); },
            [&](int r) { return (float)((area[1] + (r0 + r + .5) * part) / s.sy); }, out);
    }
    else
#endif
#ifdef VMOD_WEB_GRID
    const auto onGrid = [&]()
    {
        if(p->gridCode.empty() || !vmod::webGridAvailable((uint64_t)w * h * p->Operations())) return false;
        WebGrid grid;
        float* out[4] = {};
        for(int c = 0; c < 4; ++c) if(to[c]) out[c] = to[c] + pitch + 1;
        grid.Add(*p, from, pics.data(), w, h, (float)(part / s.sx), boxX, boxY,
            [&](int k) { return (float)((area[0] + (c0 + k + .5) * part) / s.sx); },
            [&](int r) { return (float)((area[1] + (r0 + r + .5) * part) / s.sy); }, out);
        if(i == defer)
        {
            deferredChannels = wanted;
            pending.reset(new WebGrid(std::move(grid)));
            return true;
        }
        for(int c = 0; c < 4; ++c) if(to[c]) grid.Copy(out[c], pitch, size, to[c]);
        return grid.Run();
    };
    if(!onGrid())
#endif
    ParallelRows(h + 2, w, [&](int a0, int a1)
    {
        Floats rules;
        Memory m(p->Cells() * 8);
        memcpy(m.get(), from, p->Cells() * 8 * sizeof(float));
        for(int a = a0; a < a1; a++)
        {
            for(int c = 0; c < 4; c++)
                if(to[c])
                {
                    float* const d = to[c] + pitch * a;
                    d[0] = d[pitch - 1] = 0;
                    if(a == 0 || a > h) memset(d, 0, pitch * sizeof(float));
                }
            if(a == 0 || a > h) continue;
            const float y = (float)((area[1] + (r0 + a - 0.5) * part) / s.sy);
            for(int k = 0; k < w; k += kRun)
            {
                float* out[4];
                for(int c = 0; c < 4; c++) out[c] = to[c] ? to[c] + pitch * a + 1 + k : NULL;
                p->Run(m.get(), &pics[0], (float)((area[0] + (c0 + k + 0.5) * part) / s.sx), (float)(part / s.sx), y, boxX, boxY,
                       std::min(kRun, w - k), NULL, out);
            }
        }
    }, 4, 2048);

    Picture& q = pics[pPasses + i];
    float* some = NULL;
    for(int c = 0; c < 4; c++) if(to[c]) some = to[c];
    for(int c = 0; c < 4; c++) q.plane[c] = (to[c] ? to[c] : some) + pitch + 1;
    q.pitch = pitch;
    q.loX = q.loY = -1;
    q.hiX = w;
    q.hiY = h;
    q.x0 = (float)((area[0] + (c0 + 0.5) * part) / s.sx);
    q.y0 = (float)((area[1] + (r0 + 0.5) * part) / s.sy);
    q.sx = (float)(s.sx / part);
    q.sy = (float)(s.sy / part);
#ifdef VMOD_WEB_GRID
    const WebArea bounds(*p, pics.data(), wanted, w, h, (float)(part / s.sx),
        [&](int k) { return (float)((area[0] + (c0 + k + .5) * part) / s.sx); },
        [&](int r) { return (float)((area[1] + (r0 + r + .5) * part) / s.sy); });
    q.content[0] = bounds.left;
    q.content[1] = bounds.top;
    q.content[2] = bounds.right;
    q.content[3] = bounds.bottom;
#endif
    stores[i].swap(store);
}

#ifdef VMOD_WEB_GRID
void Made::Materialize(const Use& u, const Scene& s, const Word& word, const int area[4])
{
    // A rejected batch has not written to the target. Retry just the
    // ordinary pass, without advancing a simulation or its point state.
    const int i = defer;
    defer = -1;
    pending.reset();
    pics[pPasses + i] = Picture();
    stores[i].reset();
    Make(i, u, s, area, word.x - area[0], word.y - area[1], deferredChannels);
}
#endif

// the picture of the tag's points, over the same area as a pass's. A point is a soft dot, (1 - d * d)^2 with d = 1 at its
// radius, times its values; dots add up. One that is smaller than the pixels is drawn wider and as much fainter
bool Made::Dots(int i, const Use& u, const Scene& s, const Word& word, Flock& flock, const int area[4], int marginX, int marginY, int wanted)
{
    const std::vector<float>* const all = flock.Get(u, s, word);
    if(!all) return false;
    const std::vector<float>& points = *all;
#ifdef MADE_NATIVE_GRID
    struct Clock
    {
        long long& to;
        LARGE_INTEGER from;
        explicit Clock(long long& t) : to(t) { QueryPerformanceCounter(&from); }
        ~Clock() { LARGE_INTEGER now; QueryPerformanceCounter(&now); to += now.QuadPart - from.QuadPart; }
    } clock(drawn);
    // (a number that holds for all pixels is worked out here, so what it reads has to be here)
    bool there = gpu && gpu->Open();
    for(size_t k = 0; there && k <= u.tag->passes.size(); k++)
    {
        const Program* const p = u.tag->Code(k);
        there = !p || !(p->gridStill >> (pPasses + i) & 1);
    }
    // (16 bits for a column or a row)
    there = there && area[2] - area[0] <= 65535 && area[3] - area[1] <= 65535;
#endif
    const float kLeast = 1.5f;
    struct Dot { float x, y, ix, iy, amount; int x0, x1, y0, y1; };
    const size_t n = points.size() / kPoint;
    std::vector<Dot> dots;
#ifdef MADE_NATIVE_GRID
    std::vector<vsfm::gpu::formulas::Dot>* const list = there ? &gpu->DotList(n) : NULL;
    if(!there)
#endif
    dots.reserve(n);
#ifdef VMOD_WEB_GRID
    if(!n) return true;
#endif
    double part = u.tag->passes[i].part, c0, c1, r0, r1, work;
    for(;; part *= 2)
    {
        c0 = marginX < 0 ? 0 : floor(std::max(0.0, -(double)marginX - area[0]) / part);
        r0 = marginY < 0 ? 0 : floor(std::max(0.0, -(double)marginY - area[1]) / part);
        c1 = ceil((marginX < 0 ? (double)area[2] - area[0] : std::min((double)area[2], (double)s.frameW + marginX) - area[0]) / part);
        r1 = ceil((marginY < 0 ? (double)area[3] - area[1] : std::min((double)area[3], (double)s.frameH + marginY) - area[1]) / part);
        if(c1 <= c0 || r1 <= r0) return true;
        if((c1 - c0) * (r1 - r0) > kMostPixels) continue;
        work = 0;
        dots.clear();
#ifdef MADE_NATIVE_GRID
        if(there) list->clear();
#endif
        for(size_t k = 0; k < n; k++)
        {
            const float* const p = &points[k * kPoint];
            const double x = (p[0] * s.sx - area[0]) / part - c0 - 0.5, y = (p[1] * s.sy - area[1]) / part - r0 - 0.5;
            const double rx = p[2] * s.sx / part, ry = p[2] * s.sy / part, wx = std::max(rx, (double)kLeast), wy = std::max(ry, (double)kLeast);
            const double x0 = std::max(0.0, ceil(x - wx)), x1 = std::min(c1 - c0 - 1, floor(x + wx));
            const double y0 = std::max(0.0, ceil(y - wy)), y1 = std::min(r1 - r0 - 1, floor(y + wy));
            const bool in = x1 >= x0 && y1 >= y0;
            if(in) work += (x1 - x0 + 4) * (y1 - y0 + 1);
            Dot d = { (float)x, (float)y, (float)(1 / wx), (float)(1 / wy), (float)(rx / wx * (ry / wy)), 0, 0, 0, -1 };
            if(in)
            {
                d.x0 = (int)x0;
                d.x1 = (int)x1;
                d.y0 = (int)y0;
                d.y1 = (int)y1;
            }
#ifdef MADE_NATIVE_GRID
            if(there)
            {
                if(!in) continue;
                // the processor does the last pixels of a row by fours, as long as there are four
                const int w = (int)(c1 - c0), last = (d.x1 - d.x0) / 4 + 1 <= (w - d.x0) / 4 ? d.x0 + (d.x1 - d.x0) / 4 * 4 + 3 : d.x1;
                const vsfm::gpu::formulas::Dot o = { (unsigned)(d.x0 | last << 16), (unsigned)(d.y0 | d.y1 << 16), d.x, d.y, d.ix, d.iy, d.amount, 0,
                                                     { p[4], p[5], p[6], p[7] } };
                list->push_back(o);
                continue;
            }
#endif
            dots.push_back(d);
        }
        if(work <= kMostDots || part >= 4096) break;
    }
    const int w = (int)(c1 - c0), h = (int)(r1 - r0);
    int ox = 0, oy = 0, width = w, height = h;
#ifdef VMOD_WEB_GRID
    if(work == 0) return true;
    ox = w;
    oy = h;
    int right = 0, bottom = 0;
    for(const Dot& d : dots) if(d.y1 >= 0)
    {
        ox = std::min(ox, d.x0);
        oy = std::min(oy, d.y0);
        // The last SIMD store of a dot may touch three extra columns.
        right = std::max(right, std::min(w, d.x1 + 4));
        bottom = std::max(bottom, d.y1 + 1);
    }
    width = right - ox;
    height = bottom - oy;
#endif
    const size_t pitch = (size_t)width + 2, size = pitch * (height + 2);
    int planes = 0;
    for(int c = 0; c < 4; c++) planes += wanted >> c & 1;
    Plane store(NewPlane(size * planes));
    float* to[4] = {};
    int from[4] = {}, many = 0;
    for(int c = 0; c < 4; c++)
        if(wanted >> c & 1)
        {
            to[many] = store.get() + size * many;
            from[many++] = 4 + c;
        }
#ifdef MADE_NATIVE_GRID
    if(there)
    {
        // (its memory here stays untouched: the planes on the device are known by its place)
        const float* out[4] = {};
        for(int k = 0; k < many; k++) out[from[k] - 4] = to[k] + pitch + 1;
        gpu->Dots(w, h, out);
    }
    if(!there)
#endif
    {
    ParallelRows(height + 2, width + 1 + (int)std::min(1e6, work / (height + 2)), [&](int a0, int a1)
    {
        Floats rules;
        for(int c = 0; c < many; c++) memset(to[c] + pitch * a0, 0, pitch * (a1 - a0) * sizeof(float));
        const __m128 none = _mm_setzero_ps(), four = _mm_set1_ps(4);
        // so many rows at a time that they stay in the cache
        const int band = std::max(8, (int)std::min((size_t)(a1 - a0), ((size_t)384 << 10) / (pitch * std::max(1, planes) * sizeof(float)) + 1));
        for(int b0 = a0; b0 < a1; b0 += band)
        {
            const int first = oy + b0 - 1, last = oy + std::min(a1, b0 + band) - 2;
            for(size_t k = 0; k < dots.size(); k++)
            {
                const Dot& d = dots[k];
                if(d.y1 < first || d.y0 > last) continue;
                // (the planes that the dot has light in)
                const float* const v = &points[k * kPoint];
                float value[4];
                float* plane[4];
                int lit = 0;
                for(int c = 0; c < many; c++)
                    if(v[from[c]] != 0)
                    {
                        value[lit] = v[from[c]];
                        plane[lit++] = to[c];
                    }
                if(!lit) continue;
                const __m128 left = _mm_set1_ps(d.x), ix = _mm_set1_ps(d.ix), amount = _mm_set1_ps(d.amount);
                for(int r = std::max(d.y0, first), e = std::min(d.y1, last); r <= e; r++)
                {
                    const float dy = (r - d.y) * d.iy, rest = 1 - dy * dy;
                    if(!(rest > 0)) continue;
                    // the part of the row that lies in the circle; a pixel more on both sides, for what rounding does
                    const float half = sqrtf(rest) / d.ix + 1;
                    const int begin = std::max(d.x0, (int)(d.x - half)), end = std::min(d.x1, (int)(d.x + half) + 1);
                    // (a row's last few pixels are done with the ones beside them; there is room, and those get nothing)
                    int q = d.x0 + (begin - d.x0) / 4 * 4;
                    __m128 at = _mm_add_ps(_mm_set1_ps((float)q), _mm_setr_ps(0, 1, 2, 3));
                    const __m128 top = _mm_set1_ps(rest);
                    const size_t row = pitch * (r - oy + 1) + 1;
                    for(; q + 3 < w && q <= end; q += 4)
                    {
                        const __m128 x = _mm_mul_ps(_mm_sub_ps(at, left), ix);
                        __m128 g = _mm_max_ps(_mm_sub_ps(top, _mm_mul_ps(x, x)), none);
                        g = _mm_mul_ps(_mm_mul_ps(g, g), amount);
                        for(int c = 0; c < lit; c++)
                        {
                            float* const t = plane[c] + row + (q - ox);
                            _mm_storeu_ps(t, _mm_add_ps(_mm_loadu_ps(t), _mm_mul_ps(g, _mm_set1_ps(value[c]))));
                        }
                        at = _mm_add_ps(at, four);
                    }
                    for(; q <= end; q++)
                    {
                        const float x = (q - d.x) * d.ix;
                        float g = std::max(rest - x * x, 0.0f);
                        g = g * g * d.amount;
                        for(int c = 0; c < lit; c++) plane[c][row + (q - ox)] += g * value[c];
                    }
                }
            }
        }
    }, 16, 65536);

    }
    Picture& q = pics[pPasses + i];
    for(int c = 0, k = 0; c < 4; c++) q.plane[c] = (wanted >> c & 1 ? to[k++] : to[0]) + pitch + 1;
    q.pitch = pitch;
    q.loX = q.loY = -1;
    q.hiX = width;
    q.hiY = height;
#ifdef VMOD_WEB_GRID
    q.originX = ox;
    q.originY = oy;
    q.gridW = w;
    q.gridH = h;
    q.content[2] = width;
    q.content[3] = height;
#endif
    q.x0 = (float)((area[0] + (c0 + 0.5) * part) / s.sx);
    q.y0 = (float)((area[1] + (r0 + 0.5) * part) / s.sy);
    q.sx = (float)(s.sx / part);
    q.sy = (float)(s.sy / part);
    stores[i].swap(store);
    return true;
}

void LayerArea(const Use& u, const Scene& s, const Word& word, int box[4])
{
    if(u.tag && u.tag->native) return u.tag->native->Area(u, s, word, box);
    const float reach = u.tag ? u.tag->Reach(u.value) : 0;
    const int rx = (int)ceil(reach * s.sx), ry = (int)ceil(reach * s.sy);
    box[0] = word.x - rx;
    box[1] = word.y - ry;
    box[2] = word.x + word.w + rx;
    box[3] = word.y + word.h + ry;
    if(!u.tag || !u.tag->Sims()) return;
    // where a sim was before its word moved on
    double a[4];
    SimArea(u, s, word, a);
    if(!(a[2] > a[0]) || !(a[3] > a[1])) return;
    box[0] = std::min(box[0], (int)floor(a[0] * s.sx));
    box[1] = std::min(box[1], (int)floor(a[1] * s.sy));
    box[2] = std::max(box[2], (int)ceil(a[2] * s.sx));
    box[3] = std::max(box[3], (int)ceil(a[3] * s.sy));
}

// where the samples of a pixel lie, 16ths of it from its middle: the places that graphics cards take for theirs
static const signed char* SamplePlaces(int samples)
{
    static const signed char four[] = { -2, -6, 6, -2, -6, 2, 2, 6 };
    static const signed char eight[] = { 1, -3, -1, 3, 5, 1, -3, -5, -5, 5, -7, -1, 3, 7, 7, -7 };
    static const signed char sixteen[] = { 1, 1, -1, -3, -3, 2, 4, -1, -5, -2, 2, 5, 5, 3, 3, -5,
                                           -2, 6, 0, -7, -4, -6, -6, 4, -8, 0, 7, -4, 6, 7, -7, -8 };
    return samples == 4 ? four : samples == 8 ? eight : sixteen;
}

// the last formulas for n pixels of a row from (x, y) of the frame on. Asked at several places in each pixel they give
// the mean of the answers: of the opacities, and of the colours by how much each covers
static void Ask(const Tag& tag, const Made& made, float* m, const Scene& s, int x, int y, int n, const float* const in[4],
                float* const out[4])
{
    if(tag.samples == 1)
    {
        made.last->Run(m, made.Pics(), (float)((x + 0.5) / s.sx), made.ix, (float)((y + 0.5) / s.sy), made.boxX, made.boxY, n, in, out);
        return;
    }
    const signed char* const at = SamplePlaces(tag.samples);
    const __m128 none = _mm_setzero_ps(), one = _mm_set1_ps(1);
    __declspec(align(32)) float got[4][kRun], sum[4][kRun], cover[kRun];
    float* const po[4] = { got[0], got[1], got[2], got[3] };
    memset(sum, 0, sizeof(sum));
    memset(cover, 0, sizeof(cover));
    for(int k = 0; k < tag.samples; k++)
    {
        made.last->Run(m, made.Pics(), (float)((x + 0.5 + at[2 * k] / 16.0) / s.sx), made.ix,
                       (float)((y + 0.5 + at[2 * k + 1] / 16.0) / s.sy), made.boxX, made.boxY, n, in, po);
        for(int q = n; q & 3; q++) for(int c = 0; c < 4; c++) got[c][q] = 0;
        for(int q = 0; q < n; q += 4)
        {
            const __m128 a = _mm_min_ps(_mm_max_ps(_mm_load_ps(got[3] + q), none), one);
            _mm_store_ps(cover + q, _mm_add_ps(_mm_load_ps(cover + q), a));
            for(int c = 0; c < 3; c++)
            {
                const __m128 v = _mm_min_ps(_mm_max_ps(_mm_load_ps(got[c] + q), none), one);
                _mm_store_ps(sum[c] + q, _mm_add_ps(_mm_load_ps(sum[c] + q), _mm_mul_ps(v, a)));
            }
        }
    }
    for(int q = 0; q < n; q++)
    {
        const float by = cover[q] > 0 ? 1 / cover[q] : 0;
        for(int c = 0; c < 3; c++) out[c][q] = sum[c][q] * by;
        out[3][q] = cover[q] / tag.samples;
    }
}

#ifdef MADE_NATIVE_GRID
// ---- the same on the GPU
// the last formulas of a layer. under: the picture that they go onto there; NULL: they come back as they are. Its pixels
// are left with the batch where the processor is to draw them as well
static bool LayerThere(vsfm::gpu::FormulaBatch& gpu, const Use& u, const Scene& s, const Word& word, Flock& flock, const int area[4],
                       int x, int y, int w, int h, Rows& to, const Under* under)
{
    const unsigned mask = u.tag->on == Tag::Shape ? 1 : 15;
    const Made made(u, s, word, flock, area, word.x - area[0], word.y - area[1], false, &gpu, mask);
    if(!made.last) return false;
    const int samples = u.tag->samples;
    const signed char* const at = samples > 1 ? SamplePlaces(samples) : nullptr;
    const auto column = [&](int a, int k) { return (float)((x + a + 0.5 + (at ? at[2 * k] / 16.0 : 0)) / s.sx); };
    const auto row = [&](int r, int k) { return (float)((y + r + 0.5 + (at ? at[2 * k + 1] / 16.0 : 0)) / s.sy); };
    if(under) gpu.Last(*made.last, *under, made.Still(), made.Pics(), w, h, made.ix, made.boxX, made.boxY, samples, column, row);
    else gpu.Last(*made.last, mask, made.Still(), made.Pics(), w, h, made.ix, made.boxX, made.boxY, samples, column, row);
    if(!gpu.Run()) return false;
    ParallelRows(h, w, [&](int r0, int r1)
    {
        for(int r = r0; r < r1; r++)
        {
            const size_t row = (size_t)w * r;
            if(under) memcpy(to.Row(x, y + r), gpu.Result(0) + row, (size_t)w * 4);
            else for(int a = 0; a < w; a += kRun)
            {
                static const float none[kRun] = {};
                const float* c[4];
                for(int k = 0; k < 4; k++) c[k] = mask >> k & 1 ? (const float*)gpu.Result(k) + row + a : none;
                to.Run(x + a, y + r, std::min(kRun, w - a), c);
            }
        }
    }, 16, 65536);
    gpu.Done();
    return true;
}

// the last formulas of a fill, in place of colours of eight or sixteen bits. covered: which pixels the processor works
// out, a run at a time: the others stay as they are
template<class Covered>
static bool FillThere(vsfm::gpu::FormulaBatch& gpu, const Use& u, const Scene& s, const Word& word, Flock& flock, const int area[4],
                      int x, int y, int w, int h, void* colours, ptrdiff_t pitch, int bytes, Covered covered)
{
    const Made made(u, s, word, flock, area, -1, -1, false, &gpu);
    if(!made.last) return false;
    const int samples = u.tag->samples;
    const signed char* const at = samples > 1 ? SamplePlaces(samples) : nullptr;
    gpu.Last(*made.last, colours, pitch, bytes, made.Still(), made.Pics(), w, h, made.ix, made.boxX, made.boxY, samples,
        [&](int a, int k) { return (float)((x + a + 0.5 + (at ? at[2 * k] / 16.0 : 0)) / s.sx); },
        [&](int r, int k) { return (float)((y + r + 0.5 + (at ? at[2 * k + 1] / 16.0 : 0)) / s.sy); });
    if(!gpu.Run()) return false;
    ParallelRows(h, w, [&](int r0, int r1)
    {
        for(int r = r0; r < r1; r++)
            for(int a = 0; a < w; a += kRun)
            {
                const int n = std::min(kRun, w - a);
                if(covered(a, r, n))
                    memcpy((char*)colours + pitch * r + (size_t)a * bytes, (const char*)gpu.Result(0) + ((size_t)w * r + a) * bytes, (size_t)n * bytes);
            }
    }, 32, 131072);
    gpu.Done();
    return true;
}

// whether the processor has come to the same colours
template<class Covered>
static bool SameFill(const vsfm::gpu::FormulaBatch& gpu, int w, int h, const void* colours, ptrdiff_t pitch, int bytes, Covered covered)
{
    for(int r = 0; r < h; r++)
        for(int a = 0; a < w; a += kRun)
        {
            const int n = std::min(kRun, w - a);
            if(covered(a, r, n) && memcmp((const char*)colours + pitch * r + (size_t)a * bytes,
                                          (const char*)gpu.Result(0) + ((size_t)w * r + a) * bytes, (size_t)n * bytes)) return false;
        }
    return true;
}
#endif

bool PaintLayer(const Use& u, const Scene& s, const Word& word, int x, int y, int w, int h, Rows& to)
{
    if(w <= 0 || h <= 0 || word.w <= 0 || word.h <= 0 || !u.tag || u.tag->on == Tag::None || u.tag->on == Tag::Fill) return false;
    if(u.tag->native) return u.tag->native->Paint(u, s, word, x, y, w, h, to);
    int area[4];
    LayerArea(u, s, word, area);
    Flock flock;
#ifdef MADE_NATIVE_GRID
    Under under;
    const bool plain = u.tag->on != Tag::Shape && to.Plain(x, y, w, h, under);
    vsfm::gpu::FormulaBatch gpu(*u.tag, plain ? vsfm::gpu::FormulaBatch::Picture : vsfm::gpu::FormulaBatch::Layer, (double)w * h, (double)s.frameW * s.frameH,
                                flock.Work(u, s, word, (double)w * h));
    if(gpu.Open() && LayerThere(gpu, u, s, word, flock, area, x, y, w, h, to, plain ? &under : nullptr)) return true;
    const bool both = gpu.Checking() && !plain; // the GPU has them as well: they have to be the same
    volatile LONG other = 0;
#endif
    Made made(u, s, word, flock, area, word.x - area[0], word.y - area[1], true);
    if(!made.last) return false;
    const Program* const last = made.last;
#ifdef VMOD_WEB_GRID
    const bool shape = u.tag->on == Tag::Shape;
    const auto column = [&](int a) { return (float)((x + a + .5) / s.sx); };
    const auto row = [&](int r) { return (float)((y + r + .5) / s.sy); };
    const WebArea clip(*last, made.Pics(), u.tag->samples == 1 ? (shape ? 1 : 8) : 0,
                       w, h, made.ix, column, row);
    if(clip.left || clip.top || clip.right < w || clip.bottom < h)
    {
        for(int r = 0; r < h; ++r)
        {
            if(r < clip.top || r >= clip.bottom) to.Blank(x, y + r, w);
            else
            {
                if(clip.left) to.Blank(x, y + r, clip.left);
                if(clip.right < w) to.Blank(x + clip.right, y + r, w - clip.right);
            }
        }
        x += clip.left;
        y += clip.top;
        w = clip.right - clip.left;
        h = clip.bottom - clip.top;
    }
    float* const field = shape ? to.Field(x, y, w, h) : nullptr;
    if(!w || !h) return true;
    if(made.pending)
    {
        WebTarget target;
        if(to.Target(x, y, w, h, target))
        {
            // The producer already justified the transfer. Reuse its
            // planes on the device and only read the composited image.
            float* out[4] = {};
            made.pending->Add(*last, made.Still(), made.Pics(), w, h, made.ix, made.boxX, made.boxY, column, row, out);
            made.pending->Composite(target, x, y, w, h);
            if(made.pending->Run()) return true;
        }
        made.Materialize(u, s, word, area); // WebRuns may inspect pixels
    }
    const WebRuns runs(*last, made.Pics(), u.tag->samples == 1 ? (shape ? 1 : 8) : 0,
                       w, h, made.ix, column, row);
    // Only the point program is arbitrary Wasm. Its final pixel formula
    // is a checked DAG and may use the same dispatch as a regular pass.
    const auto onGrid = [&]()
    {
        if(u.tag->samples != 1 || last->gridCode.empty()) return false;
        WebTarget target;
        const bool composite = !shape && to.Target(x, y, w, h, target);
        const int planes = shape || composite ? 1 : 4;
        // Final colour layers return four float planes. Simple arithmetic
        // often costs less on the CPU than their upload and readback.
        uint64_t operations = last->Operations();
        const auto& code = last->gridCode;
        for(size_t i = 5; i < code.size(); i += 5)
            if(code[i] == oNoise) operations += 64 * code[i + 4];
        const uint64_t work = runs.pixels * operations;
        const bool worthwhile = operations >= 8u * planes && work >= (16u << 20);
        if(!vmod::webGridAvailable(worthwhile ? work : 0)) return false;
        const size_t pitch = w + 2, size = pitch * (h + 2);
        if(size > (32u << 20) / planes) return false;
        std::unique_ptr<float[]> buffer;
        float* out[4] = {};
        if(field) out[0] = field + pitch + 1;
        else if(!composite)
        {
            buffer.reset(new (std::nothrow) float[size * planes]);
            if(!buffer) return false;
            for(int c = 0; c < planes; ++c) out[c] = buffer.get() + size * c + pitch + 1;
        }
        WebGrid grid;
        grid.Add(*last, made.Still(), made.Pics(), w, h, made.ix, made.boxX, made.boxY, column, row, out);
        if(composite)
        {
            grid.Composite(target, x, y, w, h);
            return grid.Run();
        }
        for(int c = 0; c < planes; ++c) grid.Copy(out[c], pitch, size, out[c] - pitch - 1);
        if(!grid.Run()) return false;
        if(field) return true;
        for(int r = 0; r < h; ++r)
            for(int a = 0; a < w; a += kRun)
            {
                const float* po[4];
                for(int c = 0; c < 4; ++c) po[c] = out[shape ? 0 : c] + r * pitch + a;
                to.Run(x + a, y + r, std::min(kRun, w - a), po);
            }
        return true;
    };
    if(onGrid()) return true;
#endif
    ParallelRows(h, w, [&](int r0, int r1)
    {
        Floats rules;
        Memory m(last->Cells() * 8);
        memcpy(m.get(), made.Still(), last->Cells() * 8 * sizeof(float));
        __declspec(align(32)) float out[4][kRun];
        float* const po[4] = { out[0], out[1], out[2], out[3] };
        for(int r = r0; r < r1; r++)
            for(int a = 0; a < w; a += kRun)
            {
                int n = std::min(kRun, w - a);
#ifdef VMOD_WEB_GRID
                const int len = runs.Count(a, r, n);
                if(len < n) to.Blank(x + a + len, y + r, n - len);
                if(!len) continue;
                n = len;
                if(field && u.tag->samples == 1)
                {
                    float* values[4] = { field + (size_t)(r + 1) * (w + 2) + a + 1 };
                    last->Run(m.get(), made.Pics(), column(a), made.ix, row(r), made.boxX, made.boxY, n, nullptr, values);
                    continue;
                }
#endif
                Ask(*u.tag, made, m.get(), s, x + a, y + r, n, NULL, po);
#ifdef MADE_NATIVE_GRID
                for(int c = 0; both && c < (u.tag->on == Tag::Shape ? 1 : 4); c++)
                    if(!gpu.Same(c, po[c], (size_t)w * r + a, n)) other = 1;
#endif
                to.Run(x + a, y + r, n, po);
            }
    }, 4, 2048);
#ifdef MADE_NATIVE_GRID
    gpu.Skip(made.apart);
    if(gpu.Checking())
    {
        for(int r = 0; r < h && plain && !other; r++) other = memcmp(to.Row(x, y + r), gpu.Result(0) + (size_t)w * r, (size_t)w * 4) != 0;
        gpu.Checked(!other);
    }
#endif
    return true;
}

void Trace(const float* F, int X0, int Y0, int NX, int NY, std::vector<std::pair<int, int> >& points, std::vector<char>& first)
{
    // marching squares: each edge between two pixels where the field crosses a half starts one piece of the line and
    // ends one, with the inside on the same hand all round
    points.clear();
    first.clear();
    const float iso = 0.5f;
    if(NX < 2 || NY < 2) return;
    // the squares that the line goes through, row by row: few of them all
    std::vector<std::vector<int> > squares(NY - 1);
    ParallelRows(NY - 1, NX, [&](int j0, int j1)
    {
        const __m128 half = _mm_set1_ps(iso);
        for(int j = j0; j < j1; j++)
        {
            const float* const f = F + (size_t)j * NX;
            int i = 0;
            for(; i + 5 <= NX; i += 4)
            {
                const __m128 a = _mm_cmpgt_ps(_mm_loadu_ps(f + i), half), b = _mm_cmpgt_ps(_mm_loadu_ps(f + i + 1), half);
                const __m128 c = _mm_cmpgt_ps(_mm_loadu_ps(f + i + NX), half), d = _mm_cmpgt_ps(_mm_loadu_ps(f + i + NX + 1), half);
                const int some = _mm_movemask_ps(_mm_or_ps(_mm_or_ps(a, b), _mm_or_ps(c, d)));
                if(!some) continue;
                const int through = some & ~_mm_movemask_ps(_mm_and_ps(_mm_and_ps(a, b), _mm_and_ps(c, d)));
                for(int q = 0; q < 4; q++) if(through >> q & 1) squares[j].push_back(i + q);
            }
            for(; i + 1 < NX; i++)
            {
                const int n = (f[i] > iso) + (f[i + 1] > iso) + (f[i + NX] > iso) + (f[i + NX + 1] > iso);
                if(n && n < 4) squares[j].push_back(i);
            }
        }
    }, 32, 65536);
    // where each piece leads, plus 1; and which edges have one. (Memory that is not touched costs nothing)
    struct Free { void operator()(int* p) const { free(p); } };
    const size_t edges = (size_t)2 * NX * NY;
    const std::unique_ptr<int, Free> links((int*)calloc(edges, sizeof(int)));
    if(!links) throw std::bad_alloc();
    int* const next = links.get();
    std::vector<unsigned int> begins(edges / 32 + 1);
    auto across = [&](int i, int j) { return 2 * (j * NX + i); };
    auto down = [&](int i, int j) { return 2 * (j * NX + i) + 1; };
    for(int j = 0; j + 1 < NY; j++)
        for(size_t z = 0; z < squares[j].size(); z++)
        {
            const int i = squares[j][z];
            const float* const f = F + (size_t)j * NX + i;
            const float c[4] = { f[0], f[1], f[NX + 1], f[NX] };
            const bool in[4] = { c[0] > iso, c[1] > iso, c[2] > iso, c[3] > iso };
            const int e[4] = { across(i, j), down(i + 1, j), across(i, j + 1), down(i, j) }; // top, right, bottom, left
            int at[4], n = 0;
            bool enters[4];
            for(int q = 0; q < 4; q++)
                if(in[q] != in[(q + 1) & 3])
                {
                    at[n] = q;
                    enters[n++] = in[(q + 1) & 3];
                }
            // two corners across from each other: the inside is joined through the middle, or apart
            const int turn = n == 2 ? 1 : (c[0] + c[1] + c[2] + c[3]) * 0.25f > iso ? 1 : 3;
            for(int a = 0; a < n; a++)
                if(!enters[a])
                {
                    const int from = e[at[a]];
                    next[from] = e[at[(a + turn) % n]] + 1;
                    begins[from >> 5] |= 1u << (from & 31);
                }
        }
    for(size_t q = 0; q < edges; q++)
    {
        if(!(begins[q >> 5] >> (q & 31)))
        {
            q |= 31; // none in the rest of these
            continue;
        }
        const size_t begin = points.size();
        for(int cur = (int)q; next[cur]; )
        {
            const size_t node = (size_t)cur >> 1;
            const bool v = (cur & 1) != 0;
            const float a = F[node], b = v ? F[node + NX] : F[node + 1], t = (iso - a) / (b - a);
            const std::pair<int, int> p((int)floor((X0 + (int)(node % NX) + 0.5 + (v ? 0 : t)) * 64 + 0.5),
                                        (int)floor((Y0 + (int)(node / NX) + 0.5 + (v ? t : 0)) * 64 + 0.5));
            if(points.size() == begin || p != points.back())
            {
                first.push_back(points.size() == begin);
                points.push_back(p);
            }
            const int to = next[cur] - 1;
            next[cur] = 0;
            cur = to;
        }
        if(points.size() - begin < 3)
        {
            points.resize(begin);
            first.resize(begin);
        }
    }
}

void PaintFill(const Use& u, const Scene& s, const Word& word, int x, int y, int w, int h, unsigned int* colours,
               ptrdiff_t pitch)
{
    if(w <= 0 || h <= 0 || !u.tag || u.tag->on != Tag::Fill) return;
    const int area[4] = { word.x, word.y, word.x + word.w, word.y + word.h };
    const auto covered = [&](int a, int r, int n)
    {
        const int wx = x + a - word.x, wy = y + r - word.y;
        if(!word.cover || wy < 0 || wy >= word.h || wx < 0 || wx + n > word.w) return true;
        const unsigned char* const k = word.cover + word.pitch * wy + wx * 2;
        int any = 0;
        for(int q = 0; q < n * 2; q++) any |= k[q];
        return any != 0;
    };
    Flock flock;
#ifdef MADE_NATIVE_GRID
    vsfm::gpu::FormulaBatch gpu(*u.tag, vsfm::gpu::FormulaBatch::Fill, (double)w * h, (double)s.frameW * s.frameH, flock.Work(u, s, word, (double)w * h));
    if(gpu.Open() && FillThere(gpu, u, s, word, flock, area, x, y, w, h, colours, pitch, 4, covered)) return;
#endif
    const Made made(u, s, word, flock, area, -1, -1);
    if(!made.last) return;
    const Program* const last = made.last;
    ParallelRows(h, w, [&](int r0, int r1)
    {
        Floats rules;
        Memory m(last->Cells() * 8);
        memcpy(m.get(), made.Still(), last->Cells() * 8 * sizeof(float));
        __declspec(align(32)) float in[4][kRun], out[4][kRun];
        const float* const pi[4] = { in[0], in[1], in[2], in[3] };
        float* const po[4] = { out[0], out[1], out[2], out[3] };
        for(int r = r0; r < r1; r++)
        {
            unsigned int* const c = (unsigned int*)((char*)colours + pitch * r);
            for(int a = 0; a < w; a += kRun)
            {
                const int n = std::min(kRun, w - a);
                if(!covered(a, r, n)) continue;
                const __m128i low = _mm_set1_epi32(255);
                const __m128 full = _mm_set1_ps(255), part = _mm_set1_ps(1.0f / 255);
                const int whole = n & ~3;
                for(int q = 0; q < whole; q += 4)
                {
                    const __m128i v = _mm_loadu_si128((const __m128i*)&c[a + q]);
                    _mm_store_ps(in[0] + q, _mm_mul_ps(_mm_cvtepi32_ps(_mm_and_si128(_mm_srli_epi32(v, 16), low)), part));
                    _mm_store_ps(in[1] + q, _mm_mul_ps(_mm_cvtepi32_ps(_mm_and_si128(_mm_srli_epi32(v, 8), low)), part));
                    _mm_store_ps(in[2] + q, _mm_mul_ps(_mm_cvtepi32_ps(_mm_and_si128(v, low)), part));
                    _mm_store_ps(in[3] + q, _mm_mul_ps(_mm_cvtepi32_ps(_mm_srli_epi32(v, 24)), part));
                }
                for(int q = whole; q < n; q++)
                {
                    const unsigned int v = c[a + q];
                    in[0][q] = (v >> 16 & 255) * (1.0f / 255);
                    in[1][q] = (v >> 8 & 255) * (1.0f / 255);
                    in[2][q] = (v & 255) * (1.0f / 255);
                    in[3][q] = (v >> 24) * (1.0f / 255);
                }
                Ask(*u.tag, made, m.get(), s, x + a, y + r, n, pi, po);
                const __m128 none = _mm_setzero_ps(), one = _mm_set1_ps(1), half = _mm_set1_ps(0.5f);
                for(int q = 0; q < whole; q += 4)
                {
                    __m128i v[4];
                    for(int k = 0; k < 4; k++)
                        v[k] = _mm_cvttps_epi32(_mm_add_ps(_mm_mul_ps(_mm_min_ps(_mm_max_ps(_mm_load_ps(out[k] + q), none), one), full), half));
                    _mm_storeu_si128((__m128i*)&c[a + q], _mm_or_si128(_mm_or_si128(_mm_slli_epi32(v[3], 24), _mm_slli_epi32(v[0], 16)),
                                                                       _mm_or_si128(_mm_slli_epi32(v[1], 8), v[2])));
                }
                for(int q = whole; q < n; q++)
                {
                    int v[4];
                    for(int k = 0; k < 4; k++) v[k] = (int)(std::min(std::max(out[k][q], 0.0f), 1.0f) * 255 + 0.5f);
                    c[a + q] = (unsigned)v[3] << 24 | v[0] << 16 | v[1] << 8 | v[2];
                }
            }
        }
    }, 8, 4096);
#ifdef MADE_NATIVE_GRID
    gpu.Skip(made.apart);
    if(gpu.Checking()) gpu.Checked(SameFill(gpu, w, h, colours, pitch, 4, covered));
#endif
}

void PaintFill(const Use& u, const Scene& s, const Word& word, int x, int y, int w, int h, unsigned short* colours,
               ptrdiff_t pitch)
{
    if(w <= 0 || h <= 0 || !u.tag || u.tag->on != Tag::Fill) return;
    const int area[4] = { word.x, word.y, word.x + word.w, word.y + word.h };
    Flock flock;
#ifdef MADE_NATIVE_GRID
    const auto all = [](int, int, int) { return true; };
    vsfm::gpu::FormulaBatch gpu(*u.tag, vsfm::gpu::FormulaBatch::Fine, (double)w * h, (double)s.frameW * s.frameH, flock.Work(u, s, word, (double)w * h));
    if(gpu.Open() && FillThere(gpu, u, s, word, flock, area, x, y, w, h, colours, pitch * 2, 8, all)) return;
#endif
    const Made made(u, s, word, flock, area, -1, -1);
    if(!made.last) return;
    ParallelRows(h, w, [&](int r0, int r1)
    {
        Floats rules;
        Memory m(made.last->Cells() * 8);
        memcpy(m.get(), made.Still(), made.last->Cells() * 8 * sizeof(float));
        __declspec(align(32)) float in[4][kRun], out[4][kRun];
        const float* const pi[4] = { in[0], in[1], in[2], in[3] };
        float* const po[4] = { out[0], out[1], out[2], out[3] };
        for(int r = r0; r < r1; r++)
            for(int a = 0; a < w; a += kRun)
            {
                const int n = std::min(kRun, w - a);
                unsigned short* const c = colours + pitch * r + 4 * a;
                for(int q = 0; q < n; q++)
                    for(int k = 0; k < 4; k++) in[k][q] = c[4 * q + k] * (1.0f / 65535);
                Ask(*u.tag, made, m.get(), s, x + a, y + r, n, pi, po);
                for(int q = 0; q < n; q++)
                    for(int k = 0; k < 4; k++) c[4 * q + k] = (unsigned short)(std::min(std::max(out[k][q], 0.0f), 1.0f) * 65535 + 0.5f);
            }
    }, 8, 4096);
#ifdef MADE_NATIVE_GRID
    gpu.Skip(made.apart);
    if(gpu.Checking()) gpu.Checked(SameFill(gpu, w, h, colours, pitch * 2, 8, all));
#endif
}
}
}
