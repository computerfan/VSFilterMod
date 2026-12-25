# HDR10 video in, HDR10 out: the script is drawn at the right brightness over HDR video, and lines with
# \hdr shine brighter than white. AviSynth+ with the plugin avsresize (z_ConvertFormat).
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
