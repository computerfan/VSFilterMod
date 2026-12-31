# libass-vmod in other programs

[中文](libass-vmod-library.zh-CN.md)

> New in r5.3.1-vmod.1. By qwe7989199 ([#13](https://github.com/computerfan/VSFilterMod/pull/13)).

`libass-vmod.dll` draws ASS subtitles with [all of this filter's tags](tags.md) into the picture of another program: a video player, an editor, a tool of your own. It needs neither VSFilterMod nor any registration in Windows. It is [built from the source](#building) and is not in the releases.

To use the renderer inside Aegisub, AviSynth, VapourSynth or a DirectShow player, take `VSFilterMod.dll`, which [has it too](libass-vmod.md#choosing-it).

## Two interfaces

One DLL has both:

| | Header | Times in | Pictures |
|---|---|---|---|
| C | [libass-vmod.h](../src/libass-vmod/libass-vmod.h) | milliseconds | RGBA or BGRA, straight or premultiplied, rows from the top |
| CSRI, as Aegisub uses it | [csri.h](../src/vsfilter/csri.h), [csri/stream.h](../src/vsfilter/csri/stream.h) | seconds | `CSRI_F_BGR_`, `CSRI_F_RGB_`, `CSRI_F_BGRA`, rows in either order. The renderer is `libass_vmod`, also found as `libass-vmod` and `libass-vmod_textsub` |

Two small programs show them: [smoke.c](../src/libass-vmod/tests/smoke.c) opens a script, draws a transparent overlay, updates a part of it and handles errors. [stream.c](../src/libass-vmod/tests/stream.c) hands over lines one by one, as a player does with a Matroska track, and draws them through both interfaces.

## The way through the C interface

1. **Open.** `vmod_create` makes a renderer for one subtitle track. Calls to one renderer have to come one after another; two renderers don't disturb each other.
2. **Fonts and pictures.** `vmod_add_font` and `vmod_add_png` hand over attachments, which stay until the renderer is closed. `vmod_set_default_font` names a font for what is missing. On Windows the fonts of the system are there without that.
3. **The script.** `vmod_load_auto` takes a whole file in any encoding, `vmod_load` one in UTF-8 or the header of a Matroska track. When it fails, the track from before stays. `vmod_track_info` tells the size of the script, its lines and its end, `vmod_warning` what was wrong in it.
4. **Lines as they come.** `vmod_push` takes `ReadOrder,Layer,Style,Name,MarginL,MarginR,MarginV,Effect,Text` with start and end in milliseconds. `vmod_discard(ctx, t)` forgets the lines that ended by `t`, and with -1 all of them, for a jump.
5. **The video.** `vmod_set_video` tells the frame rate, which [`\motionblur`](tags.md#flat-line-motion-blur) and [`\shutter`](tags.md#motion-blur-shutter) reckon with. With 0 the renderer takes `VideoFPS` from the script, or else 25. A second value above 1 draws the extra light for an [HDR render](hdr.md#burning-into-a-video): it is the brightest light, counted in the white of ordinary video.
6. **Draw.** `vmod_render` draws into your buffer: `VMOD_OVERLAY` a transparent picture, `VMOD_ON_VIDEO` onto the opaque frame that is in it. [Glass](tags.md#glass-glass) and other tags that show the video need the second; `vmod_reads_video` tells whether the last frame had any. On 64-bit Windows with AVX2, give it rows without a gap between them (`stride` = 4 × width) and an address that divides by 4: then a scene over a solid background that fills the frame is drawn straight into your buffer, without a copy. `vmod_render_region` gives only the rectangle that is not empty. That picture belongs to the renderer and is good until the next drawing. Erase the last one before you put the next one down, also when the next one is empty.
7. **Close** with `vmod_destroy`.

Functions that can fail return `VMOD_OK` or an error, which `vmod_status` puts into words.

## The way through CSRI

`csri_renderer_byname("libass_vmod", NULL)` finds the renderer. Call `csri_request_fmt` right after opening a script.

- **Pictures:** `CSRI_F_BGR_` and `CSRI_F_RGB_` draw onto the video. `CSRI_F_BGRA` is a transparent picture as VSFilterMod gives it: the colours are premultiplied, and the fourth byte is the other way round, 255 where nothing covers the video.
- **Lines as they come:** the extension `CSRI_EXT_STREAM_ASS` has `init_stream`, `push_packet` and `discard`. `discard(inst, 0)` forgets the lines that were over before the latest frame drawn, `discard(inst, 1)` all of them.
- **Pictures on the disk:** a script can name PNG files. To keep the renderer from reading them, set the environment variable `LIBASS_VMOD_LOCAL_IMAGES=0` for your program before it opens the script.

## Fonts

libass finds the fonts of the system by itself. For a comparison between two computers, write down which font files were taken, and use the same ones on both.

A font that is missing is replaced, and each system does that in its own way. On Windows the font that GDI takes stands in, as in the default renderer of VSFilterMod. On Linux libass asks Fontconfig and on macOS CoreText, and the web version has only the fonts it was given. So the same script can come out in other letters on another system. To have the same ones everywhere, hand over the font files with `vmod_add_font`, or name one with `vmod_set_default_font`.

One case is different from ordinary libass: Chinese characters that a font lacks. Two installations of Windows can take them from the same font and still give them another size. For the fonts of the system with code page 936, the shaper compares one fixed Han character in two fixed families once to distinguish direct association from the shell font's link policy. The Windows font mapper also resolves unavailable family names. Script text goes through HarfBuzz and FreeType for shaping and outlines. This policy check is disabled when the track supplies fonts or a default family.

## The GPU

A library built with Vulkan can give the GPU the blurs (`\blur`, `\xblur`, `\yblur`, `\be`), dense moving drawings, and noise on GPUs with 64-bit numbers in shaders. Call `vmod_set_gpu` for it: `VMOD_GPU_AUTO` gives the GPU large jobs only, `VMOD_GPU_PREFER` small ones too. `vmod_gpu_features` says what the GPU can take over, `vmod_gpu_passes` and `vmod_gpu_fallbacks` count how often it did and how often the CPU had to step in. A small job that stays with the CPU is no fallback. For the CSRI interface set the environment variable `LIBASS_VMOD_GPU=auto` or `on` before opening the stream. Without the variable, and before `vmod_set_gpu` is called, the CPU draws.

With `auto`, the CSRI interface opens the Vulkan device on the first eligible job. `on` and `vmod_set_gpu` open it at once. Empty frames and vector paths can skip font setup until the first text run. Account for this when measuring the first text or filter frame.

On x64, `VMOD_GPU_PARTICLES` reports support for dense vector drawing batches. This path requires AVX2 and Vulkan FP64. Auto mode considers batches with at least 16,384 moving drawings. While a shader compiles in the background, rendering continues on the CPU. The renderer checks initial frames against the CPU result, including bounds, before using the GPU result alone. A mismatch disables this path. Check the change in `vmod_gpu_passes` across a render to confirm dispatch.

This is apart from [the GPU setting of the filter](graphics-card.md), which the library does not read.

## Programs in a script

The programs that move [particles](made-tags.md#particles-tags-with-a-program), as in `sand.ass` and `splash.ass`, run on the CPU. The 64-bit build enables the WAMR Fast JIT by default with the same validation and instruction limit as the interpreter. If Windows disallows dynamic code, the interpreter remains available. Configure with `-DVMOD_FAST_JIT=OFF` to omit the compiler.

## Drawing onto the video

The CSRI interface can draw directly into four-byte-aligned, top-down `CSRI_F_BGR_` video with pitch equal to four times the width. The C interface also accepts fully opaque BGRA frames on this path with AVX2. The renderer defers the final batch of ordinary masks until it has checked rendering and fonts. Earlier writes save the original intervals for rollback. Other layouts retain their format and stride handling.

## Building

For the library run these commands in the x64 Visual Studio developer shell. Install the Vulkan SDK before configuring to enable the Vulkan path. Use `-DVMOD_VULKAN=OFF` or `-DVMOD_CSRI=OFF` to omit optional components. Build the full Windows plugin with [the solution instructions](building.md).

```sh
cmake -S src/libass-vmod -B build-native -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build-native
ctest --test-dir build-native --output-on-failure
cmake --install build-native --prefix dist
```

To pack it for others, from a clean Git checkout, leave CSRI enabled and run the command below after the Release build. The archive includes the DLL, import library, C and CSRI headers, [a streaming example](../src/libass-vmod/tests/stream.c), licences, matching source and a [Chinese guide](libass-vmod-library.zh-CN.md).

```sh
python src/libass-vmod/tools/package_win64.py build-native bin/libass-vmod-win64
```

The filter is distributed under the [GPL version 3](../LICENSE), and so is this library. See [the licences of the libraries](building.md#libraries) in it. How it is held against the filter's own renderer, and with what result, is in [Finding picture differences](libass-vmod-diagnostics.md).
