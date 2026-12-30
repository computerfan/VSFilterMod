# Installing and using

Take `VSFilterMod.dll` from the [releases](https://github.com/computerfan/VSFilterMod/releases): `x64` for 64-bit programs, `x86` for 32-bit ones.

What is marked *(r5.3.1-vmod)* is not in r5.2.7b.

## Aegisub

1. Close Aegisub and copy `VSFilterMod.dll` into its `csri` folder.
2. In the options, under *Advanced → Video*, set the subtitles provider to `CSRI/vmoe-vsfiltermod_textsub`. Up to r5.2.7b it was `CSRI/vsfiltermod_textsub`, the name that other builds of VSFilterMod have too, so choose it once more after updating.

## MPC-BE and other DirectShow players

1. Put the DLL where it can stay, and run `regsvr32.exe VSFilterMod.dll` there as administrator.
2. In MPC-BE, under *Options → Subtitles*, set the subtitle renderer to *VSFilter/xy-VSFilter*.

**PotPlayer** *(r5.3.1-vmod)*: subtitles inside the file reach the filter with PotPlayer's own video decoder too, not only with another decoder.

**madVR** *(r5.3.1-vmod)*: nothing to set. When madVR draws the video, the filter leaves the video as it is and draws the subtitles beside madVR, in HDR too.

A film without a sound track gets its subtitles as well *(since r5.3.1-vmod.1)*. Up to r5.3.1-vmod such a film showed none in players that leave the choice of filters to Windows' DirectShow, as PotPlayer does. There the filter came in when the player went on from the picture to the next track of the file, usually the sound, and without one it never did. Now it is there from the picture on and waits for madVR. Until madVR has come, a player's list of filters calls it *VSFilterMod (madVR, not found yet)*. It reads no script before that, and where another renderer draws the video, it leaves the subtitles to the filter in the video.

A script can be too heavy to be drawn for every frame. The video then goes on at its full rate, and only the subtitles move in fewer steps *(since r5.3.1-vmod.1; before, the video waited for them)*:

- madVR keeps some frames ready ahead of the display. While it has enough of them, it waits for a slow drawing, so a short heavy moment costs nothing.
- When they run low, the video goes on without waiting. Each drawing is then made for the moment it will be ready, and stays until the next one is. So the subtitles keep time with the music, but move at, say, 15 steps a second instead of 60.
- [Tags of a script's own](made-tags.md) that repaint the video, such as hot air over a fire, let it through unchanged meanwhile. A tint or a shade stays ([why](made-tags.md#the-video-in-a-tag)).
- Glass shows the video as it was when its drawing began, a few frames earlier.
- On pause, and when stepping frame by frame, every frame gets its own exact drawing.

### DVD subtitles: only the forced ones

DVD subtitles are pictures. They come as a pair of files, `.idx` and `.sub`, or inside an MKV. Some of them can be marked as *forced*: those that everyone should see, as when a sign is shown or another language is spoken for a moment.

*Only show forced subtitles*, on the first page of the filter's settings, leaves out all others. It holds for a pair of files and for subtitles inside the video's file, and counts at once, while the video plays *(since r5.3.1-vmod.1)*. Up to r5.3.1-vmod the option changed nothing.

An `.idx` file can also ask for this itself, with the line `forced subs: ON`, and so can the track of an MKV *(since r5.3.1-vmod.1)*. That holds while the option is off. After the option was switched on and off again, all subtitles are shown.

The fix comes from Masaiki ([Masaiki/xy-VSFilter#82](https://github.com/Masaiki/xy-VSFilter/pull/82)). What other filters do with the option is on the page [Beside other renderers](other-filters.md#settings-in-a-player).

### A frame larger than the picture

On the page *General* of the filter's settings, *Picture Size* gives the player a larger frame than the video's, with the video in its middle:

| Setting | What it does |
|---|---|
| Vertical padding | adds black above and below, up to 16:9, 4:3, or 480 or 576 rows. *Crop* cuts the video instead |
| MOD32 fix | adds black at the sides, up to a width that 32 divides, for old renderers that need it: 1910 becomes 1920 |
| Resolution | doubles the video, so that subtitles are drawn finer. Off unless it is chosen |

A script is laid over all of the larger frame. With vertical padding, subtitles at the bottom stand on the black below the video, and letters grow with the height of the frame.

![A film of 640x272 with a subtitle, without padding and with vertical padding to 4:3. In r5.3.1-vmod the film stays 640x272 with the padding, and the subtitle only moves to the left. In r5.3.1-vmod.1 the frame is 640x480, the film stands in its middle, and the subtitle on the black below it](img/padding.png)

> *Changed in r5.3.1-vmod.1.* In r5.3.1-vmod the frame kept its size, and only the subtitles moved, as if it had grown. If you turned one of these settings on in an earlier version, it takes effect with this one. Turn it off if you don't want it.

Open the video again after a change. All of these settings are off at first, and most players don't need them: the player and its renderer fit the video to the screen.

The black covers all of the border, in every format of the video. This comes from Masaiki ([Masaiki/xy-VSFilter#82](https://github.com/Masaiki/xy-VSFilter/pull/82)).

## A script that is saved while it is open

You can leave the video open while you work on a script. The filter looks whether the file has changed, and reads it again: in players when *Auto-reload* is on in its settings, in AviSynth and VapourSynth always. Frames that an AviSynth or VapourSynth cache still holds keep the old lines until they are drawn anew.

While the file cannot be read, as when a program has written only half of it, the script that was read before stays. The next good save takes its place.

> *Changed in r5.3.1-vmod.1.* In players, a script that could not be read once was gone until the video was opened again. `TextSubMod` missed scripts that are saved under another name first and then renamed, as Aegisub does it. Both after Masaiki ([ff4b51ed](https://github.com/Masaiki/VSFilterMod/commit/ff4b51edb0c67b39c7e8cd75a53881bb8391a0b8), [172896bb](https://github.com/Masaiki/VSFilterMod/commit/172896bbe3fed34c271fff01be725b389f71c745)). `TextSubMod` now also finds a script again that was given without its folder.

## Caption files: SRT

An SRT file is a list of captions: a number, a line with two times, and the text.

```
1
00:00:01,000 --> 00:00:04,000
<font color="#000000">black</font> on white

2
00:00:05 --> 00:00:08
42
```

Programs write it in many ways, and the filter takes them all: times without milliseconds, captions without a number or without a blank line between them, a last line without its end. What starts a caption is the line with the times. Blank lines and numbers anywhere else are text, like the `42` above.

`<b>`, `<i>`, `<u>` and `<font>` with `color`, `size` and `face` work, and so do the tags of ASS. A `<font>` may stand inside another; `</font>` goes back to the outer one.

> *Changed in r5.3.1-vmod.1.* A file with times without milliseconds, or with a blank line and a number inside a caption, did not open at all. Black (`#000000`) was drawn white, in SRT and in SAMI, and `</font>` went back to the style instead of the outer `<font>`. After Masaiki ([Masaiki/xy-VSFilter#71](https://github.com/Masaiki/xy-VSFilter/pull/71)).

## The encoding of a script

A text file holds numbers, and its encoding says which letter each number is. Save scripts as UTF-8 or UTF-16: these are Unicode and have the letters of every language. Aegisub writes UTF-8 by itself.

Such a file may begin with a mark that says which of the two it is (a byte order mark, BOM). UTF-16 needs its mark. UTF-8 is known without one: when all of a file fits the rules of UTF-8, it is read as UTF-8. Text in another encoding hardly ever does so by chance, as UTF-8 allows only certain numbers behind one another. *(Since r5.3.1-vmod.1. Earlier builds show wrong letters where the mark is missing.)*

Older scripts are often in the code page of the computer they were made on: GBK for simplified Chinese, Big5 for traditional Chinese, Shift-JIS for Japanese, Windows-1251 for Russian. Such a file does not say which one it is, and each of them gives the same numbers other letters. The filter goes by the script itself:

| What | How it is read |
|---|---|
| the text of a line | by the `Encoding` of its style, the last number of a `Style:` line: 134 is GBK, 136 Big5, 128 Shift-JIS, 129 Korean, 204 Russian, 0 Western European, 1 the code page of this computer. `\fe<n>` changes it within a line |
| the font of a style | in the same way. With `Encoding` 0, 1 or 2: the code page of this computer |
| the names of styles and of embedded files | the code page of this computer, or the one that `charset` of [`TextSubMod`](#parameters) names |

> *Changed in r5.3.1-vmod.1.* r5.3.1-vmod and r5.2.7b show wrong letters for every such script, even where its styles name the right encoding: the line was turned into Unicode twice.

If the letters of an old script are still wrong, look at the `Encoding` of its styles: many have 0 there, whatever the text is in. Put in the right number, or open the script in a text editor in its own encoding and save it as UTF-8.

## Settings without a button

*(r5.3.1-vmod)* DWORD values under `HKEY_CURRENT_USER\Software\Gabest\VSFilterMod`, for DirectShow players:

| Value | Meaning |
|---|---|
| `General\RenderAhead` | how many frames are drawn at once. By default a quarter of the processor's threads, 2 to 8. The video then has to come as RGB32. 0: off. The video can then stay NV12, P010 or P016, with all its 10 or 16 bits and with what it says of its HDR mastering, but blend modes, glass, bloom and rays do not see it |
| `General\MadVR` | 0: do not draw beside madVR |
| `General\GPU` | *(r5.3.1-vmod.1)* 1: [the GPU](graphics-card.md) may draw particles, noise and glass. *Use the GPU where it is faster* on the page *Misc*. For Aegisub too, and in the 64-bit filter only |
| `General\GPUDevice` | *(r5.3.1-vmod.1)* a string, for every program that uses the filter: the name of the GPU to use, [when there is more than one](graphics-card.md#more-than-one-gpu). Empty: the filter chooses |
| `Text\Libass` | 1: [libass](#libass) draws the scripts |

## AviSynth and VapourSynth

### AviSynth

```
LoadPlugin("VSFilterMod.dll")
TextSubMod(clip, string file, int charset, float fps, string vfr, bool utf8,
           bool accurate, bool blend_video, float hdr, string renderer, bool gpu)
VobSub(clip, string file, bool utf8, bool accurate)
MaskSubMod(string file, int width, int height, float fps, int length,
           int charset, string vfr, bool utf8, bool accurate, string renderer)
```

`TextSubMod` takes RGB32, RGB24, YUY2, and planar YUV 4:2:0, 4:2:2 and 4:4:4 with 8, 10 or 16 bits. *(10 and 16 bits, 4:2:2 and 4:4:4: r5.3.1-vmod)*

`MaskSubMod` makes a clip of its own: the script on black, RGB32, with how much each pixel covers in the alpha channel, to lay over a video with `Layer` or `Overlay`. Its picture comes out upside down, as that of VSFilter's `MaskSub` does, so put `FlipVertical()` behind it:

```
MaskSubMod("song.ass", 1920, 1080, 23.976, 5000).FlipVertical()
```

### VapourSynth

```
core.vsfm.TextSubMod(clip clip, string file[, int charset, float fps, string vfr,
                     int accurate=0, int blend_video=0, float hdr=0, string renderer,
                     int gpu=0])
core.vsfm.VobSub(clip clip, string file[, int accurate=0])
```

It takes RGB24, and YUV 4:2:0, 4:2:2 and 4:4:4 with 8, 10 or 16 bits (`YUV420P8` to `YUV444P16`). *(4:2:2 and 4:4:4: r5.3.1-vmod)*

VapourSynth talks to its filters in one of two ways, API 3 and API 4. The filter knows both, under the same names, and VapourSynth takes the newer one that it knows. *(API 4: r5.3.1-vmod.1, by qwe7989199 ([#11](https://github.com/computerfan/VSFilterMod/pull/11)))*

### Parameters

| Parameter | Default | Meaning |
|---|---|---|
| `charset` | 1 | character set of scripts that are not Unicode, for what [no style names](#the-encoding-of-a-script) |
| `fps` | the clip's | frame rate for scripts timed in frames |
| `vfr` | – | a [timecode file](#timecode-files), for a variable frame rate |
| `utf8` | false | AviSynth: `file` is written in UTF-8, not in the system's code page |
| `accurate` | false | more exact colours at 10 and 16 bits, about twice as slow. In AviSynth: r5.3.1-vmod |
| `blend_video` | false | *(r5.3.1-vmod)* blend modes, glass, bloom and rays see the video. Needs an RGB clip (RGB32 in AviSynth) |
| `hdr` | 0 | *(r5.3.1-vmod)* draws one of the passes of an [HDR render](hdr.md#burning-into-a-video): 203 or more the light that colours have beyond white, where the number is the brightest light the script names, in cd/m², -1 what the lines hide |
| `renderer` | `"vsfiltermod"` | *(r5.3.1-vmod)* `"libass"`: [libass](#libass) draws the script. *(r5.3.1-vmod.1)* `"libass-vmod"`: [the letters of libass with this filter's tags](#libass-vmod). `MaskSubMod`: r5.3.1-vmod.1 |
| `gpu` | false | *(r5.3.1-vmod.1)* [the GPU](graphics-card.md) may draw particles, noise and glass, where it is faster. 64-bit only |

### Timecode files

AviSynth and VapourSynth number the frames of a clip, and reckon with one frame rate. In a video with a variable frame rate, as phones and screen recorders make it, the frames don't come evenly, so the subtitles would drift away from the sound. A timecode file says when each frame is shown. `mkvextract` writes one from a Matroska file:

```cmd
mkvextract video.mkv timestamps_v2 0:times.txt
```

```
TextSubMod("song.ass", vfr="times.txt")
```

There are two kinds. Version 2 has the time of every frame, in milliseconds:

```
# timestamp format v2
0
41.708
83.417
```

Version 1 has a frame rate for the whole clip, and others for some stretches of it (first frame, last frame, rate), in their order:

```
# timecode format v1
Assume 23.976
100,199,29.97
```

The first line may say `timecode` or `timestamp`, which mean the same. Blank lines, and what stands behind a `#`, are passed over. When the clip is longer than a file of version 2, it goes on with the length of the last frame.

> *Changed in r5.3.1-vmod.1.* A file that is not there, or that cannot be read, stops with an error message. Before, a missing file ended the program, and one with mistakes was passed over or gave wrong times. Files that begin with `# timestamp format`, or that have remarks in them, are read. After Masaiki ([Masaiki/xy-VSFilter#72](https://github.com/Masaiki/xy-VSFilter/pull/72)).

### The frame a line starts on

> *Changed in r5.3.1-vmod.1.*

A line is there from its start on, and gone on the frame of its end. For a clip with one frame rate, `TextSubMod` works out the time of each frame from its number and the clip's rate. Both are whole numbers, as 24000/1001, and the time is rounded to the nearest 1/10000 of a millisecond. A line that starts exactly on a frame is there with that frame.

Earlier builds kept the rate as a rounded number and cut the time off. Some of these frames came out a millisecond early, and the line was one frame late. Of 250 lines that start on a frame it happened to 32 at 25 frames per second, and to 178 at 24000/1001, where only one frame in 240 lies on a whole hundredth of a second. Aegisub asks for a frame by its time in seconds, and there the same happened to 32 of 400 lines. Aegisub's side of it was found by Masaiki ([206e4ea4](https://github.com/Masaiki/VSFilterMod/commit/206e4ea4cca1b6d39228b05232aa720c5dd49530)).

This touches effects made frame by frame, whose lines start and end on frames. Scripts whose lines start between two frames look as before.

### The colours on a YUV clip

A script writes its colours as red, green and blue. A YUV clip stores brightness and colour apart, and there is more than one rule for getting from one to the other, called the matrix: BT.601 for SD video, BT.709 for HD, BT.2020 for UHD. Drawn with another matrix than the video's, the colours come out a little off, most of all the reds and greens.

A script says which matrix its colours were chosen for in the line `YCbCr Matrix` of `[Script Info]`. Aegisub writes it from the video that was open.

| The script says | `TextSubMod` uses |
|---|---|
| `TV.601`, `TV.709`, `TV.2020` | that matrix, limited range (16 to 235) |
| `PC.601`, `PC.709`, `PC.2020` | that matrix, full range (0 to 255) |
| `None` | *(r5.3.1-vmod)* the clip's own: what its frames say in the properties `_Matrix` and `_ColorRange` (AviSynth+ 3.6, VapourSynth). Where they say nothing, the size decides: BT.2020 from 2160 lines or 3840 columns, BT.709 from 720 lines or 1280 columns, BT.601 below, in limited range |
| nothing | BT.601, limited range |

A script without the line gets BT.601 on any video because VSFilter always drew so, and old scripts were made looking at that picture. libass asks players to read the line the same way.

On an RGB clip none of this applies: the colours are drawn as written.

### Burning a script into a video

Burning in ("hardsub") draws the script into the frames of a video and encodes them again. Every player then shows the subtitles, also one without this filter. A script for AviSynth or VapourSynth opens the video and draws the subtitles on it, and a second program hands its frames to an encoder.

AviSynth, as `hardsub.avs`:

```avisynth
LoadPlugin("C:\tools\VSFilterMod.dll")

LWLibavVideoSource("C:\work\video.mkv")
TextSubMod("C:\work\subs.ass")
```

VapourSynth, as `hardsub.vpy`:

```python
import vapoursynth as vs
core = vs.core
core.std.LoadPlugin(r"C:\tools\VSFilterMod.dll")

video = core.lsmas.LWLibavSource(r"C:\work\video.mkv")
core.vsfm.TextSubMod(video, r"C:\work\subs.ass").set_output()
```

[Glass](tags.md#glass-glass), [bloom](tags.md#glow-bloom), [rays](tags.md#light-rays-rays) and the [blend modes](tags.md#more-blend-modes) work on the video under the line, so they have to see it. That needs `blend_video` and an RGB clip with 8 bits for each colour *(r5.3.1-vmod)*.

A video is not stored like that. It has one plane for how bright each pixel is and two smaller ones for its colour, often with 10 bits. To send all of it through 8-bit RGB and back costs quality in the whole picture, also where there is no subtitle: fine steps are rounded off, which shows as **banding**, stripes in a dark sky or a soft shadow; the colour planes are scaled up and down once more; and what is brighter than white is cut off. So the filter draws on a copy, and only what the script changed there goes into the video. AviSynth+:

```avisynth
video = LWLibavVideoSource("C:\work\video.mkv")      # YUV 4:2:0, 8 bits or more

# a copy in 8-bit RGB for the filter to draw on: glass, bloom, rays and blend modes need to see the video
rgb = video.ConvertBits(8).ConvertToRGB32(matrix="Rec709")
drawn = rgb.TextSubMod("C:\work\subs.ass", blend_video=true)

# back into the video, in 16 bits: where the script changed nothing, the video's own pixels; elsewhere the drawn
# ones, with what the copy had rounded off the video (at most 2 levels of 8 bits)
function ToYUV(clip c) { return c.ConvertToPlanarRGB().ConvertBits(16).ConvertToYUV420(matrix="Rec709") }
Expr(video.ConvertBits(16), ToYUV(drawn), ToYUV(rgb), "y z = x x z - -512 max 512 min y + ?")
ConvertBits(10, dither=0)                               # to encode in 8 bits: ConvertBits(8, dither=0)
```

VapourSynth:

```python
video = core.lsmas.LWLibavSource(r"C:\work\video.mkv")      # YUV 4:2:0, 8 bits or more

# a copy in 8-bit RGB for the filter to draw on: glass, bloom, rays and blend modes need to see the video
rgb = core.resize.Bicubic(video, format=vs.RGB24, matrix_in_s="709")
drawn = core.vsfm.TextSubMod(rgb, r"C:\work\subs.ass", blend_video=1)

# back into the video, in 16 bits: where the script changed nothing, the video's own pixels; elsewhere the drawn
# ones, with what the copy had rounded off the video (at most 2 levels of 8 bits)
def to_yuv(clip):
    return core.resize.Bicubic(clip, format=vs.YUV420P16, matrix_s="709", range_s="limited")

video16 = core.resize.Point(video, format=vs.YUV420P16)
out = core.std.Expr([video16, to_yuv(drawn), to_yuv(rgb)], "y z = x x z - -512 max 512 min y + ?")
core.resize.Point(out, format=vs.YUV420P10, dither_type="ordered").set_output()     # to encode in 8 bits: YUV420P8
```

- **The copy is turned back twice**, with the script (`drawn`) and without it (`rgb`). Where the two are the same, the script changed nothing, and the video's own pixel is taken.
- **Elsewhere the drawn pixel is taken**, and what the copy had rounded off the video is added to it. That stays within 2 levels of 8 bits, which are 512 in 16 bits, so that nothing of the video shows through a letter.
- **Dithering** (`dither=0`, `ordered`) turns what is left to round into a fine pattern in place of a step. Pixels the script did not touch have nothing to round and stay the same.
- **10 bits for the encoder** keep smooth places smooth, for an 8-bit video as well. HEVC with 10 bits plays on nearly all present devices, H.264 with 10 bits on computers but on few TVs and phones: for those, encode with x265, or in 8 bits.
- **The drawing itself has 8 bits.** Where the script's own soft glow or gradient shows bands, put [`\dither1`](tags.md#fine-noise-instead-of-steps-dither) on its line. For a script you cannot change, a debanding filter on the 16-bit picture, before the last line, helps.

A script without these effects is best drawn on the video itself, as in the first example: then nothing is converted. For a video of 10 or 16 bits, add `accurate=true` (`accurate=1` in VapourSynth).

Then encode, here with x264, and put the sound back with [MKVToolNix](https://mkvtoolnix.download/):

```cmd
avs2pipemod -y4mp hardsub.avs | x264 --demuxer y4m --output-depth 10 --crf 18 --preset slow -o video.mkv -
vspipe -c y4m hardsub.vpy - | x264 --demuxer y4m --output-depth 10 --crf 18 --preset slow -o video.mkv -
mkvmerge -o hardsub.mkv video.mkv --no-video C:\work\video.mkv
```

Use the first line or the second. For a script that gives 8 bits, leave `--output-depth 10` out; an x264 from before 2018 does not know it and has a program of its own for 10 bits. A VapourSynth older than R55 says `--y4m` for `-c y4m`.

- **The DLL has to match the program**: the 32-bit one for 32-bit AviSynth, the 64-bit one for 64-bit AviSynth and for VapourSynth.
- **The video is opened by a source plugin.** `LWLibavVideoSource` and `LWLibavSource` come with L-SMASH Works; FFMS2 (`FFVideoSource`, `core.ffms2.Source`) does as well.
- **The fonts of the script have to be installed**, or other fonts are drawn in their place.
- **Draw at the size the video will have.** Resize before `TextSubMod`, not after it, so that the letters stay sharp.
- **Do not cut the video before `TextSubMod`.** The script's times count from the first frame of the clip it is given.
- The same scripts are in [`samples/hardsub`](samples/hardsub).

To make lines shine brighter than white, or to burn a script into HDR video, see [HDR](hdr.md#burning-into-a-video).

#### When the memory runs out

> *Changed in r5.3.1-vmod.1.*

A script full of effects needs a good deal of memory for each frame. So do the source plugin, the encoder, and whatever else the computer is doing meanwhile. When Windows has no more to give, the filter cannot draw a letter, a glow or a whole line.

In AviSynth and VapourSynth it throws such a frame away and draws it again, for up to half a minute, with a longer pause before each try. That is often enough for another program to finish. If there is still no memory then, the render stops with an error that names the frame:

```text
TextSubMod: not enough memory to draw the subtitles of frame 5268
```

So no frame lacks text for this reason. What you see of the error is up to the program that reads the script. x264 shows it, closes a file that is too short, and does not report a failure; other programs may end without a word. If you start encodes from a batch file, compare the number of frames.

When it stops:

- Close other programs, and run one encode at a time.
- Use a 64-bit program. A 32-bit one gets 2 to 4 GB, however much the computer has.
- Encode the film in parts, for example with `Trim` after `TextSubMod`, and join them. Then only the part that stopped has to be made again.

A script that finds no memory while it is opened is refused with an error at once. Players and Aegisub do not stop: they show such a frame with what could be drawn, and draw the next one afresh.

r5.3.1-vmod and the versions before it leave out what they have no memory for and go on without a word. A letter lost in this way could stay away until its line ended. If a film you made with one of them lacks text in a few frames, render it again.

## libass

> New in r5.3.1-vmod.

The DLL also holds [libass](https://github.com/libass/libass), the renderer that mpv and VLC use. It draws ordinary scripts faster, and as those players show them. It draws **none** of [this filter's tags](tags.md). It is off unless you choose it:

- **Aegisub:** the subtitles provider `CSRI/libass_textsub`. Good for seeing how a script looks to people without this filter.
- **AviSynth, VapourSynth:** `TextSubMod(..., renderer="libass")`.
- **DirectShow players:** set the DWORD `Libass` to 1 under `HKEY_CURRENT_USER\Software\Gabest\VSFilterMod\Text`, then open the video again. It holds for every script until you set it back to 0.

What the two draw differently is on the page [Beside other renderers](other-filters.md).

## libass-vmod

> New in r5.3.1-vmod.1.

[libass-vmod](libass-vmod.md) is a third renderer in the DLL. libass, HarfBuzz and FreeType choose the fonts and shape the letters, in place of Windows, and this filter does the rest, so it draws [all of the tags](tags.md). Its page says what it is good for and [what looks different](libass-vmod.md#what-looks-different). It is off unless you choose it:

- **Aegisub:** the subtitles provider `CSRI/libass-vmod_textsub`.
- **AviSynth, VapourSynth:** `TextSubMod(..., renderer="libass-vmod")`, in AviSynth `MaskSubMod(..., renderer="libass-vmod")` too.
- **DirectShow players:** the DWORD `Libass` of the section above, set to 2, then open the video again.

By qwe7989199 ([#13](https://github.com/computerfan/VSFilterMod/pull/13)).

## HDR

> New in r5.3.1-vmod.

A colour can name its light, [`&HFFFFFF&@400` or `\hdr400`](tags.md#brighter-than-white-hdr), and shine brighter than white. Beside madVR, with HDR video, it works by itself. What HDR is, which values to use, and how to burn a script into HDR video with AviSynth or VapourSynth is on [its own page](hdr.md).
