# This filter beside other subtitle renderers

> New in r5.3.1-vmod.1.

Several programs draw ASS subtitles. They agree on most tags, and a plain script looks the same in all of them. This page lists where they differ, for authors who want one script to look right everywhere.

## The renderers

| Name on this page | Version compared | Where you meet it |
|---|---|---|
| Vmoe mod r5.3.1-vmod.1 | the coming release | this filter |
| Vmoe mod r5.3.1-vmod | [the release](https://github.com/computerfan/VSFilterMod/releases/tag/r5.3.1-vmod) of 2026-12-25 | this filter |
| Masaiki's VSFilterMod r5.3.1 | [the release](https://github.com/Masaiki/VSFilterMod/releases/tag/r5.3.1) of 2026-07-20 | Aegisub, players, AviSynth, VapourSynth |
| Masaiki's VSFilterMod, branch `main` | after that release, [1837efae](https://github.com/Masaiki/VSFilterMod/commit/1837efae) | builds of the newest source |
| Masaiki's xy-VSFilter | branch `xysubfilter_libass`, [17ed3411](https://github.com/Masaiki/xy-VSFilter/commit/17ed3411) | Aegisub, players, AviSynth |
| pinterf's xy-VSFilter | [3.2.0.810](https://github.com/pinterf/xy-VSFilter) | Aegisub, players, AviSynth |
| libass | [0.17.5](https://github.com/libass/libass) | mpv, VLC, FFmpeg, Aegisub |
| MPC-HC, its own renderer | [8b07f39c](https://github.com/clsid2/mpc-hc/commit/8b07f39c), after 2.8.7 | inside the player |
| MPC-BE, its own renderer | [f2b6e0ed](https://github.com/Aleksoid1978/MPC-BE/commit/f2b6e0ed), after 1.9.3 | inside the player |

All but the two players drew the same test scripts, and their pictures were measured. The two players were compared by their source code.

### Vmoe mod

This filter is built on Masaiki's VSFilterMod. Tags that VSFilterMod has are meant to look here as they do there, and what is new has tags of its own. A few old tags count in another unit here, by choice: see [the tags of VSFilterMod](#the-tags-of-vsfiltermod).

Where the two versions differ, each has a column. In r5.3.1-vmod.1 `\blur`, `\frx` and `\fry` count as in the branch `main` of Masaiki's VSFilterMod, xy-VSFilter and libass, and `LayoutRes` is read. r5.3.1-vmod passes `LayoutRes` over. It counts `\frx` and `\fry` in script pixels, and `\blur` too where the script has `ScaledBorderAndShadow: yes`. [What a new version draws differently](tags.md#old-scripts) is listed with the tags.

### Masaiki's VSFilterMod r5.3.1

The last release of Masaiki's VSFilterMod. It doesn't read `LayoutRes`, and it drops the fractions of several tags.

### Masaiki's VSFilterMod, branch `main`

The same filter after that release. It reads `LayoutRes`, keeps fractions, turns drawings at `\p2` and up as those at `\p1`, and moves `\kf` evenly. Its eye for `\frx` and `\fry` now stands at a distance in pixels of the video, as in xy-VSFilter and libass. So a turned line leans more than in r5.3.1 on a video larger than its script. Masaiki lists what old scripts may have to change in [his guide](https://github.com/Masaiki/xy-VSFilter/blob/xysubfilter_libass/docs/vsfiltermod.md).

### Masaiki's xy-VSFilter

It holds three renderers, and its settings choose between them:

| Setting | Draws like | Tags of VSFilterMod |
|---|---|---|
| libass, the default for ASS | libass | no |
| VSFilter (legacy), compatibility xy-VSFilter | pinterf's xy-VSFilter, with small differences | no |
| VSFilter (legacy), compatibility VSFilterMod | Masaiki's VSFilterMod, branch `main` | yes |

Read the column of that renderer in the tables below. Where the second one differs from pinterf's, the table says so.

### pinterf's xy-VSFilter

A branch of xy-VSFilter for AviSynth and players. It has none of VSFilterMod's tags.

### libass

It draws the tags of ASS and has none of VSFilterMod's. This filter's DLL [holds it too](install.md#libass).

### MPC-HC and MPC-BE

Both have a renderer inside that goes back to VSFilter, without VSFilterMod's tags.

## A video of another size than the script

`PlayResX` and `PlayResY` are the script's ruler, and every renderer measures places, letters and drawings with it. Blur and perspective have no such rule. Counted in script pixels, they look the same beside the letters on a video of any size. Counted in pixels of the video, they don't: on a video twice as large the glow is half as wide beside the letters, and a turned line leans more.

![The word Glow with a blur, and a plate turned with \frx, drawn by six renderers. On a video of the script's size all six are alike. On a video twice as large Vmoe mod r5.3.1-vmod draws both as on the small one; in the five others the glow is thinner and the plate leans more. With LayoutRes the five look as on the small video, and r5.3.1-vmod too.](img/other-filters.png)

Masaiki's xy-VSFilter is drawn here with its setting for xy-VSFilter. With the other two it gives the same pictures as the branch `main` of Masaiki's VSFilterMod and as libass.

|  | Vmoe mod r5.3.1-vmod.1 | Vmoe mod r5.3.1-vmod | Masaiki's VSFilterMod r5.3.1 | Masaiki's VSFilterMod, branch `main` | xy-VSFilter (Masaiki's and pinterf's) | libass | MPC-HC | MPC-BE |
|---|---|---|---|---|---|---|---|---|
| `\blur` with `ScaledBorderAndShadow: yes` | video | script | video | video | video | video | script | video |
| the same without that header | video | video | video | video | video | video | script | video |
| eye of `\frx`, `\fry` | video | script | script | video | video | video | script | script |
| `\bord`, `\shad` with `ScaledBorderAndShadow: yes` | script | script | script | script | script | script | script | script |
| the same without that header | video | video | video | video | video | video | video | video |
| `\be` | video | video | video | video | video | video | video | video |

*Video* means the picture the renderer draws on. In a player this can be the window, which is larger or smaller than the film. Beside madVR this filter asks for the size of the film and counts [blurs](tags.md#what-blur-counts-in) and [the eye](tags.md#where-the-eye-of-frx-and-fry-stands) in that.

## What LayoutRes changes

[`LayoutResX` and `LayoutResY`](tags.md#the-size-a-script-was-made-for-layoutresx-layoutresy) in the header name the size of the video that a script was made for. What counts in pixels of the video then counts in pixels of that size. Vmoe mod r5.3.1-vmod, Masaiki's VSFilterMod r5.3.1 and MPC-BE pass the two keys over. In the others these things follow them:

| | Vmoe mod r5.3.1-vmod.1 | Masaiki's VSFilterMod, branch `main` | xy-VSFilter (Masaiki's and pinterf's) | libass | MPC-HC |
|---|---|---|---|---|---|
| `\blur` | yes | yes | yes | yes | yes |
| eye of `\frx`, `\fry` on letters | yes | yes | yes | yes | yes |
| the same on drawings | yes | yes | yes | yes | no |
| `\bord`, `\shad` without `ScaledBorderAndShadow: yes` | yes | yes | yes | yes | no |
| `\be` | no | yes, by more passes | yes, by more passes | no | no |
| width of letters on a video that is stored narrower than shown | yes | yes | yes | yes | no |
| speed of `Banner;` with a small delay | yes | yes | yes | yes | no |
| `\fsvp`, `\jitter` | no: script pixels | yes | – | – | – |

Borders and shadows with `ScaledBorderAndShadow: yes` stay in script pixels in all of them. One key without the other, or a 0, counts as none.

A plate turned by `\frx60` shows what this does. The script has 640x360, the video 1280x720, and the numbers say how long the far edge is, in percent of the near one:

| In the header | Vmoe mod r5.3.1-vmod.1 | Vmoe mod r5.3.1-vmod | Masaiki's VSFilterMod r5.3.1 | Masaiki's VSFilterMod, branch `main` | xy-VSFilter (Masaiki's and pinterf's) | libass |
|---|---|---|---|---|---|---|
| nothing | 34 | 61 | 61 | 34 | 34 | 34 |
| `LayoutRes` of 640x360, the size of the script | 61 | 61 | 61 | 61 | 61 | 61 |
| `LayoutRes` of 1280x720, the size of the video | 34 | 61 | 61 | 34 | 34 | 34 |

So a script that names its `LayoutRes` leans the same in every renderer that reads it. Without the keys it depends on the renderer. Give both the size of `PlayRes`, and blur and perspective stay as they are on a video of the script's size, on every video.

## Drawings turned in space

A drawing at `\p2` has twice the points of the same drawing at `\p1`, and should look like it.

|  | Vmoe mod r5.3.1-vmod.1 | Vmoe mod r5.3.1-vmod | Masaiki's VSFilterMod r5.3.1 | Masaiki's VSFilterMod, branch `main` | xy-VSFilter (Masaiki's and pinterf's) | libass | MPC-HC | MPC-BE |
|---|---|---|---|---|---|---|---|---|
| `\frx`, `\fry` on `\p2` and up | as `\p1` | too strong | too strong | as `\p1` | as `\p1` | as `\p1` | too strong | too strong |

The plate from above, on a video of the script's size, has a far edge of 61 percent at `\p1`. In r5.3.1 and r5.3.1-vmod it is 35 percent at `\p2` and 18 at `\p4`. Where a script has to look right there too, write turned drawings at `\p1`.

## Fractions

| You write | Vmoe mod r5.3.1-vmod.1 | Vmoe mod r5.3.1-vmod | Masaiki's VSFilterMod r5.3.1 | Masaiki's VSFilterMod, branch `main` | xy-VSFilter (Masaiki's and pinterf's) | libass | MPC-HC | MPC-BE |
|---|---|---|---|---|---|---|---|---|
| `\fs60.5` | 60 | 60 | 60 | 60.5 | 60.5 | 60.5 | 60 | 60 |
| `\k12.5` | 12 | 12 | 12 | 12.5 | 12.5 | 12.5 | 12 | 12 |
| `\be1.5` | 1 | 1 | 1 | 1.5 | 1.5 | 2 | 1 | 1 |
| `\clip(20.5,…)` | 20 | 20 | 20 | 20.5 | 20.5 in Masaiki's, 21 in pinterf's | 20 | 20 | 20 |

`\pos`, `\bord`, `\fsp` and `\blur` take fractions in all of them.

## Tags that are read in another way

| You write | Vmoe mod and Masaiki's VSFilterMod, both versions of each | Masaiki's xy-VSFilter | pinterf's xy-VSFilter, libass | MPC-HC, MPC-BE |
|---|---|---|---|---|
| `\t(0,1000,\clip(…)\fscx200)` | both tags move | both tags move | the bracket of `\clip` ends the `\t`, and `\fscx200` counts at once | both tags move |
| `\fsc200` | both scales are 200 | back to the scales of the style | the same | the same |
| `Spacing: -4` in a style | letters 4 closer | 0 | 0 | 0 |

For the first one, put the clip last, `\t(0,1000,\fscx200\clip(…))`, or give each tag a `\t` of its own.

A renderer that doesn't know a tag may take it for a shorter one that it knows. xy-VSFilter and libass read `\rnd20` as `\r` with a style `nd20`, and the line goes back to its own style. Masaiki's VSFilterMod, xy-VSFilter and libass read `\blend(…)` as `\b`, and the letters lose their bold. [The full form](tags.md#the-full-form-vmoetag), `\~vmoe~blend(…)`, keeps clear of that.

`\kf` on letters with a border or a blur goes over them evenly in Vmoe mod r5.3.1-vmod.1, the branch `main` of Masaiki's VSFilterMod, xy-VSFilter and libass. In Vmoe mod r5.3.1-vmod, Masaiki's VSFilterMod r5.3.1, MPC-HC and MPC-BE it runs ahead.

Letters more than about 500 pixels high on the video are drawn by Vmoe mod r5.3.1-vmod.1 and libass. Vmoe mod r5.3.1-vmod, Masaiki's VSFilterMod and xy-VSFilter leave them out.

## The tags of VSFilterMod

xy-VSFilter, libass, MPC-HC and MPC-BE don't know gradients (`\1vc`, `\1va`), images (`\1img`), `\rnd`, `\jitter`, `\distort`, `\mover`, `\moves3`, `\z`, `\frs` or `\fsvp`. Masaiki's xy-VSFilter knows them when its compatibility is set to VSFilterMod. This filter has them all, and counts some of them in another unit:

| | Vmoe mod, both versions | Masaiki's VSFilterMod r5.3.1 | Masaiki's VSFilterMod, branch `main` |
|---|---|---|---|
| `\rnd`, `\rndx`, `\rndy`, `\rndz` | script pixels; `\rndz` from r5.3.1-vmod.1 on in those of the eye | eighths of a pixel of the video | eighths of a pixel of the video |
| `\jitter`, `\fsvp` | script pixels | pixels of the video | pixels of the video, or of `LayoutRes` |
| `\1img` to `\4img` | grow with the video | keep the size of the file | keep the size of the file |

This is a choice of this filter, made in r5.3.1-vmod: an effect keeps its size beside the letters when the video is larger than the script. On a video of the script's size only `\rnd` and its three relatives differ. Write them 8 times as large for the other two.

Every tag marked with r5.3.1-vmod or later on the page of [all tags](tags.md) is there in this filter only, and so are `\blend`, `\ortho`, `\fshp`, `\xblur` and `\yblur`.

## One script for all of them

1. Give `PlayRes` the size of the video, and `LayoutRes` the same numbers.
2. Write `ScaledBorderAndShadow: yes`.
3. Use whole numbers for `\fs`, `\k`, `\be` and `\clip`.
4. Put a `\clip` last inside a `\t`.
5. Write turned drawings at `\p1`.
6. Set both scales with `\fscx` and `\fscy`, not with `\fsc`.
7. Leave out the tags of the section above, or offer a second script or a hardsub.
