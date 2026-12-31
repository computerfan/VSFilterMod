# Finding picture differences in libass-vmod

[中文](libass-vmod-diagnostics.zh-CN.md)

> New in r5.3.1-vmod.1. By qwe7989199 ([#13](https://github.com/computerfan/VSFilterMod/pull/13)).

[libass-vmod](libass-vmod.md) is meant to give the same picture as the filter's own renderer. This page says how to hold the two against each other, where in the source to look when they differ, and what the comparisons gave. It is for people who change the source. What each test program does and what it needs is in [the tests of libass-vmod](../src/libass-vmod/tests/README.md).

**The words used here:**

| Word | Meaning |
|---|---|
| the reference | a `VSFilterMod.dll` built from the commit you compare with, drawing with its own renderer. Its letters come from Windows (GDI) |
| the plugin | your `VSFilterMod.dll`, drawing with `libass-vmod` |
| the library | your `libass-vmod.dll`, through its C interface or through CSRI, the interface that Aegisub uses |
| Wasm | the renderer of your web player, `ass-vmod.wasm`, in Node or in a browser |

All of them share one parser for scripts and one code for the effects. The outlines of the letters, the order of the work, the compiler, its maths library and the processor can still change a pixel.

The results below are from 2026-12-29, from one PC with 64-bit Windows, with commit [490ea8c](https://github.com/computerfan/VSFilterMod/tree/490ea8cb6e817417f3bc624d6526b0d2aa94b366) as the reference. Other fonts and another system give other results: on another PC most `.otf` fonts had [slightly different edges](libass-vmod.md#what-looks-different) in the two renderers.

## The font, or a rounding?

Most small differences have one of these two causes.

**The font.** A script names a family of fonts, not a file. A character that the font does not have comes from another font, also in the middle of a line. The two ways that Windows has to find fonts, GDI and DirectWrite, can end at different files, and a browser knows only the files it is given. To repeat a case elsewhere, keep all of these the same: the regular, bold and italic files, the fonts for missing characters, the order of the attached fonts and the default family. Write down the SHA-256 of each file, and for a collection (`.ttc`) also which face was used. The same main file does not yet mean that every letter is the same.

In the 924 frames of [the survey of fonts](#the-survey-of-fonts), the C interface and Wasm agreed on every frame when they had the same files. Where Windows chose the fonts and Wasm was given files, 12 frames differed. All 12 asked for `Segoe UI Variable`. With the file and family that GDI had really taken, Wasm gave the same 12 frames as the reference. So the name in a script does not tell which font was used.

**A rounding.** An example from the lens: the cosine of one angle came out as `0.98908113037461864` in one build and as `0.98908113037461876` in the other. After interpolation, the coverage of a mask was 1 in one, and the last number below 1 in the other. Cutting it off to a whole level turns that into a visible step. These are the places to look at:

- the sines and cosines in `WasmLens.h`, the distortion in `MatteDepth.cpp`, and the size of the aperture in `Rasterizer.cpp`
- for many small particles, the order of the multiplications in `gpu/exposure.glsl` and in `ParticleExposure`. Both take 1 divided by the number of steps in double precision first, and multiply the place of each step by it. Dividing straight away gives another rounding at the last step of some shutters with three steps
- `\distort`, on another kind of processor. The filter and the library use the processor's own quick estimate of 1/x there (`_mm_rcp_ps`). It is right to 0.03 %, but not the same in every processor. Wasm imitates the estimate of the PC that the results below come from. On a PC with an AMD processor (Zen 4), `parity.py` and `timeline.py` report `\distort` between the library and Wasm, and no other tag: 767 pixels along the edges of the letters, by up to 28 levels of 255. With the same estimate in both, not one pixel differs

**Neither of the two** explains a line that is missing, a whole layer in another place, a background that is read wrongly, a picture that changes after a jump, or pixels that change with the GPU. Look for the cause of each of these by itself. There is one exception. When the GPU draws whole frames, light may be a little off: by 1 level of 255 [in the filter](graphics-card.md#what-to-know-before-you-use-it), and by up to 3 [in a browser](libass-vmod-web.md#whole-frames).

## Finding the first step that differs

Keep the input the same: the video frame and its pixel format, the visible part of the picture, the script file, the attached fonts, the way the video is decoded, the time that is really played, and the frame rate. Then go down this list and stop at the first step that differs. The paths start at the root of the repository.

| Step | What to compare first | Where in the source |
|---|---|---|
| 1 | the times the player uses, the number of lines in the track, packets that were thrown away, warnings | `watchVideo` in `src/libass-vmod/web/player.mjs`, `csri.cpp` and `vmod.cpp` in `src/libass-vmod`. CSRI and the player round seconds to the nearest 100 ns, and pass them on to an interface that counts in milliseconds |
| 2 | names of tags, their values, animations, formulas of a script's own tags | `src/subtitles/TagTable.h`, and `SplitSSATags`, `ParseSSATag`, `ParseMadeTag` and `CurveOf` in `src/subtitles/RTS.cpp`. For the [ready-made lettering](lettering.md) also `LayerPresets.h` |
| 3 | the font file really used, the face in a collection, the numbers of the glyphs, the weight, the advance, ascent and descent | `CText::CText` and `CText::CreatePath` in `RTS.cpp`. In `src/libass-vmod`, `Shape` in `AssText.cpp`, and `choose_families` and `vmod_shape` in `ass_shape.c` |
| 4 | the points of the outline before it is transformed, where the first stroke begins, the centre of rotation, what is drawn ahead of its time, the place of the shadow | `CWord::Paint`, `FrameDraw::Draw`, `PaintNoted` and `DrawLine` in `RTS.cpp`. The same scene with drawings (`\p1`) in place of words takes the letters out of the question |
| 5 | the camera, groups, the order in which hidden layers are drawn, the edges of masks | `RenderFrame`, `SortCards` and `HiddenGroupsFirst` in `RTS.cpp`, `CardPlane::Ray` and `Place` in `MatteDepth.cpp` |
| 6 | the number of steps of a motion, how a shutter adds up, the halves of a lens blur or a blur | `MotionPlan`, `SpreadPlane`, `Iris` and `LensBlur` in `Rasterizer.cpp`. Compare with the GPU off first, then on, and look at how often it ran and how often the CPU had to take over |
| 7 | the bounds of the output, its transparency, whether it says that it needs the video, the same frame on the main thread and in the worker | `vmod_render` and `vmod_render_region` in `src/libass-vmod/vmod.cpp`, `worker.mjs` and `render-worker.mjs` in `src/libass-vmod/web`. Compare what lies on the video as opaque RGBA, and all the bytes of CSRI apart from it |

**Did a change touch how tags are read?** In a Git checkout, `tag_map.py` answers that. It holds the table of tags, the ready-made lettering and the parser against the commit you name, and stops if any of them differs. If they are the same, it writes a list of the 134 tags: the values each one is tested with, and the line where it is read, in that commit and in your source. The headings in that list are in Chinese. It says nothing about letters and effects.

```sh
python src/libass-vmod/tests/tag_map.py origin/master --output tag-map.md
```

## Many effects at once

Run these at the root of the source. Put in your own paths for the reference, the plugin, the library and the `web` folder of the web player. You need Python with NumPy, Node, Arial and SimSun. Leave `--vulkan` out if the library is built without Vulkan. The report then has no comparison of CPU and GPU.

```sh
python src/libass-vmod/tests/mixed.py build-native/libass-vmod.dll --upstream original/VSFilterMod.dll --web dist/web --controls --seed 613207 --cases 128 --current-formulas --vulkan --exact --report mixed.json
python src/libass-vmod/tests/mixed.py build-native/libass-vmod.dll --upstream original/VSFilterMod.dll --web dist/web --controls --cards --seed 132771 --cases 36 --current-formulas --vulkan --exact --report mixed-current.json
python src/libass-vmod/tests/particles.py build-native/libass-vmod.dll --upstream original/VSFilterMod.dll --plugin "bin/x64/VSFilter/Release (MOD)/VSFilterMod.dll" --web dist/web --report particles.json
```

`mixed.py` makes scripts by chance, as [`check_random.py`](../tests/README.md#two-builds-side-by-side) does, over the same gradient and with seven times for each script. Four modes cover mixed effects, masks, the lens and the aperture. `--controls` draws each script a second time with outlines in place of the words and what is written among them. `--cards` adds a moving mask under each of the five lenses, with a camera that moves, distorts and zooms. Empty frames and repeated times count as well.

Each column shows how many frames were the same, out of how many. CSRI is compared in every byte, and Wasm as opaque RGBA on the video.

| Scripts | The reference and the library (CSRI) | The library and Wasm in Node | The library on the CPU and on the GPU (Vulkan) |
|---|---:|---:|---:|
| seed 613207, 128 scripts in 8 groups, one thread | 7,168 / 7,168 | 7,168 / 7,168 | 7,168 / 7,168 |
| seed 132771, 36 scripts in 13 groups, one thread | 3,276 / 3,276 | 3,276 / 3,276 | 3,276 / 3,276 |
| seed 1200991, 64 scripts in 13 groups, several threads | 5,824 / 5,824 | 5,824 / 5,824 | 5,824 / 5,824 |

The last row is the second command with `--seed 1200991 --cases 64` and the web player [for several threads](libass-vmod-web.md#more-than-one-thread). All three have `--current-formulas`: two formulas of the generator use the names `a` and `bw`, which do not exist. This option writes `bx/w, by/h` for `bx/bw, by/bh`, and `body(x,y)*.5` for `a*.5`, as in [the names a formula can use](made-tags.md). Both renderers get the same script, and neither may give a warning.

**What the report says:**

- `gdi` compares the reference with the library, with the fonts that Windows chooses, in every byte of CSRI. `visible` compares only what one sees. `files` compares the library with chosen fonts and with given files. `filesVsGdi` and `webVsGdi` hold the library and Wasm with given files against what one sees of the reference.
- `web` compares the library and Wasm with the same files, `gpu` the library on the CPU and on the GPU. Each difference has the number of pixels, the greatest difference, and the first pixel that differs with both colours.
- `--survey` lets differences between the library and Wasm pass and only writes them down. Repeated times, warnings, background reads and the GPU are still checked. Without it, a single pixel is an error. `--exact` also asks for the same picture as the reference, and the same with chosen and given fonts.
- To see one script again, take its seed and its number, as in `--seed 132771 --first 12 --cases 1`, and leave the other options as they were. A single script may have nothing in it for the GPU.
- To play the same scripts in a browser, use `browser.py` with `--mixed mixed-current.json`, `--upstream`, the library and the web folder. The browser is held against the frames that the same Wasm gave in Node.

`particles.py` draws 127, 128, 511 and 512 drawings, still and with motion blur, because Windows takes another path from 128 and from 512 on. Each has five times, and the last is the first again.

These numbers hold for these scripts on that PC. They are no measure of how many scripts in the world look the same.

## Each tag, seeking, and the samples

`parity.py --exact --web` holds the reference, the plugin, the library and Wasm against one another, with one scene for each tag: 640 × 270 at 2200 ms, with Arial and Times New Roman. `browser.py --upstream` does the same for the main thread and the worker of a browser. The commands are in [the description of the tests](../src/libass-vmod/tests/README.md#all-in-one-go). Other sizes, angles, missing characters or a bold made by the computer can still differ. If you send in a script that does, send the regular, bold and italic font files along.

**Seeking.** `timeline.py` draws each scene at 19 times in one go: before, at and after its beginning and end, at fractions of a millisecond, twice at the same time, and backwards. `browser.py --timeline` repeats that in a browser. On that PC the 134 scenes made 2,546 frames, 421 of them empty, with 274 different pictures. The plugin and the library gave the bytes of the reference on all of them, and Wasm the same visible pixels.

**The samples.** `samples.py` draws every script in [docs/samples](samples/README.md) as it is, at ten times each, two of them backwards. `browser.py --samples` repeats that in a browser with the same fonts. On that day there were 11 scripts, which made 110 frames of 512 × 288. The plugin and the library gave the bytes of the reference on all of them. With the same fonts, the C interface and Wasm agreed, and so did the CPU and the GPU.

With `--controls` it also draws `sand.ass` and `splash.ass` with outlines in place of the words. All 20 frames of these were the same too. This matters because the sand begins where the letters are: a slightly different edge gives other grains for the rest of the line. With outlines, only the program that moves the grains is compared.

## The survey of fonts

When Windows does not have a font and the script brings none, libass-vmod takes the family that GDI puts in its place. That includes names that only DirectWrite knows, such as `Noto Sans CJK SC`, which GDI knows as one family for each weight. A browser reads no fonts from the system. To have the same choice in both, give both the same files and a default family. A character that the font does not have can still come out as an empty box.

Each frame is 640 × 270 at 2200 ms. CSRI is compared with its transparency, Wasm as opaque RGBA. The scenes of the tags are counted by themselves.

| What was compared | The same |
|---|---:|
| the scenes of the tags, the reference and libass-vmod | 134 / 134 |
| 65 families of fonts, the reference and libass-vmod (CSRI) | 924 / 924 |
| the same, the plugin and the library (CSRI) | 924 / 924 |
| the same font files, the C interface and Wasm in Node | 924 / 924 |
| the library with the fonts Windows chooses, and Wasm with given files | 912 / 924 |
| the same, with the main font of the reference given to Wasm | 924 / 924 |
| the reference, and Wasm with given files | 912 / 924 |
| the same, with the main font of the reference given to Wasm | 924 / 924 |

**The 12 frames** asked for `Segoe UI Variable`. GDI on that PC took SimSun (`simsun.ttc`) for that name, while Wasm had been given `SegUIVar.ttf`. With the font that GDI had taken, and the script left as it was, all 12 were the same as the reference. The report keeps both results.

The frames are in several groups. `holdout` and `holdout-variable` have 204, `scripts` has 240 and `postscript` 54. All were the same as the reference, but all have been used to find faults, so they are no blind test. The last group has outlines of the CFF 1 format, with hints for the strokes. A font that switches its hints in the middle of a letter, or is transformed in a way the renderer cannot hint, can still be drawn without them.

**The options of `typography.py`:**

- Without options it draws 630 frames. `--group scripts --group postscript` draws the other 294.
- `--strict-files` asks for the same picture from the C interface and Wasm with the same files. `--strict-web` also asks for it with the fonts that Windows chooses. On that PC, that fails on the 12 frames.
- `--audit-fonts` asks GDI which main font it takes for each scene, checks the whole file by its SHA-256, and draws the scene again with that file alone. It cannot tell which font a single missing character came from, which face of a collection was used, or how a variable font was set.
- Fonts that are missing are listed. Nothing is downloaded, and no font of the system is passed on.

`gallery.py` makes a page out of the report, with the pictures side by side, that works without a network. It checks the fonts and the frames, and draws the reference, the library and Wasm again. With a report made with `--audit-fonts`, you can switch between chosen, given and GDI's fonts on the same frame. You can filter by file, font, text and the number of pixels that differ, and click a picture to enlarge it. The commands are in [the description of the tests](../src/libass-vmod/tests/README.md#the-survey-of-fonts).

## Tags with one another, and scripts made by chance

These run on Windows, at the root of the source, with 64-bit Python 3.10 or newer and NumPy. They need the reference twice, built from the same commit: once without the GPU, with `/p:VSFMEnableGPU=false`, and once as usual. In the examples they are `mainline\cpu-x64\VSFilterMod.dll` and `mainline\x64\VSFilterMod.dll`, and the library is `sdk\bin\libass-vmod.dll`. Give each run a new file to write to.

**The speed of each tag.** The two DLLs take turns on a picture of 1920 × 1080. Each tag gets 6 frames to warm up, and then 36 frames at 30 a second are timed. Only the drawing itself counts (`csri_render`). The result is the median over the rounds of the mean time of a frame.

```bat
python src\libass-vmod\tests\compare_win64.py --set tags --mainline mainline --sdk sdk\bin\libass-vmod.dll --mode off --engines cpu sdk --high-qos --rounds 7 --positive --check-effect --out cpu.jsonl
python src\libass-vmod\tests\compare_win64.py --set tags --mainline mainline --sdk sdk\bin\libass-vmod.dll --mode auto --engines auto sdk --high-qos --rounds 7 --positive --check-effect --out auto.jsonl
python src\libass-vmod\tests\summarize_win64.py cpu.jsonl auto.jsonl --output results --limit 1.10 --strict
```

`results\tags.csv` has the times and the pixels that differ, for each tag in both modes. With `--strict` the program ends with an error if the library takes more than 1.10 times as long for any of them. The times and the pictures are judged apart from each other. Whether a tag has any effect at all is tried outside of the timing, by drawing the scene without it. For `\hdr` that is done through the C interface, with HDR switched on.

The filter starts with the GPU off. For the second run the program sets `VSFILTERMOD_GPU_BACKEND=auto` and `LIBASS_VMOD_GPU=auto` for itself alone, and your players keep their setting. In this mode the CPU may still do the work. To see what really went to the GPU, run it again with `--trace`, and do not use the times of that run.

**Each tag with groups of effects.** This puts each tag together with 14 groups in turn: rotation, animation, karaoke, masks, light, Chinese, vertical text, small bold letters, lines under single letters, mixed scripts and others. Three groups put Chinese in place of the words, so they leave out `\fe`, whose scene is in Windows-1251. The times go backwards once and repeat one frame.

```bat
python src\libass-vmod\tests\combined_win64.py --mainline mainline --sdk sdk\bin\libass-vmod.dll --controls --out mix.jsonl
python src\libass-vmod\tests\combined_win64.py --mainline mainline --sdk sdk\bin\libass-vmod.dll --controls --replay mix.jsonl --out retry.jsonl
```

- `--controls` takes the tag out again in both renderers, to see whether it still shows among the others.
- `--replay` runs only the scenes that differed, at the same times and the same size.
- The four numbers of `delta` are the pixels that differ in any channel, those that differ in colour, the greatest difference in colour, and the greatest in the fourth byte.
- `--themes projection` tries light rays without a glow.

**The speed of the same.** This has 15 groups, those 14 and the light rays. In four of them the long line of `\q` leaves the picture, so a short line is added. That makes 2,011 scenes. All are compared pixel by pixel. If the reference draws nothing in the timed frames of a scene, only the picture counts, not the time.

```bat
python src\libass-vmod\tests\compare_win64.py --mainline mainline --sdk sdk\bin\libass-vmod.dll --set tags --positive --combinations --mode off --engines cpu sdk --warmup 4 --frames 10 --rounds 3 --high-qos --out mix-cpu.jsonl
python src\libass-vmod\tests\compare_win64.py --mainline mainline --sdk sdk\bin\libass-vmod.dll --set tags --positive --combinations --mode auto --engines auto sdk --warmup 4 --frames 10 --rounds 3 --high-qos --out mix-auto.jsonl
python src\libass-vmod\tests\summarize_win64.py mix-cpu.jsonl mix-auto.jsonl --combinations --output mix-results --limit 1.10 --strict
```

Add `--bloom-fades` to all three, with new files to write to and `--warmup 6 --frames 36` in the first two, to try only the 12 pairs of a glow with `\fad` or `\fade`. The results are then `bloom-fades.csv` and `bloom-fades.json`. The glows are grey, almost grey (one level off), coloured, with a gradient, changing in colour, and clipped. This command tries the same with jumps back and repeated times:

```bat
python src\libass-vmod\tests\combined_win64.py --mainline mainline --sdk sdk\bin\libass-vmod.dll --themes glow-red glow-gray glow-tint glow-gradient glow-ramp glow-clip --names fad fade --size 1919x1079 --times 1040 2117 3440 4220 4220 4470 1820 2117 --controls --strict --out glow-seek.jsonl
```

**Scripts made by chance,** with several lines, masks, the lens and depth of field. This makes 512 scripts in each of four groups, 2,048 in all, and draws each at seven times. The log keeps the seed and number of each script and the checksums of both DLLs, and a replay checks the script, the background and the times.

```bat
python src\libass-vmod\tests\random_win64.py --mainline mainline --sdk sdk\bin\libass-vmod.dll --seed 1517 --cases 512 --out random.jsonl
python src\libass-vmod\tests\random_win64.py --mainline mainline --sdk sdk\bin\libass-vmod.dll --replay random.jsonl --out random-retry.jsonl --strict
```

**The first frame, and many particles.** The first command starts a fresh process and draws an empty frame, a drawing, words and a wide blur, and then jumps back. The second holds every byte and the bounds that the GPU gives against those of the CPU: scaled, turned and clipped drawings, another device, and lines that arrive while playing. Both need a library built with Vulkan. Without it, run the first one without `--vulkan`.

```bat
python src\libass-vmod\tests\first_use.py sdk\bin\libass-vmod.dll --vulkan --stack-kib 256
python src\libass-vmod\tests\gpu_particles.py sdk\bin\libass-vmod.dll
```

## Speed in a browser

**Beside JASSUB, with ordinary scripts.** [JASSUB](https://github.com/ThaUnknown/jassub) shows ASS subtitles on web pages with libass. `compare_web.py` lets JASSUB and libass-vmod take turns in one browser, with the same font file, script, times and size. You need Playwright for Python with its Chromium Headless Shell, esbuild and JASSUB 2.5.40. The first value is the folder of the build.

```sh
python src/libass-vmod/tests/compare_web.py build-parallel --jassub node_modules/jassub --font C:/Windows/Fonts/arial.ttf --width 1920 --isolated --offscreen --accelerated --rounds 7 --frames 84 --report common.json
python src/libass-vmod/tests/compare_web.py build-parallel --jassub node_modules/jassub --language zh --font C:/Windows/Fonts/simhei.ttf --width 1920 --isolated --offscreen --accelerated --rounds 7 --frames 84 --report common-zh.json
```

Both use the build for several threads on a page that is isolated from others, and the worker shows the frames itself. The time runs from the request until the frame is on the canvas, with the messages between the threads. Each round has 10 frames to warm up and 84 that are timed. The result is the median of the means of 7 rounds, one divided by the other. The report also has the first frame, each single time, the 95th percentile, how often a frame took longer than 30 or 60 frames a second allow, how much of the picture is covered, and the checksums of the fonts. `--profile` looks into the worker and the messages by themselves. The two shape letters in different ways, so their outlines can differ. This filter's own tags and the playing of a whole video have to be measured apart from this.

**A whole script from beginning to end.** `preview.py` plays the [preview](libass-vmod-web.md#trying-a-script) in the same Chromium. The font is given as a file, so nobody has to allow access to the fonts of the system. Put in another script and its fonts to try that.

```sh
python -m playwright install chromium --only-shell
python src/libass-vmod/tests/preview.py bin/libass-vmod-web/libass-vmod.html docs/samples/sand.ass C:/Windows/Fonts/georgiab.ttf --modes auto webgpu auto --report playback.json
```

Each round plays over the picture that comes with the preview, 960 × 540, and checks that each time of 30 frames a second is there. In the report, `fps` comes from the time between the first and the last frame on the canvas, `workerMs` is the time of one job there and back, and `gpuPasses` is how many passes the GPU really made. The time of a single frame does not give the frame rate: waiting for the screen, putting the page together and a slow frame now and then are not in it. With a real video, its size, its decoding and its clock come in as well.
