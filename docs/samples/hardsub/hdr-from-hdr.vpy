# HDR10 video in, HDR10 out: the script is drawn at the right brightness over HDR video, and lines with
# \hdr shine brighter than white. VapourSynth.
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
