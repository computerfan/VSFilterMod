# Tests

These draw frames with a built filter, through the CSRI interface that Aegisub uses, and hold them against what they must be. Most checks draw a thing two ways that have to give the same frame: a tag made by the script against the same formulas worked out in Python, a curve against the same script written without it, a line moved by a formula against the line put where the formula says.

```cmd
python tests\run.py
python tests\run.py "bin\x64\VSFilter\Release (MOD)\VSFilterMod.dll" curve
```

The first line tries the 64-bit filter where the solution builds it. The second names the filter, and runs only the files with `curve` in their name. The environment variable `VSFILTERMOD_DLL` names the filter too, also for a test file run alone. `set TESTS_SHOW=1` shows every check, not only the ones that fail.

You need a 64-bit Python with numpy, and the font Arial. Where the Python has zstd (3.14, or the module `zstandard`), `t_pack.py` also packs with it; without, it tries zstd from frames written down in the file. No player is used, and nothing is written to disk but a few small scripts in the temporary folder, which the tests remove.

On GitHub, the workflow runs them after every build, as the job `test`.

## What each file tries

| File | What it tries |
|---|---|
| `t_fill.py` | a tag `on fill`: every pixel against the reference interpreter, at 1, 2 and 3 times the script's size; the tags of ASS around it (`\t`, `\fad`, `\clip`, `\kf`, `\blend`, a `\3d` card); `video()`, `body()`, `edge()` |
| `t_layer.py` | layers and passes against the reference, pixel by pixel; then clips, fades, groups and blend modes around them, and [`\mask(name)`](../docs/tags.md#the-layers-of-the-scripts-own-tags), under which a layer painted like the letters has to come out like the letters |
| `t_sim.py` | sims against the same rules written in Python; frames played in any order give the same pictures; a line that moves |
| `t_program.py` | [particles that a program moves](../docs/made-tags.md#particles-tags-with-a-program): the dots against the same sums in Python, on a video of one and of two times the script's size; programs with megabytes of data, and [the limits](../docs/made-tags.md#limits-and-mistakes) on both sides |
| `t_wrong.py` | a mistake turns off its own tag and no other; impossible values and broken uses are drawn without a fault |
| `t_curve.py` | curves in a `\t`: from the header and in the line, beyond the ends, with colours and alphas, with mistakes |
| `t_middle.py` | `\1noise` and `\mask` with `screen` 0, `\1img` and `bx` `by` of a made tag stay where they are on a word that lies between two pixels, and a pattern stays at the middle of a word that grows, turns, or gets a blur or a border |
| `t_motion.py` | [line motion blur](../docs/tags.md#flat-line-motion-blur) at different frame rates, shutter phases, turns, scales and seeks, with a separate bilinear reference for small shapes |
| `t_moves.py` | a curve behind a move or a fade, a curve that gives the place, the ready-made curves; `\3dsbas`, and `\ortho` and `\jitter` on a `\camera` line |
| `t_bloom.py` | glows of lines that follow one another, [drawn as one](../docs/tags.md#glow-bloom), against the same glows drawn one by one and against one glow of the summed strength; that what is drawn between and above them stays in its place, and that nothing flickers while the letters move |
| `t_blur.py` | `\blur`, `\xblur` and `\yblur` of a box against the same blur worked out in Python, `\be` against its own rule; that a faint glow has [every level there is](../docs/tags.md#soft-edges-without-steps), and that letters without blur are as they were |
| `t_dither.py` | [`\dither`](../docs/tags.md#fine-noise-instead-of-steps-dither): every pixel of blurs, gradients, fades, cards, light and made tags is the exact colour with the pattern added, cut to a whole level; plain colours stay to the bit; many faint glows on one spot build no grain; what ends the tag, and that it stands still |
| `t_mbord.py`, `t_mbsoft.py`, `t_border_rows.py` | [extra borders](../docs/lettering.md#borders), their colour, transparency, scaling, blur and soft transitions |
| `t_clipblur.py` | [soft clips](../docs/lettering.md#soft-clips) on rectangles and paths, inverse clips and animation |
| `t_plate.py` | [plates and pointers](../docs/lettering.md#plates-and-pointers), including multiple lines and moving tips |
| `t_sticker.py`, `t_extrude.py` | [stickers and extrusion](../docs/lettering.md#stickers-and-extrusion) from the body and from the outline |
| `t_light_sweep.py`, `t_marker.py` | [moving highlights](../docs/lettering.md#light-sweep) and [marker strokes](../docs/lettering.md#marker) across words and lines |
| `t_stagger.py` | [letter motion](../docs/lettering.md#staggered-letters) at different times and in both directions |
| `t_samples.py` | [`samples`](../docs/made-tags.md#smooth-edges-and-colours) of a made tag: every pixel is the mean of the formulas at the 4, 8 or 16 places in it; opacity, layers and clamping; stripes in turned letters; mistakes in the item turn the tag off |
| `t_particles.py` | tags whose own program moves [particles](../docs/made-tags.md#particles-tags-with-a-program): the samples sand and splash with the names of r5.3.1-vmod, `points` and `vmoe_points`, give the same picture. A [`stateless`](../docs/made-tags.md#particles-that-need-only-the-time-stateless) program gives the same frame played, backwards and alone, and finds its memory as step 0 left it. When a program stops partway, the frames before keep their particles in any order, and the water of splash falls to the end of the line on every word |
| `t_grad.py` | a plain colour beside a gradient, an image or a pattern ([what changed in r5.3.1-vmod](../docs/tags.md#a-plain-colour-beside-a-gradient)): `\1c` after `\1vc`, the two fills of a karaoke line, colours with alpha and under a fade, a colour reached by `\t` on a gradient |
| `t_line.py` | what a line says itself, [in the formulas of a script's own tags](../docs/made-tags.md#the-line-and-its-karaoke): `k`, `kt`, `kdur`, `kx`, the colours, `fade`, the place, the sizes, `line` and `word`. Read from the frame as numbers, in fills, layers and sims; `kx` is held against the edge that the filter itself draws for `\kf` |
| `t_sdf.py` | [`sdf`](../docs/made-tags.md#the-distance-to-the-letters-sdf) against the distance to polygons whose corners are known: turned, moved by eighths of a pixel, on larger and on stretched videos |
| `t_letters.py` | a pattern [on the letters](../docs/tags.md#a-pattern-on-the-letters-screen-2): small marks drawn as part of the word show where a point of it is seen when it is scaled, turned, leaned or put on a card, and the pattern (`\1noise`, `\mask`, `lx` `ly` of a made tag, in fills and layers) has to be there as it is on the word at rest; a tag with names of its own called `lx`, `ly`, `lw` |
| `t_drawing_program.py` | over a thousand moving drawings against per-event painting, with different colours, motion blur, segment changes and seeks |
| `t_drawing_scale.py` | [drawings at `\p2` and up](../docs/tags.md#drawings-in-perspective-p2-and-up): the same drawing at every `\p` gives the same picture, turned, far away, shaken by `\rnd` or `\jitter`, on a `\3d` card, and as a clip |
| `t_embolden.py` | [`\embolden`](../docs/tags.md#thicker-and-thinner-strokes-embolden): letters that are boxes, with every pixel worked out; a drawing with the tag against the larger drawing under every other tag; figures that go round either way, mirrored ones, and strokes that have become too thin |
| `t_large_letters.py` | [very large letters](../docs/tags.md#very-large-letters): in fonts whose letters are boxes, every pixel at sizes far above those that Windows makes, with letters that are wider than the rest, and under every other tag |
| `t_vert.py` | [`\vert`](../docs/tags.md#vertical-text-vert): in two fonts whose letters are boxes, one `.ttf` and one `.otf`, every pixel of a vertical line: which letters stand and which lie, their vertical forms, their places and their spacing; then the tag in syllables, in a `\t` and before a `\r`, lines under and through the letters, letters the font does not have, joined and broken characters |
| `t_lens.py` | [`\dof` and `\shutter` over what is on the letters](../docs/tags.md#what-is-on-the-letters-is-blurred-too): gradients, patterns, light, a half sung word and made tags, sharp and blurred: the blurred picture has to be the sharp one under the lens's iris, worked out in Python, or the mean of the sharp ones while the shutter is open; a pattern pinned to the screen stays sharp under `\shutter`; pieces of a blurred card, cut by a clip or by the picture's edge, are those of the whole one |
| `t_rays_edge.py` | letters cover their [`\rays`](../docs/tags.md#light-rays-rays) by as much as they cover, no more: sharp letters, with `\blur` and `\be`, on any picture, with one lamp and with two, in every column of the frame. With `\dblur` letters and rays are smeared as one picture |
| `t_rays_smeared.py` | [`\rays`](../docs/tags.md#light-rays-rays) of a line that `\motionblur` or `\shutter` smears look like the mean of the sharp frames while the shutter is open, and none of their light is lost, nor with `\dblur` and `\dof`: thick and thin letters, with `\blur` and `\be`, gradients, glass and lamps. They stay behind a clip, and grow with `\t` |
| `t_light.py` | the light a colour names (`&HBBGGRR&@n`, `\hdr<n>`, see [HDR](../docs/hdr.md#brightness-in-a-script)) changes nothing in an SDR picture: on fills, borders, shadows, gradients, karaoke, in a `\t`, with glow, glass, rays and on a card |
| `t_code_page.py` | [scripts that are not Unicode](../docs/install.md#the-encoding-of-a-script), in ten character sets: lines, and the names of fonts and styles, against the same script in UTF-8 |
| `t_turned.py` | [plates and markers](../docs/lettering.md#plates-and-pointers) of lines that are turned, flat and on cards, against drawings turned the same way; where the pointer ends |
| `t_layout.py` | [`LayoutResX` and `LayoutResY`](../docs/tags.md#the-size-a-script-was-made-for-layoutresx-layoutresy): scripts with the two keys against scripts without them that have to look the same; one script on videos of several sizes, and on a video stored narrower than it is shown; what a blur counts in without the keys, and where the eye of `\frx` and `\fry` stands; lines that scroll; headers that say nothing of use |
| `t_text_layout.py` | positioned text with animated scales, rotation and alpha against fresh parses, including backwards seeks, resolution changes and mixed unsupported transforms |
| `t_utf8.py` | UTF-8 without the mark at the start of the file against UTF-8 with it, in ASS and the other formats, wherever the first letter beyond ASCII is; what is nearly UTF-8 is read by the character sets of its styles |
| `t_srt.py` | [SRT and SAMI](../docs/install.md#caption-files-srt): every way that programs write the times, the numbers and the blank lines against the plain one; blank lines and numbers inside a caption; the colours of `<font>` against the tags of ASS, and one `<font>` in another |
| `t_reload.py` | the filter for players, made straight from the DLL, keeps its scripts while [a file that was saved](../docs/install.md#a-script-that-is-saved-while-it-is-open) cannot be read, and takes the next good one, saved in place or renamed |
| `t_reload_pictures.py` | a script with a picture, saved again and again while a film plays: the picture it names now is shown, and the memory does not grow |
| `t_player.py` | the filter for players between a stand-in for the decoder and one for the renderer: pictures in six formats go through unchanged, and with [a larger frame](../docs/install.md#a-frame-larger-than-the-picture) the video lies whole in its middle, all around it is black, and a script's box is where it belongs; [the forced subtitles of a DVD alone](../docs/install.md#dvd-subtitles-only-the-forced-ones), from a pair of files and out of the video's own file, switched while the video plays and before |
| `t_madvr.py` | the filter [beside madVR](../docs/install.md#mpc-be-and-other-directshow-players), with a stand-in for madVR in Windows' own filter graph: it comes in with sound and without, stays out beside another renderer or without subtitles, and never twice; particles, smeared ones and drawings among words, over black and over white, are as in Aegisub to a few levels, and about as quick. The pictures are left out where there is no Direct3D 9 |
| `t_shadow.py` | [the shadow of a border too thin to be seen](../docs/tags.md#the-shadow-of-a-very-thin-border) is that of `\bord0`, beside other tags, and never goes out while a `\t` takes the border away |
| `t_sweep.py` | [`\kf`](../docs/tags.md#the-edge-of-a-sung-syllable-kf): the edge goes over a box at one speed beside borders, blurs, on cards and upside down; a word cut by a clip or the picture's edge has the colours it has whole, in every way of drawing; and [before its time](../docs/tags.md#before-a-syllable-is-sung) a syllable shows nothing of its first colour |
| `t_tags.py` | every tag of `src/subtitles/TagTable.h` in a small scene of its own: with its value behind the name and in brackets, in the full form, and with a longer name; and whether the docs name it |
| `t_libass_vmod.py` | the renderer [libass-vmod](../docs/libass-vmod.md), which has [more tests of its own](../src/libass-vmod/tests/README.md): in each scene of `t_tags.py` the tag is seen on its letters, and a drawing in place of the words is the same picture as the default renderer's; words stand where the default renderer has them, and [a font that Windows replaces](../docs/libass-vmod.md#what-looks-different) is replaced by the same one |
| `t_old_tags.py` | the tags of VSFilterMod r5.3.1 and older by their numbers: [fractions in `\fs`, `\k` and `\clip`](../docs/tags.md#fractions-in-fs-k-and-clip) and syllables without a length; [full turns](../docs/tags.md#full-turns-frx-fry-frz); what a 1 is in [`\rnd`](../docs/tags.md#what-rnd-counts-in), with the random numbers of a seed, and in [`\z`](../docs/tags.md#z-coordinate); a colour at all [256 opacities](../docs/tags.md#a-see-through-colour-to-the-level) over four pictures; gradients of one colour and of four; images [inside a border, under a blur, in a `\t`](../docs/tags.md#see-through-parts-inside-a-border) and where they begin again; [a `\t` that has not begun](../docs/tags.md#before-a-t-begins) changes nothing; 3000 lines that start on the frame that is asked for |
| `t_two_ways.py` | tags that say the same thing in two ways have to give the same picture: `\fscx` with `\fscy` and `\fsc`; `\moves3` and `\moves4` whose first two points are the same, against their formula and with an even curve behind them; the opacity of an image, set before `\$img`, behind it and in the style |
| `t_clip_place.py` | [where a vector clip cuts](../docs/tags.md#where-a-vector-clip-cuts): a box drawn as a vector clip against `\clip(x1,y1,x2,y2)`, at the picture's edges, as `\iclip`, under `\movevc` and in every way of drawing |
| `t_short.py` | [too little memory](../docs/install.md#when-the-memory-runs-out): the filter draws a frame while it may take only so much more, from 8 KB to 134 MB; whatever that frame lacks, the next one, with memory again, has to be whole: letters, borders, blurs, groups, glass, mattes and made tags |
| `t_gpu.py` | [the GPU](../docs/graphics-card.md): nothing reaches for it without the setting; of several scripts one at a time has it; it is let go after a while without work, and the next script takes it. Without a GPU only the pictures are compared |
| `t_glass_gpu.py` | [glass on the GPU](../docs/graphics-card.md#what-the-gpu-draws) is the glass of the processor, bit for bit: letters that overlap, with other lines between them, on lit cards, in groups, under mattes, clips and glows, and random ones. `t_glass_gpu.py 40` draws 960 of these. Without a GPU the processor draws all of it |
| `t_formula_gpu.py` | [formulas on the GPU](../docs/made-tags.md#what-runs-on-the-gpu) give the picture of the processor, bit for bit: layers with passes and simulations, fills of eight and of sixteen bits, shapes, blends, clips, the samples of the docs, and random formulas. `t_formula_gpu.py 40` draws 480 of these. Without a GPU the processor draws all of it |
| `t_canvas_gpu.py` | [words that the GPU puts onto the frame](#the-canvas) give the picture of the processor, bit for bit: every blend mode, clips, gradients, patterns, mattes, groups, cards, glass, glows, rays from lamps and through a lens, frames of several sizes, and lines between them that the processor draws |
| `t_canvas_auto.py` | with the GPU setting on, light lines never start the GPU, heavy ones do, and whoever draws a frame, the picture is the same or 1 level off under glows and rays |
| `t_gpu_switch.py` | [the setting for the GPU](../docs/graphics-card.md#switching-it-on) and [the choice of one](../docs/graphics-card.md#more-than-one-gpu), changed while a video plays: it counts at once, is written to the registry, and leaves the picture as it is; the box on the page *Misc* does the same. Without a GPU only the pictures and the setting are compared |
| `t_pack.py` | [packed lines](../docs/packed-lines.md) are drawn as the same lines unpacked, with each of the three methods: in a file, beside plain lines, gathered by time with their places written down, moved in time, and handed over one by one as a Matroska track's, in any order; one that cannot be opened leaves the lines around it alone; the limits; `tools/vmoepack.py` gives a script back byte for byte, with the same stretch for every packed line and with one that varies |
| `t_noise_row.py` | a wide word with `\1noise` against the same word cut into narrow strips, which are drawn pixel by pixel |
| `t_gradient_row.py` | the same for `\1vc` and `\1va` |
| `t_still_noise.py` | noise that stands still is kept from frame to frame: under other letters, masks, colours and after a jump it is what a new script draws |
| `t_mask_rows.py` | a plain colour under `\mask(name)`, by opacity and by each colour, against the drawing pixel by pixel |
| `t_aperture.py` | [the spot of `\dof`](../docs/tags.md#a-soft-aperture-soft), narrow and wide, round and with blades, even and soft, against the exact one worked out from its formula, on a word, on what is on its letters and on dots of light; a blur that widens or gets softer doesn't jump, the light stays the same, and a piece of a blurred card is that of the whole one |
| `t_mask_depth.py` | [`\mask(name,front)`, `behind` and `z`](../docs/tags.md#mattes-in-a-scene-front-behind-z-card) against the geometry of the scene, worked out at every pixel: turned cards, seven cameras with every kind of lens, shown and hidden groups, soft edges, three cards that cross, no seam where a card goes behind another |
| `t_mask_card.py` | [`\mask(name,…,card)`](../docs/tags.md#a-matte-on-the-card-card): a plate that is cut looks like a smaller plate, turned in every way, through every lens, on the move, out of focus and with a shutter; seen straight on it is as on the screen |
| `t_mask_order.py` | `\mask(name,front)`, `behind` and `z` beside every other tag (borders, blur, gradients, karaoke, clips, blend modes, layers of made tags, `\dof`, `\shutter` …): a line behind the matte looks as if it were drawn before it, one in front as if it had no `\mask`, and fog leaves no thin edge of the matte's own colour |
| `t_clip_rows.py` | a word in a large vector clip against the same word cut out in narrow pieces |
| `t_layer_rows.py` | a layer of a made tag against the same layer cut into columns |
| `t_repaint.py` | a word whose `\t` changes only its colours is kept and painted again: at every time, forwards and backwards, it is what a new script draws |
| `t_noise_paint.py` | the same for noise |
| `t_paint_fields.py` | the same for gradients, noise, `\bloom` and `\rays` |
| `t_clip_paint.py` | the same for a rectangular `\clip` and `\iclip` |
| `t_scene_batch.py` | plain lines, then groups and masks among as many lines, in one script |
| `t_particle_batch.py`, `t_mixed_particles.py`, `t_solid_batch.py` | overlapping drawings and text in script order, with and without batching, across move boundaries, fades and seeks |
| `t_short_ways.py` | a drawing among hundreds of others, which are drawn a shorter way, has the size it has alone, at a hundred scales; and one that crosses the top edge looks the same after a jump as in a script just opened |
| `t_dynamic_drawings.py`, `t_vector_overrides.py` | animated shapes against the regular parser and painter, including fractional scales, subpixel positions, outlines, shadows and fallback |
| `t_widen_memo.py` | widened outlines are kept: only for the very same outline and pen |
| `t_rays_rim.py` | the rim that `\rays` start from, for every radius |
| `t_rays_scale.py` | `\rays` on odd frame sizes, and after a jump back |
| `t_jacobi.py` | the repeated pressure step of a simulation against a formula that means the same and is worked out as any other |
| `t_seek.py` | jumps back and forth in long simulations |
| `t_plane_io.py` | `body` and a pass of one channel, read beside and over the ends of a row |
| `t_video.py` | `video()` read by a layer behind, by a fill, by two layers over and by the next line, with other pictures, frame sizes, padded rows and rows from the bottom up |
| `t_video_view.py` | `video()` that reads where the same line draws |

Beside them:

| File | What it is |
|---|---|
| `run.py` | runs the files one after another and counts |
| `csri.py` | opens a script in the filter and draws frames of it, or hands it the lines one by one as a player does with a Matroska track |
| `player.py` | what stands around the filter in a player, for `t_player.py`: the graph, a decoder, a renderer and a track of DVD subtitles, and settings that are kept apart from the user's own |
| `madvr.py` | madVR's place in a player, for `t_madvr.py`: Windows' filter graph with a film, a renderer with madVR's interface for drawing over its picture, and the Direct3D surface that is drawn on |
| `ref.py` | the formula language of [made tags](../docs/made-tags.md) once more, in Python: slow, and the measure for `t_fill.py`, `t_layer.py` and `t_sim.py` |
| `head.py` | the head of a test script |
| `font.py` | makes the small fonts of `t_vert.py` and gives them to Windows for as long as the test runs |
| `soft.py` | the blurs of a box and `\be` worked out in Python, for `t_blur.py` and `t_dither.py` |
| `random_script.py` | makes the random scripts of `check_random.py` and `check_vapoursynth.py`, with nearly every tag the filter reads |

## Adding a test

A file named `t_` and something, in this folder, is run with the others. For each check it prints a line: with the word `ok` when the check holds, with `BAD` or `WRONG` when it does not. `run.py` counts these words; a file that stops with an error, or that prints no `ok` at all, has failed too.

Keep a check free of things that differ between machines: compare two frames of the same filter, or a frame with numbers worked out in the test, never with a picture kept from before.

## Two builds side by side

Most of these need an older build as well, and all are run by hand. Keep its DLL before you build again; both have to be of the same kind as the Python.

The filter can write down the work of a frame and draw it at the end (`src/subtitles/DrawList.h`). This is off, and has to give the same bits as without. After a change to the drawing, run the tests and these comparisons with the environment variable `VSFILTERMOD_LIST` set to `1` too. With `trace` the filter also writes for each frame how many pieces there were, and why it had to draw before the end.

| Script | What it does |
|---|---|
| `bench.py` | the time of a frame, alone or against an older build, and whether both draw the same bytes |
| `check_glass.py`, `check_light.py`, `check_outlines.py` | random glass, lit cards and borders on two builds: every byte has to be the same |
| `check_random.py` | random scripts, drawn forwards and back: every byte has to be the same on both builds. With one build it holds the frames after jumps against the same script opened anew |
| `check_docs.py` | every example of the docs and every script in `docs/samples` on two builds |
| `check_vapoursynth.py` | random scripts on YUV clips with 8, 10 and 16 bits and on RGB clips, drawn by both builds in VapourSynth, each as an ordinary picture and as the two passes of an HDR render |
| `check_files.py` | what `TextSubMod` does with [a script that is saved](../docs/install.md#a-script-that-is-saved-while-it-is-open) and with [timecode files](../docs/install.md#timecode-files), good and bad, in VapourSynth, on one build |
| `check_vapoursynth_hosts.py` | one build in VapourSynth's API 3, then in API 4 (`--modern`), against the frames that the first run wrote down: formats, matrices, time codes, jumps, and clips that have to be refused |
| `check_low_commit.py` | the scenes of `t_short.py` again and again with little memory, on one build: here a try that ends the program counts as a fault as well |
| `frame_choice.cpp` | [who draws the next frame](../docs/graphics-card.md#looking-closer), the CPU or the GPU, with times made up for it, a program of its own |
| `plane_bits.cpp` | taking 10-bit and 16-bit rows apart and putting them together again, a program of its own |
| `bench_avisynth.py`, `avs_frames.cpp` | frames as AviSynth+ gets them, in 4:2:0, 4:2:2 and 4:4:4 with 8, 10 and 16 bits: whether both builds give the same bytes, and with `--bench` the time of a frame |
| `bench_motion.py` | the time of lines with [`\motionblur` and `\dblur`](../docs/tags.md#flat-line-motion-blur), on one build |
| `bench_particles.py` | the time of thousands of small drawings that move, on two builds, and whether every byte is the same |
| `bench_vapoursynth.py` | the time in VapourSynth's API 3 and API 4 beside two older builds, on videos made with FFmpeg |
| `bench_pipeline.py` | the time of a whole encode: ffmpeg reads an AviSynth script with the subtitles and writes an H.264 file |

```cmd
python tests\bench.py --compare old\VSFilterMod.dll --cases noise cards bloom --heights 1080 --rounds 4 --out bin\bench\paired
python tests\check_glass.py old\VSFilterMod.dll "bin\x64\VSFilter\Release (MOD)\VSFilterMod.dll"
```

After a change that must not alter any picture, such as moving code or making it faster, run these six. Together they take about a minute:

```cmd
python tests\check_random.py old.dll new.dll
python tests\check_random.py old.dll new.dll --lens
python tests\check_random.py old.dll new.dll --masks
python tests\check_random.py old.dll new.dll --apertures
python tests\check_random.py new.dll
python tests\check_docs.py old.dll new.dll
```

`check_random.py` with two filters draws 1,000 scripts of one to five lines. `--lens` looks at most of them through a camera with `\dof` or `\shutter`. `--masks` puts cards into groups and lets the lines read them with every form of `\mask`. `--apertures` blurs them by `\dof` with every width and shape, even and soft. Another `--seed` makes other scripts, and the same one always makes the same. A script that comes out differently is written to `bin\random`, and `--first` with its number and `--cases 1` draws it alone. Where a change is meant to alter pictures, `check_docs.py` names the examples that did.

`check_vapoursynth.py` needs VapourSynth, of the same kind (64-bit) as the builds, and takes the path of its `vspipe.exe` as `--vspipe` where that is not on the PATH. `check_files.py` needs it too, and takes the `python.exe` that VapourSynth belongs to as `--python`.

`bench.py` starts a new process for each case, size and round, draws twelve frames to warm up and then times 64 (`--ass`, `--start` and `--fps` take a script of your own). The table has the middle time (P50) and the time that 95 of 100 frames keep (P95). Close other programs, and look at the rounds one by one before you put a small difference down to the code.

`bench_avisynth.py` and `bench_pipeline.py` go through AviSynth+, which has to be installed; nothing is registered. `avs_frames.cpp` is a small program that `bench_avisynth.py` starts, so compile it first, in a developer command prompt of the same kind (64-bit) as the filter. `bench_pipeline.py` also takes the DLL of FFMS2, and needs an `ffmpeg` that reads AviSynth scripts and has libx264, with `ffprobe` beside it, on the PATH. It makes its own video first.

```cmd
cl /nologo /O2 /EHsc /std:c++17 /Iinclude\avisynth tests\avs_frames.cpp /Febin\avs_frames.exe /Fobin\avs_frames.obj
python tests\bench_avisynth.py bin\avs_frames.exe new.dll --before old.dll --cases plain motion idle --out bin\pixels.csv
python tests\bench_avisynth.py bin\avs_frames.exe new.dll --before old.dll --cases plain motion idle --bench --frames 32 --out bin\host.csv
python tests\bench_pipeline.py old.dll new.dll ffms2.dll --out bin\encode
```

## Comparing with an earlier commit

The reference is a build of the commit before your change, such as the head of `master`; the candidate is your build. Build both with the same compiler, architecture and configuration. Keep a record of the two revisions. Use a separate DLL for the reference even when testing CPU mode. Compare raw pixels before encoding. A difference of one level in one channel is a failure.

```powershell
$ref = 'reference\VSFilterMod.dll'
$new = 'candidate\VSFilterMod.dll'
python -X utf8 tests/check_upstream.py $ref $new > scales.csv
python -X utf8 tests/check_docs.py $ref $new
python -X utf8 tests/check_particle_gpu.py $new --reference $ref --mode cpu
python -X utf8 tests/check_particle_gpu.py $new --reference $ref --require-device
python -X utf8 tests/check_noise_gpu.py $new --reference $ref --require-device
python -X utf8 tests/check_noise_gpu.py $new --reference $ref --require-device --fine
python -X utf8 tests/check_noise_split.py $new
# Clear the global and per-effect preferences to exercise automatic detection.
python -X utf8 tests/check_particle_gpu.py $new --reference $ref --mode default --count 25000 --cases plain scale small still --require-device
python -X utf8 tests/check_noise_gpu.py $new --reference $ref --modes default cpu --require-device
```

The scale test covers 11 scenes at several sizes, explicit LayoutRes, nonsequential timestamps and repeated frames. It emphasizes effects whose rendering changed upstream. The GPU checks exercise actual device selection and compare every frame against the reference DLL. For systems without the optional GPU backends, omit `--require-device` to test CPU fallback.

## Timings for individual tags and combinations

Use the reference and candidate paths above. Run each mode in a separate process. The automatic mode allows either the CPU or the GPU, as chosen by each filter. Keep the same fonts and power settings for both builds and leave the machine idle.

```powershell
foreach ($mode in 'cpu','auto') {
    python -X utf8 tests/bench_render.py $ref $new --mode $mode --high-qos --check-effect > "tags-$mode.csv"
    python -X utf8 tests/bench_render.py $ref $new --mode $mode --high-qos --combinations > "mix-$mode.csv"
}
python -X utf8 tests/check_render_hdr.py $ref $new
```

`bench_render.py` opens separate CSRI tracks on a 1920 × 1080 gradient. It balances which filter goes first over each pair of frames. It times only `csri_render` and compares all four bytes of each pixel, including warm-up frames. Any differing frame fails the run. The CSV gives the median of the per-round means for each filter, then candidate time divided by reference time. An empty ratio means the reference left the background unchanged throughout the timed frames. Each visible scene counts once in the summary.

The single-tag pass uses seven rounds with six warm-up and 36 timed frames each. `--check-effect` also removes each tag and checks both builds at 2200, 2700 and 3300 ms outside the timing loop. `\hdr` leaves SDR unchanged. `check_render_hdr.py` checks the tag on RGB24 frames through VapourSynth in separate host processes. It requires a working VapourSynth Python environment with no other copy of the plugin loaded. Use `--candidate-renderer` to exercise a named TextSubMod renderer in the candidate.

The combinations use three rounds with four warm-up and ten timed frames. Some overrides can hide an earlier effect or move the whole line outside the picture. For a longer run of selected scenes use `--combinations --names sweep/bord linked/vert --rounds 7 --warmup 6 --frames 36`. Keep the original and repeated results separate.

For the short motion-blur masks, build `tests/blur_strip.cpp` in an x64 Native Tools prompt with `cl /O2 /EHsc /fp:fast /std:c++17 tests\blur_strip.cpp`. Run `blur_strip.exe` on an AVX2 CPU. This compares both planes and the surrounding bytes with the generic two-pass filter.

## GPU comparisons

`python -X utf8 tests/check_single_dll.py candidate.dll --reference reference.dll` checks the actual shader bytes, copies one DLL at a time into an otherwise empty Unicode directory, drops SDK paths in a test subprocess, verifies there are no child processes, checks that no graphics library is loaded unless the GPU is asked for, checks startup with the automatic choice, tries unavailable Vulkan and forced staging, has whole frames drawn there, and unloads during initialization. Add `--require-device` on supported hardware to require GPU output. The reuse case seeks backwards in a new scene and checks that both Vulkan paths perform fresh pixel comparisons. The Vulkan ICD simulation uses environment variables in a child process and may be ignored in privileged sessions.

For an x64 build made with `/p:VSFMEnableGPU=false`, pass `--cpu-only` to `check_single_dll.py`. It checks that all shader resources are absent, verifies the same pixels and rejects GPU activity even when the test requests Vulkan.

For fault injection, use a **separate test build** of the x64 solution with `/p:VSFMGpuFaultTest=true`. Run `python -X utf8 tests/check_single_dll.py test.dll --reference reference.dll --faults` on a Vulkan and OpenGL capable machine. This exercises missing system libraries and entry points, initialization failure, exceptions, late completions, bad status and mismatched pixels. The `vulkan-runtime` case withholds only Vulkan so the OpenGL fallback can be checked even if driver environment overrides are ignored. The `probe-different` and `probe-timeout` cases delay the first comparison and exercise failures during a separately timed verification. It checks delayed OpenGL setup after slow, wrong or failed Vulkan results, including the case when OpenGL is unavailable. It also reopens a script twice during a stalled dispatch and checks that new scenes can use the GPU again after teardown. It also holds two abandoned initializations open, checks that the next two edits fall back to the CPU, and verifies recovery after both initializations exit. `python -X utf8 tests/check_formula_faults.py test.dll` does the same for [formulas](../docs/made-tags.md#what-runs-on-the-gpu), and `check_canvas_faults.py` for [whole frames](#the-canvas): with each fault, every frame has to be the processor's. Rebuild normally before packaging. The ordinary test rejects a DLL containing the fault control.

The candidate needs only its x64 DLL. See [Drawing on the GPU](../docs/graphics-card.md) for the settings and the words of the trace. All GPU benchmarks below take an old and a new DLL. Keep the two sets in separate directories. Use a fresh output directory for each clip or host comparison.

```powershell
$old = 'old\VSFilterMod.dll'
$new = 'bin\x64\VSFilter\Release (MOD)\VSFilterMod.dll'
python -X utf8 tests/bench_gpu.py $old $new --out bin/paired --frames 60 --runs 3 --save-ass
python -X utf8 tests/bench_gpu.py $old $new --out bin/paired --case spin --background ramp --count 12500
python -X utf8 tests/bench_gpu.py $old $new --out bin/paired --case heavy --modes old_cpu old_auto cpu auto old_vulkan vulkan opengl
python -X utf8 tests/bench_gpu_clip.py $old $new --out bin/clip --runs 3
python -X utf8 tests/bench_gpu_hosts.py $old $new --avs bin/avs_frames.exe --engines vs avs --require-device --out bin/hosts
python -X utf8 tests/bench_gpu_encode.py $old $new ffms2.dll --runs 4 --require-device --out bin/encode-gpu
python -X utf8 tests/check_planar_hosts.py $old $new --avs bin/avs_frames.exe --out bin/planes.json
```

- `bench_gpu.py` interleaves native CSRI draws at matched timestamps in shuffled cyclic blocks, compares all output bytes after each group and saves the raw trace, CSV and JSON. Opening, first frame, warm-up, steady frames and seeks are separate. Times include diagnostic writes inside the render call. The throughput is 1,000 divided by mean milliseconds. Use `--size 3840x2160` for UHD or `--ass file.ass --start 400` for a script of your own. The start is in milliseconds. The generated particle script lasts three seconds at 25 fps.
- `old_cpu` to `cpu` isolates changes to CPU rendering. `cpu` to `auto` measures the effect of enabling GPU selection in the new build. `old_vulkan` to `vulkan` compares the noise backends directly. A selected backend in an older trace is only a choice. The particle GPU count requires a `render` record. Noise probe frames are tracked separately, as are fills shared with the CPU.
- `bench_gpu_clip.py` runs each mode in a fresh Windows process with no pre-roll. Windows Job accounting sums CPU time across threads in the host and any legacy child processes, including frame setup and logging. It excludes opening the script. CPU milliseconds can exceed elapsed milliseconds. The clip test checks the last frame hash. Use the paired test for every frame.
- `bench_gpu_hosts.py` runs a 75-frame YUV420P10 clip, verifies each frame's planes in a separate pass, then times sequential retrieval in real hosts. `check_planar_hosts.py` checks the colour matrices, subsampling, bit depths and accuracy settings. Use a Python environment that can import VapourSynth and build the AviSynth+ helper as above. These tests do not include video decoding, presentation or encoding.
- `bench_gpu_encode.py` compares four complete 75-frame encodes at 25 fps, a clean clip, the old and new CPU paths and the new automatic path. Run four rounds for balanced order. Add `--height 2160` for UHD. It checks every raw frame and the MP4 digest. The timer includes starting FFmpeg and initializing the GPU, opening ASS, decoding, blending, x264 and file output. It excludes source creation, indexing and hashing. Use the FFMS2 and FFmpeg setup above.

### The canvas

The GPU can put words onto the frame that the [drawing list](#two-builds-side-by-side) has written down (`src/subtitles/CanvasClient.h`). With the GPU setting on it is used [where it is faster](../docs/graphics-card.md#what-the-gpu-draws), and the list with it. For tests, `VSFILTERMOD_CANVAS_BACKEND=vulkan` lets the GPU draw all it can, however little it is, and `cpu` leaves everything to the processor. Dithered lines, glass with shadows on it, and the rays of letters that `\shutter` moves always come from the processor, and the picture goes back and forth between them.

`VSFILTERMOD_CANVAS_TRACE=1` writes for each time how many pieces went to the GPU, how much was sent and how long it took, and why a piece was left to the processor. With `wait` in place of `1` the first frame also waits until the GPU is ready, so that nothing is left to the processor meanwhile. Of two scripts that are open at once, one has the GPU and the processor draws the other: a test that compares such two takes `alike` from `csri.py`, which allows for the level by which they may differ. With `check` it does so too, the processor draws every piece as well, and the line says how many pixels differ. Two modes, `\blend(color)` and `\blend(lum)`, may be 1 level apart in one pixel of 10,000, and [glows](../docs/tags.md#glow-bloom) and [rays](../docs/tags.md#light-rays-rays) in a few of 1,000. A strong glow ends with a rim of a few levels, and a single pixel there may have the light of one and not of the other. The rest has the same bits. The scripts for [two builds](#two-builds-side-by-side) compare with it as well: both builds see the variable, and an older one does not know it. `--levels 1` lets `check_random.py` and `check_docs.py` take frames that are no more than 1 level apart for the same, and say how many pixels are.

## What is not here

The 32-bit filter, memory, whole films, and scripts made to break the filter are tried by hand before a release.
