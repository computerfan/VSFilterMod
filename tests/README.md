# Tests

These draw frames with a built filter, through the CSRI interface that Aegisub uses, and hold them against what they must be. Most checks draw a thing two ways that have to give the same frame: a tag made by the script against the same formulas worked out in Python, a curve against the same script written without it, a line moved by a formula against the line put where the formula says.

```cmd
python tests\run.py
python tests\run.py "bin\x64\VSFilter\Release (MOD)\VSFilterMod.dll" curve
```

The first line tries the 64-bit filter where the solution builds it. The second names the filter, and runs only the files with `curve` in their name. The environment variable `VSFILTERMOD_DLL` names the filter too, also for a test file run alone. `set TESTS_SHOW=1` shows every check, not only the ones that fail.

You need a 64-bit Python with numpy, and the font Arial. Where the Python has zstd (3.14, or the module `zstandard`), `t_pack.py` also packs with it; without, it tries zstd from frames written down in the file. No player is used, and nothing is written to disk but a few small scripts of `t_pack.py`, in the temporary folder, which it removes.

On GitHub, the workflow runs them after every build, as the job `test`.

## What each file tries

| File | What it tries |
|---|---|
| `t_fill.py` | a tag `on fill`: every pixel against the reference interpreter, at 1, 2 and 3 times the script's size; the tags of ASS around it (`\t`, `\fad`, `\clip`, `\kf`, `\blend`, a `\3d` card); `video()`, `body()`, `edge()` |
| `t_video.py` | successive `video()` reads by a layer behind, a fill, two layers over and the next line, with changing pictures, frame sizes, padded rows and negative strides |
| `t_video_view.py`, `t_plane_io.py` | reads at row boundaries, overlapping reads and writes, and requests for a single plane |
| `t_repaint.py`, `t_clip_paint.py`, `t_paint_fields.py` | reused layout against fresh renders of animated clips and colours, including out-of-order frames |
| `t_clip_rows.py`, `t_gradient_row.py`, `t_layer_rows.py`, `t_mask_rows.py` | wide rows against independent scalar strips or single pixels |
| `t_noise_row.py`, `t_noise_paint.py`, `t_still_noise.py` | wide noise fills compared with narrow strips, colour changes and reuse of static patterns |
| `t_widen_memo.py` | outline reuse with the same dimensions but different shapes, and busy rows compared with smaller batches |
| `t_scene_batch.py`, `t_seek.py`, `t_jacobi.py` | changes between plain and grouped lines, simulation checkpoints and repeated pressure passes |
| `t_rays_rim.py`, `t_rays_scale.py` | the edge of `\rays` and reduced grids at odd dimensions and on seeks |
| `t_layer.py` | layers and passes against the reference, pixel by pixel; then clips, fades, groups and blend modes around them, and [`\mask(name)`](../docs/tags.md#the-layers-of-the-scripts-own-tags), under which a layer painted like the letters has to come out like the letters |
| `t_sim.py` | sims against the same rules written in Python; frames played in any order give the same pictures; a line that moves |
| `t_wrong.py` | a mistake turns off its own tag and no other; impossible values and broken uses are drawn without a fault |
| `t_curve.py` | curves in a `\t`: from the header and in the line, beyond the ends, with colours and alphas, with mistakes |
| `t_middle.py` | `\1noise` and `\mask` with `screen` 0, `\1img` and `bx` `by` of a made tag stay where they are on a word that lies between two pixels, and a pattern stays at the middle of a word that grows, turns, or gets a blur or a border |
| `t_moves.py` | a curve behind a move or a fade, a curve that gives the place, the ready-made curves; `\3dsbas`, and `\ortho` and `\jitter` on a `\camera` line |
| `t_bloom.py` | glows of lines that follow one another, [drawn as one](../docs/tags.md#glow-bloom), against the same glows drawn one by one and against one glow of the summed strength; that what is drawn between and above them stays in its place, and that nothing flickers while the letters move |
| `t_blur.py` | `\blur`, `\xblur` and `\yblur` of a box against the same blur worked out in Python, `\be` against its own rule; that a faint glow has [every level there is](../docs/tags.md#soft-edges-without-steps), and that letters without blur are as they were |
| `t_dither.py` | [`\dither`](../docs/tags.md#fine-noise-instead-of-steps-dither): every pixel of blurs, gradients, fades, cards, light and made tags is the exact colour with the pattern added, cut to a whole level; plain colours stay to the bit; many faint glows on one spot build no grain; what ends the tag, and that it stands still |
| `t_samples.py` | [`samples`](../docs/made-tags.md#smooth-edges-and-colours) of a made tag: every pixel is the mean of the formulas at the 4, 8 or 16 places in it; opacity, layers and clamping; stripes in turned letters; mistakes in the item turn the tag off |
| `t_grad.py` | a plain colour beside a gradient, an image or a pattern ([what changed in r5.3.1-vmod](../docs/tags.md#a-plain-colour-beside-a-gradient)): `\1c` after `\1vc`, the two fills of a karaoke line, colours with alpha and under a fade, a colour reached by `\t` on a gradient |
| `t_letters.py` | a pattern [on the letters](../docs/tags.md#a-pattern-on-the-letters-screen-2): small marks drawn as part of the word show where a point of it is seen when it is scaled, turned, leaned or put on a card, and the pattern (`\1noise`, `\mask`, `lx` `ly` of a made tag, in fills and layers) has to be there as it is on the word at rest; a tag with names of its own called `lx`, `ly`, `lw` |
| `t_vert.py` | [`\vert`](../docs/tags.md#vertical-text-vert): in two fonts whose letters are boxes, one `.ttf` and one `.otf`, every pixel of a vertical line: which letters stand and which lie, their vertical forms, their places and their spacing; then the tag in syllables, in a `\t` and before a `\r`, lines under and through the letters, letters the font does not have, joined and broken characters |
| `t_lens.py` | [`\dof` and `\shutter` over what is on the letters](../docs/tags.md#what-is-on-the-letters-is-blurred-too): gradients, patterns, light, a half sung word and made tags, sharp and blurred: the blurred picture has to be the sharp one under the lens's iris, worked out in Python, or the mean of the sharp ones while the shutter is open; a pattern pinned to the screen stays sharp under `\shutter`; pieces of a blurred card, cut by a clip or by the picture's edge, are those of the whole one |
| `t_light.py` | the light a colour names (`&HBBGGRR&@n`, `\hdr<n>`, see [HDR](../docs/hdr.md#brightness-in-a-script)) changes nothing in an SDR picture: on fills, borders, shadows, gradients, karaoke, in a `\t`, with glow, glass, rays and on a card |
| `t_short.py` | [too little memory](../docs/install.md#when-the-memory-runs-out): the filter draws a frame while it may take only so much more, from 8 KB to 134 MB; whatever that frame lacks, the next one, with memory again, has to be whole: letters, borders, blurs, groups, glass, mattes and made tags |
| `t_pack.py` | [packed lines](../docs/packed-lines.md) are drawn as the same lines unpacked, with each of the three methods: in a file, beside plain lines, gathered by time with their places written down, moved in time, and handed over one by one as a Matroska track's, in any order; one that cannot be opened leaves the lines around it alone; the limits; `tools/vmoepack.py` gives a script back byte for byte, with the same stretch for every packed line and with one that varies |

Beside them:

| File | What it is |
|---|---|
| `bench.py` | manual CSRI timings, with an optional second DLL for paired timings and byte comparisons |
| `run.py` | runs the files one after another and counts |
| `csri.py` | opens a script in the filter and draws frames of it, or hands it the lines one by one as a player does with a Matroska track |
| `ref.py` | the formula language of [made tags](../docs/made-tags.md) once more, in Python: slow, and the measure for `t_fill.py`, `t_layer.py` and `t_sim.py` |
| `head.py` | the head of a test script |
| `font.py` | makes the small fonts of `t_vert.py` and gives them to Windows for as long as the test runs |
| `soft.py` | the blurs of a box and `\be` worked out in Python, for `t_blur.py` and `t_dither.py` |

## Adding a test

A file named `t_` and something, in this folder, is run with the others. For each check it prints a line: with the word `ok` when the check holds, with `BAD` or `WRONG` when it does not. `run.py` counts these words; a file that stops with an error, or that prints no `ok` at all, has failed too.

Keep a check free of things that differ between machines: compare two frames of the same filter, or a frame with numbers worked out in the test, never with a picture kept from before.

## Measuring performance on Windows

Run these separately from the tests, on the same machine and with the same build settings. Save the old DLL before rebuilding. The comparison uses two different files. Both must match the Python process's architecture.

```cmd
python tests\bench.py --heights 1080 2160 --out bin\bench\baseline
python tests\bench.py --compare old\VSFilterMod.dll --cases dialogue fill video video_layer video4 --heights 1080 2160 --rounds 6 --out bin\bench\paired
python tests\bench.py --ass example.ass --start 3 --fps 24 --out bin\bench\example
```

Each case, size and round gets a fresh process. Use `--dll` or `VSFILTERMOD_DLL` for the build to test. The built-in cases use the VSFilterMod text renderer and a patterned RGB32 frame. The default run measures the first frame at 1.04 s separately, warms up for 11 more frames and times 64 frames at 25 fps. Use `--order seek` to shuffle the same measured times. Pick an active time range for your own ASS file.

Only `csri_render` is timed per frame. `--compare` alternates the two builds at each timestamp and checks every output byte, including the first frame and warmup, outside that timer. A difference fails the run. The CSV lists the current build's times in ms and the old build's in `before_*`. P50 and P95 pool measured frames across rounds. `paired_saving_ms` is the median of old minus current per frame. `over60` and `over24` count calls above 1000/60 and 1000/24 ms. The JSON keeps individual samples, script and DLL hashes, and run settings.

`other_cpu_pct` estimates competing CPU load. `peak_mib` covers the worker, its host buffers and all loaded DLLs together. Run each DLL separately for a memory comparison. Inspect per-round medians and the tail before attributing small differences to code. These timings are for local comparisons and have no fixed CI speed threshold.

For additional pixel comparisons, run the following commands with two x64 builds. The outline check compares changing pen sizes, rotations, clips and shapes at different frame sizes. The other two scripts exercise glass and lighting.

```cmd
python tests\check_outlines.py old.dll new.dll --cases 120 --threads 4
python tests\check_glass.py old.dll new.dll
python tests\check_light.py old.dll new.dll
```

To repeat the tightest worker allocation cases on Windows x64, run
`python tests\check_low_commit.py new.dll --rounds 20 > low-commit.csv`.
It reuses the word, blur and group scenes from `t_short.py`. Each child
limits its own process for one frame and lifts the limit before the next.
An incomplete frame under the limit is expected. A child exit or any
pixel difference on the next frame fails this separate stress check.

With a Windows job imposing a process memory limit, the renderer checks
the remaining commit space at the start of each frame. If less than
16 MiB remains, it uses the calling thread and the rolling outline buffer.
This avoids starting workers whose stacks might fail to grow while
handling an allocation failure. The next frame checks the limit again.

## Measuring the host and the complete encode

AviSynth+ host timings and the FFMS2 encode are separate measurements. On
Windows, match the AviSynth+, FFMS2, Python, FFmpeg, helper and filter bitness.
Use Python 3.11 or newer for the file hashes. The CSRI tests still work without
these two additional hosts. No filter registration is required.

Build the helper in an x64 VS developer shell at the repository root. The first
host command checks every visible byte from 8, 10 and 16 bit 4:2:0, 4:2:2 and
4:4:4 frames, including a crop. The timed version runs a synthetic source and
measures GetFrame after three warm-up calls. The helpers and filters open the
files through narrow paths, so use directories representable in the local code page.

```cmd
cl /nologo /O2 /EHsc /std:c++17 /Iinclude\avisynth tests\avs_frames.cpp /Febin\avs_frames.exe /Fobin\avs_frames.obj
python tests\bench_avisynth.py bin\avs_frames.exe new.dll --before old.dll --cases plain motion idle --frames 8 --out bin\pixels.csv
python tests\bench_avisynth.py bin\avs_frames.exe new.dll --before old.dll --cases plain motion idle --bench --frames 32 --rounds 4 --out bin\host.csv
```

Install FFmpeg with AviSynth input and 8/10-bit libx264, and put ffmpeg and
ffprobe on PATH. Pass a build of FFMS2 that exports FFVideoSource. The next
commands use separate new output directories and generate their own H.264
sources. The RGB run converts both the reference and the control to RGB32 and
back to YUV420P8, as required by blend_video. Leave other workloads idle.

```cmd
python tests\bench_pipeline.py old.dll new.dll ffms2.dll --out bin\encode-yuv
python tests\bench_pipeline.py old.dll new.dll ffms2.dll --rgb --targets 1080p8 2160p8 --cases video4 --out bin\encode-rgb
```

Each sample measures a fresh FFmpeg process from launch through closing its
output MP4. It includes DLL load, source opening, H.264 decoding, subtitle work,
encoding and muxing. Source generation, the initial FFMS2 index, uncompressed
frame hashes and output verification are outside the timed interval. The
default is four rounds of 100 frames at 25 fps with six x264 threads and three
decoder threads. Check runs.csv for individual times, summary.csv for medians
and checks.json for the arguments, versions and hashes. A raw frame mismatch,
a no-op filter, or a changed MP4 within one scene fails the run. Small timing
differences can be noise, particularly for short clips with simple dialogues.
The optional noise worker is [documented separately](../docs/noise-backends.md).

## Other manual tests

The 32-bit filter and scripts made to break the filter are also tried by hand before a release.
