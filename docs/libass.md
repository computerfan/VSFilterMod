# libass

> New in r5.3.1-vmod.

The DLL also holds [libass](https://github.com/libass/libass), the renderer that mpv and VLC use. It draws ordinary scripts faster, and as those players show them. It draws **none** of [this filter's tags](tags.md). It is off unless you choose it:

- **Aegisub:** the subtitles provider `CSRI/libass_textsub`. Good for seeing how a script looks to people without this filter.
- **AviSynth, VapourSynth:** `TextSubMod(..., renderer="libass")`.
- **DirectShow players:** set the DWORD `Libass` to 1 under `HKEY_CURRENT_USER\Software\Gabest\VSFilterMod\Text`, then open the video again. It holds for every script until you set it back to 0.

If the video has another size than the script, `\blur` looks different in libass: it counts in pixels of the video.
