#pragma once

#include "Rasterizer.h"

#if defined(_VSMOD) && !defined(_LUA)
struct SolidBody
{
    const Rasterizer* word = nullptr;
    CPoint at;
    CRect clip;
    DWORD color;
};

struct ParticleImage
{
    const BYTE* src;
    int x, y, w, h;
    DWORD color, outline;
    bool fillOutline;
    struct Inset { BYTE left, top, right, bottom; } trim = {};
};

void DrawParticles(SubPicDesc& spd, CRect& bbox, const ParticleImage* images, size_t count, bool dynamic = false);
void DrawSolidRun(SubPicDesc& spd, CRect& bbox, const SolidBody* bodies, size_t count);
#endif

#if defined(_M_X64) && !defined(VMOD_CSRI) && !defined(__EMSCRIPTEN__) && !defined(VSFM_DISABLE_PLAIN_BATCH)
#define VSFM_PLAIN_BATCH
#include <memory>
// Borrow only the word's own coverage, never a PieceDraw temporary.
// One queue per ordered draw walk. Workers only see its immutable rows.
class PlainBatch
{
    static thread_local PlainBatch* active;
    struct Piece
    {
        const BYTE* mask;
        const BYTE* coverage;
        DWORD* dst;
        int top, w, h, step, split;
        DWORD first, second;
        bool body;
        const vsfm::RimRow* rim;
        int origin;
    };
    // Long runs can follow a large background and many contours. Keep
    // the original stack budget and grow only when the next piece arrives.
#ifdef VSFM_DISABLE_MEDIUM_RUNS
    enum { Inline = 128, Limit = Inline, SolidLimit = 32 };
#else
    enum { Inline = 192, Limit = 1536, SolidLimit = 1024 };
#endif
    Piece local[Inline];
    std::unique_ptr<Piece[]> overflow;
    Piece* pieces = local;
    int capacity = Inline;
    Piece& Append();
    const SubPicDesc& frame;
    int count = 0, top, bottom = 0;
    long long pixels = 0;
    void Rows(int first, int last) const;
public:
    PlainBatch(const SubPicDesc& spd, bool enable);
    ~PlainBatch();
    PlainBatch(const PlainBatch&) = delete;
    PlainBatch& operator=(const PlainBatch&) = delete;
    static PlainBatch* Current() { return active; }
    static void BeforeWrite(const BYTE* mask, bool parallel = false);
    bool Add(const RasterizerNfo& info, const BYTE* mask, bool body, DWORD first, DWORD second,
             const vsfm::RimRow* rim, bool full);
    bool Solids(const SubPicDesc& spd, CRect& box, const SolidBody* bodies, size_t n);
    void Flush(bool parallel = true);
    void Finish();
};
#endif

