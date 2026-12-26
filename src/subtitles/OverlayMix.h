#pragma once

#include "Rasterizer.h"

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
    std::unique_ptr<COverlayGetter> in;
    const BYTE* src;
    const BYTE* edge[MOD_BORDERS::Max];
    DWORD color[MOD_BORDERS::Max];
    int n, width, height, pitch;
    bool body;
    size_t offset(int x, int y) const;

public:
    // light: the share of each ring's light in the HDR passes, or NULL
    COverlayBorders(COverlayGetter* inner, const RasterizerNfo& info, bool withBody, const float* light = NULL);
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

// \mask: another getter's colours through the line's noise matte (owns the getter it wraps)
class COverlayMasked : public COverlayGetter
{
private:
    COverlayGetter* in;
    MOD_GRADIENT mod_grad;

public:
    COverlayMasked(COverlayGetter* inner, MOD_GRADIENT m) { in = inner; mod_grad = m; }
    ~COverlayMasked() { delete in; }
    bool DrawPlainMask(RasterizerNfo* info, bool body);

    DWORD getcolor1(int x, int y) { return mod_grad.applymask(in->getcolor1(x, y), x, y); }
    DWORD getcolor2(int x, int y) { return mod_grad.applymask(in->getcolor2(x, y), x, y); }
    void fine1(int x, int y, float c[4]) { in->fine1(x, y, c); mod_grad.maskfine(c, x, y); }
    void fine2(int x, int y, float c[4]) { in->fine2(x, y, c); mod_grad.maskfine(c, x, y); }
    bool costly() { return true; }
    bool late() { return in->late(); }
    void over(int x, int y, bool second, float add[4], float takes[3]);
    DWORD under(int x, int y) { return in->under(x, y); }
};

// the script's own tags on a fill: another getter's colours changed by their formulas, all at once when it is made (owns
// the getter it wraps). fade: the line's, which the wrapped getter leaves out and which is put on what comes out
class COverlayMade : public COverlayGetter
{
private:
    COverlayGetter* in;
    const bool lent; // `in` is another's
    int width, height;
    std::unique_ptr<DWORD[]> colours;
    std::unique_ptr<unsigned short[]> fine; // with \dither, instead: red, green, blue and opacity, 65535 the most
    std::unique_ptr<unsigned short[]> white; // late: there `fine` is over a black video, and this over a white one
    float whole;                             // ... and what the fade leaves of both
    const unsigned int* before;              // the picture before the line, from the first pixel on
    ptrdiff_t beforePitch;

public:
    COverlayMade(COverlayGetter* inner, const RasterizerNfo& info, const vsfm::made::Scene& scene,
                 const vsfm::made::Word& word, int fill, int fade, bool lent = false);
    ~COverlayMade() { if (!lent) delete in; }
    bool film; // its colours are made from those of the video that is at hand

    DWORD getcolor1(int x, int y);
    DWORD getcolor2(int x, int y) { return getcolor1(x, y); }
    void fine1(int x, int y, float c[4]);
    void fine2(int x, int y, float c[4]) { fine1(x, y, c); }
    bool late() { return white != NULL; }
    void over(int x, int y, bool second, float add[4], float takes[3]);
    DWORD under(int x, int y) { return before[beforePitch * (height - 1 - y) + x]; }
};

// the HDR pass: another getter's colours times k, their alpha kept (owns the getter it wraps)
class COverlayScaled : public COverlayGetter
{
private:
    COverlayGetter* in;
    int k, k2; // 0..256, for the first colour and the second

    static DWORD scale(DWORD c, int k)
    {
        return (c & 0xff000000) | ((((c >> 16) & 0xff) * k >> 8) << 16) | ((((c >> 8) & 0xff) * k >> 8) << 8)
               | ((c & 0xff) * k >> 8);
    }
    static void scale(float c[4], int k) { for (int j = 0; j < 3; j++) c[j] *= k / 256.0f; }

public:
    COverlayScaled(COverlayGetter* inner, float factor) { in = inner; k = k2 = (int)(factor * 256 + 0.5f); }
    COverlayScaled(COverlayGetter* inner, float factor1, float factor2)
    {
        in = inner;
        k = (int)(factor1 * 256 + 0.5f);
        k2 = (int)(factor2 * 256 + 0.5f);
    }
    ~COverlayScaled() { delete in; }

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
// what the line adds (owns both)
class COverlayOfVideo : public COverlayGetter
{
private:
    COverlayGetter* in;
    COverlayGetter* bare;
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
    COverlayOfVideo(COverlayGetter* colours, COverlayGetter* over_black, float k) { in = colours; bare = over_black; less = 1 - k; }
    ~COverlayOfVideo() { delete bare; delete in; }

