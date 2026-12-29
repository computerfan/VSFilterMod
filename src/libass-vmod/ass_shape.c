// ISC-licensed libass supplies font selection, bidi, shaping and cached outlines.
// The caller handles layout and effects. Only this adapter requests
// FreeType's monochrome grid fitting for enlarged TrueType outlines.
#include "config.h"
#include "ass_shape.h"
#include "ass_render.h"
#include "ass_shaper.h"
#include "ass_font.h"
#include "ass_string.h"
#include <hb-ot.h>
#include FT_TRUETYPE_TABLES_H
#include FT_MODULE_H
#include FT_SIZES_H
#include FT_OUTLINE_H
#include FT_MULTIPLE_MASTERS_H
#include "../libass/msvc/freetype/cffgrid_vmod.h"
#include <math.h>
#ifdef _WIN32
#include <windows.h>
#endif
#include <stdlib.h>
#include <string.h>

// A separate descriptor keeps this conversion local to the shaping-only
// renderer. Its outline keys, reference counts and eviction stay with libass.
extern const CacheDesc outline_cache_desc, glyph_metrics_cache_desc;

// Browser hosts have no platform fallback provider. Keep only coverage
// and the OpenType family, in attachment and collection order. libass
// remains responsible for choosing the actual style and owning its face.
typedef struct AttachedFamily {
    struct AttachedFamily *next;
    hb_set_t *coverage;
    char name[];
} AttachedFamily;

// Consecutive words in a line can ask for the same enlarged font
// grid. Keep the two FreeType sizes apart: HarfBuzz uses real size
// requests for metrics, the outline callback uses monochrome pixels.
typedef struct {
    ASS_Font *owner;
    FT_Size metrics, outlines;
    double height;
    int pixels;
} WordGrids;

static void drop_grids(WordGrids *g)
{
    if (g->metrics) FT_Done_Size(g->metrics);
    if (g->outlines) FT_Done_Size(g->outlines);
    if (g->owner) ass_cache_dec_ref(g->owner);
    *g = (WordGrids){0};
}

struct VmodShaper {
    WordGrids grids;
    ASS_Renderer *renderer;
    CacheDesc outlines, metrics;
    size_t attachments;
    AttachedFamily *families;
    bool host;  // system-only text, no explicit default and no attachments
#ifdef _WIN32
    bool tried, shell_link;
    char linked[LF_FACESIZE*4], last[LF_FACESIZE*4];
    wchar_t *links;
#endif
};

// Setting a FreeType size even to its current value invalidates the
// TrueType prep program. Keep it ready across consecutive glyphs of a
// single run. The metrics and monochrome outline phases make different
// size requests and must never share a match. Cache callbacks don't
// both carry the renderer, so scope the state to this thread and run.
typedef struct {
    FT_Face primary;
    double height;
    int pixels;
    WordGrids *grids;
} RunSize;
#ifdef _MSC_VER
static __declspec(thread) RunSize active_size;
#else
static _Thread_local RunSize active_size;
#endif

static FT_Error request_pixels(FT_Face face, int pixels)
{
    if (face != active_size.primary)
        return FT_Set_Pixel_Sizes(face, 0, pixels);
    if (pixels > 0 && pixels == active_size.pixels) return 0;
    active_size.height = 0;
    FT_Error err = FT_Set_Pixel_Sizes(face, 0, pixels);
    active_size.pixels = err ? 0 : pixels;
    return err;
}

// A private cache-key flag. The bundled libass only consumes DECO_* bits.
enum { VMOD_CFF_GRID = 1 << 7, VMOD_TT_GRID = 1 << 8, VMOD_TURN_SHIFT = 9 };

typedef struct { double c, s; } Direction;

// The enlarged text DC interpolates between 128 directions per turn.
// Its vector length affects the positive cell height as well as the
// projected em. Keep exact axes for quarter and half turns.
static float interpolated_sine(int orientation)
{
    const double step = 3.141592653589793 / 64;
    const float t = (orientation / 10.f) * (128.f / 360);
    const int i = (int)t;
    const float a = (float)sin(i*step), b = (float)sin((i+1)*step);
    return a + (b-a)*(t-i);
}

static Direction direction(int orientation)
{
    switch (orientation) {
    case 0:    return (Direction){1, 0};
    case 900:  return (Direction){0, 1};
    case 1800: return (Direction){-1, 0};
    case 2700: return (Direction){0, -1};
    }
    // Index the same table independently with a quarter-turn offset.
    // Reducing the second angle changes rounding near the wrap.
    return (Direction){interpolated_sine(orientation+900), interpolated_sine(orientation)};
}

// TextOut fits the two design axes separately, then applies the residual
// transform to the original points in 26.6, before implied on-curve points.
typedef struct {
    int width, height, stroke;
    int xx, xy, yx, yy;
} GlyphGrid;

// The TrueType scaler converts a 16.16 transform to points (72/96).
// Fit the two numerators into 15 bits before squaring so the sum fits
// in a signed 32-bit word. Its square root is rounded upwards. Keep
// the fractional point size for the grid, and the whole one for its
// inverse. Rounding either early can move every point of a glyph.
static double vector_points(double x, double y, int upem)
{
    const double major = fmax(fabs(x), fabs(y));
    if (!major) return 0;
    int exponent;
    frexp(major * 3, &exponent);
    double unit = ldexp(1., 15 - exponent);
    double a = floor(fabs(x) * 3 * unit);
    double b = floor(fabs(y) * 3 * unit);
    return ceil(sqrt(a*a + b*b)) * upem / (unit * 4 * 65536);
}

// Bold uses a 16.16 reduction of each matrix component. The added stroke
// uses the full em and can be a different size from this reduction.
static double bold_em(double n)
{
    return n - copysign(floor(floor(fabs(n)) * (1310.0 / 65536)), n);
}

static double grid_points(Direction d, double size, int upem, double *xx, double *yy)
{
    const float scale = (float)(size * 65536.0 / upem);
    *xx = round((float)d.c * scale);
    *yy = round((float)d.s * scale);
    return vector_points(*xx, *yy, upem);
}

static GlyphGrid glyph_grid(int orientation, double size, int upem, bool bold, bool slant)
{
    if (!orientation && !slant) {
        const int pixels = (int)(bold ? bold_em(size) : size);
        return (GlyphGrid){pixels, pixels, bold ? (int)ceil(size / 50) : 0};
    }
    Direction d = direction(orientation);
    double ppem = size;
    const double skew = slant ? 87.0 / 256 : 0;
    double x = d.c * size, y = d.s * size;
    double u = skew*x - y, v = x + skew*y;
    if (orientation % 900) {
        double xx, yy;
        double points = grid_points(d, size, upem, &xx, &yy);
        double inv = round(65536.0 * (72.0 / 96) * upem / fmax(1, round(points)));
        ppem = points * (96.0 / 72);
        // Apply simulated italic to the normalized 16.16 matrix.
        xx = round(xx * inv / 65536.0);
        yy = round(yy * inv / 65536.0);
        x = xx * ppem / 65536.0;
        y = yy * ppem / 65536.0;
        u = (round(skew*xx) - yy) * ppem / 65536.0;
        v = (xx + round(skew*yy)) * ppem / 65536.0;
    }
    // Simulated weight shrinks the transform before the grid
    // dimensions are rounded. The added pen uses whole pixels.
    if (bold) {
        x = bold_em(x);
        y = bold_em(y);
        u = bold_em(u);
        v = bold_em(v);
    }
    const double a = fmax(fabs(x), fabs(y)), b = fmax(fabs(u), fabs(v));
    double w = fmax(1, round(a)), h = fmax(1, round(b));
    const double sx = a ? 65536.0 / a : 0, sy = b ? 65536.0 / b : 0;
    return (GlyphGrid){(int)w, (int)h, bold ? (int)ceil(round(ppem) / 50) : 0,
                       (int)round(x*sx), (int)round(u*sy), (int)round(y*sx), (int)round(v*sy)};
}

static void transform_grid(FT_Outline *src, GlyphGrid grid)
{
    for (int i = 0; i < src->n_points; ++i) {
        FT_Vector *p = &src->points[i];
        // Round each signed component before adding it to the other
        // axis. A negative half-tick in the shear rounds away from zero.
        FT_Pos x = p->x, y = p->y;
        p->x = FT_MulFix(x, grid.xx) + FT_MulFix(y, grid.xy);
        p->y = FT_MulFix(x, grid.yx) + FT_MulFix(y, grid.yy);
    }
}

// The Windows text path keeps four fractional bits in the enlarged DC.
// Truncate the original TrueType coordinates before flipping the y axis.
// The signed division in an implied on-curve point is done afterwards.
static ASS_Vector grid_point(FT_Vector p)
{
    return (ASS_Vector){(int32_t)(p.x >> 2), -(int32_t)(p.y >> 2)};
}

static ASS_Vector midpoint(ASS_Vector a, ASS_Vector b)
{
    return (ASS_Vector){(a.x + b.x + 1) / 2, (a.y + b.y + 1) / 2};
}

// Preserve libass's segment order. We need the original tags because
// an explicit point can coincide exactly with the midpoint of two controls.
// The font slot still belongs to this glyph during cache construction.
static bool grid_outline(ASS_Outline *out, const FT_Outline *src)
{
    size_t n = 0;
    for (int contour = 0, first = 0; contour < src->n_contours; ++contour) {
        int start = first, end = src->contours[contour];
        first = end + 1;
        if (end - start < 2) continue;  // discarded by ass_outline_convert
        bool prev_conic = FT_CURVE_TAG(src->tags[start]) == FT_CURVE_TAG_CONIC;
        ASS_Vector prev = grid_point(src->points[start]);
        if (prev_conic) {
            ASS_Vector last = grid_point(src->points[end]);
            if (n >= out->n_points) return false;
            if (FT_CURVE_TAG(src->tags[end]) == FT_CURVE_TAG_ON) {
                out->points[n++] = last;
                --end;
            } else {
                // At the contour seam the two off-curve points share
                // an origin. Average in 26.6 before reducing to 28.4.
                // Interior joins instead use the projected controls.
                FT_Vector a = src->points[start], b = src->points[end];
                out->points[n++] = (ASS_Vector){
                    (int32_t)(((int64_t)a.x + b.x) >> 3),
                   -(int32_t)(((int64_t)a.y + b.y) >> 3)};
            }
        }
        for (int i = start; i <= end; ++i) {
            ASS_Vector pt = grid_point(src->points[i]);
            bool conic = FT_CURVE_TAG(src->tags[i]) == FT_CURVE_TAG_CONIC;
            if (i > start && prev_conic && conic) {
                if (n >= out->n_points) return false;
                out->points[n++] = midpoint(prev, pt);
            }
            if (n >= out->n_points) return false;
            out->points[n++] = pt;
            prev = pt;
            prev_conic = conic;
        }
    }
    return n == out->n_points;
}

// libass caches a separate face and HarfBuzz parent for each font request
// (including weight). Configure each face once, before the first sub-font
// or metrics cache entry is created. An axis count alone does not imply
// that a font has a weight axis, or that the requested weight was set.
static hb_user_data_key_t weight_key;