#if defined(__EMSCRIPTEN__) || (defined(VMOD_CSRI) && defined(_M_X64))
#define VMOD_PLAIN_BATCH
class COverlayGetter;
// Batch consecutive plain pieces of the same frame. Each strip replays
// the original order, including overlapping shadows and karaoke splits.
class PlainBatch
{
    struct Paint
    {
        uint64_t mask;
        int left, top, w, h, offset, split;
        DWORD first, second;
        bool body;
    };
    struct Piece : Paint
    {
        const BYTE* coverage;
        DWORD* dst;
        int pitch, step;
        const vsfm::RimRow* rim;
        int origin;
    };
#ifdef __EMSCRIPTEN__
    static constexpr int CacheLimit = 256;
    // One DWORD per scanline, only for unwrapped vertical colours.
    // split == -1 stores the first row index in Paint::first.
    static constexpr int MaxRowColors = 4096;
    std::unique_ptr<DWORD[]> rowColors;
    int colorCount = 0;
#endif
#if defined(__EMSCRIPTEN__)
    // A pristine presenter can still submit dense scatter as coverage.
    // Keep 2,048 paints plus a solid base and the flush boundary on the
    // existing Wasm stack. Atlas checks the per-cell and byte limits.
    static constexpr int Limit = 2048 + 2;
#elif defined(VMOD_NATIVE_REGION)
    static constexpr int Limit = 1536;
#else
    static constexpr int Limit = 768;
#endif
#ifdef VMOD_NATIVE_REGION
    // Keep the existing stack bound. Only a dense overlay may opt into
    // a longer queue, leaving space for an opaque base and a flush slot.
    static constexpr int Extended = 2048 + 2;
    Piece local[Limit];
    std::unique_ptr<Piece[]> overflow;
    Piece* pieces = local;
    int capacity = Limit;
#else
    Piece pieces[Limit];
    static constexpr int capacity = Limit;
#endif
    int count = 0, top = INT_MAX, bottom = 0;
    int64_t pixels = 0;
    inline static thread_local PlainBatch* active = nullptr;
#ifdef __EMSCRIPTEN__
    template<bool Packed=false, bool Strip=false>
    void Rows(int first, int last, int from=0, int until=INT_MAX, DWORD* strip=nullptr) const;
#else
    void Rows(int first, int last, int from=0, int until=INT_MAX) const;
#endif
#ifdef __EMSCRIPTEN__
    bool Reuse(int packedHeight=0) const;
    SubPicDesc::Packed* packedTarget = nullptr;
    // Split -5 means one normal colour with an alpha matte. The only
    // allowed source is a closed group in the same ordered frame.
    static constexpr int MaskedBody = -5;
    const Rasterizer::GroupLayer* matte = nullptr;
    CRect matteBox;
    bool hasMatte = false;
    vsfm::RimRow MatteRow(int y) const;
    bool pristine = true;
    bool SolidBase(int w, int h) const;
    bool Atlas(DWORD* frame, int w, int h, DWORD base) const;
    bool Tiles(DWORD* frame, int w, int h, DWORD base) const;
    bool Pack(const SubPicDesc& spd, CRect box);
    bool Stream(DWORD* out, int w, int h, bool& stroke) const;
    bool Masks(DWORD* out, int w, int h) const;
#else
#ifdef VMOD_NATIVE_REGION
    SubPicDesc::RegionPass* region = nullptr;
    bool pristine = true;
    bool deferredOverlay = false;
#endif
    vmod::FrameBackup* backup = nullptr;
    const void* surface = nullptr;
#endif
    void Clear();
public:
#ifdef __EMSCRIPTEN__
    PlainBatch(const SubPicDesc& spd, bool enable, bool waitForMask=false);
    void BeginMatte(const Rasterizer::GroupLayer& layer, CRect box);
    bool AddMatte(const RasterizerNfo& info, COverlayGetter& getter);
#else
    PlainBatch() = default;
    void Start(const SubPicDesc& spd, bool enable);
    void Commit();
#endif
    ~PlainBatch();
    PlainBatch(const PlainBatch&) = delete;
    PlainBatch& operator=(const PlainBatch&) = delete;
    static PlainBatch* Current() { return active; }
    static void BeforeWrite();
    bool Pending() const { return count!=0; }
#if defined(VMOD_NATIVE_REGION) || defined(__EMSCRIPTEN__)
    bool Solids(const SubPicDesc& spd, CRect& box, const SolidBody* bodies, size_t n);
#endif
#ifdef VMOD_NATIVE_REGION
    void FinishRegion(const SubPicDesc& spd, const CRect& box);
    void StartOverlay(const SubPicDesc& spd, size_t lines);
    bool CommitOpaque(const SubPicDesc& spd, SubPicDesc::RegionPass& pass, void* output);
#endif
    bool Add(const RasterizerNfo& info, bool body, DWORD first, DWORD second, uint64_t* id, bool full,
             const vsfm::RimRow* rim);
    void Flush();
#ifdef __EMSCRIPTEN__
    bool AddVertical(const RasterizerNfo& info, COverlayGetter& getter);
    bool AddLocalBlend(const RasterizerNfo& info, DWORD ink, bool body);
    void Finish(const SubPicDesc* spd=nullptr, const CRect* box=nullptr);
#else
    void Finish();
#endif
};
#endif

// Overlay mixer
class COverlayGetter
{
public:
    COverlayGetter() {}
    virtual ~COverlayGetter() {}

    virtual DWORD getcolor1(int x, int y) { return 0; }
    virtual DWORD getcolor2(int x, int y) { return 0; }
#ifdef _VSMOD
    // the same for \dither: blue, green, red and opacity, 0 to 255, as finely as they are known
    virtual void fine1(int x, int y, float c[4]) { spread(getcolor1(x, y), c); }
    virtual void fine2(int x, int y, float c[4]) { spread(getcolor2(x, y), c); }
    static void spread(DWORD p, float c[4]) { for (int k = 0; k < 4; k++) c[k] = (float)((p >> (8 * k)) & 0xff); }
#endif
    // worth spreading over threads: colour computed per pixel
    virtual bool costly() { return false; }
    // getcolor1 and getcolor2 each give one colour wherever they are asked
    virtual bool plain() { return false; }
#ifdef _VSMOD
    // Colours made from a video that is not at hand (Scene::late): over() then tells what the colour takes of a pixel of
    // the video and what it adds to that, each as blue, green and red from 0 to 1 and times the opacity, for a pixel that
    // is covered whole. add[3]: the opacity. second: of the second colour
    virtual bool late() { return false; }
    virtual void over(int x, int y, bool second, float add[4], float takes[3]) {}
    // the pixel it takes that of: the one of the picture before the line
    virtual DWORD under(int x, int y) { return 0xff000000; }
    // Only an unwrapped gradient can supply a direct span of its first fill.
    virtual MOD_GRADIENT* gradient(int& slot) { return nullptr; }
#endif
};

// Colours, one behind another: each getter below that changes the colours of another one owns it
typedef std::unique_ptr<COverlayGetter> Colours;

// Solid color
class COverlayColor : public COverlayGetter
{
private:
    DWORD c1, c2;

public:
    COverlayColor(DWORD color1, DWORD color2) { c1 = color1; c2 = color2; }

    DWORD getcolor1(int x, int y) { return c1; }
    DWORD getcolor2(int x, int y) { return c2; }
    bool plain() { return true; }
};

