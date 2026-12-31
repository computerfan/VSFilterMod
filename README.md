# VSFilterMod, Vmoe mod

![VSFilterMod, Vmoe Mod: a lens of clear glass glides over the name and bends its letters, and glass labels with the names of tags float beside it](docs/img/banner.webp)

A subtitle renderer for Windows, by Vmoe Fansub. It is VSFilter with extra override tags for ASS subtitles: gradients, images, blend modes, glass, light rays, 3D scenes with a camera and lights, curves for `\t`, moves and fades, and more. A script can also bring tags of its own. It works in Aegisub, AviSynth, VapourSynth and DirectShow players.

**Why more tags:** ASS comes from a time when a computer could do little more than draw letters with a border while the video played. Today's computers are far stronger. They can blur, light and move many letters in real time, and even run a small simulation of smoke or water. Effect subtitles, as for concerts and opening songs, need such things. Without these tags they are made in a video editor, or written out frame by frame as thousands of lines. With them an effect is a few tags in a script that stays text: easy to change, and still a softsub for those who have this filter.

| Page | What is in it |
|---|---|
| [Installing and using](docs/install.md) | Aegisub, MPC-BE and other players, madVR, AviSynth and VapourSynth, burning a script into a video, libass |
| [libass-vmod](docs/libass-vmod.md) | the letters of libass with the effects of this filter: a renderer to choose in Aegisub, players, AviSynth and VapourSynth, also for [web pages](docs/libass-vmod-web.md) and [other programs](docs/libass-vmod-library.md) |
| [HDR](docs/hdr.md) | what HDR is, where subtitles belong in it and how film and television handle that, light in a script (`&HFFFFFF&@400`, `\hdr400`), and burning a script into HDR video |
| [All tags](docs/tags.md) | with pictures, since which version each one is there, and what draws differently in old scripts |
| [Tags a script brings itself](docs/made-tags.md) | how to write one, as formulas or as a small program, with [samples](docs/samples/README.md): smoke, ink, sand, water, melting and dissolving letters |
| [Packed lines](docs/packed-lines.md) | a large script made four to five times smaller, and still an ASS file that goes into Matroska |
| [Drawing on the GPU](docs/graphics-card.md) | heavy frames, particles, noise and the formulas of a script's own tags drawn faster by the GPU, how to switch it on, and what it needs |
| [Moving from Lua](docs/lua-extension.md) | how to write a Lua effect as such a tag, and the page on the old Lua extension |
| [Beside other renderers](docs/other-filters.md) | what Masaiki's VSFilterMod, xy-VSFilter, libass, MPC-HC and MPC-BE draw differently, and how to write one script for all of them |
| [What is new](CHANGELOG.md) | the changes of each version |
| [Building it](docs/building.md) | from the source, and the libraries in it |

The picture at the top is drawn by the filter itself, from the script [docs/samples/banner.ass](docs/samples/banner.ass).

**About the format:** these tags are additions of this filter and [not part of the ASS specification](docs/tags.md#not-part-of-the-ass-specification). A script that uses them keeps `ScriptType: v4.00+`.

**About softsubs:** only this filter draws all of these tags. Other players leave them out or misread them. Give a softsub with such tags only to people who play it with this filter, and offer everyone else a plain script or a hardsub. Heavy effects may also be too slow to play in real time.

These pages describe r5.3.1-vmod.1, which is not released yet. They say since which version each thing is there. The pages of the released r5.3.1-vmod are in [its own branch](https://github.com/computerfan/VSFilterMod/tree/release/r5.3.1-vmod).

## Install

Take `VSFilterMod.dll` from the [releases](https://github.com/computerfan/VSFilterMod/releases): `x64` for 64-bit programs, `x86` for 32-bit ones. How to put it into Aegisub or a player is in [Installing and using](docs/install.md).

## Known issues

- OpenType fonts such as Source Han Sans come out much smaller when written vertically (`@Source Han Sans`), as in every VSFilter. [`\vert1`](docs/tags.md#vertical-text-vert) gives them their full size. It is a tag of its own because many scripts already make up for the small letters with a larger font size.
- Simulations, such as the smoke and ink samples, and big blurs need a lot of time and memory. Use the 64-bit version for heavy scripts.

## Where it comes from

| Based on | Version |
|---|---|
| [Masaiki/VSFilterMod](https://github.com/Masaiki/VSFilterMod) | r5.2.7, with the changes of r5.3.0, r5.3.1 and after, named in the [changelog](CHANGELOG.md) |
| [sorayuki/VSFilterMod](https://github.com/sorayuki/VSFilterMod) | r5.2.6 |
| [teplofizik/VSFilterMod](https://github.com/teplofizik/vsfiltermod) | @3651264 (Aug 21, 2014) |

**Version numbers:** the number is that of the newest community release, with `vmod` after it. r5.3.1-vmod has what Masaiki's r5.3.1 has. Later changes on the same release count up: r5.3.1-vmod.1, r5.3.1-vmod.2.

Before them came HolyWu's VapourSynth port, MPC-HC's VSFilter and Gabest's DirectVobSub. The filter is under the [GPL version 3](LICENSE). The libraries in it have licences of their own, listed in [Building it](docs/building.md#libraries).
