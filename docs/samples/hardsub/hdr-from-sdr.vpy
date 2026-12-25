# SDR video in, HDR10 out: the lines with \hdr shine brighter than white. VapourSynth.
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