#ifdef _VSMOD
class COverlayMixer;
// \mbord: each difference between successive coverage masks is one ring. Mix
// their colours once, so neither a fade nor a translucent ring builds up opacity.
class COverlayBorders : public COverlayGetter
{
    Colours in;
    const BYTE* src;
    const BYTE* edge[MOD_BORDERS::Max];
    DWORD color[MOD_BORDERS::Max];
    int n, width, height, pitch;
    bool body;
    size_t offset(int x, int y) const;

public:
    // light: the share of each ring's light in the HDR passes, or NULL
    COverlayBorders(Colours inner, const RasterizerNfo& info, bool withBody, const float* light = NULL);
    bool DrawSolid(COverlayMixer& mixer);
    DWORD getcolor1(int x, int y);
    DWORD getcolor2(int x, int y) { return getcolor1(x, y); }
    void fine1(int x, int y, float c[4]);
    void fine2(int x, int y, float c[4]) { fine1(x, y, c); }
    bool costly() { return true; }
    bool late() { return in->late(); }
    void over(int x, int y, bool second, float add[4], float takes[3]);
    DWORD under(int x, int y) { return in->under(x, y); }
};

// Gradient Color
class COverlayGradient : public COverlayGetter
{
private:
    MOD_GRADIENT mod_grad;
    int type;

public:
    COverlayGradient(MOD_GRADIENT m, int typ) { mod_grad = m; type = typ; }
    MOD_GRADIENT* gradient(int& slot) override { slot = type; return &mod_grad; }

    DWORD getcolor1(int x, int y) { return mod_grad.getmixcolor(x, y, type); }
    DWORD getcolor2(int x, int y) { return mod_grad.getmixcolor(x, y, 1); }
    void fine1(int x, int y, float c[4]) { mod_grad.mixfine(x, y, type, c); }
    void fine2(int x, int y, float c[4]) { mod_grad.mixfine(x, y, 1, c); }
    bool costly() { return true; }
};

// \mask: another getter's colours through the line's noise matte
class COverlayMasked : public COverlayGetter
{
private:
    Colours in;
    MOD_GRADIENT mod_grad;

public:
    COverlayMasked(Colours inner, MOD_GRADIENT m) : in(std::move(inner)) { mod_grad = m; }
    bool DrawPlainMask(RasterizerNfo* info, bool body, bool rangesOnly = false);
#ifdef __EMSCRIPTEN__
    bool FlatInk(bool second, DWORD& ink) const
    {
        if(!in->plain() || in->late()) return false;
        ink = second ? in->getcolor2(0,0) : in->getcolor1(0,0);
        return true;
    }
#endif

    DWORD getcolor1(int x, int y) { return mod_grad.applymask(in->getcolor1(x, y), x, y); }
    DWORD getcolor2(int x, int y) { return mod_grad.applymask(in->getcolor2(x, y), x, y); }
    void fine1(int x, int y, float c[4]) { in->fine1(x, y, c); mod_grad.maskfine(c, x, y); }
    void fine2(int x, int y, float c[4]) { in->fine2(x, y, c); mod_grad.maskfine(c, x, y); }
    bool costly() { return true; }
    bool late() { return in->late(); }
    void over(int x, int y, bool second, float add[4], float takes[3]);
    DWORD under(int x, int y) { return in->under(x, y); }
};

// the script's own tags on a fill: another getter's colours changed by their formulas, all at once when it is made (the
// other one is not needed after that). fade: the line's, which the other getter leaves out and which is put on what comes out
class COverlayMade : public COverlayGetter
{
private:
    int width, height;
    std::unique_ptr<DWORD[]> colours;
    std::unique_ptr<unsigned short[]> fine; // with \dither, instead: red, green, blue and opacity, 65535 the most
    std::unique_ptr<unsigned short[]> white; // late: there `fine` is over a black video, and this over a white one
    float whole;                             // ... and what the fade leaves of both
    const unsigned int* before;              // the picture before the line, from the first pixel on
    ptrdiff_t beforePitch;

public:
    COverlayMade(COverlayGetter& in, const RasterizerNfo& info, const vsfm::made::Scene& scene,
                 const vsfm::made::Word& word, int fill, int fade);
    bool film; // its colours are made from those of the video that is at hand

    DWORD getcolor1(int x, int y);
    DWORD getcolor2(int x, int y) { return getcolor1(x, y); }
    void fine1(int x, int y, float c[4]);
    void fine2(int x, int y, float c[4]) { fine1(x, y, c); }
    bool late() { return white != NULL; }
    void over(int x, int y, bool second, float add[4], float takes[3]);
    DWORD under(int x, int y) { return before[beforePitch * (height - 1 - y) + x]; }
};

// the HDR pass: another getter's colours times k, their alpha kept
class COverlayScaled : public COverlayGetter
{
private:
    Colours in;
    int k, k2; // 0..256, for the first colour and the second

    static DWORD scale(DWORD c, int k)
    {
        return (c & 0xff000000) | ((((c >> 16) & 0xff) * k >> 8) << 16) | ((((c >> 8) & 0xff) * k >> 8) << 8)
               | ((c & 0xff) * k >> 8);
    }
    static void scale(float c[4], int k) { for (int j = 0; j < 3; j++) c[j] *= k / 256.0f; }

public:
    COverlayScaled(Colours inner, float factor) : in(std::move(inner)) { k = k2 = (int)(factor * 256 + 0.5f); }
    COverlayScaled(Colours inner, float factor1, float factor2) : in(std::move(inner))
    {
        k = (int)(factor1 * 256 + 0.5f);
        k2 = (int)(factor2 * 256 + 0.5f);
    }