typedef struct {
    bool applied;
    double weight;
} WeightAxis;

static const WeightAxis *weight_axis(ASS_Font *font, int index)
{
    FT_Face face = font->faces[index];
    hb_font_t *hb = font->hb_fonts[index];
    if (!FT_HAS_MULTIPLE_MASTERS(face) || !FT_IS_SFNT(face) || !hb)
        return NULL;

    WeightAxis *axis = hb_font_get_user_data(hb, &weight_key);
    if (axis) return axis->applied ? axis : NULL;
    if (hb_font_is_immutable(hb)) return NULL;
    axis = calloc(1, sizeof(*axis));
    if (!axis) return NULL;
    if (!hb_font_set_user_data(hb, &weight_key, axis, free, false)) {
        free(axis);
        return NULL;
    }

    FT_MM_Var *mm = NULL;
    if (FT_Get_MM_Var(face, &mm)) return NULL;
    for (FT_UInt i = 0; i < mm->num_axis; ++i) {
        const FT_Var_Axis *a = &mm->axis[i];
        if (a->tag != FT_MAKE_TAG('w','g','h','t')) continue;
        FT_Fixed *coords = calloc(mm->num_axis, sizeof(*coords));
        float *design = calloc(mm->num_axis, sizeof(*design));
        // Preserve the other design coordinates of a named instance.
        if (coords && design && !FT_Get_Var_Design_Coordinates(face, mm->num_axis, coords)) {
            double requested = font->desc.bold * 65536.0;
            coords[i] = (FT_Fixed)fmax(a->minimum, fmin(a->maximum, requested));
            if (!FT_Set_Var_Design_Coordinates(face, mm->num_axis, coords)) {
                for (FT_UInt j = 0; j < mm->num_axis; ++j)
                    design[j] = coords[j] / 65536.f;
                hb_font_set_var_coords_design(hb, design, mm->num_axis);
                axis->weight = design[i];
                axis->applied = true;
            }
        }
        free(coords);
        free(design);
        break;
    }
    FT_Done_MM_Var(font->ftlibrary, mm);
    return axis->applied ? axis : NULL;
}

// Use the same weight threshold as ass_font_get_glyph.
static bool synthetic_bold(int bold, FT_Face face, const WeightAxis *axis)
{
    double weight = axis ? axis->weight : ass_face_get_weight(face);
    return !(ass_face_get_style_flags(face) & FT_STYLE_FLAG_BOLD) &&
           bold > weight + 150;
}

// The enlarged DC limits each side of a simulated stroke separately.
// Keep the original edges (dx, dy) and their translations (tx, ty)
// until the adjacent translated lines have been intersected.
typedef struct { double dx, dy, tx, ty; } BoldEdge;

static BoldEdge bold_edge(FT_Vector a, FT_Vector b, int width, bool fallback, double unit)
{
    double x = (double)b.x - a.x, y = (double)b.y - a.y;
    double length = sqrt(x*x + y*y);
    // The normal is rounded to 2.14 before reducing to six fractional
    // bits. Truncating the exact direction skips carries near a boundary.
    double u = length ? floor(round(-y*unit / length) / 256) : 0;
    double v = length ? floor(round(x*unit / length) / 256) : 0;
    // If bytecode execution failed, the fallback stroke keeps both
    // half widths fractional until the edge translation is rounded.
    if (fallback)
        return (BoldEdge){x, y, round((64 + u) * width / 2),
                                round((64 + v) * (width - 1) / 2)};
    int half = width / 2;
    return (BoldEdge){x, y, half*64 + u*(u > 0 ? width-half : half),
                            half*64 + v*(v > 0 ? width-1-half : half)};
}

// Project onto the shorter axis of the first edge. Each projection is
// rounded before division, which matters at nearly parallel joins.
static double intercept(BoldEdge a, double x, double y, bool translate)
{
    bool horizontal = fabs(a.dx) > fabs(a.dy);
    double major = horizontal ? a.dx : a.dy;
    double minor = horizontal ? a.dy : a.dx;
    if (!major) return 0;
    double distance = horizontal ? y : x;
    double shift = (horizontal ? x : y) * minor / major;
    // On a half step, project the displacement toward the inside
    // of the edge. The direction vector itself rounds symmetrically.
    if (!translate) return distance - round(shift);
    return distance - (minor > 0 ? ceil(shift - .5) : floor(shift + .5));
}

static void thicken(FT_Outline *ol, int width, double bottom, bool fallback)
{
    // Some TrueType outlines use PostScript winding. Reverse the
    // normal, preserving the order of points at each join.
    const double unit = FT_Outline_Get_Orientation(ol) == FT_ORIENTATION_POSTSCRIPT ? -16384 : 16384;
    const int upper = (width - 1) * 64;
    const int cap = fallback ? upper : (width / 2) * 128;
    for (int i = 0, start = 0; i < ol->n_contours; ++i) {
        int end = ol->contours[i];
        if (end - start >= 2) {
            FT_Vector first = ol->points[start];
            BoldEdge a = bold_edge(ol->points[end], first, width, fallback, unit);
            for (int k = start; k <= end; ++k) {
                FT_Vector *p = &ol->points[k];
                BoldEdge b = bold_edge(*p, k == end ? first : ol->points[k + 1], width, fallback, unit);
                double div = intercept(a, b.dx, b.dy, false);
                double x, y;
                // For nearly parallel edges the text grid averages the
                // displacements at a projected separation of 1/4 pixel or less.
                if (fabs(div) <= 16) {
                    x = floor((a.tx + b.tx) / 2);
                    y = floor((a.ty + b.ty) / 2);
                } else {
                    // Multiply first so an exact half step stays a tie.
                    double offset = intercept(a, a.tx - b.tx, a.ty - b.ty, true);
                    x = b.tx + round(offset*b.dx / div);
                    y = b.ty + round(offset*b.dy / div);
                }
                p->x += (FT_Pos)fmax(0, fmin(width*64, x));
                p->y += (FT_Pos)fmax(0, y > upper ? cap : y);
                if (p->y < bottom) p->y = (FT_Pos)bottom;
                a = b;
            }
        }
        start = end + 1;
    }
}

// For unprogrammed variable TrueType outlines the enlarged text DC
// rounds the interpolated points in design units before scaling. Loading
// with NO_SCALE does this without reimplementing gvar or its interpolation.
static bool scale_design(FT_Pos *p, FT_Fixed scale)
{
    if (fabs((double)*p * scale) > OUTLINE_MAX * 65536.0) return false;
    *p = FT_MulFix(*p, scale);
    return true;
}

static bool load_design_outline(FT_Face face, FT_UInt index)
{
    // Select the vmod variation grid even when no bytecode is present.
    if (FT_Load_Glyph(face, index, FT_LOAD_NO_SCALE | FT_LOAD_IGNORE_TRANSFORM | FT_LOAD_TARGET_MONO) ||
        face->glyph->format != FT_GLYPH_FORMAT_OUTLINE)
        return false;
    FT_Outline *ol = &face->glyph->outline;
    FT_Fixed scale = face->size->metrics.y_scale;
    for (int i = 0; i < ol->n_points; ++i)
        if (!scale_design(&ol->points[i].x, scale) || !scale_design(&ol->points[i].y, scale))
            return false;
    return scale_design(&face->glyph->advance.x, scale);
}

// TextOut's path uses the monochrome TrueType grid, even with antialiasing.
// This changes what a font's GETINFO instruction sees and fits both axes.
// Request outlines only. Coverage is still computed by the vmod rasterizer.
static bool load_grid_outline(GlyphHashKey *g, const WeightAxis *axis, bool oblique, bool *fallback)
{
    ASS_Font *font = g->font;
    FT_Face face = font->faces[g->face_index];
    TT_MaxProfile *maxp = FT_Get_Sfnt_Table(face, ft_sfnt_maxp);
    if (axis && maxp && !maxp->maxSizeOfInstructions) {
        if (!load_design_outline(face, g->glyph_index)) return false;
    } else {
        FT_Int32 flags = FT_LOAD_NO_BITMAP | FT_LOAD_NO_AUTOHINT |
                         FT_LOAD_IGNORE_TRANSFORM | FT_LOAD_IGNORE_GLOBAL_ADVANCE_WIDTH;
        // A font's TrueType program can fail on an enlarged grid even
        // when the outlines are valid. Retry the same glyph without
        // instructions before giving up on the entire text run.
        bool hint = !oblique && maxp && maxp->maxSizeOfInstructions;
        *fallback = hint && FT_Load_Glyph(face, g->glyph_index, flags | FT_LOAD_TARGET_MONO);
        // Even without instructions the private monochrome scaler
        // determines how design coordinates round to the 26.6 grid.
        if ((!hint || *fallback) && FT_Load_Glyph(face, g->glyph_index,
                                                  flags | FT_LOAD_NO_HINTING | FT_LOAD_TARGET_MONO))
            return false;
    }
    return true;
}

// Interpolate the displacement between fitted edges. Outside the
// hinted range the closest edge translates the rest of the outline.
static double cff_position(double value, const VmodCffEdge *edge, unsigned n)
{
    if (!n) return value;
    double at = value * 65536;
    unsigned lo = 0, hi = n;
    while (lo < hi) {
        unsigned mid = (lo + hi) / 2;
        if (edge[mid].at <= at) lo = mid + 1;
        else hi = mid;
    }
    if (!lo || lo == n) return value + edge[lo ? n-1 : 0].delta / 65536;
    const VmodCffEdge *a = &edge[lo-1], *b = &edge[lo];
    double slope = round((b->delta - a->delta) * 65536 / (b->at - a->at));
    return value + (a->delta + slope * (value - a->at / 65536)) / 65536;
}

// PostScript paths preserve cubic controls. Hint masks can change the
// grid inside a contour, so only apply a single map to static hints.
static bool cff_outline(OutlineHashValue *v, FT_Face face, GlyphHashKey *g)
{
    VmodCffGrid grid;
    if (vmod_load_cff(face, g->glyph_index, g->size / 16, &grid) ||
        face->glyph->format != FT_GLYPH_FORMAT_OUTLINE ||
        !ass_get_glyph_outline(&v->outline[0], &v->advance, face, 0))
        return false;
    ASS_Outline *ol = &v->outline[0];
    bool slant = g->italic > 55 && !(ass_face_get_style_flags(face) & FT_STYLE_FLAG_ITALIC);
    // The CFF synthetic italic transform rounds the scaled shear to
    // 16.16 after reducing the product to float. g->size includes 16x.
    double shear = slant ? round((float)(g->size * .176331 * 4096)) / 4096 : 0;
    for (size_t i = 0; i < ol->n_points; ++i) {
        ASS_Vector *p = &ol->points[i];
        double u = cff_position(p->x, grid.edge, grid.x);
        double vpos = cff_position(-(double)p->y, grid.edge + grid.x, grid.y);
        double x = g->size * u + shear * vpos, y = -g->size * vpos;
        if (fabs(x) > OUTLINE_MAX || fabs(y) > OUTLINE_MAX) return false;
        *p = (ASS_Vector){(int32_t)floor(x), (int32_t)floor(y)};
    }
    return true;
}

