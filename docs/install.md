# Installing and using

Take `VSFilterMod.dll` from the [releases](https://github.com/computerfan/VSFilterMod/releases): `x64` for 64-bit programs, `x86` for 32-bit ones.

What is marked *(r5.3.1-vmod)* is not in r5.2.7b.

## Aegisub

1. Close Aegisub and copy `VSFilterMod.dll` into its `csri` folder.
2. In the options, under *Advanced → Video*, set the subtitles provider to `CSRI/vmoe-vsfiltermod_textsub`. Up to r5.2.7b it was `CSRI/vsfiltermod_textsub`, the name that other builds of VSFilterMod have too, so choose it once more after updating.

## MPC-BE and other DirectShow players

1. Put the DLL where it can stay, and run `regsvr32.exe VSFilterMod.dll` there as administrator.
2. In MPC-BE, under *Options → Subtitles*, set the subtitle renderer to *VSFilter/xy-VSFilter*.

**PotPlayer** *(r5.3.1-vmod)*: subtitles inside the file reach the filter with PotPlayer's own video decoder too, not only with another decoder.

**madVR** *(r5.3.1-vmod)*: nothing to set. When madVR draws the video, the filter leaves the video as it is and draws the subtitles beside madVR, in HDR too.

## Settings without a button

*(r5.3.1-vmod)* DWORD values under `HKEY_CURRENT_USER\Software\Gabest\VSFilterMod`, for DirectShow players:

| Value | Meaning |
|---|---|
| `General\RenderAhead` | how many frames are drawn at once. By default a quarter of the processor's threads, 2 to 8. The video then has to come as RGB32. 0: off. The video can then stay NV12, P010 or P016, with all its 10 or 16 bits and with what it says of its HDR mastering, but blend modes, glass, bloom and rays do not see it |
| `General\MadVR` | 0: do not draw beside madVR |
| `Text\Libass` | 1: [libass](#libass) draws the scripts |

## AviSynth and VapourSynth

### AviSynth

```
LoadPlugin("VSFilterMod.dll")
TextSubMod(clip, string file, int charset, float fps, string vfr, bool utf8,
           bool accurate, bool blend_video, float hdr, string renderer)
VobSub(clip, string file, bool utf8, bool accurate)
MaskSubMod(string file, int width, int height, float fps, int length,
           int charset, string vfr, bool utf8, bool accurate)
```

It takes RGB32, RGB24, YUY2 and YUV 4:2:0 with 8, 10 or 16 bits. *(10 and 16 bits: r5.3.1-vmod)*

### VapourSynth

```
core.vsfm.TextSubMod(clip clip, string file[, int charset, float fps, string vfr,
                     int accurate=0, int blend_video=0, float hdr=0, string renderer])
core.vsfm.VobSub(clip clip, string file[, int accurate=0])
```

It takes YUV420P8, YUV420P10, YUV420P16 and RGB24.

### Parameters

| Parameter | Default | Meaning |
|---|---|---|
| `charset` | 1 | character set of scripts that are not Unicode |
| `fps` | the clip's | frame rate for scripts timed in frames |
| `vfr` | – | a timecode file, for a variable frame rate |
| `utf8` | false | AviSynth: `file` is written in UTF-8, not in the system's code page |
| `accurate` | false | more exact colours at 10 and 16 bits, about twice as slow. In AviSynth: r5.3.1-vmod |
| `blend_video` | false | *(r5.3.1-vmod)* blend modes, glass, bloom and rays see the video. Needs an RGB clip (RGB32 in AviSynth) |
| `hdr` | 0 | *(r5.3.1-vmod)* draws a pass for [HDR](#rendering-hdr) |
| `renderer` | `"vsfiltermod"` | *(r5.3.1-vmod)* `"libass"`: [libass](#libass) draws the script |

## libass

> New in r5.3.1-vmod.

The DLL also holds [libass](https://github.com/libass/libass), the renderer that mpv and VLC use. It draws ordinary scripts faster, and as those players show them. It draws **none** of [this filter's tags](tags.md). It is off unless you choose it:

- **Aegisub:** the subtitles provider `CSRI/libass_textsub`. Good for seeing how a script looks to people without this filter.
- **AviSynth, VapourSynth:** `TextSubMod(..., renderer="libass")`.
- **DirectShow players:** set the DWORD `Libass` to 1 under `HKEY_CURRENT_USER\Software\Gabest\VSFilterMod\Text`, then open the video again. It holds for every script until you set it back to 0.

If the video has another size than the script, `\blur` looks different in libass: it counts in pixels of the video.

## Rendering HDR

> New in r5.3.1-vmod.

[`\hdr`](tags.md#brighter-than-white-hdr) makes a line shine brighter than white. Beside madVR in HDR it works by itself. For a render in [AviSynth or VapourSynth](#avisynth-and-vapoursynth), draw the script twice and add the light up:

1. `S`: the script over the video, with `blend_video`, as for SDR.
2. `P`: the script over a black clip, with `blend_video` and `hdr=n`. `n` is the brightest light the script names, in cd/m²: 1218 for a script that goes up to `\hdr1218`.
3. In linear light, with SDR white as 1, the picture is `S^2.4 + (n / 203 - 1) * P^2.4`. Put SDR white at 203 cd/m² and encode it as PQ.

Over HDR footage, a third pass with `hdr=-1` draws every line black where it covers. It tells how much of the footage's own light beyond white is still seen.
