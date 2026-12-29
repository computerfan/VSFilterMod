/* Static CFF1 stem hints for libass-vmod's enlarged text grid. */
#ifndef VMOD_CFF_GRID_H
#define VMOD_CFF_GRID_H

/* Type 2 permits a total of 96 horizontal and vertical stems.
 * Positions and displacements are signed 16.16 character coordinates. */
enum { VMOD_CFF_MAX_STEMS = 96 };
typedef struct {
    double at, delta;
} VmodCffEdge;
typedef struct {
    unsigned x, y;
    double scale;
    VmodCffEdge edge[2 * VMOD_CFF_MAX_STEMS];
} VmodCffGrid;

FT_Error vmod_load_cff(FT_Face face, FT_UInt index, double scale, VmodCffGrid *grid);

#if defined(VMOD_FT_GRID) && defined(FT2_BUILD_LIBRARY)
#include <math.h>

/* Only the synchronous, unscaled load below owns this slot marker.
 * Leave slots that already carry client data alone. */
static void vmod_cff_clear(void *object)
{
    FT_GlyphSlot slot = (FT_GlyphSlot)object;
    slot->generic.data = NULL;
    slot->generic.finalizer = NULL;
}

FT_Error vmod_load_cff(FT_Face face, FT_UInt index, double scale, VmodCffGrid *grid)
{
    FT_GlyphSlot slot = face->glyph;
    const FT_Int32 flags = FT_LOAD_NO_SCALE | FT_LOAD_IGNORE_TRANSFORM;
    grid->x = grid->y = 0;
    if (!slot || slot->generic.data || slot->generic.finalizer || !(scale > 0))
        return FT_Load_Glyph(face, index, flags);
    grid->scale = scale;
    slot->generic.data = grid;
    slot->generic.finalizer = vmod_cff_clear;
    FT_Error result = FT_Load_Glyph(face, index, flags);
    vmod_cff_clear(slot);
    return result;
}

/* In a blue zone fit the flat edge and its overshoot separately.
 * The first BlueValues pair and all OtherBlues are bottom zones. */
static double vmod_cff_blue(CFF_Private p, double scale, double a, double b,
                            double width, double left)
{
    for (int pass = 0; pass < 2; ++pass) {
        const FT_Fixed *z = pass ? p->other_blues : p->blue_values;
        unsigned n = pass ? p->num_other_blues : p->num_blue_values;
        if (n > (pass ? sizeof p->other_blues : sizeof p->blue_values) / sizeof *z) return left;
        for (unsigned i = 0; i + 1 < n; i += 2) {
            int top = !pass && i != 0;
            double pos = top ? b : a, fuzz = p->blue_fuzz * 65536.0;
            if (pos < z[i] - fuzz || pos > z[i+1] + fuzz) continue;
            double flat = top ? z[i] : z[i+1], distance = fabs(pos - flat) / 65536;
            /* FreeType stores 1000 times BlueScale in 16.16. */
            double blue_scale = p->blue_scale / (1000.0 * 65536);
            double over = 0;
            if (distance > p->blue_fuzz && scale > blue_scale)
                over = distance < p->blue_shift ? round(distance * scale) :
                       ceil(distance * (scale - blue_scale));
            return floor(flat * scale / 65536 + .5) + (top ? over - width : -over);
        }
    }
    return left;
}

/* Snap the width and center together, then map back with a 16.16
 * reciprocal. Ghost stems describe only one horizontal edge. */
static unsigned vmod_cff_fit(CF2_ArrStack stems, size_t count, CFF_Private p,
                             double scale, VmodCffEdge *edge)
{
    if (!count) return 0;
    const double inverse = round(65536.0 / scale);
    unsigned n = 0;
    for (size_t i = 0; i < count; ++i) {
        CF2_StemHint stem = (CF2_StemHint)cf2_arrstack_getPointer(stems, i);
        if (!stem) return 0;
        double a = stem->min, b = stem->max;
        int bottom = p && b - a == -21 * 65536;
        int top = p && b - a == -20 * 65536;
        if (bottom) a = b;
        if (top) b = a;
        double width = round((b-a) * scale / 65536);
        if (width < 1 && !top && !bottom) return 0;
        double left = floor(((a+b) * scale / 65536 - width + 1) * .5);
        if (p) left = vmod_cff_blue(p, scale, a, b, width, left);
        /* Leave 1/16 to 5/32 of a DC pixel inside each edge. */
        double inset = floor(fmin(inverse * 5 / 32,
                                 fmax(inverse / 16, (width * inverse - (b-a)) * .5)));
        double low = left * inverse + (top ? -inset : inset);
        if (n && (a <= edge[n-1].at || low <= edge[n-1].at + edge[n-1].delta)) return 0;
        edge[n++] = (VmodCffEdge){a, low - a};
        if (!bottom && !top)
            edge[n++] = (VmodCffEdge){b, (left + width) * inverse - inset - b};
    }
    return n;
}

static void vmod_cff_capture(PS_Decoder *decoder, CF2_ArrStack x, CF2_ArrStack y)
{
    FT_GlyphSlot slot = (FT_GlyphSlot)decoder->builder.glyph;
    if (!slot || slot->generic.finalizer != vmod_cff_clear || !slot->generic.data ||
        !decoder->cff || decoder->cff->num_subfonts || !decoder->current_subfont)
        return;
    /* The unscaled outline and the stem coordinates must share a grid. */
    CFF_FontRecDict d = &decoder->current_subfont->font_dict;
    if (d->font_matrix.xx != 65536 || d->font_matrix.yy != 65536 ||
        d->font_matrix.xy || d->font_matrix.yx || d->font_offset.x || d->font_offset.y)
        return;
    size_t nx = cf2_arrstack_size(x), ny = cf2_arrstack_size(y);
    if (nx > VMOD_CFF_MAX_STEMS || ny > VMOD_CFF_MAX_STEMS - nx) return;
    VmodCffGrid *grid = (VmodCffGrid *)slot->generic.data;
    grid->x = vmod_cff_fit(x, nx, NULL, grid->scale, grid->edge);
    if (nx && !grid->x) return;
    grid->y = vmod_cff_fit(y, ny, &decoder->current_subfont->private_dict,
                           grid->scale, grid->edge + grid->x);
    if (ny && !grid->y) grid->x = 0;
}
#endif
#endif