static size_t construct_outline(void *key, void *value, void *priv)
{
    OutlineHashKey *k = key;
    OutlineHashValue *v = value;
    if (k->type != OUTLINE_GLYPH)
        return outline_cache_desc.construct_func(key, value, priv);

    GlyphHashKey *g = &k->u.glyph;
    FT_Face face = g->font->faces[g->face_index];
    if (g->flags & VMOD_CFF_GRID) {
        memset(v, 0, sizeof(*v));
        v->valid = cff_outline(v, face, g);
        return 1;
    }
    const WeightAxis *axis = weight_axis(g->font, g->face_index);
    bool simulate = synthetic_bold(g->bold, face, axis);
    int turn = g->flags >> VMOD_TURN_SHIFT;
    if (!(g->flags & VMOD_TT_GRID)) {
        // The general constructor selects a real-dimension size.
        if (face == active_size.primary) active_size.pixels = active_size.height = 0;
        if (!axis || simulate)
            return outline_cache_desc.construct_func(key, value, priv);
        // Don't let libass embolden a face already set to the target
        // weight. Keep the shared font and the actual cache key intact.
        ASS_Font plain = *g->font;
        plain.desc.bold = 0;
        OutlineHashKey local = *k;
        local.u.glyph.font = &plain;
        return outline_cache_desc.construct_func(&local, value, priv);
    }

    bool slant = g->italic > 55 && !(ass_face_get_style_flags(face) & FT_STYLE_FLAG_ITALIC);
    GlyphGrid grid = glyph_grid(turn, g->size, face->units_per_EM, simulate, slant);
    memset(v, 0, sizeof(*v));
    // Non-uniform grids are only possible for a turned simulated italic.
    // The full transform follows the validated contour conversion.
    WordGrids *sizes = face == active_size.primary && grid.width == grid.height ? active_size.grids : NULL;
    FT_Size restore = face->size;
    if (sizes && !FT_Activate_Size(sizes->outlines))
        active_size.pixels = sizes->pixels;
    else sizes = NULL;
    FT_Error err = grid.width == grid.height ? request_pixels(face, grid.width) :
                   FT_Set_Pixel_Sizes(face, grid.width, grid.height);
    bool fallback = false;
    if (!err && load_grid_outline(g, axis, turn != 0, &fallback) &&
        ass_get_glyph_outline(&v->outline[0], &v->advance, face, 0)) {
        if (grid.stroke) {
            double bottom = round((double)face->descender * g->size / face->units_per_EM) * 64;
            thicken(&face->glyph->outline, grid.stroke, bottom, fallback);
        }
        if (turn || slant)
            transform_grid(&face->glyph->outline, grid);
        v->valid = grid_outline(&v->outline[0], &face->glyph->outline);
    }
    if (sizes) {
        sizes->pixels = active_size.pixels;
        active_size.pixels = 0;
        FT_Activate_Size(restore);
    }
    return 1;  // libass limits the outline cache by glyph count
}

// HarfBuzz needs valid advances before shaping. An outline retry by itself
// would let a failed metrics load turn the entire run into zero-width glyphs.
// Keep legitimate zero-width marks and position adjustments intact.
static size_t load_metrics(void *key, void *value, void *rotate)
{
    GlyphMetricsHashKey *k = key;
    FT_Face face = k->font->faces[k->face_index];
    FT_Glyph_Metrics *m = value;
    // Same flags and vertical advance as ass_glyph_metrics_construct.
    if (face == active_size.primary && k->size > 0 && k->size == active_size.height &&
        !FT_Load_Glyph(face, k->glyph_index, FT_LOAD_DEFAULT | FT_LOAD_IGNORE_GLOBAL_ADVANCE_WIDTH |
                       FT_LOAD_IGNORE_TRANSFORM)) {
        *m = face->glyph->metrics;
        if (rotate) m->horiAdvance = m->vertAdvance;
        return 1;
    }

    size_t size = glyph_metrics_cache_desc.construct_func(key, value, rotate);
    if (face == active_size.primary) {
        active_size.height = m->width < 0 ? 0 : k->size;
        active_size.pixels = 0;
    }
    if (m->width >= 0) return size;
    if (!FT_Load_Glyph(face, k->glyph_index, FT_LOAD_NO_BITMAP | FT_LOAD_NO_HINTING |
                       FT_LOAD_IGNORE_TRANSFORM | FT_LOAD_IGNORE_GLOBAL_ADVANCE_WIDTH)) {
        *m = face->glyph->metrics;
        m->vertAdvance = (FT_Pos)round(m->vertAdvance / 64.) * 64;
        m->horiAdvance = rotate ? m->vertAdvance : (FT_Pos)round(m->horiAdvance / 64.) * 64;
    }
    return size;
}

static size_t construct_metrics(void *key, void *value, void *rotate)
{
    GlyphMetricsHashKey *k = key;
    FT_Face face = k->font->faces[k->face_index];
    WordGrids *sizes = face == active_size.primary ? active_size.grids : NULL;
    FT_Size restore = face->size;
    if (!sizes || FT_Activate_Size(sizes->metrics)) return load_metrics(key, value, rotate);
    active_size.height = sizes->height;
    size_t n = load_metrics(key, value, rotate);
    sizes->height = active_size.height;
    active_size.height = 0;
    FT_Activate_Size(restore);
    return n;
}

static AttachedFamily *attached_families(VmodShaper *ctx);

VmodShaper *vmod_shaper_create(ASS_Library *library, const char *family)
{
    VmodShaper *shaper = calloc(1, sizeof(*shaper));
    if (!shaper) return NULL;
    ASS_Renderer *r = shaper->renderer = ass_renderer_init(library);
    if (!r) {
        free(shaper);
        return NULL;
    }
    // Automatic fitting would also change the advances cached by the
    // shaper for unprogrammed faces. Use only native instructions on
    // this renderer's own FreeType library.
    FT_Module autofit = FT_Get_Module(r->ftlibrary, "autofitter");
    if (autofit) FT_Remove_Module(r->ftlibrary, autofit);
    shaper->attachments = library->num_fontdata;
#ifdef _WIN32
    shaper->host = !family && !shaper->attachments;
#endif
    shaper->outlines = outline_cache_desc;
    shaper->outlines.construct_func = construct_outline;
    Cache *cache = ass_cache_create(&shaper->outlines);
    if (!cache) {
        vmod_shaper_destroy(shaper);
        return NULL;
    }
    ass_cache_done(r->cache.outline_cache);
    r->cache.outline_cache = cache;
    shaper->metrics = glyph_metrics_cache_desc;
    shaper->metrics.construct_func = construct_metrics;
    cache = ass_cache_create(&shaper->metrics);
    ASS_Shaper *layout = cache ? ass_shaper_new(cache, r->cache.face_size_metrics_cache) : NULL;
    if (!layout) {
        if (cache) ass_cache_done(cache);
        vmod_shaper_destroy(shaper);
        return NULL;
    }
    ass_shaper_free(r->state.shaper);
    ass_cache_done(r->cache.metrics_cache);
    r->cache.metrics_cache = cache;
    r->state.shaper = layout;
    // For an unknown family the system provider would otherwise supply
    // its own default before the browser's first attached face is tried.
    // An explicit default still takes precedence over every attachment.
    if (!family) {
        AttachedFamily *first = attached_families(shaper);
        family = first ? first->name : "Arial";
    }
    ass_set_fonts(r, NULL, family, ASS_FONTPROVIDER_AUTODETECT, NULL, 0);
    return shaper;
}

void vmod_shaper_destroy(VmodShaper *shaper)
{
    if (!shaper) return;
    while (shaper->families) {
        AttachedFamily *f = shaper->families;
        shaper->families = f->next;
        hb_set_destroy(f->coverage);
        free(f);
    }
#ifdef _WIN32
    free(shaper->links);
#endif
    drop_grids(&shaper->grids);
    ass_renderer_done(shaper->renderer);
    free(shaper);
}

int vmod_mark(unsigned c)
{
    hb_unicode_general_category_t g = hb_unicode_general_category(hb_unicode_funcs_get_default(), c);
    return g == HB_UNICODE_GENERAL_CATEGORY_NON_SPACING_MARK ||
           g == HB_UNICODE_GENERAL_CATEGORY_SPACING_MARK ||
           g == HB_UNICODE_GENERAL_CATEGORY_ENCLOSING_MARK ||
           c == 0x200c || c == 0x200d || (c >= 0x1f3fb && c <= 0x1f3ff);
}

int vmod_stands(unsigned c)
{
    hb_unicode_funcs_t *u = hb_unicode_funcs_get_default();
    switch (hb_unicode_general_category(u, c)) {
    case HB_UNICODE_GENERAL_CATEGORY_OPEN_PUNCTUATION:
    case HB_UNICODE_GENERAL_CATEGORY_CLOSE_PUNCTUATION:
    case HB_UNICODE_GENERAL_CATEGORY_INITIAL_PUNCTUATION:
    case HB_UNICODE_GENERAL_CATEGORY_FINAL_PUNCTUATION:
    case HB_UNICODE_GENERAL_CATEGORY_DASH_PUNCTUATION:
    case HB_UNICODE_GENERAL_CATEGORY_LINE_SEPARATOR:
    case HB_UNICODE_GENERAL_CATEGORY_PARAGRAPH_SEPARATOR:
    case HB_UNICODE_GENERAL_CATEGORY_CONTROL:
    case HB_UNICODE_GENERAL_CATEGORY_FORMAT:
    case HB_UNICODE_GENERAL_CATEGORY_SPACE_SEPARATOR:
        return 0;
    default:
        break;
    }
    hb_script_t script = hb_unicode_script(u, c);
    return script != HB_SCRIPT_MONGOLIAN && script != HB_SCRIPT_PHAGS_PA &&
           hb_script_get_horizontal_direction(script) != HB_DIRECTION_RTL;
}

// A family may have multiple localized names. Match the requested
// default in any language, then let libass select the appropriate style.
static AttachedFamily *read_family(hb_face_t *face, const char *preferred)
{
    unsigned count;
    const hb_ot_name_entry_t *names = hb_ot_name_list_names(face, &count);
    char name[1024]; // same bound as libass's embedded font selector
    AttachedFamily *entry = NULL;
    for (unsigned n = 0; n < count; ++n) {
        if (names[n].name_id != HB_OT_NAME_ID_FONT_FAMILY) continue;
        unsigned size = sizeof(name);
        unsigned len = hb_ot_name_get_utf8(face, names[n].name_id, names[n].language, &size, name);
        if (!len || len >= sizeof(name) || len != size || strlen(name) != size) continue;
        bool match = preferred && !ass_strcasecmp(preferred, name);
        if (entry && !match) continue;
        free(entry);
        entry = malloc(sizeof(*entry) + len + 1);
        if (!entry) return NULL;
        memcpy(entry->name, name, len + 1);
        if (match || !preferred) break;
    }
    if (entry) {
        entry->next = NULL;
        entry->coverage = hb_set_create();
        hb_face_collect_unicodes(face, entry->coverage);
    }
    return entry;
}

