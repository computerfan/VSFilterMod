/* TextOut grid arithmetic for the enlarged outlines in libass-vmod.
 * Included by our private FreeType build. Only the shaping adapter asks
 * for monochrome hinting. Ordinary libass uses the stock interpreter.
 */
#ifndef VMOD_TT_GRID_H
#define VMOD_TT_GRID_H

#if defined(TT_SUPPORT_SUBPIXEL_HINTING_MINIMAL) && defined(FT_INT64)
#include <math.h>

#define VMOD_TT_MONO(ctx) ((ctx)->mode == FT_RENDER_MODE_MONO)

/* The short fixed-point multiply rounds half steps toward positive
 * infinity. It is available if the reduced numerator fits in one byte.
 * A 16.16 scale has a power-of-two denominator, so its lowest set bit
 * is the common factor. Larger numerators round ties away from zero. */
static inline FT_Long vmod_grid_scale(FT_Long value, FT_Fixed scale)
{
    const FT_UInt32 factor = (FT_UInt32)scale;
    if ((factor >> 8) < (factor & (0u - factor)))
        return (FT_Long)(((FT_Int64)value * scale + 32768) >> 16);
    return FT_MulFix(value, scale);
}

/* Convert directly to a unit vector in 2.14. Going through 16.16 then
 * truncating can shift a long diagonal by one or more grid units. */
static void vmod_grid_unit(FT_F26Dot6 x, FT_F26Dot6 y, FT_UnitVector *v)
{
    double length = sqrt((double)x * x + (double)y * y);
    v->x = (FT_F2Dot14)round(x * 16384.0 / length);
    v->y = (FT_F2Dot14)round(y * 16384.0 / length);
}

static inline FT_Long vmod_grid_product(FT_Long a, FT_F2Dot14 b)
{
    return (FT_Long)(((FT_Int64)a * b + 8192) >> 14);
}

/* Project each component independently. Even a vector with its major
 * component rounded to 1 can still have a nonzero minor component. */
static FT_F26Dot6 vmod_grid_dot(FT_UnitVector v, FT_Long x, FT_Long y)
{
    return ADD_LONG(vmod_grid_product(x, v.x), vmod_grid_product(y, v.y));
}

static FT_F26Dot6 vmod_grid_project(TT_ExecContext ctx, FT_Pos x, FT_Pos y)
{
    return vmod_grid_dot(ctx->GS.projVector, x, y);
}

static FT_F26Dot6 vmod_grid_dual(TT_ExecContext ctx, FT_Pos x, FT_Pos y)
{
    return vmod_grid_dot(ctx->GS.dualVector, x, y);
}

static FT_Long vmod_grid_delta(FT_Long distance, FT_F2Dot14 dir, FT_Long dot)
{
    if (dot >= 16384)
        return vmod_grid_product(distance, dir);
    /* The half-divisor bias is positive for both directions.
     * Division then truncates toward zero, including negative moves. */
    return (FT_Long)(((FT_Int64)distance * dir + FT_ABS(dot) / 2) / dot);
}

static void vmod_grid_move(TT_ExecContext ctx, TT_GlyphZone zone,
                           FT_UShort point, FT_F26Dot6 distance)
{
    FT_UnitVector p = ctx->GS.projVector;
    FT_UnitVector f = ctx->GS.freeVector;
    FT_Long dot = p.x == f.x && p.y == f.y ? 16384 : vmod_grid_dot(p, f.x, f.y);
    if (!dot)
        return;

    /* Preserve the interpreter's near-orthogonal movement guard. */
    if (ctx->moveVector.x) {
        FT_Long dx = vmod_grid_delta(distance, f.x, dot);
        zone->cur[point].x = ADD_LONG(zone->cur[point].x, dx);
        zone->tags[point] |= FT_CURVE_TAG_TOUCH_X;
    }
    if (ctx->moveVector.y) {
        FT_Long dy = vmod_grid_delta(distance, f.y, dot);
        zone->cur[point].y = ADD_LONG(zone->cur[point].y, dy);
        zone->tags[point] |= FT_CURVE_TAG_TOUCH_Y;
    }
}

static void vmod_grid_vectors(TT_ExecContext ctx)
{
    FT_UnitVector p = ctx->GS.projVector;
    FT_UnitVector d = ctx->GS.dualVector;
    FT_UnitVector f = ctx->GS.freeVector;
    if (p.x && p.y)
        ctx->func_project = vmod_grid_project;
    if (d.x && d.y)
        ctx->func_dualproj = vmod_grid_dual;
    if ((p.x && p.y) || (f.x && f.y))
        ctx->func_move = vmod_grid_move;
}

#endif
#endif
