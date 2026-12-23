# Blending

What *text*, *line* and *fixed* mean, and how the pictures were made, is in [Reading the pages](../tags.md#reading-the-pages). All tags are in the [list](../tags.md).

## Blending mode

> Since r5.2.7b. *Changed in r5.3.1-vmod:* `sub` takes the line from the picture, where it took the picture from the line (now `rsub`). There are [ten more modes](#more-blend-modes), and they [blend with the video](../tags.md#where-the-new-tags-work) in more programs than Aegisub.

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

## More blend modes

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
| 15 | `glass` | see [`\glass`](light.md#glass-glass) |
| 16 | `bloom` | see [`\bloom`](light.md#glow-bloom) |

The name is `scr`, not `screen`. A name the filter doesn't know gives the normal mode.

<!-- shot: t=1 bg=photo -->
```ass
{\an5\pos(240,80)\bord0\1c&H50A0FF&\blend(soft)}soft
{\an5\pos(720,80)\bord0\1c&H50A0FF&\blend(hard)}hard
{\an5\pos(240,195)\bord0\1c&H50A0FF&\blend(dodge)}dodge
{\an5\pos(720,195)\bord0\1c&H50A0FF&\blend(burn)}burn
```
![Four of the new blend modes](../img/blend.png)

Blend modes, glass, bloom and rays need to see the picture under them. Not every program [lets them](../tags.md#where-the-new-tags-work).

## Layer groups: `\group`

> Since r5.3.1-vmod.

`\group(name[,mode])`, line

Lines with the same name are first drawn together on a clear layer, and that layer goes onto the picture in one piece. Inside the group, blend modes only touch the group. So you can colour a line with another line without touching the video. `mode` is the blend mode of the whole group, given by its first line.

<!-- shot: t=1 bg=photo -->
```ass
{\group(a)\an5\pos(480,135)\fs130\bord0\1c&HE0E0E0&}GROUP
{\group(a)\an5\pos(480,170)\bord0\blur12\blend(mult)\1c&H3040FF&\p1}m 0 0 l 700 0 700 70 0 70
```
![A red gradient that only the letters get](../img/group.png)
