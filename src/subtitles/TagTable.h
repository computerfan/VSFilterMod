#pragma once

#include <cwchar>

// Every tag the filter reads, in one table: its name, how its value is written, and what has to be known about it before it
// is carried out. RTS.cpp takes a line's text apart by it (SplitSSATags) and carries the tags out (ParseSSATag); a tag that
// has a row here and no case there does not build. What a tag does is in docs/tags.md and docs/lettering.md.
namespace vsfm {
namespace tags {

// how a tag's value is written. In the full form, \~vmoe~tag(...), it is always in brackets
enum TagValue
{
    Behind,   // right behind the name or in brackets: \bord2, \bord(2). None at all is an empty one: \bord
    Hex,      // the same for a colour or an opacity: \c&HFF&, \c(FF)
    Given,    // as Behind, but with none written there is none
    Brackets, // in brackets alone. A longer name that begins like this one is no tag: \position is not \p
    Whole,    // in brackets alone, and a longer name that begins like this one may be another tag: \staggered is \s
    Gone,     // not a tag any more: passed over, and whatever begins like it
};

enum TagFlags
{
    Full = 1 << 0,   // has a full form: this filter's own tags, and \pos and \org for what it adds to them
    Way = 1 << 1,    // goes from one place or value to another by itself: a curve right behind it bends the way
    // the brackets of the tag
    Closed = 1 << 2, // without the closing one it does not count
    Single = 1 << 3, // hold one value: with a comma in them it does not count
    Pairs = 1 << 4,  // hold pairs, and a missing one is a mistake: every comma counts
    // a word that is painted again for a frame and not made again (Repaintable)
    Paint = 1 << 5,  // a colour or an opacity: may change by \t
    Still = 1 << 6,  // may stand beside one
    // a tag that says what a line is in the scene. These are looked for in a line's text (SceneTags)
    HasCamera = 1 << 7,
    HasLight = 1 << 8,
    HasCard = 1 << 9,
    HasGroup = 1 << 10,
    HasOcclusion = 1 << 11,
    HasCast = 1 << 12,
    SceneFlags = HasCamera | HasLight | HasCard | HasGroup | HasOcclusion | HasCast,
};

// The order of the rows is free, but the four of \1c to \4c and of the others like them stay together (ParseSSATag counts
// from the first)
#define VSFM_TAGS(T) \
    /* the text */ \
    T(b,        Behind,   Still) \
    T(be,       Behind,   Still) \
    T(blur,     Behind,   Still) \
    T(xblur,    Behind,   Full) \
    T(yblur,    Behind,   Full) \
    T(dither,   Behind,   Full) \
    T(bord,     Behind,   Still) \
    T(xbord,    Behind,   0) \
    T(ybord,    Behind,   0) \
    T(mbord,    Brackets, Full | Closed | Pairs) \
    T(mbsoft,   Brackets, Full | Closed | Pairs) \
    T(shad,     Behind,   Still) \
    T(xshad,    Behind,   0) \
    T(yshad,    Behind,   0) \
    T(i,        Behind,   Still) \
    T(s,        Behind,   0) \
    T(u,        Behind,   0) \
    T(fe,       Behind,   0) \
    T(fn,       Behind,   Still) \
    T(fs,       Behind,   Still) \
    T(fsc,      Behind,   Full) \
    T(fscx,     Behind,   0) \
    T(fscy,     Behind,   0) \
    T(fsp,      Behind,   Still) \
    T(fshp,     Behind,   Full) \
    T(fsvp,     Behind,   Full) \
    T(vert,     Behind,   Full) \
    T(embolden, Behind,   Full | Still) \
    T(r,        Behind,   0) \
    T(p,        Behind,   Still) \
    T(pbo,      Behind,   0) \
    /* its place and shape */ \
    T(a,        Behind,   0) \
    T(an,       Behind,   Still) \
    T(q,        Behind,   0) \
    T(pos,      Brackets, Full | Still) \
    T(org,      Brackets, Full | Way) \
    T(move,     Brackets, Way | Still) \
    T(mover,    Brackets, Full | Way) \
    T(moves3,   Brackets, Full | Way) \
    T(moves4,   Brackets, Full | Way) \
    T(movevc,   Brackets, Full | Way) \
    T(jitter,   Brackets, Full) \
    T(stagger,  Whole,    Full | Closed) \
    T(fr,       Behind,   0) \
    T(frx,      Behind,   0) \
    T(fry,      Behind,   0) \
    T(frz,      Behind,   0) \
    T(frs,      Behind,   Full) \
    T(fax,      Behind,   0) \
    T(fay,      Behind,   0) \
    T(z,        Behind,   Full) \
    T(ortho,    Behind,   Full) \
    T(distort,  Brackets, Full) \
    T(rnd,      Behind,   Full) \
    T(rndx,     Behind,   Full) \
    T(rndy,     Behind,   Full) \
    T(rndz,     Behind,   Full) \
    T(rnds,     Behind,   Full) \
    T(clip,     Brackets, 0) \
    T(iclip,    Brackets, 0) \
    T(clipblur, Brackets, Full | Closed | Single) \
    /* time */ \
    T(t,        Brackets, 0) \
    T(curve,    Whole,    Full) \
    T(fad,      Brackets, Way | Still) \
    T(fade,     Brackets, Way | Still) \
    T(k,        Behind,   0) \
    T(K,        Behind,   0) \
    T(kf,       Behind,   0) \
    T(ko,       Behind,   0) \
    T(kt,       Behind,   0) \
    /* colour and light */ \
    T(c,        Hex,      Paint) \
    T(1c,       Hex,      Paint) \
    T(2c,       Hex,      Paint) \
    T(3c,       Hex,      Paint) \
    T(4c,       Hex,      Paint) \
    T(alpha,    Hex,      Paint) \
    T(1a,       Hex,      Paint) \
    T(2a,       Hex,      Paint) \
    T(3a,       Hex,      Paint) \
    T(4a,       Hex,      Paint) \
    T(1vc,      Brackets, Full) \
    T(2vc,      Brackets, Full) \
    T(3vc,      Brackets, Full) \
    T(4vc,      Brackets, Full) \
    T(1va,      Brackets, Full) \
    T(2va,      Brackets, Full) \
    T(3va,      Brackets, Full) \
    T(4va,      Brackets, Full) \
    T(1img,     Brackets, Full) \
    T(2img,     Brackets, Full) \
    T(3img,     Brackets, Full) \
    T(4img,     Brackets, Full) \
    T(1noise,   Brackets, Full) \
    T(2noise,   Brackets, Full) \
    T(3noise,   Brackets, Full) \
    T(4noise,   Brackets, Full) \
    T(hdr,      Given,    Full) \
    T(glass,    Brackets, Full) \
    T(bloom,    Brackets, Full) \
    T(rays,     Brackets, Full) \
    /* how lines go onto the picture and onto one another */ \
    T(blend,    Behind,   Full) \
    T(group,    Brackets, Full | HasGroup) \
    T(mask,     Brackets, Full) \
    /* the scene */ \
    T(3d,       Brackets, Full | HasCard) \
    T(3dsbas,   Behind,   Full | HasCard) \
    T(camera,   Brackets, Full | HasCamera) \
    T(cpos,     Brackets, Full) \
    T(ctarget,  Brackets, Full) \
    T(croll,    Behind,   Full) \
    T(fov,      Behind,   Full) \
    T(lens,     Brackets, Full) \
    T(dof,      Brackets, Full) \
    T(motionblur, Brackets, Full | Still) \
    T(dblur,    Brackets, Full | Still) \
    T(shutter,  Given,    Full) \
    T(light,    Brackets, Full | HasLight) \
    T(ltype,    Brackets, Full) \
    T(lpos,     Brackets, Full) \
    T(ltarget,  Brackets, Full) \
    T(lint,     Behind,   Full) \
    T(lcone,    Brackets, Full) \
    T(lfall,    Brackets, Full) \
    T(lshadow,  Brackets, Full) \
    T(mat,      Brackets, Full) \
    T(lit,      Behind,   Full) \
    T(cast,     Behind,   Full | HasCast) \
    T(accept,   Behind,   Full) \
    T(occl,     Brackets, Full | HasOcclusion) \
    /* the layers the filter brings along: LayerPresets.h has their values and both their forms */ \
    T(plate,    Whole,    0) \
    T(tail,     Whole,    0) \
    T(sticker,  Whole,    0) \
    T(extrude,  Whole,    0) \
    T(sweep,    Whole,    0) \
    T(marker,   Whole,    0) \
    /* tags of builds before r5.3.1-vmod, samples now (docs/samples) */ \
    T(smoke,    Gone,     0) \
    T(liquid,   Gone,     0) \
    T(ink,      Gone,     0)

enum TagId
{
    Tag_none, // no tag of the filter's: an unknown name, or a tag of the script's own
#define VSFM_TAG_ID(name, value, flags) Tag_##name,
    VSFM_TAGS(VSFM_TAG_ID)
#undef VSFM_TAG_ID
};

static_assert(Tag_4c == Tag_1c + 3 && Tag_4a == Tag_1a + 3 && Tag_4vc == Tag_1vc + 3 && Tag_4va == Tag_1va + 3 &&
              Tag_4img == Tag_1img + 3 && Tag_4noise == Tag_1noise + 3, "four tags of a kind stay together");

struct TagRow
{
    const wchar_t* name;
    int length;
    TagId id;
    TagValue value;
    unsigned flags;

