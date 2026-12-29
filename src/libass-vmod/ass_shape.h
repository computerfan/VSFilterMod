/* The only interface between the effect renderer and private libass types.
 * All positions are 26.6 pixels. Outline storage belongs to libass and is
 * borrowed only during the callback. */
#pragma once
#include <stddef.h>
#include <stdint.h>
#include <math.h>

// The text DC truncates the square root to single precision.
static inline float vmod_vector_length(float x, float y)
{
    const float norm = x*x + y*y;
    const float length = sqrtf(norm);
    return (double)length * length > norm ? nextafterf(length, 0) : length;
}

#ifdef __cplusplus
extern "C" {
#endif
struct ass_library;
typedef struct VmodShaper VmodShaper;
VmodShaper *vmod_shaper_create(struct ass_library *, const char *family);
void vmod_shaper_destroy(VmodShaper *);

typedef struct VmodLetter {
    unsigned codepoint;
    int upright;
} VmodLetter;

typedef struct VmodRun {
    const char *family;
    double size, spacing;
    unsigned weight;
    int italic, underline, strike, vertical, kerning, column, orientation;
} VmodRun;

typedef struct VmodBox {
    double left, top, right, bottom;
    double dx, dy;   /* directed advance before projection onto the path grid */
    int kern;        /* advance adjustment separate from the turned ink */
    int split;       /* finish the previous script or face before measuring this one */
    int nominal;     /* whole script advance instead of projected ink */
} VmodBox;

typedef struct VmodOrigin {
    double base_x, base_y;
    float inverse_x, inverse_y;
    int ascent;
} VmodOrigin;

typedef struct VmodGlyph {
    int index;       /* logical cluster in VmodLetter[] */
    double x, y, advance;
    const void *points;
    const char *segments;
    size_t count;
    int rotate;
    int grid;        /* outline units per 1/64 pixel */
    int fixed;       /* 28.4 text path, including quadratic controls */
    const VmodBox *ink;  /* unrotated bounds if the outline is already turned */
    int rule_break;  /* end the horizontal underline/strike at this origin */
    int associated;  /* placed from the shell face's cell on some Windows hosts */
} VmodGlyph;

typedef struct VmodMetrics {
    double width, cosine, sine;
    VmodOrigin primary, shell;
    VmodBox rule_box;
    double rule_advance;
    int linked;
    double grow;  /* restore the requested size after rounding a reduced text path */
    int ascent, descent;
    int line_y[2], line_size[2];
    int rule_origin[2][2], rule_delta[2][2];  /* [underline/strike][x/y] after rotation */
} VmodMetrics;

typedef int (*VmodEmit)(void *, const VmodGlyph *);
int vmod_shape(VmodShaper *, const VmodRun *, const VmodLetter *, int,
               VmodMetrics *, VmodEmit, void *);
int vmod_mark(unsigned codepoint);
int vmod_stands(unsigned codepoint);
#ifdef __cplusplus
}
#endif
