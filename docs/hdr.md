# HDR

> New in r5.3.1-vmod.

[`\hdr`](tags/light.md#brighter-than-white-hdr) makes a line shine brighter than white. Beside madVR in HDR it works by itself. For a render in [AviSynth or VapourSynth](avisynth-vapoursynth.md), draw the script twice and add the light up:

1. `S`: the script over the video, with `blend_video`, as for SDR.
2. `P`: the script over a black clip, with `blend_video` and `hdr=G`. `G` is the largest `\hdr` value of the script.
3. In linear light, with SDR white as 1, the picture is `S^2.4 + (G - 1) * P^2.4`. Put SDR white at 203 cd/m² and encode it as PQ.

Over HDR footage, a third pass with `hdr=-1` draws every line black where it covers. It tells how much of the footage's own light beyond white is still seen.
