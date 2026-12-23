# Installing

Take `VSFilterMod.dll` from the [releases](https://github.com/computerfan/VSFilterMod/releases): `x64` for 64-bit programs, `x86` for 32-bit ones. For AviSynth and VapourSynth see [their page](avisynth-vapoursynth.md).

What is marked *(r5.3.1-vmod)* is not in r5.2.7b.

## Aegisub

1. Close Aegisub and copy `VSFilterMod.dll` into its `csri` folder.
2. In the options, under *Advanced → Video*, set the subtitles provider to `CSRI/vmoe-vsfiltermod_textsub`. Up to r5.2.7b it was `CSRI/vsfiltermod_textsub`, the name that other builds of VSFilterMod have too, so choose it once more after updating.

## MPC-BE and other DirectShow players

1. Put the DLL where it can stay, and run `regsvr32.exe VSFilterMod.dll` there as administrator.
2. In MPC-BE, under *Options → Subtitles*, set the subtitle renderer to *VSFilter/xy-VSFilter*.

**madVR** *(r5.3.1-vmod)*: nothing to set. When madVR draws the video, the filter leaves the video as it is and draws the subtitles beside madVR, in HDR too.

## Settings without a button

*(r5.3.1-vmod)* DWORD values under `HKEY_CURRENT_USER\Software\Gabest\VSFilterMod`, for DirectShow players:

| Value | Meaning |
|---|---|
| `General\RenderAhead` | how many frames are drawn at once. By default a quarter of the processor's threads, 2 to 8. The video then has to come as RGB32. 0: off. The video can then stay NV12, P010 or P016, with all its 10 or 16 bits, but blend modes, glass, bloom and rays do not see it |
| `General\MadVR` | 0: do not draw beside madVR |
| `Text\Libass` | 1: libass draws the scripts |
