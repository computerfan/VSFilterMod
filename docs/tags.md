# Override tags of VSFilterMod

Every tag this filter adds to ASS, with the version it came in. The links go to what it does, with examples and pictures.

"Since r1" means the first release of this line of builds (2016) or earlier: those tags come from the first VSFilterMod. What to check in an old script is in [Old scripts](old-scripts.md).

## Letters

| Tag | What it does | Since | Changed |
|---|---|---|---|
| `\fsc` | [Font scale](tags/letters.md#font-scale) | r1 |  |
| `\fsvp` `\fshp` | [Moves letters up, or left](tags/letters.md#leading) | r1, r5.2.7b | r5.3.1-vmod |
| `\frs` | [Turns each letter on its baseline](tags/letters.md#baseline-obliquity) | r1 |  |
| `\z` | [Depth](tags/letters.md#z-coordinate) | r1 | r5.3.1-vmod |
| `\ortho` | [Turns without perspective](tags/letters.md#orthogonal-projection) | r5.2.7b |  |
| `\distort` | [Moves the corners](tags/letters.md#distortion) | r1 |  |
| `\rnd` `\rndx` `\rndy` `\rndz` `\rnds` | [Roughens the outline](tags/letters.md#boundaries-deforming) | r1 | r5.3.1-vmod |
| `\xblur` `\yblur` | [Blurs in one direction](tags/letters.md#directional-blur) | r5.2.7b | r5.3.1-vmod |

## Movement

| Tag | What it does | Since | Changed |
|---|---|---|---|
| `\mover` | [Moves on an arc or a spiral](tags/movement.md#polar-move) | r1 | r5 |
| `\moves3` `\moves4` | [Moves on a curve](tags/movement.md#spline-move) | r1 |  |
| `\jitter` | [Shakes](tags/movement.md#shaking) | r1 | r5.3.1-vmod |
| `\movevc` | [Moves the clip](tags/movement.md#moveable-vector-clip) | r1 | r5.3.1-vmod |
| `\org` with 4 or 6 values | [Moves the origin](tags/movement.md#moving-origin) | r1 | r5.3.1-vmod |
| `\pos(x,y,z)` | [Position with depth](tags/movement.md#position-with-depth) | r5.3.1-vmod |  |

## Fills

| Tag | What it does | Since | Changed |
|---|---|---|---|
| `\$vc` `\$va` | [Gradient between four corners](tags/fills.md#gradients) | r1 | r5, r5.2.7b |
| `\$img` | [Image as fill](tags/fills.md#images-instead-of-color-fills) | r1 | r5, r5.3.1-vmod |
| `\$noise` | [Moving pattern as fill](tags/fills.md#moving-pattern-noise) | r5.3.1-vmod |  |
| `\mask` | [Soft matte: dissolves, wipes, gives texture](tags/fills.md#soft-matte-mask) | r5.3.1-vmod |  |

## Blending

| Tag | What it does | Since | Changed |
|---|---|---|---|
| `\blend` | [Blend mode](tags/blending.md#blending-mode) | r5.2.7b | r5.3.1-vmod |
| `\group` | [Layer groups](tags/blending.md#layer-groups-group) | r5.3.1-vmod |  |

## Glass, glow and light rays

| Tag | What it does | Since | Changed |
|---|---|---|---|
| `\glass` | [Glass](tags/light.md#glass-glass) | r5.3.1-vmod |  |
| `\bloom` | [Glow](tags/light.md#glow-bloom) | r5.3.1-vmod |  |
| `\rays` | [Light rays](tags/light.md#light-rays-rays) | r5.3.1-vmod |  |
| `\hdr` | [Brighter than white](tags/light.md#brighter-than-white-hdr) | r5.3.1-vmod |  |

## 3D scenes

| Tag | What it does | Since | Changed |
|---|---|---|---|
| `\3d` `\camera` `\cpos` `\ctarget` `\croll` `\fov` | [Cards in space and the camera](tags/3d.md#cards-and-the-camera-3d-camera) | r5.3.1-vmod |  |
| `\lens` | [Lenses](tags/3d.md#lenses-lens) | r5.3.1-vmod |  |
| `\dof` | [Depth of field](tags/3d.md#depth-of-field-dof) | r5.3.1-vmod |  |
| `\shutter` | [Motion blur](tags/3d.md#motion-blur-shutter) | r5.3.1-vmod |  |
| `\light` `\ltype` `\lpos` `\ltarget` `\lint` `\lcone` `\lfall` | [Lights](tags/3d.md#lights-light) | r5.3.1-vmod |  |
| `\mat` `\lit` | [How a card takes light](tags/3d.md#how-a-card-takes-light-mat) | r5.3.1-vmod |  |
| `\lshadow` `\cast` `\accept` | [Shadows](tags/3d.md#shadows-lshadow-cast-accept) | r5.3.1-vmod |  |
| `\occl` | [Glare hidden by cards](tags/3d.md#glare-behind-cards-occl) | r5.3.1-vmod |  |

## More

| Tag | What it does | Since | Changed |
|---|---|---|---|
| `\~name~tag(...)` | [Tags a script brings itself](made-tags.md), such as smoke, ink, sand, water, melting and dissolving letters | r5.3.1-vmod |  |
| `\~vmoe~tag(...)` | [The full form of every tag](#the-full-form-vmoetag) | r5.3.1-vmod |  |
| `\lua` | [Calls a Lua function](lua-extension.md) | r5.2.7b | removed in r5.3.1-vmod |

## Reading the pages

**About the examples.** Each picture is drawn by the filter from the lines above it, at `PlayResX: 960`, `PlayResY: 270`, in Arial 96 bold. Every line of an example is the text of one `Dialogue:` line. The first line is on the lowest layer. A picture with several times shows the same lines at those times, each 470 wide. The backgrounds are not part of the lines.

**About the values.** Values in square brackets may be left out. Lengths are script pixels (`PlayResX`, `PlayResY`), angles are degrees, times are milliseconds. A value animates with `\t` unless its table says *fixed*. A *text* tag works from where it stands to the end of the line or the next `\r`, as `\1c` does. A *line* tag counts for the whole line, as `\pos` does, and `\r` does not undo it.

The parts on tags older than r5.3.1-vmod are the text of the [wiki page](https://github.com/computerfan/VSFilterMod/wiki/New-Tags) as it stands, with a note under each heading that says since which version the tag is there and what has changed. Only `\org` and `\rnds` are not in the wiki.

## Where the new tags work

Blend modes, `\glass`, `\bloom` and `\rays` need the picture under the line:

| Program | They see the video |
|---|---|
| Aegisub | yes |
| AviSynth, VapourSynth | with `blend_video` on an RGB clip |
| MPC-BE and other DirectShow players | with a script file beside the video, not for subtitles inside a Matroska file |
| beside madVR | yes |

Elsewhere they can't be drawn right. The other tags work everywhere. With [libass](libass.md) as the renderer, none of these tags work.

## The full form: `\~vmoe~tag(...)`

Every tag of this filter has a second, longer form, new in r5.3.1-vmod:

`\~vmoe~rays(1.2,2.5,3)` is `\rays(1.2,2.5,3)`.

Use it when the script may be opened by other renderers. They read some of the short names as old tags: VSFilter and libass take `\rays` as `\r`, `\shutter` as `\s` and `\bloom` as `\b`. They pass over the full form. The value is always in brackets, `\~vmoe~hdr(2)`, and an empty place leaves that value as it is: `\~vmoe~rays(1.2,,3)`.

In the short form, an empty value is dropped and the ones after it move up, so `\rays(1.2,,3)` means `\rays(1.2,3)`.

## In the script's header

Keys for `[Script Info]`, new in r5.3.1-vmod:

| Key | Meaning |
|---|---|
| `VmoeASS: 1.1` | the version of these tags the script was made with. 1.1 has the tags a script brings itself. The filter draws scripts without it too. If a script asks for a newer version than the filter knows, it says so. |
| `VideoFPS: 59.94` | the video's frame rate, for `\shutter` in Aegisub |
| `vmoe tag …`, `vmoe formula …`, `vmoe code …` | the code of [tags the script brings itself](made-tags.md) |
