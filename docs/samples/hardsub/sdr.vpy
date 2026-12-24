# Burn a script into an SDR video. VapourSynth; open the video with the source plugin you have.
import vapoursynth as vs
core = vs.core
core.std.LoadPlugin(r"C:\tools\VSFilterMod.dll")

video = core.lsmas.LWLibavSource(r"C:\work\video.mkv")
rgb = core.resize.Bicubic(video, format=vs.RGB24, matrix_in_s="709")   # glass, bloom, rays and blend modes need to see the video
rgb = core.vsfm.TextSubMod(rgb, r"C:\work\subs.ass", blend_video=1)
core.resize.Bicubic(rgb, format=vs.YUV420P8, matrix_s="709").set_output()
