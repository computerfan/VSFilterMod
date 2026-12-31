# Drawing on the GPU

[中文](graphics-card.zh-CN.md)

> New in r5.3.1-vmod.1. Particles and noise by qwe7989199 ([#11](https://github.com/computerfan/VSFilterMod/pull/11)).

The filter draws subtitles on the CPU. For heavy work the 64-bit filter can use the GPU (the graphics card) instead:

- **whole frames** with much on them, such as glows, rays, glass, the blur of a lens, and many letters over one another
- **single parts** of a frame: particles made of thousands of lines, large noise patterns, glass, and the formulas of [tags a script brings itself](made-tags.md)

Only the time differs. The picture is the same bit for bit, except under the light of `\bloom` and `\rays` in whole frames: there a few pixels can be [1 level of 255](#what-to-know-before-you-use-it) brighter or darker, which nobody sees.

It is **off** until you switch it on. The CPU always reads the script, and makes the shapes of the letters and their colours. The setting holds for the filter's own renderer and for [libass-vmod](libass-vmod.md). Ordinary [libass](install.md#libass) does not use the GPU.

## Is it for me?

| Your script has | Does the GPU help? |
|---|---|
| ordinary lines, karaoke, signs | no. The GPU is never touched |
| [`\bloom`](tags.md#glow-bloom), [`\rays`](tags.md#light-rays-rays), [`\glass`](tags.md#glass-glass) or [the blur of a lens](tags.md#depth-of-field-dof) on many letters, or many layers over one another, so that a frame takes more than about 4 ms | yes: [the whole frame](#what-the-gpu-draws) is drawn there |
| a run of 16,384 or more small moving drawings with [`\motionblur`](tags.md#flat-line-motion-blur) on the screen at once. With shadows, half as many are enough | yes |
| [`\$noise`](tags.md#moving-pattern-noise) over a large area, from about a quarter of a Full HD picture | often |
| [`\glass`](tags.md#glass-glass) on lines of many letters, or on large ones | yes. [Less for some](#what-the-gpu-draws), such as letters with `\rays` |
| the same particles without `\motionblur` | no. The CPU is quicker than the way to the GPU and back |
| [a tag of its own](made-tags.md) whose formulas have much to do for each pixel, such as layers of noise or a wide blur | yes. Little when they are short |
| a tag of its own with tens of thousands of [particles](made-tags.md#particles-tags-with-a-program), or with very large ones | yes, for drawing them. The program that moves them runs on the CPU. With a few thousand small ones the CPU is as quick |

It pays most where one frame is drawn after the other: in Aegisub, and when you burn a script into a video with AviSynth or VapourSynth. A player with [madVR](install.md#mpc-be-and-other-directshow-players) draws that way too. In other players several frames are drawn at once, each on a thread of its own, and only one of these threads has the GPU. There the gain is smaller: of the first concert song below, four threads drew 75 frames in a second and not 54.

A frame at 1920 × 1080, drawn one after the other on a PC with 24 threads and a GeForce RTX 5070:

| | CPU | With the GPU |
|---|---|---|
| 24,000 particles with `\motionblur` and shadow | 17 ms | 12 ms |
| 50,000 of them | 24 ms | 15 ms |
| noise over the whole picture, 4 octaves | 15 ms | 15 ms |
| the same with 6 octaves | 22 ms | 16 ms |
| 20 letters of glass in `\fs110`, each a line of its own, `\glass(8,60,2,70,6)` | 22 ms | 2 ms |
| 40 of them in `\fs90` on cards with two lights | 31 ms | 12 ms |
| a word of glass in `\fs420` on such a card | 17 ms | 9 ms |
| four large words with a glow, `\bloom(14,60,4)` | 5 ms | 2 ms |
| the same over noise that fills the picture, with four wider glows and three words with `\rays` | 23 ms | 8 ms |
| a concert song: 230 letters, borders and shadows in a frame, 27 of them glass, 26 with a glow, 19 with rays behind the lens of a camera | 54 ms | 21 ms |
| another: 330 letters, borders and shadows in a frame, 110 with rays, 14 of glass, 7 with a glow | 50 ms | 15 ms |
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
- **It is tested first.** The first frames of each kind are drawn by both, and compared. When a single byte differs, the GPU is not used. In whole frames this is done again when something appears that the GPU has not yet drawn for this script: another blend mode, a first glow, rays, or another kind of glass or lens blur. In whole frames with glows or rays, 1 level of 255 is let through: the GPU adds up light in another order than the CPU, and the last digit is rounded differently. The GPU is chosen only when it is more than 10% faster, the way there and back included. The other frames are not compared.
- **It takes memory,** 130 to 220 MB for each kind of work on the PC above, and up to 400 MB for formulas that fill a 4K picture. One script at a time has the GPU, whatever the number of windows, clips or threads. The others draw on the CPU. After 20 seconds without work for it, or 3 when another script is waiting, the GPU is let go and its memory is free again. While the program cannot get another 256 MB, the GPU is not started. The CPU draws, and the filter asks again later.
- **A driver that crashes takes the program with it.** The filter can go back to the CPU after an error, but not after that. If a player closes by itself since you switched this on, switch it off.
- **After a failure** the GPU is left alone until you open the script again. Switching the setting off and on tries it once more.

## What the GPU draws

**Whole frames.** The CPU makes the shape of each word, its colours and its place. Then all of them go to the GPU in one trip. It lays them over the picture in their order, works out glows, rays, glass and the blur of the lens, and sends the picture back. DaVinci Resolve divides its work in a similar way: the CPU unpacks the video, and all image processing is the GPU's ([configuration guide](https://documents.blackmagicdesign.com/ConfigGuides/DaVinci_Resolve_15_Configuration_Guide.pdf)). On web pages [the player of libass-vmod](libass-vmod-web.md#whole-frames) can do the same.

- A frame has to take the CPU more than about 4 ms. Below that, the way there and back costs as much as it saves.
- Only the squares of the picture that something is drawn on travel, 32 by 32 pixels each.
- Some things have to be drawn by the CPU in between: [dithered](tags.md#fine-noise-instead-of-steps-dither) lines, a [matte](tags.md#a-matte-on-the-card-card) on a card, glass with a shadow on it, `\rays` on letters that [`\shutter`](tags.md#motion-blur-shutter) moves, light brighter than white, and tags of the script's own that read the video. What came before goes to the GPU and comes back first. So one such line in a frame costs an extra trip, and many of them make the CPU the faster one.
- All blend modes, clips, `\group` and `\mask` can be drawn there.

The parts below have a GPU way of their own. They also use it in a frame that the CPU draws for the rest. In a whole frame, the glass goes with everything else, and the others are made first, by their own way, and laid in.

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
| `VSFILTERMOD_CANVAS_BACKEND` | the same for whole frames alone |
| `VSFILTERMOD_PARTICLE_BACKEND` | the same for particles alone |
| `VSFILTERMOD_NOISE_BACKEND` | the same for noise alone. `opengl` is there too |
| `VSFILTERMOD_GLASS_BACKEND` | the same for glass alone |
| `VSFILTERMOD_FORMULA_BACKEND` | the same for the formulas of a script's own tags alone |
| `VSFILTERMOD_GPU_DEVICE` | the name of [the GPU to use](#more-than-one-gpu), in place of `GPUDevice` |
| `VSFILTERMOD_NOISE_SPLIT` | `0` disables sharing, `1` also permits it on integrated GPUs. By default, automatic mode can split large fills between the CPU and a discrete GPU |
| `VSFILTERMOD_GPU_STAGING` | `1`: copy the picture through a buffer of the driver, even where the GPU can write to the filter's memory |
| `VSFILTERMOD_CANVAS_TRACE`, `VSFILTERMOD_PARTICLE_TRACE`, `VSFILTERMOD_NOISE_TRACE`, `VSFILTERMOD_GLASS_TRACE`, `VSFILTERMOD_FORMULA_TRACE` | `1`: tell what happens, on standard error and in the debugger |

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
| `left to the processor: …` | a piece of a whole frame that the CPU has to draw in between, and why |
| `preparing`, `made`, `prepared` | shaders for formulas are being made; one is written, with so many operations; the driver has compiled them |
| `cpu ~name, …` | this tag stays on the CPU, and why |
| `differs` | where the GPU's result is not the CPU's, and both numbers |
| `slow`, `recheck`, `solo` | the choice was not the faster one any more |
| `released` | nothing to do for a while: the device is gone |
| `unavailable`, `fallback`, `allocation`, `mismatch`, `error` | the GPU failed or drew something else; the CPU draws |

How it chooses, in detail:

- For whole frames, the time of the frame counts, from reading the script to the finished picture. The GPU is started when 3 of the last 8 frames took the CPU more than 4 ms. Its first two trips are drawn by the CPU as well and compared. Then CPU and GPU draw frames by turns, three each. The GPU goes on if the middle one of its times is at least 10% and 0.5 ms shorter. The other side gets three frames again after 60, and after twice as many each time that it loses, up to 1,920. When the frames suddenly take half as long or twice as long, there is something else on the screen, and both are tried at once.
- For particles, the kinds are told apart by their number, whether they are smeared, and the size of the picture. The first three frames of a kind are drawn by both, and so is the first with another shader. When the CPU wins, it draws the next 120 runs of this kind, then both are tried again; every time it wins again, it draws four times as many before the next try.
- For noise, the kinds are told apart by the area, the octaves and the `warp`. The first two frames are drawn by both. Vulkan comes first. OpenGL is tried if Vulkan fails, is rejected, or takes at least twice as long as the CPU in the initial measurements. Explicit OpenGL selection bypasses this policy.
- Automatic noise sharing uses disjoint rows of a dense fill of at least 524,288 pixels and 96 rows. Both devices must have comparable timings. The split is adjusted after each draw and disabled for that profile after three consecutive draws at least as slow as the faster device alone.
- For glass, the kinds are told apart by the number of letters that go together, their pixels, and whether they are lit. The first two of a kind are drawn by both and compared byte for byte. In automatic mode, if the initial GPU time is between 90% and 140% of the CPU time, up to three more ordinary draws are timed on the GPU. Two must finish in less than 90% of the CPU time to keep using it. When the CPU wins, it draws the next 250 of this kind.
- For formulas, the kinds are told apart by the tag, by what is made (a layer, a fill, the steps of a simulation) and by the number of pixels. The rest is as for glass, with two differences. The GPU also has to save at least 0.4 ms, since the frame around the formula loses about as much by waiting for it. And when the CPU wins again, it draws twice as many before the next try as the time before, or four times as many if the GPU took more than twice as long.
- Starting may take 10 seconds, a frame half a second. After that the GPU counts as failed, and the script is drawn by the CPU to its end.
- While a driver does not answer, no other script tries it.
- All calls to the driver come from threads of the filter's own, one for each kind of work. Only one of them at a time makes its device or ends. Each holds the DLL until it is through, up to a second after the script was closed.

The shaders are in `tools/canvas`, `tools/particles`, `tools/noise` and `tools/glass`. What all shaders for formulas have in common is in `tools/formulas/formula.comp`, and `src/subtitles/gpu/FormulaCode.h` puts the formula into it. `dots.comp` beside it draws the dots of a script's own particles. [Building](building.md#compute-resources) says how to change them, and [the tests](../tests/README.md#gpu-comparisons) how to compare two builds.
