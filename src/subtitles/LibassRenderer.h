#pragma once

#include <vector>
#include "STS.h"
#include "../subpic/ISubPic.h"

// A script drawn by libass instead of this filter's own renderer: a choice made for the whole script, for plain ASS and
// subtitles in other formats. libass knows none of this filter's own tags. The script object still reads the script (its
// styles, lines and times are what hosts ask it for); here it is handed on to libass and its pictures are drawn.
// (The idea of libass as one renderer among others, chosen by name, is from Masaiki's fork of xy-VSFilter, branch
// xysubfilter_libass.)

struct ass_library;
struct ass_renderer;
struct ass_track;

class CLibassRenderer
{
    ass_library* m_library;
    ass_renderer* m_renderer;
    ass_track* m_track;

    std::vector<char> m_text;   // the script as it is in its file, in UTF-8, until libass has read it; empty: not ASS
    bool m_fromText;            // the track's styles are those of the file, not made from the script object's
    bool m_stale;               // the track must be made anew
    size_t m_given;             // how many of the script object's lines the track has
    size_t m_inText;            // how many of them were in the file
    bool m_again;               // the lines must be given from the first on

    CSize m_frame;
    CRect m_video;
    CSize m_storage;

    bool Start();
    void Stop();
    bool MakeTrack(CSimpleTextSubtitle& sts);
    void GiveLines(CSimpleTextSubtitle& sts, double fps);

    CLibassRenderer(const CLibassRenderer&);
    CLibassRenderer& operator = (const CLibassRenderer&);

public:
    CLibassRenderer();
    ~CLibassRenderer();

    // the script object was emptied
    void Clear();
    // it has read this ASS file, count lines of it
    void SetFile(LPCTSTR path, size_t count);
    // its styles changed, or its lines were taken away (a seek in a film whose subtitles come line by line); count: those left
    void Changed(size_t count);

    // memory ran short: what libass keeps between frames may lack something
    void Forget();

    // The frame at rt onto spd, as CRenderedTextSubtitle::Render draws: S_OK if something was drawn, within bbox.
    // black: every picture in black (what the HDR pass asks of lines without light of their own). film: the size of the
    // video itself, where spd shows it in another; zeros: it is that of spd.
    HRESULT Render(CSimpleTextSubtitle& sts, SubPicDesc& spd, REFERENCE_TIME rt, double fps, bool black, RECT& bbox, CSize film);
};
