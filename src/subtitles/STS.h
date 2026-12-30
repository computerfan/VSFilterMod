/*
 *	Copyright (C) 2003-2006 Gabest
 *	http://www.gabest.org
 *
 *  This Program is free software; you can redistribute it and/or modify
 *  it under the terms of the GNU General Public License as published by
 *  the Free Software Foundation; either version 2, or (at your option)
 *  any later version.
 *
 *  This Program is distributed in the hope that it will be useful,
 *  but WITHOUT ANY WARRANTY; without even the implied warranty of
 *  MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the
 *  GNU General Public License for more details.
 *
 *  You should have received a copy of the GNU General Public License
 *  along with GNU Make; see the file COPYING.  If not, write to
 *  the Free Software Foundation, 675 Mass Ave, Cambridge, MA 02139, USA.
 *  http://www.gnu.org/copyleft/gpl.html
 *
 */

#pragma once

#include <functional>

#ifndef VMOD_PORTABLE
#include <atlcoll.h>
#include <wxutil.h>
#include "TextFile.h"
#include "GFN.h"
#else
#include "../libass-vmod/platform/Compat.h"
#endif

#include "MadeTags.h"
#include "Limits.h"

#define div_255_fast(x) (((x) + 1 + (((x) + 1) >> 8)) >> 8)
// x / 255, rounded, for x up to 255 * 255: a coverage times an opacity
inline DWORD Of255(DWORD x) { return (x + 128 + ((x + 128) >> 8)) >> 8; }

typedef enum {TIME, FRAME} tmode; // the meaning of STSEntry::start/end

#ifdef _VSMOD // vpatch v003. blending mode
typedef enum {
    BLEND_NORMAL,
    BLEND_OVERLAY,
    BLEND_ADD,
    BLEND_SUBSTRACT,
    BLEND_MULTIPLY,
    BLEND_SCREEN,
    BLEND_DIFFERENCE,
    BLEND_SUBSTRACT_REVERSE,
    BLEND_SUBSTRACT_INVERSE,
    BLEND_SOFTLIGHT,
    BLEND_HARDLIGHT,
    BLEND_COLOR,
    BLEND_LUMINOSITY,
    BLEND_DODGE,
    BLEND_BURN,
    // What \glass and \bloom draw. They mix nothing as the modes above do, so their numbers stand apart, and a
    // mode to come takes the number after the last one.
    BLEND_GLASS = 100,	// refraction: the line's coverage bends the video behind it
    BLEND_BLOOM		// the line's own colours glow: a blurred pyramid of them is screened onto the video
} MOD_BLEND; // blending mode
#endif

#ifdef _VSMOD // patch m003. random text points
class MOD_RANDOM
{
public:
    // in 64ths of a pixel of the video, or of one of LayoutRes where the script names it
    double X;
    double Y;
    double Z;
    int Seed; // random seed

    bool operator == (MOD_RANDOM& mr);

    void clear();
};
#endif

#ifdef _VSMOD // patch m010. png background
#include <png.h>
class MOD_PNGIMAGE
{
public:
    CString	filename;
    int		width;
    int		height;

    int		xoffset;
    int		yoffset;

    // texture transform about the centre of the glyph bitmap: degrees, percent
    // (4-byte members only: some headers leave #pragma pack(4) behind, so 8-byte ones would lay out differently per file)
    float	angle;
    float	xscale;
    float	yscale;
    float	cosa, sina;
    void	setTransform(double a, double sx, double sy);
    float	vidx, vidy;	// video pixels per script pixel: a pixel of the picture is one of the script's

    int		bpp;

    png_byte color_type;
    png_byte bit_depth;

    png_bytep*	pointer;
    bool	solid, clear; // all of its pixels are opaque; none can be seen

    MOD_PNGIMAGE();

