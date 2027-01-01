# This filter beside other subtitle renderers

> New in r5.3.1-vmod.1.

Several programs draw ASS subtitles. They agree on most tags, and a plain script looks the same in all of them. This page lists where they differ, for authors who want one script to look right everywhere.

## The renderers

| Name on this page | Version compared | Where you meet it |
|---|---|---|
| Vmoe mod r5.3.1-vmod.1 | [the release](https://github.com/computerfan/VSFilterMod/releases/tag/r5.3.1-vmod.1) of 2027-01-01 | this filter |
| Vmoe mod r5.3.1-vmod | [the release](https://github.com/computerfan/VSFilterMod/releases/tag/r5.3.1-vmod) of 2026-12-25 | this filter |
| Masaiki's VSFilterMod, branch `main` | after that release, [1837efae](https://github.com/Masaiki/VSFilterMod/commit/1837efae) | builds of the newest source |
| Masaiki's VSFilterMod r5.3.1 | [the release](https://github.com/Masaiki/VSFilterMod/releases/tag/r5.3.1) of 2026-07-20 | Aegisub, players, AviSynth, VapourSynth |
| Masaiki's xy-VSFilter | branch `xysubfilter_libass`, [17ed3411](https://github.com/Masaiki/xy-VSFilter/commit/17ed3411) | Aegisub, players, AviSynth |
| pinterf's xy-VSFilter | [3.2.0.810](https://github.com/pinterf/xy-VSFilter) | Aegisub, players, AviSynth |
| libass | [0.17.5](https://github.com/libass/libass) | mpv, VLC, FFmpeg, Aegisub |
| MPC-HC, its own renderer | [8b07f39c](https://github.com/clsid2/mpc-hc/commit/8b07f39c), after 2.8.7 | inside the player |
| MPC-BE, its own renderer | [f2b6e0ed](https://github.com/Aleksoid1978/MPC-BE/commit/f2b6e0ed), after 1.9.3 | inside the player |

All but the two players drew the same test scripts, and their pictures were measured. The two players were compared by their source code.

### Vmoe mod

This filter is built on Masaiki's VSFilterMod. Tags that VSFilterMod has are meant to look here as they do there, and what is new has tags of its own. A few old tags count in another unit here, by choice: see [the tags of VSFilterMod](#the-tags-of-vsfiltermod).

Where the two versions differ, each has a column. In r5.3.1-vmod.1 `\blur`, `\frx` and `\fry` count as in the branch `main` of Masaiki's VSFilterMod, xy-VSFilter and libass, and `LayoutRes` is read. Fractions, full turns, images, gradients and see-through colours are as in the branch `main` too. [Karaoke before its time](#a-syllable-before-its-time), a `\t` that has not begun and two [settings in players](#settings-in-a-player) are as in Masaiki's xy-VSFilter bbedd976. r5.3.1-vmod passes `LayoutRes` over. It counts `\frx` and `\fry` in script pixels, and `\blur` too where the script has `ScaledBorderAndShadow: yes`. [What a new version draws differently](tags.md#old-scripts) is listed with the tags.

### Masaiki's VSFilterMod, branch `main`

The source of Masaiki's VSFilterMod after the release r5.3.1. It reads `LayoutRes`, keeps fractions, turns drawings at `\p2` and up as those at `\p1`, and moves `\kf` evenly. Its eye for `\frx` and `\fry` now stands at a distance in pixels of the video, as in xy-VSFilter and libass. So a turned line leans more than in r5.3.1 on a video larger than its script. Masaiki lists what old scripts may have to change in [his guide](https://github.com/Masaiki/xy-VSFilter/blob/xysubfilter_libass/docs/vsfiltermod.md).

### Masaiki's VSFilterMod r5.3.1

The last release of Masaiki's VSFilterMod. It doesn't read `LayoutRes`, and it drops the fractions of several tags.

### Masaiki's xy-VSFilter

It holds three renderers, and its settings choose between them:

| Setting | Draws like | Tags of VSFilterMod |
|---|---|---|
| libass, the default for ASS | libass | no |
| VSFilter (legacy), compatibility xy-VSFilter | pinterf's xy-VSFilter, with small differences | no |
| VSFilter (legacy), compatibility VSFilterMod | Masaiki's VSFilterMod, branch `main` | yes |

Its column in the tables below stands for the second setting. For the first, read the column of libass, and for the third that of Masaiki's VSFilterMod, branch `main`.

### pinterf's xy-VSFilter

A branch of xy-VSFilter for AviSynth and players. It has none of VSFilterMod's tags.

### libass

It draws the tags of ASS and has none of VSFilterMod's. This filter's DLL [holds it too](install.md#libass), and a second time with this filter's effects, as [libass-vmod](install.md#libass-vmod).

### MPC-HC and MPC-BE

Both have a renderer inside that goes back to VSFilter, without VSFilterMod's tags.

## A video of another size than the script

`PlayResX` and `PlayResY` are the script's ruler, and every renderer measures places, letters and drawings with it. Blur and perspective have no such rule. Counted in script pixels, they look the same beside the letters on a video of any size. Counted in pixels of the video, they don't: on a video twice as large the glow is half as wide beside the letters, and a turned line leans more.

![The word Glow with a blur, and a plate turned with \frx, drawn by six renderers. On a video of the script's size all six are alike. On a video twice as large Vmoe mod r5.3.1-vmod draws both as on the small one; in the five others the glow is thinner and the plate leans more. With LayoutRes the five look as on the small video, and r5.3.1-vmod too.](img/other-filters.png)

Masaiki's xy-VSFilter is drawn here with its setting for xy-VSFilter. With the other two it gives the same pictures as the branch `main` of Masaiki's VSFilterMod and as libass.

| | Vmoe mod r5.3.1-vmod.1 | Vmoe mod r5.3.1-vmod | Masaiki's VSFilterMod, branch `main`, 1837efae | Masaiki's VSFilterMod r5.3.1 | Masaiki's xy-VSFilter 17ed3411 | pinterf's xy-VSFilter 3.2.0.810 | libass 0.17.5 | MPC-HC 8b07f39c | MPC-BE f2b6e0ed |
|---|---|---|---|---|---|---|---|---|---|
| `\blur` with `ScaledBorderAndShadow: yes` | video | script | video | video | video | video | video | script | video |
| `\blur` without `ScaledBorderAndShadow: yes` | video | video | video | video | video | video | video | script | video |
| eye of `\frx`, `\fry` | video | script | video | script | video | video | video | script | script |
| `\bord`, `\shad` with `ScaledBorderAndShadow: yes` | script | script | script | script | script | script | script | script | script |
| `\bord`, `\shad` without `ScaledBorderAndShadow: yes` | video | video | video | video | video | video | video | video | video |
| `\be` | video | video | video | video | video | video | video | video | video |

*Video* means the picture the renderer draws on. In a player this can be the window, which is larger or smaller than the film. Beside madVR this filter asks for the size of the film and counts [blurs](tags.md#what-blur-counts-in), [the eye](tags.md#where-the-eye-of-frx-and-fry-stands) and [`\be`](tags.md#what-be-fsvp-and-jitter-count-in) in that.

## What LayoutRes changes

[`LayoutResX` and `LayoutResY`](tags.md#the-size-a-script-was-made-for-layoutresx-layoutresy) in the header name the size of the video that a script was made for. What counts in pixels of the video then counts in pixels of that size. Vmoe mod r5.3.1-vmod, Masaiki's VSFilterMod r5.3.1 and MPC-BE don't read the two keys, so nothing changes there. What follows them in the others:

| | Vmoe mod r5.3.1-vmod.1 | Vmoe mod r5.3.1-vmod | Masaiki's VSFilterMod, branch `main`, 1837efae | Masaiki's VSFilterMod r5.3.1 | Masaiki's xy-VSFilter 17ed3411 | pinterf's xy-VSFilter 3.2.0.810 | libass 0.17.5 | MPC-HC 8b07f39c | MPC-BE f2b6e0ed |
|---|---|---|---|---|---|---|---|---|---|
| `\blur` | yes | no | yes | no | yes | yes | yes | yes | no |
| eye of `\frx`, `\fry` on letters | yes | no | yes | no | yes | yes | yes | yes | no |
| eye of `\frx`, `\fry` on drawings | yes | no | yes | no | yes | yes | yes | no | no |
| `\bord`, `\shad` without `ScaledBorderAndShadow: yes` | yes | no | yes | no | yes | yes | yes | no | no |
| `\be` | yes, by more passes | no | yes, by more passes | no | yes, by more passes | yes, by more passes | no | no | no |
| width of letters on a video that is stored narrower than shown | yes | no | yes | no | yes | yes | yes | no | no |
| speed of `Banner;` with a small delay | yes | no | yes | no | yes | yes | yes | no | no |
| `\fsvp`, `\jitter` | yes | no: script pixels | yes | no: pixels of the video | – | – | – | – | – |
| `\rnd`, `\rndx`, `\rndy`, `\rndz` | yes | no: script pixels | yes | no: pixels of the video | – | – | – | – | – |

Borders and shadows with `ScaledBorderAndShadow: yes` stay in script pixels in all of them. One key without the other, or a 0, counts as none.

A plate turned by `\frx60` shows what this does. The script has 640x360, the video 1280x720, and the numbers say how long the far edge is, in percent of the near one:

| In the header | Vmoe mod r5.3.1-vmod.1 | Vmoe mod r5.3.1-vmod | Masaiki's VSFilterMod, branch `main`, 1837efae | Masaiki's VSFilterMod r5.3.1 | Masaiki's xy-VSFilter 17ed3411 | pinterf's xy-VSFilter 3.2.0.810 | libass 0.17.5 |
|---|---|---|---|---|---|---|---|
| nothing | 34 | 61 | 34 | 61 | 34 | 34 | 34 |
| `LayoutRes` of 640x360, the size of the script | 61 | 61 | 61 | 61 | 61 | 61 | 61 |
| `LayoutRes` of 1280x720, the size of the video | 34 | 61 | 34 | 61 | 34 | 34 | 34 |

So a script that names its `LayoutRes` leans the same in every renderer that reads it. Without the keys it depends on the renderer. Give both the size of `PlayRes`, and blur and perspective stay as they are on a video of the script's size, on every video.

## Drawings turned in space

A drawing at `\p2` has twice the points of the same drawing at `\p1`, and should look like it.

| | Vmoe mod r5.3.1-vmod.1 | Vmoe mod r5.3.1-vmod | Masaiki's VSFilterMod, branch `main`, 1837efae | Masaiki's VSFilterMod r5.3.1 | Masaiki's xy-VSFilter 17ed3411 | pinterf's xy-VSFilter 3.2.0.810 | libass 0.17.5 | MPC-HC 8b07f39c | MPC-BE f2b6e0ed |
|---|---|---|---|---|---|---|---|---|---|
| `\frx`, `\fry` on `\p2` and up | as `\p1` | too strong | as `\p1` | too strong | as `\p1` | as `\p1` | as `\p1` | too strong | too strong |

The plate from above, on a video of the script's size, has a far edge of 61 percent at `\p1`. In r5.3.1 and r5.3.1-vmod it is 35 percent at `\p2` and 18 at `\p4`. Where a script has to look right there too, write turned drawings at `\p1`.

## Full turns

A turn of 360 degrees should bring a line back to where it was. Two of the versions below turn with 3.1415 for pi, and each full turn ends 0.0106 degrees short. A few turns don't show. Many do, because the gap adds up: after a million degrees it is 29.5 degrees.

| You write | Vmoe mod r5.3.1-vmod.1 | Vmoe mod r5.3.1-vmod | Masaiki's VSFilterMod, branch `main`, 1837efae | Masaiki's VSFilterMod r5.3.1 | Masaiki's xy-VSFilter 17ed3411 | pinterf's xy-VSFilter 3.2.0.810 | libass 0.17.5 | MPC-HC 8b07f39c | MPC-BE f2b6e0ed |
|---|---|---|---|---|---|---|---|---|---|
| `\frz360` | 360 degrees | 359.99 degrees | 360 degrees | 359.99 degrees | 360 degrees | 360 degrees | 360 degrees | 360 degrees | 360 degrees |
| `\frx1000000`, 2777 turns and 280 degrees | as `\frx280` | as `\frx250.5` | as `\frx280` | as `\frx250.5` | as `\frx280` | as `\frx280` | as `\frx280` | as `\frx280` | as `\frx280` |

Effects that let letters whirl sometimes hold such angles, and a script made with one kind of renderer then shows its letters turned to other places in the other kind. To bring one over, change every angle of `\frx`, `\fry` and `\frz` in it, those inside a `\t` too:

- made with Vmoe mod r5.3.1-vmod or Masaiki's VSFilterMod r5.3.1, to be shown with exact turns: multiply by 0.99997050745 (3.1415 divided by pi)
- the other way round: divide by it

## Fractions

| You write | Vmoe mod r5.3.1-vmod.1 | Vmoe mod r5.3.1-vmod | Masaiki's VSFilterMod, branch `main`, 1837efae | Masaiki's VSFilterMod r5.3.1 | Masaiki's xy-VSFilter 17ed3411 | pinterf's xy-VSFilter 3.2.0.810 | libass 0.17.5 | MPC-HC 8b07f39c | MPC-BE f2b6e0ed |
|---|---|---|---|---|---|---|---|---|---|
| `\fs60.5` | 60.5 | 60 | 60.5 | 60 | 60.5 | 60.5 | 60.5 | 60 | 60 |
| `\k12.5` | 12.5 | 12 | 12.5 | 12 | 12.5 | 12.5 | 12.5 | 12 | 12 |
| `\be1.5` | 1.5 | 1 | 1.5 | 1 | 1.5 | 1.5 | 2 | 1 | 1 |
| `\clip(20.5,…)` | 20.5 | 20 | 20.5 | 20 | 20.5 | 21 | 20 | 20 | 20 |

`\pos`, `\bord`, `\fsp` and `\blur` take fractions in all of them. So does `\move`; there the branch `main` of Masaiki's VSFilterMod is more exact by up to 1/8 of a pixel than Vmoe mod and r5.3.1.

What a lost fraction does:

- **`\k`** loses it at every syllable, so a line runs ahead more and more. Ten syllables of `\k12.5` last 1250 ms with the fractions and 1200 ms without.
- **`\fs`** draws letters up to 1 script pixel smaller. A size that grows in a `\t` is not cut, and grows evenly everywhere.
- **`\clip`** with four numbers moves its edges by up to 1 script pixel. That shows on a video larger than the script: at 4 times the size, `\clip(20.5,…)` begins at pixel 80 or at pixel 82. On a video of the script's size an edge always lies on a whole pixel.

## The first frame of a line

A line is there from its start on, and gone on the frame of its end. Aegisub asks a filter for a frame by its time in seconds. A computer holds some of these numbers, as 4216.48, a hair too small. A filter that cuts such a time to whole milliseconds gets 4216.479, and the line that starts at 4216.48 is not there yet. One that rounds it gets the right one.

400 lines, asked for as Aegisub does, each at the very time it starts and at the very time it ends:

| | Vmoe mod r5.3.1-vmod.1 | Vmoe mod r5.3.1-vmod | Masaiki's VSFilterMod, branch `main`, 1837efae | Masaiki's VSFilterMod r5.3.1 | Masaiki's xy-VSFilter 17ed3411 | pinterf's xy-VSFilter 3.2.0.810 |
|---|---|---|---|---|---|---|
| not there yet on their first frame | 0 | 32 | 0 | 32 | 0 | 32 |
| still there on the frame of their end | 0 | 26 | 0 | 26 | 0 | 26 |

What moves is 1 ms behind on those frames as well.

`TextSubMod` works out the time from the number of the frame and the frame rate, and can lose the same millisecond. In a video of 25 frames per second 21 of 300 such lines came one frame late in Vmoe mod r5.3.1-vmod and in both versions of Masaiki's VSFilterMod. In Vmoe mod r5.3.1-vmod.1 [none did](install.md#the-frame-a-line-starts-on).

This touches only lines that start or end exactly on a frame, as those of effects made frame by frame. Let them start and end 1/100 of a second earlier, and the lost millisecond no longer matters.

## A syllable before its time

Until its time comes, a syllable has the colour of `\2c`. The first column of its letters, one pixel wide, should have it too:

| | Vmoe mod r5.3.1-vmod.1 | Vmoe mod r5.3.1-vmod | Masaiki's VSFilterMod, branch `main`, 1837efae | Masaiki's VSFilterMod r5.3.1 | Masaiki's xy-VSFilter bbedd976 | Masaiki's xy-VSFilter 17ed3411 | pinterf's xy-VSFilter 3.2.0.810 | libass 0.17.5 | MPC-HC 8b07f39c | MPC-BE f2b6e0ed |
|---|---|---|---|---|---|---|---|---|---|---|
| first column of a syllable that has not begun, with `\k`, `\kf` or `\ko` | `\2c` | `\1c`, depending on the word's place | `\1c`, depending on the word's place | `\1c`, depending on the word's place | `\2c` | `\1c`, depending on the word's place | `\2c` | `\2c` | `\2c` | `\2c` |

Where the column is in `\1c`, a thin line stands at the left edge of the word. It does so when the letter begins in the left part of a pixel: at `\fs64` in 3 of 8 places between two pixels, at `\fs160` in 4 of 8. [Vmoe mod r5.3.1-vmod.1](tags.md#before-a-syllable-is-sung) has the fix of Masaiki's xy-VSFilter ([Masaiki/xy-VSFilter#82](https://github.com/Masaiki/xy-VSFilter/pull/82)).

![Two cases in four versions, side by side. The word Hill before its time, white, with its left edge enlarged: a red column stands there in Vmoe mod r5.3.1-vmod and in both versions of Masaiki's VSFilterMod, and none in Vmoe mod r5.3.1-vmod.1. A box with a striped image and \t(1000,2000,\1vc), at 0.5 s: the image is there in Vmoe mod r5.3.1-vmod.1, and gone in the other three](img/other-filters-early.png)

## Tags that are read in another way

| You write | Vmoe mod r5.3.1-vmod.1 | Vmoe mod r5.3.1-vmod | Masaiki's VSFilterMod, branch `main`, 1837efae | Masaiki's VSFilterMod r5.3.1 | Masaiki's xy-VSFilter 17ed3411 | pinterf's xy-VSFilter 3.2.0.810 | libass 0.17.5 | MPC-HC 8b07f39c | MPC-BE f2b6e0ed |
|---|---|---|---|---|---|---|---|---|---|
| `\t(0,1000,\clip(…)\fscx200)` | both tags move | both tags move | both tags move | both tags move | both tags move | the bracket of `\clip` ends the `\t`, and `\fscx200` counts at once | the bracket of `\clip` ends the `\t`, and `\fscx200` counts at once | both tags move | both tags move |
| `\fsc200` | both scales are 200 | both scales are 200 | both scales are 200 | both scales are 200 | back to the scales of the style | back to the scales of the style | back to the scales of the style | back to the scales of the style | back to the scales of the style |
| `Spacing: -4` in a style | letters 4 closer | letters 4 closer | letters 4 closer | letters 4 closer | 0 | 0 | 0 | 0 | 0 |

For the first one, put the clip last, `\t(0,1000,\fscx200\clip(…))`, or give each tag a `\t` of its own.

A renderer that doesn't know a tag may take it for a shorter one that it knows. xy-VSFilter and libass read `\rnd20` as `\r` with a style `nd20`, and the line goes back to its own style. Masaiki's VSFilterMod, xy-VSFilter and libass read `\blend(…)` as `\b`, and the letters lose their bold. [The full form](tags.md#the-full-form-vmoetag), `\~vmoe~blend(…)`, keeps clear of that.

A `\k0` syllable, as in `{\k100}ka{\k0}ra`, changes at its own time, after a second, in Vmoe mod r5.3.1-vmod.1, the branch `main` of Masaiki's VSFilterMod and Masaiki's xy-VSFilter. In Vmoe mod r5.3.1-vmod, Masaiki's VSFilterMod r5.3.1, pinterf's xy-VSFilter and libass it changes with the syllable before it. Without the `\k0` it does so in all of them.

`\kf` on letters with a border or a blur goes over them evenly in Vmoe mod r5.3.1-vmod.1, the branch `main` of Masaiki's VSFilterMod, xy-VSFilter and libass. In Vmoe mod r5.3.1-vmod, Masaiki's VSFilterMod r5.3.1, MPC-HC and MPC-BE it runs ahead.

Letters more than about 500 pixels high on the video are drawn by Vmoe mod r5.3.1-vmod.1 and libass. Vmoe mod r5.3.1-vmod, Masaiki's VSFilterMod and xy-VSFilter leave them out.

## The tags of VSFilterMod

xy-VSFilter, libass, MPC-HC and MPC-BE don't know gradients (`\1vc`, `\1va`), images (`\1img`), `\rnd`, `\jitter`, `\distort`, `\mover`, `\moves3`, `\z`, `\frs` or `\fsvp`. Masaiki's xy-VSFilter knows them when its compatibility is set to VSFilterMod. This filter has them all, and counts some of them in another unit:

| | Vmoe mod r5.3.1-vmod.1 | Vmoe mod r5.3.1-vmod | Masaiki's VSFilterMod, branch `main`, 1837efae | Masaiki's VSFilterMod r5.3.1 |
|---|---|---|---|---|
| 1 in `\rnd`, `\rndx`, `\rndy`, `\rndz` | 1/8 of a pixel of the video, or of `LayoutRes` | 1 script pixel | 1/8 of a pixel of the video, or of `LayoutRes` | 1/8 of a pixel of the video |
| 1 in `\z` on a flat line, seen from 312.5 | 1.25 | 1.25 | 1.25 | 1.25 |
| 1 in `\jitter`, `\fsvp` | 1 pixel of the video, or of `LayoutRes` | 1 script pixel | 1 pixel of the video, or of `LayoutRes` | 1 pixel of the video |
| `\1img` to `\4img` | grow with the video | grow with the video | keep the size of the file | keep the size of the file |
| see-through parts of a `\1img` inside a border | show the video | show the border's colour | show the video | show the border's colour |
| `\1img(file,40,0)\t(0,1000,\1img(file))` at its end | the offset is 0,0 | the offset is still 40,0 | the offset is 0,0 | the offset is still 40,0 |
| `\1img(a.png)\t(0,1000,\1img(b.png))` | `b.png` from the start of the `\t` on | `a.png` all the time | `b.png` from the start of the `\t` on | `a.png` all the time |
| `\1img(file)\t(1000,2000,\1vc(…))` before the `\t` begins | the image | the plain colour of `\1c` | the plain colour of `\1c` | the plain colour of `\1c` |
| `\jitter(5,5,5,5,40,11)\t(1000,2000,\jitter(5,5,5,5,40,19))` before the `\t` begins | shakes by the seed 11 | shakes by the seed 19 | shakes by the seed 19 | shakes by the seed 19 |
| `\1img(file)\2vc(…)` | the image | the plain colour | the image | the plain colour |
| `\t(0,500,\1c&HFF0000&)\2vc(…)` at its end | blue | the colour from before the `\t` | blue | the colour from before the `\t` |
| place of a `\1img` at `\blur4`, beside its place without a blur | 6 pixels left and 6 down | 13 pixels left and 13 down | 6 pixels left and 6 down | 13 pixels left and 13 down |
| `\1vc` from black to white at `\blur4` on a box 200 pixels wide, 12 pixels inside its left and right edges | 21 and 229 | 27 and 223 | 21 and 229 | 27 and 223 |
| a repeated `\1img` between two pixels, where it begins again | its first column | its last and first column mixed | its first column | its first column |
| `\1vc` with 4 equal colours, beside `\1c` with that colour | 0 levels off | up to 1 level of 255 off | 0 levels off | up to 1 level of 255 off |
| white at `\1a&H80&` over a grey of 128 | 191 | 192 | 191 | 192 |

For the pictures this is a choice of this filter, made in r5.3.1-vmod: a picture keeps its size beside the letters when the video is larger than the script. In r5.3.1-vmod the same was done to `\rnd`, `\rndx`, `\rndy` and `\rndz`, and there a 1 is 8 times as much on a video of the script's size too. [Vmoe mod r5.3.1-vmod.1](tags.md#what-rnd-counts-in) counts as Masaiki's VSFilterMod does, and a seed gives the same shape in both.

![Five uses of old tags in four versions, side by side. Ten syllables of \k12.5 and then an exclamation mark, at 1.22 s: the mark is sung already in Vmoe mod r5.3.1-vmod and Masaiki's VSFilterMod r5.3.1, and not yet in Vmoe mod r5.3.1-vmod.1 and the branch main. A plate turned by \frx1000000 stands upside down in r5.3.1-vmod and r5.3.1, and upright in r5.3.1-vmod.1 and the branch main. Letters filled with a striped image inside a red border: the gaps between the stripes are red in r5.3.1-vmod and r5.3.1, and show the video in the other two. A box with an image and a soft edge: the bar in the image stands farther left in r5.3.1-vmod and r5.3.1. An image whose offset goes to none in a \t: it stays moved in r5.3.1-vmod and r5.3.1, and is back at its place in the other two.](img/other-filters-tags.png)

- **Images inside a border.** A letter hides the part of its border that lies under it, as far as the letter is opaque. With an image as its fill, Vmoe mod r5.3.1-vmod and Masaiki's VSFilterMod r5.3.1 hide nothing where the image is see-through, and the border's colour fills the letter. In [Vmoe mod r5.3.1-vmod.1](tags.md#see-through-parts-inside-a-border) and the branch `main` the image counts as `\1a` does: `\1c&H00FF00&\1a&H7F&` and an image of that green at half strength give one picture.
- **Under a blur.** A blur needs room around the letter, and images and gradients are laid over the letter with that room, from its corner on. `\blur4` reaches 6 pixels to each side. Vmoe mod r5.3.1-vmod and Masaiki's VSFilterMod r5.3.1 keep 13 pixels of room for it, twice as much as it fills. [Vmoe mod r5.3.1-vmod.1](tags.md#an-image-under-a-blur) and the branch `main` keep the 6. So a blurred letter shows another part of its image there, and a little more of the two end colours of a gradient. Without a blur they lie in one place in all versions.
- **Seams.** An image smaller than its letter is repeated. Where the letter stands between two pixels, Vmoe mod r5.3.1-vmod mixes the last column of the image with the first one at every seam, and at the left edge of the letter too. [Vmoe mod r5.3.1-vmod.1](tags.md#where-an-image-begins-again) and both of Masaiki's versions show the first column there.
- **Offsets inside a `\t`.** Outside a `\t`, all versions put an image named without offsets at 0,0, even where an earlier tag gave it others. [Vmoe mod r5.3.1-vmod.1](tags.md#an-image-inside-a-t) and the branch `main` read the tag inside a `\t` in the same way, and the image moves there evenly. Vmoe mod r5.3.1-vmod and Masaiki's VSFilterMod r5.3.1 leave it where it was. Give an image its offsets wherever you name it, `\1img(file,0,0)`, and all versions agree.
- **Another image inside a `\t`.** Vmoe mod r5.3.1-vmod and Masaiki's VSFilterMod r5.3.1 pass over the name, so an image that is named only inside a `\t` never shows. In [Vmoe mod r5.3.1-vmod.1](tags.md#an-image-inside-a-t) and the branch `main` it takes the place of the one before when the `\t` starts, at once and without a crossfade. For all versions, end the line there and begin a new one with the other image.
- **Before a `\t` begins.** A `\t` with a gradient takes the place of an image, and one with `\jitter` can give another seed. In [Vmoe mod r5.3.1-vmod.1](tags.md#before-a-t-begins) both happen when the `\t` begins. In Vmoe mod r5.3.1-vmod and both versions of Masaiki's VSFilterMod they happen on the first frame of the line. Masaiki's xy-VSFilter, set to VSFilterMod, does as those three in 17ed3411, and as Vmoe mod r5.3.1-vmod.1 in bbedd976. For all versions, end the line where the `\t` would begin and start a new one.
- **Two fills.** A karaoke line has a fill for what is sung and one for what is not. In Vmoe mod r5.3.1-vmod and Masaiki's VSFilterMod r5.3.1 a gradient on one of them takes an image off the other one, and the colour that a `\t` gave it. In [Vmoe mod r5.3.1-vmod.1](tags.md#a-gradient-to-the-level) and the branch `main` each has its own.
- **One level.** The last two rows can be measured, not seen. xy-VSFilter and libass draw the white at 191 too.

More than 2,300 pairs of old tags were drawn in Vmoe mod r5.3.1-vmod.1 and in the branch `main`, on letters and on a drawing, on a video of the script's size, and more than 3,000 random lines with several tags and syllables. Beside what this page lists, no pixel differed by more than 34 levels of 255, and at most 76 pixels of a picture by more than 12. The most came from `\distort`. Blurred edges are 1 or 2 levels apart, because this filter [rounds them later](tags.md#soft-edges-without-steps).

Every tag marked with r5.3.1-vmod or later on the page of [all tags](tags.md) is there in this filter only, and so are `\blend`, `\ortho`, `\fshp`, `\xblur` and `\yblur`.

## Settings in a player

The filters for DirectShow players share settings that come from VSFilter. These do different things:

| | Vmoe mod r5.3.1-vmod.1 | Vmoe mod r5.3.1-vmod | Masaiki's VSFilterMod, branch `main`, 1837efae | Masaiki's VSFilterMod r5.3.1 | Masaiki's xy-VSFilter bbedd976 | pinterf's xy-VSFilter 3.2.0.810 |
|---|---|---|---|---|---|---|
| *Only show forced subtitles*, for DVD subtitles in a pair of files or inside an MKV | the forced ones, at once | all of them | all of them | all of them | the forced ones, at once | all of them |
| *Vertical padding* to 4:3, for a film of 640x272 | a frame of 640x480, the film in its middle | the frame stays 640x272, and the subtitles stand too far left | the frame stays 640x272, and the subtitles stand too far left | the frame stays 640x272, and the subtitles stand too far left | a frame of 640x480, the film in its middle | a frame of 640x480, the film in its middle |
| *MOD32 fix*, for a film 1918 wide | 1920 wide, with 2 black columns | the frame stays 1918 wide, and the subtitles stand about a pixel too high | the frame stays 1918 wide, and the subtitles stand about a pixel too high | the frame stays 1918 wide, and the subtitles stand about a pixel too high | 1920 wide, with 2 black columns | 1920 wide, with 2 columns that are not painted |

Both of xy-VSFilter's columns were compared by their source code. [bbedd976](https://github.com/Masaiki/xy-VSFilter/commit/bbedd976) is a later state of the branch `xysubfilter_libass` than 17ed3411.

![Two settings in four versions, side by side. With "Only show forced subtitles" a subtitle that is not forced is left out in Vmoe mod r5.3.1-vmod.1, and shown in Vmoe mod r5.3.1-vmod and both versions of Masaiki's VSFilterMod. With vertical padding to 4:3 a film of 640x272 stands in the middle of a 4:3 frame in Vmoe mod r5.3.1-vmod.1, with the subtitle below it. In the other three it keeps its size, and the subtitle stands too far left](img/other-filters-players.png)

What the settings do is described under [DVD subtitles](install.md#dvd-subtitles-only-the-forced-ones) and [a frame larger than the picture](install.md#a-frame-larger-than-the-picture).

## One script for all of them

1. Give `PlayRes` the size of the video, and `LayoutRes` the same numbers.
2. Write `ScaledBorderAndShadow: yes`.
3. Use whole numbers for `\fs`, `\k`, `\be` and `\clip`.
4. Put a `\clip` last inside a `\t`.
5. Write turned drawings at `\p1`.
6. Set both scales with `\fscx` and `\fscy`, not with `\fsc`.
7. Keep the angles of `\frx`, `\fry` and `\frz` within a few turns.
8. Start and end a line 1/100 of a second before a frame, not on it.
9. Leave out the tags of the section above, or offer a second script or a hardsub. Where only the versions of VSFilterMod have to agree, name the offsets in every `\1img`.
