# Burn a script into an SDR video. AviSynth+; open the video with the source plugin you have.
LoadPlugin("C:\tools\VSFilterMod.dll")

LWLibavVideoSource("C:\work\video.mkv")
ConvertToRGB32(matrix="Rec709")                    # the script's glass, bloom, rays and blend modes need to see the video
TextSubMod("C:\work\subs.ass", blend_video=true)
ConvertToYV12(matrix="Rec709")
