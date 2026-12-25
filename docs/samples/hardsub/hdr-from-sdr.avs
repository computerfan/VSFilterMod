# SDR video in, HDR10 out: the lines with \hdr shine brighter than white.
# AviSynth+ with the plugin avsresize (z_ConvertFormat).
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