    bool Begins(const wchar_t* s) const { return *s == *name && !wcsncmp(s, name, length); }
};

const int kRows = 1
#define VSFM_TAG_ONE(name, value, flags) + 1
    VSFM_TAGS(VSFM_TAG_ONE);
#undef VSFM_TAG_ONE

// the rows, a tag's at its id
inline const TagRow (&Table())[kRows]
{
    static const TagRow rows[] =
    {
        {L"", 0, Tag_none, Whole, 0},
#define VSFM_TAG_ROW(name, value, flags) {L"" #name, sizeof(#name) - 1, Tag_##name, value, flags},
        VSFM_TAGS(VSFM_TAG_ROW)
#undef VSFM_TAG_ROW
    };
    return rows;
}

// the tag of this name and no other
inline TagId Named(const wchar_t* name)
{
    for(const TagRow& r : Table())
        if(r.Begins(name) && !name[r.length]) return r.id;
    return Tag_none;
}

// the row a tag in the short form is read by, where a value may stand right behind the name: of those the text begins with,
// the longest (\fscx120 is \fscx, not \fsc or \fs)
inline const TagRow& Beginning(const wchar_t* text)
{
    const TagRow* best = Table();
    for(const TagRow& r : Table())
        if(r.value != Whole && r.length > best->length && r.Begins(text)) best = &r;
    return *best;
}

}
}