// With an explicit default, build this list lazily. Files added later for
// a specific private font are not implicit fallbacks for other families.
static AttachedFamily *attached_families(VmodShaper *ctx)
{
    if (!ctx->attachments) return ctx->families;
    const char *preferred = ctx->renderer->settings.default_family;
    AttachedFamily *fallback = NULL;
    AttachedFamily **first = &ctx->families, **tail = &fallback;
    for (size_t i = 0; i < ctx->attachments; ++i) {
        ASS_Fontdata *file = &ctx->renderer->library->fontdata[i];
        hb_blob_t *blob = hb_blob_create(file->data, file->size, HB_MEMORY_MODE_READONLY, NULL, NULL);
        unsigned faces = hb_face_count(blob);
        for (unsigned j = 0; j < faces; ++j) {
            hb_face_t *face = hb_face_create(blob, j);
            AttachedFamily *entry = read_family(face, preferred);
            hb_face_destroy(face);
            if (!entry) continue;
            // An attached default takes precedence. A system-only default
            // remains available if no attachment covers the cluster.
            if (preferred && !ass_strcasecmp(preferred, entry->name)) {
                *first = entry;
                first = &entry->next;
            } else {
                *tail = entry;
                tail = &entry->next;
            }
        }
        hb_blob_destroy(blob);
    }
    *first = fallback;
    ctx->attachments = 0;
    return ctx->families;
}

static bool needs_glyph(unsigned c)
{
    // Keep join controls and variation selectors with their base even when
    // they do not have standalone glyphs in the nominal character map.
    return c >= 0x20 && !(c >= 0xfe00 && c <= 0xfe0f) && !(c >= 0xe0100 && c <= 0xe01ef) &&
           hb_unicode_general_category(hb_unicode_funcs_get_default(), c) !=
               HB_UNICODE_GENERAL_CATEGORY_FORMAT;
}

static bool east_asian(unsigned c)
{
    if (c < 0x1100) return false;
    switch (hb_unicode_script(hb_unicode_funcs_get_default(), c)) {
    case HB_SCRIPT_HAN:
    case HB_SCRIPT_HANGUL:
    case HB_SCRIPT_KATAKANA:
    case HB_SCRIPT_HIRAGANA:
    case HB_SCRIPT_BOPOMOFO:
        return true;
    default:
        return (c >= 0x3000 && c <= 0x303f) || (c >= 0xff01 && c <= 0xffef);
    }
}

static bool covers(FT_Face face, const VmodLetter *letters, int count)
{
    for (int i = 0; i < count; ++i) {
        unsigned c = letters[i].codepoint;
        if (needs_glyph(c) && !FT_Get_Char_Index(face, ass_font_index_magic(face, c)))
            return false;
    }
    return true;
}

static ASS_Font *family_font(ASS_Renderer *r, ASS_FontDesc desc, const char *name)
{
    desc.family.str = name;
    desc.family.len = strlen(name);
    return ass_font_new(r, &desc);
}

static ASS_Font *attached_font(VmodShaper *ctx, ASS_FontDesc desc,
                               const VmodLetter *letters, int count)
{
    ASS_Renderer *r = ctx->renderer;
    for (AttachedFamily *f = attached_families(ctx); f; f = f->next) {
        bool found = true;
        for (int i = 0; i < count; ++i) {
            unsigned c = letters[i].codepoint;
            if (needs_glyph(c) && !hb_set_has(f->coverage, c)) {
                found = false;
                break;
            }
        }
        if (!found) continue;
        ASS_Font *font = family_font(r, desc, f->name);
        if (font && covers(font->faces[0], letters, count))
            return font;
    }
    return NULL;
}

typedef struct {
    ASS_Font *font;
    double scale;
    bool explicit_link;
    FT_Face shell;
} HostFit;

#ifdef _WIN32
// Windows can resolve a missing Han character either directly through
// font association, or through the system shell face's link table. Both
// can end up at the same family with different sizing rules. Check which
// policy the mapper uses once per shaper, on fixed system fonts. No text
// from the script is passed to the mapper and no measured size is reused.
static bool shell_link_policy(void)
{
    HDC dc = CreateCompatibleDC(NULL);
    if (!dc) return false;
    const wchar_t *families[] = {L"Arial", L"Microsoft Sans Serif"};
    SIZE test[2] = {0};
    for (int i = 0; i < 2; ++i) {
        HFONT f = CreateFontW(1024, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
                              DEFAULT_CHARSET, OUT_TT_PRECIS, CLIP_DEFAULT_PRECIS,
                              ANTIALIASED_QUALITY, DEFAULT_PITCH, families[i]);
        HGDIOBJ old = f ? SelectObject(dc, f) : NULL;
        if (old) {
            wchar_t name[LF_FACESIZE];
            if (GetTextFaceW(dc, LF_FACESIZE, name) && !lstrcmpiW(name, families[i]))
                GetTextExtentPoint32W(dc, L"\x4e2d", 1, &test[i]);
            SelectObject(dc, old);
        }
        if (f) DeleteObject(f);
    }
    DeleteDC(dc);
    return test[0].cx > 0 && test[0].cx == test[1].cx;
}

// In the absence of an explicit link the Windows font mapper can use
// the associated East Asian family. Query the local character set once.
// Let libass handle every other script and any missing linked family.
static void associated_family(char *dst, int size)
{
    CHARSETINFO ci;
    UINT cp = GetACP();
    if (!TranslateCharsetInfo((DWORD *)(UINT_PTR)cp, &ci, TCI_SRCCODEPAGE)) return;
    switch (ci.ciCharset) {
    case GB2312_CHARSET:
    case CHINESEBIG5_CHARSET:
    case SHIFTJIS_CHARSET:
    case HANGEUL_CHARSET:
    case JOHAB_CHARSET:
        break;
    default:
        return;
    }
    LOGFONTW lf = {0};
    lf.lfCharSet = (BYTE)ci.ciCharset;
    lf.lfHeight = 64;
    lf.lfOutPrecision = OUT_TT_PRECIS;
    lf.lfQuality = ANTIALIASED_QUALITY;
    HDC dc = CreateCompatibleDC(NULL);
    HFONT font = dc ? CreateFontIndirectW(&lf) : NULL;
    HGDIOBJ old = font ? SelectObject(dc, font) : NULL;
    if (old) {
        wchar_t name[LF_FACESIZE];
        if (GetTextFaceW(dc, LF_FACESIZE, name))
            WideCharToMultiByte(CP_UTF8, 0, name, -1, dst, size, NULL, NULL);
        SelectObject(dc, old);
    }
    if (font) DeleteObject(font);
    if (dc) DeleteDC(dc);
}

// Keep only the last family on this track. Each SystemLink entry lists
// a file, family and optional scale numerator and denominator. Resolve
// names through libass, with its normal font lifetime and glyph coverage.
static void system_links(VmodShaper *ctx, const char *family)
{
    if (!ctx->tried) {
        ctx->tried = true;
        associated_family(ctx->linked, sizeof(ctx->linked));
        if (ctx->linked[0] && GetACP() == 936)
            ctx->shell_link = shell_link_policy();
    }
    if (family && !strcmp(ctx->last, family)) return;
    free(ctx->links);
    ctx->links = NULL;
    ctx->last[0] = 0;
    wchar_t key[LF_FACESIZE];
    if (!family || !*family || strlen(family) >= sizeof(ctx->last) ||
        !MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, family, -1, key, LF_FACESIZE)) return;
    memcpy(ctx->last, family, strlen(family) + 1);
    const WCHAR path[] = L"SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion\\FontLink\\SystemLink";
    DWORD len = 0;
    if (RegGetValueW(HKEY_LOCAL_MACHINE, path, key, RRF_RT_REG_MULTI_SZ, NULL, NULL, &len) ||
        !len || len > 65536) return;
    wchar_t *links = calloc(len / sizeof(*links) + 2, sizeof(*links));
    if (!links) return;
    if (RegGetValueW(HKEY_LOCAL_MACHINE, path, key, RRF_RT_REG_MULTI_SZ, NULL, links, &len))
        free(links);
    else ctx->links = links;
}

static ASS_Font *system_font(VmodShaper *ctx, ASS_Font *primary, const VmodLetter *letters,
                             int count, HostFit *fit)
{
    if (!ctx->host) return NULL;
    if (fit->font)
        return covers(fit->font->faces[0], letters, count) ? fit->font : NULL;
    system_links(ctx, primary->faces[0]->family_name);
    ASS_FontDesc desc = primary->desc;
    for (const wchar_t *entry = ctx->links; entry && *entry; entry += wcslen(entry) + 1) {
        const wchar_t *family = wcschr(entry, L',');
        if (!family) continue;
        ++family;
        size_t n = wcscspn(family, L",");
        char buf[4 * LF_FACESIZE];
        if (!n || n >= LF_FACESIZE) continue;
        int bytes = WideCharToMultiByte(CP_UTF8, 0, family, (int)n, buf, sizeof(buf)-1, NULL, NULL);
        if (!bytes) continue;
        buf[bytes] = 0;
        // Linking names a face. Apply synthetic weight and slant to that
        // face during grid fitting.
        ASS_FontDesc regular = desc;
        regular.bold = 400;
        regular.italic = 0;
        ASS_Font *font = family_font(ctx->renderer, regular, buf);
        if (!font || !covers(font->faces[0], letters, count)) continue;
        double scale = 0;
        if (family[n]) {
            wchar_t *end;
            long a = wcstol(family + n + 1, &end, 10);
            long b = *end == L',' ? wcstol(end + 1, NULL, 10) : 0;
            if (a > 0 && b > 0 && a <= 4096 && b <= 4096 && a <= 4*b)
                scale = (double)a / b;
        }
        *fit = (HostFit){font, scale, true};
        return font;
    }
    if (!ctx->linked[0]) return NULL;
    ASS_Font *font = family_font(ctx->renderer, desc, ctx->linked);
    if (!font || !covers(font->faces[0], letters, count)) return NULL;
    *fit = (HostFit){font};
    if (ctx->shell_link && !ctx->links) {
        // The intermediate face is fitted to the primary's rounded cell.
        // Read its design metrics from the local file through libass.
        ASS_FontDesc regular = desc;
        regular.bold = 400;
        regular.italic = 0;
        ASS_Font *shell = family_font(ctx->renderer, regular, "Microsoft Sans Serif");
        if (shell) {
            FT_Face face = shell->faces[0];
            if (face->family_name && !strcmp(face->family_name, "Microsoft Sans Serif") &&
                face->units_per_EM && face->ascender > face->descender) {
                fit->shell = face;
                fit->explicit_link = true;
            }
        }
    }
    return font;
}
#endif