    DWORD getcolor1(int x, int y) { float c[4]; fine1(x, y, c); return whole(c); }
    DWORD getcolor2(int x, int y) { float c[4]; fine2(x, y, c); return whole(c); }
    void fine1(int x, int y, float c[4]) { float b[4]; bare->fine1(x, y, b); in->fine1(x, y, c); keep(c, b); }
    void fine2(int x, int y, float c[4]) { float b[4]; bare->fine2(x, y, b); in->fine2(x, y, c); keep(c, b); }
    bool costly() { return in->costly(); }
};

// \light: another getter's colours on a lit \3d card (owns the getter it wraps)
class COverlayLit : public COverlayGetter
{
private:
    COverlayGetter* in;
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
    COverlayLit(COverlayGetter* inner, const Lit3D& l, const MOD_GRADIENT& m, const Rasterizer* self);
    ~COverlayLit() { delete in; }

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
    bool raySource(size_t i, double& u, double& v, double rgb[3]) const;
    // \rays: how much of light i reaches the card from behind at the getter's column x, row y (0 from the front)
    double rayLight(size_t i, int x, int y) const;
};

// \dof and \shutter: the colours of a card as its lens and its moves make them, all at once when they are made (SoftColours)
class COverlaySoft : public COverlayGetter
{
public:
    int width, height;
    std::unique_ptr<unsigned short[]> colours; // red, green, blue and opacity, 65535 the most, from the top
    // late: what over() gives (seven to a pixel), and the colours they come from, which begin at column dx, row dy
    std::unique_ptr<float[]> parts;
    std::unique_ptr<COverlayGetter> in;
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
#else
// Clip mask
class COverlayAlpha : public COverlayGetter
{
private:
    byte* mask;
    int    width;
    int    height;

public:
    COverlayAlpha(byte* Mask, int W, int H) { mask = Mask; width = W; height = H; }

    DWORD getcolor1(int x, int y) { return mask[x + (height - y) * width]; }
    DWORD getcolor2(int x, int y) { return mask[x + (height - y) * width]; }
};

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
    // Alpha of layers
    COverlayGetter* Alpha;

public:
    COverlayAlphaMixer(RasterizerNfo* Info, COverlayGetter* Color, COverlayGetter* Alpha)
        : T(Info, Color) {
        this->Alpha = Alpha;
    }

    void Draw(bool Body);
};

#if defined(_VSMOD) && defined(_LUA)
// Error
int lua_Error(lua_State* L, CStringA Text);

// Check binding
void* l_CheckMix(lua_State* L);

template<class T> int lua_RendererGet(lua_State* L);
template<class T> int lua_RendererMix(lua_State* L);

// Mix with clip
template<class T> class COverlayLuaMixer : public T, public CMyLua
{
public:
    // Custom function name
    CString Function;
    int     m_entry;
    int     m_layer;

    // Alpha of layers
    COverlayGetter* Alpha;
    bool    m_body;

    COverlayLuaMixer(RasterizerNfo* Info, COverlayGetter* Color, COverlayGetter* Alpha)
        : T(Info, Color) {
        this->Alpha = Alpha;
    }

    void Draw(bool Body);
};

#endif

#ifdef _VSMOD
// The colours of (which it takes over) of a card without its lens and its moves, for the piece `card` of it, as they come
// through both, for the piece `shown` of the word's bitmap. through: the part of the bitmap that takes; sharp: where on it
// the card without them lies; Body: as in COverlayMixer::Draw
COverlayGetter* SoftColours(COverlayGetter* of, const RasterizerNfo& card, const RasterizerNfo& shown, const CRect& through,
                            CPoint sharp, bool Body, const Rasterizer& word);
// \blend(glass): refracts the video behind the line by the slope of its coverage
void DrawGlass(RasterizerNfo* Info, COverlayGetter* Color, COverlayGetter* Alpha, bool Body, const COverlayLit* Lit);
void DrawBloom(RasterizerNfo* Info, COverlayGetter* Color, COverlayGetter* Alpha, bool Body, const RECT& lim, RECT& out);
// While one of these lives, the glows drawn on its thread wait, so that several can be worked out as one. DrawGlows draws
// those that wait: before anything else is drawn or a picture is read, and at the end of the frame. DropGlows forgets
// them. What a glow touches is not known until then: SetGlowBox names the box that takes it in, for the glows to come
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
void DrawGlows();
void DropGlows();
void DrawRays(RasterizerNfo* Info, COverlayGetter* Color, COverlayGetter* Alpha, bool Body, const RECT& lim,
              const COverlayLit* Lit, float HK, RECT& out);
// \group: a group's lines are drawn into a buffer of its own, where blend modes recolour only what the group
// holds (SetBlendIsolated); CompositeGroup puts the finished group onto dst
void SetBlendIsolated(bool on);
// while it is set on the thread that draws, the picture's alpha is brought down by how much of the picture each pixel no
// longer shows, by blend modes, glass, glows and rays too; not set, these count their coverage or nothing. No colour changes
void SetBlendShare(bool on);
bool BlendShare();
// Whether something drawn on this thread since the last SetPictureRead(false) goes by the colours of the picture it is
// drawn on (a blend mode, glass, a glow, rays, a tag that reads the video): what was drawn is right on that picture
// alone. In a group a blend mode reads only what the group holds, which does not count; frame: the frame itself is read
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
