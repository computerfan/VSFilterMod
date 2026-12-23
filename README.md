# VSFilterMod, Vmoe mod

A subtitle renderer for Windows, by Vmoe Fansub. It is VSFilter with extra override tags for ASS subtitles: gradients, images, blend modes, glass, light rays, 3D scenes with a camera and lights, and more. A script can also bring tags of its own. It works in Aegisub, AviSynth, VapourSynth and DirectShow players.

- **[All tags, with pictures](docs/tags.md)**, and since which version each one is there
- **[Tags a script brings itself](docs/made-tags.md)**, with samples: smoke, ink, melting letters, sand, water
- **[What is new](CHANGELOG.md)**
- **[Building it](docs/building.md)**

![Letters that cast a soft shadow on a wall](docs/img/shadow.png)

**About softsubs:** only this filter draws all of these tags. Other players leave them out or misread them. Give a softsub with such tags only to people who play it with this filter, and offer everyone else a plain script or a hardsub. Heavy effects may also be too slow to play in real time.

This page describes r5.3.1-vmod. What is marked *(r5.3.1-vmod)* is not in r5.2.7b.

## Install

Take `VSFilterMod.dll` from the [releases](https://github.com/computerfan/VSFilterMod/releases): `x64` for 64-bit programs, `x86` for 32-bit ones.

### Aegisub

1. Close Aegisub and copy `VSFilterMod.dll` into its `csri` folder.
2. In the options, under *Advanced → Video*, set the subtitles provider to `CSRI/vmoe-vsfiltermod_textsub`. Up to r5.2.7b it was `CSRI/vsfiltermod_textsub`, the name that other builds of VSFilterMod have too, so choose it once more after updating.

### MPC-BE and other DirectShow players

1. Put the DLL where it can stay, and run `regsvr32.exe VSFilterMod.dll` there as administrator.
2. In MPC-BE, under *Options → Subtitles*, set the subtitle renderer to *VSFilter/xy-VSFilter*.

**madVR** *(r5.3.1-vmod)*: nothing to set. When madVR draws the video, the filter leaves the video as it is and draws the subtitles beside madVR, in HDR too.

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
| `hdr` | 0 | *(r5.3.1-vmod)* draws a pass for HDR, see below |
| `renderer` | `"vsfiltermod"` | *(r5.3.1-vmod)* `"libass"`: libass draws the script |

## libass

*(r5.3.1-vmod)* The DLL also holds [libass](https://github.com/libass/libass), the renderer that mpv and VLC use. It draws ordinary scripts faster, and as those players show them. It draws **none** of the tags on the tags page. It is off unless you choose it:

- **Aegisub:** the subtitles provider `CSRI/libass_textsub`. Good for seeing how a script looks to people without this filter.
- **AviSynth, VapourSynth:** `TextSubMod(..., renderer="libass")`.
- **DirectShow players:** set the DWORD `Libass` to 1 under `HKEY_CURRENT_USER\Software\Gabest\VSFilterMod\Text`, then open the video again. It holds for every script until you set it back to 0.

If the video has another size than the script, `\blur` looks different in libass: it counts in pixels of the video.

## HDR

*(r5.3.1-vmod)* [`\hdr`](docs/tags.md#brighter-than-white-hdr) makes a line shine brighter than white. Beside madVR in HDR it works by itself. For a render, draw the script twice and add the light up:

1. `S`: the script over the video, with `blend_video`, as for SDR.
2. `P`: the script over a black clip, with `blend_video` and `hdr=G`. `G` is the largest `\hdr` value of the script.
3. In linear light, with SDR white as 1, the picture is `S^2.4 + (G - 1) * P^2.4`. Put SDR white at 203 cd/m² and encode it as PQ.

Over HDR footage, a third pass with `hdr=-1` draws every line black where it covers. It tells how much of the footage's own light beyond white is still seen.

## Settings without a button

*(r5.3.1-vmod)* DWORD values under `HKEY_CURRENT_USER\Software\Gabest\VSFilterMod`, for DirectShow players:

| Value | Meaning |
|---|---|
| `General\RenderAhead` | how many frames are drawn at once. By default a quarter of the processor's threads, 2 to 8. The video then has to come as RGB32. 0: off. The video can then stay NV12, P010 or P016, with all its 10 or 16 bits, but blend modes, glass, bloom and rays do not see it |
| `General\MadVR` | 0: do not draw beside madVR |
| `Text\Libass` | 1: libass draws the scripts |

## Known issues

- OpenType fonts such as Source Han Sans come out much smaller when written vertically (`@Source Han Sans`). The filter draws fonts with GDI, as every VSFilter does, and GDI handles such fonts badly.
- Simulations, such as the smoke and ink samples, and big blurs need a lot of time and memory. Use the 64-bit version for heavy scripts.

## Where it comes from

| Based on | Version |
|---|---|
| [Masaiki/VSFilterMod](https://github.com/Masaiki/VSFilterMod) | r5.2.7, with the changes of r5.3.0, r5.3.1 and after, named in the [changelog](CHANGELOG.md) |
| [sorayuki/VSFilterMod](https://github.com/sorayuki/VSFilterMod) | r5.2.6 |
| [teplofizik/VSFilterMod](https://github.com/teplofizik/vsfiltermod) | @3651264 (Aug 21, 2014) |

**Version numbers:** the number is that of the newest community release, with `vmod` after it. r5.3.1-vmod has what Masaiki's r5.3.1 has. Later changes on the same release count up: r5.3.1-vmod.1, r5.3.1-vmod.2.

Before them came HolyWu's VapourSynth port, MPC-HC's VSFilter and Gabest's DirectVobSub. The filter is under the [GPL version 3](LICENSE). The libraries in it have licences of their own, listed in [Building it](docs/building.md#libraries).