static void choose_families(VmodShaper *ctx, ASS_Font *primary, const VmodLetter *letters,
                            GlyphInfo *glyphs, int count, HostFit *link)
{
    if (!ctx->attachments && !ctx->families && !ctx->host) return;
    for (int i = 0; i < count;) {
        if (ctx->host && !east_asian(letters[i].codepoint)) {
            ++i;
            continue;
        }
        int end = i + 1;
        while (end < count && (vmod_mark(letters[end].codepoint) ||
                               letters[end - 1].codepoint == 0x200d)) ++end;
        if (!covers(primary->faces[0], letters + i, end - i)) {
            ASS_Font *font = attached_font(ctx, primary->desc, letters + i, end - i);
#ifdef _WIN32
            if (!font) font = system_font(ctx, primary, letters + i, end - i, link);
#endif
            if (font) {
                for (int j = i; j < end; ++j) glyphs[j].font = font;
            } else if (end > i + 1) {
                // No one attachment contains the whole cluster. Prefer
                // available glyphs to .notdef, leaving controls with the
                // previous face. Layout still treats this as a cluster.
                for (int j = i; j < end; ++j) {
                    if (j > i && !needs_glyph(letters[j].codepoint))
                        glyphs[j].font = glyphs[j - 1].font;
                    else if (!covers(primary->faces[0], letters + j, 1)) {
                        font = attached_font(ctx, primary->desc, letters + j, 1);
                        if (font) glyphs[j].font = font;
                    }
                }
            }
        }
        i = end;
    }
}

static OutlineHashValue *outline(ASS_Renderer *r, GlyphInfo *g, int glyph, int flags, double fixed_size)
{
    OutlineHashKey key = {0};
    key.type = OUTLINE_GLYPH;
    GlyphHashKey *k = &key.u.glyph;
    k->font = g->font;
    k->size = fixed_size ? fixed_size : g->font_size;
    k->face_index = g->face_index;
    k->glyph_index = glyph;
    k->bold = g->bold;
    k->italic = g->italic;
    k->flags = flags | (fixed_size && !(flags & VMOD_CFF_GRID) ? VMOD_TT_GRID : 0);
    OutlineHashValue *v = ass_cache_get(r->cache.outline_cache, &key, r);
    return v && v->valid ? v : NULL;
}

static bool has_table(FT_Face face, FT_ULong tag)
{
    FT_ULong length = 0;
    return !FT_Load_Sfnt_Table(face, tag, 0, NULL, &length) && length;
}

// At large sizes a valid LTSH table allows integer advances to be
// obtained directly from the design widths, without rounding to 26.6
// first. Some fonts have an obsolete table with fewer entries than glyphs.
static bool has_linear_widths(FT_Face face)
{
    FT_ULong tag = FT_MAKE_TAG('L','T','S','H'), length = 0;
    if (FT_Load_Sfnt_Table(face, tag, 0, NULL, &length) ||
        length < 4 + (FT_ULong)face->num_glyphs) return false;
    FT_Byte header[4];
    length = sizeof(header);
    return !FT_Load_Sfnt_Table(face, tag, 0, header, &length) &&
           length == sizeof(header) && !header[0] && !header[1] &&
           (header[2] * 256 + header[3]) == face->num_glyphs;
}

// The DC quantizes its scale to 16.16. On the static TrueType grid
// both the squared length and its root use single precision. A double
// root can turn an exact half-pixel tie into a value just below it.
static double text_em(double scale, int upem, bool tt_grid)
{
    double em = scale * upem;
    float squared = (float)(em * em);
    return round(tt_grid ? sqrtf(squared) : sqrt(squared));
}

// A turned italic or very wide glyph can leave the signed text grid
// even if the requested cell itself still fits. Check the design box
// with the same 26.6 fit and residual matrix as the outline.
static bool outside_grid(GlyphGrid grid, int upem, int64_t x, int64_t y)
{
    x = llround(x * (64.0 * grid.width / upem));
    y = llround(y * (64.0 * grid.height / upem));
    const int64_t u = (grid.xx*x + grid.xy*y + 32768) >> 16;
    const int64_t v = (grid.yx*x + grid.yy*y + 32768) >> 16;
    // Round to whole DC units. The right and bottom bounds are exclusive.
    return u >= INT16_MAX*64 - 32 || u <= INT16_MIN*64 - 32 ||
           v >= INT16_MAX*64 - 32 || v <= INT16_MIN*64 - 32;
}

static bool wide_glyph(ASS_Font *font, double em, int turn, const VmodRun *run,
                       const VmodLetter *letters, int count)
{
    FT_Face face = font->faces[0];
    hb_font_t *hb = font->hb_fonts[0];
    if (!hb || !count || count > 8192) return false;
    const int upem = face->units_per_EM;
    bool slant = run->italic && !(ass_face_get_style_flags(face) & FT_STYLE_FLAG_ITALIC);
    bool bold = synthetic_bold(run->weight, face, weight_axis(font, 0));
    GlyphGrid grid = glyph_grid(turn, em, upem, bold, slant);
    for (int i = 0; i < count; ++i) {
        hb_codepoint_t id;
        hb_glyph_extents_t box;
        if (!hb_font_get_nominal_glyph(hb, letters[i].codepoint, &id) ||
            !hb_font_get_glyph_extents(hb, id, &box))
            continue;
        int64_t x = box.x_bearing, y = box.y_bearing;
        if (outside_grid(grid, upem, x, y) || outside_grid(grid, upem, x + box.width, y) ||
            outside_grid(grid, upem, x, y + box.height) ||
            outside_grid(grid, upem, x + box.width, y + box.height))
            return true;
    }
    return false;
}

// Windows measures large text at a smaller cell and enlarges the
// integer path afterwards (CMyFont, LetterSize.h). In a CFF font the
// PostScript scaler also needs room for 2.5 em and the rightmost edge
// in the signed 16-bit DC range, even for a line of narrower glyphs.
static double text_cell(FT_Face face, double requested, int height, bool cff)
{
    for (int part = 1; ; part *= 2) {
        double cell = round(requested / part);
        if (part >= 1024) return cell;
        if (floor(requested / part) > (part == 1 ? 32767 : 16384)) continue;
        if (!cff) return cell;
        double scale = round((float)(cell / height) * 65536.0) / 65536.0;
        if (text_em(scale, face->units_per_EM, false) * 2.5 < 32768 &&
            scale * face->bbox.xMax < 32768)
            return cell;
    }
}

static FT_Glyph_Metrics *glyph_metrics(ASS_Renderer *r, GlyphInfo *g, int glyph)
{
    GlyphMetricsHashKey key = {.font = g->font, .face_index = g->face_index,
                                .size = g->font_size, .glyph_index = glyph};
    return ass_cache_get(r->cache.metrics_cache, &key, NULL);
}

// TextOut uses the character map for plain Latin text. A font can
// select contextual alternates (including narrower spaces) even with
// optional ligatures disabled. Preserve HarfBuzz positioning for marks,
// joined clusters, kerning, and every non-Latin script.
static void latin_glyph(ASS_Renderer *r, GlyphInfo *g, int remaining)
{
    if (g->script != HB_SCRIPT_LATIN || g->next || g->flags || vmod_mark(g->symbol) ||
        (remaining > 1 && (g[1].skip || vmod_mark(g[1].symbol)))) return;
    FT_Face face = g->font->faces[g->face_index];
    int glyph = FT_Get_Char_Index(face, ass_font_index_magic(face, g->symbol));
    if (!glyph || glyph == g->glyph_index ||
        hb_unicode_mirroring(hb_unicode_funcs_get_default(), g->symbol) != g->symbol) return;
    FT_Glyph_Metrics *m = glyph_metrics(r, g, glyph);
    if (!m || m->width < 0) return;
    g->glyph_index = glyph;
    g->advance.x = m->horiAdvance;
    g->advance.y = g->offset.x = g->offset.y = 0;
}

// A linked face uses the primary em and baseline, but has its own design
// units, weight, and line height. Keep one set of rules per contiguous run.
typedef struct {
    FT_Face face;
    bool grid, design_width, fake_bold;
    double unit, shape_size;
} FaceFit;

static FaceFit fit_face(ASS_Font *font, int index, double em, int grid,
                         bool horizontal, double unit, int bold_weight)
{
    const WeightAxis *weight = weight_axis(font, index);
    FT_Face face = font->faces[index];
    bool tt = FT_IS_SFNT(face) && !ass_face_is_postscript(face);
    TT_Header *head = tt ? FT_Get_Sfnt_Table(face, ft_sfnt_head) : NULL;
    // head bits 2 and 4 allow instructions to depend on ppem or
    // change advances. A complete LTSH table can still rule this out.
    bool linear = head && !(head->Flags & (4 | 16));
    bool design = linear || (tt && em > 255 && has_linear_widths(face));
    bool bold = tt && synthetic_bold(bold_weight, face, weight);
    int height = face->ascender - face->descender;
    int upem = face->units_per_EM;
    if (height <= 0 || !upem) return (FaceFit){0};
    // Instruction-dependent advances are measured on the same shrunken
    // em as the simulated stroke. Linear widths use the original scale.
    double pen = grid == 64 && horizontal && bold && !design ?
                 bold_em(em) : em;
    return (FaceFit){face, tt && grid == 64, design, bold, unit ? unit : em / upem,
                     (pen / 64) * grid * height / upem};
}

static void line_rules(FT_Face face, const VmodRun *run, VmodMetrics *out, double unit, double em, Direction matrix)
{
    int scale = face->size->metrics.y_scale;
    TT_Postscript *post = FT_Get_Sfnt_Table(face, ft_sfnt_post);
    TT_OS2 *os2 = FT_Get_Sfnt_Table(face, ft_sfnt_os2);
    for (int i = 0; i < 2; ++i) {
        if (i == 0 ? !post || !run->underline : !os2 || !run->strike) continue;
        int pos = i ? os2->yStrikeoutPosition : post->underlinePosition;
        int width = i ? os2->yStrikeoutSize : post->underlineThickness;
        if (width <= 0) continue;
        if (em && (!run->orientation || run->column)) {
            // Rules use the fitted em. Round the signed design position
            // before reflecting it across the baseline.
            double scale_unit = run->orientation ? unit : em / face->units_per_EM;
            out->line_y[i] = -(int)floor(pos * scale_unit + .5);
            out->line_size[i] = (int)floor(width * scale_unit + .5);
        } else {
            out->line_y[i] = -FT_MulFix(pos, scale);
            out->line_size[i] = FT_MulFix(width, scale);
        }
        if (run->orientation && !run->column) {
            // Project the offset and thickness independently, snap
            // each vector to 28.4, then round to text DC coordinates.
            for (int dim = 0; dim < 2; ++dim) {
                const float factor = (float)(dim ? matrix.c : matrix.s);
                out->rule_origin[i][dim] = (int)floor(round(-pos * factor * 16) / 16 + .5);
                out->rule_delta[i][dim] = (int)floor(round(width * factor * 16) / 16 + .5);
            }
        }
    }
}