    bool operator == (MOD_PNGIMAGE& png);
    /**/
    // room: the bytes this picture may take at most; a bigger one is not loaded
    bool processData(png_structp png_ptr, double room);
    bool initImage(CString m_fn, double room);
    bool initImage(const BYTE* data, size_t len, CString m_fn, double room);
    double Bytes() const { return pointer ? (double)width * height * bpp : 0; }
    void freeImage();
};
#endif

#ifdef _VSMOD // patch m004. gradient colors
// procedural fill (\Nnoise): fractal gradient noise with time as the third axis, or a stripe,
// coloured through inline colour stops. A pure function of seed, position and time: no images.
// Only 4-byte members (DirectX headers leave pack(4) set).
class MOD_NOISE
{
public:
    float	scale;		// feature size (stripe width) in pixels
    float	speed;		// pattern units per second along time
    float	warp;		// domain warp strength (0 = none)
    float	contrast;
    float	angle;		// turns the pattern, degrees, counter-clockwise
    float	stretch;	// stretches the pattern along its turned x axis, percent
    float	offset;		// shifts the pattern along its turned x axis, pixels
    float	cosa, sina;
    float	z;			// time coordinate of the frame being drawn
    int		octaves;
    int		seed;
    int		screen;		// 0: each glyph's own space, 1: screen space (one field across all text), 2: printed on the glyph (Face)
    int		type;		// 0: smooth, 1: veins, 2: stripe
    int		nstops;
    DWORD	stops[8];	// 0xAARRGGBB, AA = opacity

    MOD_NOISE();
    void setAngle(double a);
    bool operator == (MOD_NOISE& n);
};

// The way back from a word as it is drawn to its glyphs as the font has them, before they are scaled, turned and seen by
// a camera: the point (x, y) of the picture is (m0 x + m1 y + m2, m3 x + m4 y + m5) / (m6 x + m7 y + m8) there. Pixels of
// the frame at 100 percent, from the middle of the box around the glyphs, y downwards. Floats, as everything here is
// at most 4 bytes wide.
struct Face
{
    float m[9];
    void At(double x, double y, double& u, double& v) const
    {
        // (beyond the horizon of a card there is nothing of it: what is drawn there is blur)
        const double w = m[6] * x + m[7] * y + m[8], d = w > 1e-6 ? 1 / w : 1e6;
        u = (m[0] * x + m[1] * y + m[2]) * d;
        v = (m[3] * x + m[4] * y + m[5]) * d;
    }
};

// the script's own tags on a word, or the layers of a line, with the script they are from
struct MOD_MADE
{
    std::shared_ptr<const vsfm::made::Library> from;
    std::vector<vsfm::made::Use> uses;
};

// \mbord: widths are added outwards from the ordinary border. Colours are ARGB (opacity).
struct MOD_BORDERS
{
    enum { Max = 4 };
    struct Ring { double width; DWORD color; float light; } rings[Max]; // light: as MOD_GRADIENT::hdr, 0: the border's
    double softness[Max]; // Gaussian radius at each internal colour boundary
    int count;
    double scaleX, scaleY; // script units to eighths of a pixel, before the camera

    double total() const
    {
        double w = 0;
        for(int i = 0; i < count; i++) w += rings[i].width;
        return w;
    }

    bool operator == (const MOD_BORDERS& b) const
    {
        if(count != b.count || scaleX != b.scaleX || scaleY != b.scaleY) return false;
        for(int i = 0; i < Max; ++i) if(softness[i] != b.softness[i]) return false;
        for(int i = 0; i < count; i++)
            if(rings[i].width != b.rings[i].width || rings[i].color != b.rings[i].color || rings[i].light != b.rings[i].light)
                return false;
        return true;
    }
};

class CardPlane;
class MatteDepth;
struct MatteHold;
struct MatteOnto;

