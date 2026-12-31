#pragma once
#include <deque>
#include <functional>
#include <memory>
#include "Rasterizer.h"

// The work of a frame, written down. While a list lives on the thread that draws, Rasterizer::Draw puts each piece of a
// word into it in place of drawing it, and what comes between the pieces goes in too (Then). WorkOff draws all of it, in
// the order in which it was written, just as it would have been drawn at once.
//
// The one rule: whoever is about to change or read what a waiting entry needs works the list off first. A word that is
// painted again may leave its bitmaps to the list (Rasterizer::Lend), so that is no such change.
//
// A frame has a list when the GPU draws it (CanvasClient.h). The others have none, as what stands ready early can then be drawn
// early. The environment variable VSFILTERMOD_LIST gives one to all: 1 uses it, `trace` also writes for each frame
// how many entries there were and how often and why it was worked off before the end.
class DrawList
{
public:
    enum Reason { End, Layers, Video, SoftClip, Drawings, Caster, Memory, Reasons };

    // what holds on the thread while an entry is drawn
    struct Around
    {
        float hdrPass;   // Rasterizer::s_hdrPass
        bool isolated;   // SetBlendIsolated
        CRect* glow;     // SetGlowBox
        void Set() const;
        static Around Now();
    };

    // a piece of a word: what Rasterizer::Draw was given
    struct Piece
    {
        Rasterizer* word;
        std::shared_ptr<Rasterizer::Bitmaps> stamp; // the word's bitmaps as they are for this piece
        SubPicDesc to;
        CRect clip;
        BYTE* mask;
        CPoint at;
        DWORD colours[6];
        bool body, border;
        int typ;
        MOD_GRADIENT paint;
        MOD_MOVEVC maskAt;
        MOD_BLEND blend;
        unsigned dither;
        std::shared_ptr<const vsfm::made::Scene> made; // Rasterizer::s_madeScene
    };

    struct Entry
    {
        Around around;
        bool newLine;                  // the first of a line (see NextLine)
        std::unique_ptr<Piece> piece;  // or else
        std::function<void()> then;
        std::function<bool(vsfm::gpu::CanvasHost&)> onCanvas; // or that on the GPU, if it can. False: not now
        std::unique_ptr<SubPicDesc> onto; // where that draws, if it can come first
        const char* OffCanvas() const;
    };

    // of this thread, NULL: there is none, and all is drawn at once
    static DrawList* Current();
    // while it is there, all is drawn at once, though there is one
    class Pause
    {
        DrawList* const was;
        Pause(const Pause&);
        Pause& operator=(const Pause&);
    public:
        Pause();
        ~Pause();
    };
    static bool Wanted();

    // lineBegins: what is to be done before the first piece of a line is drawn
    explicit DrawList(std::function<void()> lineBegins);
    ~DrawList();

    // false: the piece cannot wait; it is to be drawn now, and what was waiting has been
    bool Put(Rasterizer& word, const SubPicDesc& to, const CRect& clip, BYTE* mask, CPoint at, const DWORD* colours, bool body,
             bool border, int typ, const MOD_GRADIENT& paint, const MOD_MOVEVC& maskAt, MOD_BLEND blend, unsigned dither);
    void Then(std::function<void()> what, std::function<bool(vsfm::gpu::CanvasHost&)> onCanvas = nullptr,
              const SubPicDesc* onto = nullptr);
    void NextLine();
    void WorkOff(Reason why);
#if VSFM_WEB_CANVAS
    // A matte is about to be read: what waits for its picture alone is drawn now, and the frame goes on waiting
    void Early(const void* matte);
#endif
    void Drop(); // forgets all, as nothing of it is wanted any more
    void Left(long long bytes) { m_left += bytes; } // a word has left bitmaps of so many bytes to it

private:
    std::deque<Entry> m_entries;
    std::function<void()> m_lineBegins;
    bool m_newLine;
    std::shared_ptr<const vsfm::made::Scene> m_made; // the line's
    const vsfm::made::Scene* m_madeOf;
    long long m_left;
    size_t m_pieces, m_others, m_direct;
    unsigned m_early[Reasons];
    bool m_alone; // nothing of the frame has been drawn yet
    DrawList* const m_was;

    DrawList(const DrawList&);
    DrawList& operator=(const DrawList&);
    Entry& Add();
#if VSFM_WEB_CANVAS
    std::vector<const void*> m_read; // the mattes that waiting pieces will read
#endif
    static vsfm::gpu::CanvasHost* OnCanvas(const std::deque<Entry>& work);
};
