#pragma once

// A portable x64 renderer can define both _VSMOD and _M_X64 without
// linking the native compute clients or exposing a GPU surface session.
#if defined(_VSMOD) && defined(_M_X64) && !defined(VMOD_PORTABLE) && !defined(VSFM_DISABLE_GPU)
#define VSFM_NATIVE_GPU 1
#else
#define VSFM_NATIVE_GPU 0
#endif

// Whole frames on the GPU (CanvasClient.h), which the browser's can draw as well
#if defined(__EMSCRIPTEN__) && defined(VMOD_ACCEL) && !defined(VMOD_WEB_HELPERS)
#define VSFM_WEB_CANVAS 1
#else
#define VSFM_WEB_CANVAS 0
#endif
#define VSFM_CANVAS (VSFM_NATIVE_GPU || VSFM_WEB_CANVAS)

#if VSFM_NATIVE_GPU && !defined(_LUA)
#define VSFM_NATIVE_SURFACE 1
#else
#define VSFM_NATIVE_SURFACE 0
#endif