    DWORD getcolor1(int x, int y) { return scale(in->getcolor1(x, y), k); }
    DWORD getcolor2(int x, int y) { return scale(in->getcolor2(x, y), k2); }
    void fine1(int x, int y, float c[4]) { in->fine1(x, y, c); scale(c, k); }
    void fine2(int x, int y, float c[4]) { in->fine2(x, y, c); scale(c, k2); }
    bool costly() { return in->costly(); }
    bool plain() { return in->plain(); }
    bool late() { return in->late(); }
    DWORD under(int x, int y) { return in->under(x, y); }
    void over(int x, int y, bool second, float add[4], float takes[3])
    {
        in->over(x, y, second, add, takes);
        for (int j = 0; j < 3; j++) add[j] *= (second ? k2 : k) / 256.0f;
    }
};

// The HDR passes, for colours made from those of the video: the light of the video in them is not the line's and stays
// as it is, and only what the line adds goes times k. in: the colours; bare: the same made over a black video, which is
// what the line adds
class COverlayOfVideo : public COverlayGetter
{
private:
    Colours in;
    Colours bare;
    float less; // 1 - k

    void keep(float c[4], const float b[4]) const
    {
        const float q = c[3] > 0 ? less * b[3] / c[3] : 0;
        for (int j = 0; j < 3; j++) c[j] = min(max(c[j] - b[j] * q, 0.0f), 255.0f);
    }
    static DWORD whole(const float c[4])
    {
        return (DWORD)(c[3] + 0.5f) << 24 | (DWORD)(c[2] + 0.5f) << 16 | (DWORD)(c[1] + 0.5f) << 8 | (DWORD)(c[0] + 0.5f);
    }

public:
    COverlayOfVideo(Colours colours, Colours over_black, float k) : in(std::move(colours)), bare(std::move(over_black)) { less = 1 - k; }

    DWORD getcolor1(int x, int y) { float c[4]; fine1(x, y, c); return whole(c); }
    DWORD getcolor2(int x, int y) { float c[4]; fine2(x, y, c); return whole(c); }
    void fine1(int x, int y, float c[4]) { float b[4]; bare->fine1(x, y, b); in->fine1(x, y, c); keep(c, b); }
    void fine2(int x, int y, float c[4]) { float b[4]; bare->fine2(x, y, b); in->fine2(x, y, c); keep(c, b); }
    bool costly() { return in->costly(); }
};

// \light: another getter's colours on a lit \3d card. One that is only asked about the light (by glass and rays) has none
class COverlayLit : public COverlayGetter
{
private:
    Colours in;
    Lit3D lit;
    std::vector<Light3D> lights; // the frame's lights of the card's scene
    std::vector<std::vector<const Caster3D*> > casters; // for each light, the cards that may shade the card from it
    double left, bottom;         // screen position of the getter's column 0 and row 0
    double shine;                // the specular exponent
    DWORD light(DWORD c, int x, int y) const;
    void light(const double base[3], int x, int y, double q[3]) const; // red, green, blue, 0 to 1 (and more, lit)
    void lightFine(float c[4], int x, int y) const;
    void at(double u, double v, double P[3], double V[3], double N[3]) const;
    void facing(const double P[3], double V[3], double N[3]) const;
    double shadow(size_t i, const double P[3], const double Lp[3]) const;
    bool project(const double Q[3], double& u, double& v, double& zc) const;

public:
    COverlayLit(Colours inner, const Lit3D& l, const MOD_GRADIENT& m, const Rasterizer* self);
    COverlayLit(const COverlayLit& of); // the card and its lights without any colours, for glass that is drawn later

    DWORD getcolor1(int x, int y) { return light(in->getcolor1(x, y), x, y); }
    DWORD getcolor2(int x, int y) { return light(in->getcolor2(x, y), x, y); }
    void fine1(int x, int y, float c[4]) { in->fine1(x, y, c); lightFine(c, x, y); }
    void fine2(int x, int y, float c[4]) { in->fine2(x, y, c); lightFine(c, x, y); }
    bool costly() { return true; }

    // \blend(glass) on a lit card: the light on its bevel at the getter's column x, row y, red green blue
    struct GlassLight
    {
        double body[3];    // the base colour times this is the glass's own colour, lit
        double spec[3];    // specular light (times the base by \mat's metal)
        double rim[3];     // the lights' colour reflected on the bevel's slopes
        double through[3]; // light from behind the card passing through it (tinted by the base)
        double metal;
    };
    // In two steps, as a pixel of the bevel is lit at several places: first what does not depend on the bevel's slope
    // (the point of the card, the way to each light that reaches it), then the light for one slope. The shadows on
    // the point are looked for when the first slope needs them.
    struct GlassPoint
    {
        struct Reach { size_t i; double Ld[3], att, back; bool thru; int shadow; };
        struct Hit { double p[3]; int y = -1; };
        std::vector<Hit> hits;
        double P[3], V[3], N0[3], A[3], B[3], la, lb, amb[3];
        std::vector<Reach> reach;
    };
    void glassPoint(int x, int y, GlassPoint& q) const;
    void glassLight(GlassPoint& q, double hu, double hv, double rim, GlassLight& g) const;