static double vertical_axis(FT_Face face)
{
    const int upem = face->units_per_EM;
    TT_OS2 *os2 = FT_Get_Sfnt_Table(face, ft_sfnt_os2);
    if (os2 && os2->sTypoAscender > os2->sTypoDescender &&
        os2->sTypoAscender - os2->sTypoDescender <= 2 * upem)
        return (os2->sTypoAscender + os2->sTypoDescender) * 0.5;
    return 0.38 * upem;
}

// The angle is part of the glyph key. The size in the outline cache is
// the nominal em. The metrics include the length of the interpolated
// direction, which need not be exactly one.
typedef struct {
    int turn;
    double ppem;
    bool oblique;
    double size;
    Direction axis;
} GlyphTransform;

static double oblique_scale(Direction axis, double size)
{
    const float scale = (float)size;
    const float s = scale * (float)axis.s, c = scale * (float)axis.c;
    return vmod_vector_length(c, s);
}

static VmodOrigin text_origin(float c, float s, int ascent)
{
    const float det = c*c + s*s;
    return (VmodOrigin){round(s * ascent * 16) / 16, round(c * ascent * 16) / 16 - ascent,
                        c / det, s / det, ascent};
}

// Some system font mappers first size the shell face to the primary
// face's rounded line height. The linked glyphs turn about that cell's
// baseline. Their advances still contribute to the original text run.
static double shell_size(FT_Face face, GlyphTransform rot, VmodMetrics *out)
{
    const double cell = out->ascent + out->descent;
    const double height = face->ascender - face->descender;
    const double units = face->units_per_EM;
    const double em = ceil((cell + .5) * units / height) - 1;
    out->shell.ascent = out->ascent;
    if (!rot.turn) return em;

    const float scale = (float)(cell / height);
    const float x = scale * (float)rot.axis.c, y = scale * (float)rot.axis.s;
    const float norm = vmod_vector_length(x, y);
    if (!norm) return em;
    const double top = rot.oblique ? face->bbox.yMax : face->ascender;
    const int ascent = (int)ceil(round((float)((top + units / 64) * norm) * 16) / 16);
    out->shell = text_origin(x / norm, y / norm, ascent);
    out->shell.base_y += 1;
    return rot.oblique ? round(norm * units) : em;
}

// The pen in \frs still moves horizontally. Ink bounds and advances are
// measured before rotation, separately from the grid-fitted outline.
static bool oriented_ink(GlyphInfo *g, int index, GlyphTransform rot, bool column,
                         VmodBox *box, double *advance)
{
    if (!rot.turn) return false;
    FT_Face face = g->font->faces[g->face_index];
    hb_font_t *hb = g->font->hb_fonts[g->face_index];
    hb_glyph_extents_t ink;
    if (!hb || !face->units_per_EM || !hb_font_get_glyph_extents(hb, index, &ink))
        return false;
    const double scale = rot.ppem / face->units_per_EM;
    double left = ink.x_bearing * scale, right = left + ink.width * scale;
    if (g->italic > 55 && !(ass_face_get_style_flags(face) & FT_STYLE_FLAG_ITALIC)) {
        // Slant the corners in design units before scaling the ink box.
        left += round((ink.y_bearing + ink.height) * (87.0 / 256)) * scale;
        right += round(ink.y_bearing * (87.0 / 256)) * scale;
    }
    const double top = -ink.y_bearing * scale, bottom = top - ink.height * scale;
    const int design = hb_font_get_glyph_h_advance(hb, index);
    const double width = design * scale;
    if (column) *advance = round(width);
    if (rot.oblique) {
        // Quantize to 28.4 before rounding the bounding box outwards.
        *box = (VmodBox){floor(round((float)left * 16) / 16), floor(round((float)top * 16) / 16),
                         ceil(round((float)right * 16) / 16), ceil(round((float)bottom * 16) / 16)};
        if (*advance) *advance = round((float)width * 16) / 16;
    } else {
        *box = (VmodBox){round(left), round(top), round(right), round(bottom)};
    }
    // Transform the design advance directly. Reprojecting the scalar
    // length from the rounded ink box loses a tick at large sizes.
    const Direction d = rot.axis;
    const float nominal = (float)(rot.size / face->units_per_EM);
    const float c = nominal * (float)d.c, s = nominal * (float)d.s;
    box->dx = rot.oblique && *advance ? (double)(c * design) : d.c * (*advance);
    box->dy = rot.oblique && *advance ? (double)(-s * design) : -d.s * (*advance);
    if (box->right == box->left) ++box->right;
    if (synthetic_bold(g->bold, face, weight_axis(g->font, g->face_index))) {
        if (!rot.oblique) {
            const double ratio = bold_em(rot.ppem) / rot.ppem;
            int stroke = (int)ceil(rot.ppem / 50);
            box->left = round(left * ratio);
            box->right = round(right * ratio) + stroke;
            box->top = round(top * ratio) - 2 * (stroke / 2);
            box->bottom = round(bottom * ratio);
        } else {
            double xx, yy;
            double points = grid_points(d, rot.size, face->units_per_EM, &xx, &yy);
            box->right += ceil(round(points * (96.0 / 72)) / 50);
        }
        if (*advance) {
            ++*advance;
            box->dx += rot.oblique ? c / (float)scale : d.c;
            box->dy -= rot.oblique ? s / (float)scale : d.s;
        }
    }
    return true;
}

// Vertical.cpp gives a missing vertical cluster one em and rotates the
// whole horizontal fallback. A mark supplied by a separate face must
// still share the base's origin, advance and spacing.
static bool linked_column(ASS_Renderer *r, const VmodRun *run, GlyphInfo *glyphs,
                          int at, int end, FT_Face base, bool double_half, ASS_Font *shell_link,
                          double em, int grid,
                          GlyphTransform rot, VmodMetrics *out,
                          VmodEmit emit, void *user)
{
    double axis = vertical_axis(base) * em / base->units_per_EM;
    double width = 0;
    for (int i = at; i < end; ++i) {
        if (glyphs[i].skip) continue;
        width += (double)glyphs[i].cluster_advance.x / grid;
        ASS_Font *family = glyphs[i].font;
        int index = glyphs[i].face_index;
        if (double_half && glyphs[i].cluster_advance.x == grid * em)
            width += (int)em & 1;
        if (glyphs[i].cluster_advance.x &&
            synthetic_bold(glyphs[i].bold, family->faces[index], weight_axis(family, index)))
            ++width;
    }
    double x = out->width + axis + em * .5;
    double y = floor(width * out->grow + .5) / out->grow * .5 - axis;
    for (int i = at; i < end; ++i) {
        if (glyphs[i].skip) continue;
        for (GlyphInfo *g = &glyphs[i]; g; g = g->next) {
            FT_Face face = g->font->faces[g->face_index];
            bool fixed = rot.size && FT_IS_SFNT(face) && !ass_face_is_postscript(face);
            VmodBox ink;
            double advance = em;
            bool oriented = fixed && oriented_ink(g, g->glyph_index, rot, true, &ink, &advance);
            OutlineHashValue *v = outline(r, g, g->glyph_index, oriented ? rot.turn << VMOD_TURN_SHIFT : 0, fixed ? rot.size : 0);
            if (!v) return false;
            const ASS_Outline *ol = &v->outline[0];
            if (oriented) y = floor((ink.right-ink.left+1) * out->grow + .5) / out->grow * .5 - axis;
            VmodGlyph glyph = {at, x + (double)g->offset.y / grid, y - (double)g->offset.x / grid,
                               advance, ol->points, ol->segments, ol->n_segments, 1, fixed ? 16 : grid, fixed, oriented ? &ink : NULL};
            glyph.associated = fixed && g->font == shell_link;
            if (glyph.associated && !oriented) glyph.x += 1;
            if (ol->n_segments && !emit(user, &glyph)) return false;
            x += (double)g->advance.y / grid;
            y -= (double)g->advance.x / grid;
        }
    }
    out->width += em + trunc(run->spacing) / out->grow;
    return true;
}

// Vertical.h uses the font's own top and downwards advance. libass's legacy
// @-font rotation instead offsets a glyph by its advance. The two differ for
// punctuation, proportional fonts and letters without vertical metrics.
static int column(ASS_Renderer *r, const VmodRun *run, const VmodLetter *letters,
                  GlyphInfo *g, int at, int end, double em, int grid, GlyphTransform rot, VmodMetrics *out,
                  VmodEmit emit, void *user)
{
    FT_Face face = g->font->faces[g->face_index];
    hb_font_t *hb = g->font->hb_fonts[g->face_index];
    if (!hb || !face->units_per_EM) return -1;
    const int upem = face->units_per_EM;
    const double axis = vertical_axis(face);
    const double scale = em / upem;
    const bool vorg = has_table(face, FT_MAKE_TAG('V','O','R','G'));
    const bool glyf = has_table(face, FT_MAKE_TAG('g','l','y','f'));
    hb_buffer_t *buf = hb_buffer_create();
    hb_buffer_set_content_type(buf, HB_BUFFER_CONTENT_TYPE_UNICODE);
    for (int i = at; i < end; ++i) hb_buffer_add(buf, letters[i].codepoint, i);
    hb_buffer_guess_segment_properties(buf);
    hb_buffer_set_direction(buf, HB_DIRECTION_TTB);
    hb_buffer_set_language(buf, hb_language_from_string("und", -1));
    hb_shape(hb, buf, NULL, 0);
    int result = -1;
    if (!hb_buffer_allocation_successful(buf)) goto done;
    unsigned n;
    hb_glyph_info_t *info = hb_buffer_get_glyph_infos(buf, &n);
    hb_glyph_position_t *pos = hb_buffer_get_glyph_positions(buf, NULL);
    // Unicode Tr stands only when the font supplies a vertical alternate.
    if (letters[at].upright == 2 && (!n || info[0].codepoint == (unsigned)g->glyph_index)) {
        result = 0;
        goto done;
    }
    for (unsigned j = 0; j < n; ++j) {
        const unsigned index = info[j].codepoint;
        VmodBox ink;
        double advance = em;
        bool oriented = rot.size && oriented_ink(g, index, rot, true, &ink, &advance);
        OutlineHashValue *v = outline(r, g, index, oriented ? rot.turn << VMOD_TURN_SHIFT : 0, rot.size);
        if (!v) goto done;
        const ASS_Outline *ol = &v->outline[0];
        int vx = 0, vy = 0;
        hb_font_get_glyph_v_origin(hb, index, &vx, &vy);
        const int middle = hb_font_get_glyph_h_advance(hb, index) / 2;
        const double box = floor(axis + upem * .5 + .5);
        const double top = (vorg || (glyf && FT_HAS_VERTICAL(face))) &&
                           fabs(vy - box) <= upem ? vy : box;
        double step = -pos[j].y_advance * scale;
        if (step && (!FT_HAS_VERTICAL(face) || g->face_index || !index || step < 0 || step > 2*em))
            step = em;
        const double x = out->width + (top - (pos[j].y_offset + vy)) * scale;
        const double y = (middle - axis - (pos[j].x_offset + vx)) * scale;
        VmodGlyph glyph = {(int)info[j].cluster, x, y, oriented ? advance : step, ol->points, ol->segments, ol->n_segments, 1,
                           rot.size ? 16 : grid, rot.size != 0, oriented ? &ink : NULL};
        if (ol->n_segments && !emit(user, &glyph)) goto done;
        out->width += step;
        if (j + 1 == n || info[j + 1].cluster != info[j].cluster)
            out->width += trunc(run->spacing) / out->grow;
    }
    result = 1;
done:
    hb_buffer_destroy(buf);
    return result;
}

