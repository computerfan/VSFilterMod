# Burn a script into an SDR video. VapourSynth; open the video with the source plugin you have.
import vapoursynth as vs
core = vs.core
core.std.LoadPlugin(r"C:\tools\VSFilterMod.dll")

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