    // \rays: light i of the scene, where it is seen on the frame and its colour times its intensity (red, green,
    // blue); false for an ambient light or one the camera cannot see
    size_t lightCount() const { return lights.size(); }
    // For glass on the GPU (GlassClient.cpp), which has no shadows and not all lenses: the card as 30 numbers, and each
    // light as 16
    bool shaded() const;
    int lens() const { return lit.lens; }
    void numbers(double card[30], std::vector<double>& lamps) const;
    bool raySource(size_t i, double& u, double& v, double rgb[3]) const;
    // \rays: how much of light i reaches the card from behind at the getter's column x, row y (0 from the front)
    double rayLight(size_t i, int x, int y) const;
    // The same as numbers, for a getter of so many rows, which rays.comp takes. False: not under this lens
    enum { RayNumbers = 32 };
    bool rayNumbers(size_t i, int rows, float to[RayNumbers]) const;
};

// \dof and \shutter: the colours of a card as its lens and its moves make them, all at once when they are made (SoftColours)
class COverlaySoft : public COverlayGetter
{
public:
    int width, height;
    std::unique_ptr<unsigned short[]> colours; // red, green, blue and opacity, 65535 the most, from the top
    // late: what over() gives (seven to a pixel), and the colours they come from, which begin at column dx, row dy
    std::unique_ptr<float[]> parts;
    Colours in;
    int inHeight, dx, dy;

    COverlaySoft(int w, int h) : width(w), height(h), inHeight(0), dx(0), dy(0) {}
    size_t at(int x, int y) const
    {
        x = x < 0 ? 0 : x < width ? x : width - 1;
        y = y < 0 ? 0 : y < height ? y : height - 1;
        return (size_t)width * (height - 1 - y) + x;
    }
    DWORD getcolor1(int x, int y)
    {
        const unsigned short* const p = &colours[at(x, y) * 4];
        return (DWORD)((p[3] + 128) / 257) << 24 | ((p[0] + 128) / 257) << 16 | ((p[1] + 128) / 257) << 8 | (p[2] + 128) / 257;
    }
    DWORD getcolor2(int x, int y) { return getcolor1(x, y); }
    void fine1(int x, int y, float c[4])
    {
        const unsigned short* const p = &colours[at(x, y) * 4];
        for (int k = 0; k < 4; k++) c[k] = p[k < 3 ? 2 - k : 3] * (1 / 257.0f);
    }
    void fine2(int x, int y, float c[4]) { fine1(x, y, c); }
    bool late() { return parts != NULL; }
    void over(int x, int y, bool second, float add[4], float takes[3])
    {
        const float* const p = &parts[at(x, y) * 7];
        for (int k = 0; k < 4; k++) add[k] = p[k];
        for (int k = 0; k < 3; k++) takes[k] = p[4 + k];
    }
    DWORD under(int x, int y) { return in->under(x - dx, inHeight - 1 - (height - 1 - y - dy)); }
};

// Clip mask
class COverlayAlpha : public COverlayGetter
{
private:
    RasterizerNfo& info;
    bool underBody, matte;

public:
    COverlayAlpha(RasterizerNfo& i, bool under, bool mask) : info(i), underBody(under), matte(mask) {}
#if defined(_M_X64)
    bool Simple() const
    {
        const auto& c = info.mod_vc;
        if(matte || underBody || c.hfull!=info.h || c.spd.cx!=info.fw || c.spd.cy!=info.fh ||
           c.curpos.x!=info.fx || c.curpos.y!=info.fy || info.fx<0 || info.fy<0 ||
           info.w>info.fw-info.fx || info.h>info.fh-info.fy) return false;
        if(!c.feather) return c.alphamask!=nullptr;
        return !c.alphamask && c.feather->x.size()==size_t(info.fw) && c.feather->y.size()==size_t(info.fh);
    }
#endif

    DWORD getcolor1(int x, int y)
    {
        // (y counts the rows below this one, GetAlphaValue counts this one too. From Masaiki's fork of VSFilterMod, 14ec2a76)
        DWORD a = info.mod_vc.GetAlphaValue(x, y + 1);
        if(matte && a)
        {
            double t[3];
            info.mod_grad.matte(x, y, t);
            a = (DWORD)(a * t[0] + 0.5);
        }
        if(!underBody || !a || a == kCovered) return a;

        // The opaque fill normally covers the middle of the border. With a mask m it
        // covers m*f instead of f. Leave m*(1-f) of the border after the fill is drawn,
        // keeping the antialiasing at the joint and no border colour inside the letters.
        const DWORD f = info.src[2 * ((size_t)(info.h - 1 - y) * info.overlayp + x)];
        const DWORD den = kCovered * kCovered - a * f;
        return (a * (kCovered - f) * kCovered + den / 2) / den;
    }
    DWORD getcolor2(int x, int y) { return getcolor1(x, y); }
};
#endif