int vmod_shape(VmodShaper *ctx, const VmodRun *run, const VmodLetter *letters, int count,
               VmodMetrics *out, VmodEmit emit, void *user)
{
    ASS_Renderer *r = ctx->renderer;
    r->num_emfonts = ass_update_embedded_fonts(r->fontselect, r->num_emfonts);
    ASS_FontDesc desc = {0};
    desc.family.str = run->family;
    desc.family.len = strlen(run->family);
    desc.bold = run->weight;
    desc.italic = run->italic ? 100 : 0;
    desc.vertical = run->vertical;
    ass_cache_cut(r->cache.outline_cache, r->cache.glyph_max);
    ass_cache_cut(r->cache.metrics_cache, r->cache.glyph_max);
    ass_cache_cut(r->cache.face_size_metrics_cache, r->cache.glyph_max);
    ASS_Font *font = ass_font_new(r, &desc);
    if (!font) font = attached_font(ctx, desc, NULL, 0);
    if (!font || !font->n_faces)
        return 0;
    weight_axis(font, 0);
    // VSFilterMod measures text in a DC enlarged by 64. The shaper uses
    // hinted advances, so a normal pixel grid here would round every letter
    // to a whole screen pixel. Reduce the grid for very large sizes to
    // stay inside FreeType's ppem range.
    FT_Face primary = font->faces[0];
    const int height = primary->ascender - primary->descender;
    const double requested = floor(run->size * 64 + .5);
    if (height <= 0 || !primary->units_per_EM)
        return 0;
    // With a VDMX table, beyond its recorded range choose the largest em
    // whose rounded line height still fits the requested positive cell.
    // A font with no VDMX rounds the requested em to the nearest pixel.
    const bool truetype = FT_IS_SFNT(primary) && !ass_face_is_postscript(primary);
    const bool tt_grid = truetype && !FT_HAS_MULTIPLE_MASTERS(primary);
    const bool vdmx = truetype && has_table(primary, FT_MAKE_TAG('V','D','M','X'));
    const bool cff = !truetype && !run->orientation && !run->column && !run->vertical &&
                     has_table(primary, FT_MAKE_TAG('C','F','F',' '));
    double cell = cff || requested > 32767 ? text_cell(primary, requested, height, cff) : requested;
    const int orientation = (run->orientation + 3600) % 3600;
    const bool oblique = orientation % 900 != 0;
    if (truetype && cell > 8192) {
        int part = (int)round(requested / cell);
        while (cell > 8192 && part < 1024) {
            const double size = oblique ? cell * primary->units_per_EM / height :
                                text_em(round((float)(cell / height) * 65536.0) / 65536.0, primary->units_per_EM, tt_grid);
            if (!wide_glyph(font, size, orientation, run, letters, count)) break;
            part *= 2;
            cell = round(requested / part);
        }
    }
    out->grow = cell && cell < requested ? requested / cell : 1;
    // Both the baseline and the path are rounded at the same reduced
    // size. The collector enlarges them together after placing the run.
    ass_face_set_size(primary, out->grow > 1 ? cell / 64 : run->size);
    ass_font_get_asc_desc(font, 0, &out->ascent, &out->descent);
    const double fitted_scale = round((float)(cell / height) * 65536.0) / 65536.0;
    const double ratio = (double)primary->units_per_EM / height;
    const double em = fmax(1, vdmx ? ceil((cell + .5) * primary->units_per_EM / height) - 1 :
                              (truetype || cff) ? text_em(fitted_scale, primary->units_per_EM, tt_grid) :
                              floor((cell + .5) * ratio));
    int grid = 64;
    while (grid > 1 && em * grid > 32767 * 64) grid /= 2;
    int fixed_em = grid == 64 && truetype ? (int)em : 0;
    // The CFF scaler uses a reciprocal in 16.16 for advances and line
    // metrics. Only the outlines use the unrounded cell-to-face ratio.
    const double cff_unit = cff && grid == 64 ? 65536.0 / round(65536.0 * primary->units_per_EM / em) : 0;
    if (cff_unit) {
        double leading = round((height - primary->units_per_EM) * cff_unit);
        out->descent = (int)(em - round((primary->units_per_EM + primary->descender) * cff_unit));
        out->ascent = (int)(em + leading - out->descent);
    }
    Direction axis = direction(orientation);
    double length = sqrt(axis.c*axis.c + axis.s*axis.s);
    double unit = cell * length / height;
    const float cell_unit = (float)(cell / height);
    const Direction matrix = {cell_unit * (float)axis.c, cell_unit * (float)axis.s};
    const double metric_unit = oblique ? vmod_vector_length((float)matrix.c, (float)matrix.s) : unit;
    int turn = fixed_em ? orientation : 0;
    GlyphTransform rot = {turn, oblique ? metric_unit * primary->units_per_EM : em, oblique,
                          turn && oblique ? cell * primary->units_per_EM / height : fixed_em, axis};
    double column_em = oblique ? round(rot.ppem) : em;
    const FaceFit base = fit_face(font, 0, em, grid, !orientation, vdmx ? 0 : fitted_scale, desc.bold);
    // TextOut measures synthetic CFF bold on the outline scale. Only
    // the nominal advance uses the reciprocal of the rounded em.
    const double cff_bold = cff_unit && synthetic_bold(desc.bold, primary, weight_axis(font, 0)) ?
                            .027 * primary->units_per_EM * fitted_scale : 0;
    // GDI places the top edge of a rule at the position in the font.
    // libass normally centers a rule on that position instead.
    if (run->underline || run->strike) line_rules(primary, run, out, unit, fixed_em, matrix);
    if (run->orientation % 1800) {
        // An oblique character cell must accommodate the whole face. At
        // quarter turns its vertical metrics still use the line's ascent.
        const double margin = primary->units_per_EM / 64.0;
        const double top = oblique ? primary->bbox.yMax : primary->ascender;
        const double bottom = oblique ? primary->bbox.yMin : primary->descender;
        out->ascent = (int)ceil(round((float)((top + margin) * metric_unit) * 16) / 16);
        out->descent = (int)ceil(round((float)((margin - bottom) * metric_unit) * 16) / 16);
    }
    // Project the baseline and decorations with the forward transform.
    // The run extent and both radii use the inverse. Even a normalized
    // single-precision transform may have a determinant either side of 1.
    const float c = oblique && metric_unit ? (float)matrix.c / (float)metric_unit : (float)axis.c;
    const float s = oblique && metric_unit ? (float)matrix.s / (float)metric_unit : (float)axis.s;
    out->cosine = c;
    out->sine = s;
    if (orientation) out->primary = text_origin(c, s, out->ascent);
    out->width = 0;
    out->linked = false;
    bool east = false;
    if (orientation || (!run->spacing && !run->vertical && !run->column))
        for (int i = 0; i < count && !east; ++i)
            east = east_asian(letters[i].codepoint);
    if (!count)
        return 1;

    ASS_Shaper *shaper = r->state.shaper;
    RunSize saved = active_size;
    active_size = (RunSize){0};
    if (fixed_em && !orientation && !run->vertical && !run->column &&
        FT_IS_SCALABLE(primary) && !FT_HAS_FIXED_SIZES(primary) && !FT_HAS_MULTIPLE_MASTERS(primary)) {
        active_size.primary = primary;
#if defined(_M_X64)
        // Wait for a second run on this font before allocating the two
        // sizes. Hold the owning font until both sizes have been dropped.
        WordGrids *g = &ctx->grids;
        if (g->owner != font) {
            drop_grids(g);
            ass_cache_inc_ref(font);
            g->owner = font;
        } else if (!g->metrics &&
                   (FT_New_Size(primary, &g->metrics) || FT_New_Size(primary, &g->outlines))) {
            drop_grids(g);
        }
        if (g->metrics) active_size.grids = g;
#endif
    }
    TextInfo text = {0};
    text.glyphs = calloc(count, sizeof(*text.glyphs));
    text.event_text = calloc(count, sizeof(*text.event_text));
    int ok = 0;
    if (!text.glyphs || !text.event_text)
        goto done;
    text.length = count;
    for (int i = 0; i < count; ++i) {
        GlyphInfo *g = &text.glyphs[i];
        g->symbol = letters[i].codepoint;
        g->font = font;
        g->font_size = base.shape_size;
        g->scale_x = g->scale_y = g->scale_fix = 1;
        g->hspacing = run->spacing / 64;
        g->bold = desc.bold;
        g->italic = desc.italic;
        g->flags = !run->column && letters[i].upright ? DECO_ROTATE : 0;
    }
    ass_shaper_set_level(shaper, ASS_SHAPING_COMPLEX);
    // Mixed East Asian text uses the font's Latin OpenType positioning
    // table. Keep ordinary Latin and individually spaced text independent.
    // Some faces also have a legacy 'kern' table that is ignored here.
    unsigned latn;
    hb_face_t *table = font->hb_fonts[0] ? hb_font_get_face(font->hb_fonts[0]) : NULL;
    const bool script_kern = east && fixed_em && !run->spacing && !run->column &&
        !run->vertical && !run->kerning && table &&
        hb_ot_layout_table_find_script(table, HB_OT_TAG_GPOS, HB_TAG('l','a','t','n'), &latn) &&
        hb_ot_layout_language_find_feature(table, HB_OT_TAG_GPOS, latn,
                                          HB_OT_LAYOUT_DEFAULT_LANGUAGE_INDEX,
                                          HB_TAG('k','e','r','n'), NULL);
    ass_shaper_set_kerning(shaper, run->kerning || script_kern);
    ass_shaper_set_base_direction(shaper, ass_resolve_base_direction(-1));
    ass_shaper_set_whole_text_layout(shaper, true);
    HostFit link = {0};
    choose_families(ctx, font, letters, text.glyphs, count, &link);
    // A linked face starts at the primary face's rounded em. With a
    // scale in SystemLink, size the linked face to that positive cell.
    double linked_em = em;
    if (link.shell) {
        linked_em = fmin(32767, fmax(1, shell_size(link.shell, rot, out)));
        if (turn && !run->column && (run->underline || run->strike)) {
            // The shell draws decorations once with the primary face.
            // When turned, their ink box is that of a single blank.
            GlyphInfo blank = {0};
            blank.font = font;
            blank.bold = desc.bold;
            blank.italic = desc.italic;
            int space = FT_Get_Char_Index(primary, ' ');
            double width = 1;
            if (space && oriented_ink(&blank, space, rot, true, &out->rule_box, &width))
                out->rule_advance = width;
        }
    } else if (link.scale > 0) {
        FT_Face face = link.font->faces[0];
        int h = face->ascender - face->descender;
        if (h > 0)
            linked_em = fmin(32767, fmax(1, round(round(em * link.scale) * face->units_per_EM / h)));
    }
    ass_shaper_find_runs(shaper, r, text.glyphs, count);
    double measured = 0;
    FaceFit fit = base;
    for (int i = 0; i < count; ++i) {
        GlyphInfo *g = &text.glyphs[i];
        FT_Face face = g->font->faces[g->face_index];
        if (face != fit.face)
            fit = face == primary ? base :
                  fit_face(g->font, g->face_index, g->font == link.font ? linked_em : em,
                           grid, !orientation, 0, g->bold);
        if (orientation && face != primary && east && !run->column && !run->spacing)
            out->linked = true;
        if (!fit.face) goto done;
        g->font_size = fit.shape_size;
    }
    // TextOut places Latin letters separately. In whole-paragraph mode
    // libass uses nonzero hspacing only to turn off optional liga/clig.
    // The pen below applies the actual spacing. Leave required shaping,
    // mark positioning, bidi and runs in other scripts to HarfBuzz.
    for (int i = 0; i < count; ++i)
        if (text.glyphs[i].script == HB_SCRIPT_LATIN)
            text.glyphs[i].hspacing = 1;
    const bool snap = fixed_em && !orientation && !run->column && !run->vertical;
#ifdef VMOD_HB_GRID
    // The temporary shaping font inherits the parent carrying our
    // enlarged em. Scope the key to this call, including error exits.
    extern hb_user_data_key_t vmod_mark_grid_key;
    bool marked = false;
    if (snap && font->hb_fonts[0] && !FT_HAS_MULTIPLE_MASTERS(primary))
        for (int i = 0; i < count; ++i)
            if (letters[i].codepoint >= 0x300 && vmod_mark(letters[i].codepoint)) {
                marked = hb_font_set_user_data(font->hb_fonts[0], &vmod_mark_grid_key,
                                               &fixed_em, NULL, false);
                break;
            }
#endif
    bool shaped = ass_shaper_shape(shaper, &text);
#ifdef VMOD_HB_GRID
    if (marked)
        hb_font_set_user_data(font->hb_fonts[0], &vmod_mark_grid_key, NULL, NULL, true);
#endif
    if (!shaped)
        goto done;
    FriBidiStrIndex *map = ass_shaper_reorder(shaper, &text);
    if (!map)
        goto done;
    FT_Face previous = NULL;
    hb_script_t previous_script = HB_SCRIPT_UNKNOWN;
    int latin_layout = -1;
    FT_Face rule_face = NULL;
    hb_script_t rule_script = HB_SCRIPT_UNKNOWN;
    for (int i = 0; i < count; ++i) {
        if (map[i] < 0 || map[i] >= count) goto done;
        GlyphInfo *first = &text.glyphs[map[i]];
        if (first->skip)
            continue;
        FT_Face face = first->font->faces[first->face_index];
        if (face != fit.face)
            fit = face == primary ? base :
                  fit_face(first->font, first->face_index, first->font == link.font ? linked_em : em,
                           grid, !orientation, 0, first->bold);
        GlyphTransform active = rot;
        if (face != primary && fixed_em && oblique && (east || run->column))
            active = (GlyphTransform){turn, oblique_scale(axis, column_em), true, column_em, axis};
        if (first->font == link.font && fixed_em && (link.scale || link.shell)) {
            active.ppem = oblique ? oblique_scale(axis, linked_em) : linked_em;
            active.size = linked_em;
        }
        if (run->column && letters[map[i]].upright) {
            int at = map[i], end = at;
            int limit = at + (count - i < count - at ? count - i : count - at);
            bool linked = face != primary;
            // Keep a base with its marks. Stop before the next font or a
            // split cluster, even if its base still belongs to this run.
            do {
                int base = end++;
                while (end < limit && map[i + end - at] == end && vmod_mark(letters[end].codepoint))
                    ++end;
                for (int j = base; j < end; ++j) {
                    GlyphInfo *part = &text.glyphs[j];
                    if (part->font != first->font || part->face_index != first->face_index) {
                        if (base == at) linked = true;
                        else end = base;
                        break;
                    }
                }
                if (linked || end == base) break;
            } while (letters[at].upright == 1 && end < limit && map[i + end - at] == end &&
                     letters[end].upright == 1);
            if (linked) {
                bool double_half = !link.explicit_link && east_asian(letters[at].codepoint);
                if (!linked_column(r, run, text.glyphs, at, end, primary, double_half,
                                   link.shell ? link.font : NULL, column_em, grid, active, out, emit, user))
                    goto done;
                i += end - at - 1;
                continue;
            }
            if (!fit.grid) active.size = 0;
            int status = column(r, run, letters, first, at, end, column_em, grid,
                                active, out, emit, user);
            if (status < 0) goto done;
            if (status) {
                i += end - at - 1;
                continue;
            }
        }
        if (!run->vertical && !run->kerning && !run->column)
            latin_glyph(r, first, count - map[i]);
        double x = out->width, y = 0;
        for (GlyphInfo *g = first; g; g = g->next) {
            bool fixed = fixed_em && fit.grid && !g->flags;
            hb_font_t *hb = g->font->hb_fonts[g->face_index];
            double advance = (double)g->advance.x / grid;
            int kern = 0;
            if (script_kern && fixed && face == primary && g == first && !g->next &&
                g->script == HB_SCRIPT_LATIN && !vmod_mark(letters[map[i]].codepoint)) {
                FT_Glyph_Metrics *m = glyph_metrics(r, g, g->glyph_index);
                if (m && m->width >= 0) {
                    // Recover the pair adjustment in design units. Apply it
                    // to the pen, keeping the glyph's rotation centre fixed.
                    double units = round((advance - (double)m->horiAdvance / grid) * face->units_per_EM / em);
                    kern = (int)round(units * column_em / face->units_per_EM);
                    advance = (double)m->horiAdvance / grid;
                    if (!orientation) advance += kern;
                }
            }
            if (fixed && !orientation && fit.design_width && advance && hb) {
                // Undo only the extra rounding of the nominal advance.
                // Preserve any positioning adjustment made by HarfBuzz.
                double width = hb_font_get_glyph_h_advance(hb, g->glyph_index);
                double nominal = width * active.size / face->units_per_EM;
                double target = width * fit.unit;
                advance += round(target) - round(round(nominal * 64) / 64);
            }
            // An associated full-width face uses twice the rounded half-em.
            // An explicit system link keeps its own advance.
            if (fixed && !orientation && face != primary && !link.explicit_link &&
                advance == em && east_asian(letters[map[i]].codepoint))
                advance += (int)em & 1;
            if (fixed && !orientation && fit.fake_bold && advance) ++advance;
            bool cubic = cff_unit && face == primary && !g->flags;
            if (cubic && advance && hb) {
                double width = hb_font_get_glyph_h_advance(hb, g->glyph_index);
                FT_Glyph_Metrics *m = glyph_metrics(r, g, g->glyph_index);
                if (m && m->width >= 0)
                    advance += round(width * cff_unit + cff_bold) - (double)m->horiAdvance / grid;
            }
            VmodBox box;
            if (fixed && orientation)
                fixed = oriented_ink(g, g->glyph_index, active, false, &box, &advance);
            if (fixed && orientation && east && !run->column) {
                box.kern = kern;
                unsigned code = letters[map[i]].codepoint;
                bool wide = east_asian(code);
                if (run->spacing) {
                    box.nominal = face == primary && wide;
                } else {
                    hb_script_t script = hb_unicode_script(hb_unicode_funcs_get_default(), code);
                    if (script == HB_SCRIPT_COMMON && previous == face && !wide) {
                        script = previous_script;
                        wide = script == HB_SCRIPT_HAN;
                    }
                    // A Latin run with its own layout in the primary
                    // CJK face uses nominal advances even when turned.
                    bool latin = face == primary && script == HB_SCRIPT_LATIN && hb;
                    if (latin && latin_layout < 0)
                        latin_layout = hb_ot_layout_table_find_script(hb_font_get_face(hb), HB_OT_TAG_GSUB,
                                                                      HB_TAG('l','a','t','n'), NULL);
                    box.nominal = (face == primary && wide) || (latin && latin_layout);
                    box.split = previous && (face != previous || script != previous_script);
                    previous = face;
                    previous_script = script;
                }
            }
            int flags = g->flags | (fixed ? active.turn << VMOD_TURN_SHIFT : 0);
            if (cubic) flags |= VMOD_CFF_GRID;
            const double size = cubic ? fitted_scale * 16 : fixed ? active.size : 0;
            OutlineHashValue *v = outline(r, g, g->glyph_index, flags, size);
            if (!v && cubic) {
                cubic = false;
                v = outline(r, g, g->glyph_index, g->flags, 0);
            }
            if (!v) goto done;
            const ASS_Outline *ol = &v->outline[0];
            if ((g->flags & DECO_ROTATE) && g->advance.x) advance = (double)v->advance / grid;
            VmodGlyph glyph = {map[i], x + (double)g->offset.x / grid, y + (double)g->offset.y / grid,
                               advance, ol->points, ol->segments, ol->n_segments, 0, fixed || cubic ? 16 : grid, fixed || cubic,
                               fixed && orientation ? &box : NULL};
            // A shell-linked outline starts one enlarged text unit below
            // the primary baseline. Decorations keep the primary position.
            glyph.associated = fixed && link.shell && g->font == link.font;
            if (glyph.associated && !orientation) glyph.y += 1;
            // Place the glyph at a whole DC coordinate before rounding
            // the points of its path. Keep the pen's fractional advance.
            if (fixed && snap && face == primary) {
                glyph.x = floor(glyph.x + .5);
                glyph.y = floor(glyph.y + .5);
            }
            if (!orientation && east && !link.shell && (run->underline || run->strike) && !run->spacing && !run->column) {
                hb_script_t script = hb_unicode_script(hb_unicode_funcs_get_default(), letters[map[i]].codepoint);
                glyph.rule_break = rule_face && (rule_face != face || rule_script != script);
                rule_face = face;
                rule_script = script;
            }
            if ((ol->n_segments || run->orientation || run->underline || run->strike) && !emit(user, &glyph))
                goto done;
            x += advance;
            y += (double)g->advance.y / grid;
        }
        // TextOut with spacing measures one character at a time. It
        // truncates the sum for alignment, but only the spacing when
        // moving the pen. These differ for negative fractional spacing.
        if (!orientation && !run->column && run->spacing)
            measured += trunc(round((x - out->width) * out->grow) + run->spacing);
        if (run->spacing && out->grow > 1)
            out->width += (round((x - out->width) * out->grow) + trunc(run->spacing)) / out->grow;
        else
            out->width = x + trunc(run->spacing) / out->grow;
    }
    if (!orientation && !run->column && run->spacing) out->width = measured / out->grow;
    ok = 1;
done:
    active_size = saved;
    ass_shaper_cleanup(shaper, &text);
    free(text.glyphs);
    free(text.event_text);
    return ok;
}
