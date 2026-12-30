#pragma once
#include <cstdint>
#include <cstring>
#include <map>
#include <set>
#include <string>
#include <tuple>
#include <vector>

// From a formula's checked operations (Compiler::Grid in MadeTags.cpp) to a program for the GPU. What all programs have
// in common is compiled beforehand, tools/formulas/formula.comp. It has a function formula() there, whose body is
// replaced here by one instruction for each operation. So no compiler comes with the filter, and the driver never sees
// a name or a word of the script.
namespace vsfm {
namespace gpu {
namespace formulas {

// The operations as MadeTags.cpp numbers them. A node has five numbers: the operation, the nodes a, b and c that it
// takes, and aux
enum Op : int
{
    Constant, Given, Paint, Read,
    Add, Sub, Mul, Div, Min, Max, Less, LessSame, Same, Other, And, Or, Power, Arc,
    Minus, Not, Abs, Sign, Floor, Root, Exp, Log, Sine, Cosine, Limit, Copy,
    Pick, Noise, Chance
};
constexpr int Heads = 5, Words = 5;            // four results and the number of constants, then the nodes
constexpr unsigned MostNodes = 8192, MostPicture = 14; // MostPicture: numbers of a picture in a call
// A driver writes a function out at every place that calls it. Such a program runs four to ten times as fast, but takes
// longer to translate: one of this length about two seconds, one of twice the length eight and more. So from here on the
// larger functions are marked to stay on their own. In operations, as they are counted below
constexpr unsigned LongProgram = 8000;

// The compiled part, taken apart once
class Template
{
    std::vector<uint32_t> code;
    size_t notes = 0, kinds = 0, body = 0, after = 0; // the ends of the decorations and of the types; the function's body
    std::map<std::string, uint32_t> names;
    std::map<uint32_t, uint32_t> functionType;
    uint32_t imports = 0;

    struct Types { uint32_t real = 0, whole = 0, flag = 0, two = 0, four = 0, place = 0, column = 0, row = 0; } type;

    // what a program is made of beside the template
    struct Build
    {
        std::vector<uint32_t> marks, constants, text;
        uint32_t next;
        std::map<std::pair<uint32_t, uint32_t>, uint32_t> known;
    };

    static void Put(std::vector<uint32_t>& to, unsigned op, std::initializer_list<uint32_t> words)
    {
        to.push_back((uint32_t)(words.size() + 1) << 16 | op);
        to.insert(to.end(), words);
    }

public:
    bool good = false;
    uint32_t main = 0;

    Template(const uint32_t* words, size_t count)
    {
        if(count < 5 || words[0] != 0x07230203) return;
        // the names are read here and go no further, and nothing may be said of a value of the body that is taken out
        std::map<uint32_t, std::string> title;
        std::set<uint32_t> gone;
        bool taken = false;
        for(size_t k = 5, n; k < count; k += n)
        {
            n = words[k] >> 16;
            const uint32_t op = words[k] & 65535, *const w = words + k;
            if(!n || k + n > count) return;
            if(op == 5) title[w[1]] = (const char*)(w + 2);           // OpName
            else if(op == 54) taken = !title[w[2]].compare(0, 8, "formula(");
            else if(op == 56) taken = false;
            // (all but a parameter, a label, a jump and what only stores)
            else if(taken && n > 2 && op != 55 && op != 62 && (op < 246 || op > 254)) gone.insert(w[2]);
        }
        code.assign(words, words + 5);
        for(size_t k = 5; k < count; k += words[k] >> 16)
        {
            const uint32_t op = words[k] & 65535;
            if((op >= 3 && op <= 7) || (op == 71 && gone.count(words[k + 1]))) continue; // OpSource to OpString; OpDecorate
            code.insert(code.end(), words + k, words + k + (words[k] >> 16));
        }
        words = code.data();
        count = code.size();
        uint32_t inside = 0;
        size_t at = 5;
        for(size_t n; at < count; at += n)
        {
            n = words[at] >> 16;
            const uint32_t op = words[at] & 65535, *const w = words + at;
            if(!n || at + n > count) return;
            if(op == 11) imports = w[1];                              // OpExtInstImport
            else if(op == 71 || op == 72) notes = at + n;             // OpDecorate, OpMemberDecorate
            else if(op == 22 && w[2] == 32) type.real = w[1];
            else if(op == 21 && w[2] == 32 && !w[3]) type.whole = w[1];
            else if(op == 20) type.flag = w[1];
            else if(op == 23 && w[2] == type.real && w[3] == 2) type.two = w[1];
            else if(op == 23 && w[2] == type.real && w[3] == 4) type.four = w[1];
            else if(op == 30 && title[w[1]] == "Place") type.place = w[1];
            else if(op == 30 && title[w[1]] == "Column") type.column = w[1];
            else if(op == 30 && title[w[1]] == "Row") type.row = w[1];
            else if(op == 54)                                         // OpFunction
            {
                if(!kinds) kinds = at;
                const std::string full = title[w[2]];
                const std::string name = full.substr(0, full.find('('));
                names[name] = w[2];
                inside = name == "formula" ? w[2] : 0;
            }
            else if(op == 248 && inside && !body) body = at;          // its OpLabel
            else if(op == 56 && inside) after = at, inside = 0;       // its OpFunctionEnd
        }
        for(const char* need : {"formula", "value", "limit", "divide", "root", "exponential", "logarithm", "sine", "arc", "power",
                                "octaves", "chance", "along", "loose", "column", "rows", "meet", "fetch", "film", "normal", "held"})
            if(!names.count(need)) return;
        good = notes && kinds && body && after && type.real && type.whole && type.flag && type.two && type.four && type.place &&
               type.column && type.row && imports;
    }

