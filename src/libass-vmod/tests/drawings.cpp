#include "../platform/Compat.h"
#include "../../subtitles/DrawingHint.h"

// Count parser calls independently of the painter. particles.py exercises
// the real grammar, the batch thresholds, seeks and full-frame output.
struct Cursor
{
    LPCWSTR p = nullptr;
    int reads = 0;
    bool Read(LPCWSTR line, bool batch)
    {
        ++reads;
        p = wcschr(line,L'}');
        return batch && p && *++p == L'm';
    }
};

#define CHECK(expr) do { if(!(expr)) { fprintf(stderr,"Failed: %s\n",#expr); return 1; } } while(0)

int main()
{
    DrawingHint<Cursor> h;
    Cursor other;
    h.writer = 7;
    CStringW line = L"{\\move(1,2,3,4)\\p1}m 0 0 l 5 5";
    const CStringW copy = line;
    const int start = line.Find(L'}')+1;
    CHECK((LPCWSTR)copy != (LPCWSTR)line);
    CHECK(!h.Matches(line));
    const auto* first = h.Get(line,7,start,other);
    CHECK(first && first != &other && first->p == (LPCWSTR)h.text + start);
    CHECK(h.Matches(copy) && h.Get(copy,7,start,other) == first && first->reads == 1);
    CHECK(!h.Get(copy,7,start+1,other) && !h.Get(copy,7,INT_MAX,other));

    // A different entry occupies the same slot. Only the selected writer
    // may modify it, even when a colliding literal fails to parse.
    line.SetAt(7,L'9');
    CHECK(!h.Matches(line));
    CHECK(h.Get(line,8,start,other) == &other && other.p == (LPCWSTR)line + start);
    CHECK(!h.Get(line,8,start-1,other) && !h.Get(L"{bad}!",8,5,other));
    CHECK(h.Matches(copy) && first->reads == 1);
    CHECK(!h.Get(line,7,start-1,other) && !h.offset && !h.script);
    CHECK(h.Get(line,7,start,other) && !h.Matches(copy));
    const CStringW fallback = L"{\\p1}unsupported";
    CHECK(!h.Get(fallback,7,5,other) && h.offset == -1 && !h.script);
    CHECK(!h.Get(fallback,7,5,other));
    CHECK(h.Get(copy,7,start,other) && h.offset == start);
    return 0;
}
