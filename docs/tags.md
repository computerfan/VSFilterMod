# Override tags of VSFilterMod

Every tag this filter adds to ASS: the version it came in, what it does, examples and pictures. The list links to each tag.

"Since r1" means the first release of this line of builds (2016) or earlier: those tags come from the first VSFilterMod. What to check in an old script is in [Old scripts](#old-scripts).

## List of tags

**[Letters](#letters-size-place-and-outline)**

| Tag | What it does | Since | Changed |
|---|---|---|---|
| `\fsc` `\fscx` `\fscy` | [Font scale](#font-scale) | r1 | r5.3.1-vmod.1 |
| `\fs` | [Very large letters](#very-large-letters) are drawn with every font, and [fractions count](#fractions-in-fs-k-and-clip) | ASS | r5.3.1-vmod.1 |
| `\frx` `\fry` `\frz` | [Full turns](#full-turns-frx-fry-frz) end where they began; [where the eye stands](#where-the-eye-of-frx-and-fry-stands) | ASS | r5.3.1-vmod.1 |
| `\fsvp` `\fshp` | [Moves letters up, or left](#leading) | r1, r5.2.7b | r5.3.1-vmod |
| `\frs` | [Turns each letter on its baseline](#baseline-obliquity) | r1 |  |
| `\embolden` | [Thicker or thinner strokes](#thicker-and-thinner-strokes-embolden), upright and level ones separately | r5.3.1-vmod.1 |  |
| `\vert` | [Vertical text with the font's own letters](#vertical-text-vert), at its full size | r5.3.1-vmod.1 |  |
| `\z` | [Depth](#z-coordinate) | r1 | r5.3.1-vmod |
| `\ortho` | [Turns without perspective](#orthogonal-projection) | r5.2.7b |  |
| `\distort` | [Moves the corners](#distortion) | r1 |  |
| `\rnd` `\rndx` `\rndy` `\rndz` `\rnds` | [Roughens the outline](#boundaries-deforming) | r1 | r5.3.1-vmod, r5.3.1-vmod.1 |
| `\motionblur` `\dblur` | [Flat line motion blur](#flat-line-motion-blur) | r5.3.1-vmod.1 |  |
| `\bord` `\shad` | [The shadow of a very thin border](#the-shadow-of-a-very-thin-border) stays | ASS | r5.3.1-vmod.1 |
| `\xblur` `\yblur` | [Blurs sideways only, or up and down only](#blur-in-x-or-y-alone) | r5.2.7b | r5.3.1-vmod |
| `\blur` `\be` | [Soft edges without steps](#soft-edges-without-steps) | VSFilter | r5.3.1-vmod.1 |
| `\dither` | [Fine noise in place of the last steps](#fine-noise-instead-of-steps-dither), for glows, gradients and fades | r5.3.1-vmod.1 |  |
| `\mbord` `\mbsoft` | [Extra borders and soft transitions](lettering.md#borders) | r5.3.1-vmod.1 |  |
| `\clipblur` | [Feathers a clip or inverse clip](lettering.md#soft-clips) | r5.3.1-vmod.1 |  |
| `\plate` `\tail` | [Rounded backgrounds and speech bubbles](lettering.md#plates-and-pointers) | r5.3.1-vmod.1 |  |
| `\sticker` `\extrude` | [Cutouts and solid sides](lettering.md#stickers-and-extrusion) | r5.3.1-vmod.1 |  |
| `\sweep` | [A highlight that travels across the text](lettering.md#light-sweep) | r5.3.1-vmod.1 |  |
| `\marker` | [A highlighter stroke behind the text](lettering.md#marker) | r5.3.1-vmod.1 |  |

**[Movement](#movement)**

| Tag | What it does | Since | Changed |
|---|---|---|---|
| `\mover` | [Moves on an arc or a spiral](#polar-move) | r1 | r5 |
| `\moves3` `\moves4` | [Moves on a curve](#spline-move) | r1 | r5.3.1-vmod.1 |
| `\jitter` | [Shakes](#shaking) | r1 | r5.3.1-vmod |
| `\stagger` | [Moves or reveals letters one after another](lettering.md#staggered-letters) | r5.3.1-vmod.1 |  |
| `\movevc` | [Moves the clip](#moveable-vector-clip) | r1 | r5.3.1-vmod |
| `\p2` and up | [Drawings turned in perspective](#drawings-in-perspective-p2-and-up) | VSFilter | r5.3.1-vmod.1 |
| `\clip` `\iclip` | [Fractions count](#fractions-in-fs-k-and-clip); with a drawing, they [cut at the pixels they name](#where-a-vector-clip-cuts) | ASS | r5.3.1-vmod.1 |
| `\org` with 4 or 6 values | [Moves the origin](#moving-origin) | r1 | r5.3.1-vmod |
| `\pos(x,y,z)` | [Position with depth](#position-with-depth) | r5.3.1-vmod |  |
| `\k` `\kf` `\K` `\ko` | [Fractions count](#fractions-in-fs-k-and-clip) | ASS | r5.3.1-vmod.1 |
| `\kf` `\K` | [The edge between sung and unsung goes over the letters alone](#the-edge-of-a-sung-syllable-kf) | VSFilter | r5.3.1-vmod.1 |
| `\~vmoe~curve(formula)` | [A formula for the way a `\t`, a move or a fade goes](#the-way-a-t-goes-vmoecurve): slower at its ends, too far and back, a spring, steps | r5.3.1-vmod |  |

**[Fills](#fills-gradients-images-and-patterns)**

| Tag | What it does | Since | Changed |
|---|---|---|---|
| `\$vc` `\$va` | [Gradient between four corners](#gradients) | r1 | r5, r5.2.7b, r5.3.1-vmod, r5.3.1-vmod.1 |
| `\$img` | [Image as fill](#images-instead-of-color-fills) | r1 | r5, r5.3.1-vmod, r5.3.1-vmod.1 |
| `\$noise` | [Moving pattern as fill](#moving-pattern-noise) | r5.3.1-vmod | r5.3.1-vmod.1 |

**[Blending](#blending)**

| Tag | What it does | Since | Changed |
|---|---|---|---|
| `\blend` | [Blend mode](#blending-mode) | r5.2.7b | r5.3.1-vmod |
| `\group` | [Layer groups](#layer-groups-group) | r5.3.1-vmod |  |
| `\mask` | [Mattes: other lines say how much of a line is seen](#mattes-mask), by [their depth and on a card](#mattes-in-a-scene-front-behind-z-card) too | r5.3.1-vmod | r5.3.1-vmod.1 |

**[Glass, glow and light rays](#glass-glow-and-light-rays)**

| Tag | What it does | Since | Changed |
|---|---|---|---|
| `\glass` | [Glass](#glass-glass) | r5.3.1-vmod |  |
| `\bloom` | [Glow](#glow-bloom) | r5.3.1-vmod |  |
| `\rays` | [Light rays](#light-rays-rays) | r5.3.1-vmod |  |
| `&H…&@n`, `\hdr` | [Brighter than white](#brighter-than-white-hdr) | r5.3.1-vmod |  |

**[3D scenes](#3d-scenes)**

| Tag | What it does | Since | Changed |
|---|---|---|---|
| `\3d` `\camera` `\cpos` `\ctarget` `\croll` `\fov` | [Cards in space and the camera](#cards-and-the-camera-3d-camera) | r5.3.1-vmod |  |
| `\3dsbas` | [Borders, shadows and blur that get smaller with distance](#sizes-in-the-scene-3dsbas) | r5.3.1-vmod |  |
| `\ortho` `\jitter` on a `\camera` line | [A parallel lens, and a camera that shakes](#old-tags-on-the-camera-ortho-jitter) | r5.3.1-vmod |  |
| `\lens` | [Lenses](#lenses-lens) | r5.3.1-vmod |  |
| `\dof` | [Depth of field](#depth-of-field-dof), with an even or [a soft aperture](#a-soft-aperture-soft) | r5.3.1-vmod | r5.3.1-vmod.1 |
| `\shutter` | [Motion blur](#motion-blur-shutter) | r5.3.1-vmod |  |
| `\light` `\ltype` `\lpos` `\ltarget` `\lint` `\lcone` `\lfall` | [Lights](#lights-light) | r5.3.1-vmod |  |
| `\mat` `\lit` | [How a card takes light](#how-a-card-takes-light-mat) | r5.3.1-vmod |  |
| `\lshadow` `\cast` `\accept` | [Shadows](#shadows-lshadow-cast-accept) | r5.3.1-vmod |  |
| `\occl` | [Glare hidden by cards](#glare-behind-cards-occl) | r5.3.1-vmod |  |

**More**

| Tag | What it does | Since | Changed |
|---|---|---|---|
| `\~name~tag(...)` | [Tags a script brings itself](made-tags.md), such as smoke, ink, sand, water, melting and dissolving letters | r5.3.1-vmod |  |
| `\~vmoe~tag(...)` | [The full form of every tag](#the-full-form-vmoetag) | r5.3.1-vmod |  |
| `\lua` | [Calls a Lua function](lua-extension.md); [what to write now](lua-extension.md#moving-a-lua-effect-to-the-new-tags) | r5.2.7b | removed in r5.3.1-vmod |

## Reading this page

**About the examples.** Each picture is drawn by the filter from the lines above it, at `PlayResX: 960`, `PlayResY: 270`, in Arial 96 bold; the small pictures are 470 wide. Every line of an example is the text of one `Dialogue:` line. The first line is on the lowest layer. A picture that moves plays the lines from their start and then begins again. The backgrounds are not part of the lines.

**About pictures made of cells.** Where a tag takes several values, a picture made of cells shows what each of them does. The example under it has one line for every cell, alike but for the values, and under each cell stands the tag as its line writes it. A cell is drawn by that one line and by the lines of the example that do not have the tag, at `PlayResX: 320`, `PlayResY: 150`, or 240 by 130 where there are four in a row.

**About the values.** Values in square brackets may be left out. Lengths are script pixels (`PlayResX`, `PlayResY`), angles are degrees, times are milliseconds. A value animates with `\t` unless its table says *fixed*. A *text* tag works from where it stands to the end of the line or the next `\r`, as `\1c` does. A *line* tag counts for the whole line, as `\pos` does, and `\r` does not undo it.

**About `$`.** In `\$vc`, `\$va`, `\$img` and `\$noise` the `$` stands for a number from 1 to 4. It says which of the line's four colours the tag takes the place of, as in `\1c` to `\4c`: 1 the letters, 2 the karaoke colour, 3 the border, 4 the shadow. So `\1noise(...)` fills the letters and `\3noise(...)` their border.

**About names.** What After Effects, Nuke and other programs call these things, and by which method the filter works each of them out, is in [In other programs, and how it is done](#in-other-programs-and-how-it-is-done).

The parts on tags older than r5.3.1-vmod are the text of the [wiki page](https://github.com/computerfan/VSFilterMod/wiki/New-Tags) as it stands, with a note under each heading that says since which version the tag is there and what has changed. Only `\org` and `\rnds` are not in the wiki.

## Not part of the ASS specification

**The tags this filter adds are not part of the ASS specification, and `vmoe` is not a version of ASS.** In the list above, "VSFilter" under *Since* marks tags of ASS itself that this filter draws in another way. [Tags a script brings itself](made-tags.md), [packed lines](packed-lines.md) and [the light behind a colour](hdr.md#on-a-colour-), as in `&HFFFFFF&@400`, are additions too.

ASS is the format as VSFilter draws it, and it has no complete official specification. The document from 2003 that often goes by that name is an early sketch. The best description today is the [guide](https://github.com/libass/libass/wiki/ASS-File-Format-Guide) by the libass developers. Neither has the tags of this filter. Other builds of VSFilterMod draw the older ones.

A script with these tags is still an ASS file: any program that reads ASS can open it. It draws the plain ASS in it and leaves the tags out, or misreads some of them. The [full form](#the-full-form-vmoetag) keeps it from misreading them.

### `ScriptType`: keep `v4.00+`

```
[Script Info]
ScriptType: v4.00+
VmoeASS: 1.1
```

`ScriptType` says which format the file has. These tags don't change it, so a script that uses them says `v4.00+`, like every other ASS script.

| `ScriptType` | Section with the styles | Format |
|---|---|---|
| `v4.00` | `[V4 Styles]` | SSA, the older format that ASS comes from |
| `v4.00+` | `[V4+ Styles]` | ASS |
| `v4.00++` | `[V4++ Styles]` | "ASS2", which is rarely used. Styles and lines have a bottom margin of their own there. |

**There is no `v5.00+`.** Don't write a higher number to mark a script that uses new tags. Aegisub doesn't open a script with a `ScriptType` it doesn't know. This filter passes over such a value, but styles under a heading like `[V5+ Styles]` come out wrong. "ASSv5" is an [idea for a future format](https://github.com/libass/libass/wiki/ASS-v5.0) by the libass developers. Work on it has stalled, and it has nothing to do with this filter.

To say that a script was made with these tags, use [`VmoeASS`](#in-the-scripts-header). It is a line of its own, and other programs pass over it.

## Where the new tags work

Blend modes, `\glass`, `\bloom` and `\rays` need the picture under the line:

| Program | They see the video |
|---|---|
| Aegisub | yes |
| AviSynth, VapourSynth | with `blend_video` on an RGB clip |
| MPC-BE and other DirectShow players | with a script file beside the video, not for subtitles inside a Matroska file |
| beside madVR | yes |

Elsewhere they can't be drawn right. The other tags work everywhere. With [libass](install.md#libass) as the renderer, none of these tags work.

## The full form: `\~vmoe~tag(...)`

Every tag of this filter has a second, longer form, new in r5.3.1-vmod:

`\~vmoe~rays(1.2,2.5,3)` is `\rays(1.2,2.5,3)`.

Use it when the script may be opened by other renderers. They read some of the short names as old tags: VSFilter and libass take `\rays` as `\r`, `\shutter` as `\s` and `\bloom` as `\b`. They pass over the full form. The value is always in brackets, `\~vmoe~hdr(400)`, and an empty place leaves that value as it is: `\~vmoe~rays(1.2,,3)`.

In the short form, an empty value is dropped and the ones after it move up, so `\rays(1.2,,3)` means `\rays(1.2,3)`.

**Why it is written so.** No tag of ASS begins with `~`, and libass's [guide to the format](https://github.com/libass/libass/wiki/ASS-File-Format-Guide) leaves the form `\~name~tag(values)` to other programs, so a renderer that doesn't know the tag passes over it whole. The name between the two `~` says whose tag it is. `vmoe` is this mod's. The tags that [a script brings itself](made-tags.md#why-it-looks-like-this) have their author's there.

## In the script's header

Keys for `[Script Info]`, new in r5.3.1-vmod:

| Key | Meaning |
|---|---|
| `VmoeASS: 1.1` | the version of these tags the script was made with, not a version of ASS. 1.1 has the tags a script brings itself. The filter draws scripts without it too. If a script asks for a newer version than the filter knows, it says so. |
| `VideoFPS: 59.94` | the video's frame rate, for `\shutter` and `\motionblur` in Aegisub |
| `vmoe tag …`, `vmoe formula …`, `vmoe code …` | the code of [tags the script brings itself](made-tags.md) |
| `LayoutResX: 1920`, `LayoutResY: 1080` | [the size of the video the script was made for](#the-size-a-script-was-made-for-layoutresx-layoutresy). New in r5.3.1-vmod.1, and not of this filter alone. |

### The size a script was made for: `LayoutResX`, `LayoutResY`

> Since r5.3.1-vmod.1.

```
PlayResX: 1920
PlayResY: 1080
LayoutResX: 1920
LayoutResY: 1080
```

`PlayResX` and `PlayResY` are the script's ruler: `\pos`, `\fs` and drawings are measured with it, so they fit a video of any size. A few things in ASS were never measured with it. They count in pixels of the video. On a video of another size, or in a program that draws the subtitles at the size of its window, they come out thinner, sharper or more slanted than the author saw them.

`LayoutResX` and `LayoutResY` name the size of the video the script was made for. The filter then draws those things as they were on that video, on every other one too. Only both keys together count, each above 0. Without them nothing changes.

| What | Without the two keys | With them |
|---|---|---|
| border, added borders ([`\mbord`](lettering.md#borders)) and shadow, in a script without `ScaledBorderAndShadow: yes` | pixels of the video | pixels of `LayoutRes` |
| the same, with `ScaledBorderAndShadow: yes` | script pixels | script pixels |
| `\blur`, `\xblur`, `\yblur` ([more](#what-blur-counts-in)) | pixels of the video, with or without `ScaledBorderAndShadow: yes` | pixels of `LayoutRes`, with or without it |
| perspective of `\frx` and `\fry` on a flat line: how far away the eye is ([more](#where-the-eye-of-frx-and-fry-stands)) | 20 000 / 64 = 312.5 pixels of the video | 312.5 pixels of `LayoutRes` |
| letters, where the video is stored narrower than it is shown (a DVD of 720x480, shown at 16:9) | as wide as if it were not | as wide as on the video the script was made for |
| speed of `Banner;` and `Scroll up;` with a small delay | at most one pixel of the video in a millisecond | at most one pixel of `LayoutRes` in a millisecond |
| `\fsvp`, `\fshp`, `\jitter` ([more](#what-be-fsvp-and-jitter-count-in)) | pixels of the video | pixels of `LayoutRes` |
| `\rnd`, `\rndx`, `\rndy`, `\rndz` ([more](#what-rnd-counts-in)) | a 1 is 1/8 of a pixel of the video | a 1 is 1/8 of a pixel of `LayoutRes` |
| `\be` ([more](#what-be-fsvp-and-jitter-count-in)) | so many passes over the pixels of the video | so many more passes as the video is larger than `LayoutRes` |

The tags of this filter that have a length, such as `\bloom`, `\rays`, `\glass` and `\dof`, are in script pixels already, and a `\3d` card has the camera of its scene.

*Example*

One script with `PlayResX: 640`, `PlayResY: 360` and without `ScaledBorderAndShadow: yes`, made on a video of 640x360:

`{\bord5\blur2\frx40}Layout` with a border of 5 pixels of the video

![The same line on a video of 640x360 and on one of 1920x1080. Without the keys the border on the large video is a third as wide and the word leans much more; with them both are as on the small one.](img/layoutres.png)

**What to write.** In a new script, the same size as `PlayRes`. Every length is then in one unit. For an old script, the size of the video it was made on, as stored in the file. Leave the keys alone in a script that has them: they say what its numbers mean. Aegisub 3.5 offers to add them when you open a video.

**When it doesn't hold.** `LayoutRes` stands for the whole picture. If bars were cut off the video, or added, the picture has another shape, and the letters would be drawn too wide or too narrow. Such a script needs its places moved anyway; change `PlayRes` and `LayoutRes` together then.

**Who else reads them.** libass (since 0.17, so mpv and VLC too where they are built with it), pinterf's xy-VSFilter (since 3.2.0.809) and MPC-HC. The libass developers [proposed the keys](https://github.com/libass/libass/pull/641), because a script could not say which video its borders and blurs were meant for, and no program could work it out afterwards. What else the renderers draw differently is on [a page of its own](other-filters.md).

### What `\blur` counts in

`ScaledBorderAndShadow` speaks of borders and shadows, and that is all it changes. `\blur4` is a blur of 4 pixels of the video with either value of it. On a video twice as large as the script, the letters and a scaled border are twice as large, and the blur is still 4 pixels, so the glow looks half as wide beside them. xy-VSFilter, libass and Masaiki's VSFilterMod count the same way, so a script has the same soft edges in all of them. For a blur that grows with the video, name `LayoutRes`.

Beside [madVR](install.md#mpc-be-and-other-directshow-players) the filter draws at the size of the window instead of the size of the video. It still counts blurs in pixels of the video itself, so a glow keeps its width beside the letters when the window grows.

> *Changed in r5.3.1-vmod.1.* In r5.3.1-vmod `\blur`, `\xblur` and `\yblur` counted in script pixels where the script had `ScaledBorderAndShadow: yes`. No other version of VSFilterMod did, and neither did xy-VSFilter or libass, so the same script had other glows there. Only videos of another size than the script are concerned.

### What `\be`, `\fsvp` and `\jitter` count in

`\fsvp20` lifts the letters by 20 pixels of the video, and `\jitter(20,20,20,20)` shakes them by up to 20. `\fshp` counts as `\fsvp` does. On a video twice as large as the script the letters are twice as large, and the 20 pixels look half as far beside them. Where the script names `LayoutRes`, all three count in pixels of that size, and look the same on every video.

`\be` has no length. Its number says how many times the filter goes over the edges, and each time it mixes every pixel with its neighbours. The pixels of a larger video are smaller beside the letters, so the edge looks sharper there. Where the script names `LayoutRes`, the filter goes over them so many times more as the video is larger: `\be2` counts as 4 on a video twice as large as `LayoutRes`, and as 1 on one half as large.

A fraction counts too, in `\jitter` as well: `\be1.5` lies between `\be1` and `\be2`, and a `\t(\be8)` softens smoothly instead of in steps.

All of this is as in the branch `main` of Masaiki's VSFilterMod ([other filters](other-filters.md)). Beside madVR the pixels are those of the film, as for blurs.

> *Changed in r5.3.1-vmod.1.* In r5.3.1-vmod `\fsvp`, `\fshp` and `\jitter` counted in script pixels, `\be` took whole numbers only, and from `\be9` on a soft edge was cut off too close to the letters. For the old lengths on a video of another size than the script, give `LayoutResX` and `LayoutResY` the size of `PlayRes`.

### Where the eye of `\frx` and `\fry` stands

A flat line turned by `\frx` or `\fry` is seen by an eye 312.5 pixels in front of its `\org`. These are pixels of the video, as in Masaiki's VSFilterMod after r5.3.1, xy-VSFilter and libass. On a video twice as large as the script the letters are twice as large, and the eye is still 312.5 pixels away. It looks from half as far beside them, so the near side grows more and the line leans more. For a lean that is the same on a video of any size, name `LayoutRes`.

`\z` and `\rndz` on a flat line count in the same pixels as the eye. A line that `\z` alone puts farther away is as small beside the other letters on every video.

Beside madVR these are pixels of the film, as for blurs, so a turned line keeps its shape when the window grows. A [`\3d` card](#cards-and-the-camera-3d-camera) is seen by the camera of its scene, which counts in script pixels.

> *Changed in r5.3.1-vmod.1.* Up to r5.3.1-vmod the eye stood 312.5 script pixels away, as in Masaiki's VSFilterMod up to r5.3.1. There it changed with [a1a0cec5](https://github.com/Masaiki/VSFilterMod/commit/a1a0cec5). Only videos of another size than the script are concerned. For the old look, give `LayoutResX` and `LayoutResY` the size of `PlayRes`.

## Letters: size, place and outline

### Font scale

> Since r1.

`\fsc<scale>`

Similar to aggregate \fscx<scale>\fscy<scale>. Animatable by \t.

*Changed in r5.3.1-vmod.1:* `\fscx` and `\fscy` keep what is behind the point. `\fscx101.5` gave a scale of 101 before, where `\fsc101.5` gave 101.5. Letters with such values get up to one percent larger, and a `\t` that ends on one arrives there without a small jump. To keep the old size, leave the fraction out: `\fscx101`.

*Example*

`\fsc200` — make the text double size.

### Fractions in `\fs`, `\k` and `\clip`

> *Changed in r5.3.1-vmod.1.*

What stands behind the point counts, as in the branch `main` of Masaiki's VSFilterMod and in Masaiki's xy-VSFilter. Earlier builds cut it off. What other renderers do is [on a page of its own](other-filters.md#fractions).

| Tag | Before | From r5.3.1-vmod.1 |
|---|---|---|
| `\fs60.5` | letters of 60 | letters of 60.5. `\fs+2.5` and `\fs-2.5` change the size by a quarter |
| ten syllables of `\k12.5` (`\kf`, `\K`, `\ko` and `\kt` alike) | 1200 ms. Each lost half a hundredth of a second, and the line ran ahead of the song more and more | 1250 ms |
| `\clip(20.5,…)` with four numbers, and `\iclip`, on a video four times as large as the script | begins at pixel 80 | begins at pixel 82 |

The edge of such a clip always lies between two pixels of the video. On a video of the script's size `\clip(20.5,…)` therefore still begins at pixel 20. In a `\t` the edge now goes pixel by pixel over a larger video, where it went in steps of a whole script pixel.

To keep the old look, leave the fractions out.

A syllable may also have no length, as with `\k0`. It now changes its colour at its own time. In `{\k100}ka{\k0}ra{\k100}oke` the `ra` changes after one second, together with `oke`. Earlier builds changed it with the syllable before it, at the start, and so do libass and pinterf's xy-VSFilter. The same went wrong with a word right behind a `\kt`: `{\kt80}la` now changes after 0.8 seconds. To keep the old look of a `\k0`, take the tag out.

> The changes come from Masaiki ([15e80fd2](https://github.com/Masaiki/VSFilterMod/commit/15e80fd2207886bd904879c62cadcce59bfa971d), [ce542141](https://github.com/Masaiki/VSFilterMod/commit/ce54214179a406939804dd6cd5bbfcea14d757c8), [32e5327a](https://github.com/Masaiki/VSFilterMod/commit/32e5327a8668baead4ec523601d0f6e7894f713f), [a3c2d7a4](https://github.com/Masaiki/VSFilterMod/commit/a3c2d7a4af828887fd8df3577979e90f3faa3575), [df21ee52](https://github.com/Masaiki/VSFilterMod/commit/df21ee523802fefb24ba1d186513a24e1651bcdb)).

### Very large letters

> *Changed in r5.3.1-vmod.1.*

A letter can be as large as the script asks for, with any font. In r5.3.1-vmod and all builds before it, lines disappeared, or their letters were folded over, above a size that depends on the font:

| Font | Drawn up to, before r5.3.1-vmod.1 |
|---|---|
| Noto Serif CJK, Source Han Serif | `\fs294` |
| Noto Sans CJK, Source Han Sans | `\fs303` |
| many other `.otf` fonts | between `\fs190` and `\fs500` |
| `.ttf` fonts such as Arial | about `\fs512`; single wide letters less |

These numbers are for a video of the script's size. What counts is the size on the video: with a script for 1920x1080 on a 3840x2160 video, each of them is half as large.

![Two lines in large letters. Top, r5.3.1-vmod: the Chinese line is missing, and the Latin letters are upside down, too small and in the wrong place. Bottom, r5.3.1-vmod.1: both lines are whole](img/large-letters.png)

The filter takes the outlines of letters from Windows, 64 steps to a pixel. Windows keeps the places within a letter in small whole numbers that end at 32767, so a letter larger than about 512 pixels does not fit. For some fonts it refuses earlier. The filter now asks for such a line in half its size, or a quarter, and enlarges the outlines itself. An outline is made of curves and not of pixels, so the letters stay as sharp as ever. Other programs do the same: FreeType, which libass uses, gives a font's own curves in any size.

- **All tags** work on these letters as on small ones, `\vert`, `\embolden` and `\stagger` too.
- **A small `\fs` with a large `\fscx` and `\fscy`** was the way round this. Scripts that use it look as before.
- **The end** is a line height of 16384 pixels on the video, and 268 million pixels for one word, which is a square of 16384 by 16384. What is larger is not drawn.

### Leading

> Since r1. *Changed in r5.3.1-vmod.1:* counts in pixels of the video again, or of [`LayoutRes`](#what-be-fsvp-and-jitter-count-in). In r5.3.1-vmod it counted in script pixels.

`\fsvp<leading>`

Changes text leading. Animatable by \t.

*Example*

`{\r\fsvp0}\fsvp0{\r\fsvp10}\fsvp10{\r\fsvp-10}\fsvp-10`

![fsvp example](https://mirrors.vmoe.info/vsfiltermod/doc/img/1.jpg)

`{\r\fsvp10}\fsvp10{\r\frz10}\frz10{\r\fsvp0}\fsvp0{\r\fsvp-10}\fsvp-10`

![fsvp example 2](https://mirrors.vmoe.info/vsfiltermod/doc/img/2.jpg)

### Indents

> Since r5.2.7b. *Changed in r5.3.1-vmod.1:* counts in pixels of the video again, or of [`LayoutRes`](#what-be-fsvp-and-jitter-count-in). In r5.3.1-vmod it counted in script pixels.

`\fshp<indents>`

Change text indents. Behaviour like \fsvp, but spacing horizontally. Animatable by \t.

### Baseline obliquity

> Since r1.

 \frs<angle>

Character's baseline obliquity. Rotation anchor depends from style definition and \an tag. Animatable by \t.

*Example*

`{\frs90\frz-90}\frs90\frz-90`

![](https://mirrors.vmoe.info/vsfiltermod/doc/img/3.jpg)

`{\frs45\frz-45\fsp5}\frs45\frz-45\fsp5`

![](https://mirrors.vmoe.info/vsfiltermod/doc/img/4.jpg)

### Thicker and thinner strokes: `\embolden`

> New in r5.3.1-vmod.1.

`\embolden(x,y)`, `\embolden<both>`, animatable by `\t`

| Value | Default | Meaning |
|---|---|---|
| x | 0 | how many script pixels wider the upright strokes get |
| y | as x | how many script pixels thicker the level strokes get |

Less than 0 makes them thinner. `\embolden0` gives the font's own letters again.

<!-- shot: anim=0:1.8 w=720 h=200 ms=40 -->
```ass
{\an5\pos(360,100)\fnGeorgia\b0\bord0\fs190\t(0,450,\embolden(13,8))\t(450,900,\embolden0)}B{\embolden0\t(110,560,\embolden(13,8))\t(560,1010,\embolden0)}r{\embolden0\t(220,670,\embolden(13,8))\t(670,1120,\embolden0)}e{\embolden0\t(330,780,\embolden(13,8))\t(780,1230,\embolden0)}a{\embolden0\t(440,890,\embolden(13,8))\t(890,1340,\embolden0)}t{\embolden0\t(550,1000,\embolden(13,8))\t(1000,1450,\embolden0)}h{\embolden0\t(660,1110,\embolden(13,8))\t(1110,1560,\embolden0)}e
```

![A word seven letters long whose strokes get thick and thin again, one letter after another](img/embolden.webp)

Every font has a weight, and between its regular and its bold there is often nothing. Many typefaces also draw level strokes much thinner than upright ones, above all the serif faces for Chinese and Japanese (Song, Mincho). `\embolden` changes the two separately, by any amount.

<!-- shot: cells=embolden cols=3 -->
```ass
{\an5\pos(160,73)\fnNoto Serif CJK SC\b0\bord0\fs122\embolden0}永書Rg
{\an5\pos(160,73)\fnNoto Serif CJK SC\b0\bord0\fs122\embolden(0,3)}永書Rg
{\an5\pos(160,73)\fnNoto Serif CJK SC\b0\bord0\fs122\embolden(-3,0)}永書Rg
{\an5\pos(160,73)\fnNoto Serif CJK SC\b0\bord0\fs122\embolden(-3,3)}永書Rg
{\an5\pos(160,73)\fnNoto Serif CJK SC\b0\bord0\fs122\embolden(4,4)}永書Rg
{\an5\pos(160,73)\fnNoto Serif CJK SC\b0\bord0\fs122\embolden(-3,3)\frz12}永書Rg
```

![The same letters without the tag, with thicker level strokes, with thinner upright strokes, with both, with everything thicker, and with both on a turned line](img/embolden-values.png)

- **The numbers are what you measure.** An upright stroke 18 pixels wide is 16 wide with `\embolden(-2,0)`. The change is shared by the two sides of the stroke. `\bord2` is different: it adds 2 pixels on each side.
- **Slanted strokes and curves** get a part of both values, depending on their direction. A round letter keeps its smooth shape.
- **The letters stay where they are.** Size, place and spacing are those of the font, so a line does not get longer and does not break elsewhere. Very thick letters can touch: give them room with `\fsp`.
- **It turns with the letter.** Upright and level are meant as in the line before `\frz`, `\frx`, `\fry`, `\fax` or a [`\3d` card](#cards-and-the-camera-3d-camera) turns it. The last cell shows this.
- **The size of the letters does not matter.** `\embolden(0,2)` adds 2 script pixels at `\fs40` and at `\fs200`, and `\fscx` and `\fscy` do not stretch them. The video's size changes nothing in the look.
- **Everything goes by the new shape:** border, shadow, blur, glow, gradients, light rays, glass, mattes, and `body(x,y)` in [the script's own tags](made-tags.md).
- **Drawings** (`\p`) change in the same way. A hole gets smaller as the shape round it gets thicker.
- **The box of `BorderStyle: 3`** and the room a line takes stay as they are without the tag.
- **Vertical text with an `@` font:** Chinese and Japanese letters lie on their side in such a line, and `\frz` sets them up. For them the two values change places.

#### Two fonts in one picture

A translation often stands beside the original in another font. Even at the same size the two can look unlike, because their strokes are not equally thick:

<!-- shot: cells=embolden cols=2 w=480 h=190 bg=photo -->
```ass
{\an5\pos(240,52)\fnBIZ UDMincho Medium\b0\bord0\fs62}春の手紙が届く
{\an5\pos(240,128)\fnNoto Serif CJK SC\b0\bord0\fs84\embolden0}春天的信到了
{\an5\pos(240,128)\fnNoto Serif CJK SC\b0\bord0\fs84\embolden(0.2,1.5)}春天的信到了
```

![A Japanese line over a Chinese one on a photo. Left: the Chinese font's level strokes are half as thick. Right: with the tag both lines have the same weight](img/embolden-fonts.png)

The Japanese font has upright strokes of 4.2 pixels and level ones of 3.2. The Chinese font has 4.0 and 1.6. The difference is the value: `\embolden(0.2,1.5)`.

To find such values, enlarge a frame and measure one upright and one level stroke in each font. Take a simple character that both have, such as 十 or 止. Set the size with `\fs` first, because it changes the strokes too. If the text lies on a card that is nearer to the camera, it appears larger. Divide the difference by how much larger.

#### How thin strokes can get

A stroke that would be thinner than nothing is gone. Serifs and dots stay a little longer, because they are thicker:

<!-- shot: cells=embolden cols=4 -->
```ass
{\an5\pos(160,73)\fnNoto Serif CJK SC\b0\bord0\fs168\embolden0}永書
{\an5\pos(160,73)\fnNoto Serif CJK SC\b0\bord0\fs168\embolden(-4,-2)}永書
{\an5\pos(160,73)\fnNoto Serif CJK SC\b0\bord0\fs168\embolden(-7,-3)}永書
{\an5\pos(160,73)\fnNoto Serif CJK SC\b0\bord0\fs168\embolden(-10,-5)}永書
```

![Two characters, with less and less left of their strokes, until only a few dots remain](img/embolden-thin.png)

In small text a stroke is only 1 to 3 pixels wide, so -0.5 is already a lot there.

#### Which way to a bolder text

| | What it does | Good for |
|---|---|---|
| Another weight of the font, `\b700` or its name | letters drawn for that weight by the type designer | large changes, if the font has the weight |
| `\embolden` | moves the outline outwards or inwards | small corrections, one direction alone, thinner strokes, a weight that moves |
| `\bord` in the colour of the letter | a second layer around the letter | nothing `\embolden` can't do; see-through text shows both layers |

Start from the weight that comes closest, and correct the rest with `\embolden`. Large values look clumsy: small openings close, and corners get heavy.

#### What other programs call this

Font libraries call it emboldening, or synthetic bold. FreeType has [`FT_Outline_EmboldenXY`](https://freetype.org/freetype2/docs/reference/ft2-outline_processing.html) with one strength for each direction, and HarfBuzz [`hb_font_set_synthetic_bold`](https://harfbuzz.github.io/harfbuzz-hb-font.html) with the same two, and a switch to leave the spacing alone. The tag's name and its two values come from there. In After Effects, *Offset Paths* moves an outline by one amount for all directions.

Some variable fonts have the two as controls of their own: `XOPQ` for the thick strokes and `YOPQ` for the thin ones, as in [Roboto Flex](https://fonts.google.com/knowledge/using_type/introducing_parametric_axes).

*Examples*

```ass
{\embolden(0,1.2)}Thicker level strokes
{\embolden(-0.6,0.9)}Uprights thinner, level strokes thicker
{\embolden1.5}A little bolder than the font
{\t(0,600,\embolden(5,3))}Gets bold
```

Older builds and other programs leave the tag out and draw the font's own letters.

### Vertical text: `\vert`

> New in r5.3.1-vmod.1.

`\vert<0|1|2>`, text, fixed

For text that runs from top to bottom. The letters, their size and their spacing come from the font itself (its OpenType tables) instead of from Windows.

| Value | |
|---|---|
| 0 | Windows' `@`, as every VSFilter draws it. This is the default |
| 1, or `\vert` alone | the font's own vertical letters. Latin letters and digits lie on their side |
| 2 | the same, and Latin letters and digits stand upright, one under the other |

<!-- shot: t=1.5 bg=photo cells=vert w=300 h=270 cols=3 -->
```ass
{\an5\pos(150,135)\fn@Noto Sans CJK SC Bold\b0\fs50\frz270\vert0}「春ー。」A1
{\an5\pos(150,135)\fn@Noto Sans CJK SC Bold\b0\fs50\frz270\vert1}「春ー。」A1
{\an5\pos(150,135)\fn@Noto Sans CJK SC Bold\b0\fs50\frz270\vert2}「春ー。」A1
```

![The same line three times: tiny with 0; at its full size with 1, the letter A and the 1 on their side; with 2 all of them upright](img/vert.png)

**How ASS writes vertical text.** ASS has no tag for the direction of a line. A font name with `@` in front of it, such as `@Noto Sans CJK SC`, asks Windows for the font with its Chinese, Japanese and Korean letters lying on their backs. `\frz270` then turns the line a quarter to the right: the letters stand up, and the line runs down. `\vert` changes only the letters. The `@` and the `\frz270` stay.

**What is wrong with Windows' `@`.** In fonts with the ending `.otf` it comes out too small. `\fs` is the height of a line, and for `@` Windows takes the width of a box that would hold any letter of the font instead. Noto Sans and Source Han Sans have a dash three letters long, so their box is nearly four letters wide, and the text shrinks to 37% of its size. Fonts with the ending `.ttf` keep their size.

**What `\vert1` does**

- **Size.** `\fs50` gives letters and rows as large as `\fs50` without `@`. If the script makes up for the small letters with a larger `\fs`, take that away when you add the tag.
- **Vertical forms.** 「 」 ー 。 and small kana such as ょ look different, or sit in another corner, in vertical text. The font has these forms under the name `vert`, which the tag is called after.
- **Spacing.** Each letter takes the height the font gives it, which is one full letter in nearly every font. `\fsp` adds to it.

**Which letters stand**

| | `\vert1` | `\vert2` |
|---|---|---|
| kanji, kana, hangul, full-width letters and digits (Ａ １), ♪ ★ ※ | stand | stand |
| 「 」 （ ） ー 〜 ： | the vertical form; if the font has none, they lie | the same |
| Latin, Greek and Cyrillic letters, digits, `!` `?` `&`, half-width kana | lie | stand |
| `(` `)` `[` `]`, dashes, “ ”, …, spaces | lie | lie |

The first column is Unicode's list for vertical text ([UAX #50](https://www.unicode.org/reports/tr50/)). Web browsers follow it too: `\vert1` is `writing-mode: vertical-rl` with `text-orientation: mixed` in CSS, and `\vert2` is close to `upright`. In Photoshop and Illustrator, `\vert2` is the option *Standard Vertical Roman Alignment*.

To make a single digit stand in a line with `\vert1`, write it full-width (`１`), or put `{\vert2}1{\vert1}` around it.

**Where the line goes.** Every tag counts for the line before `\frz270` turns it. Its start is then the top, and its upper side is the right.

| To put at `\pos` | Use |
|---|---|
| the top right corner, where vertical text begins | `\an7` |
| the middle of the top | `\an4` |
| the middle | `\an5` |
| the bottom left corner | `\an3` |

- A second row, after `\N`, stands to the left of the first, as in a book.
- `\kf` runs down the line, and `\fscx` makes the letters longer from top to bottom.
- **Keep the `@`.** Other renderers pass over `\vert1`. With the `@` they still draw vertical text: libass at the right size, other VSFilters as with `\vert0`. This filter draws vertical letters without the `@` too, but in other renderers all letters then lie on their side.
- **Measuring in Aegisub.** Karaoke templates and other automation scripts ask Windows how wide a text is, so for an `@` font they get the small size. Measure with the font's name without the `@`: a full-width letter is as wide as it is high.
- `\r` ends it, and so does `\vert0`. A style cannot hold it, so each line needs the tag.

### Full turns: `\frx`, `\fry`, `\frz`

> *Changed in r5.3.1-vmod.1.*

`\frz360` brings a line back to where it was. Earlier builds turned with 3.1415 for pi, so every full turn ended 0.0106 degrees short. That is nothing in one turn, but it adds up: `\frx1000000` is 2777 turns and 280 degrees, and stood at 250.5.

It also shows on a line that is far from its `\org`: at 1000 pixels from it, a full turn ended a fifth of a pixel beside the start.

Effects that let letters whirl sometimes hold angles of many thousand degrees. Made with an earlier build and judged by eye, such a letter now stops at another angle. To get the old one back, multiply every angle of `\frx`, `\fry` and `\frz` in the script by 0.99997050745, those inside a `\t` too. The script then stops at the same angles in xy-VSFilter and libass too, which [turn by the exact number](other-filters.md#full-turns).

> The change comes from Masaiki ([15e80fd2](https://github.com/Masaiki/VSFilterMod/commit/15e80fd2207886bd904879c62cadcce59bfa971d)).

### Z coordinate

> Since r1. *Changed in r5.3.1-vmod:* follows the script's size. On a [`\3d`](#cards-and-the-camera-3d-camera) line it is the depth in the scene, [in script pixels](#old-tags-on-a-card).

`\z<arg>`

Sets z coordinate. It may be signified as a distance from screen to text. It's noticeable in case of using \frx and \fry tags. Animatable by \t.

**What a 1 is.** On a flat line a 1 is 1.25 pixels away from the viewer, on a [`\3d` card](#old-tags-on-a-card) 1 script pixel. The 1.25 has been there since r1: the filter counts in 1/64 pixels, and the tag multiplies its number by 80. A flat line is seen [from 312.5 pixels](#where-the-eye-of-frx-and-fry-stands) in front of its `\org`, so `\z250` puts it twice as far away, and it gets half as large:

| | `\z-125` | `\z0` | `\z100` | `\z250` | `\z1000` |
|---|---|---|---|---|---|
| size of a flat line | 200% | 100% | 71% | 50% | 20% |

It shrinks towards its `\org`, which is its `\pos` where the line has no `\org`. These sizes are the same on a video of any size, and for drawings at every `\p`.

[`\pos(x,y,z)`](#position-with-depth) sets the same number.

*Example*

`{\z100\t(\z0\frx360)}a`

`{\z100\t(\z0\fry360)}a`

### Orthogonal projection

> Since r5.2.7b. On a [`\3d` card](#old-tags-on-a-card) it takes the depth out of the card's own turn.

`\ortho0` - default perspective projection

`\ortho1` - orthogonal projection

*Example*

`{\ortho1\frx45\fry45\t(\fry405\fry360)}ortho1`

`{\ortho0\frx45\fry45\t(\fry405\fry360)}ortho0`

![ortho_sample](https://user-images.githubusercontent.com/6381290/179325347-0c06f903-36d2-44e4-a4d1-d2f3f26b1d97.gif)

### Drawings in perspective: `\p2` and up

> *Changed in r5.3.1-vmod.1.*

A drawing is written in whole numbers, and `\p` says how many of them make a pixel: 1 at `\p1`, 2 at `\p2`, 4 at `\p3`, 8 at `\p4`, twice as many with every step. A larger number lets a drawing have finer curves. The picture stays the same: a square of 100 at `\p1` is a square of 800 at `\p4`.

With `\frx` and `\fry` it did not stay the same in earlier builds. How strong a perspective is depends on how far away the viewer is, and the filter divided that distance by the scale of the drawing too. A square at `\p4` was seen from 1/8 of the distance, so its near side came out far too large. From `\p6` on, every drawing was too small, turned or not, and so was every clip with such a number, as `\clip(6,...)`.

![The same square turned about its middle at p1 to p6. Above, r5.3.1-vmod: every one has another shape. Below, r5.3.1-vmod.1: all are the same](img/drawing-scale.png)

| A square 200 wide, turned by `\frx50` | `\p1` | `\p2` | `\p3` | `\p4` | `\p5` | `\p6` |
|---|---|---|---|---|---|---|
| its widest row up to r5.3.1-vmod | 264 | 392 | 690 | 498 | 248 | 124 |
| from r5.3.1-vmod.1 | 264 | 264 | 264 | 264 | 264 | 264 |

`\jitter` was divided as well, and in r5.3.1-vmod also `\rnd`. They move a drawing as far as letters now, at every `\p`.

#### Depth of a drawing on a card

On a [`\3d` card](#cards-and-the-camera-3d-camera), `\z` and the third value of `\pos` count in script pixels at every `\p`, as they do for letters. `\z800` puts a drawing 800 script pixels into the scene, whether it is written at `\p1` or at `\p4`.

Up to r5.3.1-vmod the depth was divided by the scale of the drawing: at `\p4`, `\z800` put it only 100 pixels away. The order of the cards went by the full 800 all the same. A drawing could so be painted behind a card that it stood in front of.

![Six squares with z800 at p1 to p6, on a floor with a line every 200 pixels. Above, r5.3.1-vmod: only the first one stands on the line at 800, the others are nearer and larger. Below, r5.3.1-vmod.1: all six stand on it](img/drawing-depth.png)

The floor has a line every 200 pixels, the one at 800 is orange. Every square has `\z800`.

A script that made up for this by a larger `\z` needs the plain depth from r5.3.1-vmod.1 on: divide it by 2 at `\p2`, by 4 at `\p3`, by 8 at `\p4`, and so on.

### Distortion

> Since r1. Works on [`\3d` cards](#old-tags-on-a-card) too.

`\distort(u1,v1,u2,v2,u3,v3)`

Distorts text by moving corner pins to specifed relative coordinates. Animatable by \t.

![](https://mirrors.vmoe.info/vsfiltermod/doc/img/5.jpg)

*Example*

```
{\distort(1,0,1.2,1,-0.2,1)}\distort(1,0,1.2,1,-0.2,1)
{\distort(1,-0.3,1,1.3,0,1)}\distort(1,-0.3,1,1.3,0,1)
{\distort(1,0,1.1,1,0.1,1)}\distort(1,0,1.1,1,0.1,1)
```

![](https://mirrors.vmoe.info/vsfiltermod/doc/img/ce9b31019906.png)

### Boundaries deforming

> Since r1. *Changed in r5.3.1-vmod:* works on [`\3d` cards](#old-tags-on-a-card) too. *Changed in r5.3.1-vmod.1:* 1 is [1/8 of a pixel](#what-rnd-counts-in) again. In r5.3.1-vmod it was a whole script pixel.

`\rnd<arg>`

`\rndx<arg>`

`\rndy<arg>`

`\rndz<arg>`

Moves border points on random number of pixels from (-arg,arg) interval in selected direction. Animatable by \t.

*Example*

```
{\r\rnd1}\rnd1{\r\rndx1}\rndx1{\r\rndy1}\rndy1{\r\rndz1}\rndz1
{\r\rnd3}\rnd3{\r\rndx3}\rndx3{\r\rndy3}\rndy3{\r\rndz3}\rndz3
{\r\rnd5}\rnd5{\r\rndx5}\rndx5{\r\rndy5}\rndy5{\r\rndz5}\rndz5
{\r\rnd10}\rnd10{\r\rndx10}\rndx10{\r\rndy10}\rndy10{\r\rndz10}\rndz10
{\r\rnd15}\rnd15{\r\rndx15}\rndx15{\r\rndy15}\rndy15{\r\rndz15}\rndz15
```

![](https://mirrors.vmoe.info/vsfiltermod/doc/img/9.jpg)

#### What `\rnd` counts in

The text above says pixels, but a 1 is **1/8 of a pixel of the video**: `\rnd8` moves a point by up to 1 pixel to either side. The filter keeps the points of an outline in 1/64 pixels, and the tag multiplies its number by 8, where 64 would make a pixel. It has been so since r1. Scripts with `\rnd` were made by eye with it, so it stays.

| Tag | Moves each point | By up to |
|---|---|---|
| `\rndx8` | to the left or right | 1 pixel |
| `\rndy8` | up or down | 1 pixel |
| `\rndz8` | towards the viewer or away | 1 pixel, as much as `\z0.8` |
| `\rnd8` | in all three directions | 1 pixel in each |

![The word Vmoe at \rnd0, 4, 8, 16 and 32, and at \rndx32, \rndy32 and \rndz32, on a video of the script's size](img/rnd-units.png)

`\rndz` shows less than the other two. A point that is nearer to the viewer or farther away moves along the line from `\org` to that point, and the farther from `\org`, the more: by up to 3 pixels with `\rndz80`, 100 pixels away from it. A line that is not turned has its `\org` where its `\pos` is.

- **The size of the video.** These are pixels of the video, so on a video twice as large as the script the letters are twice as large and just as rough in pixels, which looks half as rough. For an effect that keeps its size beside the letters, name [`LayoutResX` and `LayoutResY`](#the-size-a-script-was-made-for-layoutresx-layoutresy) in the header. A 1 is then 1/8 of one of their pixels.
- **Fractions** count in steps of 1/8: `\rnd0.5` is 1/16 of a pixel.
- **Drawings** are moved as far as letters, at every `\p`, and so are the words on a `\3d` card.
- **In a `\t`** the points don't glide outwards. Each jumps from one side to the other now and then as the number changes: about 7 times between `\rnd0` and `\rnd4`, twice between `\rnd4` and `\rnd20`, and not at all above that. The outline crackles at small values and gets calmer at larger ones.
- **Large values.** The random numbers end at 32767, and that is enough up to `\rnd20`. Above it the points go farther to the right and down than to the left and up, and from `\rnd41` on they go to the right and down only: `\rndx80` moves every point by 4.9 to 10 pixels to the right. A `\pos` that is a few pixels less brings the word back.

| Version | 1 is |
|---|---|
| r1 to r5.3.1 | 1/8 of a pixel of the video |
| r5.3.1-vmod | 1 script pixel: 8 times as far on a video of the script's size, with other random shapes |
| from r5.3.1-vmod.1 | 1/8 of a pixel of the video, or of `LayoutRes`, as in the branch `main` of Masaiki's VSFilterMod |

A script made with r5.3.1-vmod gets as rough as it was when each of its values is multiplied by 8: `\rnd1.5` becomes `\rnd12`. On a video of another size than the script it also needs `LayoutResX` and `LayoutResY` of the size of `PlayRes`. This holds up to `\rnd4` of r5.3.1-vmod. Larger values meet the end of the random numbers, as above: they come out rougher than they were, and farther to the right and down. Scripts made with an older version need no change.

### Seed for `\rnd`

`\rnds<seed>`

Another seed gives another shape. The number is hexadecimal. Since r1. The same seed and the same `\rnd` give the shape that Masaiki's VSFilterMod r5.3.1 gives. Only r5.3.1-vmod draws other shapes.

### The shadow of a very thin border

A line with a border throws the shadow of letter and border together. Without a border, the shadow is that of the letter alone. A border thinner than a sixteenth of a pixel of the video cannot be drawn, so it counts as no border.

```
{\bord4\shad5\t(0,1000,\bord0)}the border goes, the shadow stays
```

> *Changed in r5.3.1-vmod.1.* Such a thin border was not drawn, but the filter still waited for it to throw the shadow. The shadow was missing with `\bord0.05`, and in the last frames of a `\t(\bord0)` it went out and came back. The fix comes from Masaiki ([1837efae](https://github.com/Masaiki/VSFilterMod/commit/1837efae13e789c9bab901022ba8984508ef4d6b)).

### Blur in x or y alone

> Since r5.2.7b. *Changed in r5.3.1-vmod.1:* counts in pixels of the video again, or of [`LayoutRes`](#the-size-a-script-was-made-for-layoutresx-layoutresy) where the script names it, [as `\blur` does](#what-blur-counts-in). In r5.3.1-vmod it counted in script pixels with `ScaledBorderAndShadow: yes`.

`\xblur<arg>`

`\yblur<arg>`

Similar to \blur but only blurs in x or y direction. Animatable by \t.

The [wiki](https://github.com/computerfan/VSFilterMod/wiki/New-Tags) calls this *directional blur*. In After Effects that name means a blur along any angle, which is [`\dblur`](#flat-line-motion-blur) here.

*Example*

```
{\yblur20\bord0}\yblur20\bord0{\r\xblur20\bord0} \xblur20\bord0{\r\blur20\bord0} \blur20\bord0
{\yblur5\bord0}\yblur5\bord0{\r\xblur5\bord0} \xblur5\bord0{\r\blur5\bord0} \blur5\bord0
{\yblur2\bord0}\yblur2\bord0{\r\xblur2\bord0} \xblur2\bord0{\r\blur2\bord0} \blur2\bord0
```

![blur_sample](https://user-images.githubusercontent.com/6381290/179325320-a787db20-b13a-4137-8e53-96f71f83bf26.png)

### Flat line motion blur

> New in r5.3.1-vmod.1.

`\motionblur(angle[,phase])`, line, animates. `\dblur(angle,length)`, line, animates

A film camera's shutter stands open for a part of each frame, and what moves in that time is smeared along its way. Text drawn over a film is sharp in every frame. When it moves fast it seems to jump from place to place, and does not sit in the picture. `\motionblur` smears a line by its own motion. `\dblur` smears it in a direction you choose, also when it stands still, which editing programs call a directional blur.

Both work on a whole line, and of several on one line the last counts. They are for flat lines. For cards seen by a moving camera there is [`\shutter`](#motion-blur-shutter).

<!-- shot: anim=0:1.6 ms=40 -->
```ass
{\an5\fs58\bord0\1c&HE0B080&\move(200,50,760,50,200,600)\t(1000,1000,\alpha&HFF&)}no blur
{\an5\fs58\bord0\move(200,135,760,135,200,600)\motionblur(180)\t(1000,1000,\alpha&HFF&)}motionblur 180
{\an5\fs58\bord0\1c&H80D0FF&\move(200,220,760,220,200,600)\motionblur(360)\t(1000,1000,\alpha&HFF&)}motionblur 360
```
![Three lines cross the picture together: the first is sharp and jumps from place to place, the second is smeared along its way, the third twice as far](img/motionblur.webp)

Three lines cross the picture in 0.4 seconds, from 200 to 600 milliseconds. The first has no blur. The second has `\motionblur(180)`: it is smeared over half of the way that it goes in a frame. The third has 360 and is smeared over all of it, so each frame begins where the one before ended. Where they rest, all three are sharp.

**The angle** is the time that the shutter stands open: 360 is a whole frame, 180, the usual one, half of it, 0 is off, 720 the most. **The phase** says when it opens, in the same measure, from −720 to 720, counted from the frame's own time. Left out, it is minus half the angle, and the blur lies evenly about the line. With `\motionblur(180,-180)` it trails behind, with `\motionblur(180,0)` it runs ahead. After Effects has the same two settings, *Shutter Angle* and *Shutter Phase*.

Aegisub does not tell the filter the frame rate. Write it in the script's header, `VideoFPS: 23.976`, or the blur is that of 25 frames a second.

**What it follows:** `\move` and the other moves with their curves, `\jitter`, turning by `\frz`, and `\fscx` and `\fscy`. The line is smeared as one piece, so give all of its text the same turn and size. A line that turns very fast, or changes its direction while the shutter is open, is blurred nearly, not exactly, as many pictures laid over one another would be. Colour and opacity are those of the frame's own time. Tilting by `\frx` and `\fry`, and tags that move single words, give no blur.

**`\dblur(angle,length)`** smears to both sides alike. At angle 0 it goes sideways, at 45 down to the right, at 90 up and down. The length is the whole way, from 0 to 2000 script pixels.

<!-- shot: anim=0:2 ms=50 -->
```ass
{\an5\fs72\bord0\pos(250,135)\dblur(45,32)}dblur 45
{\an5\fs72\bord0\1c&H80D0FF&\pos(690,135)\dblur(0,160)\t(300,900,\dblur(0,0))\t(1500,2000,\dblur(0,160))}dblur 0
```
![The left word stays smeared from the upper left to the lower right. The right word is smeared sideways, comes together until it is sharp, and flies apart again](img/dblur.webp)

The left word stays smeared over 32 pixels, down to the right. The right one starts with 160 pixels sideways, comes together within 0.6 seconds, stands sharp and goes apart again: a way to let words in and out.

Straight blurs, sideways or up and down, of plain colours are exact. Other directions and richer fills are put together from up to 64 pictures of the line, and thin strokes can show gaps in a very long trail.

[The motion example](samples/motion/example.ass), 1920 × 1080 at 25 frames a second, shows angles, phases, directions and curved ways side by side.

Borders, shadows, `\$vc`, `\$noise`, `\$img` and the layers of [the script's own tags](made-tags.md) are smeared with the line. `\clip`, `\iclip` and [`\mask(name)`](#mattes-mask) lie on the finished picture and keep their edges. `\3d` cards are not changed by the two tags.

### Soft edges without steps

> *Changed in r5.3.1-vmod.1* for `\blur`, `\xblur`, `\yblur` and `\be`, and for the blur of `\dof` and `\shutter`. There is nothing to switch on.

A blurred edge goes from the line's colour to the video in small steps. They come from how finely the filter counts how much of a pixel the line covers. It looks at 8 × 8 points in each pixel, so it used to count in 64ths. A screen has 256 levels of brightness. A white glow on black therefore climbed four levels at a time.

With `\blur2` nobody sees that. In a wide, faint glow each step is several pixels wide, and the glow is surrounded by rings, as a hill is by the lines on a map. This is called *banding*, and it shows most where a wide, faint light lies on a dark picture.

Now the filter counts in 255ths and rounds a blur only once, when it is done. A faint glow changes by one level at a time, the finest step a picture with 8 bits has. The glow below had 32 levels, and has 123.

![A wide, pale glow twice, with the contrast raised so that its rim can be seen: before, about ten rings around it, each with a sharp edge; now, it fades out evenly, and a little further](img/soft-edges.png)

*Example*

`{\an5\pos(480,135)\bord0\blur60\1c&HFFE0C0&\p1}m 0 0 l 500 0 500 60 0 60`

**What changes in an old script**

| | |
|---|---|
| Letters without blur | nothing to see. Where two soft things meet, as the edge of a letter and the edge of a vector clip, a pixel may differ by a level or two of 255. The coverage of glass is no longer rounded down, which makes up to 5 levels |
| `\blur`, `\xblur`, `\yblur` | the same shape and the same reach, but about 3 levels of 255 brighter on average, 8 at most. The old blur rounded down twice, so glows came out a little too dark and lost their faintest rim |
| `\be` | the same brightness on average, without the steps. With few passes a pixel differs by a few levels, with `\be30` by up to 15. Every pass of `\be` has always taken a little light away. That is part of how it looks, so it still does |

**Speed.** A wide blur no longer costs more than a narrow one. The old one multiplied every pixel by every weight of the blur, and a wide blur has many. The new one keeps running sums, as programs that blur pictures commonly do, but adds up exactly the same weights, so the shape of the blur stays. A line of large letters at 1920 × 1080 takes a quarter less time with `\blur60`, and 40% less with `\be30`. Up to about `\blur10` there is little difference.

**If a glow still shows bands**

- One level of 255 can still be seen on a very dark, even picture. [`\dither1`](#fine-noise-instead-of-steps-dither) on the line breaks these last steps up.
- For a file, encode in 10 bits with dithering: [Burning a script into a video](install.md#burning-a-script-into-a-video).
- Many faint, half-transparent glows on one spot still add up in coarse steps, because each line is put into the 8-bit picture by itself. One line with a stronger glow is smoother, and faster to draw.
- Video compression makes bands of its own in dark, smooth areas. If the bands are in the encoded file but not in the player, give the encoder more bits for dark areas (in x264, `--aq-mode 3`).

Compositing programs treat this the same way. After Effects offers 8, 16 and 32 bits for a project, and glows are the usual reason to leave 8; Nuke always works in 32. The filter's picture stays at 8 bits, because that is what players and AviSynth's RGB32 take, but what goes into it is now worked out finer than that.

### Fine noise instead of steps: `\dither`

> New in r5.3.1-vmod.1.

`\dither<0|1>`, text, fixed

`\dither1` rounds the line's colours with a fine, even noise, so that soft edges, gradients and fades show no bands. `\dither0` ends it. `\dither` alone is `\dither1`. Without the tag a line is drawn as before.

![A dark glow and a dark gradient, each without and with the tag, with the contrast raised: without it there are rings and stripes, with it both are even](img/dither.png)

*Example*

```ass
{\an5\pos(480,70)\bord0\blur60\1c&H203450&\dither1\p1}m 0 0 l 500 0 500 60 0 60
{\an5\pos(480,200)\bord0\1vc(&H000000&,&H28121A&,&H000000&,&H28121A&)\dither1\p1}m 0 0 l 960 0 960 100 0 100
```

**Why there are bands at all.** A picture with 8 bits has 256 levels for each colour. A dark gradient from black to `&H28121A&` uses 40 of them for its strongest colour and 18 for its weakest. Across the width of the picture each level is a stripe of 24 to 53 pixels, and the eye is very good at seeing the edge between two even stripes.

**What dithering does.** Say a pixel ought to have the level 10.3. Rounded, it is 10, and so are all the pixels around it. With dithering, three pixels of ten become 11 and the others stay 10, in a fine pattern. The eye takes the mean, which is 10.3, and the edge is gone. The levels are the same 256 as before; only their mixture says what lies between them.

Everybody who puts smooth pictures into 8 bits does this. Photoshop's gradient tool has a box *Dither*, After Effects has *Ramp Scatter* on its Gradient Ramp, and madVR dithers all that it sends to the screen.

**What it works on**

| | |
|---|---|
| soft edges | `\blur`, `\xblur`, `\yblur`, `\be`, and the blur of `\dof` and `\shutter` |
| colours that change across the letters | gradients (`\$vc`, `\$va`), light on a card (`\lit`), and the [script's own tags](made-tags.md#smooth-edges-and-colours) that paint the letters |
| opacity | `\fad`, `\fade`, `\alpha` and `\$a`, over a smooth part of the video |
| nothing to do | what covers the video fully in one plain colour is exact already and stays as it is, to the bit |
| always dithered | `\bloom`, `\rays`, and most layers of the script's own tags. They need no `\dither` |

- **It stands still.** The pattern belongs to the screen and is the same in every frame, so it does not flicker, and an encoder need not store it again and again.
- **Each line has its own.** Lines above each other start the pattern at different pixels. With one pattern for all, the same pixels would be rounded up each time, and many faint glows on one spot would build up a grain.
- **An encoder may take it out again.** The noise is one level strong. An encode in 8 bits with a low bitrate smooths it away, and the bands come back. Encode in 10 bits, or give dark areas more bits (in x264, `--aq-mode 3`).
- **It needs RGB to work fully.** Players with madVR, Aegisub and [`blend_video=true`](install.md#burning-a-script-into-a-video) draw in RGB, and there no steps are left. Where the filter draws straight onto YUV video, it turns its finished drawing into 8-bit YUV, which rounds once more: about two thirds of the steps stay.
- **In a [`\group`](#layer-groups-group) it does less**, since the finished group is laid on the video in whole levels.
- **It costs little**: putting a blurred line on the picture takes about twice as long, which is a fraction of a millisecond.
- **Put it where you see bands**, on wide faint glows and dark gradients. On small text with a narrow blur there is nothing to see.

## Movement

### Moves without a twitch

> *Changed in r5.3.1-vmod.1* for `\move`, `\mover`, `\moves3`, `\moves4` and `\org`. There is nothing to switch on.

The filter puts a line down in steps of 1/8 of a pixel. For every frame it works out how far the line has come and drops what is less than 1/8. Computers calculate such places with a tiny error, so one that should be 14/8 may come out as 13.9999999/8, and then 13/8 is left.

In earlier builds this happened in single frames, and the line twitched:

- A line that a `\move` takes straight across went up by 1/8 of a pixel now and then, though its height never changes. With `\moves3` and `\moves4` it did so in about every sixth frame.
- A line that is turned about a fixed `\org` jumped by up to a third of a pixel, also while it stood still.
- A `\mover` dropped the rest twice, once for the middle of the circle and once for the way round it. Its steps were uneven, and it jumped by 1/8 of a pixel when it arrived. Once round from 0 to 360 degrees ended beside the place where it began.

Now the tiny error no longer counts, and the rest is dropped once. Lines with `\mover` lie up to 1/8 of a pixel beside where they were.

### Polar move

> Since r1. *Changed in r5:* the line stays at the right place after the movement ends.

`\mover(x1,y1,x2,y2,angle1,angle2,radius1,radius2[,t1,t2])`

It works like \move but now it's possible to use rounded, oval or spiral trajectories.

*Example*

`\mover(10,10,60,60,0,0,0,0)` — it's equivalent to \move(10,10,60,60).
   
`\mover(0,0,0,0,-90,0,150,150)` — moves relatively to upper left screen corner along an arc of a circle (-90,0) with radius 150 points.

<!-- shot: anim=0:3 w=470 h=200 -->
```ass
{\an5\mover(235,100,235,100,0,360,60,60,0,3000)\fs44\1c&H80D0FF&}mover
```
![A word that goes round in a circle](img/mover.webp)

Once round the point 235,100, at 60 pixels from it.

Other paths:

<!-- shot: cells=mover cols=3 anim=0:3 -->
```ass
{\an5\mover(160,75,160,75,0,720,5,60,0,3000)\fs30\1c&H80D0FF&}mover
{\an5\mover(160,35,160,35,180,360,70,70,0,3000)\fs30\1c&H80D0FF&}mover
{\an5\mover(50,75,270,75,0,720,25,25,0,3000)\fs30\1c&H80D0FF&}mover
```
![A word that moves in a spiral, along half a circle, and in loops from left to right](img/mover-values.webp)

Twice round while the radius grows from 5 to 60, a spiral; half a circle, from 180 to 360 degrees; and twice round a middle that moves from the left to the right itself.

### Spline-move

> Since r1. *Changed in r5.3.1-vmod.1:* a path whose first two points are the same is followed.

`\moves3(x1,x2,x2,y2,x3,y3[,t1,t2])`

`\moves4(x1,x2,x2,y2,x3,y3,x4,y4[,t1,t2])`
 
It moves subtitle by spline curve trajectory. Functions with three or four base points are available, they produce cubic or bicubic Bezier curve trajectory.

<!-- shot: anim=0:3 w=470 h=200 -->
```ass
{\an5\moves3(60,170,235,-60,410,170,0,3000)\fs44\1c&HFFC080&}moves3
```
![A word that moves along an arch](img/moves.webp)

From the first point to the third. The second pulls the path towards it and is not passed through.

When the second point is the same as the first, as in `\moves3(60,170,60,170,410,170)`, the line starts slowly and gets faster and faster. Earlier builds let it stand until the time was up and then put it at the last point.

### Shaking

> Since r1. *Changed in r5.3.1-vmod.1:* the offsets are in pixels of the video again, or of [`LayoutRes`](#what-be-fsvp-and-jitter-count-in), and take fractions. In r5.3.1-vmod they were in script pixels. *Changed in r5.3.1-vmod:* Without `period` the line shakes at every frame. A turned line that shakes is drawn the same wherever playing starts. On a `\camera` line it [shakes the camera](#old-tags-on-the-camera-ortho-jitter).

`\jitter(left,right,up,down,period[,seed])`

It performs subtitle position shaking. First four parameters adjust maximum offset in every direction, fifth parameter sets shaking period in milliseconds, sixth parameter sets the initial seed for random number generator so the form shaking will not change upon calls. Animatable by \t.

<!-- shot: anim=0:3 w=470 h=200 ms=60 -->
```ass
{\an5\pos(235,100)\jitter(12,12,6,6,60)\fs60}jitter
```
![A word that shakes](img/jitter.webp)

<!-- shot: cells=jitter cols=3 anim=0:3 ms=60 -->
```ass
{\an5\pos(160,75)\jitter(24,24,0,0,60)\fs50}jitter
{\an5\pos(160,75)\jitter(0,0,14,14,60)\fs50}jitter
{\an5\pos(160,75)\jitter(14,14,14,14,400)\fs50}jitter
```
![A word that shakes from side to side, up and down, and slowly](img/jitter-values.webp)

To the sides only, up and down only, and with a `period` of 400: a new place every 400 milliseconds.

### Moveable vector clip

> Since r1. *Changed in r5.3.1-vmod:* `t1` and `t2` are milliseconds at any video size.

`\movevc(x1,y1)`
 
`\movevc(x1,y1,x2,y2[,t1,t2])`

It moves vector clips (\clip, \iclip) independently to subtitles (unaffected by \move or \pos). Parameters are same to \move. Pixel precision.

*Example*

`{\pos(80,140)\movevc(0,-60,0,60)\clip(m 46 84 l 120 141 146 206 188 144 268 102 155 130)}Nya`

![](https://mirrors.vmoe.info/vsfiltermod/doc/img/14.gif)

#### Where a vector clip cuts

> *Changed in r5.3.1-vmod.1.*

`\clip` takes a box, `\clip(100,60,380,200)`, or a drawing, `\clip(m 100 60 l 380 60 380 200 100 200)`. The second is called a vector clip. These two name the same box and now show the same rows of the picture.

In earlier builds a vector clip lay one pixel of the video too high: the example showed the rows 59 to 198 in place of 60 to 199. It also left out the last row of every letter, which went unseen but for clips at the lower edge of the letters or the picture. Under `\movevc` the first column and the first row of the picture were missing as well, and a clip that moved straight down or straight across jumped to the side by a pixel now and then.

A clip that was placed by eye may now look one pixel low. Move its points, or give it `\movevc(0,-1)` where the video has the script's size.

### Moving origin

`\org(x1,y1,x2,y2[,t1,t2])`

Moves the point the line turns about, as `\move` moves the line. Since r1. *Changed in r5.3.1-vmod:* `t1` and `t2` are milliseconds at any video size. Before, they were taken far too long, so that the movement hardly began.

### Position with depth

> Since r5.3.1-vmod.

`\pos(x,y,z)`, line

`\pos` and `\z` in one: `\pos(100,60,250)` is `\pos(100,60)\z250`, [in the same unit](#z-coordinate).

| In the script | What happens |
|---|---|
| `\pos(100,60,250)\z0`, `\z0\pos(100,60,250)` | the later of the two sets the depth |
| `\z250\pos(100,60)` | the depth stays 250. A `\pos` with two values leaves it as it is |
| `\pos(100,60)\pos(100,60,250)` | the second `\pos` is passed over, its depth as well. The first one in a line counts, as in ASS |
| `\t(\pos(100,60,250))` | nothing. Use `\t(\z250)` |

For a move in depth, put `\z` in a `\t` beside the `\move`: `{\3d\move(100,100,500,300)\t(\z600)}` takes the card across and 600 pixels deeper at the same time.

### The edge of a sung syllable: `\kf`

> *Changed in r5.3.1-vmod.1.*

`\kf<time>` or `\K<time>`, the time in hundredths of a second

These are tags of ASS. While a syllable is sung, an edge goes over it from its start to its end. In front of the edge the letters have the colour of `\2c`, behind it that of `\1c`.

The edge starts at the first pixel of the letters and reaches the last one when the time is up, at one speed. In earlier builds the way also had the room beside the letters that a border and a blur need. The edge then began before the letters, moved too fast, and was through with them early. The wider the blur, the more so. This is a box 160 pixels wide, swept in two seconds:

| | after 0.5 s | after 1 s | after 1.5 s |
|---|---|---|---|
| from r5.3.1-vmod.1, with any border and blur | 26% sung | 51% | 76% |
| before, with `\bord4` | 27% | 54% | 80% |
| before, with `\blur8` | 22% | 59% | 96% |

A script whose times are right needs no change. Where times were set later by eye to make up for this, take that out again.

A second fault is gone with it: a syllable that a `\clip` or the left edge of the picture cut off could be drawn as sung from its first moment.

#### Before a syllable is sung

> *Changed in r5.3.1-vmod.1.*

Until its time comes, a syllable has the colour of `\2c` and nothing of that of `\1c`, with `\k`, `\kf` and `\ko`. In earlier builds the first column of a word could be in `\1c` already: a line one pixel wide in the wrong colour, seen best on letters that begin with an upright stroke, as `H` or `l`. It was there when the letter began in the left part of a pixel, so it came and went on words that move. The fix comes from Masaiki ([Masaiki/xy-VSFilter#82](https://github.com/Masaiki/xy-VSFilter/pull/82)).

![The word Hill before its time, white on blue, its left edge enlarged. In r5.3.1-vmod a red line stands at the left edge of the H, in r5.3.1-vmod.1 there is none](img/unsung.png)

```ass
{\k100}oh {\kf100\1c&H0000FF&\2c&HFFFFFF&}Hill
```

### The way a `\t` goes: `\~vmoe~curve`

> Since r5.3.1-vmod.

`\t(t1,t2,tags\~vmoe~curve(formula))`

This is *easing*: how fast a thing starts, goes and stops. A `\t` brings its values from the old ones to the new ones evenly. Its acceleration can only make it begin slowly or end slowly. With a curve, a formula says how far the values have come at each moment. So a `\t` can slow down at both ends, go a little too far and come back, swing like a spring, bounce, or go in steps.

<!-- shot: cells=~vmoe~curve cols=3 anim=0:3 h=110 ms=50 -->
```ass
{\an4\pos(24,55)\fs40\1c&H80D0FF&\t(300,2100,\fshp-150\~vmoe~curve(1-(1-p)^3))}curve
{\an4\pos(24,55)\fs40\1c&H80D0FF&\t(300,2100,\fshp-150\~vmoe~curve(p<0.5 ? 4*p^3 : 1-(2-2*p)^3/2))}curve
{\an4\pos(24,55)\fs40\1c&H80D0FF&\t(300,2100,\fshp-150\~vmoe~curve(1+2.7*(p-1)^3+1.7*(p-1)^2))}curve
{\an4\pos(24,55)\fs40\1c&H80D0FF&\t(300,2100,\fshp-150\~vmoe~curve(1-exp(-7*p)*cos(p*720)))}curve
{\an4\pos(24,55)\fs40\1c&H80D0FF&\t(300,2100,\fshp-150\~vmoe~curve(1-abs(cos(p*450))*(1-p)^2))}curve
{\an4\pos(24,55)\fs40\1c&H80D0FF&\t(300,2100,\fshp-150\~vmoe~curve(floor(p*5)/5))}curve
```
![Six words that go to the right, each in another way](img/curve.webp)

In each cell, `\fshp-150` takes the word 150 pixels to the right, from 0.3 to 2.1 seconds. Only the formulas differ: fast at first and then slower; slow, fast and slow again; a little too far and back; a spring; against the end and back; in five steps.

**The formula.** `p` says how much of the `\t`'s time is over: 0 at its start and before, 1 at its end and after. What the formula gives says how far the values are on their way: 0 is the old values, 1 the new ones, 0.5 halfway between them. So `p` alone is the even `\t`, and `p^2` is a `\t` with the acceleration 2.

| Name | Meaning |
|---|---|
| `p` | how much of the `\t`'s time is over, from 0 to 1 |
| `span` | the length of the `\t`, milliseconds |
| `t` `now` `dur` | the line's time, the script's time, the line's length, milliseconds |

The numbers and functions are those of the [formulas in a script's own tags](made-tags.md#vmoe-formula): `+ - * / ^`, comparisons, `a ? b : c`, `sin`, `cos`, `exp`, `abs`, `floor`, `clamp`, `mix`, `smoothstep`, `noise`, `rand` and the others. Angles are degrees. A curve is at no place, so `x`, `y`, the letters and the video are not there.

- **Beyond the ends.** The formula may give less than 0 or more than 1, from −100 to 100. The values then go beyond the old or the new ones, which is what a spring does. A colour or an alpha stops at the ends of its range, and every tag keeps its values within their limits.
- **There and back.** After the end of the `\t` the values stay where the formula ends, at `p` = 1. If it ends at 0, they are the old ones again: `\t(0,400,\1c&HFFFFFF&\~vmoe~curve(sin(p*180)))` flashes white once.
- **Several formulas** are parted by `;`, and one of them sets `out`: `\~vmoe~curve(q = 1 - p; out = 1 - q * q * q)`.
- One curve works on all tags of its `\t` and takes the place of the acceleration. Of two curves, the last counts. Outside a `\t` a curve works on the [move or fade it stands behind](#a-curve-for-a-move-or-a-fade), and does nothing anywhere else.
- A formula has at most 2000 characters, of ASCII. One with a mistake is passed over, and the `\t` goes by its acceleration. [DebugView](https://learn.microsoft.com/sysinternals/downloads/debugview) shows the reason.
- In a template line of Aegisub's karaoke templater, `!` begins code. Write `p < 1` there and not `p != 1`, or give the curve a name.

**Write the curve as the last tag of its `\t`.** VSFilter and libass take the first `)` for the end of a `\t`, and pass over what they don't know. With the curve last, they bring the tags before it to their values evenly, or by the acceleration if the `\t` has one as well: `\t(0,600,0.5,\fscx120\~vmoe~curve(1-(1-p)^2))`. Tags that stand after the curve they would set at once. There is no short form `\curve`, because they would read it as `\c`.

A curve that many lines use can have a name and values of its own: see [Curves](made-tags.md#curves).

#### Ready-made curves

The ways that are wanted most often are there as functions, so that a line need not spell them out:

| Function | The way it goes | Left out |
|---|---|---|
| `ease(p, power)` | slow at both ends. A greater power: more so | power 2 |
| `easein(p, power)` `easeout(p, power)` | slow at the start; slow at the end | power 2 |
| `back(p, pull)` | too far and back. A pull of 1.7 goes a tenth too far, one of 3 a quarter | pull 1.7 |
| `spring(p, swings, damp)` | too far, back, and to rest, as a spring. More damping: it comes to rest sooner | 2 swings, damping 5 |
| `bounce(p, times)` | falls, and bounces that many times, each bounce a quarter as high as the one before | 3 times |
| `steps(p, count)` | in that many steps | |
| `cubicbezier(p, x1, y1, x2, y2)` | the curve with two handles that CSS calls `cubic-bezier` and After Effects shows as the graph of a keyframe | |

<!-- shot: anim=0:3 ms=50 h=300 -->
```ass
{\an4\fs32\bord2\move(30,24,520,24,300,2200)}even
{\an4\fs32\bord2\move(30,66,520,66,300,2200)\~vmoe~curve(ease(p, 3))\1c&H80D0FF&}ease(p, 3)
{\an4\fs32\bord2\move(30,108,520,108,300,2200)\~vmoe~curve(back(p))\1c&HE0B080&}back(p)
{\an4\fs32\bord2\move(30,150,520,150,300,2200)\~vmoe~curve(spring(p, 3))\1c&H90E090&}spring(p, 3)
{\an4\fs32\bord2\move(30,192,520,192,300,2200)\~vmoe~curve(bounce(p))\1c&HB0A0FF&}bounce(p)
{\an4\fs32\bord2\move(30,234,520,234,300,2200)\~vmoe~curve(steps(p, 5))\1c&HC0C0C0&}steps(p, 5)
{\an4\fs32\bord2\move(30,276,520,276,300,2200)\~vmoe~curve(cubicbezier(p, 0.9, 0, 0.1, 1))\1c&H60C0C0&}cubicbezier(p, 0.9, 0, 0.1, 1)
```
![Seven words go from left to right in the same time: one evenly, one slow at both ends, one a little too far and back, one swinging to rest, one bouncing off its end, one in five steps, one slow, quick and slow](img/readycurves.webp)

Seven words make the same `\move` in the same time, each by another way: the first without a curve, the others by the function their name says.

They go wherever a curve goes, in a `\t` and behind a fade too:

```ass
{\an5\pos(480,135)\fscx30\fscy30\t(0,1500,\fscx100\fscy100\~vmoe~curve(spring(p, 3)))}spring
{\an5\move(480,40,480,220,0,1500)\~vmoe~curve(bounce(p))}dropped
```

And two for a [way through places](#a-curve-that-gives-the-place), which take numbers and give the one that belongs to `p`:

| Function | The way it goes |
|---|---|
| `bezier(p, a, b, c, …)` | from `a` to the last value, pulled towards those between, which it does not touch. Three values are the way of `\moves3`, four the way of `\moves4` |
| `spline(p, a, b, c, …)` | through all the values in turn, smoothly, each after the same time |

<!-- shot: anim=0:3 ms=50 -->
```ass
{\an5\fs30\bord2\1c&H707070&\pos(100,220)}1
{\an5\fs30\bord2\1c&H707070&\pos(330,50)}2
{\an5\fs30\bord2\1c&H707070&\pos(600,225)}3
{\an5\fs30\bord2\1c&H707070&\pos(860,70)}4
{\an5\fs36\move(100,220,860,70,200,2600)\~vmoe~curve(x = bezier(p, 100, 330, 600, 860); y = bezier(p, 220, 50, 225, 70))\1c&HE0B080&}bezier
{\an5\fs36\move(100,220,860,70,200,2600)\~vmoe~curve(x = spline(p, 100, 330, 600, 860); y = spline(p, 220, 50, 225, 70))\1c&H80D0FF&}spline
```
![Two words go from place 1 to place 4 by the same four numbers: the one by spline passes through places 2 and 3, the one by bezier is only pulled towards them and takes a flatter way](img/bezierspline.webp)

Both words get the same four places. `spline` goes through each of them; `bezier` starts at the first, ends at the last, and is only pulled towards the two between.

```ass
{\an5\move(120,200,840,200)\~vmoe~curve(e = ease(p, 3); x = mix(x1, x2, e); y = y1 - 120 * sin(e * 180))}over the hill, slow at both ends
```

- They are functions like `sin`, for any formula: `back(p) * 0.5`, `ease(bx / w)` in a fill of the script's own.
- For the ways of going, `p` is held between 0 and 1. They end with their swing or bounce. To begin with it, turn them round: `1 - spring(1 - p)`.
- `bezier` and `spline` take from 2 to 8 values. A `p` beyond 0 and 1 goes on along the curve.
- Each is worked out as the same few operations a formula would spell out, so a ready-made curve costs no more than a written one, and less where it is used twice.

#### A curve for a move or a fade

`\move(x1,y1,x2,y2[,t1,t2])\~vmoe~curve(formula)`

`\fad(t1,t2)\~vmoe~curve(formula)`

`\move` and `\fad` go evenly. A curve that stands right behind one of them, as the next tag in the same `{}`, says how it goes instead. It works behind every tag that goes from one place or value to another by itself:

| Behind | `out` 0 | `out` 1 |
|---|---|---|
| `\move`, [`\mover`](#polar-move), [`\moves3`, `\moves4`](#spline-move) | the first place | the last place |
| `\org(x1,y1,x2,y2)`, `\movevc(x1,y1,x2,y2)` | the first place | the second |
| `\fad`, `\fade` | where a part begins | where it ends |

<!-- shot: anim=0:3 ms=50 -->
```ass
{\an5\fs44\move(190,50,770,50,300,1800)\~vmoe~curve(1+2.7*(p-1)^3+1.7*(p-1)^2)}a little too far
{\an5\fs44\pos(480,135)\fade(255,0,255,0,1200,1800,3000)\~vmoe~curve(p^3)\1c&H80D0FF&}late
{\3d\an5\fs44\move(190,220,770,220,300,1800)\~vmoe~curve(1-(1-p)^3)\t(300,1800,\z600\~vmoe~curve(1-(1-p)^3))\1c&HE0B080&}across and deeper
```
![Three words: the first goes right, a little beyond its place and back; the second stays faint for most of its fade-in and goes out quickly at first; the third goes right and away, quick at first and slower at the end](img/curvemove.webp)

The first line goes a little beyond its last place and comes back. The second has a fade-in and a fade-out of 1.2 seconds each, and stays faint for most of both. The third gives its move and its `\t` the same formula, so the card goes across and into the depth along a straight line.

- **`p`** is 0 at `t1` and before, and 1 at `t2` and after. Without times it runs over the whole line. `span` is the length in milliseconds. The rest is as [in a `\t`](#the-way-a-t-goes-vmoecurve): the same names and functions, the same limits, and a formula with a mistake is passed over, so that the tag goes evenly.
- **Beyond the ends** the line goes on the same way: along the straight line of `\move`, the arc of `\mover`, the curve of `\moves3` and `\moves4`. Before `t1` it stands where the formula puts it at `p` = 0, and after `t2` where it puts it at `p` = 1. So `\~vmoe~curve(sin(p*180))` goes there and comes back.
- **A fade has two parts,** in and out, and each has a `p` of its own. `part` is 1 in the first and 2 in the second, for a formula that wants to tell them apart: `\~vmoe~curve(part == 1 ? 1-(1-p)^2 : p^2)`. The fade-out starts from where the fade-in has left the line. An alpha stops at the ends of its range.
- **One curve for one tag.** A line with `\move` and `\fad` can give each its own. A `\move` that does not count, because the line has one already, takes its curve with it.
- **A named curve** goes there in the same way: `\move(120,135,840,135)\~my~spring(3)`.
- **Other renderers** pass over the curve and go evenly. It cannot stand inside the brackets of `\move`: they would then drop the whole `\move`.

#### A curve that gives the place

`\move(x1,y1,x2,y2[,t1,t2])\~vmoe~curve(x = formula; y = formula)`

With `out`, a curve says how far the line is on a way that the tag has laid down: a straight line, an arc, a spline. A curve can also lay down the way itself. Behind a move it may set **`x`** and **`y`**, the line's place in script pixels, and on a [card](#cards-and-the-camera-3d-camera) **`z`**, how deep the card is. So the way can be any that a formula can say, and the ways of [`\mover`](#polar-move), [`\moves3` and `\moves4`](#spline-move) are three of them.

| Name | Meaning |
|---|---|
| `x` `y` | the line's place. At the start they are where the tag has the line at `p`, going evenly |
| `z` | a card's depth, as [`\z`](#z-coordinate) counts it. At the start it is the depth the card has |
| `x1` `y1` `x2` `y2` | the tag's first place and its last |

What the formula does not set stays as it starts. `y = y - 120 * sin(p * 180)` leaves `x` alone: the line goes across evenly, and on its way it is lifted over a hill.

<!-- shot: anim=0:3 ms=50 -->
```ass
{\an5\fs40\move(110,225,850,225,0,2600)\~vmoe~curve(y = y - 170 * sin(p * 180))}over the hill
{\an5\fs40\move(480,120,480,120,0,3000)\~vmoe~curve(x = x + 330 * cos(p * 360); y = y + 75 * sin(p * 360))\1c&H80D0FF&}round
{\an5\fs40\move(90,30,870,240,0,2600)\~vmoe~curve(e = 1 - (1 - p)^2; x = mix(x1, x2, e); y = y2 - (y2 - y1) * abs(cos(e * 450)) * (1 - e))\1c&HE0B080&}bounce
```
![Three words on ways of their own: one goes across over a hill, one goes round an ellipse, one falls and bounces to the right, each bounce lower](img/curveplace.webp)

- The first line's formula sets `y` alone, so it goes across evenly while it is lifted and let down again.
- The second line has a `\move` from a place to the same place. That is a `\pos` which a formula moves: here once round an ellipse.
- The third falls from `y1` and bounces on the height of `y2`, each time less high. `e` is a name of the formula's own: a time that slows down, which `x` and `y` both go by.

On a card the formula has the depth too:

<!-- shot: anim=0:3 ms=50 layer=0 -->
```ass
{\3d\an5\pos(480,135)\fs80\1c&H80D0FF&}middle
{\3d\3dsbas1\an5\fs46\bord3\move(480,135,480,135,0,3000)\~vmoe~curve(x = x + 340 * cos(p * 360); z = 340 * sin(p * 360))}orbit
```
![A small word goes round a large one: to the right in front of it, larger, and back to the left behind it, smaller and hidden while it passes](img/curveorbit.webp)

`x` takes the card right and left while `z` takes it behind and in front of its place, so it goes round a circle that lies flat in the scene: smaller at the back, where the word in the middle hides it, and larger at the front. With `\3dsbas1` its border follows. (Both lines are in one layer: there the card further away is drawn first.)

And the rest:

- **`\moves3` is one of these.** A spline pulls the straight way towards its middle point, most at half time. `\moves3(100,220,480,-60,860,220)` goes the same way as

  `\move(100,220,860,220)\~vmoe~curve(k = 2 * p * (1 - p); x = x + k * (480 - (x1 + x2) / 2); y = y + k * (-60 - (y1 + y2) / 2))`

  Written as a curve, the pull can be anything, and a script can give it a name: see [Curves](made-tags.md#curves).
- **A curve that sets a place does not use `out`.** To go a way of your own and slow down on it, work the slower time out under a name of your own, as `e` above.
- **Behind the other moves** `x` and `y` start on their way: the arc of `\mover`, the spline of `\moves3` and `\moves4`. `y = y + 12 * sin(p * 1800)` makes any of them wavy. Behind `\org(x1,y1,x2,y2)` the place is the origin's, and behind `\movevc` the clip's.
- **Depth** counts on a card's `\move`, `\mover`, `\moves3` and `\moves4`. The whole card goes deeper by what the formula adds to `z`, and with [`\3dsbas1`](#sizes-in-the-scene-3dsbas) its border follows.
- **Before `t1`** the line stands where the formula puts it at `p` = 0, and after `t2` where it puts it at `p` = 1. These need not be the tag's own two places.
- **In a `\t` and behind a fade** nothing has a place. There `out` counts as ever, and a curve that sets none goes evenly.

## Fills: gradients, images and patterns

### Gradients

> Since r1. `$` is 1 to 4, as for `\$c`. *Changed in r5:* `\r` also resets the gradient. *Changed in r5.2.7b:* the part of a border under the letters is not drawn when `\3va` is used. *Changed in r5.3.1-vmod:* a plain colour beside a gradient, or after it, is drawn as written, which older builds did not do ([what changed](#a-plain-colour-beside-a-gradient)); each corner can name its light, [`@n`](#brighter-than-white-hdr).

`\$vc(left-top-color,right-top-color,left-bottom-color,right-bottom-color)`

`\$va(left-top-transparency,right-top-transparency,left-bottom-transparency,right-bottom-transparency)`

Creates gradients by using anchor colors or opacity levels. May be slow. Animatable by \t.

![](https://mirrors.vmoe.info/vsfiltermod/doc/img/6e0b6374e7f9.png)

*Example*

```
{\1vc(&H00FFFF&,&HFFFF00&,&HFF00FF&,&H000000&)}\1vc(&H00FFFF&,&HFFFF00&,&HFF00FF&,&H000000&)
{\1vc(&H00FFFF&,&H000000&,&H00FFFF&,&H000000&)}\1vc(&H00FFFF&,&H000000&,&H00FFFF&,&H000000&)
{\1vc(&HFFFFFF&,&HFFFFFF&,&H000000&,&H000000&)}\1vc(&HFFFFFF&,&HFFFFFF&,&H000000&,&H000000&)
{\1vc(&H0000FF&,&H000000&,&H000000&,&H0000FF&)}\1vc(&H0000FF&,&H000000&,&H000000&,&H0000FF&)
{\3va(&HFF&,&HFF&,&H00&,&H00&)}\3va(&HFF&,&HFF&,&H00&,&H00&)
{\3va(&HFF&,&H00&,&HFF&,&H00&)}\3va(&HFF&,&H00&,&HFF&,&H00&)
```

![](https://mirrors.vmoe.info/vsfiltermod/doc/img/fff25b6247fd.png)

#### A plain colour beside a gradient

> Changed in r5.3.1-vmod. Builds up to r5.2.7b draw the lines of this part differently. The table says how, and the end of the part says how to write a script that looks the same in both.

The letters of a line have two fills: the colour of `\1c`, and the colour of `\2c`, which karaoke shows until a syllable is sung. `\1vc` puts a gradient in the place of the first, `\2vc` in the place of the second, and a later `\1c` or `\2c` puts a plain colour back. So one of the two can be a gradient while the other is plain. It is the same when one of them is an image (`\1img`) or a pattern (`\1noise`).

Builds up to r5.2.7b had two faults here. Both are as old as the tags: they are in the source of 2016.

- **The plain one of the two fills was not drawn.** It seldom showed, because `\1vc` and `\2vc` quietly made both fills gradients (up to r5.3.1-vmod), the other one a gradient of its one colour. It showed when a plain colour came *after* the gradient, and beside an image or a pattern, which do no such thing.
- **A colour reached by `\t` on a gradient had its red and blue changed over.** `\t(\1c&H2040FF&)` on a fill with a gradient moves the four corners to that colour. They went to `&HFF4020&` instead, blue for red.

| In the script | Up to r5.2.7b | From r5.3.1-vmod |
|---|---|---|
| `\1c` or `\c` after `\1vc` | no letters at all | the gradient ends and the letters have the plain colour, as a border always had with `\3c` after `\3vc` |
| `\2c` after `\1vc` in a karaoke line | the letters still to come are missing | all are there: those sung in the gradient, those to come in the plain colour |
| `\1c` after `\2vc` in a karaoke line | the letters sung are missing | all are there |
| `\1img` or `\1noise` in a karaoke line (and `\2img`, `\2noise`) | the letters of the other fill, the plain one, are missing | all are there |
| `\t(\1c…)` on a fill with a gradient; `\c`, `\2c`, `\3c` and `\4c` alike | the corners go to the colour with red and blue changed over | the corners go to the colour |

Missing, more exactly: the plain fill was drawn as solid as it should have been see-through. At `\1a&H00&`, which is the usual, that is not at all; a fill made half see-through came out half see-through, with its red and blue changed over.

*Example*

Each line as a build up to r5.2.7b draws it, on the left, and as it is drawn now. The karaoke line is half sung.

```
{\1vc(&H00FFFF&,&HFFFF00&,&HFF00FF&,&H40FF40&)\1c&H60C0FF&}Nya
{\1vc(&H00FFFF&,&HFFFF00&,&HFF00FF&,&H40FF40&)\2c&H909090&\kf300}Nya
{\1vc(&H00FFFF&,&HFFFF00&,&HFF00FF&,&H40FF40&)\t(0,1000,\1c&H2040FF&)}Nya
```

![Three lines, each drawn twice. A plain colour after a gradient: no letters before, orange letters now. A karaoke line: the grey letters to come are missing before and there now. A colour reached by \t: blue before, red now](img/grad-plain.png)

**A script for both.** Nothing has to change in a script that already looked right: every line an older build drew correctly is drawn the same now. A line that uses what the table lists can be written so that older builds draw it too:

| In place of | Write | Why it works in older builds |
|---|---|---|
| `\1vc(…)\1c&H60C0FF&` | `\1vc(…)\1vc(&H60C0FF&,&H60C0FF&,&H60C0FF&,&H60C0FF&)` | the fill stays a gradient, of one colour |
| `\1vc(…)\2c&H909090&` | `\2c&H909090&\1vc(…)` | `\1vc` then makes the other fill a gradient of the colour it has |
| `\1noise(…)` or `\1img(…)` with karaoke | `\2vc(&H909090&,&H909090&,&H909090&,&H909090&)` before it | neither fill is plain |
| `\t(\1c&H2040FF&)` on a gradient | `\t(\1vc(&H2040FF&,&H2040FF&,&H2040FF&,&H2040FF&))` | the corners are named, and `\1vc` reads them the right way round |

#### A gradient to the level

> *Changed in r5.3.1-vmod.1.*

A gradient whose four corners are the same is that colour, to the last of the 255 levels: `\1vc` with four times `&H4080C0&` looks as `\1c&H4080C0&`, at any opacity. Earlier builds drew it up to a level or two darker, so a line that went from a gradient of one colour to the plain colour changed a little at that moment.

`\1vc` and `\2vc`, `\1va` and `\2va` each change their own fill now, and leave the other one alone. In earlier builds a gradient on one of the two made the other one a gradient as well, and that one forgot what had been done to it:

| In the script | Before | From r5.3.1-vmod.1 |
|---|---|---|
| `\1img(sky.png)\2vc(…)` | the image was gone, and the letters had the plain colour | the image stays |
| `\t(0,500,\1c&HFF0000&)\2vc(…)` | the letters kept the colour from before the `\t` | they go to blue |
| `\t(0,500,\1a&H80&)\2vc(…)` | the letters stayed opaque | they get see-through |
| `\t(0,500,\1c&HFF0000&)\t(500,1500,\1vc(…))` | the gradient began at the colour from before the first `\t` | it begins at blue |

For the old look, write the image or the `\t` out of the line.

See-through gradients inside a border, and gradients under a blur, changed in the same way as images did: see [there](#see-through-parts-inside-a-border).

> The changes come from Masaiki ([3189c701](https://github.com/Masaiki/VSFilterMod/commit/3189c7012c256ee77c58aa38b23beb79b96e5300)).

### Images instead of color fills

> Since r1. *Changed in r5:* absolute paths and file names in any language. *Changed in r5.3.1-vmod:* [turns and scales](#turning-and-scaling-an-image), counts in script pixels, looks beside the script first, and opens no files on a network (`\\server\...`). *Changed in r5.3.1-vmod.1:* the image stays in place on a word that moves up or down, and has [the opacity of its fill](#the-opacity-of-an-image). Inside a border its [see-through parts show the video](#see-through-parts-inside-a-border), it lies [where the blur begins](#an-image-under-a-blur), and [a `\t` can bring another image](#an-image-inside-a-t).

`\$img(path_to_png_file[,xoffset,yoffset])`

Replaces color fill with repeated image pattern. Parameters are slashed (/) path to image and optional fill's base offset. Path may be relative to current subtitle file location. First VSFilterMod loads attached images and if fails trys to find them localy. VSFilterMod supports only 24 or 32 bit truecolor pngs with or without transparency channel. Offset is animatable by \t. Note that \be and \blur tag will not blur image but only mask which is used to place fill.

*Example*
 
![](https://mirrors.vmoe.info/vsfiltermod/doc/img/13.jpg)
 
![](https://mirrors.vmoe.info/vsfiltermod/doc/img/12.png)
and`{\3vc(&HFF00FF&,&HFFFF00&,&H00FFFF&,&HFFFFFF&)\1img(Z:/subs/as.png,0,0)\pos(300,250)\bord10\p1}m -150 0 b -150 -80 -80 -150 0 -150 80 -150 150 -80 150 -1 150 80 80 150 4 150 -80 150 -150 80 -150 0{\p0}`

#### The opacity of an image

> *Changed in r5.3.1-vmod.1.*

An image is as see-through as the fill whose place it takes: `\1a` and `\alpha` count for `\1img`, and so does the opacity that the style gives that colour. It does not matter where in the line they stand. The image's own transparency is multiplied by it.

Earlier builds let only an `\1a` or `\alpha` *behind* the image count:

| In the script | Before | From r5.3.1-vmod.1 |
|---|---|---|
| `\1img(...)\1a&H80&` | half see-through | half see-through |
| `\1a&H80&\1img(...)` | opaque | half see-through |
| `\1img(...)` in a style with the primary colour `&H80FFFFFF` | opaque | half see-through |
| `\4img(...)` in a style with the shadow colour `&H80000000` | opaque | half see-through |

To keep an image opaque in such a line, write the opacity behind it: `\1img(...)\1a&H00&`.

#### See-through parts inside a border

> *Changed in r5.3.1-vmod.1.*

A letter hides the part of its border that lies under it, as far as the letter is opaque. An image now counts here as `\1a` does: where it is see-through, you see the video through the letter. Earlier builds took every image for opaque, hid nothing, and the border's colour filled the letter where the image let it through.

| In the script | Before, inside the letter | From r5.3.1-vmod.1 |
|---|---|---|
| an image without a see-through pixel | the image | the image |
| see-through stripes, `\bord6\3c&H0000FF&` | red | the video |
| an image at half strength, `\bord6\3c&H0000FF&` | half image, half red | half image, half video, as a plain colour at `\1a&H80&` |

The same holds for a gradient with `\1va`, and for the shadow under such a letter. A gradient that is opaque in all four corners, `\1va(&H00&,&H00&,&H00&,&H00&)`, is drawn as a plain opaque letter. In earlier builds every `\1va` cut the border away under the letter, and a faint seam was left between the two.

*Example*

`{\bord6\3c&H0000FF&\1img(stripes.png)}Stripes`

To have the border's colour behind the image again, put the line there twice: below, on a lower layer, with `\1c` in the colour of the border, and above it the one with the image and `\bord0`.

#### An image under a blur

> *Changed in r5.3.1-vmod.1.*

A blur needs room around the letter, and images and gradients are laid over the letter with that room, from its lower left corner on. That room is now as wide as the blur reaches. Earlier builds kept twice as much, so a blurred letter showed another part of its image.

| | Room, in pixels of the video | Before |
|---|---|---|
| `\blur1` | 1 | 4 |
| `\blur2` | 3 | 7 |
| `\blur4` | 6 | 13 |
| `\blur8` | 12 | 25 |

The image starts that far to the left of the letter, and below it. A gradient has its corner colours at the rim of the room: with a gradient from black to white at `\blur4`, a box 200 pixels wide has 21 and 229 at 12 pixels inside its left and right edges, and no longer 27 and 223.

Two other things go by the same room. A layer of [the script's own tags](made-tags.md) goes round it, so at `\blur8` it ends 13 pixels sooner on each side, with a `reach` or without. And the band of a [`\sweep`](lettering.md) crosses a blurred letter a few pixels beside where it did.

An image placed by eye on a blurred letter now lies a little farther right and higher. To bring it back, add the difference to both offsets: at `\blur4`, `\1img(file,7,7)` in place of `\1img(file)`.

The number is not the same for every blur because the room is counted in whole pixels: it is half of three times the blur, with the rest cut off.

#### An image inside a `\t`

> *Changed in r5.3.1-vmod.1.*

A `\t` moves the offsets of an image, `\1img(sky.png,0,0)\t(0,2000,\1img(sky.png,200,0))`. Two things are new:

- **Another image.** The image that is named in the `\t` takes the place of the one before when the `\t` starts, at once and without a crossfade. Earlier builds passed over the name: with `\1img(day.png)\t(1000,1000,\1img(night.png))` it stayed day, and a line that had an image only inside a `\t` never got one.
- **Offsets that are left out** are 0,0 in a `\t`, as they are everywhere else. The image moves there evenly. Earlier builds left it where it was.

So write the offsets with every name, `\1img(file,x,y)`, and in a `\t` name the image that you want to see. An image that is not found changes nothing.

#### Before a `\t` begins

> *Changed in r5.3.1-vmod.1.*

A `\t` changes nothing before its start. Two cases did not keep to that:

- **A gradient over an image or a pattern.** In `\1img(sky.png)\t(1000,2000,\1vc(…))` the image was gone from the first frame of the line on, a second too early, and so was a `\$noise`. With `\$va` in the `\t` it was the same. Now the image stays until the `\t` begins. There it makes way for the gradient, at once and without a crossfade.
- **Another seed of `\jitter`.** In `\jitter(5,5,5,5,40,11)\t(1000,2000,\jitter(5,5,5,5,40,19))` the line shook by the second seed from its first frame on. Now it does from the start of the `\t` on.

![A box with a striped image and \t(1000,2000,\1vc), at 0.5 s and at 2 s. At 0.5 s the box is plain white in r5.3.1-vmod, and shows the image in r5.3.1-vmod.1. At 2 s both show the gradient](img/t-waits.png)

The fix comes from Masaiki ([Masaiki/xy-VSFilter#82](https://github.com/Masaiki/xy-VSFilter/pull/82)). For the old look, write the gradient or the seed outside the `\t`.

#### Where an image begins again

> *Changed in r5.3.1-vmod.1.*

An image smaller than its letter is repeated. On a letter that stands between two pixels, r5.3.1-vmod mixed the last column of the image with the first one wherever the image begins again, and at the left edge of the letter too. An image whose two sides don't fit had a thin line there. Now the first column stands there alone, as before r5.3.1-vmod, and the same holds for its rows.

> What is said in these four parts comes from Masaiki ([371d455c](https://github.com/Masaiki/VSFilterMod/commit/371d455ca121a908edf581527c5c1bea013eb766), [3189c701](https://github.com/Masaiki/VSFilterMod/commit/3189c7012c256ee77c58aa38b23beb79b96e5300), [35318367](https://github.com/Masaiki/VSFilterMod/commit/3531836702509cef43abf1c44c290fc0122148a6)).

### Turning and scaling an image

> Since r5.3.1-vmod.

`\$img(file[,x,y[,angle[,xscale[,yscale]]]])`, text

| Value | Default | Meaning |
|---|---|---|
| x, y | 0, 0 | moves the image left and down, in whole pixels |
| angle | 0 | turns it counter-clockwise |
| xscale, yscale | 100 | size in percent; `yscale` is the same as `xscale` if left out |

At 100 percent, one pixel of the image is one script pixel.

### Moving pattern: `\$noise`

> Since r5.3.1-vmod. *Changed in r5.3.1-vmod.1:* a pattern can be [printed on the letters](#a-pattern-on-the-letters-screen-2), and it no longer shakes on a word that grows, turns or moves.

`\$noise(scale,speed,octaves,seed,warp,contrast,screen,type,angle,stretch,offset)`, text

Fills with a pattern that moves by itself. `$` is [1 to 4](#reading-this-page), as for `\$c`. Give as many values as you need from the left, and 2 to 8 colours `&HBBGGRR&` or `&HAABBGGRR&` anywhere among them: a colour is told from a number by its `&H`, so it needs no place of its own. Without colours it runs from black to white.

The pattern is the soft random noise that computer graphics uses for clouds, smoke and marble (Ken Perlin's noise). `scale` is the size of its patches. `octaves` lays that many patterns over each other, each about twice as fine and half as strong as the one before, which is what makes it look like clouds. The colours are spread over it from its darkest to its lightest places. A script's own tags can use the same pattern as [`noise(...)`](made-tags.md#reading-the-formulas).

| Value | Default | Meaning |
|---|---|---|
| scale | 48 | size of the pattern; for a band, its width |
| speed | 0.5 | how fast it changes (*fixed*) |
| octaves | 3 | 1 to 6, more gives finer detail (*fixed*) |
| seed | 0 | another number gives another pattern (*fixed*) |
| warp | 0 | how much the pattern is bent; 1 looks like marble |
| contrast | 1 | |
| screen | 0 | 0: every word has its own pattern, laid out from its middle; 1: one pattern over the whole picture; 2: every word has its own, [printed on the letters](#a-pattern-on-the-letters-screen-2) (*fixed*) |
| type | 0 | 0 clouds, 1 veins, 2 one band of light (*fixed*) |
| angle | 0 | turns the pattern |
| stretch | 100 | percent, longer in one direction |
| offset | 0 | moves the pattern |

<!-- shot: anim=0:4 -->
```ass
{\an5\pos(180,135)\1noise(60,0.4,3,1,0,1.6,&H8040FF&,&HFFC060&,&HF8F0FF&)}Cloud
{\an5\pos(500,135)\1noise(70,0.4,4,2,0.8,1.4,0,1,&H301008&,&HF0A040&,&HFFFFFF&)}Vein
{\an5\pos(790,135)\1noise(70,0,3,0,0,1,0,2,20,&HB08050&,&HFFFFFF&,&HB08050&)}Band
```
![The three types of noise: clouds and veins that change, and a band of light](img/noise.webp)

What the values do, on a box that fills the cell:

<!-- shot: cells=1noise cols=3 h=110 -->
```ass
{\an7\pos(0,0)\bord0\1noise(48)\p1}m 0 0 l 320 0 320 110 0 110
{\an7\pos(0,0)\bord0\1noise(12)\p1}m 0 0 l 320 0 320 110 0 110
{\an7\pos(0,0)\bord0\1noise(48,0.5,1)\p1}m 0 0 l 320 0 320 110 0 110
{\an7\pos(0,0)\bord0\1noise(48,0.5,6)\p1}m 0 0 l 320 0 320 110 0 110
{\an7\pos(0,0)\bord0\1noise(48,0.5,3,0,1)\p1}m 0 0 l 320 0 320 110 0 110
{\an7\pos(0,0)\bord0\1noise(48,0.5,3,0,0,3)\p1}m 0 0 l 320 0 320 110 0 110
{\an7\pos(0,0)\bord0\1noise(48,0.5,3,0,0,1,0,1)\p1}m 0 0 l 320 0 320 110 0 110
{\an7\pos(0,0)\bord0\1noise(48,0.5,3,0,0,1,0,0,30,400)\p1}m 0 0 l 320 0 320 110 0 110
{\an7\pos(0,0)\bord0\1noise(48,&H8040FF&,&HFFC060&,&HF8F0FF&)\p1}m 0 0 l 320 0 320 110 0 110
```
![The pattern nine times: large and small, with one and six octaves, warped, with more contrast, as veins, stretched at an angle, and in three colours](img/noise-values.png)

The first row: a `scale` of 48 and of 12, and one octave, which is smooth. The second row: six `octaves`, fine detail; a `warp` of 1; a `contrast` of 3. The third row: `type` 1, veins; the pattern turned by 30 degrees and stretched to four times its length; and three colours in place of black and white.

#### A pattern on the letters: `screen` 2

> Since r5.3.1-vmod.1. r5.3.1-vmod draws it as 1.

With 0 the pattern goes along when a word moves, but it stays upright and keeps its size. Its middle is the middle of the word. The letters are scaled and turned first, and the pattern is laid over what comes out, as if a projector shone it on them. That suits light, shine and mist. A material is something else: the veins of a marble letter belong to the letter. With 2 the pattern is printed on the letters, and they take it with them however they are scaled and turned.

<!-- shot: anim=0:4 ms=60 -->
```ass
{\an5\pos(170,135)\fscx90\fscy90\1noise(44,0,2,3,0.6,1.8,0,&H4A1E08&,&HE89038&,&HFFFFFF&)\t(0,2000,\frz35\fscx150\fscy150)\t(2000,4000,\frz0\fscx90\fscy90)}zero
{\an5\pos(490,135)\fscx90\fscy90\1noise(44,0,2,3,0.6,1.8,1,&H4A1E08&,&HE89038&,&HFFFFFF&)\t(0,2000,\frz35\fscx150\fscy150)\t(2000,4000,\frz0\fscx90\fscy90)}one
{\an5\pos(800,135)\fscx90\fscy90\1noise(44,0,2,3,0.6,1.8,2,&H4A1E08&,&HE89038&,&HFFFFFF&)\t(0,2000,\frz35\fscx150\fscy150)\t(2000,4000,\frz0\fscx90\fscy90)}two
```
![The words zero, one and two grow, turn and shrink again. On zero and one the pattern stands still and the letters pass over it, on two it grows and turns with them](img/noise-letters.webp)

The three words name their `screen`. `speed` is 0, so nothing in the pattern moves by itself.

*Until r5.3.1-vmod* a pattern with 0 shook, by up to two pixels, while its word grew, turned, or moved up or down.

| With `screen` 2, when the letters have | the pattern |
|---|---|
| `\pos`, any move, `\jitter` | moves with them |
| `\fscx`, `\fscy`, `\fsc` | grows and shrinks with them. `scale` counts script pixels on letters of 100 percent |
| `\frz`, `\frx`, `\fry`, `\org`, `\fax`, `\fay`, `\z`, `\ortho` | turns and leans with them, and gets smaller towards the back |
| `\3d`, with any camera | lies on the card |
| `\distort` | is stretched to the four corners |
| `\fs` | keeps its size: larger letters show more of it |
| `\rnd` | stays as it is under the roughened outline |

- Every word still has a pattern of its own, as with 0. A drawing is one word.
- [`\3dsbas`](#sizes-in-the-scene-3dsbas) makes no difference to it: such a pattern is in the scene already.
- `\distort`, and a lens that bends straight lines ([`\lens`](#lenses-lens) 1 to 3, or with `k1` and `k2`), bend a word inside its four corners. The pattern follows the corners, not that bend.
- [`\mask`](#with-numbers-alone) has the same `screen`, for a dissolve that sticks to the letters. In [formulas](made-tags.md#vmoe-formula) the place on the letters is `lx`, `ly`.

3D programs call these two kinds of place screen space and object space, and a pattern that slides over a thing that moves is said to swim. In After Effects it is the difference between an effect on the text's own layer, which is turned and scaled afterwards with the layer, and one on an adjustment layer above it.

To let a band of light sweep over the text once, set `speed` to 0 and animate `offset`.

## Blending

### Blending mode

> Since r5.2.7b. *Changed in r5.3.1-vmod:* `sub` takes the line from the picture, where it took the picture from the line (now `rsub`). There are [more modes](#more-blend-modes), and they [blend with the video](#where-the-new-tags-work) in more programs than Aegisub.

Available mode: normal, **over**lay, **add**, **sub**stract, **mult**iply, **scr**een, **diff**erence

`\blend<[0-6]>` - [0-6]: index in available mode

`\blend(<bold_part_of_available_mode>)`

Decide how to composit RGB colours instead of just alpha blending. Can be applied on textures defined by \img tags.

Note: Blending colours from video is currently not supported. You should only see blending with video in Aegisub through CSRI.

*Example*

Blend_modes_1.png ([source](https://en.wikipedia.org/wiki/Blend_modes#/media/File:Blend_modes_1.-top-layer.jpg))

![Blend_modes_1](https://user-images.githubusercontent.com/6381290/179326783-80cb4043-9804-4192-bea7-4324e3e439e6.png)

Blend_modes_2.png ([source](https://en.wikipedia.org/wiki/Blend_modes#/media/File:Blend_modes_2.-bottom-layer.jpg))

![Blend_modes_2](https://user-images.githubusercontent.com/6381290/179326789-38ed2b8a-c24d-4398-b568-99fe766b2646.png)

```
{\fad(1000,1000)\p1\bord0\shad0\1img(Blend_modes_1.png)\fshp-0\fsvp120}m 0 0 l 0 461 l 463 461 l 463 0
{\fad(1000,1000)\p1\bord0\shad0\1img(Blend_modes_1.png)\fshp-480\fsvp120}m 0 0 l 0 461 l 463 461 l 463 0
{\fad(1000,1000)\p1\bord0\shad0\1img(Blend_modes_1.png)\fshp-960\fsvp120}m 0 0 l 0 461 l 463 461 l 463 0
{\fad(1000,1000)\p1\bord0\shad0\1img(Blend_modes_1.png)\fshp-0\fsvp720}m 0 0 l 0 461 l 463 461 l 463 0
{\fad(1000,1000)\p1\bord0\shad0\1img(Blend_modes_1.png)\fshp-480\fsvp720}m 0 0 l 0 461 l 463 461 l 463 0
{\fad(1000,1000)\p1\bord0\shad0\1img(Blend_modes_1.png)\fshp-960\fsvp720}m 0 0 l 0 461 l 463 461 l 463 0
{\blend1\p1\bord0\shad0\1img(Blend_modes_2.png)\fshp-0\fsvp120}m 0 0 l 0 461 l 463 461 l 463 0
{\blend2\p1\bord0\shad0\1img(Blend_modes_2.png)\fshp-480\fsvp120}m 0 0 l 0 461 l 463 461 l 463 0
{\blend3\p1\bord0\shad0\1img(Blend_modes_2.png)\fshp-960\fsvp120}m 0 0 l 0 461 l 463 461 l 463 0
{\blend(mult)\p1\bord0\shad0\1img(Blend_modes_2.png)\fshp-0\fsvp720}m 0 0 l 0 461 l 463 461 l 463 0
{\blend(scr)\p1\bord0\shad0\1img(Blend_modes_2.png)\fshp-480\fsvp720}m 0 0 l 0 461 l 463 461 l 463 0
{\blend6\p1\bord0\shad0\1img(Blend_modes_2.png)\fshp-960\fsvp720}m 0 0 l 0 461 l 463 461 l 463 0
{\fshp-0\fsvp0}overlay\N1
{\fshp-480\fsvp0}add\N2
{\fshp-960\fsvp0}substract\N3
{\fshp-0\fsvp600}multiply\N4
{\fshp-480\fsvp600}screen\N5
{\fshp-960\fsvp600}difference\N6
```
![img000064](https://user-images.githubusercontent.com/6381290/179327134-14e7f0f2-5a15-4e0b-bec3-ade3405d923e.png)

### A see-through colour, to the level

> *Changed in r5.3.1-vmod.1.*

A colour at a given opacity is mixed with the picture and rounded once, to the nearest level. White at `\1a&H80&` over a grey of 128 is 191. Earlier builds had 192, because they weighed the two with 256 parts that didn't add up exactly. One level can't be seen, but it can be measured, and many see-through lines on top of each other add such levels up.

It holds for plain colours, gradients, images and patterns. xy-VSFilter and libass draw the same value.

> The change comes from Masaiki ([02c3f942](https://github.com/Masaiki/VSFilterMod/commit/02c3f94255a11c9f08d987517af33ab869dc7f07)).

### More blend modes

> Since r5.3.1-vmod.

`\blend(name)` or `\blend<number>`, text, fixed

r5.3.1-vmod adds these to the seven modes of r5.2.7b:

| No. | Name | What it does |
|---|---|---|
| 7 | `rsub` | the line minus the picture (what `sub` did in r5.2.7b) |
| 8 | `isub` | the line minus the inverted picture |
| 9 | `soft` | soft light |
| 10 | `hard` | hard light |
| 11 | `color` | the line's hue and saturation, the picture's brightness |
| 12 | `lum` | the line's brightness, the picture's hue and saturation |
| 13 | `dodge` | color dodge |
| 14 | `burn` | color burn |
| 100 | `glass` | what [`\glass`](#glass-glass) draws |
| 101 | `bloom` | what [`\bloom`](#glow-bloom) draws |

The name is `scr`, not `screen`. A name or a number the filter doesn't know gives the normal mode.

`glass` and `bloom` do not mix colours as the others do, so their numbers stand apart: modes to come follow 14. You need neither name, since `\glass(...)` and `\bloom(...)` choose their mode themselves.

<!-- shot: t=1 bg=photo -->
```ass
{\an5\pos(240,80)\bord0\1c&H50A0FF&\blend(soft)}soft
{\an5\pos(720,80)\bord0\1c&H50A0FF&\blend(hard)}hard
{\an5\pos(240,195)\bord0\1c&H50A0FF&\blend(dodge)}dodge
{\an5\pos(720,195)\bord0\1c&H50A0FF&\blend(burn)}burn
```
![Four of the new blend modes](img/blend.png)

Blend modes, glass, bloom and rays need to see the picture under them. Not every program [lets them](#where-the-new-tags-work).

### Layer groups: `\group`

> Since r5.3.1-vmod.

`\group(name[,mode])`, line

Lines with the same name are first drawn together on a clear layer, and that layer goes onto the picture in one piece. Inside the group, blend modes only touch the group. So you can colour a line with another line without touching the video. `mode` is the blend mode of the whole group, given by its first line. With `hide` in its place the group is not shown at all: it is there for [`\mask`](#mattes-mask) to read.

<!-- shot: t=1 bg=photo -->
```ass
{\group(a)\an5\pos(480,135)\fs130\bord0\1c&HE0E0E0&}GROUP
{\group(a)\an5\pos(480,170)\bord0\blur12\blend(mult)\1c&H3040FF&\p1}m 0 0 l 700 0 700 70 0 70
```
![A red gradient that only the letters get](img/group.png)

### Mattes: `\mask`

> Since r5.3.1-vmod. *Changed in r5.3.1-vmod.1:* `\mask(name)` also covers [what the script's own tags draw over or under the line](#the-layers-of-the-scripts-own-tags). In a 3D scene it can also read [how far away the matte is, or lie on a card](#mattes-in-a-scene-front-behind-z-card).

`\mask(name[,channel[,black,white[,gamma]]][,card])`, text

Other lines say how much of this line is seen. They are its matte: the [group](#layer-groups-group) called `name`. At every place the letters, their border, their shadow and the layers of the script's own tags are multiplied by what that group has drawn there. Film editors call this a track matte. `\mask` alone turns it off.

The matte can be anything that draws: letters, a drawing, a gradient, a picture, a [pattern](#moving-pattern-noise), a [tag of the script's own](made-tags.md), one line or many. It may move and change while the line that reads it stands still.

A group that is only there to be read has `hide` where its blend mode would stand, `\group(name,hide)`. It is not shown.

| Value | Default | Meaning |
|---|---|---|
| name | | the group that is the matte. A name that `\mask` reads begins with a letter |
| channel | `a` | what is read of the group (*fixed*), see below |
| black, white | 0, 1 | where the line is gone and where it is whole, on the channel's scale from 0 to 1. `black` above `white` turns the matte around |
| gamma | 1 | above 1 makes the half-seen parts more solid, below 1 thinner |
| card | | the word `card`: the matte lies on the `\3d` card of the line (*fixed*), see [Mattes in a scene](#mattes-in-a-scene-front-behind-z-card) |

| Channel | What it reads |
|---|---|
| `a` | how much the group covers the place |
| `l` | how bright the group is there |
| `r`, `g`, `b` | its red, green or blue |
| `rgb` | red, green and blue, each for the same colour of the line: a white line takes on the matte's colours |
| `front`, `behind`, `z` | how far away the group's `\3d` cards are, see [Mattes in a scene](#mattes-in-a-scene-front-behind-z-card) |

A colour counts as far as the group covers the place. Where the group has drawn nothing, every channel is 0. The same holds while no line of the group is on the screen.

What each value reads. The matte is a soft box that is red on the left and blue on the right, and the line that reads it is a white box as large as the cell, so each cell shows how much of the line is left at each place:

<!-- shot: cells=mask cols=4 w=240 h=130 -->
```ass
{\group(m,hide)\an5\pos(120,65)\bord0\blur10\1vc(&H0000FF&,&HFF0000&,&H0000FF&,&HFF0000&)\p1}m 0 0 l 170 0 170 84 0 84
{\an7\pos(0,0)\bord0\mask(m)\p1}m 0 0 l 240 0 240 130 0 130
{\an7\pos(0,0)\bord0\mask(m,l)\p1}m 0 0 l 240 0 240 130 0 130
{\an7\pos(0,0)\bord0\mask(m,r)\p1}m 0 0 l 240 0 240 130 0 130
{\an7\pos(0,0)\bord0\mask(m,rgb)\p1}m 0 0 l 240 0 240 130 0 130
{\an7\pos(0,0)\bord0\mask(m,r,0.4,0.6)\p1}m 0 0 l 240 0 240 130 0 130
{\an7\pos(0,0)\bord0\mask(m,r,1,0)\p1}m 0 0 l 240 0 240 130 0 130
{\an7\pos(0,0)\bord0\mask(m,a,0,1,3)\p1}m 0 0 l 240 0 240 130 0 130
{\an7\pos(0,0)\bord0\mask(m,a,0,1,0.3)\p1}m 0 0 l 240 0 240 130 0 130
```
![One matte read eight ways: by its coverage, its brightness, its red, its colours, with narrow levels, turned around, and with a high and a low gamma](img/mask-values.png)

The first row: the matte's coverage; its brightness, where red counts for more than blue; its red alone; and all three colours. The second row: the red with `black` and `white` close together, which makes a hard edge where the red is a half; with `black` above `white`, which turns the matte around, so that the line is whole wherever the matte has no red, outside the box too; and a `gamma` of 3 and of 0.3 on the soft edge of the coverage.

<!-- shot: t=1 bg=photo -->
```ass
{\group(t,hide)\an5\pos(480,135)\fs170\bord0}OPEN
{\an7\pos(0,0)\bord0\1c&H402010&\1a&H30&\mask(t,a,1,0)\p1}m 0 0 l 960 0 960 270 0 270
```
![A dark plate over the picture with letters cut out of it](img/mask-cut.png)

The first line is the matte: big letters, not shown. The second is a dark plate over the whole picture. It reads how much the letters cover (`a`), turned around (`1,0`), so the plate is gone where the letters are.

**Where the matte's lines stand.** Anywhere in the script and on any layer. A hidden group is drawn before everything else, and it does not push other lines aside. A group that is shown can be read too, by the lines above it.

**In `\t`.** `black`, `white` and `gamma` animate. Give the name and the channel again: `\t(\mask(t,a,0.5,1))`.

#### The layers of the script's own tags

A [tag of the script's own](made-tags.md) can draw a picture `on layer behind` or `on layer over` the line: a glow, smoke, coloured edges. It belongs to the line, so the matte covers it too, on the letters and beyond them. Here a word with the glow [`\~my~halo`](made-tags.md#passes) goes behind a round shape that is not shown itself:

```ass
{\group(moon,hide)\an5\pos(300,75)\bord0\p1}m 60 0 b 93 0 120 27 120 60 b 120 93 93 120 60 120 b 27 120 0 93 0 60 b 0 27 27 0 60 0
{\an5\pos(235,75)\fs84\bord0\~my~halo(14)\mask(moon,a,1,0)}Eclipse
```
![A word with a wide glow, whole, and with a round piece cut out of the letters and the glow alike](img/mask-layer.png)

- A layer is one picture for the whole line, so it goes by the `\mask` at the line's first letters.
- `\mask` [with numbers alone](#with-numbers-alone) leaves the layers whole. Its pattern is laid out for each word, and a layer has no word to go by.
- r5.3.1-vmod masks the letters, border and shadow only, and the layer stays where the letters are gone.

#### Dissolve

The matte is a pattern over the whole picture, and the line reads how bright it is (`l`). Raise `black` and `white` together, from below the pattern's darkest to above its lightest. The line goes first where the pattern is dark.

<!-- shot: anim=0:2.4 hold=800 w=470 h=270 -->
```ass
{\group(n,hide)\an7\pos(0,0)\bord0\1noise(30,0,4)\p1}m 0 0 l 470 0 470 270 0 270
{\an5\pos(235,135)\fs84\mask(n,l,-0.2,0)\t(0,2000,\mask(n,l,1,1.2))}Dissolve
```
![A line that dissolves](img/mask.webp)

Most of the line goes in the middle of that time, as the pattern is seldom very dark or very light. The tag `\~my~dissolve` in the [samples](samples/README.md) goes evenly from 0 to 100 percent, and its edge can glow like burning paper.

#### Soft wipe

The matte is a box with a blurred edge that moves in from the left. The line shows as far as the box has come.

<!-- shot: anim=0:2.2 hold=1200 w=470 h=270 -->
```ass
{\group(w,hide)\an7\move(-560,0,-20,0,0,2000)\bord0\blur25\p1}m 0 -100 l 500 -100 500 370 0 370
{\an5\pos(235,135)\fs84\mask(w)}Soft wipe
```
![A line that a soft edge uncovers](img/mask-wipe.webp)

Any shape wipes in the same way: a circle that grows, a slanted bar, a brush stroke from a picture. Many lines can read one matte, so all the syllables of a line can share one moving edge.

#### Colours

With `rgb` the line takes its colours from the matte. Here they are those of a moving pattern.

<!-- shot: anim=0:4 w=470 h=200 -->
```ass
{\group(c,hide)\an7\pos(0,0)\bord0\1noise(60,0.4,3,1,0,1.6,&H8040FF&,&HFFC060&,&HF8F0FF&)\p1}m 0 0 l 470 0 470 200 0 200
{\an5\pos(235,100)\fs84\bord0\mask(c,rgb)}Colours
```
![Letters that take the colours of a moving pattern](img/mask-rgb.webp)

#### Texture

A fine pattern that stands still gives the letters a rough surface.

<!-- shot: t=1 -->
```ass
{\group(grain,hide)\an7\pos(0,0)\bord0\1noise(7,0,1,8)\p1}m 0 0 l 480 0 480 270 0 270
{\an5\pos(240,135)\bord0\mask(grain,l,0.2,0.55)}Grain
{\group(brush,hide)\an7\pos(0,0)\bord0\1noise(30,0,4,3,0,1,0,0,0,600)\p1}m 480 0 l 960 0 960 270 480 270
{\an5\pos(720,135)\bord0\mask(brush,l,0.35,0.6)}Brush
```
![Letters with a grainy and a brushed surface](img/mask-texture.png)

#### With numbers alone

`\mask(black,white,gamma,scale,speed,octaves,seed,warp,type,angle,stretch,offset,chan,screen)`, text

When the first value is a number, the tag has a matte of its own and needs no other line: a pattern with the values of [`\$noise`](#moving-pattern-noise), read as `l`. This keeps a script small that masks thousands of lines, each with its own pattern or its own wipe. It covers the letters, their border and their shadow, not [the layers of the script's own tags](#the-layers-of-the-scripts-own-tags).

| Value | Default | Meaning |
|---|---|---|
| black, white, gamma | 0.3, 0.7, 1 | as above |
| scale, speed, octaves, seed, warp, type, angle, stretch, offset | 60, 0.6, 4, 0, 0.8, 0, 0, 100, 0 | as for `\$noise`. `type` 2 is a single step from dark to light, `offset` is where it stands: a soft wipe |
| chan | 0 | 1: as `rgb`, with a pattern of its own for each colour (*fixed*) |
| screen | 1 | as for `\$noise` (*fixed*); 2, the dissolve sticks to the letters, since r5.3.1-vmod.1 |

`{\mask(-0.2,0,1,30)\t(0,2000,\mask(1,1.2,1,30))}` dissolves a line as the example above does.

## Glass, glow and light rays

Everything in this part is new in r5.3.1-vmod.

### Glass: `\glass`

`\glass(strength[,highlight[,bevel[,tint[,angle]]]])`, text

The line becomes glass: it bends the picture behind it, as glass does by *refraction*, and takes its colour from `\1c`. `\glass` alone ends it. The tag takes the place of a blend mode, so a `\blend` after it ends it as well.

| Value | Default | Meaning |
|---|---|---|
| strength | 40 | how far the picture is bent |
| highlight | 0.5 | light on the edges that face the top left |
| bevel | 0 | width of the rounded edge |
| tint | 0 | percent of the glass's own colour laid over what is seen through it |
| angle | 50 | how steep the bevel is, for glass that is lit by a [`\light`](#lights-light) |

<!-- shot: anim=0:3 w=470 h=200 bg=photo -->
```ass
{\an5\mover(235,100,235,100,0,360,40,40,0,3000)\fs100\bord0\1c&HFFF4E8&\glass(30,0.6,8,12)}GLASS
```
![Letters of glass that go round over a picture and bend it](img/glass.webp)

What each value does:

<!-- shot: cells=glass cols=3 bg=photo -->
```ass
{\an5\pos(160,75)\fs84\bord0\1c&HFFF4E8&\glass(10)}Glass
{\an5\pos(160,75)\fs84\bord0\1c&HFFF4E8&\glass(60)}Glass
{\an5\pos(160,75)\fs84\bord0\1c&HFFF4E8&\glass(40,0)}Glass
{\an5\pos(160,75)\fs84\bord0\1c&HFFF4E8&\glass(40,2)}Glass
{\an5\pos(160,75)\fs84\bord0\1c&HFFF4E8&\glass(40,0.5,10)}Glass
{\an5\pos(160,75)\fs84\bord0\1c&HFFF4E8&\glass(40,0.5,10,50)}Glass
```
![One word of glass six times: bent a little, bent much, without a highlight, with a strong one, with a bevel, and with a bevel and a tint](img/glass-values.png)

The first row: a `strength` of 10 and of 60, and glass with no `highlight`. The second row: a `highlight` of 2, a `bevel` of 10, which rounds the edges, and the same with a `tint` of 50, where half of what is seen is the glass's own colour.

On a `\3d` card with a [`\light`](#lights-light) the lights take the highlight's place, and `angle` says how steep the bevel is for them:

<!-- shot: cells=glass cols=3 bg=photo -->
```ass
{\light\lpos(40,10,-150)\lint60\1c&HFFFFFF&}
{\light\ltype(ambient)\lint20\1c&HFFFFFF&}
{\3d\an5\pos(160,75)\fs84\bord0\1c&HFFE0C0&\glass(40,0.5,10,15,20)}Glass
{\3d\an5\pos(160,75)\fs84\bord0\1c&HFFE0C0&\glass(40,0.5,10,15,50)}Glass
{\3d\an5\pos(160,75)\fs84\bord0\1c&HFFE0C0&\glass(40,0.5,10,15,75)}Glass
```
![Lit glass with a flat, a middling and a steep bevel](img/glass-lit.png)

### Glow: `\bloom`

`\bloom(radius[,strength[,levels[,falloff]]])`, text

Draws only the glow of the line, which reaches far beyond the letters. Put the line itself above it. `\bloom` alone ends it. The tag takes the place of a blend mode, so a `\blend` after it ends it as well.

| Value | Default | Meaning |
|---|---|---|
| radius | 2.5 | radius of the smallest glow, at most 400 pixels of the video; every level is twice as wide |
| strength | 1.6 | |
| levels | 5 | 1 to 8 (*fixed*) |
| falloff | 1 | weight of each wider level against the one before it |

<!-- shot: anim=0:3 w=470 h=200 -->
```ass
{\an5\pos(235,100)\fs76\bord0\1c&HFF9030&\bloom(3,0.5,6)\t(0,1500,\bloom(3,2.6,6))\t(1500,3000,\bloom(3,0.5,6))}Neon light
{\an5\pos(235,100)\fs76\bord0\1c&HFFF0E0&}Neon light
```
![Letters whose glow grows and fades](img/bloom.webp)

What each value does. The last line is the word itself, above its glow in every cell:

<!-- shot: cells=bloom cols=4 w=240 h=130 -->
```ass
{\an5\pos(120,65)\fs44\bord0\1c&HFF9030&\bloom(1,1.6,3)}Neon
{\an5\pos(120,65)\fs44\bord0\1c&HFF9030&\bloom(6,1.6,3)}Neon
{\an5\pos(120,65)\fs44\bord0\1c&HFF9030&\bloom(2.5,0.4)}Neon
{\an5\pos(120,65)\fs44\bord0\1c&HFF9030&\bloom(2.5,5)}Neon
{\an5\pos(120,65)\fs44\bord0\1c&HFF9030&\bloom(2.5,1.6,1)}Neon
{\an5\pos(120,65)\fs44\bord0\1c&HFF9030&\bloom(2.5,1.6,7)}Neon
{\an5\pos(120,65)\fs44\bord0\1c&HFF9030&\bloom(2.5,1.6,5,0.4)}Neon
{\an5\pos(120,65)\fs44\bord0\1c&HFF9030&\bloom(2.5,1.6,5,2)}Neon
{\an5\pos(120,65)\fs44\bord0\1c&HFFF0E0&}Neon
```
![One glowing word eight times: a small and a large radius, a weak and a strong glow, few and many levels, a short and a long falloff](img/bloom-values.png)

The first row: a `radius` of 1 and of 6 with three levels each, then a weak and a strong `strength`. The second row: one level, a glow that stays at the letters, and seven, which reach across the cell; then a `falloff` of 0.4 and of 2, which keeps the light near the letters or sends it far out.

**A light for each letter.** The lights of several lines are drawn together, as one, when nothing else is drawn between them. This happens by itself, and the glow is as bright as that of the lights drawn one by one. So letters that move apart can each carry their own light, and it costs little more than one light for the whole line. For this:

- put the glows on a layer of their own, below the letters, so that they follow one another
- give them the same `radius`, of at least 1, and the same `levels` and `falloff`; colour, fade, strength and place are free
- clip all of them alike, or not at all.

> *Changed in r5.3.1-vmod.1.* Before, every line's glow was worked out by itself, at about a millisecond for each line and frame at 1920 × 1080. Each was also rounded by itself to the 256 levels of the picture, so that many glows over each other left a fine grain.

**The end of a glow.** A glow gets darker and darker with the distance from the letters, until nothing is left of it. On a dark video the last levels can be seen, so a glow that ends too early has an edge.

![The end of a strong glow in two versions. In the first it stops at a line, in the second it fades out](img/bloom-end.png)

A strong glow on black, `\bloom(14,13.6,3)`, with the dark levels made 16 times brighter to show its end.

> *Changed in r5.3.1-vmod.1.* Before, the blur stopped at 2.5 times the `radius`. The light that is left there is faint, but a high `strength` makes it visible: at 13.6 the last 6 of 255 levels were gone within about ten pixels. Now the blur goes on to 3.5 times the `radius`, and light is left out only where it can't change a pixel. Near the letters the glow looks as before. At its end it is brighter, by up to 3 levels at a `strength` of 5 and 8 at 13.6.

### Light rays: `\rays`

`\rays(length[,strength[,edge[,x,y]]])`, text

Rays of light stream out from the edges of the letters. `\rays` alone turns it off.

| Value | Default | Meaning |
|---|---|---|
| length | – | how far the rays reach |
| strength | 1 | |
| edge | 2 | width of the edge that shines; 0: the whole letter |
| x, y | the middle of the word | where the light is. With `\t` it moves, once the tag has given it a place |

On a [`\3d`](#cards-and-the-camera-3d-camera) card with lights behind it, each light sends its own rays in its own colour.

**Letters in front of their rays.** The letters cover their rays as they cover the picture: where a letter covers half of a pixel, half of the rays there is seen. Plug-ins for light rays call this "behind", such as the blend mode of that name in Trapcode Shine.

**Rays and blur.** A line's rays are those of its letters at rest, and a camera sees the two as one picture. Where [`\dof`](#depth-of-field-dof) puts the line out of focus, or [`\shutter`](#motion-blur-shutter), `\motionblur` or `\dblur` smears it, letters and rays go through that together, and no light is lost. Compositing programs do the same with a layer that has its effects first and moves afterwards.

`\blur` and `\be` come before all this. They soften the edges that the rays start from, so the rays get weaker the softer the edges are. A shutter then smears that line as it is, and its rays stay as bright as they were.

> *Changed in r5.3.1-vmod.1.* Letters took light from their rays twice at the edges: there was a thin dark line between bright letters and strong rays.
>
> With `\dof` and `\shutter` the rays came from the smeared letters. They lost light, and the more so the stronger the blur: with `\shutter(360)` about a quarter on large letters and over a third on small ones, and under a strong `\dof` more than half. Rays went dark as soon as the camera moved, and the smeared letters looked grey in them.

<!-- shot: anim=0:4 w=470 h=200 -->
```ass
{\an5\pos(235,110)\fs84\bord0\1c&H60B8FF&\rays(1.2,2.5,3,60,60)\t(0,2000,\rays(1.2,2.5,3,410,60))\t(2000,4000,\rays(1.2,2.5,3,60,60))}SUNRISE
{\an5\pos(235,110)\fs84\bord0\1c&H201008&}SUNRISE
```
![Rays behind letters, from a light that moves](img/rays.webp)

What each value does. The last line is the dark word in front of its rays:

<!-- shot: cells=rays cols=4 w=240 h=130 -->
```ass
{\an5\pos(120,65)\fs56\bord0\1c&H60B8FF&\rays(0.4)}RAYS
{\an5\pos(120,65)\fs56\bord0\1c&H60B8FF&\rays(1.6)}RAYS
{\an5\pos(120,65)\fs56\bord0\1c&H60B8FF&\rays(1,0.6)}RAYS
{\an5\pos(120,65)\fs56\bord0\1c&H60B8FF&\rays(1,4)}RAYS
{\an5\pos(120,65)\fs56\bord0\1c&H60B8FF&\rays(1,2,1)}RAYS
{\an5\pos(120,65)\fs56\bord0\1c&H60B8FF&\rays(1,2,0)}RAYS
{\an5\pos(120,65)\fs56\bord0\1c&H60B8FF&\rays(1,2,2,20,10)}RAYS
{\an5\pos(120,65)\fs56\bord0\1c&H60B8FF&\rays(1,2,2,220,120)}RAYS
{\an5\pos(120,65)\fs56\bord0\1c&H201008&}RAYS
```
![One word with rays eight times: short and long, weak and strong, from a thin edge and from the whole letter, from a light at the top left and at the bottom right](img/rays-values.png)

The first row: a short and a long `length`, a weak and a strong `strength`. The second row: an `edge` of 1, where only a thin rim shines, and of 0, where the whole letter does; then the light at the top left and at the bottom right of the cell.

### Brighter than white: `\hdr`

`&HBBGGRR&@n`, behind a colour of `\c`, `\1c` to `\4c` and `\1vc` to `\4vc`

`\hdr<n>`, text

A colour can say how bright it is: `@n` behind it is the light its white has, in cd/m². Ordinary white is 203, and a colour that says nothing has that. Text should stay under about 400; a lamp or a spark is 600 to 1000.

```
{\1c&HFFFFFF&@400}                                    white text at 400 cd/m²
{\1c&HFFFFFF&@300\3c&H60C0FF&@1000}                   text at 300, its orange border at 1000
{\1vc(&HFFFFFF&@203,&HFFFFFF&@203,&H60C0FF&@1200,&H60C0FF&@1200)}      brighter towards the bottom
{\2c&HFFFFFF&@203\1c&H60C0FF&@600\kf40}               karaoke that lights up as it is sung
{\1c&HFFFFFF&@203\t(0,150,\1c&HFFFFFF&@1000)}         grows brighter
```

`\hdr<n>` gives all four colours of the line the light `n` at once, as `\alpha` does for `\1a` to `\4a`. Whichever comes later counts: `{\hdr400\3c&H60C0FF&@1000}` has everything at 400 and the border at 1000.

| | |
|---|---|
| `@n` behind a colour | the light of that colour: the fill (`\1c`), the fill before the karaoke wipe (`\2c`), the border (`\3c`), the shadow (`\4c`), or one corner of a gradient |
| a colour without `@` | changes the colour and leaves its light as it was |
| `\hdr<n>` | the light of all four colours, in cd/m²: `\hdr800` |
| `\hdr` alone, `\1c` alone | back to the style's |
| below 203 | counts as 203 |

It shows in HDR renders and beside madVR in HDR. Everywhere else it changes nothing: VSFilter and libass read the colour and pass over the `@n` behind it, so the script is still a good SDR script. All of it animates. What HDR is, which values suit text and which suit effects, what film and television do, and how to render it is on [its own page](hdr.md).

## 3D scenes

Everything in this part is new in r5.3.1-vmod.

A line with `\3d` is a flat card in space. A `\camera` line looks at it, `\light` lines light it. They find each other by name: `\3d(a)` goes with `\camera(a)` and `\light(a)`. Without a name, `\3d` goes with `\camera`. x grows to the right, y down, and z away from the viewer.

### Cards and the camera: `\3d`, `\camera`

`\3d[(name)]`, line, fixed

The card stands at `\pos(x,y,z)`, or at `\pos` with `\z`, and turns with `\frx`, `\fry` and `\frz` about `\org`. Cards in one layer are drawn from the farthest to the nearest, in every frame by where they are then. A higher layer is drawn over a lower one, however deep its cards stand. *Changed in r5.3.1-vmod.1:* this also holds for cards that [`\mover`](#polar-move), [`\moves3` and `\moves4`](#spline-move) carry. Seen from the side, such a card could stay in front of one it had passed behind, because its first place counted.

`\camera[(name)]`, line, fixed

The line draws nothing. If there are several, the last one counts. Of the older tags, [`\ortho` and `\jitter`](#old-tags-on-the-camera-ortho-jitter) work on it, and the others do nothing.

| Tag | Default | Meaning |
|---|---|---|
| `\cpos(x,y,z)` | in front of the middle | where the camera is |
| `\ctarget(x,y,z)` | the middle, z 0 | where it looks |
| `\croll<angle>` | 0 | tilts the picture |
| `\fov<angle>` | 39.6 | angle of view across the picture |

With the default camera, a card at z 0 has its normal size.

<!-- shot: anim=0:4 -->
```ass
{\camera\cpos(860,20,-1100)\ctarget(480,150,150)\t(0,2000,\cpos(100,20,-1100))\t(2000,4000,\cpos(860,20,-1100))}
{\3d\an5\pos(480,135,500)\1c&HB07050&}far
{\3d\an5\pos(480,135,150)\1c&HE0B080&}middle
{\3d\an5\pos(480,135,-150)}near
```
![Three cards in depth, and a camera that goes from their right to their left and back](img/camera.webp)

### Old tags on a card

A card is the line itself, put into the scene. With the default camera, a card at z 0 that is not turned by `\frx` or `\fry` is drawn as the same line without `\3d`, whatever other tags it has. So every tag of ASS and of the first VSFilterMod can be used on a card. What changes is who looks at it:

| Tags | On a card |
|---|---|
| Fonts, `\fs`, `\fscx`, `\fscy`, `\fsp`, `\fax`, `\fay`, `\fsc`, `\fsvp`, `\fshp`, `\frs`, `\distort`, `\rnd`, drawings, karaoke, `\N` and wrapping | shape the card, as they shape a flat line |
| `\an`, `\pos`, margins | place the card in the plane at z 0; `\z` or the third number of `\pos` takes it deeper |
| `\move`, `\mover`, `\moves3`, `\moves4`, `\jitter` | move the card in the scene, at its depth |
| `\frx`, `\fry`, `\frz`, `\org` | turn the card in the scene, about `\org` at the card's depth |
| `\ortho1` | the card's own turn gives it no depth: it is turned, pressed flat again where it stands, and then seen by the camera |
| Colours, alphas, `\fad`, `\fade`, `\$vc`, `\$va`, `\blend`, `\t` with or without a [curve](#the-way-a-t-goes-vmoecurve) | as on a flat line |
| `\bord`, `\shad`, `\blur`, `\be`, `\xblur`, `\yblur`, the patches of `\$img` and `\$noise` | are measured on the picture. They do not get smaller when the card is far away, unless the card has [`\3dsbas1`](#sizes-in-the-scene-3dsbas). A `\$noise` with [`screen` 2](#a-pattern-on-the-letters-screen-2) lies on the card |
| `BorderStyle: 3` | the box is part of the card. Its margin, which is the border's width, is in the scene and gets smaller with distance |
| `\clip`, `\iclip`, `\movevc` | are on the picture, not in the scene. The camera does not move them |

<!-- shot: anim=0:4 h=200 -->
```ass
{\an5\pos(170,100)\fs54\t(0,4000,\fry360)}flat line
{\3d\an5\pos(480,100)\fs54\1c&H80D0FF&\t(0,4000,\fry360)}card
{\3d\an5\pos(790,100)\fs54\1c&HFFC080&\ortho1\t(0,4000,\fry360)}ortho
```
![The same turn three times: a flat line, a card, and a card with ortho](img/card-old-tags.webp)

The same `\fry` three times. The flat line shows the most perspective, the card less, the card with `\ortho1` none. Here is why.

**A flat line has an eye of its own.** VSFilter looks at a line turned by `\frx` or `\fry` from [312.5 pixels](#where-the-eye-of-frx-and-fry-stands) in front of its `\org`, which is close: the near side grows a lot. A card is seen by the camera, and the default camera stands much farther away (1333 pixels for a script 960 wide), so the same turn looks calmer. On a video of the script's size, a camera at the flat line's place gives its look back: `\cpos(x,y,-312.5)\ctarget(x,y,0)` with the line's `\org` as x and y, and `\fov` of 2 atan(half the script's width / 312.5), which is 113.9 for 960.

**`\ortho1` or `\lens(4)`.** `\ortho1` takes the depth out of one card's turn. The camera still makes the card smaller when it stands deeper. `\lens(4)` is the parallel lens for the whole scene: depth changes no size at all. With the default camera, a card at z 0 with `\ortho1` is the flat line with `\ortho1`.

**Depth.** On a card one unit of `\z` is one script pixel into the scene. *Changed in r5.3.1-vmod.1:* this holds for [drawings at `\p2` and up](#depth-of-a-drawing-on-a-card) too. On a flat line it is 1.25 pixels, as it always was, and it goes back along the line's own turned axis.

**Borders and blur do not shrink.** A card twice as far away is drawn as the flat line with `\fscx50\fscy50`: the letters are half as large, a `\bord8` is still 8 pixels wide. For a border that follows the distance there is [`\3dsbas1`](#sizes-in-the-scene-3dsbas). For a blur that grows with depth there is [`\dof`](#depth-of-field-dof), and for shadows that fall on other cards [`\lshadow`](#shadows-lshadow-cast-accept).

**A shadow and a turn.** A flat line with `\shad` turns its letters about a point that lies off `\org` by the shadow's depth. VSFilter has always done so, and old scripts count on it. A card turns about `\org` itself.

### Sizes in the scene: `\3dsbas`

`\3dsbas<0|1>`, line, fixed

A card's border, shadow and blur are measured on the picture: `\bord8` is 8 pixels wide however far away the card stands. That is right for a glow or a halo, and scripts count on it. With `\3dsbas1` they are measured in the scene instead, so they get smaller with distance as the letters do. The name is that of the header line `ScaledBorderAndShadow`, which makes them follow the size of the video: this tag makes them follow the distance from the camera.

<!-- shot: anim=0:4 ms=80 -->
```ass
{\camera\cpos(480,135,-1400)\t(0,2000,\cpos(480,135,-650))\t(2000,4000,\cpos(480,135,-1400))}
{\3d\an5\pos(250,135,300)\fs60\bord6\blur3\3c&H3060FF&}picture
{\3d\3dsbas1\an5\pos(710,135,300)\fs60\bord6\blur3\3c&H3060FF&}scene
```
![A camera goes towards two words and back: the left word's red border stays as wide as it is while the letters grow, the right word's border grows and shrinks with its letters](img/3dsbas.webp)

The camera goes towards two cards and back. The left one keeps a border of 6 pixels the whole time. The right one's border and blur grow and shrink with its letters.

| With `\3dsbas1` | |
|---|---|
| `\bord`, `\xbord`, `\ybord`, `\shad`, `\xshad`, `\yshad`, `\blur`, `\xblur`, `\yblur` | follow the distance |
| the patches of `\$img` and `\$noise` | follow it: the pattern stays the same on the letters |
| the bend and the bevel of `\glass`, the radius of `\bloom`, the edge of `\rays` | follow it |
| `\be` | stays: it counts passes, not pixels |
| the box of `BorderStyle: 3` | stays as it is: it is in the scene already |
| `\clip`, `\iclip`, `\dof`, lights and shadows of lights | as before |

- **How much.** One number for the whole card: how many times larger or smaller the camera draws a small thing where the card stands, at its `\pos` with its depth, `\move` and `\jitter`. It is 1 for a card at z 0 under the default camera, and 0.5 for a card twice as far away. So with `\3dsbas1` a card twice as far away is drawn as the flat line with `\fscx50\fscy50` and with half the `\bord`, `\shad` and `\blur`.
- **A turn does not change it.** The border of a card turned by `\fry` is as wide on its far side as on its near side.
- **For a whole scene,** write it on the `\camera` line: it then counts for every card that camera sees. A card's own `\3dsbas0` or `\3dsbas1` comes first.
- Close to the camera the sizes grow, up to the limits of their tags.
- Other renderers pass over the tag. The full form is `\~vmoe~3dsbas(1)`.

### Old tags on the camera: `\ortho`, `\jitter`

Two tags of the first VSFilterMod work on a `\camera` line too.

`\ortho<0|1>`, fixed

<!-- shot: anim=0:4 ms=80 -->
```ass
{\camera(a)\cpos(330,135,-1333)\ctarget(330,135,0)\t(0,2000,\cpos(630,135,-1333)\ctarget(630,135,0))\t(2000,4000,\cpos(330,135,-1333)\ctarget(330,135,0))}
{\camera(b)\ortho1\cpos(330,135,-1333)\ctarget(330,135,0)\t(0,2000,\cpos(630,135,-1333)\ctarget(630,135,0))\t(2000,4000,\cpos(330,135,-1333)\ctarget(330,135,0))}
{\3d(a)\an5\pos(380,85,700)\fs50\1c&HB07050&}far
{\3d(a)\an5\pos(600,85,-250)\fs50}near
{\3d(b)\an5\pos(380,210,700)\fs50\1c&HB07050&}far
{\3d(b)\an5\pos(600,210,-250)\fs50}near
{\an7\pos(14,8)\fs20\bord1\1c&H909090&}\camera
{\an7\pos(14,142)\fs20\bord1\1c&H909090&}\camera\ortho1
```
![Two cameras go sideways and back past a far word and a near one: in the upper row the near word is larger and moves further than the far one, in the lower row, under the parallel lens, both have one size and move together](img/camortho.webp)

Two cameras make the same move to the right and back, and each sees a word far away and a word close by. In the upper row the near word is larger and moves further across the picture than the far one. The lower camera has `\ortho1`: both words have the size they are written in, and they move together, because depth no longer counts. (The two grey labels are flat lines, which no camera moves.)

`\ortho1` gives the camera the parallel lens. It is [`\lens(4)`](#lenses-lens) by its old name, and it counts whatever type `\lens` names on the same line. `k1` and `k2` of `\lens` still bend the edges. On a card, `\ortho1` flattens [that one card's turn](#old-tags-on-a-card); on the camera, depth changes no size in the whole scene.

`\jitter(left,right,up,down,period[,seed])`

Shakes the camera. The values are those of [`\jitter`](#shaking) on a flat line, in the same pixels.

<!-- shot: anim=0:2 ms=40 -->
```ass
{\camera\jitter(14,14,8,8,40)\t(0,900,\jitter(0,0,0,0,40)\~vmoe~curve(1-(1-p)^2))}
{\3d\an5\pos(330,135,500)\fs70\1c&HB07050&}far
{\3d\an5\pos(640,135,-150)\fs70}near
```
![A far word and a near word shake together and come to rest: the near one moves further](img/camjitter.webp)

A hit: the camera shakes, less and less, and stands still after 0.9 seconds. The near word moves more than the far one.

- **What moves.** The camera and its target are carried together, across the camera's view, by what a flat line with the same `\jitter` is moved at that moment, but the other way: so the picture goes where the flat line goes. Under the default camera a card at z 0 moves exactly as a flat line with the same `\jitter` and seed. Nearer cards move more and farther ones less, which is how a shaking camera looks different from shaking text.
- **In step.** Lines with the same values, period and seed shake together, whether they are cameras, cards or flat lines. So a flat line over the scene can shake with it.
- With [`\shutter`](#motion-blur-shutter), the shake is blurred as any move of the camera is.
- `\jitter` on a card shakes that card alone, in the scene.

### Lenses: `\lens`

`\lens(type[,k1[,k2]])`, line, on the `\camera` line

| Type (*fixed*) | Lens |
|---|---|
| 0 | normal |
| 1 | fisheye |
| 2 | equisolid fisheye |
| 3 | stereographic |
| 4 | parallel: no perspective. [`\ortho1`](#old-tags-on-the-camera-ortho-jitter) on the camera line chooses it too |

`k1` and `k2` bend the edges: below 0 a barrel, above 0 a pincushion.

<!-- shot: anim=0:4 ms=80 -->
```ass
{\camera\fov150\lens(1)\cpos(180,135,-200)\ctarget(180,135,0)\t(0,2000,\cpos(780,135,-200)\ctarget(780,135,0))\t(2000,4000,\cpos(180,135,-200)\ctarget(180,135,0))}
{\3d\an7\pos(-720,57)\bord0\1c&H907050&\p1}m 0 0 l 2400 0 2400 5 0 5 m 0 150 l 2400 150 2400 155 0 155
{\3d\an5\pos(480,135)\fs60}straight lines bend in a fisheye
```
![Two straight bars and a row of words through a fisheye lens, as the camera moves along them](img/lens.webp)

The two bars are straight and the words stand in a straight row between them. The camera moves along them, to the right and back. The lens belongs to the camera, not to a line: it bends everything the camera sees, the same way all the time. So the bars keep their curve while the words pass through the middle, where this lens shows things largest. What the camera does not see is not bent: lines without `\3d`, and the video behind the subtitles.

The same grid, turned a little away, through each lens:

<!-- shot: cells=lens cols=4 w=240 h=130 -->
```ass
{\camera\fov80\lens(0)}
{\camera\fov80\lens(1)}
{\camera\fov80\lens(2)}
{\camera\fov80\lens(3)}
{\camera\fov80\lens(4)}
{\camera\fov80\lens(0,-0.1)}
{\camera\fov80\lens(0,0.15)}
{\camera\fov80\lens(1,0.15)}
{\3d\an5\pos(120,65)\fry20\bord0\1c&H907050&\p1}m 0 0 l 300 0 300 4 0 4 m 0 40 l 300 40 300 44 0 44 m 0 80 l 300 80 300 84 0 84 m 0 120 l 300 120 300 124 0 124 m 0 160 l 300 160 300 164 0 164
{\3d\an5\pos(120,65)\fry20\bord0\1c&H907050&\p1}m 0 0 l 4 0 4 164 0 164 m 74 0 l 78 0 78 164 74 164 m 148 0 l 152 0 152 164 148 164 m 222 0 l 226 0 226 164 222 164 m 296 0 l 300 0 300 164 296 164
{\3d\an5\pos(120,65)\fry20\fs44}Lens
```
![A grid with a word on it through eight lenses: normal, three fisheyes, parallel, and lenses whose edges are bent](img/lens-values.png)

The first row: the normal lens and the three fisheyes. The second row: the parallel lens, which has no perspective, so the far side of the grid is as large as the near side; then `k1` below and above 0 on the normal lens, a barrel and a pincushion, and `k1` on a fisheye.

### Depth of field: `\dof`

`\dof(focus,aperture[,blades[,angle[,gain[,soft]]]])`, line, on the `\camera` line

| Value | Default | Meaning |
|---|---|---|
| focus | – | distance from the camera that is sharp; 0: the distance of the target |
| aperture | – | how much the rest blurs |
| blades | 0 | shape of the blur: 0 round, 3 to 16 corners (*fixed*) |
| angle | 0 | turns that shape |
| gain | 1 | makes the blurred parts brighter |
| soft | 0 | how the blur ends: 0 with an edge, 1 fading out like a glow |

> `soft` is new in r5.3.1-vmod.1.

<!-- shot: anim=0:4 -->
```ass
{\camera\cpos(480,135,-1300)\dof(800,45,6)\t(0,2000,\dof(2200,45,6))\t(2000,4000,\dof(800,45,6))}
{\3d\an5\pos(1050,100,900)\bord0\1c&HD09060&}far
{\3d\an5\pos(480,135,0)\bord0}middle
{\3d\an5\pos(290,165,-500)\bord0\1c&H80D0FF&}near
```
![The focus goes from the near card to the far one and back](img/dof.webp)

What each value does. The camera stands 444 in front of the middle card, 324 from the near one and 764 from the far one and the dots:

<!-- shot: cells=dof cols=3 -->
```ass
{\camera\dof(444,10)}
{\camera\dof(324,10)}
{\camera\dof(764,10)}
{\camera\dof(324,3)}
{\camera\dof(324,30,6)}
{\camera\dof(324,30,6,30,2)}
{\3d\an5\pos(160,-25,320)\fs90\bord0\1c&HFFFFFF&}. . . .
{\3d\an5\pos(260,50,320)\fs60\bord0\1c&HD09060&}far
{\3d\an5\pos(160,80,0)\fs40\bord0}middle
{\3d\an5\pos(100,102,-120)\fs34\bord0\1c&H80D0FF&}near
```
![Three cards in depth six times: the focus on the middle, the near and the far card, a small aperture, and blur shaped by six blades, plain and brighter](img/dof-values.png)

The first row: the `focus` on the middle card, on the near one and on the far one. The second row, with the focus on the near card: a small `aperture`, where everything is nearly sharp; then a large aperture with six `blades`, which give the blurred dots at the top six corners, and the same turned by 30 degrees with a `gain` of 2, which makes what is blurred shine.

**How wide the blur is.** A point at the distance `d` from the camera becomes a spot `aperture × |d − focus| ÷ d` script pixels wide. With `\dof(800,45)`, a card at 1600 has spots of 45 × 800 ÷ 1600 = 22 pixels. Far behind the focus the width gets close to `aperture` and never goes beyond it. In front of the focus it grows quickly as a card comes near.

#### A soft aperture: `soft`

A lens that is out of focus turns every point into a spot with the shape of its aperture. In an ordinary lens that spot is evenly bright and ends with an edge. On a dot of light this is what people like about it. On letters it is less welcome. Every stroke of a letter gets two edges that lie a spot's width apart. They cross those of the next stroke, and the word seems to be there twice.

With `soft` the spot is brightest in the middle and fades out towards its rim. The word becomes one smooth shape.

<!-- shot: anim=0:4 ms=70 -->
```ass
{\camera(a)\dof(1333,80)\t(0,2000,\dof(600,80))\t(2000,4000,\dof(1333,80))}
{\camera(b)\dof(1333,80,0,0,1,1)\t(0,2000,\dof(600,80,0,0,1,1))\t(2000,4000,\dof(1333,80,0,0,1,1))}
{\3d(a)\an5\pos(240,70)\bord0\fs90\1c&H70C8FF&}. . . . .
{\3d(a)\an5\pos(240,175)\bord0\fs84}out of focus
{\3d(b)\an5\pos(720,70)\bord0\fs90\1c&H70C8FF&}. . . . .
{\3d(b)\an5\pos(720,175)\bord0\fs84}out of focus
```
![Two rows of dots with a word under each go out of focus and come back. On the left the dots become discs with an edge and the letters fall apart into double strokes. On the right the dots become round glows and the word one smooth shape](img/dof-soft.webp)

Both sides have the same `focus` and the same `aperture`. The left one has `soft` 0, the right one `soft` 1. How it goes with the other values:

<!-- shot: cells=dof cols=3 -->
```ass
{\camera\dof(222,60)}
{\camera\dof(222,60,0,0,1,0.5)}
{\camera\dof(222,60,0,0,1,1)}
{\camera\dof(222,60,6)}
{\camera\dof(222,60,6,0,1,1)}
{\camera\dof(222,78,0,0,1,1)}
{\3d\an5\pos(160,28)\bord0\fs80\1c&H70C8FF&}. . . . .
{\3d\an5\pos(160,98)\bord0\fs74}Blurry
```
![Dots and a word out of focus six times. First row: an even spot with an edge, a half soft one, a fully soft one. Second row: six blades, even and soft; and a fully soft spot with an aperture 1.3 times as large](img/dof-soft-values.png)

The first row: `soft` at 0, 0.5 and 1. The second row: six `blades` with `soft` 0 and 1, and a fully soft blur with a larger `aperture`.

- **The light stays the same.** What the rim loses, the middle gains. At 1 the middle of a spot is three times as bright as that of an even one.
- **It looks smaller.** The spot is as wide as before, but there is little light near its rim. To look as blurred as an even spot, a fully soft one needs an `aperture` 1.3 times as large (1.14 times at 0.5). The last cell shows this: 78 in place of 60.
- **It goes with the other values.** With `blades` the spot keeps its corners and fades towards its straight sides. `gain` makes it brighter as before.
- **It animates with `\t`**, as `focus`, `aperture`, `angle` and `gain` do. `\dof(800,45)\t(0,1000,\dof(800,45,0,0,1,1))` goes from an even spot to a soft one.
- `soft` is the sixth value, so the three before it have to be given: `\dof(800,45,0,0,1,1)`.

Which one to take:

| For | `soft` |
|---|---|
| dots, sparks and lamps in the background that should show as discs or hexagons | 0 |
| words that go out of focus and should stay calm, soft backgrounds | 0.5 to 1 |

Exactly: at the part `q` of the way from the middle to the rim (0 to 1), the spot has the brightness 16^(−`soft` · q²). At `soft` 1 this is a bell curve (a Gaussian, the curve of `\blur`), cut off at the rim, where a sixteenth is left.

`\blur` is no replacement for it. It softens the edges of the letters by the same amount everywhere. `\dof` blurs every card by its distance, together with [what is on the letters](#what-is-on-the-letters-is-blurred-too).

#### What is on the letters is blurred too

> *Changed in r5.3.1-vmod.1* for `\dof` and `\shutter`. There is nothing to switch on.

A lens does not know letters from what is printed on them. Everything that belongs to the card goes out of focus together: the letters, borders and shadows, and on them gradients, `\$noise`, `\$img`, the light of a [`\light`](#lights-light), the edge between the sung and the coming part of a `\kf`, and what [the script's own tags](made-tags.md) paint or put over and behind the line.

<!-- shot: cells=dofin cols=4 w=240 h=130 -->
```ass
{\1vc(&H3030FF&,&H3030FF&,&HFFC040&,&HFFC040&)}
{\1noise(26,0,2,3,0,1.8,0,&H2030FF&,&H20E0FF&,&HFFE0A0&,&HFF6020&)}
{\~my~bars()}
{\k0\kf200\1c&H40C0FF&\2c&H804020&}
```
![Four words, sharp in the first row and out of focus in the second: a gradient, a noise pattern, stripes and a half sung word. In the second row the patterns are as soft as the outlines](img/dof-inside.png)

In r5.3.1-vmod only the outline of the letters was blurred, and a pattern inside them stayed sharp. If a pattern is now too soft, bring the card closer to the `focus`, or make the `aperture` smaller.

These lie on the finished picture and not on the card, so they keep their edges: `\clip`, `\iclip` and [`\mask(name)`](#mattes-mask) without [`card`](#a-matte-on-the-card-card). `\blur` and `\be` soften edges alone, as ever: they are no lens.

#### Wide blurs at full size

> *Changed in r5.3.1-vmod.1.* There is nothing to switch on.

A blur up to 60 pixels wide is worked out at the full size of the picture. In r5.3.1-vmod that held only up to 20 pixels. Anything wider was made on a smaller copy of the picture, a half, a third and so on, and stretched back. That is quick, and it showed in two places:

- **A jump.** When a card slowly went out of focus, its look changed from one frame to the next at the moment the blur passed 20 pixels, and again at 40, 60 and so on. The edges of a large word changed by up to 9 of 255 levels at once.
- **Uneven spots.** The rim of a dot of light came out rough. Parts of a spot 50 pixels wide were off by up to 9 % of its brightness, and of one 90 pixels wide by up to 30 %.

![A dot of light 50 pixels wide, enlarged. In r5.3.1-vmod its rim is stepped and fades unevenly, in r5.3.1-vmod.1 it is round and even](img/dof-wide.png)

The same dot with `\dof`, 50 pixels wide and enlarged, in both versions.

Blurs wider than 60 pixels are still made smaller first, but the size goes down little by little with the width, so nothing jumps. Such a wide blur leaves no detail that the smaller copy could lose. The same goes for the bright middle of a soft blur from 24 pixels on, which has no edge at all.

On words the full size costs next to nothing. A card that fills most of the picture takes longer to draw than in r5.3.1-vmod when it is far out of focus.

Pixels are those of the video that is drawn on. The same script gives a blur twice as wide on a UHD video as on a Full HD one, and it looks the same.

#### What other programs call this

| Here | Elsewhere |
|---|---|
| `focus` | focal plane, focus distance |
| `aperture` | maximum blur size (Nuke's ZDefocus), blur radius (After Effects) |
| `blades`, `angle` | iris shape and rotation (After Effects' Camera Lens Blur), blades (Nuke) |
| `soft` | filter shape in Nuke's ZDefocus, counted the other way round: 1 is the even disc and 0 the bell curve. In photography it is an apodization filter, a glass that gets darker towards its rim, as in Fujifilm's APD and Sony's STF lenses |

### Motion blur: `\shutter`

`\shutter(angle[,phase])`, line, on the `\camera` line

Blurs the cards as a film camera does when the camera moves. The angle says how long the shutter stands open: 360 is the time of a whole frame, 180, the usual one, half of it. 0 is off, 720 the most. Only the camera's movement blurs, not a card's own `\move`. The faster the camera, the longer the blur.

The phase says when the shutter opens, in the same measure, counted from the frame's own time. Left out, it is minus half the angle: the shutter opens as long before that time as it closes after it, and the blur lies evenly about the card. With `\shutter(180,0)` it opens at the frame's time, so the blur runs ahead of the card. With `\shutter(180,-180)` it closes then, and the blur trails behind. After Effects has the same two settings, *Shutter Angle* and *Shutter Phase*.

<!-- shot: anim=0:3 ms=50 -->
```ass
{\camera(a)\cpos(230,135,-1333)\ctarget(230,135,0)\t(500,900,\cpos(730,135,-1333)\ctarget(730,135,0))\t(2000,2400,\cpos(230,135,-1333)\ctarget(230,135,0))}
{\camera(b)\shutter(180)\cpos(230,135,-1333)\ctarget(230,135,0)\t(500,900,\cpos(730,135,-1333)\ctarget(730,135,0))\t(2000,2400,\cpos(230,135,-1333)\ctarget(230,135,0))}
{\camera(c)\shutter(360)\cpos(230,135,-1333)\ctarget(230,135,0)\t(500,900,\cpos(730,135,-1333)\ctarget(730,135,0))\t(2000,2400,\cpos(230,135,-1333)\ctarget(230,135,0))}
{\3d(a)\an5\pos(480,50)\fs58\bord0\1c&HE0B080&}no shutter
{\3d(b)\an5\pos(480,135)\fs58\bord0}shutter 180
{\3d(c)\an5\pos(480,220)\fs58\bord0\1c&H80D0FF&}shutter 360
```
![Three lines seen by three cameras that make the same quick move: without a shutter the line stays sharp, with one it is smeared along its way, twice as far at 360 as at 180](img/shutter.webp)

Three cameras make the same quick move to the right and back, and each line is seen by one of them. The first camera has no `\shutter`: its line is sharp in every frame and jumps from place to place. The second has `\shutter(180)`: on the way its line is smeared along its path, over half the distance the picture moves in a frame. The third has `\shutter(360)` and smears over the whole distance. All three are sharp again where the cameras rest.

What is on the letters and goes along with them is smeared too: gradients, pictures, light, the edge of a `\kf` and patterns, [as with `\dof`](#what-is-on-the-letters-is-blurred-too) (r5.3.1-vmod.1). A pattern that is pinned to the screen stands still while the letters pass over it, so it stays sharp inside them: `\$noise` and `\mask` with `screen` 1, and a tag of the script's own whose formulas use only `x` and `y`. With [`bx` or `lx`](made-tags.md#a-place-on-the-letters) in its formulas such a tag goes along.

Aegisub does not tell the filter the frame rate. Write it in the script's header, `VideoFPS: 23.976`, or the blur is that of 25 frames a second.

### Lights: `\light`

`\light[(name)]`, line, fixed

The line draws nothing. Its `\1c` is the colour of the light. A scene with a light in it is dark where no light reaches.

| Tag | Default | Meaning |
|---|---|---|
| `\ltype(kind)` | `point` | `point`, `spot`, `parallel` or `ambient` (*fixed*) |
| `\lpos(x,y,z)` | at the default camera | where it is |
| `\ltarget(x,y,z)` | the middle, z 0 | where a spot or parallel light shines |
| `\lint<percent>` | 100 | strength |
| `\lcone(angle[,feather])` | 90, 50 | a spot's cone, and the percent of it that fades |
| `\lfall(type[,radius[,distance]])` | 0, 500, 500 | falls off with distance: 0 not at all, 1 smoothly to nothing over `distance`, 2 as real light does; full up to `radius` |

One light in front of a wall and a word, with other values:

<!-- shot: cells=lpos show=lint+lfall+ltype+lcone cols=3 -->
```ass
{\light\lpos(160,75,-150)\1c&HC0E0FF&\lint30}
{\light\lpos(160,75,-150)\1c&HC0E0FF&\lint90}
{\light\lpos(160,75,-150)\1c&HC0E0FF&\lint90\lfall(1,60,140)}
{\light\lpos(160,75,-150)\1c&HC0E0FF&\lint90\lfall(2,150)}
{\light\lpos(160,75,-150)\1c&HC0E0FF&\lint90\ltype(spot)\ltarget(160,75,0)\lcone(50,10)}
{\light\lpos(160,75,-150)\1c&HC0E0FF&\lint90\ltype(spot)\ltarget(160,75,0)\lcone(50,100)}
{\light\ltype(ambient)\lint10\1c&HFFFFFF&}
{\3d\an5\pos(160,75,30)\bord0\mat(100,70,0)\1c&HC8B8A8&\p1}m 0 0 l 700 0 700 400 0 400
{\3d\an5\pos(160,75)\fs70\bord0\mat(80,60,30,20)\1c&H4060F0&}Light
```
![A lit wall six times: a weak and a strong light, light that fades smoothly and as real light does, and a spot with a hard and a soft rim](img/light-values.png)

The first row: `\lint` 30 and 90, and the light of 90 fading smoothly: full up to 60 from the light and gone 140 further. The second row: the same light falling off as real light does beyond 150, and as a spot of 50 degrees whose rim is hard, then soft.

### How a card takes light: `\mat`

`\mat(ambient,diffuse,specular,shininess,metal,transmission)`, line, percent

Defaults 100, 50, 50, 5, 100, 0. `transmission` lets light from behind shine through. `\lit0` leaves a card out of the lighting.

<!-- shot: anim=0:4 -->
```ass
{\light\ltype(ambient)\lint15\1c&HFFC090&}
{\light\lpos(150,60,-160)\lint90\1c&H3090FF&\lfall(2,170)\t(0,2000,\lpos(810,60,-160))\t(2000,4000,\lpos(150,60,-160))}
{\light\lpos(810,220,-140)\lint90\1c&HFF7030&\lfall(2,150)\t(0,2000,\lpos(150,220,-140))\t(2000,4000,\lpos(810,220,-140))}
{\3d\an5\pos(480,135)\fs120\bord0\mat(60,60,20,20)}Two lights
```
![An orange and a blue light that pass over a line and cross](img/light.webp)

What each value of `\mat` does. A white light stands at the top left, close to the word, and a blue one behind it:

<!-- shot: cells=mat cols=3 -->
```ass
{\light\lpos(70,20,-120)\lint70\1c&HFFFFFF&}
{\light\lpos(250,75,200)\lint150\1c&HFFA040&}
{\light\ltype(ambient)\lint25\1c&HFFFFFF&}
{\3d\an5\pos(160,75)\fs80\bord0\1c&H5070E0&\mat(100,50,50,5)}Matter
{\3d\an5\pos(160,75)\fs80\bord0\1c&H5070E0&\mat(0,50,50,5)}Matter
{\3d\an5\pos(160,75)\fs80\bord0\1c&H5070E0&\mat(100,100,0)}Matter
{\3d\an5\pos(160,75)\fs80\bord0\1c&H5070E0&\mat(100,20,100,60)}Matter
{\3d\an5\pos(160,75)\fs80\bord0\1c&H5070E0&\mat(100,20,100,60,0)}Matter
{\3d\an5\pos(160,75)\fs80\bord0\1c&H5070E0&\mat(100,50,50,5,100,80)}Matter
```
![One lit word six times: the defaults, without ambient light, matt, with a narrow gloss, with a white gloss, and with light shining through from behind](img/mat-values.png)

The first row: the defaults; an `ambient` of 0, where the card takes nothing of the light that is everywhere and is dark away from the lamp; and `diffuse` alone, a matt surface. The second row: little `diffuse` and much `specular` with a `shininess` of 60, a narrow gloss near the lamp; the same with `metal` at 0, where the gloss has the light's colour and not the card's; and a `transmission` of 80, which lets the light behind the card shine through it.

### Shadows: `\lshadow`, `\cast`, `\accept`

| Tag | On | Meaning |
|---|---|---|
| `\lshadow(darkness[,size])` | the light | casts shadows, in percent; a larger `size` makes them softer |
| `\cast1` | a card | casts a shadow |
| `\cast2` | a card | casts a shadow and is not drawn itself |
| `\accept0` | a card | takes no shadow |

<!-- shot: anim=0:4 -->
```ass
{\light\lpos(80,-60,-420)\lint70\lshadow(85,30)\1c&HFFFFFF&\t(0,2000,\lpos(880,-60,-420))\t(2000,4000,\lpos(80,-60,-420))}
{\light\ltype(ambient)\lint30\1c&HFFE0C0&}
{\3d\an5\pos(480,135,90)\bord0\mat(100,50,0)\1c&HC8B8A8&\p1}m 0 0 l 1200 0 1200 400 0 400
{\3d\an5\pos(480,135)\bord0\cast1\mat(100,50,0)\1c&H4060F0&}Shadow
```
![Letters whose soft shadow on a wall moves as the light does](img/shadow.webp)

The two values of `\lshadow`:

<!-- shot: cells=lshadow cols=3 -->
```ass
{\light\lpos(60,-40,-200)\lint80\1c&HFFFFFF&\lshadow(40,8)}
{\light\lpos(60,-40,-200)\lint80\1c&HFFFFFF&\lshadow(95,8)}
{\light\lpos(60,-40,-200)\lint80\1c&HFFFFFF&\lshadow(95,24)}
{\light\ltype(ambient)\lint30\1c&HFFE0C0&}
{\3d\an5\pos(160,75,40)\bord0\mat(100,50,0)\1c&HC8B8A8&\p1}m 0 0 l 700 0 700 400 0 400
{\3d\an5\pos(160,75)\fs70\bord0\cast1\mat(100,50,0)\1c&H4060F0&}Shade
```
![A word that casts a shadow on a wall three times: a light shadow, a dark one, and a dark soft one](img/lshadow-values.png)

A `darkness` of 40 and of 95, and the dark shadow with a `size` of 24, which makes it soft.

### Glare behind cards: `\occl`

`\occl(x,y,z[,radius[,strength]])`, line

For the glare you draw around a light. A light that something hides has no glare: 3D programs call that *occlusion*. The line fades when a card with `\cast` stands between the point `x,y` and the camera. `z` is the light's distance in front of the camera, `radius` the light's size, `strength` a percent. `\occl` alone turns it off.

<!-- shot: anim=0:4 ms=80 -->
```ass
{\an5\pos(300,150)\bord0\blur4\p1}m 0 0 l 12 0 12 12 0 12
{\an5\pos(660,150)\bord0\blur4\p1}m 0 0 l 12 0 12 12 0 12
{\3d\an5\move(1340,150,-380,150,0,4000)\fs150\bord0\cast1\1c&H584030&}ECLIPSE
{\an5\pos(300,150)\bord0\blur36\1c&H70D0FF&\blend(add)\p1}m 0 0 l 80 0 80 80 0 80
{\an5\pos(660,150)\bord0\blur36\1c&H70D0FF&\blend(add)\occl(660,150,2000,8)\p1}m 0 0 l 80 0 80 80 0 80
{\an5\pos(300,30)\fs30\bord0\1c&HA09080&}glare alone
{\an5\pos(660,30)\fs30\bord0\1c&HA09080&}glare with occl
```
![Two lamps with a glare, and a word that passes in front of them: the right glare goes out while a letter hides its lamp](img/occl.webp)

Two lamps (the first two lines), a word that passes in front of them as a card with `\cast1`, and a glare for each lamp, drawn above everything so that it can shine over the word's edges. The left glare knows nothing of the word and stays lit in front of the letters. The right one has `\occl` with its lamp's place, and a distance behind the card: it goes out while a letter covers the lamp and comes back in the gaps.

What each value does:

<!-- shot: cells=occl cols=4 w=240 h=130 anim=0:4 ms=80 -->
```ass
{\an5\pos(120,65)\bord0\blur3\p1}m 0 0 l 10 0 10 10 0 10
{\3d\an5\move(430,65,-190,65,0,4000)\fs90\bord0\cast1\1c&H584030&}ECLIPSE
{\an5\pos(120,65)\bord0\blur26\1c&H70D0FF&\blend(add)\occl(120,65,2000,6)\p1}m 0 0 l 60 0 60 60 0 60
{\an5\pos(120,65)\bord0\blur26\1c&H70D0FF&\blend(add)\occl(120,65,2000,45)\p1}m 0 0 l 60 0 60 60 0 60
{\an5\pos(120,65)\bord0\blur26\1c&H70D0FF&\blend(add)\occl(120,65,2000,6,50)\p1}m 0 0 l 60 0 60 60 0 60
{\an5\pos(120,65)\bord0\blur26\1c&H70D0FF&\blend(add)\occl(120,65,100,6)\p1}m 0 0 l 60 0 60 60 0 60
```
![A word passes in front of a lamp four times: the glare goes out behind every stroke, only gets weaker, goes half out, and stays](img/occl-values.webp)

A small `radius` is a point of light: the glare goes out as soon as a stroke of a letter covers it, and comes back in every gap. A `radius` of 45 is a wide lamp, of which the strokes cover only a part at a time: the glare gets weaker while the word passes and never goes out. A `strength` of 50 takes half of the glare away behind a stroke. In the last cell `z` is 100, nearer to the camera than the card, so the word passes behind the light and hides nothing.

### Mattes in a scene: `front`, `behind`, `z`, `card`

> New in r5.3.1-vmod.1.

`\mask(name[,channel[,black,white[,gamma]]][,card])`, text

A line with [`\mask(name)`](#mattes-mask) is seen as far as the [group](#layer-groups-group) `name` says: that group is its matte. The group can hold `\3d` cards, and the camera sees them as it sees any other card. The channels `a`, `l`, `r`, `g`, `b` and `rgb` then read the finished, flat picture of the group. It doesn't say how far away anything in it was, and it stays on the screen while the line's own card turns. Two more things are possible in a scene:

- **Depth.** Three channels read how far away the matte is: `front`, `behind` and `z`.
- **A matte that lies on the card.** The word `card` at the end of the tag.

| Form | The line is seen | For |
|---|---|---|
| `\mask(m,front)` | where it is in front of the matte, and where the matte has nothing | letters that go through a ring, behind a pillar, into the ground; cards that cut through each other |
| `\mask(m,behind)` | only where it is behind the matte | something seen only through a window or a lens |
| `\mask(m,z,near,far)` | by how far away the matte is | fog, a scan that runs through the scene |
| `\mask(m,card)` | as with `\mask(m)`, with the matte lying on the line's own card | wipes, blinds, dissolves and cuts that turn with the card |

#### In front or behind: `front`, `behind`

Cards are sorted by the depth of the point where each one stands, and are then drawn whole, one over the other. That is enough for cards that stand one behind the other. A ring round a word is in front of the word and behind it at the same time, and no order of drawing gets that right. `front` compares the two at every pixel:

<!-- shot: anim=0:6 ms=60 w=470 h=220 -->
```ass
{\camera\cpos(235,-90,-880)\ctarget(235,108,0)\t(0,3000,\cpos(235,330,-880))\t(3000,6000,\cpos(235,-90,-880))}
{\group(ring)\3d\an5\pos(235,110,0)\frx90\bord0\1c&H50A8FF&\p1}m 410 205 b 410 318 318 410 205 410 92 410 0 318 0 205 0 92 92 0 205 0 318 0 410 92 410 205 m 373 205 b 373 112 298 37 205 37 112 37 37 112 37 205 37 298 112 373 205 373 298 373 373 298 373 205
{\3d\an5\pos(235,110,0)\fs104\bord0\1c&HF4F0E8&\mask(ring,front)}SATURN
```
![A camera goes up and down in front of a ring round a word: the ring passes in front of the letters on the near side and behind them on the far side](img/mask-ring.webp)

The ring is an ordinary group that is shown, and the line that reads it stands above it, on a higher layer or later in the script. The ring needn't be drawn a second time as a hidden matte. The edges join without a seam. The same ring and word, with what each form leaves of the word:

<!-- shot: cells=mask cols=2 w=470 h=220 -->
```ass
{\camera\cpos(235,0,-880)\ctarget(235,108,0)}
{\group(ring)\3d\an5\pos(235,110,0)\frx90\bord0\1c&H50A8FF&\p1}m 410 205 b 410 318 318 410 205 410 92 410 0 318 0 205 0 92 92 0 205 0 318 0 410 92 410 205 m 373 205 b 373 112 298 37 205 37 112 37 37 112 37 205 37 298 112 373 205 373 298 373 373 298 373 205
{\3d\an5\pos(235,110,0)\fs104\bord0\1c&HF4F0E8&\mask}SATURN
{\3d\an5\pos(235,110,0)\fs104\bord0\1c&HF4F0E8&\mask(ring,front)}SATURN
{\3d\an5\pos(235,110,0)\fs104\bord0\1c&HF4F0E8&\mask(ring,front,0,90)}SATURN
{\3d\an5\pos(235,110,0)\fs104\bord0\1c&HF4F0E8&\mask(ring,behind)}SATURN
```
![A ring round a word: drawn over the ring everywhere, cut where the ring is in front, cut softly, and seen only where the ring is in front of it](img/mask-front.png)

In the first cell `\mask` has no value, which turns it off, and the word lies over the whole ring.

The line may move through the scene as well. Here a word comes from far behind a ring, flies through it and on towards the viewer. While it is behind, the ring hides a part of it, and from the ring on it is in front:

<!-- shot: w=960 h=270 anim=0:4 ms=60 -->
```ass
{\camera\cpos(250,60,-900)\ctarget(480,135,0)}
{\group(ring)\3d\an5\pos(480,135,0)\fscx46\fscy46\bord0\1c&H50A8FF&\p1}m 410 205 b 410 318 318 410 205 410 92 410 0 318 0 205 0 92 92 0 205 0 318 0 410 92 410 205 m 373 205 b 373 112 298 37 205 37 112 37 37 112 37 205 37 298 112 373 205 373 298 373 373 298 373 205
{\3d\an5\pos(480,135,1100)\t(0,4000,\z-560)\fs56\bord0\1c&HF4F0E8&\mask(ring,front)}FLY BY
```
![The words Fly by come from far away through a standing ring and past it towards the viewer](img/mask-through.webp)

**A soft edge.** For these two channels, `black` and `white` are distances in script pixels. They say how far the line is in front of the matte (or behind it, for `behind`) where it is gone and where it is whole. Both are 0 unless you give them, which makes a hard edge. With `\mask(ring,front,0,90)` the line fades over the last 90 pixels before it touches the ring. That suits smoke, light and glow, where a hard cut would give away that they are flat.

**Cards that cut through each other.** Put them into one group, and let each of them read that group. A line that reads its own group sees the lines that are drawn before it:

<!-- shot: cells=mask cols=2 w=470 h=220 anim=0:6 ms=60 -->
```ass
{\camera\cpos(235,30,-760)\ctarget(235,110,0)}
{\group(s)\3d\an5\pos(235,110,0)\fry45\t(0,6000,\fry405)\fs110\bord0\1c&H50A8FF&}CROSS
{\group(s)\3d\an5\pos(235,110,0)\fry-45\t(0,6000,\fry315)\fs110\bord0\1c&HF0D080&\mask}ROADS
{\group(s)\3d\an5\pos(235,110,0)\fry-45\t(0,6000,\fry315)\fs110\bord0\1c&HF0D080&\mask(s,front)}ROADS
```
![Two words that cross in the middle and turn: without the tag the second lies over the first all the time, with front each is in front on its own side](img/mask-cross.webp)

This works with any number of cards. The first one drawn has nothing to read and can do without the tag, as here, if it is on a lower layer: on one and the same layer the farthest card is drawn first, and which one that is changes as they turn. The depth test is not on by itself, as it would change scripts that count on the order of drawing.

#### How far away: `z`

`\mask(m,z,near,far)` reads the distance from the camera, the same that [`\dof`](#depth-of-field-dof) takes as its `focus`. The line is gone where the matte is at `near` or closer, and whole where it is at `far` or beyond. Always give the two distances.

<!-- shot: cells=mask cols=2 w=470 h=220 -->
```ass
{\camera\cpos(235,60,-900)\ctarget(235,95,400)}
{\group(s)\3d\an5\pos(430,-20,1500)\fs100\bord0\1c&H5AA0F0&}FOUR
{\group(s)\3d\an5\pos(90,20,900)\fs100\bord0\1c&H5AA0F0&}THREE
{\group(s)\3d\an5\pos(370,90,400)\fs100\bord0\1c&H5AA0F0&}TWO
{\group(s)\3d\an5\pos(140,140,0)\fs100\bord0\1c&H5AA0F0&}ONE
{\an7\pos(0,0)\bord0\1c&HB0C4D6&\mask(s,z,900,2600)\p1}m 0 0 l 470 0 470 220 0 220
{\an7\pos(0,0)\bord0\1c&HB0C4D6&\mask(s,z,1400,900)\p1}m 0 0 l 470 0 470 220 0 220
```
![Four words, one behind the other, with fog that gets thicker with distance, and with a light that falls on the near ones only](img/mask-z.png)

The last lines are the fog: a flat plate over the whole picture, in the colour of the fog. It reads the words below it and covers them more, the farther away they are. `near` above `far` turns it around, as in the second cell: only what is close gets covered.

Where the group has drawn nothing there is no distance, and the line is gone, so the fog stays off the video.

The distances are those from the camera, so the fog clears where the camera goes. Here it has the colour of the night behind the words, and they come out of it one after another:

<!-- shot: w=960 h=270 anim=0:6 ms=60 hold=1000 -->
```ass
{\camera\cpos(480,90,-900)\ctarget(480,125,4000)\t(0,5000,\~vmoe~curve(ease(p, 1.5))\cpos(480,90,2100))}
{\group(s)\3d\an5\pos(480,125,2900)\fs130\bord0\1c&H5AA0F0&}FOG
{\group(s)\3d\an5\pos(120,100,2100)\fs130\bord0\1c&H5AA0F0&}THE
{\group(s)\3d\an5\pos(850,130,1300)\fs130\bord0\1c&H5AA0F0&}OF
{\group(s)\3d\an5\pos(110,120,500)\fs130\bord0\1c&H5AA0F0&}OUT
{\an7\pos(0,0)\bord0\1c&H2A2119&\mask(s,z,500,2000)\p1}m 0 0 l 960 0 960 270 0 270
```
![A flight past three words to a fourth: each of them comes out of the dark as the camera gets near](img/mask-fog.webp)

The distances move with `\t`. Here a bright plate covers what is nearer than a distance that grows, so the light runs through the scene from the front to the back:

<!-- shot: anim=0:3 ms=60 w=470 h=220 -->
```ass
{\camera\cpos(235,60,-900)\ctarget(235,95,400)}
{\group(s)\3d\an5\pos(430,-20,1500)\fs100\bord0\1c&H7A5030&}FOUR
{\group(s)\3d\an5\pos(90,20,900)\fry-50\fs100\bord0\1c&H7A5030&}THREE
{\group(s)\3d\an5\pos(370,90,400)\fry50\fs100\bord0\1c&H7A5030&}TWO
{\group(s)\3d\an5\pos(140,140,0)\fry-40\fs100\bord0\1c&H7A5030&}ONE
{\an7\pos(0,0)\bord0\1c&HFFE0B0&\mask(s,z,750,650)\t(0,3000,\mask(s,z,2650,2550))\blend(add)\p1}m 0 0 l 470 0 470 220 0 220
```
![A light runs through four turned words from the first to the last](img/mask-scan.webp)

#### A matte on the card: `card`

A matte lies on the screen. If the line's card turns or the camera moves, the letters slide away under it. With `card` as the last value, it lies on the card of the line that reads it, and turns, moves and gets smaller with it:

<!-- shot: cells=mask cols=2 w=470 h=220 anim=0:4 ms=60 -->
```ass
{\group(m,hide)\an7\pos(85,25)\bord0\p1}m 0 44 l 300 44 300 52 0 52 m 0 58 l 300 58 300 66 0 66 m 0 72 l 300 72 300 80 0 80 m 0 86 l 300 86 300 94 0 94 m 0 100 l 300 100 300 108 0 108 m 0 114 l 300 114 300 122 0 122 m 0 128 l 300 128 300 136 0 136
{\3d\an5\pos(235,110)\fry-60\t(0,2000,\~vmoe~curve(ease(p, 2))\fry60)\t(2000,4000,\~vmoe~curve(ease(p, 2))\fry-60)\fs100\bord0\1c&H70D0FF&\mask(m)}BLIND
{\3d\an5\pos(235,110)\fry-60\t(0,2000,\~vmoe~curve(ease(p, 2))\fry60)\t(2000,4000,\~vmoe~curve(ease(p, 2))\fry-60)\fs100\bord0\1c&H70D0FF&\mask(m,card)}BLIND
```
![A word behind a blind turns from side to side: with the matte on the screen the bars stay level, with card they turn with the word](img/mask-card.webp)

The matte may move on the card. This is the [soft wipe](#soft-wipe) on a turned card that a camera goes past, and its edge leans as the letters do:

<!-- shot: w=960 h=270 anim=0:4 ms=60 hold=600 -->
```ass
{\camera\cpos(180,20,-760)\ctarget(480,135,0)\t(0,4000,\cpos(780,20,-760))}
{\group(w,hide)\an7\move(-1300,0,-60,0,200,2800)\bord0\blur22\p1}m 0 0 l 1160 0 1060 270 0 270
{\3d\an5\pos(480,135)\q2\fs104\bord0\1c&H4A4038&}SOFT WIPE
{\3d\an5\pos(480,135)\q2\fs104\bord0\1c&H70D0FF&\mask(w,card)}SOFT WIPE
```
![A soft slanted edge runs along the words Soft wipe on a turned card while the camera passes](img/mask-card-wipe.webp)

**How to place it.** Write the line and its matte as flat lines first, without `\3d`, turns or camera, and put the matte where it should cut. Then add `\3d` and the rest to the line and `card` to its `\mask`. The matte stays flat. It is laid out for the line at its `\pos`, or where its `\move` begins, before anything turns it.

- `card` goes with the channels `a`, `l`, `r`, `g`, `b` and `rgb`. It may stand right behind the name: `\mask(m,card)`, `\mask(m,l,0.2,0.8,card)`.
- The cut belongs to the card, so `\dof` and `\shutter` blur it along with the letters. The edge of a matte on the screen stays sharp.
- `\clip` is on the screen too, and the camera doesn't move it. A matte with `card` is the clip that goes with a card.
- A matte is as large as the picture and has its pixels. What of the card would lie outside the picture, laid flat, reads nothing, and on a card close to the camera the edges of the matte get softer.
- On a line without `\3d`, `card` changes nothing.

#### What counts as depth

- **The matte's cards** each count at every pixel with their own distance there, turned cards too. Letters, borders, shadows and [layers of the script's own tags](#the-layers-of-the-scripts-own-tags) all lie on the card of their line.
- **Light has no depth.** The [`\rays`](#light-rays-rays) of a line and a glow made with [`\blend(bloom)`](#glow-bloom) shine over the whole scene. A matte cuts the letters that they come from.
- **The line** counts in the same way.
- **A line without `\3d`** has no place in the scene. It lies on the picture, in front of all cards, whether it is the matte or the line that reads it.
- **On the same plane**, the line that reads is in front.
- **Two cards at each pixel.** Where several cards of the group cover a pixel, the nearest and the next one behind it are told apart, so a line can go between them. Through a see-through card, the ones farther back count as being where the second one is. Put them into groups of their own if that shows.
- **Same camera.** The distances are those from each card's own camera, so use cards of one scene (`\3d(name)`).

`black`, `white` and `gamma` animate with `\t`, as in every `\mask`.

#### What other programs call this

| Here | Elsewhere |
|---|---|
| `\mask(name)` | track matte (After Effects). It is read from the finished picture of the matte's layer |
| `front` | holdout, or holdout matte: cutting out of one element what another one in front of it hides. Nuke does it by depth in its DeepHoldout node. When whole pictures are put together by depth, it is a Z merge (Nuke's ZMerge) |
| `front` with a soft edge | soft particles in Unity, Depth Fade in Unreal Engine: smoke fades out just before it would cut into a wall |
| `z` | the depth channel, Z pass or depth pass, that 3D programs write beside the picture. After Effects reads such a channel with Depth Matte, which cuts at a distance and has a feather, and with Fog 3D. Blender has a Mist pass for fog |
| `card` | a layer mask: it lies in the layer's own coordinates and is turned with the layer |

A depth channel holds one distance for each pixel. Nuke's manual warns that a Z merge can go wrong at see-through and motion-blurred edges for that reason. Its way out is deep images, which keep many distances for every pixel and need a lot of memory. Two for each pixel, as here, are enough for a line between two cards.

## In other programs, and how it is done

Most of these effects have a name in the film and games industry. It helps to find examples and to bring a look over from another program. The methods are published ones, given in the last column, and the code that does them is this filter's own. So a value here does not mean the same as the value of that name elsewhere, and the pictures are not meant to be equal.

| Tag | Elsewhere | How it is done here |
|---|---|---|
| `\$vc` | 4-Color Gradient (After Effects) | the four corners' colours, mixed by the distance across and down (bilinear) |
| `\$noise` | Turbulent Noise (After Effects) | [Perlin's improved noise](https://cs.nyu.edu/~perlin/noise/), in octaves of half the strength each. `warp` moves the place that is read by two more such patterns |
| `\~vmoe~curve` | easing. Easy Ease and the graph editor (After Effects), `transition-timing-function` (CSS) | powers, Robert Penner's curve for `back`, Bézier curves solved by halving and Newton's method, Catmull-Rom for `spline` |
| `\dither` | dither | [ordered dither](https://en.wikipedia.org/wiki/Ordered_dithering) with an even 8 × 8 pattern (Bayer, 1973) |
| `\embolden` | [see there](#thicker-and-thinner-strokes-embolden) | each point of the outline goes outwards, so that both its edges stay parallel |
| `\bloom` | bloom in games, Glow (After Effects) | a [Gaussian pyramid](https://persci.mit.edu/pub_abstracts/pyramid83_abs.html) (Burt and Adelson, 1983): the light at half the size again and again, each blurred, all added up. It is laid on as 1 − e^(−light), so a strong core runs to white and never clips |
| `\glass` | refraction, a displacement map | the letters' coverage, blurred by the bevel, is read as heights. The slope at a pixel says from how far aside the picture behind it is taken |
| `\rays` | light rays, light shafts, god rays. CC Light Rays (After Effects) | a radial blur, as in [GPU Gems 3](https://developer.nvidia.com/gpugems/gpugems3/part-ii-light-and-shadows/chapter-13-volumetric-light-scattering-post-process), but not from single samples: running sums along each ray on a polar grid give the exact sum for any length, without steps |
| `\motionblur`, `\shutter` | motion blur, shutter angle, shutter phase | the mean of the coverage along the way of each pixel while the shutter is open, with a sample for every pixel of the longest way |
| `\dblur` | Directional Blur (After Effects) | the same along a straight line |
| `\3d`, `\camera` | a 3D layer (After Effects), a Card (Nuke) | perspective projection of a plane |
| `\light`, `\mat` | a 3D layer's Material Options (After Effects): ambient, diffuse, specular, shininess, metal | [Blinn's model](https://doi.org/10.1145/563858.563893) of 1977: diffuse light by the angle to the light, the highlight by the half-way vector |
| `\lcone`, `\lfall` | Cone Feather, Falloff | the light grows weaker with the distance: along a smooth curve down to nothing, or by its square as real light does |
| `\cast`, `\accept` | Casts Shadows, Accepts Shadows | from the pixel to each light the line of sight is tested against the other cards. There is no shadow map, so no steps at the edge of a shadow |
| `\occl` | occlusion of a lens flare | the share of the light's disc that the cards leave free |
| `\dof` | [see there](#depth-of-field-dof) | a sum over the iris, row by row from running sums |
| `\mask(name)` | [track matte, holdout](#mattes-in-a-scene-front-behind-z-card) | the depth of the two nearest cards at each pixel |
| `\sweep` | CC Light Sweep (After Effects) | a band of light by the distance from a line that moves over the word |
| tags of the script's own | [see there](made-tags.md#what-other-programs-call-this) | |

## Old scripts

Some tag changes in r5.3.1-vmod were wrong and are taken back in r5.3.1-vmod.1: `\blur`, `\xblur`, `\yblur`, `\fsvp`, `\fshp`, `\jitter`, `\rnd`, `\rndx`, `\rndy` and `\rndz` count as they did before it. Only scripts made with r5.3.1-vmod need new values for them.

What r5.3.1-vmod.1 draws differently than r5.3.1-vmod and all builds before it:

| Tag | Before | In r5.3.1-vmod.1 | To keep the old look |
|---|---|---|---|
| `\blur`, `\xblur`, `\yblur`, `\be` | rounded down, and in visible steps | about 3 levels of 255 brighter, without the steps ([more](#soft-edges-without-steps)) | – |
| `\blur`, `\xblur`, `\yblur` in a script with `ScaledBorderAndShadow: yes`, on a video of another size than the script | script pixels in r5.3.1-vmod, pixels of the video in all builds before it | pixels of the video ([more](#what-blur-counts-in)) | for the look of r5.3.1-vmod, give `LayoutResX` and `LayoutResY` the size of `PlayRes` |
| `\$noise`, `\mask` with numbers, `\$img` | the pattern shook a little under a moving word | it holds still, up to a pixel or two beside its old place ([more](#a-pattern-on-the-letters-screen-2)) | – |
| `\mask(name)` on a line with a layer of the script's own | the layer stayed whole | the matte covers it too ([more](#the-layers-of-the-scripts-own-tags)) | draw the layer with a line of its own, without the `\mask` |
| `\bloom` with a high `strength` | ended with an edge | fades out, up to 3 levels of 255 brighter at its end at `strength` 5, 8 at 13.6 ([more](#glow-bloom)) | – |
| patterns, gradients and pictures on cards under `\dof` or `\shutter` | stayed sharp inside blurred letters | blurred with the letters ([more](#what-is-on-the-letters-is-blurred-too)) | bring the card closer to the `focus`, or make the `aperture` smaller |
| `\fscx`, `\fscy` with a fraction | the fraction was cut off | it counts ([more](#font-scale)) | leave the fraction out |
| letters larger than about 300 to 512 pixels, depending on the font | not drawn, or folded over | whole ([more](#very-large-letters)) | leave the line out |
| `\clip`, `\iclip` with a drawing | one pixel of the video too high | where the drawing is ([more](#where-a-vector-clip-cuts)) | move the drawing up by one pixel |
| `\frx`, `\fry` on a video of another size than the script | seen from 312.5 script pixels | from 312.5 pixels of the video: on a larger video the line leans more ([more](#where-the-eye-of-frx-and-fry-stands)) | give `LayoutResX` and `LayoutResY` the size of `PlayRes` |
| `\fsvp`, `\fshp`, `\jitter` on a video of another size than the script | script pixels in r5.3.1-vmod, pixels of the video in all builds before it | pixels of the video ([more](#what-be-fsvp-and-jitter-count-in)) | for the look of r5.3.1-vmod, give `LayoutResX` and `LayoutResY` the size of `PlayRes` |
| `\be`, `\jitter` with a fraction | the fraction was cut off | it counts ([more](#what-be-fsvp-and-jitter-count-in)). `\jitter(1.2,1.2,1.2,1.2)` shakes a little farther than by 1, and to other places | leave the fraction out |
| `\be9` and up | the soft edge was cut off close to the letters | it has one pixel more room, and from `\be25` on two ([more](#what-be-fsvp-and-jitter-count-in)) | – |
| `\fs`, `\k`, `\kf`, `\ko`, and `\clip`, `\iclip` with four numbers, with a fraction | the fraction was cut off | it counts ([more](#fractions-in-fs-k-and-clip)) | leave the fraction out |
| `\frx`, `\fry`, `\frz` with angles of many turns | each turn ended 0.0106 degrees short | full turns ([more](#full-turns-frx-fry-frz)) | multiply the angles by 0.99997050745 |
| `\$img`, `\$vc`, `\$va` with `\blur` | laid over the letter with twice the room that the blur needs | with the room it needs: an image lies farther right and higher, by 3 pixels at `\blur1`, 7 at `\blur4`, 13 at `\blur8` ([more](#an-image-under-a-blur)) | add these pixels to both offsets |
| `\1img` with see-through parts, `\1va`, inside a border | the border's colour showed through | the video shows ([more](#see-through-parts-inside-a-border)) | a line in the border's colour below |
| `\k0`, and a word right behind `\kt` | changed with the syllable before it | changes at its own time ([more](#fractions-in-fs-k-and-clip)) | take the `\k0` out |
| `\1img`, or `\1c`, `\1a` in a `\t`, before a `\2vc` or `\2va`, and the other way round | the gradient on one fill undid them on the other | both are there ([more](#a-gradient-to-the-level)) | take them out |
| `\$img` inside a `\t`, with the name of another image | the name was passed over | the other image, from the start of the `\t` on ([more](#an-image-inside-a-t)) | name the first image there |
| `\$vc`, `\$va` inside a `\t`, over a `\$img` or `\$noise` | took the image away from the line's first frame on | the image stays until the `\t` begins ([more](#before-a-t-begins)) | write the gradient outside the `\t` |
| a new seed of `\jitter` inside a `\t` | counted from the line's first frame on | counts from the start of the `\t` on ([more](#before-a-t-begins)) | write the seed outside the `\t` |
| `\k`, `\kf`, `\ko` before the syllable's time | the first column of a word could be in `\1c` | all of it is in `\2c` ([more](#before-a-syllable-is-sung)) | – |
| `\$img` inside a `\t`, without offsets | stayed where it was | goes to 0,0 ([more](#an-image-inside-a-t)) | write the offsets |
| see-through colours, and `\$vc` with four equal colours | up to a level or two off | exact ([more](#a-see-through-colour-to-the-level)) | – |
| `\frx`, `\fry` on a drawing at `\p2` to `\p5` | a perspective that is far too strong | as at `\p1` ([more](#drawings-in-perspective-p2-and-up)) | – |
| drawings at `\p6` and up, `\clip(6,...)` and up | too small: 62 percent at 6, half of that with every step | as large as written ([more](#drawings-in-perspective-p2-and-up)) | write the drawing smaller |
| `\rnd`, `\rndx`, `\rndy`, `\rndz` | 1 was 1 script pixel in r5.3.1-vmod | 1 is 1/8 of a pixel of the video, as from r1 to r5.3.1 ([more](#what-rnd-counts-in)) | multiply the values of a script made with r5.3.1-vmod by 8, up to `\rnd4`; for a video of another size than the script, also give `LayoutResX` and `LayoutResY` the size of `PlayRes` |
| `\jitter` on a drawing at `\p2` and up | divided by the scale of the drawing | as far as letters | divide the value by 2 at `\p2`, 4 at `\p3`, 8 at `\p4` |
| `\z` and `\pos(x,y,z)` on a drawing at `\p2` and up with `\3d` | divided by the scale of the drawing | script pixels ([more](#depth-of-a-drawing-on-a-card)) | divide the depth by 2 at `\p2`, 4 at `\p3`, 8 at `\p4` |
| `\kf` on letters with a border or a blur | too fast, and through early | at one speed over the letters ([more](#the-edge-of-a-sung-syllable-kf)) | – |
| `\moves3`, `\moves4` whose first two points are the same | stood still, then jumped | follows the path ([more](#spline-move)) | `\pos` |
| `\mover`, `\moves3`, `\moves4` on cards that pass one another | the first place said which card is in front | the place of the moment says it ([more](#cards-and-the-camera-3d-camera)) | give the cards layers |
| borders, blurs, `\frx`, `\fry` in a script with `LayoutResX` and `LayoutResY` | the two keys were passed over | drawn as on a video of that size ([more](#the-size-a-script-was-made-for-layoutresx-layoutresy)) | take the two keys out |
| `\shad` with a border thinner than a sixteenth of a pixel, as at the end of `\t(\bord0)` | no shadow | the shadow of the letters ([more](#the-shadow-of-a-very-thin-border)) | `\shad0` there |
| `\rays` | a thin dark line round the letters | no line ([more](#light-rays-rays)) | – |
| `\dof` with a blur wider than 20 pixels | made on a smaller picture, with a jump at 20, 40, 60 pixels | at full size up to 60 pixels, without jumps ([more](#wide-blurs-at-full-size)) | – |
| `\rays` on a card under `\dof` or `\shutter` | lost light where the card was blurred | as bright as on a sharp card ([more](#light-rays-rays)) | a lower strength |
| `\$a` or `\alpha` before `\$img`, and a see-through colour in the style | did not count for the image | counts ([more](#the-opacity-of-an-image)) | `\$a&H00&` behind the image |

What r5.3.1-vmod draws differently than r5.2.7b, and how to keep the old look:

| Tag | Before | In r5.3.1-vmod | To keep the old look |
|---|---|---|---|
| `\blend(sub)`, `\blend3` | the line minus the picture | the picture minus the line | use `\blend(rsub)` |
| `\rnd`, `\rndx`, `\rndy`, `\rndz` | 1 is 1/8 of a pixel of the video | 1 is 1 script pixel; [taken back in r5.3.1-vmod.1](#what-rnd-counts-in) | use r5.3.1-vmod.1 |
| `\org` with times | the times were far too long | milliseconds | – |
| `\z`, `\$img` | video pixels | script pixels | the same where the video has the script's size |
| `\fsvp`, `\fshp`, `\jitter` | video pixels | script pixels; [taken back in r5.3.1-vmod.1](#what-be-fsvp-and-jitter-count-in) | the same where the video has the script's size |
| `\movevc` with times | the times grew with the video | milliseconds | the same where the video has the script's size |
| `\blur`, `\xblur`, `\yblur` | video pixels | script pixels with `ScaledBorderAndShadow: yes`; [taken back in r5.3.1-vmod.1](#what-blur-counts-in) | the same where the video has the script's size |
| opaque box (`BorderStyle: 3`) with `\frx`, `\fry` or `\z` | came apart from its text | turns with its text | – |
| a plain colour beside `\$vc`, `\$img` or `\$noise`: `\1c` after `\1vc`, the karaoke colour beside a gradient, an image or a pattern | those letters were not drawn | drawn in the plain colour ([what changed](#a-plain-colour-beside-a-gradient)) | hide them: `\1a&HFF&` or `\2a&HFF&` |
| `\t` with `\c` or `\1c` to `\4c` on a gradient | went to the colour with red and blue changed over | goes to the colour | write the colour with its red and blue changed over |
| edges and glows | rounded down | rounded to the nearest | up to a level or two brighter |
| `\lua`, `Lua:` and `LuaLog:` | ran a Lua script | not read any more | write it as a [tag of the script's own](lua-extension.md#moving-a-lua-effect-to-the-new-tags), or use r5.2.7b |