class MOD_GRADIENT
{
public:
    std::shared_ptr<const MOD_MADE> made; // NULL: none
    float sizes[3]; // for these tags: \fs, \bord and \shad as the script says them
    std::shared_ptr<const MOD_BORDERS> borders;
    BYTE borderAlpha; // \alpha independently of \3a, for the extra rings
    COLORREF	colors[4]; // c
    COLORREF	alphas[4]; // a
    COLORREF	color[4][4]; // vc (rgb is reverted to style.colors)
    BYTE		alpha[4][4]; // va
    int		mode[4];

// for renderer
    int		height;
    int		inkHeight;	// Rasterizer::mInkHeight
    int		width;
    int		xoffset;
    int		yoffset;

    BYTE		subpixx;
    BYTE		subpixy;
    BYTE		fadalpha;

    BYTE		img_alpha;

// for background image
    MOD_PNGIMAGE	b_images[4];
    MOD_NOISE		noise[4];
    float			glass;		// \glass: refraction in pixels at a hard edge, for \blend(glass)
    float			glassHi;	// \glass: highlight on slopes facing the top left, 0..1
    float			glassBevel;	// \glass: width of a rounded bevel, pixels (0: the coverage's own slope)
    float			glassBody;	// \glass: how much of the glass's own colour covers what is seen through it, 0..1
    float			glassAngle;	// \glass: the bevel's steepest slope, degrees (lit cards)
    float			hdr[4];		// the light of each colour, times SDR white (1: ordinary). \hdr<n> and @n behind a colour name it in cd/m2
    float			vhdr[4][4];	// the light of each corner of \Nvc, times SDR white (0: that of its colour)
    float			bloomR;		// \bloom: blur radius of the finest level, pixels; each coarser level doubles it
    float			bloomK;		// \bloom: strength (the glow is 1 - exp(-strength * light))
    float			bloomFall;	// \bloom: weight ratio between neighbouring levels (1 = all equal, < 1 = tighter)
    int				bloomLv;	// \bloom: levels, 1..8
	float			raysL;		// \rays: how far beyond the rim the rays reach, times its distance from their source
	float			raysK;		// \rays: strength (0: none)
	float			raysEdge;	// \rays: width of the rim that sends them, pixels (0: the whole glyph)
	float			raysX, raysY;	// \rays: their source on the frame, video pixels, when raysPt
	int				raysPt;		// \rays: from (raysX, raysY) in the line's colour, not from the lights behind the card
    MOD_NOISE		mask;		// \mask: the matte's noise field (its stops are unused)
    float			maskLo, maskHi, maskGamma;	// \mask: levels; black point, white point, gamma
    int				maskChan;	// \mask: 0 = alpha, 1 = red, green and blue each by their own field
    int				maskOn;		// \mask: 1 = a noise field of the tag's own (the form with numbers alone), 2 = a group's layer
    DWORD			matteName;	// \mask(name,...): the group whose layer is the matte, as a number (GroupNameHash)
    enum { Front = 6, Behind = 7, Distance = 8 };
    int				matteChan;	// its channel: 0 opacity, 1 brightness, 2 red, 3 green, 4 blue, 5 red, green and blue each for the line's own,
								// 6 and 7 where the line is in front of it or behind, 8 how far away it is (the levels in pixels)
    bool			matteCard;	// card: it lies on the line's own card, not on the screen
    const DWORD*	matteBits;	// that layer in the frame being drawn, NULL: no such group now (set by Rasterizer::FindMatte)
    int				matteW, matteH;
    const MatteDepth*	matteDepth;	// how far away what is on that layer is, NULL: not known (set with matteBits)
    bool			matteUnder;	// that layer is in the picture that is drawn on, or is itself drawn on (set with matteBits)
    const CardPlane*	matteOwn;	// the line's own card, NULL: it lies on the picture (set where the line is drawn)
    double			matteFrom[2];	// card: how far a \move has taken the line from its first place, pixels
    int				dither;		// \dither: rounded up or down by an even pattern, not to the nearest level
    const Face*		face;		// from the word's bitmap (columns and rows, from the top) to its glyphs, NULL: not known (set by Rasterizer::Draw)

