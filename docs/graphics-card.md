# Drawing on the graphics card

[中文](graphics-card.zh-CN.md)

> New in r5.3.1-vmod.1. By qwe7989199 ([#11](https://github.com/computerfan/VSFilterMod/pull/11)).

The filter draws subtitles on the processor. For two kinds of heavy work the 64-bit filter can use the graphics card instead: particles made of thousands of lines, and large noise patterns. The picture is the same, bit for bit. Only the time differs.

It is **off** until you switch it on. All else is always drawn by the processor: text, borders, `\bloom`, `\rays`, glass, light, `\3d` cards and the blur of a lens.

## Is it for me?

| Your script has | Does the card help? |
|---|---|
| ordinary lines, karaoke, signs | no. The card is never touched |
| a run of 16,384 or more small moving drawings with [`\motionblur`](tags.md#flat-line-motion-blur) on the screen at once. With shadows, half as many are enough | yes |
| [`\$noise`](tags.md#moving-pattern-noise) over a large area, from about a quarter of a Full HD picture | often |
| the same particles without `\motionblur` | no. The processor is quicker than the way to the card and back |

It pays most where one frame is drawn after the other: in Aegisub, and when you burn a script into a video with AviSynth or VapourSynth. A player with [madVR](install.md#mpc-be-and-other-directshow-players) draws that way too. In other players several frames are drawn at once, each on a thread of its own, and only one of these threads has the card. There the gain is small.

A frame at 1920 × 1080, drawn one after the other on a PC with 24 threads and a GeForce RTX 5070:

| | Processor | With the card |
|---|---|---|
| 24,000 particles with `\motionblur` and shadow | 17 ms | 12 ms |
| 50,000 of them | 24 ms | 15 ms |
| noise over the whole picture, 4 octaves | 15 ms | 15 ms |
| the same with 6 octaves | 22 ms | 16 ms |

The slower the processor beside the card, the more there is to gain.

The card also takes work off the processor. On the same PC, in MPC-BE with madVR, the noise with 6 octaves kept 17 processor cores busy, and 1 with the card. The 24,000 particles took 6 cores, and 2 with the card.

## Switching it on

**Players and Aegisub:** set the DWORD `GPU` to 1 under `HKEY_CURRENT_USER\Software\Gabest\VSFilterMod\General`. In a command prompt:

```cmd
reg add HKCU\Software\Gabest\VSFilterMod\General /v GPU /t REG_DWORD /d 1 /f
```

Then open the video or the script again. With `/d 0` it is off again.

**AviSynth, VapourSynth:** the parameter `gpu`.

```
TextSubMod("song.ass", gpu=true)
```

```python
clip = core.vsfm.TextSubMod(clip, file="song.ass", gpu=1)
```

A script cannot switch it on, and cannot bring programs for the card (shaders) of its own. What comes nearest are [tags a script brings itself](made-tags.md): their formulas work on each pixel as a shader does, on the processor.

## What it needs

- the 64-bit filter. The 32-bit one takes the setting and draws everything on the processor
- a graphics card whose driver has Vulkan 1.1 with 64-bit numbers in shaders (`shaderFloat64`). For noise, OpenGL 4.3 will do too
- a processor with AVX2

Nothing else has to be installed. Without such a card, or when it fails, the processor draws.

## What to know before you use it

- **It starts in the background.** The processor draws until the card is ready, half a second or so.
- **It is tested first.** The first frames of each kind are drawn by both, and compared. When a single byte differs, the card is not used. It is chosen only when it is more than 10% faster, the way there and back included. Later frames are not compared.
- **It takes memory,** 130 to 220 MB on the PC above. One script at a time has the card, whatever the number of windows, clips or threads. The others draw on the processor. After 20 seconds without work for it, or 3 when another script is waiting, the card is let go and its memory is free again.
- **A driver that crashes takes the program with it.** The filter can go back to the processor after an error, but not after that. If a player closes by itself since you switched this on, switch it off.

## What the card draws

**Particles.** One run of drawings that follow one another in the order of drawing. The processor reads the lines, reckons where everything is, and makes the shape of each drawing once. The card smears the shapes along their way (`\motionblur`), softens them (`\blur`), and lays fill, border and shadow over one another in their order.

- The run has at least 4,096 drawings, and up to 131,072 with a shadow counting as one more. Any other line between them ends it. The run with the most smeared drawings is taken, one in each frame.
- The shape is at most 16 by 16 pixels, and moves less than about 3 pixels from one of its samples to the next. A few that don't fit are made by the processor. When it is more than 1 in 24, the processor draws the whole run.
- The picture is at most 4096 by 2304.

**Noise.** The smooth and the vein pattern (`type` 0 and 1) with `screen` 0 or 1.

- The area has at least 131,072 pixels, is at least 96 wide, and is covered for the most part.
- The size of the noise is 40 pixels of the video or more, with 1 to 6 octaves and 2 to 8 colours.
- Not in perspective, and not in the syllable a `\kf` is just running through.

## Looking closer

These environment variables are for tests. Set them before the program starts, and they stand above the setting.

| Variable | Meaning |
|---|---|
| `VSFILTERMOD_GPU_BACKEND` | `cpu`: the processor draws. `auto`: the faster one, as with the setting. `vulkan`: the card, even where it is slower |
| `VSFILTERMOD_PARTICLE_BACKEND` | the same for particles alone |
| `VSFILTERMOD_NOISE_BACKEND` | the same for noise alone. `opengl` is there too |
| `VSFILTERMOD_NOISE_SPLIT` | `1`: with `auto`, card and processor share a large noise area when both are about as fast |
| `VSFILTERMOD_GPU_STAGING` | `1`: copy the picture through a buffer of the driver, even where the card can write to the filter's memory |
| `VSFILTERMOD_PARTICLE_TRACE`, `VSFILTERMOD_NOISE_TRACE` | `1`: tell what happens, on standard error and in the debugger |

What the trace says:

| Word | Meaning |
|---|---|
| `launch`, `ready`, `ready-direct`, `ready-staged` | the card is being started; it is ready, writing to the filter's memory or through a buffer |
| `busy` | another script has the card |
| `reuse` | the device of a script that was just closed is taken over, as in an editor that opens the script again after each change |
| `compile`, `compiled` | a shader for another kind of motion is being made ready, or is ready |
| `probe-gl`, `gl-ready`, `gl-unavailable` | OpenGL is tried after Vulkan |
| `verified`, `isolate` | both have drawn, and the pictures are the same; the time is measured again, one after the other |
| `selected`, `cpu` | who draws from now on. For noise, 0 is the processor, 1 Vulkan, 2 OpenGL |
| `render`, `render-probe`, `render-split` | a frame from the card; one drawn by both; one shared by both |
| `unsupported` | this run does not fit; the processor draws it |
| `slow`, `recheck`, `solo` | the choice was not the faster one any more |
| `released` | nothing to do for a while: the device is gone |
| `unavailable`, `fallback`, `allocation`, `mismatch`, `error` | the card failed or drew something else; the processor draws |

How it chooses, in detail:

- For particles, the kinds are told apart by their number, whether they are smeared, and the size of the picture. The first three frames of a kind are drawn by both, and so is the first with another shader. When the processor wins, it draws the next 120 runs of this kind, then both are tried again; every time it wins again, it draws four times as many before the next try.
- For noise, the kinds are told apart by the area, the octaves and the `warp`. The first two frames are drawn by both. Vulkan comes first. OpenGL is tried when Vulkan does not start, or needs more than half of the processor's time.
- Starting may take 10 seconds, a frame half a second. After that the card counts as failed, and the script is drawn by the processor to its end.
- While a driver does not answer, no other script tries it.
- All calls to the driver come from a thread of the filter's own. It holds the DLL until it is through, up to a second after the script was closed.

The shaders are in `tools/particles` and `tools/noise`. [Building](building.md#compute-resources) says how to change them, and [the tests](../tests/README.md#gpu-comparisons) how to compare two builds.
