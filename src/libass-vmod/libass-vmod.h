/* libass-vmod. Shared VSFilterMod effects, libass text layout.
 * One handle per subtitle stream. Serialize calls on a given handle.
 * All inputs are borrowed for the duration of the call only.
 */
#ifndef LIBASS_VMOD_H
#define LIBASS_VMOD_H
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#if defined(__EMSCRIPTEN__)
#define VMOD_API __attribute__((used,visibility("default")))
#elif defined(_WIN32)
#ifdef VMOD_BUILD
#define VMOD_API __declspec(dllexport)
#else
#define VMOD_API __declspec(dllimport)
#endif
#else
#define VMOD_API __attribute__((visibility("default")))
#endif

typedef struct Vmod Vmod;
typedef struct VmodRect { int32_t left, top, right, bottom; } VmodRect;
typedef struct VmodTrackInfo {
    int32_t play_res_x, play_res_y, end_ms, event_count;
} VmodTrackInfo;
enum VmodStatus {
    VMOD_OK = 0,
    VMOD_INVALID = -1,
    VMOD_BAD_SCRIPT = -2,
    VMOD_NO_MEMORY = -3,
    VMOD_NO_FONT = -4,
    VMOD_BAD_ATTACHMENT = -5,
    VMOD_NOT_LOADED = -6,
    VMOD_RENDER_ERROR = -7,
    VMOD_GPU_UNAVAILABLE = -8
};
enum VmodGpuMode {
    VMOD_GPU_OFF = 0,          /* CPU, default */
    VMOD_GPU_AUTO = 1,         /* only large jobs */
    VMOD_GPU_PREFER = 2        /* include small supported jobs */
};
/* Availability on the selected device, independent of the workload
 * thresholds in automatic mode. Each unsupported job stays on the CPU. */
enum VmodGpuFeature {
    VMOD_GPU_BLUR = 1,         /* \blur, \xblur, \yblur */
    VMOD_GPU_EDGES = 2,        /* \be */
    VMOD_GPU_NOISE = 4,        /* smooth/vein fills, Vulkan FP64 */
    VMOD_GPU_GRID = 8,         /* supported vmoe formula grids, WebGPU */
    VMOD_GPU_PARTICLES = 16    /* dense vector drawings, Vulkan / WebGPU */
};
enum VmodFormat {
    VMOD_RGBA = 0,              /* straight alpha, for ImageData */
    VMOD_BGRA = 1,
    VMOD_RGBA_PREMULTIPLIED = 2,
    VMOD_BGRA_PREMULTIPLIED = 3
};
enum VmodFlags {
    VMOD_OVERLAY = 0,          /* replace the buffer with a transparent overlay */
    VMOD_ON_VIDEO = 1          /* in place, opaque RGB video, includes refraction */
};

VMOD_API const char* vmod_version(void);
VMOD_API const char* vmod_status(int code);
VMOD_API Vmod* vmod_create(void);
VMOD_API void vmod_destroy(Vmod* ctx);

/* A failed request leaves the renderer on the CPU. Counters reset when
 * selecting a backend. The name is valid until the next selection. */
VMOD_API int vmod_set_gpu(Vmod* ctx, int mode);
VMOD_API const char* vmod_gpu_name(const Vmod* ctx);
VMOD_API uint32_t vmod_gpu_features(const Vmod* ctx);
VMOD_API uint32_t vmod_gpu_passes(const Vmod* ctx);
VMOD_API uint32_t vmod_gpu_fallbacks(const Vmod* ctx);

/* Load a UTF-8 SSA/ASS script or Matroska codec private header. The previous
 * script survives a failed load. Host attachments survive all loads until
 * destroy. Script attachments are local to the current script. */
VMOD_API int vmod_load(Vmod* ctx, const void* data, size_t bytes);
/* File input also recognizes BOM-marked UTF-16 and the per-style code
 * pages of legacy ASS files. Stream packets always use UTF-8. */
VMOD_API int vmod_load_auto(Vmod* ctx, const void* data, size_t bytes);
/* Parsed script coordinates and retained events, including expanded packed
 * lines. end_ms is the last segment end, or zero on an empty timeline. */
VMOD_API int vmod_track_info(const Vmod* ctx, VmodTrackInfo* info);
VMOD_API const char* vmod_warning(const Vmod* ctx);
VMOD_API int vmod_add_font(Vmod* ctx, const char* name, const void* data, size_t bytes);
VMOD_API int vmod_set_default_font(Vmod* ctx, const char* family);
VMOD_API int vmod_add_png(Vmod* ctx, const char* name, const void* data, size_t bytes);

/* Packet = ReadOrder,Layer,Style,Name,MarginL,MarginR,MarginV,Effect,Text.
 * All times are milliseconds. Discard events ending at or before cutoff,
 * or pass -1 to flush the event list when seeking a streamed track. */
VMOD_API int vmod_push(Vmod* ctx, const void* packet, size_t bytes, int32_t start, int32_t end);
VMOD_API int vmod_discard(Vmod* ctx, int32_t cutoff);

/* Positive stride in bytes. Rect is optional, right and bottom exclusive.
 * fps=0 uses VideoFPS from the script, falling back to 25. hdr=0 gives SDR,
 * hdr>1 selects the extra-light pass with the specified peak/SDR ratio.
 * On error the destination is left untouched. */
VMOD_API int vmod_set_video(Vmod* ctx, double fps, float hdr);
VMOD_API int vmod_render(Vmod* ctx, double time_ms, void* pixels, size_t bytes,
                         int width, int height, int stride, int format, int flags, VmodRect* rect);
/* Transparent overlay, packed to the current subtitle bounds. width and
 * height are the dimensions of the full video. The row stride is four
 * times (right - left). Empty frames have a null pixel pointer. The buffer
 * belongs to the renderer until the next render or destruction. Erase the
 * previous bounds before drawing the new region. Both outputs are required. */
VMOD_API int vmod_render_region(Vmod* ctx, double time_ms, int width, int height, int format,
                               VmodRect* rect, const uint8_t** pixels);
/* True if the last frame needs video, even after a transparent render.
 * Redraw that time with VMOD_ON_VIDEO and the actual background. */
VMOD_API int vmod_reads_video(const Vmod* ctx);

#ifdef __cplusplus
}
#endif
#endif