    int clipDiff;
    int scrLeft, scrBottom; // screen position of the unclipped overlay (left column, bottom row)
    double midX, midY; // the middle of the box around the outline, on the screen, to parts of a pixel

    MOD_GRADIENT();
    bool operator == (MOD_GRADIENT& mg);
    // the light of corner j of colour i
    float light(int i, int j) const { return vhdr[i][j] > 0 ? vhdr[i][j] : hdr[i]; }

    void clear();
    // fill i becomes a gradient, whose corners have its colour and its opacity so far. The other fills stay what they are
    void begin(int i, DWORD plain, BYTE level);
    // whether a tag of the script paints this fill (0: the body, 2: the border, 3: the shadow)
    bool isMade(int fill) const;
    bool allAt(int fill, DWORD plain, BYTE level) const;
    // whether something of it is printed on the glyphs, so that the way back to them is needed
    bool wantsFace() const;
    // whether one paints the body so that something may show through it
    bool madeHoles() const;
    DWORD getmixcolor(int tx, int ty, int i);
    // AVX2 version for a span of one noise colour. Uncovered outputs aren't read.
    void noiseRow(int tx, int ty, int i, int count, const BYTE* coverage, DWORD* out);
    bool packedGradient(int i, int w, int h) const;
    void gradientRow(int tx, int ty, int i, int count, const BYTE* coverage, DWORD* out);
    // the same, and applymask, for \dither: blue, green, red and opacity, 0 to 255, with what lies between two levels
    void mixfine(int tx, int ty, int i, float c[4]);
    void maskfine(float c[4], int tx, int ty);
    // \mask at a pixel, through its levels, 0 to 1. True: a value each for red, green and blue; false: t[0], of the opacity
    bool matte(int tx, int ty, double t[3]);
    double maskLevel(double t) const;
    // the same of \mask(name) alone, at a pixel of the frame
    bool groupMatte(int sx, int sy, double t[3]) const;
    // the parts of it that are in MatteDepth.cpp: front, behind and z; what lies over the line, for front; card
    double depthMatte(int x, int y) const;
    void matteHold(int x, int y, MatteHold& hold) const;
    bool matteOnto(int x, int y, MatteOnto& onto) const; // behind, z: the same onto the matte's cards. false: nothing of it is seen
    void cardMatte(int x, int y, double ch[4]) const;
    void basecoords(int tx, int ty, int screen, double& u, double& v);
    DWORD applymask(DWORD c, int tx, int ty);
};
#endif

#ifdef _VSMOD // patch m008. distort
class MOD_DISTORT
{
public:
    double  pointsx[3]; //P1-P3
    double  pointsy[3]; //P1-P3
    bool enabled;

    MOD_DISTORT();

    bool operator == (MOD_DISTORT& md);
};
#endif

#ifdef _VSMOD // patch m011. jitter
class MOD_JITTER
{
public:
    CRect offset; // left,top,right,left
    int seed;
    int period; // 100 ns
    double scaleX, scaleY; // what offset counts in, in pixels of the frame
    bool enabled;

    MOD_JITTER();

    bool operator == (MOD_JITTER& mj);

    CPoint getOffset(REFERENCE_TIME rt); // eighths of a pixel of the frame
};
#endif