    // the functions that are worth a call, and about how many operations each is
    static const std::map<std::string, unsigned>& Larger()
    {
        static const std::map<std::string, unsigned> sizes = {{"octaves", 160}, {"power", 110}, {"arc", 80}, {"along", 60}, {"sine", 50},
            {"chance", 50}, {"around", 45}, {"column", 40}, {"rows", 40}, {"loose", 20}, {"divide", 35}, {"root", 35}, {"logarithm", 35}, {"exponential", 25}, {"film", 25}, {"fetch", 20}};
        return sizes;
    }

    // float controls: the driver rounds to the nearest and brings what is too small for a normal number to 0, as the
    // processor does here. Where it cannot be told to, it may still do so: the comparison with the processor shows it
    enum Controls { Nearest = 1, ToZero = 2, Special = 4 };

    // code: Compiler::Grid's. mask: which of the four results are wanted. Empty: it cannot be done
    std::vector<uint32_t> Make(const int* grid, size_t length, unsigned mask, uint32_t constantsAt, uint32_t picturesAt,
                               unsigned controls) const
    {
        std::vector<uint32_t> none;
        if(!good || length < (size_t)Heads || (length - Heads) % Words || (length - Heads) / Words > MostNodes) return none;
        const int count = (int)((length - Heads) / Words);
        const int* const nodes = grid + Heads;
        auto node = [&](int i) { return nodes + (size_t)i * Words; };

        // what is needed, and for which of them two more values are: those at the first and at the eighth pixel of a run
        std::vector<char> live(count, 0), ends(count, 0);
        for(int c = 0; c < 4; ++c)
        {
            if(!(mask >> c & 1)) continue;
            if(grid[c] < 0 || grid[c] >= count) return none;
            live[grid[c]] = 1;
        }
        for(int i = count - 1; i >= 0; --i)
        {
            const int* const n = node(i);
            if(!live[i]) continue;
            if(n[0] == Constant || n[0] == Given || n[0] == Paint) continue;
            for(int k = 1; k < 4; ++k)
            {
                if(n[0] == Read && k == 3) break; // there it says whether x goes along with the pixels
                if(n[k] < 0) continue;
                if(n[k] >= i) return none;
                live[n[k]] = 1;
            }
            if(n[0] == Read && n[3]) ends[n[1]] = 1;
            if(ends[i] && (n[0] == Add || n[0] == Sub)) ends[n[1]] = ends[n[2]] = 1;
        }

        Build to;
        to.next = code[3];
        std::vector<uint32_t> value(count, 0), pair(count, 0);
        std::vector<char> product(count, 0); // it is one, or may be one. See held() in formula.comp
        auto id = [&]() { return to.next++; };
        auto constant = [&](uint32_t kind, uint32_t bits) -> uint32_t
        {
            uint32_t& known = to.known[std::make_pair(kind, bits)];
            if(!known) Put(to.constants, 43, {kind, known = id(), bits});
            return known;
        };
        auto whole = [&](uint32_t v) { return constant(type.whole, v); };
        auto real = [&](float v)
        {
            uint32_t bits;
            memcpy(&bits, &v, 4);
            return constant(type.real, bits);
        };
        unsigned size = 0;
        auto call = [&](const char* name, uint32_t kind, std::initializer_list<uint32_t> with)
        {
            const auto larger = Larger().find(name);
            size += larger == Larger().end() ? 2 : larger->second;
            const uint32_t r = id();
            to.text.push_back((uint32_t)(4 + with.size()) << 16 | 57);
            to.text.push_back(kind);
            to.text.push_back(r);
            to.text.push_back(names.find(name)->second);
            to.text.insert(to.text.end(), with);
            return r;
        };
        auto two = [&](unsigned op, uint32_t kind, uint32_t x, uint32_t y, bool exact = false)
        {
            const uint32_t r = id();
            Put(to.text, op, {kind, r, x, y});
            if(exact) Put(to.marks, 71, {r, 42}); // NoContraction
            return r;
        };
        auto one = [&](unsigned op, uint32_t kind, uint32_t x)
        {
            const uint32_t r = id();
            Put(to.text, op, {kind, r, x});
            return r;
        };
        auto extra = [&](unsigned op, uint32_t x) // of GLSL.std.450
        {
            const uint32_t r = id();
            Put(to.text, 12, {type.real, r, imports, op, x});
            return r;
        };
        auto pick = [&](uint32_t test, uint32_t x, uint32_t y)
        {
            const uint32_t r = id();
            Put(to.text, 169, {type.real, r, test, x, y});
            return r;
        };
        auto truth = [&](uint32_t test) { return pick(test, real(1), real(0)); };

        // the function's own values
        const uint32_t *w = code.data();
        uint32_t given[7] = {};
        size_t at = 0;
        for(at = kinds; at < body; at += w[at] >> 16)
            if((w[at] & 65535) == 54 && w[at + 2] == names.find("formula")->second) break;
        for(int k = 0; at < body; at += w[at] >> 16)
            if((w[at] & 65535) == 55 && k < 7) given[k++] = w[at + 2];

        const uint32_t label = id();
        Put(to.text, 248, {label});
        // a place in a picture, once for all of its channels; its column and its row, once for all places on them
        std::map<std::tuple<int, int, int>, uint32_t> places;
        std::map<std::pair<int, int>, uint32_t> columns, rows;

        for(int i = 0; i < count; ++i)
        {
            const int* const n = node(i);
            const int op = n[0], a = n[1], b = n[2], c = n[3], aux = n[4];
            if(!live[i]) continue;
            const uint32_t x = a >= 0 && op != Constant && op != Given && op != Paint ? value[a] : 0,
                           y = b >= 0 && op >= Read ? value[b] : 0;
            // as the processor sees it: a number that is too small for all its digits is 0 (constants come here as such)
            const auto normal = [&](int q)
            {
                const int made = node(q)[0];
                const bool is = made == Constant || made == Given || (made >= Less && made <= Or) || made == Not ||
                                made == Sign || made == Floor;
                return is ? value[q] : call("normal", type.real, {value[q]});
            };
            uint32_t r = 0, e = 0;
            product[i] = op == Mul || op == Paint || op == Power || op == Arc || (op >= Exp && op <= Cosine) || op == Noise || op == Chance ||
                         (op == Read && aux >> 2 == 2) ||
                         ((op == Minus || op == Abs || op == Limit || op == Copy) && product[a]) ||
                         ((op == Min || op == Max) && (product[a] || product[b])) || (op == Pick && (product[b] || product[c]));
            switch(op)
            {
            case Constant: r = call("value", type.real, {whole(constantsAt + (uint32_t)a)}); break;
            case Given:
                if(aux < 0 || aux > 3) return none;
                r = given[aux];
                if(aux == 0) e = given[4];
                if(aux == 2) e = given[5];
                break;
            case Paint:
                r = id();
                Put(to.text, 81, {type.real, r, given[6], (uint32_t)aux});
                break;
            case Read:
            {
                const uint32_t pic = picturesAt + (uint32_t)(aux >> 2) * MostPicture;
                const bool video = aux >> 2 == 2, runs = c != 0 && !video;
                if(runs && !pair[a]) return none;
                if(video && (aux & 3) == 3) { r = real(1); break; }
                const auto key = std::make_tuple(aux >> 2, a * 2 + (runs ? 1 : 0), b);
                uint32_t& place = places[key];
                // (what lies around the distances to the letters is not nothing)
                if(!place && !(runs && aux >> 2 == 15))
                {
                    uint32_t &q = columns[std::make_pair(aux >> 2, a * 2 + (runs ? 1 : 0))], &row = rows[std::make_pair(aux >> 2, b)];
                    if(!q) q = runs ? call("column", type.column, {whole(pic), x, pair[a]}) : call("loose", type.column, {whole(pic), x});
                    if(!row) row = call("rows", type.row, {whole(pic), y});
                    place = call("meet", type.place, {q, row});
                }
                if(!place) place = call("along", type.place, {whole(pic), x, y, pair[a]});
                r = video ? call("film", type.real, {whole(pic), place, whole(16u - 8u * (uint32_t)(aux & 3))})
                          : call("fetch", type.real, {whole(pic + (uint32_t)(aux & 3)), place});
                break;
            }
            case Add: case Sub: case Mul:
            {
                static const unsigned ops[] = {129, 131, 133};
                const auto held = [&](int k) { return op == Mul && product[k] ? call("held", type.real, {value[k]}) : value[k]; };
                const uint32_t left = held(a), right = a == b ? left : held(b);
                r = two(ops[op - Add], type.real, left, right, true);
                if(ends[i] && op != Mul)
                {
                    auto both = [&](int k)
                    {
                        if(pair[k]) return pair[k];
                        const uint32_t q = id();
                        Put(to.text, 80, {type.two, q, value[k], value[k]});
                        return q;
                    };
                    const uint32_t p = both(a), q = both(b);
                    e = two(ops[op - Add], type.two, p, q, true);
                }
                break;
            }
            case Div: r = call("divide", type.real, {x, y}); break;
            case Min: r = pick(two(184, type.flag, x, y), x, y); break;
            case Max: r = pick(two(186, type.flag, x, y), x, y); break;
            case Less: r = truth(two(184, type.flag, normal(a), normal(b))); break;
            case LessSame: r = truth(two(188, type.flag, normal(a), normal(b))); break;
            case Same: r = truth(two(180, type.flag, normal(a), normal(b))); break;
            case Other: r = truth(two(183, type.flag, normal(a), normal(b))); break;
            case And: case Or:
            {
                const uint32_t p = two(183, type.flag, normal(a), real(0)), q = two(183, type.flag, normal(b), real(0));
                r = truth(two(op == And ? 167 : 166, type.flag, p, q));
                break;
            }
            case Power: r = call("power", type.real, {x, y}); break;
            case Arc: r = call("arc", type.real, {x, y}); break;
            case Minus: r = one(127, type.real, x); break;
            case Not: r = truth(two(180, type.flag, normal(a), real(0))); break;
            case Abs: r = extra(4, x); break;
            case Sign: r = extra(6, normal(a)); break;
            case Floor: r = extra(8, normal(a)); break;
            case Root: r = call("root", type.real, {x}); break;
            case Exp: r = call("exponential", type.real, {x}); break;
            case Log: r = call("logarithm", type.real, {x}); break;
            case Sine: r = call("sine", type.real, {x, whole(0)}); break;
            case Cosine: r = call("sine", type.real, {x, whole(1)}); break;
            case Limit: r = call("limit", type.real, {x}); break;
            case Copy: r = x; break;
            case Pick: r = pick(two(183, type.flag, normal(a), real(0)), y, value[c]); break;
            case Noise: r = call("octaves", type.real, {x, y, value[c], whole((uint32_t)aux)}); break;
            case Chance: r = call("chance", type.real, {x, y, value[c]}); break;
            default: return none;
            }
            value[i] = r;
            pair[i] = e;
        }
        uint32_t out[4];
        for(int c = 0; c < 4; ++c) out[c] = mask >> c & 1 ? value[grid[c]] : real(0);
        const uint32_t all = id();
        Put(to.text, 80, {type.four, all, out[0], out[1], out[2], out[3]});
        Put(to.text, 254, {all});

        // the module again, with these in their places
        std::vector<uint32_t> made(code.begin(), code.begin() + 5);
        made.reserve(code.size() + to.marks.size() + to.constants.size() + to.text.size() + 32);
        size_t from = 5;
        auto upTo = [&](size_t end) { made.insert(made.end(), code.begin() + from, code.begin() + end); from = end; };
        if(controls)
        {
            // behind the first capability, and behind the first way to run it
            for(at = 5; (code[at] & 65535) == 17; at += code[at] >> 16) {}
            upTo(at);
            if(controls & ToZero) Put(made, 17, {4465});
            if(controls & Special) Put(made, 17, {4466});
            if(controls & Nearest) Put(made, 17, {4467});
            static const char extension[24] = "SPV_KHR_float_controls";
            uint32_t text[6];
            memcpy(text, extension, sizeof text);
            Put(made, 10, {text[0], text[1], text[2], text[3], text[4], text[5]});
            for(; (code[at] & 65535) != 16; at += code[at] >> 16) if(at >= notes) return none;
            const uint32_t entry = code[at + 1];
            upTo(at);
            if(controls & ToZero) Put(made, 16, {entry, 4460, 32});
            if(controls & Special) Put(made, 16, {entry, 4461, 32});
            if(controls & Nearest) Put(made, 16, {entry, 4462, 32});
        }
        upTo(notes);
        made.insert(made.end(), to.marks.begin(), to.marks.end());
        upTo(kinds);
        made.insert(made.end(), to.constants.begin(), to.constants.end());
        upTo(body);
        made.insert(made.end(), to.text.begin(), to.text.end());
        from = after;
        upTo(code.size());
        size += count;
        if(size > LongProgram)
            for(size_t k = 5; k < made.size(); k += made[k] >> 16)
                if((made[k] & 65535) == 54)
                    for(const auto& f : Larger())
                        if(names.find(f.first)->second == made[k + 2]) made[k + 3] = 2; // DontInline
        made[3] = to.next;
        return made;
    }
};

}
}
}