#if defined(_VSMOD) && (defined(_M_X64) || defined(__wasm_simd128__))
bool DrawFlatRim(const RasterizerNfo& info, COverlayGetter& color, bool body, const vsfm::RimRow* rows, bool flat, bool edgesOnly);
#endif

#ifdef VMOD_NATIVE_REGION
bool DrawUnderlayGradient(const RasterizerNfo& info, COverlayGetter& color, SubPicDesc::RegionPass& pass);
#endif

#if defined(VMOD_CSRI) && defined(_M_X64)
bool DrawPlainVideo(const RasterizerNfo& info, COverlayGetter* color, bool body, vmod::FrameBackup& backup);
#endif

class COverlayMixer
{
protected:
    // Color of layers
    COverlayGetter* Color;

public:
    RasterizerNfo* Info;

    COverlayMixer(RasterizerNfo* Info, COverlayGetter* Color);

    // Mixer
    virtual void PixMix(DWORD* dst, DWORD color, BYTE alpha, MOD_BLEND mod_blendMode);
    virtual DWORD SafeSubstract(DWORD a, DWORD b);

    virtual void Draw(bool Body);
};

class COverlayMixerSSE2 : public COverlayMixer
{
protected:

public:
    COverlayMixerSSE2(RasterizerNfo* Info, COverlayGetter* Color) : COverlayMixer(Info, Color) {}

    void PixMix(DWORD* dst, DWORD color, BYTE alpha, MOD_BLEND mod_blendMode);
    DWORD SafeSubstract(DWORD a, DWORD b);
};

// Mix with clip
template<class T> class COverlayAlphaMixer : public T
{
private:
    using T::Info;
    using T::Color;
    using T::PixMix;
    // Alpha of layers
    COverlayGetter* Alpha;

public:
    COverlayAlphaMixer(RasterizerNfo* Info, COverlayGetter* Color, COverlayGetter* Alpha)
        : T(Info, Color) {
        this->Alpha = Alpha;
    }

    void Draw(bool Body);
};

#ifdef _VSMOD
// The colours `of`, which are those of a card without its lens and its moves, for the piece `card` of it, as they come
// through both, for the piece `shown` of the word's bitmap. through: the part of the bitmap that takes; sharp: where on it
// the card without them lies; Body: as in COverlayMixer::Draw
// The colours of a card (of, asked by its own pixels) for the pixels of the piece that is seen: x and y as it counts them,
// the card's are dx and dy further, and past its edges they are those of the edge
class COverlayMoved : public COverlayGetter
{
    COverlayGetter& in;
    const int dx, dy, w, h;

public:
    COverlayMoved(COverlayGetter& of, int right, int up, int width, int height) : in(of), dx(right), dy(up), w(width), h(height) {}
    DWORD getcolor1(int x, int y) { return in.getcolor1(min(max(x + dx, 0), w - 1), min(max(y + dy, 0), h - 1)); }
    DWORD getcolor2(int x, int y) { return in.getcolor2(min(max(x + dx, 0), w - 1), min(max(y + dy, 0), h - 1)); }
    bool costly() { return in.costly(); }
    bool plain() { return in.plain(); }
};
Colours SoftColours(Colours of, const RasterizerNfo& card, const RasterizerNfo& shown, const CRect& through, CPoint sharp, bool Body,
                    const Rasterizer& word);
// \blend(glass): refracts the video behind the line by the slope of its coverage. now: it cannot wait (see below)
void DrawGlass(RasterizerNfo* Info, COverlayGetter* Color, COverlayGetter* Alpha, bool Body, const COverlayLit* Lit, bool now);
// A piece of glass on its way onto the picture. Its colours and its lights are beside it
struct GlassPiece
{
    DWORD* bits;                         // the picture
    int pitch, fw, fh;
    int fx, fy, w, h;                    // where on it
    float bend, light, bevel, body, hdr; // \glass's first four values, and the factor of the HDR pass
    double tilt;                         // the bevel's rise per pixel where it is steepest
    bool own;                            // the glass has a colour or light of its own
    bool group, share;                   // it goes into the layer of a \group; the picture's alpha tells what still shows
    const byte* cover;                   // w * h, 0 to kCovered