class STSStyle
{
public:
    CRect	marginRect; // measured from the sides
    int		scrAlignment; // 1 - 9: as on the numpad, 0: default
    int		borderStyle; // 0: outline, 1: opaque box
    double	outlineWidthX, outlineWidthY;
    double	shadowDepthX, shadowDepthY;
    COLORREF colors[4]; // usually: {primary, secondary, outline/background, shadow}
    BYTE	alpha[4];
    int		charSet;
    CString fontName;
    double	fontSize; // height
    double	fontScaleX, fontScaleY; // percent
    double	fontSpacing; // +/- pixels
    int		fontWeight;
    bool	fItalic;
    bool	fUnderline;
    bool	fStrikeOut;
    double	fBlur; // \be: how many times its small blur goes over the pixels of the video; a fraction is a weaker one more
    double	beReach; // ... and how far it may spread, in pixels
    double	fGaussianBlurX, fGaussianBlurY;
    double	fontAngleZ, fontAngleX, fontAngleY;
    double	fontShiftX, fontShiftY;
    int		relativeTo; // 0: window, 1: video, 2: undefined (~window)
#ifdef _VSMOD
    // patch m001. Vertical fontspacing
    double  mod_verticalSpace;
    // patch v002. Horizontal fontspacing
    double  mod_horizontalSpace;
    // patch m002. Z-coord
    double mod_z;
    // patch m003. random text points
    MOD_RANDOM mod_rand;
    // patch m004. gradient colors
    MOD_GRADIENT mod_grad;
    // patch m007. symbol rotating
    int mod_fontOrient;
    // \vert: 0 Windows' vertical letters (@), 1 the font's own, 2 and Latin letters upright
    int mod_vert;
    // \embolden: how much wider the upright strokes are, and how much thicker the level ones
    double mod_emboldenX, mod_emboldenY;
    // patch m008. distort
    MOD_DISTORT mod_distort;
    // patch m011. jitter
    MOD_JITTER mod_jitter;
    // vpatch v001. Orthogonal 2D projection
    bool mod_ortho;
    // vpatch v003. blending mode
    MOD_BLEND mod_blendMode;

#endif

    STSStyle();
#ifdef _VSMOD
    STSStyle(STSStyle& s);
#endif

    void SetDefault();

    bool operator == (STSStyle& s);
    bool IsFontStyleEqual(STSStyle& s);
#ifdef _VSMOD
    void mod_CopyStyleFrom(STSStyle& s);

    void operator = (STSStyle& s);
#endif
#ifndef VMOD_PORTABLE
    void operator = (LOGFONT& lf);

    friend LOGFONTA& operator <<= (LOGFONTA& lfa, STSStyle& s);
    friend LOGFONTW& operator <<= (LOGFONTW& lfw, STSStyle& s);
#endif

    friend CString& operator <<= (CString& style, STSStyle& s);
    friend STSStyle& operator <<= (STSStyle& s, CString& style);
};

class CSTSStyleMap : public CAtlMap<CString, STSStyle*, CStringElementTraits<CString> >
{
public:
    CSTSStyleMap() {}
    virtual ~CSTSStyleMap()
    {
        Free();
    }
    void Free();
};

typedef struct
{
    CStringW str;
    bool fUnicode;
    CString style, actor, effect;
    CRect marginRect;
    int layer;
    int start, end;
    int readorder;
} STSEntry;

class STSSegment
{
public:
    int start, end;
    CAtlArray<int> subs;

    STSSegment() {};
    STSSegment(int s, int e)
    {
        start = s;
        end = e;
    }
    STSSegment(const STSSegment& stss)
    {
        *this = stss;
    }
    void operator = (const STSSegment& stss)
    {
        start = stss.start;
        end = stss.end;
        subs.Copy(stss.subs);
    }
};

// the version of the tags' description (VmoeASS) this filter follows
const int kVmoeMajor = 1, kVmoeMinor = 1;

class CSimpleTextSubtitle : public CAtlArray<STSEntry>
{
    friend class CSubtitleEditorDlg;

protected:
    CAtlArray<STSSegment> m_segments;
    virtual void OnChanged() {}
    virtual void OnOpened() {} // a file (m_path) was read whole

public:
    CString m_name;
    LCID m_lcid;
    exttype m_exttype;
    tmode m_mode;
    CTextFile::enc m_encoding;
    CString m_path;

    CSize m_dstScreenSize;
    CSize m_layoutRes; // LayoutResX, LayoutResY: the size of the video the script was made for; counts where both are above 0
    int m_defaultWrapStyle;
    int m_collisions;
    bool m_fScaledBAS;

    bool m_fUsingAutoGeneratedDefaultStyle;

