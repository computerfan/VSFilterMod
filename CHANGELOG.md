# Changelog

Each tag is described in [docs/tags.md](docs/tags.md).

A version has the number of the community release it goes with, and `vmod` after it. Later changes on the same release count up: `vmod.1`, `vmod.2`.

## r5.3.1-vmod.1 (2027-01-01)

Compared with r5.3.1-vmod.

### Check your old scripts

These draw a little differently now; everything else looks as before, apart from the faults listed under *Fixed*. [Old scripts](docs/tags.md#old-scripts) says how to keep the old look.

Some tag changes in r5.3.1-vmod were wrong and are taken back: it made `\blur`, `\xblur`, `\yblur`, `\fsvp`, `\fshp`, `\jitter`, `\rnd`, `\rndx`, `\rndy` and `\rndz` count in script pixels, as no other version of VSFilterMod does.

- `\blur`, `\xblur`, `\yblur` and `\be`: [soft edges without steps](docs/tags.md#soft-edges-without-steps). A wide glow no longer shows bands, and wide blurs take less time. Blurred edges are a little brighter than before.
- `\blur`, `\xblur`, `\yblur` [count in pixels of the video again](docs/tags.md#what-blur-counts-in), whatever `ScaledBorderAndShadow` says, as in Masaiki's VSFilterMod, xy-VSFilter and libass. In r5.3.1-vmod they counted in script pixels with `ScaledBorderAndShadow: yes`, and scripts had other glows than there. Nothing changes where the video has the script's size.
- `\frx` and `\fry` on a video of another size than the script: the eye [stands 312.5 pixels of the video away](docs/tags.md#where-the-eye-of-frx-and-fry-stands) and no longer 312.5 script pixels, so on a larger video a line leans more. So it is in xy-VSFilter, libass and Masaiki's VSFilterMod since [a1a0cec5](https://github.com/Masaiki/VSFilterMod/commit/a1a0cec5). For the old look, give `LayoutResX` and `LayoutResY` the size of `PlayRes`.
- `\fsvp`, `\fshp` and `\jitter` [count in pixels of the video again](docs/tags.md#what-be-fsvp-and-jitter-count-in), as in Masaiki's VSFilterMod. In r5.3.1-vmod they counted in script pixels. Nothing changes where the video has the script's size.
- `\rnd`, `\rndx`, `\rndy`, `\rndz`: a 1 is [1/8 of a pixel of the video again](docs/tags.md#what-rnd-counts-in), and a seed gives the shape that it gives in Masaiki's VSFilterMod. In r5.3.1-vmod a 1 was a whole script pixel, and scripts made before it came apart. Multiply the values of a script made with r5.3.1-vmod by 8. This gives the old look up to `\rnd4`; larger values come out rougher.
- `LayoutResX` and `LayoutResY` [count now](docs/tags.md#the-size-a-script-was-made-for-layoutresx-layoutresy) where a script has them. `\blur`, `\fsvp`, `\fshp`, `\jitter`, `\rnd` and the eye of `\frx` and `\fry` then count in pixels of that size, not of the video. Give both keys the size of `PlayRes`, and a script with `ScaledBorderAndShadow: yes` has these in script pixels, as in r5.3.1-vmod.
- `\be` and `\jitter` take [fractions](docs/tags.md#what-be-fsvp-and-jitter-count-in), as `\be1.5`, and from `\be9` on the soft edge has more room. Both as in Masaiki's VSFilterMod.
- `\fs`, `\k`, `\kf`, `\ko` and `\clip` with four numbers: [fractions count](docs/tags.md#fractions-in-fs-k-and-clip). `\fs60.5` is 60.5 and no longer 60, and a line of `\k12.5` no longer runs ahead of the song. A syllable with `\k0` changes at its own time. After Masaiki ([15e80fd2](https://github.com/Masaiki/VSFilterMod/commit/15e80fd2207886bd904879c62cadcce59bfa971d), [32e5327a](https://github.com/Masaiki/VSFilterMod/commit/32e5327a8668baead4ec523601d0f6e7894f713f), [df21ee52](https://github.com/Masaiki/VSFilterMod/commit/df21ee523802fefb24ba1d186513a24e1651bcdb))
- `\frx`, `\fry`, `\frz`: [a full turn ends where it began](docs/tags.md#full-turns-frx-fry-frz). Each ended 0.0106 degrees short, so letters that whirl through many thousand degrees stop at another angle now. For the old look, multiply the angles by 0.99997050745. After Masaiki ([15e80fd2](https://github.com/Masaiki/VSFilterMod/commit/15e80fd2207886bd904879c62cadcce59bfa971d))
- `\$img`: see-through parts of an image inside a border [show the video](docs/tags.md#see-through-parts-inside-a-border), not the border's colour. On a blurred letter the image [lies a few pixels farther right and higher](docs/tags.md#an-image-under-a-blur). In a `\t` [another image can be named](docs/tags.md#an-image-inside-a-t), and offsets that are left out go to 0. The first two hold for `\$vc` and `\$va` too. After Masaiki ([371d455c](https://github.com/Masaiki/VSFilterMod/commit/371d455ca121a908edf581527c5c1bea013eb766), [3189c701](https://github.com/Masaiki/VSFilterMod/commit/3189c7012c256ee77c58aa38b23beb79b96e5300), [35318367](https://github.com/Masaiki/VSFilterMod/commit/3531836702509cef43abf1c44c290fc0122148a6))
- `\1vc`, `\1va`, `\2vc`, `\2va`: a gradient on one of the two fills of a karaoke line [leaves the other one alone](docs/tags.md#a-gradient-to-the-level). It took the image of the other fill away, and the colour that a `\t` had given it. After Masaiki ([3189c701](https://github.com/Masaiki/VSFilterMod/commit/3189c7012c256ee77c58aa38b23beb79b96e5300))
- `\$noise`, `\mask` and `\$img`: the pattern [no longer shakes](docs/tags.md#a-pattern-on-the-letters-screen-2) on a word that slowly moves up or down. With `screen` 0 it holds still too when the word grows or turns. The pattern lies up to a pixel or two beside where it was.
- `\mask(name)` also covers [what the script's own tags draw](docs/tags.md#the-layers-of-the-scripts-own-tags) `on layer over` or `on layer behind` the line. Such a layer stayed whole where the letters were hidden. `\mask` with numbers alone is as before.
- `\dof` and `\shutter` also blur [what is on the letters](docs/tags.md#what-is-on-the-letters-is-blurred-too): gradients, patterns, pictures, light, the edge of a `\kf` and the layers of the script's own tags. These stayed sharp inside blurred letters.
- `\dof`: blurs wider than 20 pixels are [drawn at full size](docs/tags.md#wide-blurs-at-full-size). They changed by a small jump as they grew, and the rims of spots were rough.
- `\clip`, `\iclip` with a drawing, and `\movevc`: the clip [cuts at the pixels it names](docs/tags.md#where-a-vector-clip-cuts). It lay one pixel too high. The fix comes from Masaiki ([14ec2a76](https://github.com/Masaiki/VSFilterMod/commit/14ec2a7622ccf5a037854d4004523f2ab994c2fb)).
- `\fscx`, `\fscy`: [a fraction counts](docs/tags.md#font-scale), as it always did in `\fsc`: `\fscx101.5` is 101.5 and no longer 101. The fix comes from Masaiki ([b65ef900](https://github.com/Masaiki/VSFilterMod/commit/b65ef9008591d96e43e271440ac0b12070d743ee)).
- `\kf`: the edge between sung and unsung [goes over the letters at one speed](docs/tags.md#the-edge-of-a-sung-syllable-kf). On blurred letters it ran ahead and was through before the syllable ended. A syllable cut off by a clip no longer shows as sung too early. The fix comes from Masaiki ([b65ef900](https://github.com/Masaiki/VSFilterMod/commit/b65ef9008591d96e43e271440ac0b12070d743ee)).
- `\$img`: an opacity set [before the image or in the style](docs/tags.md#the-opacity-of-an-image) counts too, not only one behind it. The fix comes from Masaiki ([d7e24cb6](https://github.com/Masaiki/VSFilterMod/commit/d7e24cb60534fc757f5089395b828bdb82347c0f)).
- Drawings at `\p2` and up are [turned in the same perspective](docs/tags.md#drawings-in-perspective-p2-and-up) as at `\p1`; it was far too strong. Drawings at `\p6` and up and clips such as `\clip(6,...)` have their full size; they came out too small.
- On a `\3d` card, a drawing at `\p2` and up stands [at the depth that is written](docs/tags.md#depth-of-a-drawing-on-a-card). It was divided by the scale of the drawing, while the order of the cards went by the whole of it.

### New tags and keys

- [Lettering](docs/lettering.md) adds extra borders, soft clips, plates with pointers, stickers, extrusion, a light sweep, marker strokes and staggered letters. Plates and marker strokes turn with the caption, and every colour can name [its light](docs/hdr.md#on-a-colour-) for HDR video. The [sample script](docs/samples/lettering.ass) shows all ten tags. By qwe7989199 ([#6](https://github.com/computerfan/VSFilterMod/pull/6)).
- `\motionblur`, `\dblur`: new, [motion blur for flat lines](docs/tags.md#flat-line-motion-blur). `\motionblur` smears a line along the way it moves, turns or grows, as a camera's shutter does; `\dblur` smears it in the direction the script gives. Only for lines that have one of the tags. By qwe7989199 ([#8](https://github.com/computerfan/VSFilterMod/pull/8))
- `\embolden(x,y)`: new, [thicker or thinner strokes](docs/tags.md#thicker-and-thinner-strokes-embolden). Upright and level strokes have a value each, and the letters keep their place. Only for lines that have the tag.
- `\dither1`: new, [fine noise in place of the last steps](docs/tags.md#fine-noise-instead-of-steps-dither) of a soft edge, a gradient or a fade. Only for lines that have it.
- `\vert1`, `\vert2`: new, [vertical text with the font's own letters](docs/tags.md#vertical-text-vert). `@` fonts such as `@Noto Sans CJK SC` and `@Source Han Sans` get their full size ([#1](https://github.com/computerfan/VSFilterMod/issues/1)). Only for lines that have the tag.
- `\mask(name,front)`, `behind` and `z`: new, [mattes that know how far away they are](docs/tags.md#in-front-or-behind-front-behind). A word can go through a ring, `\3d` cards can cut through each other, and fog can get thicker with distance. With the word `card` at the end of the tag, the matte [lies on the line's own card](docs/tags.md#a-matte-on-the-card-card) and turns with it. Only for lines that have one of these words.
- `\dof`: a sixth value, `soft`, for [a soft aperture](docs/tags.md#a-soft-aperture-soft). The blur fades out towards its rim and keeps its light, so words out of focus don't look doubled.
- `\$noise` and `\mask`: with [`screen` 2](docs/tags.md#a-pattern-on-the-letters-screen-2) the pattern is printed on the letters. It scales and turns with them, on `\3d` cards too.
- The script's own tags: `lx`, `ly`, `lw` and `lh`, [a place on the letters](docs/made-tags.md#a-place-on-the-letters).
- The script's own tags: `samples 8` gives [smooth edges](docs/made-tags.md#smooth-edges-and-colours) to patterns made with `<` or `? :`.
- The script's own tags know what their line says: [the karaoke, the colours, the place, the fade, the sizes and the number of the line](docs/made-tags.md#the-line-and-its-karaoke), as `k`, `kt`, `kx`, `c1` to `c4`, `posx`, `fade`, `fs`, `line` and others.
- The script's own tags: `sdf(x,y)`, [the distance to the letters](docs/made-tags.md#the-distance-to-the-letters-sdf), for outlines, glows, bevels and fatter letters in one line of formula.
- The script's own tags: the letters with their border are `outline(x,y)`. In r5.3.1-vmod they were `edge(x,y)`, which is still read. A script that has to work there too needs `edge`.
- The script's own tags: what a program moves is called [`particles`](docs/made-tags.md#particles-tags-with-a-program), as in other effects software. It was `points` in r5.3.1-vmod, which is still read, and so is `vmoe_points` in a program.
- The script's own tags: the [programs](docs/made-tags.md#particles-tags-with-a-program) of a script may take 16 MB together, with the data they carry, such as the paths of their particles. It was 1 MB.
- The script's own tags: [`particles NAME 1 stateless`](docs/made-tags.md#particles-that-need-only-the-time-stateless) is for programs that need only the time to say where their particles are. They run once a frame, for exactly that frame's time.
- `LayoutResX`, `LayoutResY` in the header: new, [the size of the video the script was made for](docs/tags.md#the-size-a-script-was-made-for-layoutresx-layoutresy). `\blur`, `\be`, `\fsvp`, `\fshp`, `\jitter`, `\rnd` and the eye of `\frx` and `\fry` then count in pixels of that size and not of the video, and so do borders and shadows without `ScaledBorderAndShadow: yes`. They look the same on a video of any size. libass and xy-VSFilter read the keys too.

### Faster

- `\bloom`: the glows of lines that follow one another are [drawn as one](docs/tags.md#glow-bloom). A light for each letter now costs little more than one for the whole line.
- Drawing takes less time and gives the same picture. This holds for wide borders on large letters and simple shapes, strong `\be`, words of which only the colours change, `\$noise` and gradients, glass, light on cards, `\bloom` and `\rays`, for simulations, layers and `video()` in the script's own tags, for text that moves, turns, fades or grows from frame to frame, and for 8, 10 and 16-bit YUV clips in AviSynth and VapourSynth. In glass and in the light on cards, a few pixels in a million may differ by one level of 255. Most of it is the work of qwe7989199 ([#7](https://github.com/computerfan/VSFilterMod/pull/7), [#12](https://github.com/computerfan/VSFilterMod/pull/12), [#14](https://github.com/computerfan/VSFilterMod/pull/14), [#15](https://github.com/computerfan/VSFilterMod/pull/15)).
- Particles written as thousands of lines, each a small drawing that moves, are drawn much faster and look the same: on a PC where a frame with 50,000 of them took over a second, it takes a few hundredths. This holds beside madVR too. Large scripts from Aegisub are also read in about half the time. By qwe7989199 ([#9](https://github.com/computerfan/VSFilterMod/pull/9))
- The particles of a script's own tags are drawn faster, since the filter keeps the memory for them from one frame to the next. A frame of the sample [sand.ass](docs/samples/sand.ass) at 1920 × 1080 takes about 40 % less time.

### New in the programs

- 64-bit filter: [the GPU can draw](docs/graphics-card.md) particles of many thousands of lines with `\motionblur`, and large areas of `\$noise`, with the same picture. Off unless you [switch it on](docs/graphics-card.md#switching-it-on): in the settings or the menu of the filter's icon, which players and Aegisub follow, or with `gpu=true` in AviSynth and VapourSynth. With several GPUs you can [choose one](docs/graphics-card.md#more-than-one-gpu). By qwe7989199 ([#11](https://github.com/computerfan/VSFilterMod/pull/11)), the settings and the menu are new here
- 64-bit filter: the GPU can work out the formulas of [tags a script brings itself](docs/made-tags.md#what-runs-on-the-gpu) as well: layers, fills, shapes, passes, simulations and the dots of their particles, with the same picture. It follows the same setting, and the script stays as it is.
- 64-bit filter: with the same setting the GPU draws [whole frames](docs/graphics-card.md#what-the-gpu-draws) that take the CPU long, with their glows, rays, glass and lens blur. Under glows and rays, a few pixels can be 1 level of 255 off.
- A third renderer beside the filter's own and libass: [`libass-vmod`](docs/libass-vmod.md). libass, HarfBuzz and FreeType choose the fonts and shape the letters, and this filter draws them with all of its tags. Off unless you [choose it](docs/libass-vmod.md#choosing-it) in Aegisub, AviSynth, VapourSynth or a player. The source also builds [a library for other programs](docs/libass-vmod-library.md) and [a player for web pages](docs/libass-vmod-web.md) from it. By qwe7989199 ([#13](https://github.com/computerfan/VSFilterMod/pull/13), [#16](https://github.com/computerfan/VSFilterMod/pull/16))
- [The player for web pages](docs/libass-vmod-web.md#whole-frames) draws whole frames on the GPU as well, where the browser has WebGPU and it is faster. The picture then stays on the GPU until it is on the screen. Under soft light, pixels can be up to 3 levels of 255 off.
- `MaskSubMod` has `renderer` too, as `TextSubMod`. By qwe7989199 ([#13](https://github.com/computerfan/VSFilterMod/pull/13))
- madVR: a script that is slow to draw [no longer holds up the video](docs/install.md#mpc-be-and-other-directshow-players). The video keeps its full rate, and the subtitles move in fewer steps, still in time. [What a script's own tags make of the video](docs/made-tags.md#the-video-in-a-tag) is then laid over the frame on the screen.
- VapourSynth: the filter is loaded [through API 4 too](docs/install.md#vapoursynth), under the same names. By qwe7989199 ([#11](https://github.com/computerfan/VSFilterMod/pull/11))
- Rendering with AviSynth or VapourSynth: when [the memory runs out](docs/install.md#when-the-memory-runs-out), the filter draws the frame again, and in the end stops with an error. It left text out and said nothing.
- Scripts that are not Unicode, such as old ones in GBK, Big5 or Shift-JIS, [have the right letters again](docs/install.md#the-encoding-of-a-script). Earlier builds garbled them. The fix comes from Masaiki ([43cdf1d9](https://github.com/Masaiki/VSFilterMod/commit/43cdf1d978727e87e3f5464336408de747d61f0e)); here the names of fonts and styles in such scripts are read too.
- Scripts in UTF-8 [need no mark at their start any more](docs/install.md#the-encoding-of-a-script) (a byte order mark, BOM). Without it their letters were garbled.
- A script that is [saved while the video is open](docs/install.md#a-script-that-is-saved-while-it-is-open) stays on screen until the new one can be read. In players, one bad save took it away until the video was opened again. `TextSubMod` also notices scripts that are saved under another name and renamed, as Aegisub does it. After Masaiki ([ff4b51ed](https://github.com/Masaiki/VSFilterMod/commit/ff4b51edb0c67b39c7e8cd75a53881bb8391a0b8), [172896bb](https://github.com/Masaiki/VSFilterMod/commit/172896bbe3fed34c271fff01be725b389f71c745))
- In players, the pictures of `\$img` are let go when their script is saved again. The memory grew with every save. By qwe7989199 ([#13](https://github.com/computerfan/VSFilterMod/pull/13))
- `vfr` of `TextSubMod` and `MaskSubMod`: [timecode files](docs/install.md#timecode-files) that begin with `# timestamp format` are read, and one that is missing or has mistakes stops with an error message. A missing file ended the program. After Masaiki ([Masaiki/xy-VSFilter#72](https://github.com/Masaiki/xy-VSFilter/pull/72))
- SRT files with [times without milliseconds](docs/install.md#caption-files-srt), or with a blank line and a number inside a caption, open. After Masaiki ([Masaiki/xy-VSFilter#71](https://github.com/Masaiki/xy-VSFilter/pull/71))

### Fixed

- madVR: a film without a sound track [gets its subtitles](docs/install.md#mpc-be-and-other-directshow-players) in PotPlayer and other players that leave the choice of filters to DirectShow. It showed none.
- The default style in the settings is saved whole. Its angle about the Y axis, and whether it is placed on the video or on the window, came back changed.
- [Very large letters](docs/tags.md#very-large-letters) are drawn with every font. Lines in Noto Serif CJK disappeared above `\fs294`, in Noto Sans CJK above `\fs303`, and the letters of other fonts were folded over at `\fs512` or before.
- `\k`, `\kf`, `\ko`: a syllable shows [nothing of the colour of `\1c` before its time](docs/tags.md#before-a-syllable-is-sung). The first column of a word could. The fix comes from Masaiki ([Masaiki/xy-VSFilter#82](https://github.com/Masaiki/xy-VSFilter/pull/82))
- `\$vc`, `\$va` and a new seed of `\jitter` inside a `\t` [wait for its start](docs/tags.md#before-a-t-begins). A gradient took an image or a pattern away from the first frame of the line on. The fix comes from Masaiki ([Masaiki/xy-VSFilter#82](https://github.com/Masaiki/xy-VSFilter/pull/82))
- *Only show forced subtitles* works for [DVD subtitles](docs/install.md#dvd-subtitles-only-the-forced-ones), in a pair of files and inside a video's file, and at once while the video plays. It changed nothing. The fix comes from Masaiki ([Masaiki/xy-VSFilter#82](https://github.com/Masaiki/xy-VSFilter/pull/82))
- The settings under *Picture Size*, as the MOD32 fix, [change the picture](docs/install.md#a-frame-larger-than-the-picture). They moved only the subtitles. A setting that was turned on in an earlier version takes effect with this one. The black border is whole in every format, after Masaiki ([Masaiki/xy-VSFilter#82](https://github.com/Masaiki/xy-VSFilter/pull/82)). Doubling small videos is off unless it is chosen.
- `\rays` [keep their light](docs/tags.md#light-rays-rays) on cards that `\dof` or `\shutter` blurs. They got darker with the blur: by about a quarter on large letters with `\shutter(360)`, and by more than half under a strong `\dof`.
- There is no thin dark line any more between letters and their [`\rays`](docs/tags.md#light-rays-rays), and letters that `\shutter` smears are not grey in them.
- `\bloom`: strong glows [fade out](docs/tags.md#glow-bloom). They ended with an edge, which showed on dark video.
- `\dof` and `\shutter`: a card with the same colour at all four corners of a gradient has that colour in every run. It could be one level of 255 darker.
- `\shad`: the shadow no longer goes out for a moment [when the border gets very thin](docs/tags.md#the-shadow-of-a-very-thin-border), as at the end of `\t(\bord0)`. The fix comes from Masaiki ([1837efae](https://github.com/Masaiki/VSFilterMod/commit/1837efae13e789c9bab901022ba8984508ef4d6b)).
- SRT and SAMI: `<font color="#000000">` is black, no longer white, and `</font>` goes back to [the `<font>` around it](docs/install.md#caption-files-srt). After Masaiki ([Masaiki/xy-VSFilter#71](https://github.com/Masaiki/xy-VSFilter/pull/71))
- `\moves3`, `\moves4`: a path [whose first two points are the same](docs/tags.md#spline-move) is followed. The line stood still and jumped to the end. The fix comes from Masaiki ([14ec2a76](https://github.com/Masaiki/VSFilterMod/commit/14ec2a7622ccf5a037854d4004523f2ab994c2fb)).
- `\move`, `\mover`, `\moves3`, `\moves4`, `\org`: [no more twitches](docs/tags.md#moves-without-a-twitch) of 1/8 of a pixel in single frames, as on a line that goes straight across or is turned about a fixed point.
- `\mover`, `\moves3`, `\moves4` on `\3d` cards: a card that passes behind another [is drawn behind it](docs/tags.md#cards-and-the-camera-3d-camera). Its first place decided, however far it had gone.
- See-through colours and gradients are [exact to the level](docs/tags.md#a-see-through-colour-to-the-level); some were one level of 255 off. After Masaiki ([02c3f942](https://github.com/Masaiki/VSFilterMod/commit/02c3f94255a11c9f08d987517af33ab869dc7f07))
- AviSynth, VapourSynth and Aegisub: a line that starts exactly on a frame [is there with that frame](docs/install.md#the-frame-a-line-starts-on). Some came one frame late. After Masaiki ([206e4ea4](https://github.com/Masaiki/VSFilterMod/commit/206e4ea4cca1b6d39228b05232aa720c5dd49530)); the times in AviSynth and VapourSynth are new here
- HDR video: a script's own tag that shows the video, as hot air over a fire, [keeps the light of the lamps in it](docs/hdr.md#what-holds-for-both). They were cut to white there.
- The sample [splash.ass](docs/samples/splash.ass): the water falls to the end of the line on every word. On some words the letters were whole again partway. A script made from the sample needs its new `vmoe code` lines.
- The script's own tags: when a [program](docs/made-tags.md#particles-tags-with-a-program) stops partway, the frames before keep their particles, in whatever order they are drawn. Going back to the start of such a line could end the player.
- `\glass`: a bevel may be [as wide as you like](docs/tags.md#glass-glass).

## r5.3.1-vmod (2026-12-25)

Compared with r5.2.7b.

### Check your old scripts

These draw differently now. [Old scripts](docs/tags.md#old-scripts) says how to keep the old look.

- `\blend(sub)` takes the line from the picture. What it did before is `\blend(rsub)`.
- `\rnd`, `\rndx`, `\rndy` and `\rndz` count in script pixels, 8 times as far as before (taken back in r5.3.1-vmod.1).
- The times in `\org(x1,y1,x2,y2,t1,t2)` are milliseconds.
- `\z`, `\$img`, and `\movevc` with times follow the script's size. So do `\fsvp`, `\fshp` and `\jitter`, and `\blur`, `\xblur` and `\yblur` in scripts with `ScaledBorderAndShadow: yes` (all six taken back in r5.3.1-vmod.1). Nothing changes where the video has the script's size.
- A plain colour beside a gradient, an image or a pattern is drawn now: `\1c` after `\1vc`, or the karaoke colour beside `\1vc`, `\1img` or `\1noise`. Older builds left those letters out. And a colour reached by `\t` on a gradient is no longer blue for red. [What changed](docs/tags.md#a-plain-colour-beside-a-gradient).
- AviSynth and VapourSynth: a script that says `YCbCr Matrix: None` is drawn on a YUV clip with [the clip's own matrix](docs/install.md#the-colours-on-a-yuv-clip): BT.709 on HD video and BT.2020 on UHD, where it was BT.601. Scripts that name a matrix, and scripts without the line, are drawn as before.
- SSF scripts (`.ssf`) are not opened any more.
- Lua scripts are not read any more. An effect made with one can be written as a [tag of the script's own](docs/lua-extension.md#moving-a-lua-effect-to-the-new-tags); otherwise use r5.2.7b for them.

### New tags

- Fills: `\$noise`, and an angle and scales for `\$img`
- Blend modes: `rsub`, `isub`, `soft`, `hard`, `color`, `lum`, `dodge`, `burn`
- Light: `\glass`, `\bloom`, `\rays`, and layer groups with `\group`
- HDR: a colour can name its light in cd/m², `&HBBGGRR&@n`, and `\hdr<n>` does so for a whole line
- Mattes: with `\mask` other lines say how much of a line is seen, by how much they cover, how bright they are, or by their red, green or blue
- 3D scenes: `\3d`, `\camera` with lenses, depth of field and motion blur, `\light`, `\mat`, shadows, `\occl`. The tags of ASS and of the first VSFilterMod [work on the cards](docs/tags.md#old-tags-on-a-card), `\ortho`, `\distort`, `\rnd`, `\jitter` and the box of `BorderStyle: 3` among them
- [Tags a script brings itself](docs/made-tags.md), written as formulas in its header, with [samples](docs/samples/README.md): smoke, ink in water, melting and dissolving letters. A small WebAssembly program in the header can move points as well: sand, splashing water. The first builds had `\smoke`, `\ink` and `\liquid` in the filter; these are passed over now
- [Curves for `\t`](docs/tags.md#the-way-a-t-goes-vmoecurve): a formula says how a `\t` goes from its old values to its new ones, written in the line as `\~vmoe~curve(formula)` or with a name in the header, so it can slow down at both ends, go too far and come back, swing, bounce or go in steps
- Curves for moves and fades: a curve right behind `\move`, `\mover`, `\moves3`, `\moves4`, a moving `\org`, `\movevc`, `\fad` or `\fade` says how it goes
- A curve behind a move may give the place itself (`x`, `y`, and `z` on a card), so the way can be any that a formula can say
- Ready-made curves for any formula: `ease`, `easein`, `easeout`, `back`, `spring`, `bounce`, `steps`, `cubicbezier`, and `bezier` and `spline` through numbers
- `\3dsbas1`: the border, shadow and blur of a `\3d` card get smaller with distance, as its letters do
- On a `\camera` line, `\ortho1` chooses the parallel lens and `\jitter` shakes the camera
- `\pos(x,y,z)`
- The full form of every tag, `\~vmoe~tag(...)`, which other renderers pass over
- `VmoeASS` and `VideoFPS` in the script's header
- [Packed lines](docs/packed-lines.md): the lines of a large script compressed and carried inside ordinary lines, so that it is four to five times smaller and still an ASS file, which goes into Matroska as it is. The lines that start at about the same time are packed together, with their places in the script, so the script is drawn as before; the stretch of time can be the same for every packed line or vary. Each packed line names its method: `zlib`, `zstd` or `xz`. `tools/vmoepack.py` packs a script and unpacks it again, byte for byte

### New in the programs

- Aegisub: the subtitles provider is `CSRI/vmoe-vsfiltermod_textsub`, so that it can stand beside other builds of VSFilterMod. Choose it once after updating
- AviSynth: 10-bit and 16-bit YUV, planar 4:2:2 and 4:4:4 beside 4:2:0, `accurate`, and use with multithreading in AviSynth+ (by Asd-g)
- AviSynth and VapourSynth: for a script that says `YCbCr Matrix: None`, the matrix and the range are read from the frame's properties `_Matrix` and `_ColorRange`, or else taken from the clip's size (by Asd-g)
- VapourSynth: YUV 4:2:2 and 4:4:4 with 8, 10 or 16 bits
- AviSynth and VapourSynth: `blend_video`, `hdr` (the script's brightest light in cd/m², for the passes of an [HDR render](docs/hdr.md#burning-into-a-video)) and `renderer`
- DirectShow: draws several frames ahead
- DirectShow: draws beside madVR, over its 10-bit picture, in SDR and HDR10. The idea comes from XySubFilter
- DirectShow: NV12, P010 and P016 video, when drawing ahead is [off](docs/install.md#settings-without-a-button). 10-bit and 16-bit video keeps its depth beneath the subtitles (by Masaiki)
- DirectShow: what the video says of its colours, and of the HDR mastering of each frame, goes on to the renderer. HDR10 video that passes as P010 stays HDR10 (by Masaiki)
- DirectShow: in PotPlayer the subtitles inside a file reach the filter with PotPlayer's own video decoder too (by Masaiki)
- CSRI: pictures with alpha (`BGRA`), and lines that are handed over while a film plays (`csri.stream.ass`) (by Masaiki)
- libass as a second renderer, off unless you choose it. Choosing the renderer by name is after Masaiki's xy-VSFilter
- The filters are listed as *VSFilterMod*, no longer as *DirectVobSub*
- The About page and the DLL's product version name the revision a build was made from (by Masaiki)
- Tests of the formulas, made tags and curves come with the source, in `tests`, and the builds on GitHub run them. [How to run them](docs/building.md#tests)

### Faster

Milliseconds for a 1080p frame in the 64-bit version, on a processor with 12 cores:

| Script | r5.2.7b | r5.3.1-vmod |
|---|---|---|
| dialogue | 0.6 | 0.4 |
| karaoke, a line for each letter | 27.0 | 3.4 |
| 600 small moving drawings | 39.5 | 1.9 |
| large, blurred, turning text | 153.9 | 13.9 |

Large scripts also open faster, and several scripts are drawn at the same time instead of one after another.

### Fixed

- The default style in DirectVobSub's settings keeps its angle about the Y axis, and whether it is placed on the video or on the window. Both were lost when it was saved.
- An opaque box (`BorderStyle: 3`) turns with its text
- Of a line's two fills, the letters sung and those to come, one can be plain while the other is a gradient (`\$vc`), an image or a pattern; `\1c` after `\1vc` ends the gradient; `\t` to a colour on a gradient keeps red as red. All three are faults of the first VSFilterMod
- A turned line with `\jitter` is drawn the same wherever playing starts
- Under a `\clip` or `\iclip` drawn as a shape, the border of a line whose fill is more or less see-through than the border is drawn whole. Most of it was left out
- `<font size=-4>` in SRT files makes the text smaller by 4
- DirectShow: RGB video is no longer upside down in programs that take it from the bottom up
- DirectShow: a YUV video no longer crashes or turns black in programs that only take RGB
- DirectShow: subtitles on AYUV video (4:4:4) have their right colours in limited range
- DirectShow: when the film plays faster or slower, a line of a script beside it begins with its frame. It came a frame late
- USF files (`.usf`) open and are shown
- `\$img` looks for its file beside the script first, and opens no files on a network
- The size, memory and time a script can ask for are limited, so that no single line can stop the program

From Masaiki's VSFilterMod and xy-VSFilter:

- A pixel's coverage is rounded to the nearest, so edges and glows are up to a level or two brighter
- RGB clips in VapourSynth
- DirectShow follows the script's `YCbCr Matrix`
- DirectShow takes YUV video whose format says it is stored from the top down
- *Apply* in the settings keeps the script's own styles
- An unknown style is reported in a notification
- UTF-32LE files are refused instead of misread
- The times in SAMI files are read after their tag
- DVB subtitles have their own colours and places
- Headers of scripts inside Matroska files are read as UTF-8

From pinterf's xy-VSFilter:

- A negative `Encoding` in a style, and `\fe-1`, ask for any character set, which is what libass means by them. They drew another font, or broken letters
- A line inside a Matroska file finds a style whose name ends with a space
- DirectShow: the lines inside a file stay in time when the film plays faster or slower
- VobSub subtitles inside a file: their fade-out time is read

## r5.2.7b (2022-07-16)

The first release of the Vmoe mod, a pre-release.

- New tags: `\ortho`, `\xblur`, `\yblur`, `\fshp`, `\blend`
- The [Lua extension](docs/lua-extension.md) from teplofizik/VSFilterMod
- `TextSubMod` in AviSynth takes file names in UTF-8
- Brightness is right for full-range YUV
- The lowest bits are right in 10-bit and 16-bit clips
- `\clip` and `\iclip` no longer move the image of `\$img`
- An opaque box is no longer scaled twice
- With `\$va`, the part of a border under the letters is not drawn

## Before the Vmoe mod

Releases by HolyWu, sorayuki and Masaiki, which this one is built on.

| Version | Last change | What changed |
|---|---|---|
| r5.2.6 | 2022-05-21 | `\iclip` and `\movevc` with large values no longer hide the text |
| r5.2.5 | 2021-05-17 | subtitles inside a video file are drawn |
| r5.2.4 | 2021-02-26 | `\org` is right when the video has another size than the script; transparent PNG images; more exact drawings; invalid drawings no longer crash |
| r5.2.3 | 2020-08-03 | the `YCbCr Matrix` header: TV.601, TV.709, TV.2020 and full range |
| r5.2.2 | 2020-04-02 | `\frx` and `\fry` turn the right way |
| r5.2.1 | 2019-07-09 | characters beyond the first 65536, such as emoji |
| r5.2 | 2018-08-15 | exact 10-bit and 16-bit drawing with `accurate`; file names in any language |
| r5 | 2017-11-12 | 10-bit and 16-bit clips in VapourSynth; absolute paths and names in any language for `\$img`; `\r` resets gradients; `\mover` stays at its end; fixes for `\movevc` and `\$va` |
| r4 | 2016-09-28 | RGB32 is exact in the 64-bit version |
| r3 | 2016-09-26 | VapourSynth asks for frames in parallel |
| r2 | 2016-09-18 | no unwanted line breaks with `WrapStyle: 3` |
| r1 | 2016-09-10 | first release, with the tags of the first VSFilterMod |