    CRect place() const { return CRect(CPoint(fx, fy), CSize(w, h)); }
    CRect reads() const                  // the part of the picture seen through it
    {
        const int m = (int)min(256.0f, fabs(bend) + 2.0f);
        return CRect(max(0, fx - m), max(0, fy - m), min(fw, fx + w + m), min(fh, fy + h + m));
    }
    int box() const;                     // the bevel is the coverage after three box passes each way: their radius,
    float rise() const;                  // and what makes a slope of the difference of two pixels
};
void DrawGlassPiece(const GlassPiece& g, COverlayGetter& Color, int sung, const COverlayLit* Lit);
// The piece, but for its coverage. False: there is nothing to see through it
bool GlassOf(const RasterizerNfo& Info, const COverlayLit* Lit, GlassPiece& g);
// \mask(name,front) of a group that is in the picture: the line goes between what of the matte is in front of it and what is
// behind; with behind and z, onto the matte's cards. deep: as in NoteDepth, or NULL
void DrawHeld(RasterizerNfo* Info, COverlayGetter* Color, COverlayGetter* Alpha, bool Body, MatteDepth* deep, int id);
// a piece that has been drawn into a layer that lines read by how far away it is: its card is the one of deep.planes[id]
void NoteDepth(RasterizerNfo* Info, COverlayGetter* Color, COverlayGetter* Alpha, bool Body, MatteDepth& deep, int id);
void DrawBloom(RasterizerNfo* Info, COverlayGetter* Color, COverlayGetter* Alpha, bool Body, const RECT& lim, RECT& out);
// For who draws a piece elsewhere (CanvasClient.cpp), as the mixers would: whether it has no more than two colours, and
// these; else one for each pixel that is covered, from the top left on; and what the clip leaves of each, 0 to 255
bool PlainColours(const RasterizerNfo& I, COverlayGetter& Color, bool clipped, DWORD two[2]);
void PieceColours(const RasterizerNfo& I, COverlayGetter& Color, bool clipped, bool Body, DWORD* out);
void PieceClip(const RasterizerNfo& I, COverlayGetter& Clip, bool Body, BYTE* out);
bool PieceBox(const RasterizerNfo& I, COverlayGetter* Clip, bool Body, RECT& box); // the pixels that are covered
bool PieceLights(const RasterizerNfo& I, COverlayGetter& Color, COverlayGetter* Clip, bool Body); // whether \bloom gets any light of it
void ModeTables(BYTE* out); // see canvas::Tables
// What the glow of \bloom takes of the picture and how it is spread, for the light of one piece or of several. The processor
// and the GPU both go by this, so that the same pieces share a glow and its levels lie in the same places.
struct GlowShape
{
    RECT lim;           // nothing outside is lit or seen
    float R, F;         // the radius, and how much each level has of the one before it
    int N;              // levels
    RECT box;           // around the pieces

    GlowShape(const MOD_GRADIENT& paint, const RECT& within, const RECT& piece);
    int kernel() const; // pixels to either side
    // what is worked on for a light in b. That of several pieces begins at a whole pixel of the coarsest level, counted
    // from the picture's corner: so the levels stay in place while the letters move
    RECT region(const RECT& b, bool several) const;
    // May the two be one? Not with a radius under 1: so narrow a blur does not hide the pixels of the wider levels, which
    // a light of its own takes along with it and a shared one leaves in place, so that moving letters would flicker
    bool like(const GlowShape& g) const;
    std::vector<float> weights() const; // of the blur, 2 x kernel() + 1 of them
    float share(int level) const;       // of the sum of all levels
    static double area(const RECT& r) { return r.right > r.left && r.bottom > r.top ? (double)(r.right - r.left) * (r.bottom - r.top) : 0; }
    static RECT both(const RECT& a, const RECT& b)
    {
        const RECT r = { min(a.left, b.left), min(a.top, b.top), max(a.right, b.right), max(a.bottom, b.bottom) };
        return r;
    }
};
// The rays of \rays from one source: where they can be, and the cells in which they are worked out. The processor and the GPU
// both go by this and by the next
struct RaysPlace
{
    int X0, Y0, bw, bh;     // where they can be, on the picture
    int f, cw, ch;          // f by f pixels to a cell, and how many cells
    double U, V;            // the source, in cells
    int cx0, cx1, ry0, ry1; // the pixels of the word that can send light into there
    int cr0, cr1;           // their rows of cells
    int ax0, ax1, ay0, ay1; // the cells around which there can be any light

    // lit: the pixels of the word that are covered; fx, fy: where its first one is on the picture. Z: 1 + the rays' length
    static CRect reach(const RECT& room, const RECT& lit, int fx, int fy, double u, double v, double Z);
    // whole: what reach gave. False: nothing to be seen
    bool make(const RECT& whole, const RECT& lit, int fx, int fy, double u, double v);
};
// The polar grid about the source
struct RaysPath
{
    bool inside;            // the source is among the light: the rays go all round
    double R0, th0, dth, K, Z;
    int nr, nt;             // steps of one cell along a ray from R0 on, and rays
    float L0;               // of the light at the source itself

    bool make(int cw, int ch, int ax0, int ay0, int ax1, int ay1, double U, double V, double Z);
    // the steps along a ray, the same for every ray, nr of each: from radius r(k) to r(k+1) = r(k) + 1 the sum is
    // L(k+1) = E L(k) + T0 a(k) + T1 a(k+1) - (W0 a(i) + W1 a(i+1) + W2 a(i+2)): what it had, now seen from
    // farther, plus the new step, less what passed below r / Z (i = I3(k))
    void steps(float* E, float* T0, float* T1, float* W0, float* W1, float* W2, int* I3) const;
};

const size_t kMostGlowHeld = (size_t)16 << 20; // of light that waits, floats