    CSTSStyleMap m_styles;

#ifdef _VSMOD
    // Keep embedded fonts private to the libass-vmod renderer.
    bool m_useAssText = false;
    std::string m_assFamily; // empty unless the libass-vmod host supplied a default
    using Attachment = std::pair<std::string, std::shared_ptr<std::vector<BYTE>>>;
    std::vector<Attachment> m_assFonts;
    CString m_resPath;
#ifdef VMOD_CSRI
    bool m_fileImages = false;
#endif
    CAtlArray<MOD_PNGIMAGE> mod_images;
    // Words borrow their pixels. Scripts copied by a player share ownership.
    std::vector<std::shared_ptr<png_bytep>> m_pixels;
    void KeepImage(const MOD_PNGIMAGE& image);
    // the bytes the script's pictures may still take
    double PictureRoom() const
    {
        double used = 0;
        for(size_t i = 0; i < mod_images.GetCount(); i++) used += mod_images[i].Bytes();
        return vsfm::kMostPictures - used;
    }
#ifdef INDEXING
    // index array, for fast speed
    DWORD   ind_size; // size of array
    DWORD*  ind_time; // time array
    DWORD*  ind_pos;  // segment indexes array (start)
#endif
#endif

    enum EPARCompensationType
    {
        EPCTDisabled = 0,
        EPCTDownscale = 1,
        EPCTUpscale = 2,
        EPCTAccurateSize = 3
    };

    EPARCompensationType m_ePARCompensationType;
    double m_dPARCompensation;
    enum YCbCrMatrix
    {
        YCbCrMatrix_BT601,
        YCbCrMatrix_BT709,
        YCbCrMatrix_BT2020,
        YCbCrMatrix_AUTO
    };
    enum YCbCrRange
    {
        YCbCrRange_PC,
        YCbCrRange_TV,
        YCbCrRange_AUTO
    };
    YCbCrMatrix    m_eYCbCrMatrix;
    YCbCrRange     m_eYCbCrRange;
    bool           m_fYCbCrNone; // the script says "YCbCr Matrix: None": its colours are meant for the video's own matrix
    int            m_sver; // the script's styles: 4 SSA, 5 ASS, 6 ASS2 (4.00++); 3: not told
    double         m_dVideoFPS; // the script's "VideoFPS": for a program that does not tell its video's; 0: not given
    std::shared_ptr<vsfm::made::Library> m_made; // the tags the script brings (lines "vmoe ..." in [Script Info]); NULL: none
    int            m_vmoeMajor, m_vmoeMinor; // the script's "VmoeASS": the version of this filter's tags it was written for; 0.0: not given
    int            m_lineVer; // the script's "ScriptType", by which its Dialogue lines are read: 4 SSA, 5 ASS, 6 ASS2; 3: not told

protected:
    // packed lines (PackedLines.h): the bytes they have opened to, the kinds left out that the user was told of, and
    // what is still to be told when the script has been opened
    unsigned long long m_unpacked;
    // the packed lines that came without a place, less the lines that came out of packed lines: added to the count
    // of the lines held, it is the count of the lines of the script as it stands, which is the place of a line that
    // comes without one (the reader of ASS files counts the Dialogue lines itself)
    long long      m_packAhead;
    int Standing() const { const long long n = (long long)GetCount() + m_packAhead; return n < 0 ? 0 : n > 0x7fffffff ? 0x7fffffff : (int)n; }
    int            m_packTold;
    CAtlMap<CString, int, CStringElementTraits<CString> > m_renamed; // by a style's name: the last number given to one that had it before
    CString        m_packNotice;
    bool           m_opening;
    void AddPacked(const CStringW& str, int start, int readorder);
    void ResetPackedCounts() { m_unpacked = 0; m_packAhead = 0; }

public:
    std::function<void(const CString&)> m_warning_callback;

    CSimpleTextSubtitle();
    virtual ~CSimpleTextSubtitle();

