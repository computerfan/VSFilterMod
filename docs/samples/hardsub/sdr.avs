# Burn a script into an SDR video. AviSynth+; open the video with the source plugin you have.
LoadPlugin("C:\tools\VSFilterMod.dll")

video = LWLibavVideoSource("C:\work\video.mkv")      # YUV 4:2:0, 8 bits or more

# a copy in 8-bit RGB for the filter to draw on: glass, bloom, rays and blend modes need to see the video
rgb = video.ConvertBits(8).ConvertToRGB32(matrix="Rec709")
drawn = rgb.TextSubMod("C:\work\subs.ass", blend_video=true)

# back into the video, in 16 bits: where the script changed nothing, the video's own pixels; elsewhere the drawn
# ones, with what the copy had rounded off the video (at most 2 levels of 8 bits)
function ToYUV(clip c) { return c.ConvertToPlanarRGB().ConvertBits(16).ConvertToYUV420(matrix="Rec709") }
Expr(video.ConvertBits(16), ToYUV(drawn), ToYUV(rgb), "y z = x x z - -512 max 512 min y + ?")
ConvertBits(10, dither=0)                               # to encode in 8 bits: ConvertBits(8, dither=0)
