# VSFilterMod, Vmoe mod

A subtitle renderer for Windows, by Vmoe Fansub. It is VSFilter with extra override tags for ASS subtitles: gradients, images, blend modes, glass, light rays, 3D scenes with a camera and lights, and more. A script can also bring tags of its own. It works in Aegisub, AviSynth, VapourSynth and DirectShow players.

| Page | What is in it |
|---|---|
| [Installing](docs/install.md) | Aegisub, MPC-BE and other players, madVR, settings |
| [AviSynth and VapourSynth](docs/avisynth-vapoursynth.md) | the functions and their parameters |
| [All tags](docs/tags.md) | with pictures, and since which version each one is there |
| [Tags a script brings itself](docs/made-tags.md) | how to write one, with [samples](docs/samples/README.md): smoke, ink, sand, water, melting and dissolving letters |
| [Old scripts](docs/old-scripts.md) | what draws differently since r5.2.7b |
| [HDR](docs/hdr.md) | lines brighter than white, and how to render them |
| [libass](docs/libass.md) | the second renderer in the DLL |
| [What is new](CHANGELOG.md) | the changes of each version |
| [Building it](docs/building.md) | from the source, and the libraries in it |

![Letters that cast a soft shadow on a wall](docs/img/shadow.png)

**About softsubs:** only this filter draws all of these tags. Other players leave them out or misread them. Give a softsub with such tags only to people who play it with this filter, and offer everyone else a plain script or a hardsub. Heavy effects may also be too slow to play in real time.

These pages describe r5.3.1-vmod. What came with it is marked, and is not in r5.2.7b.

## Install

Take `VSFilterMod.dll` from the [releases](https://github.com/computerfan/VSFilterMod/releases): `x64` for 64-bit programs, `x86` for 32-bit ones. How to put it into Aegisub or a player is in [Installing](docs/install.md).

## Known issues

- OpenType fonts such as Source Han Sans come out much smaller when written vertically (`@Source Han Sans`). The filter draws fonts with GDI, as every VSFilter does, and GDI handles such fonts badly.
- Simulations, such as the smoke and ink samples, and big blurs need a lot of time and memory. Use the 64-bit version for heavy scripts.

## Where it comes from

| Based on | Version |
|---|---|
| [Masaiki/VSFilterMod](https://github.com/Masaiki/VSFilterMod) | r5.2.7, with the changes of r5.3.0, r5.3.1 and after, named in the [changelog](CHANGELOG.md) |
| [sorayuki/VSFilterMod](https://github.com/sorayuki/VSFilterMod) | r5.2.6 |
| [teplofizik/VSFilterMod](https://github.com/teplofizik/vsfiltermod) | @3651264 (Aug 21, 2014) |

**Version numbers:** the number is that of the newest community release, with `vmod` after it. r5.3.1-vmod has what Masaiki's r5.3.1 has. Later changes on the same release count up: r5.3.1-vmod.1, r5.3.1-vmod.2.

Before them came HolyWu's VapourSynth port, MPC-HC's VSFilter and Gabest's DirectVobSub. The filter is under the [GPL version 3](LICENSE). The libraries in it have licences of their own, listed in [Building it](docs/building.md#libraries).
