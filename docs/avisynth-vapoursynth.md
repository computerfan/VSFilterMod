# AviSynth and VapourSynth

What is marked *(r5.3.1-vmod)* is not in r5.2.7b.

## AviSynth

```
LoadPlugin("VSFilterMod.dll")
TextSubMod(clip, string file, int charset, float fps, string vfr, bool utf8,
           bool accurate, bool blend_video, float hdr, string renderer)
VobSub(clip, string file, bool utf8, bool accurate)
MaskSubMod(string file, int width, int height, float fps, int length,
           int charset, string vfr, bool utf8, bool accurate)
```

It takes RGB32, RGB24, YUY2 and YUV 4:2:0 with 8, 10 or 16 bits. *(10 and 16 bits: r5.3.1-vmod)*

## VapourSynth

```
core.vsfm.TextSubMod(clip clip, string file[, int charset, float fps, string vfr,
                     int accurate=0, int blend_video=0, float hdr=0, string renderer])
core.vsfm.VobSub(clip clip, string file[, int accurate=0])
```

It takes YUV420P8, YUV420P10, YUV420P16 and RGB24.

## Parameters

| Parameter | Default | Meaning |
|---|---|---|
| `charset` | 1 | character set of scripts that are not Unicode |
| `fps` | the clip's | frame rate for scripts timed in frames |
| `vfr` | – | a timecode file, for a variable frame rate |
| `utf8` | false | AviSynth: `file` is written in UTF-8, not in the system's code page |
| `accurate` | false | more exact colours at 10 and 16 bits, about twice as slow. In AviSynth: r5.3.1-vmod |
| `blend_video` | false | *(r5.3.1-vmod)* blend modes, glass, bloom and rays see the video. Needs an RGB clip (RGB32 in AviSynth) |
| `hdr` | 0 | *(r5.3.1-vmod)* draws a pass for [HDR](hdr.md) |
| `renderer` | `"vsfiltermod"` | *(r5.3.1-vmod)* `"libass"`: [libass](libass.md) draws the script |
