# libass-vmod

[中文](libass-vmod.zh-CN.md)

> New in r5.3.1-vmod.1. By qwe7989199 ([#13](https://github.com/computerfan/VSFilterMod/pull/13)).

A subtitle renderer does two jobs. It finds the fonts and makes the letters, and it draws them with their effects. VSFilterMod leaves the first job to Windows. libass-vmod is a renderer that gives it to libass, HarfBuzz and FreeType, the libraries that mpv and VLC use, and leaves the second to this filter. So it draws all of the [tags](tags.md), the [tags a script brings itself](made-tags.md) and [packed lines](packed-lines.md).

Because its letters do not come from Windows, the same renderer also works where there is no Windows:

| You want to | Page |
|---|---|
| use it in Aegisub, a player, AviSynth or VapourSynth | this one. It is in `VSFilterMod.dll`, nothing else is needed |
| show subtitles with these effects on a web page | [libass-vmod on web pages](libass-vmod-web.md) |
| build it into a player or another program | [libass-vmod in other programs](libass-vmod-library.md) |

The [releases](https://github.com/computerfan/VSFilterMod/releases) hold the filter alone. The web player and the library are built from the source.

## Three renderers in one DLL

| | `vsfiltermod`, the default | `libass-vmod` | `libass` |
|---|---|---|---|
| Letters by | Windows | libass, HarfBuzz, FreeType | libass, HarfBuzz, FreeType |
| Effects by | this filter | this filter | libass |
| This filter's tags | all | all | none |
| Good for | everything: a script looks as in VSFilter | seeing a script as the web player and the library show it | seeing a script as mpv and VLC show it |

The filter keeps to its own renderer until you choose another.

## Choosing it

| Program | How |
|---|---|
| Aegisub | the subtitles provider `CSRI/libass-vmod_textsub` |
| AviSynth | `TextSubMod("song.ass", renderer="libass-vmod")`. `MaskSubMod` has the parameter too |
| VapourSynth | `core.vsfm.TextSubMod(clip, file="song.ass", renderer="libass-vmod")` |
| DirectShow players | the DWORD `Libass` under `HKEY_CURRENT_USER\Software\Gabest\VSFilterMod\Text`: 0 is the filter's own renderer, 1 [ordinary libass](install.md#libass), 2 libass-vmod. Then open the video again |

For players, in a command prompt:

```cmd
reg add HKCU\Software\Gabest\VSFilterMod\Text /v Libass /t REG_DWORD /d 2 /f
```

## What looks different

Drawings (`\p1`) are the same in both to the byte, with every tag. Letters are the same too with most TrueType fonts (`.ttf`, `.ttc`) that have all the characters of the line. They differ in these cases:

- **Most OpenType fonts (`.otf`),** such as Noto Sans CJK or Source Han Serif, and some variable fonts, such as Noto Serif JP. The letters stand in the same place with the same size. Only pixels along their edges are a little lighter or darker, mostly by 10 to 30 of 255 levels, and by 95 at most in the frames that were compared.
- **Characters the font does not have,** as Japanese ones in Consolas. Both renderers take them from another font, but not always from the same one.
- **Fonts that are not installed.** The font that Windows takes in its place stands in, as in the default renderer. A script that brings fonts of its own takes one of these first.
- **Vertical text in `.otf` fonts,** as `@Noto Sans CJK SC Regular`. It has its full size here, also without [`\vert1`](tags.md#vertical-text-vert). The filter's own renderer draws it as small as Windows makes it. A script that makes up for that with a larger `\fs` comes out too large.

A script that takes its shape from the letters can show more of a difference than its edges: in [`sand.ass`](samples/sand.ass) a slightly other edge gives other grains.

> To have the same letters on every computer, send the fonts along, or put them into the script (Aegisub: *File*, *Fonts Collector*). The web player has no other fonts than those in the script and those that the page gives it.

## The GPU

[The filter's GPU setting](graphics-card.md) holds for libass-vmod as well: with it switched on, the GPU may draw particles, noise and glass, with the same picture. Ordinary libass does not use it.

The library and the web player have [settings](libass-vmod-library.md#the-gpu) [of their own](libass-vmod-web.md#the-gpu). So does a filter that you [build](building.md#build) with `/p:VmodVulkan=true`: there the GPU can do the blurs of this renderer too.

## When something looks wrong

Draw the line with `vsfiltermod` first. If it is wrong there as well, the letters are not to blame. If only libass-vmod is off, look at the font: is it installed, under exactly the name in the script, and does it have the characters? A list of what to look at next, down to the places in the source, is in the [tests of libass-vmod](../src/libass-vmod/tests/README.md#where-a-difference-comes-from).
