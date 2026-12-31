# Samples

| Sample | What it shows |
|---|---|
| [the scripts below](#tags-a-script-brings-itself) | smoke, ink, liquid, sand and more, as tags that a script brings itself |
| [banner.ass](#a-whole-scene) | a finished scene: glass, cards, lights and a camera |
| [lettering.ass](lettering.ass) | *(r5.3.1-vmod.1)* [captions and lettering](../lettering.md): plates, stickers, solid letters, a light sweep, a marker, letters one after another |
| [motion/example.ass](motion/example.ass) | *(r5.3.1-vmod.1)* [motion blur of flat lines](../tags.md#flat-line-motion-blur): angles, phases, directions |
| [hardsub](hardsub) | AviSynth and VapourSynth scripts that burn subtitles into a video, for ordinary video and for [HDR](../hdr.md) |

## Tags a script brings itself

> New in r5.3.1-vmod.

Copy the lines that begin with `vmoe` from a sample into the header of your script, and use the tag. Rename it if you change it: the `my` before the `~` is the place for [a name of your own](../made-tags.md#why-it-looks-like-this).

| Script | Tag | What it does |
|---|---|---|
| [smoke.ass](smoke.ass) | `\~my~smoke(amount,rise,life,swirl,wind,glow,colour,opacity)` | smoke comes off the letters |
| [ink.ass](ink.ass) | `\~my~ink(amount,speed,life,size,sink,spread,colour,opacity)` | ink comes off the letters into water |
| [liquid.ass](liquid.ass) | `\~my~liquid(melt,gravity,thick,far)` | the letters melt, draw threads and drip |
| [melt.ass](melt.ass) | `\~my~melt(amount,gravity,thick,begin)` | the letters sag; quick, also for letters that turn or grow |
| [dissolve.ass](dissolve.ass) | `\~my~dissolve(amount,size,soft,glow,colour)` `\~my~dissolve3(...)` | the letters and their border dissolve in patches; the edge can glow, as paper burns |
| [sand.ass](sand.ass) | `\~my~crumble(begin,sweep)` `\~my~sand(begin,sweep,wind,rise,swirl,life,colour)` | the letters crumble, and the wind carries the grains off |
| [splash.ass](splash.ass) | `\~my~splash(begin,sweep,gravity,thick,ground)` | the letters turn to water, fall and splash |
| [sparks.ass](sparks.ass) | `\~my~sparks(many,speed,gravity,life)` | *(r5.3.1-vmod.1)* sparks fly off the letters in arcs |
| [curves.ass](curves.ass) | `\~my~out(power)` `\~my~inout(power)` `\~my~back(pull)` `\~my~spring(swings,damp)` `\~my~bounce(times)` `\~my~steps(count)` `\~my~pulse(times)` | [ways for a `\t` to go](../made-tags.md#curves): slower at the end or at both ends, too far and back, a spring, bouncing, in steps, there and back |

![Smoke rising from letters](../img/smoke.webp)

![Ink spreading in water](../img/ink.webp)

![Letters that melt and drip](../img/liquid.webp)

![Letters that begin to melt](../img/melt.webp)

![Letters that burn away](../img/dissolve.webp)

![Letters that crumble to sand](../img/sand.webp)

![Letters that fall as water](../img/splash.webp)

![Sparks that fly off glowing letters](../img/sparks.webp)

![Eight words that grow, each in another way](../img/curves.webp)

All values can be left out, and all of them animate in `\t` except `far`, `ground`, `begin`, `sweep`, and `life` of sand, splash and sparks:

```ass
{\~my~smoke(0,74,650)\t(0,80,\~my~smoke(230))}Letters that smoke
```

| Value | Meaning |
|---|---|
| amount, melt | percent; 0 stops it. For dissolve, how much is gone |
| many | how many sparks, percent of 2400 |
| rise, speed, sink, wind | script pixels a second |
| life | milliseconds until half of it is gone. For sparks, how long one glows at most |
| swirl, spread, glow, thick, soft | percent. For dissolve, `glow` is how wide the edge glows, and `soft` how soft it is |
| size | size of the swirls, or of the patches, script pixels |
| gravity | script pixels a second squared |
| far | how far from the word the liquid may go, script pixels |
| begin | when it begins, milliseconds from the line's start |
| sweep | milliseconds until the last letter follows |
| ground | how far below the word the water lands, script pixels |
| opacity | 0 to 1 |

Dissolve takes about 2 milliseconds more for a frame at 1080, and melt about 5. Sparks take about 5 milliseconds for a frame at 1080 in the 64-bit filter, sand about 8 and splash about 12. Smoke, ink and liquid are simulations: the samples are made for `PlayResY: 1080`, and take roughly 5 to 25 milliseconds more for a frame of that size. For smaller scripts, write larger parts, such as `1/2` in place of `1/3` at 720.

How to write a tag is in [Tags a script brings itself](../made-tags.md). The programs of sand, splash and sparks are in [code](code), and [Particles](../made-tags.md#particles-tags-with-a-program) says how they work.

## A whole scene

[banner.ass](banner.ass) is not a tag but a finished scene, the picture on the [front page](../../README.md). It brings no tags of its own: it uses the filter's [`\glass`](../tags.md#glass-glass) on [`\3d`](../tags.md#cards-and-the-camera-3d-camera) cards, two [`\light`](../tags.md#lights-light) lines, a camera with [`\dof`](../tags.md#depth-of-field-dof), and blurred circles on [`\mover`](../tags.md#polar-move) for the colours. Its comments say what each part does.

![VSFilterMod, Vmoe Mod: a lens of clear glass glides over the name, and glass labels with the names of tags float beside it](../img/banner.webp)
