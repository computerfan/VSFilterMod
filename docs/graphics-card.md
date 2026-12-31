# Drawing on the GPU

[中文](graphics-card.zh-CN.md)

> New in r5.3.1-vmod.1. Particles and noise by qwe7989199 ([#11](https://github.com/computerfan/VSFilterMod/pull/11)).

The filter draws subtitles on the CPU. For four kinds of heavy work the 64-bit filter can use the GPU (the graphics card) instead: particles made of thousands of lines, large noise patterns, glass, and the formulas of [tags a script brings itself](made-tags.md). The picture is the same, bit for bit. Only the time differs.

It is **off** until you switch it on. All else is always drawn by the CPU: text, borders, `\bloom`, `\rays`, `\3d` cards, the light on them and the blur of a lens. The setting holds for the filter's own renderer and for [libass-vmod](libass-vmod.md). Ordinary [libass](install.md#libass) does not use the GPU.

## Is it for me?

| Your script has | Does the GPU help? |
|---|---|
| ordinary lines, karaoke, signs | no. The GPU is never touched |
| a run of 16,384 or more small moving drawings with [`\motionblur`](tags.md#flat-line-motion-blur) on the screen at once. With shadows, half as many are enough | yes |
| [`\$noise`](tags.md#moving-pattern-noise) over a large area, from about a quarter of a Full HD picture | often |
| [`\glass`](tags.md#glass-glass) on lines of many letters, or on large ones | yes. [Less for some](#what-the-gpu-draws), such as letters with `\rays` |
| the same particles without `\motionblur` | no. The CPU is quicker than the way to the GPU and back |
| [a tag of its own](made-tags.md) whose formulas have much to do for each pixel, such as layers of noise or a wide blur | yes. Little when they are short |
| a tag of its own with tens of thousands of [particles](made-tags.md#particles-tags-with-a-program), or with very large ones | yes, for drawing them. The program that moves them runs on the CPU. With a few thousand small ones the CPU is as quick |

It pays most where one frame is drawn after the other: in Aegisub, and when you burn a script into a video with AviSynth or VapourSynth. A player with [madVR](install.md#mpc-be-and-other-directshow-players) draws that way too. In other players several frames are drawn at once, each on a thread of its own, and only one of these threads has the GPU. There the gain is small.

A frame at 1920 × 1080, drawn one after the other on a PC with 24 threads and a GeForce RTX 5070:

| | CPU | With the GPU |
|---|---|---|
| 24,000 particles with `\motionblur` and shadow | 17 ms | 12 ms |
| 50,000 of them | 24 ms | 15 ms |
| noise over the whole picture, 4 octaves | 15 ms | 15 ms |
| the same with 6 octaves | 22 ms | 16 ms |
| 20 letters of glass, each a line of its own | 3 ms | 0.6 ms |
| 40 of them on cards with two lights | 10 ms | 2.6 ms |
| a word of glass in `\fs420` on such a card | 13 ms | 9 ms |
| clouds behind a word, over the whole picture, by a script's own formulas: three layers of noise, 16 octaves in all | 15 ms | 3 ms |
| a glow behind a word, over the whole picture, by formulas: a blur 81 pixels wide, across in one pass and down in the next | 34 ms | 10 ms |
| the sample [`ink.ass`](samples/ink.ass), where the formulas are a part of the work | 4 ms | 3 ms |

The slower the CPU beside the GPU, the more there is to gain.

The GPU also takes work off the CPU. On the same PC, in MPC-BE with madVR, the noise with 6 octaves kept 17 CPU cores busy, and 1 with the GPU. The 24,000 particles took 6 cores, and 2 with the GPU.

## Switching it on

**Players:** tick *Use the GPU where it is faster*. It is on the page *Misc* of the filter's settings, and in the menu of the filter's icon beside the clock (right click). It counts at once, while the video plays, and for every video after it.

![The lower half of the page Misc. The last box, Use the GPU where it is faster, is ticked. Beside it is the list of GPUs.](img/gpu-setting.png)

**Aegisub** has no such menu for the filter, but follows the same setting. Tick it in a player, or in a command prompt set the DWORD `GPU` to 1 under `HKEY_CURRENT_USER\Software\Gabest\VSFilterMod\General`:

```cmd
reg add HKCU\Software\Gabest\VSFilterMod\General /v GPU /t REG_DWORD /d 1 /f
```

Then open the script again, or in a player the video. With `/d 0` it is off again.

**AviSynth, VapourSynth:** the parameter `gpu`.

```
TextSubMod("song.ass", gpu=true)
```

```python
clip = core.vsfm.TextSubMod(clip, file="song.ass", gpu=1)
```

### More than one GPU

A PC can have two: many laptops have one built into the CPU and a dedicated one. By itself the filter takes the first dedicated GPU that can do this work, and one built into the CPU only when there is no other. You can name another, for example to leave the dedicated one to madVR or a game.

**Players:** choose it in the list beside *Use the GPU where it is faster*. With two or more to choose from, the menu of the filter's icon has the same list under *GPU*. *Automatic* leaves it to the filter. The choice counts at once.

**Aegisub, AviSynth and VapourSynth** follow this choice too, once the GPU is switched on for them. Without a player, write the name into the string `GPUDevice`, beside `GPU`:

```cmd
reg add HKCU\Software\Gabest\VSFilterMod\General /v GPUDevice /t REG_SZ /d "NVIDIA GeForce RTX 5070" /f
```

An empty name is *Automatic*. Open the script again after that.

- The list has the GPUs that can do the work. One that is missing there lacks [what it needs](#what-it-needs).
- The second of two with the same name has `#2` behind it.
- If the chosen GPU is taken out of the PC, the list says *not found*, and the filter chooses by itself until it is back.
- One GPU does all of it. The work is not spread over several.
- The picture is the same on each. Whichever it is, its first frames are [compared with the CPU's](#what-to-know-before-you-use-it).

A script cannot switch the GPU on or choose one. It cannot bring programs for the GPU (shaders) either, but it can bring [formulas](made-tags.md), which work on each pixel as a shader does. The filter checks them and makes a shader of them itself, so the driver never sees a word of the script.

## What it needs

- the 64-bit filter. The 32-bit one draws everything on the CPU: the box in its settings is grey, and its menu has no such entry
- a GPU whose driver has Vulkan 1.1 with 64-bit numbers in shaders (`shaderFloat64`). For noise, OpenGL 4.3 will do too. Windows decides which GPU a program gets for OpenGL, so with a GPU chosen by name it is used only when it is that one
- a CPU with AVX2

Nothing else has to be installed. Without such a GPU, or when it fails, the CPU draws.

## What to know before you use it

- **It starts in the background.** The CPU draws until the GPU is ready, half a second or so.
- **It is tested first.** The first frames of each kind are drawn by both, and compared. When a single byte differs, the GPU is not used. It is chosen only when it is more than 10% faster, the way there and back included. Later frames are not compared.
- **It takes memory,** 130 to 220 MB for each kind of work on the PC above, and up to 400 MB for formulas that fill a 4K picture. One script at a time has the GPU, whatever the number of windows, clips or threads. The others draw on the CPU. After 20 seconds without work for it, or 3 when another script is waiting, the GPU is let go and its memory is free again. While the program cannot get another 256 MB, the GPU is not started. The CPU draws, and the filter asks again later.
- **A driver that crashes takes the program with it.** The filter can go back to the CPU after an error, but not after that. If a player closes by itself since you switched this on, switch it off.
- **After a failure** the GPU is left alone until you open the script again. Switching the setting off and on tries it once more.

## What the GPU draws

**Particles.** One run of drawings that follow one another in the order of drawing. The CPU reads the lines, reckons where everything is, and makes the shape of each drawing once. The GPU smears the shapes along their way (`\motionblur`), softens them (`\blur`), and lays fill, border and shadow over one another in their order. (The [`particles`](made-tags.md#particles-tags-with-a-program) of a script's own tag are something else. Their program always runs on the CPU.)

- The run has at least 4,096 drawings, and up to 131,072 with a shadow counting as one more. Any other line between them ends it. The run with the most smeared drawings is taken, one in each frame.
- The shape is at most 16 by 16 pixels, and moves less than about 3 pixels from one of its samples to the next. A few that don't fit are made by the CPU. When it is more than 1 in 24, the CPU draws the whole run.
- The picture is at most 4096 by 2304.

**Noise.** The smooth and the vein pattern (`type` 0 and 1) with `screen` 0 or 1.

- The area has at least 131,072 pixels, is at least 96 wide, and is covered for the most part.
- On x64 the scale starts at 0.5 video pixels, with 1 to 6 octaves and 2 to 8 colours. Stripe fills (type 2) use the CPU.
- Not in perspective, and not in the syllable a `\kf` is just running through.

**Glass.** Lines with [`\glass`](tags.md#glass-glass), flat or on a `\3d` card with lights, in a `\group` and under a `\mask` too. The CPU makes the shape of the letters and their colours. The GPU rounds the bevel, bends the picture behind, and works out the light.

- A frame has at least 32,768 pixels of glass. A small letter counts as 6,144.
- The way to the GPU and back takes as long as one small letter does on the CPU. So letters wait for each other and go together, until another line is drawn where one of them lies.
- A script can help: with a highlight over each letter, put all the highlights into a higher layer than the glass. If they lie between the letters in the order of drawing, each letter makes the way alone.
- A letter with `\rays` makes it alone too, as its rays fall on the next one.
- Not where a card with `\cast` casts a shadow, not with more than 16 lights on a card, and not where the camera has one of the three fisheye lenses ([`\lens`](tags.md#lenses-lens) 1 to 3).
- One line of glass has at most 1.5 million pixels.

**Formulas.** The tags a script brings itself: their layers, fills, shapes, passes and simulations. A layer goes there with all its passes in one piece. [What runs on the GPU](made-tags.md#what-runs-on-the-gpu) says which parts of a tag it can do, and what keeps one on the CPU.

- A frame has at least 24 million operations, the pixels times what the formulas do for each: about ten of them on each pixel of a Full HD picture. Once the GPU is at work, a layer or a simulation of 2 million is enough.
- The shader for a formula is made in the background when the tag is first drawn. The CPU draws until it is there.
- Several words that are drawn at the same moment, each on a thread of its own, do not wait for one another: one has the GPU, and the CPU draws the others.

## Looking closer

These environment variables are for tests. Set them before the program starts, and they stand above the setting.

| Variable | Meaning |
|---|---|
| `VSFILTERMOD_GPU_BACKEND` | `cpu`: the CPU draws. `auto`: the faster one, as with the setting. `vulkan`: the GPU, even where it is slower |
| `VSFILTERMOD_PARTICLE_BACKEND` | the same for particles alone |
| `VSFILTERMOD_NOISE_BACKEND` | the same for noise alone. `opengl` is there too |
| `VSFILTERMOD_GLASS_BACKEND` | the same for glass alone |
| `VSFILTERMOD_FORMULA_BACKEND` | the same for the formulas of a script's own tags alone |
| `VSFILTERMOD_GPU_DEVICE` | the name of [the GPU to use](#more-than-one-gpu), in place of `GPUDevice` |
| `VSFILTERMOD_NOISE_SPLIT` | `0` disables sharing, `1` also permits it on integrated GPUs. By default, automatic mode can split large fills between the CPU and a discrete GPU |
| `VSFILTERMOD_GPU_STAGING` | `1`: copy the picture through a buffer of the driver, even where the GPU can write to the filter's memory |
| `VSFILTERMOD_PARTICLE_TRACE`, `VSFILTERMOD_NOISE_TRACE`, `VSFILTERMOD_GLASS_TRACE`, `VSFILTERMOD_FORMULA_TRACE` | `1`: tell what happens, on standard error and in the debugger |

What the trace says:

| Word | Meaning |
|---|---|
| `launch`, `ready`, `ready-direct`, `ready-staged` | the GPU is being started; it is ready, writing to the filter's memory or through a buffer |
| `device` | the name of the GPU |
| `busy` | another script has the GPU, or two earlier starts are still being closed |
| `reuse` | the device of a script that was just closed is taken over, as in an editor that opens the script again after each change |
| `compile`, `compiled` | a shader for another kind of motion is being made ready, or is ready |
| `probe-gl`, `gl-ready`, `gl-unavailable` | OpenGL is tried after Vulkan |
| `verified`, `isolate` | both have drawn, and the pictures are the same; the time is measured again, one after the other |
| `selected`, `cpu` | who draws from now on. For noise, 0 is the CPU, 1 Vulkan, 2 OpenGL |
| `render`, `render-probe`, `render-split` | a frame from the GPU; one drawn by both; one shared by both |
| `unsupported`, `too large` | this run does not fit; the CPU draws it |
| `preparing`, `made`, `prepared` | shaders for formulas are being made; one is written, with so many operations; the driver has compiled them |
| `cpu ~name, …` | this tag stays on the CPU, and why |
| `differs` | where the GPU's result is not the CPU's, and both numbers |
| `slow`, `recheck`, `solo` | the choice was not the faster one any more |
| `released` | nothing to do for a while: the device is gone |
| `unavailable`, `fallback`, `allocation`, `mismatch`, `error` | the GPU failed or drew something else; the CPU draws |

How it chooses, in detail:

- For particles, the kinds are told apart by their number, whether they are smeared, and the size of the picture. The first three frames of a kind are drawn by both, and so is the first with another shader. When the CPU wins, it draws the next 120 runs of this kind, then both are tried again; every time it wins again, it draws four times as many before the next try.
- For noise, the kinds are told apart by the area, the octaves and the `warp`. The first two frames are drawn by both. Vulkan comes first. OpenGL is tried if Vulkan fails, is rejected, or takes at least twice as long as the CPU in the initial measurements. Explicit OpenGL selection bypasses this policy.
- Automatic noise sharing uses disjoint rows of a dense fill of at least 524,288 pixels and 96 rows. Both devices must have comparable timings. The split is adjusted after each draw and disabled for that profile after three consecutive draws at least as slow as the faster device alone.
- For glass, the kinds are told apart by the number of letters that go together, their pixels, and whether they are lit. The first two of a kind are drawn by both and compared byte for byte. In automatic mode, if the initial GPU time is between 90% and 140% of the CPU time, up to three more ordinary draws are timed on the GPU. Two must finish in less than 90% of the CPU time to keep using it. When the CPU wins, it draws the next 250 of this kind.
- For formulas, the kinds are told apart by the tag, by what is made (a layer, a fill, the steps of a simulation) and by the number of pixels. The rest is as for glass, with two differences. The GPU also has to save at least 0.4 ms, since the frame around the formula loses about as much by waiting for it. And when the CPU wins again, it draws twice as many before the next try as the time before, or four times as many if the GPU took more than twice as long.
- Starting may take 10 seconds, a frame half a second. After that the GPU counts as failed, and the script is drawn by the CPU to its end.
- While a driver does not answer, no other script tries it.
- All calls to the driver come from threads of the filter's own, one for each kind of work. Only one of them at a time makes its device or ends. Each holds the DLL until it is through, up to a second after the script was closed.

The shaders are in `tools/particles`, `tools/noise` and `tools/glass`. What all shaders for formulas have in common is in `tools/formulas/formula.comp`, and `src/subtitles/gpu/FormulaCode.h` puts the formula into it. `dots.comp` beside it draws the dots of a script's own particles. [Building](building.md#compute-resources) says how to change them, and [the tests](../tests/README.md#gpu-comparisons) how to compare two builds.
