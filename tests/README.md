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
| `t_layer.py` | layers and passes against the reference, pixel by pixel; then clips, fades, groups and blend modes around them, and [`\mask(name)`](../docs/tags.md#the-layers-of-the-scripts-own-tags), under which a layer painted like the letters has to come out like the letters |
| `t_sim.py` | sims against the same rules written in Python; frames played in any order give the same pictures; a line that moves |
| `t_wrong.py` | a mistake turns off its own tag and no other; impossible values and broken uses are drawn without a fault |
| `t_curve.py` | curves in a `\t`: from the header and in the line, beyond the ends, with colours and alphas, with mistakes |
| `t_middle.py` | `\1noise` and `\mask` with `screen` 0, `\1img` and `bx` `by` of a made tag stay where they are on a word that lies between two pixels, and a pattern stays at the middle of a word that grows, turns, or gets a blur or a border |
| `t_moves.py` | a curve behind a move or a fade, a curve that gives the place, the ready-made curves; `\3dsbas`, and `\ortho` and `\jitter` on a `\camera` line |
| `t_bloom.py` | glows of lines that follow one another, [drawn as one](../docs/tags.md#glow-bloom), against the same glows drawn one by one and against one glow of the summed strength; that what is drawn between and above them stays in its place, and that nothing flickers while the letters move |
| `t_blur.py` | `\blur`, `\xblur` and `\yblur` of a box against the same blur worked out in Python, `\be` against its own rule; that a faint glow has [every level there is](../docs/tags.md#soft-edges-without-steps), and that letters without blur are as they were |
| `t_dither.py` | [`\dither`](../docs/tags.md#fine-noise-instead-of-steps-dither): every pixel of blurs, gradients, fades, cards, light and made tags is the exact colour with the pattern added, cut to a whole level; plain colours stay to the bit; many faint glows on one spot build no grain; what ends the tag, and that it stands still |
| `t_mbord.py`, `t_mbsoft.py`, `t_border_rows.py` | [extra borders](../docs/lettering.md#borders), their colour, transparency, scaling, blur and soft transitions |
| `t_clipblur.py` | [soft clips](../docs/lettering.md#soft-clips) on rectangles and paths, inverse clips and animation |
| `t_plate.py` | [plates and pointers](../docs/lettering.md#plates-and-pointers), including multiple lines and moving tips |
| `t_sticker.py`, `t_extrude.py` | [stickers and extrusion](../docs/lettering.md#stickers-and-extrusion) from the body and from the outline |
| `t_shine.py`, `t_marker.py` | [moving highlights](../docs/lettering.md#shine) and [marker strokes](../docs/lettering.md#marker) across words and lines |
| `t_stagger.py` | [letter motion](../docs/lettering.md#staggered-letters) at different times and in both directions |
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
| `run.py` | runs the files one after another and counts |
| `csri.py` | opens a script in the filter and draws frames of it, or hands it the lines one by one as a player does with a Matroska track |
| `ref.py` | the formula language of [made tags](../docs/made-tags.md) once more, in Python: slow, and the measure for `t_fill.py`, `t_layer.py` and `t_sim.py` |
| `head.py` | the head of a test script |
| `font.py` | makes the small fonts of `t_vert.py` and gives them to Windows for as long as the test runs |
| `soft.py` | the blurs of a box and `\be` worked out in Python, for `t_blur.py` and `t_dither.py` |

## Adding a test

A file named `t_` and something, in this folder, is run with the others. For each check it prints a line: with the word `ok` when the check holds, with `BAD` or `WRONG` when it does not. `run.py` counts these words; a file that stops with an error, or that prints no `ok` at all, has failed too.

Keep a check free of things that differ between machines: compare two frames of the same filter, or a frame with numbers worked out in the test, never with a picture kept from before.

## What is not here

Comparing with an older build, the 32-bit filter, speed, memory, and scripts made to break the filter take more than one build and a few minutes, and are run by hand before a release.
