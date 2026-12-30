# HDR

> New in r5.3.1-vmod.

A colour in a script can say how bright it is, [`&HFFFFFF&@400`](tags.md#brighter-than-white-hdr), and so shine brighter than white: a spark, a neon sign or a flash can be as bright against the letters as a lamp is against a sheet of paper. That is only possible in HDR video. This page starts from nothing: what HDR is, where subtitles belong in it, what the film and television trade does, and then how to see it in a player and how to burn a script into an HDR video with AviSynth or VapourSynth.

- [What HDR is](#what-hdr-is)
- [Subtitles in HDR video](#subtitles-in-hdr-video)
- [How the industry does it](#how-the-industry-does-it)
- [Brightness in a script](#brightness-in-a-script)
- [In a player](#in-a-player)
- [Burning into a video](#burning-into-a-video)
- [When it looks wrong](#when-it-looks-wrong)
- [Words](#words)

## What HDR is

### Light has a number

How bright a spot of a screen is, is counted in **cd/m²** (candela per square metre; many say "nits", which is the same). Some marks:

| | cd/m² |
|---|---|
| a white page on a monitor in an office | 100 to 300 |
| the brightest a good HDR television can show | 600 to 2000 |
| a white wall in the sun | 10 000 and more |

The eye does not count light, it compares it. Twice the light is one clear step brighter, not "twice as bright", and it is the same step from 100 to 200 as from 1000 to 2000. That is why the scales below double.

### Ordinary video: numbers without a brightness

Ordinary video is called **SDR**, standard dynamic range. It stores every pixel as numbers from 0 to 255 (8 bits) for red, green and blue. 255 means "white: as bright as this screen goes", and nothing more. A grading room shows that white at 100 cd/m², a monitor at 250, a phone in the sun at 800; the file does not say. Nothing can be brighter than white, so the sun, a lamp and a white shirt are all 255.

The numbers are not light in equal steps. A pixel of 128 gives about a fifth of the light of 255, not half: the light is `(number / 255) ^ 2.4`. This curve is called **gamma**. It spends the numbers where the eye sees differences, in the dark.

Which red, green and blue are meant is fixed too: for HD video by the standard **BT.709**. ASS scripts are written in these terms: `&HFFFFFF&` is SDR white.

### HDR video: numbers that name a light

**HDR**, high dynamic range, changes what the numbers mean. In the most common kind, each number names an amount of light, whatever the screen: the curve **PQ** (perceptual quantizer, the standard SMPTE ST 2084) runs from 0 to 10 000 cd/m².

| PQ signal | Light |
|---|---|
| 0 % | 0 cd/m² |
| 25 % | 5 |
| 50 % | 92 |
| 58 % | **203**, where white is |
| 75 % | about 1000 |
| 90 % | about 3900 |
| 100 % | 10 000 |

Three more things come with it:

- **10 bits.** Numbers from 0 to 1023 instead of 255, since the steps would show as bands otherwise.
- **Wider colours.** The red, green and blue of **BT.2020**, which can say colours that BT.709 cannot.
- **Notes about the video** (metadata): which curve and colours it uses, and how bright it gets. A player needs them. Without them it takes the numbers for SDR, and the picture is grey and flat.

No screen shows 10 000 cd/m². A screen that cannot show what the video asks for squeezes the bright end together. This is **tone mapping**, and the notes about the video help it.

### Where white is

If every number names a light, which light is a white shirt, a page, a white subtitle? Not the top of the scale: that is for the sun. The broadcasters' guide for HDR production, ITU-R BT.2408, puts **white at 203 cd/m²**. Everything above is for highlights: lamps, fire, sparks, reflections on metal and water.

![A scale of light from 1 to 10 000 cd/m². SDR video covers it up to white at 203. HDR video goes on to 10 000. Marks above the scale: white at 203, and the values a script may name: @400, @800, @1600. Marks below: 100 is white in a room where SDR is graded, 1000 is what most HDR video is graded up to, 10 000 is the most the signal can say](img/hdr-scale.png)

So an HDR picture is mostly an SDR picture with room above it. That room is what a script can use.

### The names on the box

| Name | What it is |
|---|---|
| **HDR10** | PQ, 10 bits, BT.2020, and notes that hold for the whole video. Every HDR screen and player knows it; Ultra HD Blu-ray and streaming use it. **This is what the scripts on this page make.** |
| **HDR10+**, **Dolby Vision** | HDR10's picture, or one much like it, with notes for every scene, so that a screen can map tones scene by scene |
| **HLG** | hybrid log-gamma: another curve, made for broadcasting. Its numbers are relative, as in SDR, and it needs no notes about brightness |

## Subtitles in HDR video

Subtitles are SDR. A renderer that knows nothing of HDR writes the number for white into the picture. In PQ video that number does not mean "white", it means 10 000 cd/m²: the subtitles dazzle, brighter than anything else in the film, and a screen squeezes the whole picture to make room for them. The colours are off as well, since the numbers are taken for BT.2020 colours.

The right way is to treat the subtitle as what it is: an SDR picture whose white belongs at 203 cd/m². Its numbers are turned into light with the SDR curve, its colours are carried from BT.709 to BT.2020, and the light is written with the PQ curve. This filter does that beside [madVR](#in-a-player), and the [scripts below](#burning-into-a-video) do it for a render.

This filter then goes one step further than any SDR subtitle can: a colour may have light above white.

## How the industry does it

This is what film, television and streaming do with white, text and subtitles in HDR. The filter follows it.

**The standards.**

| Standard | What it fixes |
|---|---|
| [ITU-R BT.2100](https://www.itu.int/rec/R-REC-BT.2100) | HDR television: the two signals PQ and HLG, with BT.2020 colours and 10 or 12 bits |
| SMPTE ST 2084 | the PQ curve |
| SMPTE ST 2086, CTA-861.3 | the notes of HDR10: the screen the video was graded on, and its brightest pixel and brightest frame (MaxCLL, MaxFALL) |
| [ITU-R BT.2408](https://www.itu.int/pub/R-REP-BT.2408) | how to work in HDR: where white, faces and graphics belong |

**White and graphics.** BT.2408 names 203 cd/m² "HDR reference white": the light of a white card in the scene. That is 58 % of the PQ signal and 75 % of HLG. It gives "graphics white" the same level, so a caption, a logo or a score goes into the picture as bright as a white shirt in it, and does not fight the highlights. Before this guide many tools put SDR white at 100 cd/m², the white of an SDR grading room, and some still do; beside HDR pictures that looks dim.

**Grading.** HDR is graded on a reference monitor that reaches 1000 cd/m², some up to 4000. Faces, walls and skies stay around and below white, and only highlights go far above it, so the average light of a frame is not far from that of an SDR picture. The notes of an HDR10 video name that monitor, which is why the same few strings of numbers appear in most encoder command lines.

**Titles made for a show.** Netflix's guide for the makers of its shows sets no limit on how bright text may be, and gives [100 to 400 cd/m² as the common range](https://studiopartner.netflix.net/studio/branded-titles-and-graphics-requirements-and-best-practices) for text in an HDR show. White at 203 is in the middle of it, and `\hdr2` is its top.

**Subtitle formats.** Subtitles on discs and in streams are SDR pictures or SDR text, and the player decides how bright they are. TTML2, the format behind the subtitles of streaming services and broadcasters, lets the author say it: [`tts:luminanceGain`](https://www.w3.org/TR/ttml2/#style-attribute-luminanceGain) multiplies the light of a region, counted from 80 cd/m² for white. A gain of 2.5 puts white at 200 cd/m². `\hdr` is the same idea counted from 203: `\hdr2` is a gain of about 5.

**Players.** Where nothing is said, the player chooses. [libplacebo](https://code.videolan.org/videolan/libplacebo/-/commit/9d9164773), which draws the picture in mpv, takes SDR white as 203 cd/m² and names BT.2408 as the reason. Windows in HDR mode has a slider for how bright SDR content is, and games call the same setting "paper white". Players that write the top number instead are the ones whose users complain of blinding subtitles.

**What this means for a script.**

- Plain text stays at white, or goes to 400 cd/m² at most (`@400`).
- More than that is for what would be a highlight in the scene: a glow, a spark, a flash, a neon tube.
- Above about 1000 cd/m² (`@1000`) most screens can no longer show the difference.

## Brightness in a script

A script says how bright a colour is in cd/m², the unit of everything above. It can say so in two places: behind a colour, for that colour alone, and in `\hdr`, for the whole line.

### On a colour: `@`

`&HBBGGRR&@n` is the colour `&HBBGGRR&` with its white at `n` cd/m².

```
{\1c&HFFFFFF&@400}                                    white text at 400 cd/m²
{\1c&HFFFFFF&@300\3c&H60C0FF&@1000}                   text at 300, its orange border at 1000
{\1vc(&HFFFFFF&@203,&HFFFFFF&@203,&H60C0FF&@1200,&H60C0FF&@1200)}      a fill that grows brighter towards the bottom
{\2c&HFFFFFF&@203\1c&H60C0FF&@600\kf40}               karaoke: each syllable lights up as it is sung
{\1c&HFFFFFF&@203\t(0,150,\1c&HFFFFFF&@1000)\t(150,600,\1c&HFFFFFF&@203)}      a flash
```

It can stand behind the colour of `\c`, `\1c` (the fill), `\2c` (the fill before the karaoke wipe), `\3c` (the border) and `\4c` (the shadow), and behind each corner of [`\1vc` to `\4vc`](tags.md#gradients). So the parts of one line can differ, and so can the ends of a gradient.

| `n` | White gives | |
|---|---|---|
| nothing, or `@203` | 203 cd/m² | white, as ever |
| `@300`, `@400` | 300, 400 | brighter text: the most that text should have |
| `@600` to `@1000` | 600 to 1000 | a lamp, a spark, a neon sign |
| `@1200` | 1200 | about the most that many films use |
| `@1600` | 1600 | beyond what most screens show |

![Three pictures of the same lines. S, on an SDR screen: white letters with an orange border, a box that fades from white at the top to orange at the bottom, and the word karaoke half sung in orange. P, the HDR pass: the border is brighter than the letters inside it, the box grows from black to bright, and only the sung half of the word is there. The sum as a map of light: the letters are a little above white and their border far above, the box goes in bands from white at the top to the brightest at the bottom, and the sung half shines while the rest is at white.](img/hdr-colours.png)

The three lines of the picture: `\1c&HFFFFFF&@300\3c&H60C0FF&@1000` on the word, the gradient from `@203` to `@1200` on the box, and `\2c&HFFFFFF&@203\1c&H60C0FF&@600` with `\kf` on the karaoke. On an SDR screen (left) nothing of it shows.

- **`n` is the light of white.** `&H60C0FF&@1000` is orange beside a white of 1000 cd/m². It gives less than 1000 itself, as orange ink is darker than the paper.
- **A colour that names no light keeps the one it had.** In `{\1c&H60C0FF&@800}one {\1c&HFF8040&}two` the second word shines at 800 as well. Say `@203` to go back to white.

### For the whole line: `\hdr`

`\hdr<n>` gives all four colours of the line the light `n` at once: `\hdr800` is 800 cd/m². It is to `@` what `\alpha` is to `\1a`: one tag for the fill, the border and the shadow together.

Whichever comes later counts for the colours it names: `{\hdr400\3c&H60C0FF&@1000}` has everything at 400 and the border at 1000.

### What holds for both

- **A colour keeps its hue.** Red, green and blue grow alike: `&H60C0FF&@800` is the same orange, as bright as it is beside a white of 800 cd/m².
- **It holds for all that follows it in the line**, as a colour does, and for the glow of [`\bloom`](tags.md#glow-bloom) and the beams of [`\rays`](tags.md#light-rays-rays) that come from the piece.
- **It animates**, with the colour or alone: `{\hdr203\t(0,150,\hdr1000)\t(150,600,\hdr203)}` is a flash.
- **Below 203 counts as 203.** These tags only add light. For text darker than white, use a darker colour.
- **Where there is no HDR it changes nothing.** In SDR video and in Aegisub the line is drawn in its colours as if nothing stood behind them. Other renderers do the same: VSFilter and libass read a colour up to the `&` that ends it and pass over `@n`, and they pass over `\hdr800`. Both were tried. A script that names light is still a good SDR script.
- **A style cannot name a light.** The colours in a `Style:` line are plain; put the tag in the line.

**Which to use.** Film and television set one level for all the graphics of a programme (above), and for plain subtitles that is all it takes: one `\hdr` in the line, or none. The light of single colours is for effects: a border that glows around calm letters, a gradient that ends in a highlight, karaoke that lights up.

What a line does to the light of an HDR video under it depends on how it is drawn:

| Line | The video's own light beyond white |
|---|---|
| ordinary | is hidden as far as the line covers it. A black box over the sun is black; a half-transparent one dims the sun |
| `\blend(add)`, `\blend(scr)`, `\bloom`, `\rays` | stays, and the line's light comes on top |
| `\glass` | is seen through the glass, bent and tinted |
| [a tag of the script's own](made-tags.md#the-video-in-a-tag) that shows the video, as hot air over a fire | is moved, blurred and coloured with the rest of the video *(since r5.3.1-vmod.1; before, it was hidden, and a lamp behind the hot air was no brighter than white)* |

## In a player

The light a script names shows in a player when three things are true:

1. The video is HDR.
2. [madVR](install.md#mpc-be-and-other-directshow-players) draws it, in MPC-BE or another DirectShow player.
3. madVR sends HDR to the screen, and does not turn the video into SDR. That is so when its HDR setting passes HDR through to the display, when it is left to choose and Windows is in HDR mode, or when it maps the tones itself and its HDR output is switched on.

There is nothing to set in the filter. It takes the picture madVR has finished, finds how much light every pixel has, draws the script on the part up to white as on any SDR video, adds the light of the colours that are brighter than white, and gives back only the pixels it changed. White is at 203 cd/m². Under a line that lets the video through, the video's light is kept up to about twelve times white (2400 cd/m²).

With SDR video, or when madVR turns HDR video into SDR for an SDR screen, the script is drawn as always and the light it names does nothing.

## Burning into a video

Burning in ("hardsub") draws the script into the frames and encodes them again. The page on installing shows it [for SDR](install.md#burning-a-script-into-a-video). For HDR the filter still draws on 8-bit SDR pictures, so the script is drawn more than once, and a few lines of AviSynth or VapourSynth turn the pictures into light and add them up.

**What you need:**

- **VapourSynth**, or **AviSynth+** with the plugin *avsresize*. Both do the colour work with the same library (zimg): in VapourSynth it is `core.resize`, in AviSynth+ `z_ConvertFormat`.
- A source plugin to open the video. The scripts use L-SMASH Works (`LWLibavSource`, `LWLibavVideoSource`); FFMS2 does as well.
- `VSFilterMod.dll`: the 64-bit one for VapourSynth and 64-bit AviSynth+, the 32-bit one for 32-bit AviSynth+.
- **x265** to encode.
- The fonts of the script, installed.

The scripts are also in [`samples/hardsub`](samples/hardsub).

### From SDR video to HDR

The usual case: an ordinary video, and a script whose effects should shine. The script is drawn twice.

1. **`S`**, the ordinary picture: the script over the video.
2. **`P`**, the HDR pass: the script over black, with `hdr=` the brightest light the script names, in cd/m²: `hdr=1218` for a script that goes up to `@1218`. It holds only the light that colours have above white, and its white is that peak.
3. Both become light, and are added. In cd/m² that is `203 × S + (peak − 203) × P`: all of `S` up to white, and `P` for the room between white and the peak. The scripts below count in whites, with white as 1.0: `S + (peak / 203 − 1) × P`. Where nothing is brighter than white, `P` is black and the picture is `S`.
4. The light is written as HDR10, with white at 203 cd/m².

HDR shows every step of a dark picture more clearly than SDR does, so the video must not lose any on the way. The filter draws on a copy with 8 bits for each colour (`rgb`). Into the result goes the video as it was (`exact`), plus what the script changed on the copy.

![Three pictures. S: white words over an evening landscape, all equally white. P: on black, only the words with \hdr600 and @1200, the first dim, the second bright with a glow. The sum as a map of light: the plain word is grey, at white; \hdr600 is orange, above 406 cd/m²; @1200 and its glow are yellow, above 812](img/hdr-passes.png)

VapourSynth:

```python
import vapoursynth as vs
core = vs.core
core.std.LoadPlugin(r"C:\tools\VSFilterMod.dll")

SUBS = r"C:\work\subs.ass"
PEAK = 1218                             # the brightest light the script names, cd/m²

video = core.lsmas.LWLibavSource(r"C:\work\video.mkv")
exact = core.resize.Bicubic(video, format=vs.RGBS, matrix_in_s="709")
rgb = core.resize.Point(exact, format=vs.RGB24)                                   # a copy in 8 bits for the filter to draw on

S = core.vsfm.TextSubMod(rgb, SUBS, blend_video=1)                                # the ordinary picture
P = core.vsfm.TextSubMod(core.std.BlankClip(rgb), SUBS, blend_video=1, hdr=PEAK)  # the lines' light beyond white

def linear(clip):                       # from the numbers of SDR to light: 1.0 is white
    return core.resize.Bicubic(clip, format=vs.RGBS, transfer_in_s="709", transfer_s="linear")

# the video in full, and what the script changed on the copy
changed = [core.resize.Point(clip, format=vs.RGBS) for clip in (S, rgb)]
picture = core.std.Expr([exact] + changed, "x 0 max 1 min y + z -")
light = core.std.Expr([linear(picture), linear(P)], "x y {} * +".format(PEAK / 203 - 1))

# light to HDR10: white at 203 cd/m2, BT.2020 colours, the PQ curve, 10 bits
out = core.resize.Bicubic(light, format=vs.YUV420P10, matrix_s="2020ncl", range_s="limited",
                          transfer_in_s="linear", transfer_s="st2084",
                          primaries_in_s="709", primaries_s="2020",
                          nominal_luminance=203, dither_type="error_diffusion")
out.set_output()
```

AviSynth+:

```avisynth
LoadPlugin("C:\tools\VSFilterMod.dll")

subs = "C:\work\subs.ass"
PEAK = 1218                             # the brightest light the script names, cd/m2

video = LWLibavVideoSource("C:\work\video.mkv")
exact = video.z_ConvertFormat(pixel_type="RGBPS", colorspace_op="709:709:709:limited=>rgb:709:709:full")
rgb = exact.ConvertBits(8).ConvertToRGB32()                       # a copy in 8 bits for the filter to draw on

S = rgb.TextSubMod(subs, blend_video=true)                        # the ordinary picture
P = rgb.BlankClip().TextSubMod(subs, blend_video=true, hdr=PEAK)  # the lines' light beyond white

function Float(clip c) { return c.ConvertToPlanarRGB().ConvertBits(32) }
function Linear(clip c)                 # from the numbers of SDR to light: 1.0 is white
{
    return c.z_ConvertFormat(colorspace_op="rgb:709:709:full=>rgb:linear:709:full")
}

# the video in full, and what the script changed on the copy
picture = Expr(exact, Float(S), Float(rgb), "x 0 max 1 min y + z -")
Expr(Linear(picture), Linear(Float(P)), "x y " + String(PEAK / 203.0 - 1) + " * +")

# light to HDR10: white at 203 cd/m2, BT.2020 colours, the PQ curve, 10 bits
z_ConvertFormat(pixel_type="YUV420P10", nominal_luminance=203, dither_type="error_diffusion", \
                colorspace_op="rgb:linear:709:full=>2020ncl:st2084:2020:limited")
```

What the lines say:

| In the script | Meaning |
|---|---|
| `blend_video` | the filter draws onto the picture it is given, so that glass, bloom, rays and blend modes see it. It needs RGB |
| `hdr=PEAK` | draw the HDR pass, for a script whose brightest light is `PEAK` cd/m². A colour at `n` cd/m² gives `(n − 203) / (PEAK − 203)` of its light; a colour at white is black and only hides what is behind it |
| `exact` and `rgb` | the video in RGB: with all its steps, and the copy with 8 bits that the filter draws on |
| `"x 0 max 1 min y + z -"` | `exact + S − rgb`: the video, cut at black and white, and on it the script's changes. Where a line covers the video, this is the line; where there is none, the video |
| `709` to `linear` | the SDR curve taken off: numbers become light, with white as 1.0 |
| `"x y 5.0 * +"` | `picture + 5 × P`, for a peak of 1218: 1218 / 203 − 1 is 5 |
| `nominal_luminance=203` | 1.0 of light is 203 cd/m² |
| `709` to `2020` (primaries) | the same colours, said in the red, green and blue of HDR video |
| `st2084` | the PQ curve |
| `2020ncl`, `limited`, `YUV420P10` | how HDR10 stores a picture |
| `error_diffusion` | going to 10 bits, the rounding is scattered as fine noise, which hides bands |

Give `PEAK` the real largest value of the script. A larger one works, but the pass has only 8 bits for the light from white to the peak, so its steps get coarser. Light above the peak counts as the peak.

`hdr` takes cd/m², as `\hdr` and `@` do: 203 or more for this pass, `-1` for the pass of the next part, and 0, or nothing, for an ordinary picture. A value between 0 and 203 is refused with a message, since no peak is below white.

### Over HDR video

Here the video is already HDR10, and the filter cannot draw on it as it is. So the video is first turned into light, and from that two 8-bit pictures are made that the filter can draw on:

- **`low`**: the video's light up to white. It looks like an SDR version of the video.
- **`high`**: the light beyond white, up to the brightest the video has (`VIDEO_PEAK`, in cd/m²). It is black except where the video has highlights.

The script is drawn three times:

1. **`S`**: on `low`, as ever.
2. **`X`**: on `high`, with `hdr=-1`. In this pass every line is black where it covers: it gives no light, it only hides the highlights behind it, as much as it covers them.
3. **`P`**: on black, with `hdr=PEAK`, as above.

The result, counted in whites, is `S + (VIDEO_PEAK / 203 − 1) × X + (PEAK / 203 − 1) × P`, written as HDR10. Where the script changed nothing, the video's own pixels are kept, untouched.

![Six pictures. The video up to white: an evening landscape with a blown-out sun. Its light beyond white: only the sun and a few lamps. The video as a map of light: the sun is yellow in the middle, above 812 cd/m². Below: the script on the first picture, a dark half-transparent plate with the word "brighter" across the sun and plain white words; the same on the second picture with hdr=-1, where the plate dims the sun and the word is black; and the result as a map of light, where the sun is dimmer under the plate, the word is brighter than white and the plain words are at white](img/hdr-footage.png)

VapourSynth:

```python
import vapoursynth as vs
core = vs.core
core.std.LoadPlugin(r"C:\tools\VSFilterMod.dll")

SUBS = r"C:\work\subs.ass"
PEAK = 1218          # the brightest light the script names, cd/m²
VIDEO_PEAK = 4060    # the brightest light the video has, cd/m²

video = core.lsmas.LWLibavSource(r"C:\work\hdr-video.mkv")      # YUV 4:2:0, 10 bits, BT.2020, PQ

# the video as light: 1.0 is white (203 cd/m2), in the colours scripts are written in
light = core.resize.Bicubic(video, format=vs.RGBS, matrix_in_s="2020ncl",
                            transfer_in_s="st2084", transfer_s="linear",
                            primaries_in_s="2020", primaries_s="709", nominal_luminance=203)

# two 8-bit pictures the filter can draw on: the light up to white, and the light beyond it
def to8(clip):
    return core.resize.Point(clip, format=vs.RGB24, dither_type="error_diffusion")

low = to8(core.std.Expr(light, "x 0 max 1 min 0.416667 pow"))
high = to8(core.std.Expr(light, "x 1 - {} / 0 max 1 min 0.416667 pow".format(VIDEO_PEAK / 203 - 1)))

S = core.vsfm.TextSubMod(low, SUBS, blend_video=1)                                # the ordinary picture
X = core.vsfm.TextSubMod(high, SUBS, blend_video=1, hdr=-1)                       # the video's light beyond white, where lines leave it
P = core.vsfm.TextSubMod(core.std.BlankClip(low), SUBS, blend_video=1, hdr=PEAK)  # the lines' own light beyond white

def linear(clip):                       # from the numbers of SDR to light: 1.0 is white
    return core.resize.Bicubic(clip, format=vs.RGBS, transfer_in_s="709", transfer_s="linear")

total = core.std.Expr([linear(S), linear(X), linear(P)], "x y {} * + z {} * +".format(VIDEO_PEAK / 203 - 1, PEAK / 203 - 1))
new = core.resize.Bicubic(total, format=vs.YUV420P10, matrix_s="2020ncl", range_s="limited",
                          transfer_in_s="linear", transfer_s="st2084",
                          primaries_in_s="709", primaries_s="2020",
                          nominal_luminance=203, dither_type="error_diffusion")

# where the script changed nothing, keep the video exactly as it was
diff = core.std.Expr([S, low, X, high, P], "x y - abs z a - abs + b +")
luma = core.std.ShufflePlanes(video, 0, vs.GRAY)
mask = core.std.Expr([luma] + [core.std.ShufflePlanes(diff, p, vs.GRAY) for p in (0, 1, 2)], "y z + a + 0 > 1023 0 ?")
core.std.MaskedMerge(video, new, mask, first_plane=True).set_output()
```

AviSynth+:

```avisynth
LoadPlugin("C:\tools\VSFilterMod.dll")

subs = "C:\work\subs.ass"
PEAK = 1218          # the brightest light the script names, cd/m2
VIDEO_PEAK = 4060    # the brightest light the video has, cd/m2

video = LWLibavVideoSource("C:\work\hdr-video.mkv")      # YUV 4:2:0, 10 bits, BT.2020, PQ

# the video as light: 1.0 is white (203 cd/m2), in the colours scripts are written in
light = video.z_ConvertFormat(pixel_type="RGBPS", nominal_luminance=203, \
            colorspace_op="2020ncl:st2084:2020:limited=>rgb:linear:709:full")

# two 8-bit pictures the filter can draw on: the light up to white, and the light beyond it
function To8(clip c) { return c.z_ConvertFormat(pixel_type="RGBP8", dither_type="error_diffusion").ConvertToRGB32() }
low = light.Expr("x 0 max 1 min 0.416667 ^").To8()
high = light.Expr("x 1 - " + String(VIDEO_PEAK / 203.0 - 1) + " / 0 max 1 min 0.416667 ^").To8()

S = low.TextSubMod(subs, blend_video=true)                        # the ordinary picture
X = high.TextSubMod(subs, blend_video=true, hdr=-1)               # the video's light beyond white, where lines leave it
P = low.BlankClip().TextSubMod(subs, blend_video=true, hdr=PEAK)  # the lines' own light beyond white

function Linear(clip c)                 # from the numbers of SDR to light: 1.0 is white
{
    return c.ConvertToPlanarRGB().z_ConvertFormat(pixel_type="RGBPS", \
               colorspace_op="rgb:709:709:full=>rgb:linear:709:full")
}

Expr(Linear(S), Linear(X), Linear(P), "x y " + String(VIDEO_PEAK / 203.0 - 1) + " * + z " + String(PEAK / 203.0 - 1) + " * +")
z_ConvertFormat(pixel_type="YUV420P10", nominal_luminance=203, dither_type="error_diffusion", \
                colorspace_op="rgb:linear:709:full=>2020ncl:st2084:2020:limited")
new = last

# where the script changed nothing, keep the video exactly as it was
function Planes(clip c) { return c.ConvertToPlanarRGB() }
d = Expr(Planes(S), Planes(low), Planes(X), Planes(high), Planes(P), "x y - abs z a - abs + b +")
m = Expr(d.ExtractR(), d.ExtractG(), d.ExtractB(), "x y + z + 0 > 1023 0 ?", format="Y10")
mc = m.BilinearResize(m.Width() / 2, m.Height() / 2)
CombinePlanes(Expr(m, new.ExtractY(), video.ExtractY(), "x 0 > y z ?"), \
              Expr(mc, new.ExtractU(), video.ExtractU(), "x 0 > y z ?"), \
              Expr(mc, new.ExtractV(), video.ExtractV(), "x 0 > y z ?"), \
              planes="YUV", source_planes="YYY", pixel_type="YUV420P10")
```

- **`VIDEO_PEAK`** is how bright the video gets, in cd/m². A media information tool shows it as the video's MaxCLL. 4060 does for video graded up to 4000 cd/m², 1015 for 1000. Too small a value cuts the highlights off where a line lets them through; a needlessly large one makes the steps of `high` coarser.
- **Only pixels under a line change.** There the picture passes through 8 bits and through BT.709 colours, so a highlight seen through a half-transparent line loses a little: colours that BT.709 cannot say become the nearest it can. `low` and `high` are dithered (`error_diffusion`), so that a smooth sky behind such a line gets fine noise and no bands. The rest of the frame is the video's own numbers.
- **A script that names no light** needs no `P`: leave it and its term out.
- **HLG video** is read with `transfer_in_s="std-b67"` (`std-b67` in `colorspace_op`) in place of `st2084`, and the last three lines, which put the video's own pixels back, are left out: the result is PQ, the video is not.
- **Dolby Vision and HDR10+** lose their notes for each scene in any new encode. What comes out is plain HDR10.

### Encoding

The script gives frames; x265 makes the video. The flags tell a player what the numbers mean. Without them it shows the picture grey and flat.

```cmd
vspipe -c y4m hdr.vpy - | x265 --y4m --input - --output video.hevc --preset slow --crf 16 ^
  --colorprim bt2020 --transfer smpte2084 --colormatrix bt2020nc --range limited ^
  --master-display "G(13250,34500)B(7500,3000)R(34000,16000)WP(15635,16450)L(10000000,1)" ^
  --max-cll "1218,203"
```

With AviSynth the first part is `avs2pipemod -y4mp hdr.avs`. A VapourSynth older than R55 says `--y4m` for `-c y4m`, and an old x265 says `smpte-st-2084` for `smpte2084`. The x265 must be able to write 10 bits; most builds can.

| Flag | Meaning |
|---|---|
| `--colorprim bt2020` | the colours are BT.2020's |
| `--transfer smpte2084` | the curve is PQ |
| `--colormatrix bt2020nc`, `--range limited` | how the colours are stored, as the scripts above write them |
| `--master-display` | the screen the video was graded on: its red, green, blue and white, and its brightest and darkest light. The string above is the usual one: P3 colours, 1000 cd/m². For HDR video, copy the source's |
| `--max-cll "A,B"` | `A`, MaxCLL: the brightest pixel of the whole video in cd/m². `B`, MaxFALL: the brightest frame, taken as the average of its pixels |

For `--max-cll`:

- **From SDR video:** `A` is the script's peak, the `PEAK` of the script above: 1218. `B` is about 203, the light of a frame that is all white, unless bright lines fill much of the picture.
- **Over HDR video:** take the source's two numbers, and raise `A` to the script's peak if that is more.

Then put the sound back, with [MKVToolNix](https://mkvtoolnix.download/) for one:

```cmd
mkvmerge -o hardsub.mkv video.hevc --no-video C:\work\video.mkv
```

### Checking without an HDR screen

A media information tool should now say of the file: HDR10, BT.2020, PQ, and the mastering display and light levels you gave.

To look at the light itself, turn the result back into SDR with white set at the script's peak in place of 203. Then the brightest colours of the script are white and plain white is a mid grey. In VapourSynth, after the script above:

```python
look = core.resize.Bicubic(out, format=vs.RGB24, matrix_in_s="2020ncl",
                           transfer_in_s="st2084", transfer_s="709",
                           primaries_in_s="2020", primaries_s="709", nominal_luminance=PEAK)
look.set_output()
```

With `nominal_luminance=203` instead, the picture is the SDR one again, and everything brighter than white is flat white.

## When it looks wrong

| What you see | Why | What to do |
|---|---|---|
| The whole picture is grey and flat | the player takes the HDR numbers for SDR | encode with the [flags](#encoding); play with a player and a screen that do HDR |
| Subtitles are blinding, far brighter than the film | they were drawn straight onto the HDR numbers | draw them [as above](#over-hdr-video); in a player, use [madVR](#in-a-player) |
| Colours with `@n` or `\hdr` look like the others | the output is SDR; or the `P` pass is missing; or the player does not send HDR to the screen | see the three conditions [in a player](#in-a-player); check the render [without an HDR screen](#checking-without-an-hdr-screen) |
| A soft glow shows steps or bands | the filter draws 8 bits, and HDR stretches their steps | put [`\dither1`](tags.md#fine-noise-instead-of-steps-dither) on the line; keep `PEAK` no larger than the script needs; keep `dither_type="error_diffusion"`; a debanding filter on the 16-bit picture before it goes to 10 bits helps most |
| The brightest lines all look alike | they are brighter than the screen can show, or than `PEAK` | use smaller values; give `PEAK` the largest of them |
| Subtitles look dim beside the film | white at 203 cd/m² is right, but this film is graded bright | give the text more light: `\hdr300` or `\hdr400` |
| Highlights behind a see-through line are cut off | `VIDEO_PEAK` is too small for this video | raise it |

## Words

| Word | Meaning |
|---|---|
| cd/m², nit | how bright a surface is. The two are the same |
| SDR | ordinary video: 8 bits, gamma, BT.709; white is as bright as the screen goes |
| HDR | video that can say light above white |
| gamma | the curve between the numbers of SDR and light: `light = number ^ 2.4` |
| PQ, ST 2084 | the curve of HDR10: every number is a light from 0 to 10 000 cd/m² |
| HLG | the other HDR curve, for broadcasting |
| BT.709, BT.2020 | which red, green and blue the numbers mean: for HD video, and for HDR video |
| linear light | light counted as light, not as numbers on a curve. Adding and mixing are only right there |
| white, SDR white, reference white | the light of a white sheet in the picture: 203 cd/m² in HDR |
| highlight | anything brighter than white: a lamp, the sun, a spark |
| tone mapping | what a screen does with light it cannot show: it squeezes the bright end |
| HDR10 | PQ + BT.2020 + 10 bits + notes about the video |
| mastering display, ST 2086 | the screen a video was graded on, named in its notes |
| MaxCLL, MaxFALL | the brightest pixel, and the brightest frame on average, of a video, in cd/m² |
| limited range | video stores black as 64 and white as 940 of 1023, not 0 and 1023 |
| dither | fine noise added when numbers are rounded, so that no bands show |
| pass | one drawing of the script |
