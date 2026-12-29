/* A small player feeding the same Matroska track to both public APIs.
 * No installed fonts, COM registration or media files are needed. */
#include "libass-vmod.h"
#include "csri.h"
#include "csri/stream.h"
#include <stdio.h>
#include <string.h>

enum { W = 320, H = 180, STRIDE = W * 4 + 5 };
static unsigned char video[H][STRIDE], csri[H][STRIDE];
static const char header[] =
    "[Script Info]\nScriptType: v4.00+\nVmoeASS: 1.1\nPlayResX: 320\nPlayResY: 180\n"
    "ScaledBorderAndShadow: yes\n[V4+ Styles]\n"
    "Style: Default,Arial,36,&H00FFFFFF,&H000000FF,&H00000000,&H00000000,0,0,0,0,100,100,0,0,1,0,0,5,0,0,0,1\n"
    "[Events]\n";
static const char title[] =
    "0,0,Default,,0,0,0,,{\\an7\\move(28,25,95,50,0,2000)\\bord2\\be2.5"
    "\\1vc(&H4529EE&,&H86AB43&,&HDDECCC&,&HF5CC17&)\\p1}m 0 0 l 134 0 109 86 20 96";
static const char lens[] =
    "1,1,Default,,0,0,0,,{\\an5\\pos(150,86)\\glass(10,.6,6,4,48)\\p1}m 0 0 l 128 0 128 64 0 64";

static int push(Vmod *ctx, csri_inst *sub, struct csri_stream_ext *ext,
                const char *packet, int start, int end)
{
    ext->push_packet(sub, packet, strlen(packet), start / 1000., end / 1000.);
    return vmod_push(ctx, packet, strlen(packet), start, end);
}

static int compare(Vmod *ctx, csri_inst *sub, int ms, int flip, int visible, int reads)
{
    /* The host owns both buffers. A CSRI bottom-up surface points at the
     * top scanline and uses a negative byte stride. Leave padding intact. */
    struct csri_frame frame = { CSRI_F_BGR_, {NULL}, {0} };
    VmodRect bounds;
    frame.planes[0] = csri[flip ? H-1 : 0];
    frame.strides[0] = flip ? -STRIDE : STRIDE;
    memset(video, 0xa5, sizeof(video));
    memset(csri, 0xa5, sizeof(csri));
    for (int y = 0; y < H; ++y) {
        for (int x = 0; x < W; ++x) {
            unsigned char *p = video[y] + x * 4;
            p[0] = (unsigned char)(2*x + ms);
            p[1] = (unsigned char)(3*y + x);
            p[2] = (unsigned char)(x - y);
            p[3] = 255;
        }
        memcpy(csri[flip ? H-1-y : y], video[y], W * 4);
    }
    csri_render(sub, &frame, ms / 1000.);
    int status = vmod_render(ctx, ms, video, sizeof(video), W, H, STRIDE,
                             VMOD_BGRA, VMOD_ON_VIDEO, &bounds);
    if (status != VMOD_OK) {
        fprintf(stderr, "%s\n", vmod_status(status));
        return 0;
    }
    if ((bounds.right > bounds.left && bounds.bottom > bounds.top) != visible ||
        vmod_reads_video(ctx) != reads) return 0;
    for (int y = 0; y < H; ++y) {
        unsigned char *row = csri[flip ? H-1-y : y];
        for (int x = 0; x < W; ++x) {
            /* CSRI's fourth byte is inverse coverage. Opaque video from
             * the C API always has alpha 255. Compare the displayed BGR. */
            if (memcmp(row + 4*x, video[y] + 4*x, 3) || video[y][4*x+3] != 255) return 0;
        }
        for (int x = W*4; x < STRIDE; ++x)
            if (video[y][x] != 0xa5 || row[x] != 0xa5) return 0;
    }
    printf("%4d ms  x [%d,%d)  y [%d,%d)  reads video %d\n",
           ms, bounds.left, bounds.right, bounds.top, bounds.bottom, reads);
    return 1;
}

#define CHECK(expr) do { if (!(expr)) { fprintf(stderr, "Failed: %s\n", #expr); goto done; } } while (0)

int main(int argc, char **argv)
{
    int result = 1;
    struct csri_fmt fmt = { CSRI_F_BGR_, W, H };
    csri_rend *renderer = csri_renderer_byname("libass_vmod", NULL);
    struct csri_stream_ext *ext = (struct csri_stream_ext *)csri_query_ext(renderer, CSRI_EXT_STREAM_ASS);
    csri_inst *sub = NULL;
    Vmod *ctx = vmod_create();
    CHECK(ctx && renderer && ext && ext->discard);
    sub = ext->init_stream(renderer, header, sizeof(header)-1, NULL);
    CHECK(sub && csri_request_fmt(sub, &fmt) == 0);
    CHECK(vmod_load(ctx, header, sizeof(header)-1) == VMOD_OK);
    if (argc > 1 && !strcmp(argv[1], "--gpu"))
        CHECK(vmod_set_gpu(ctx, VMOD_GPU_PREFER) == VMOD_OK);
    CHECK(push(ctx, sub, ext, title, 1000, 3000) == VMOD_OK);
    CHECK(push(ctx, sub, ext, lens, 1750, 4000) == VMOD_OK);
    CHECK(compare(ctx, sub, 500, 0, 0, 0));
    CHECK(compare(ctx, sub, 1500, 0, 1, 0));
    CHECK(compare(ctx, sub, 2125, 1, 1, 1));
    CHECK(compare(ctx, sub, 1500, 1, 1, 0));
    CHECK(compare(ctx, sub, 3250, 0, 1, 1));
    ext->discard(sub, 0);
    CHECK(vmod_discard(ctx, 3000) == VMOD_OK);
    CHECK(compare(ctx, sub, 1500, 0, 0, 0));
    CHECK(compare(ctx, sub, 3250, 1, 1, 1));
    /* On a seek, clear retained events before the demuxer replays packets. */
    ext->discard(sub, 1);
    CHECK(vmod_discard(ctx, -1) == VMOD_OK);
    CHECK(compare(ctx, sub, 2125, 0, 0, 0));
    CHECK(push(ctx, sub, ext, title, 1000, 3000) == VMOD_OK);
    CHECK(compare(ctx, sub, 2125, 1, 1, 0));
    printf("C and CSRI agree. C device %s, %u passes, %u fallbacks\n",
           vmod_gpu_name(ctx), vmod_gpu_passes(ctx), vmod_gpu_fallbacks(ctx));
    if (argc > 1 && !strcmp(argv[1], "--gpu"))
        CHECK(vmod_gpu_passes(ctx) > 0 && vmod_gpu_fallbacks(ctx) == 0);
    result = 0;
done:
    if (sub) csri_close(sub);
    vmod_destroy(ctx);
    return result;
}