    virtual void Copy(CSimpleTextSubtitle& sts);
    virtual void Empty();
    // (the lines alone, as a Matroska track's are dropped at a seek: what their packed lines opened to goes with them)
    void RemoveAll() { ResetPackedCounts(); CAtlArray<STSEntry>::RemoveAll(); }
#ifdef VMOD_PORTABLE
    // The CSRI plugin removes all lines before restoring those still in
    // use. The portable stream compacts them in place instead.
    void RetainEvents(size_t count)
    {
        if(count >= GetCount()) return;
        SetCount(count);
        ResetPackedCounts();
    }
#endif

    void Sort(bool fRestoreReadorder = false);
    void CreateSegments();

    void Append(CSimpleTextSubtitle& sts, int timeoff = -1);

    bool Open(CString fn, int CharSet, CString name = _T(""));
    bool Open(CTextFile* f, int CharSet, CString name);
    bool Open(BYTE* data, int len, int CharSet, CString name);
    bool SaveAs(CString fn, exttype et, double fps = -1, CTextFile::enc = CTextFile::ASCII);

#ifdef _VSMOD // load embedded images
    bool LoadUUEFile(CTextFile* file, CString m_fn);
    bool LoadEfile(CString& img, CString m_fn);

    #ifdef INDEXING
    void MakeIndex(int SizeOfSegment);
    #endif
#endif
    void Add(CStringW str, bool fUnicode, int start, int end, CString style = _T("Default"), CString actor = _T(""), CString effect = _T(""), CRect marginRect = CRect(0, 0, 0, 0), int layer = 0, int readorder = -1);
    STSStyle* CreateDefaultStyle(int CharSet);
    CString ChangeUnknownStylesToDefault();
    void AddStyle(CString name, STSStyle* style); // style will be stored and freed in Empty() later
    bool CopyStyles(const CSTSStyleMap& styles, bool fAppend = false);

    bool SetDefaultStyle(STSStyle& s);
    bool GetDefaultStyle(STSStyle& s);

    void ConvertToTimeBased(double fps);
    void ConvertToFrameBased(double fps);

    int TranslateStart(int i, double fps);
    int TranslateEnd(int i, double fps);
    int SearchSub(int t, double fps);

    int TranslateSegmentStart(int i, double fps);
    int TranslateSegmentEnd(int i, double fps);
    int TimelineEnd(double fps)
    {
        return m_segments.IsEmpty() ? 0 : TranslateSegmentEnd((int)m_segments.GetCount() - 1, fps);
    }
    const STSSegment* SearchSubs(int t, double fps, /*[out]*/ int* iSegment = NULL, int* nSegments = NULL);
    const STSSegment* GetSegment(int iSegment)
    {
        return iSegment >= 0 && iSegment < (int)m_segments.GetCount() ? &m_segments[iSegment] : NULL;
    }

    STSStyle* GetStyle(int i);
    bool GetStyle(int i, STSStyle& stss);
    int GetCharSet(int i);
    bool IsEntryUnicode(int i);
    void ConvertUnicode(int i, bool fUnicode);

    CStringA GetStrA(int i, bool fSSA = false);
    CStringW GetStrW(int i, bool fSSA = false);
    CStringW GetStrWA(int i, bool fSSA = false);

#ifdef UNICODE
#define GetStr GetStrW
#else
#define GetStr GetStrA
#endif

    void SetStr(int i, CStringA str, bool fUnicode /* ignored */);
    void SetStr(int i, CStringW str, bool fUnicode);
};

extern BYTE CharSetList[];
extern TCHAR* CharSetNames[];
extern int CharSetLen;
int FontCharSet(int encoding); // the Encoding of a style or of \fe as a character set of Windows

class CHtmlColorMap : public CAtlMap<CString, DWORD, CStringElementTraits<CString> >
{
public:
    CHtmlColorMap();
};
extern CHtmlColorMap g_colors;
// a colour of HTML, by its name (in small letters) or as RRGGBB with or without a #, as a COLORREF; white where it is neither
COLORREF ParseHtmlColor(CStringW value);