// Which of the glows that wait the light of g goes to: the one that it adds the least work to, if that is less than a glow
// of its own. Their number: none
template<class Glow> size_t GlowFor(const std::vector<Glow>& glows, const Glow& g)
{
    size_t to = glows.size();
    double least = GlowShape::area(g.region(g.box, false));
    for(size_t i = 0; i < glows.size(); i++)
    {
        if(!glows[i].like(g)) continue;
        const double more = GlowShape::area(g.region(GlowShape::both(glows[i].box, g.box), true)) - GlowShape::area(g.region(glows[i].box, glows[i].pieces.size() > 1));
        if(more <= least) { least = more; to = i; }
    }
    return to;
}

// While one of these lives, the glows drawn on its thread wait, so that several can be worked out as one. DrawGlows draws
// those that wait: before anything else is drawn or a picture is read, and at the end of the frame. DropGlows forgets
// them. What a glow touches is not known until then: SetGlowBox names the box that takes it in, for the glows to come.
// Glass waits too where the GPU draws it (GlassClient.h), but only until something is drawn or read in its place, so
// several lines of it go there at once. DrawGlass draws it: that which sees a pixel of area on the picture bits, and
// with it all other, or all there is. DrawGlows draws both, DrawGlowsAlone the glows and the glass that is under them
class GlowsWait
{
    void* was;
    GlowsWait(const GlowsWait&);
    GlowsWait& operator=(const GlowsWait&);
public:
    GlowsWait();
    ~GlowsWait();
};
void SetGlowBox(CRect* got);
CRect* GlowBox();
void DrawGlows();
void DrawGlowsAlone();
void DrawGlass(const void* bits = NULL, const RECT* area = NULL);
void DropGlows();
// For \rays, a word that a lens or a move smears: its coverage without them, two bytes a pixel, at box on its bitmap
struct SharpCard
{
    const byte* bits;
    CRect box;
    const Rasterizer* word;
};
// The light of such a word's rays, smeared as the word is: how much of what the frame has left to white each pixel of box
// gets, 0 to 1, a plane each for blue, green and red
struct RaysLight
{
    CRect box;
    float* plane[3];
    float gain;                     // times this (Rasterizer::SoftGain)
    void* store;

    RaysLight() : box(0, 0, 0, 0), gain(1), store(NULL) {}
    ~RaysLight();

private:
    RaysLight(const RaysLight&);
    RaysLight& operator=(const RaysLight&);
};
// Under: the frame where the piece is, w x h pixels, from before the piece was drawn. DrawRays draws the rays on it too.
// Or, with Card, nothing is drawn: the light goes to To, and LayRays draws it once the piece is on the frame
void DrawRays(RasterizerNfo* Info, COverlayGetter* Color, COverlayGetter* Alpha, bool Body, const RECT& lim,
              const COverlayLit* Lit, DWORD* Under, float HK, RECT& out, const SharpCard* Card = NULL, RaysLight* To = NULL);
void LayRays(const RasterizerNfo* Info, const RaysLight& of, const RECT& lim, const DWORD* Under, float HK, RECT& out);
// \group: a group's lines are drawn into a buffer of its own, where blend modes recolour only what the group
// holds (SetBlendIsolated); CompositeGroup puts the finished group onto dst
void SetBlendIsolated(bool on);
bool BlendIsolated();
// while it is set on the thread that draws, the picture's alpha is brought down by how much of the picture each pixel no
// longer shows, by blend modes, glass, glows and rays too; not set, these count their coverage or nothing. No colour changes
void SetBlendShare(bool on);
bool BlendShare();
bool LayerShares(); // the same for a group that goes onto the frame
// Whether something drawn on this thread since the last SetPictureRead(false) goes by the colours of the picture it is
// drawn on (a blend mode, glass, a glow, rays, a tag that reads the video): what was drawn is right on that picture
// alone. In a group a blend mode reads only what the group holds, which does not count; frame: the frame itself is read
#ifdef __EMSCRIPTEN__
void NoteLocalBlendRead();
bool OnlyLocalBlendRead();
#endif
void SetPictureRead(bool on);
void NotePictureRead(bool frame = false);
bool PictureRead();
// whether a tag of the script's own that reads the video can be drawn for a frame that is not at hand (Scene::late);
// grouped: into a \group, which keeps one number of what shows through it
bool CanBeLate(const vsfm::made::Tag& tag, bool grouped);
void CompositeGroup(void* dst, int dpitch, const DWORD* src, int spitch, const RECT& r, MOD_BLEND mode, bool hdrPass = false);
// a layer of the script's own (\~name~tag): its colours put onto spd inside the rectangles and the clip mask (NULL: none).
// fade: the line's, 0 to 255; light: the share of its light in the HDR passes, below 0: an ordinary render;
// matte: with the \mask(name) that covers the layer, or NULL; lens: the word, painted at `at`, whose lens and moves the layer
// goes through, or NULL
CRect DrawMadeLayer(SubPicDesc& spd, const vsfm::made::Use& use, const vsfm::made::Scene& scene, const vsfm::made::Word& word,
                    const CRect* clips, int nclips, BYTE* pAlphaMask, const MOD_MOVEVC& mod_vc, MOD_BLEND mode, int fade, float light,
                    const MOD_GRADIENT* matte, const Rasterizer* lens, CPoint at);
// whether a mode recolours what is below it rather than lying on it (normal) or adding light to it (add, scr)
bool BlendRecolours(MOD_BLEND mode);
#endif
