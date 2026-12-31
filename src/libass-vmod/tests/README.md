# Tests of libass-vmod

These hold the renderer [libass-vmod](../../../docs/libass-vmod.md) against the filter's own: the plugin, [the library](../../../docs/libass-vmod-library.md) and [the web player](../../../docs/libass-vmod-web.md). They are run by hand; some also run with `ctest` after [a build of the library](../../../docs/libass-vmod-library.md#building) or [of the web player](../../../docs/libass-vmod-web.md#building). [The tests of the filter](../../../tests/README.md) are apart from them; one of those, `t_libass_vmod.py`, tries the renderer in every build.

**The words used here:**

| Word | Meaning |
|---|---|
| the reference | a `VSFilterMod.dll` built from the commit you compare with, drawing with its own renderer, whose letters come from Windows (GDI). `--upstream` names it, and `--mainline` a folder with two of it, one built without the GPU |
| the plugin | your `VSFilterMod.dll`, drawing with `libass-vmod` |
| the library | your `libass-vmod.dll`, through its C or CSRI interface |
| Wasm | your web player's `ass-vmod.wasm`, in Node or in a browser |

You need Python with NumPy; for the browser also Playwright and FFmpeg. The paths in the examples are those of Windows.

| You changed | Run |
|---|---|
| anything | [all in one go](#all-in-one-go) |
| what a tag draws | [several tags together](#several-tags-together), [mixed effects](#mixed-effects-and-particles), [the samples](#the-samples-of-the-docs) |
| when something is drawn | [timeline and seeking](#timeline-and-seeking) |
| how letters are made | [the survey of fonts](#the-survey-of-fonts) |
| to make it faster | [speed on Windows](#speed-on-windows), [speed in a browser](#speed-in-a-browser) |

## All in one go

Browser tests default to Playwright Firefox. Use a Playwright-managed browser. Repeated launches of desktop Chrome with fresh profiles on Windows can trigger failed account logons.

```sh
python src/libass-vmod/tests/interop.py build-native/libass-vmod.dll dist/web --all-tags
python src/libass-vmod/tests/private_fonts.py build-native/libass-vmod.dll --plugin "bin/x64/VSFilter/Release (MOD)/VSFilterMod.dll"
python src/libass-vmod/tests/first_use.py build-native/libass-vmod.dll --stack-kib 256
python -m playwright install firefox
python src/libass-vmod/tests/browser.py build-native/libass-vmod.dll dist/web --all-tags --offline dist/libass-vmod.html
python src/libass-vmod/tests/parity.py "bin/x64/VSFilter/Release (MOD)/VSFilterMod.dll" build-native/libass-vmod.dll --upstream path/to/original/VSFilterMod.dll --exact --web dist/web --report parity.json
```

Add `--vulkan` to `first_use.py` to check for the Vulkan loader after an eligible blur. On x64 with AVX2 and Vulkan FP64, run `python src/libass-vmod/tests/gpu_particles.py build-native/libass-vmod.dll` to compare particle pixels, bounds and device changes against the CPU path. `interop.py --vulkan` additionally requires Vulkan dispatch. For a WebGPU benchmark use Playwright Chromium Headless Shell (`python -m playwright install chromium --only-shell`), then add `--browser chromium --gpu --webgpu --benchmark timings.json` to the browser test. The GPU flags require actual dispatch.

`parity.py` tests one scene per active tag. It compares the two other renderers of the plugin with the reference, then tests the new plugin and standalone renderer. Use `--exact` to reject even one changed CSRI byte on a matching host. Without it, the libass-vmod comparisons allow small differences across toolchains and font revisions.

`--web` checks the Node/Wasm on-video output against the reference at 640 × 270 and 2200 ms. Add `--upstream` to `browser.py` to run the same check on the main thread and in the Worker. These checks read the Windows Arial and Times New Roman faces locally. They compare opaque RGBA frame hashes after normalizing the unused CSRI video byte. This is independent of `interop.py`, which uses a generated typeface to compare identical inputs across platforms. The tag scenes cover specific combinations of settings, text, times and fonts. Font substitution, synthetic styles, hinting and rotation may still produce different pixels on other scripts.

## Several tags together

The multi-tag test combines each tag with fourteen groups of effects, including small bold glyphs, per-character decoration, rotated mixed-script text and Chinese punctuation. Three groups omit the legacy Windows-1251 charset case because they replace its sample text with Chinese characters. The default timeline includes a backward seek and a repeated frame. Use removal controls to detect tags that lost their effect in the combination. The four entries of each frame's `delta` are the number of differing pixels, the number with an RGB difference, the peak RGB error and the peak fourth-byte error. Replay keeps the entire timeline of each failed case.

```sh
python src/libass-vmod/tests/combined_win64.py --mainline mainline --sdk build-native/libass-vmod.dll --controls --out mix.jsonl
python src/libass-vmod/tests/combined_win64.py --mainline mainline --sdk build-native/libass-vmod.dll --controls --replay mix.jsonl --out retry.jsonl
```

For randomized CSRI checks, use the four scene generators in `mixed.py`. Each script has seven samples, including seeks. The log identifies the generator, seed, script index, DLL hashes, input digest and timeline. Use `--replay` to verify a fix against all failed scripts.

```sh
python src/libass-vmod/tests/random_win64.py --mainline mainline --sdk build-native/libass-vmod.dll --seed 1517 --cases 512 --out random.jsonl
python src/libass-vmod/tests/random_win64.py --mainline mainline --sdk build-native/libass-vmod.dll --replay random.jsonl --out random-retry.jsonl --strict
```

## Mixed effects and particles

Inside a Git checkout, `tag_map.py` compares the tag table, preset dispatch and override parser with a commit you name and writes a source index. It also checks the fixed scene list. By default this requires identical preset source. `--preset-reciprocal` allows and reports the two explicit multiplications by `1.f / 255` in preset colour conversion. Any other source difference still fails. Run the other tests with the same DLLs, Web build and fonts as above, plus SimSun for mixed text.

```sh
python src/libass-vmod/tests/tag_map.py 490ea8cb6e817417f3bc624d6526b0d2aa94b366 --preset-reciprocal --output tag-map.md
python src/libass-vmod/tests/mixed.py build-native/libass-vmod.dll --upstream path/to/original/VSFilterMod.dll --web dist/web --controls --seed 613207 --cases 128 --current-formulas --vulkan --exact --report mixed.json
python src/libass-vmod/tests/mixed.py build-native/libass-vmod.dll --upstream path/to/original/VSFilterMod.dll --web dist/web --controls --cards --seed 132771 --cases 36 --current-formulas --vulkan --exact --report mixed-current.json
python src/libass-vmod/tests/browser.py build-native/libass-vmod.dll dist/web --upstream path/to/original/VSFilterMod.dll --mixed mixed-current.json
python src/libass-vmod/tests/particles.py build-native/libass-vmod.dll --plugin "bin/x64/VSFilter/Release (MOD)/VSFilterMod.dll" --upstream path/to/original/VSFilterMod.dll --web dist/web --report particles.json
```

The mixed test keeps the four modes of [`check_random.py`](../../../tests/README.md#two-builds-side-by-side), the gradient video and the seven timestamps for each script. Controls replace text and inline formatting with drawings. Add `--cards` for five projected masks per script index, one per lens model. They vary tilt, distance, distortion, motion and field of view. Its generator includes obsolete variable names. The optional `--current-formulas` run uses `w`, `h` and `body(x,y)` in both renderers and rejects any warning. Use `--first` with the same seed to reproduce a script.

The report separates full CSRI and visible GDI differences from system vs attached fonts, native vs Wasm with identical files, and CPU vs Vulkan. It records the first differing pixel in each comparison. The default rejects any C vs Wasm pixel difference. `--survey` reports those differences and still checks warnings, background reads, repeated timestamps and GPU results. `--exact` also requires the GDI and font comparisons to match. Browser replay verifies the input hashes and compares with Node using the same Wasm. The particle test checks 127, 128, 511 and 512 drawings with and without motion blur at 1920 × 1080.

The Windows and Wasm lens calculations use the same rounding order at projection boundaries and preserve coverage truncation. With `--cards --controls --current-formulas`, the 36-case test above matched all 3,276 samples against the reference with the test fonts. See the [diagnostic guide in Chinese](../../../docs/libass-vmod-diagnostics.zh-CN.md) for additional seeds and source locations.

### Pens and edges against another build

`pen_widths.py` draws wide borders with two different widths with the plugin's own renderer and with the library, and compares them pixel by pixel. Both have to come from the same commit.

~~~powershell
python src/libass-vmod/tests/pen_widths.py "bin/x64/VSFilter/Release (MOD)/VSFilterMod.dll" build-native/libass-vmod.dll
~~~

`web-coverage.mjs` checks blurred edges that WebGPU works out against those of Wasm. Copy it next to the modules of `dist/web`, serve the folder, and call `verifyCoverage()` in a browser with WebGPU.

`web-frames.mjs` draws nine scenes with the CPU, with [single steps on the GPU and as whole frames](../../../docs/libass-vmod-web.md#whole-frames), and compares them. It also checks bitmaps, the three kinds of canvas, the choice between CPU and GPU, and a device that gets lost. `browser.py --webgpu` runs it for the player on one thread.

### Vulkan region output on Windows x64

Use the same fonts and the same machine for both libraries. The second
library supplies CPU reference pixels. These checks need Python, NumPy
and an AVX2 host. The particle cases use Arial and a Vulkan FP64 device.

~~~powershell
python src/libass-vmod/tests/gpu_regions.py build-native/libass-vmod.dll --reference baseline/libass-vmod.dll
python src/libass-vmod/tests/gpu_edge_regions.py build-native/libass-vmod.dll --reference baseline/libass-vmod.dll
~~~

The first test checks all four region formats, caller writes to a
returned view, device changes, script replacement, mixed layers and seeks.
The second varies pass parity, outline pitch, clipping and tile boundaries.
For the unpacked edge path, set LIBASS_VMOD_PACKED_EDGES=0 in a fresh
process. Both tests accept --mode 1 for Auto and --mode 0 for CPU only.
Forced mode is the default and requires actual GPU passes.

## Timeline and seeking

Use `timeline.py` to render each tag on one open track at 19 positions. Each sequence covers start and end boundaries, fractional frame times, repeated positions and a backwards seek. The filter rounds seconds to the nearest 100 ns tick. The test uses those same timestamps in the millisecond Web API. The API continues to accept fractional milliseconds. The optional `--font-report` identifies exact pairs of matching reference and candidate images from a typography survey. It never removes a difference from the counts.

```sh
python src/libass-vmod/tests/timeline.py build-native/libass-vmod.dll --plugin "bin/x64/VSFilter/Release (MOD)/VSFilterMod.dll" --upstream path/to/original/VSFilterMod.dll --web dist/web --report timeline.json
python src/libass-vmod/tests/browser.py build-native/libass-vmod.dll dist/web --upstream path/to/original/VSFilterMod.dll --timeline timeline.json
```

The timeline check requires identical plugin and standalone libass-vmod CSRI output and verifies Wasm against the standalone visible pixels. Add `--exact` to `timeline.py` to also reject any difference against the reference. The browser replay checks the same DLLs, local fonts, scripts and timestamps before comparing main thread and Worker output with the recorded RGBA hashes.

## The samples of the docs

Use `samples.py` to load the ASS files in `docs/samples` unmodified, including the motion example, scripted particle simulations, custom formulas, glass, lights and depth of field. It normalizes UTF-8 file framing and line endings across checkouts. Each script stays open for ten 512 × 288 samples covering its event span, including two backwards replays. The report records script and font hashes, CSRI differences against GDI and the system vs attached-font differences separately. It checks both libass-vmod CSRI adapters and the visible RGBA results of the C and Wasm APIs. `--vulkan` also checks CPU vs GPU. Browser replay requires the same DLLs and fonts.

```sh
python src/libass-vmod/tests/samples.py build-native/libass-vmod.dll --plugin "bin/x64/VSFilter/Release (MOD)/VSFilterMod.dll" --upstream path/to/original/VSFilterMod.dll --web dist/web --controls --vulkan --report samples.json
python src/libass-vmod/tests/browser.py build-native/libass-vmod.dll dist/web --upstream path/to/original/VSFilterMod.dll --samples samples.json
```

With `--controls`, two additional scripts replace the text of `sand.ass` and `splash.ass` with the same vector path, retaining both scripts' original timing and particle code. This isolates the simulations from glyph outlines. The controls must match GDI exactly. `--exact` also requires the original, text-based samples to match GDI. With commit `490ea8c` as the reference, on 2026-12-29, all 110 original samples and 20 vector controls matched. The timeline run also matched 2,546 of 2,546 CSRI frames, including 421 blanks. A small change to glyph coverage can change particle positions over an entire frame.

## The survey of fonts

Run the following commands on Windows with the DLLs above. The default set has 630 frames. Adding the scripts and PostScript groups brings it to 924 frames across 65 families, including three generated test families.

```sh
python src/libass-vmod/tests/typography.py build-native/libass-vmod.dll --plugin "bin/x64/VSFilter/Release (MOD)/VSFilterMod.dll" --upstream path/to/original/VSFilterMod.dll --web dist/web --strict-files --audit-fonts --group generated --group latin --group cjk --group additional --group variable --group holdout --group holdout-variable --group scripts --group postscript --report fonts.json
python src/libass-vmod/tests/gallery.py build-native/libass-vmod.dll --upstream path/to/original/VSFilterMod.dll --web dist/web --report fonts.json --tags parity.json --output comparison.html
```

`--audit-fonts` probes GDI with the sample's font request and records the primary face, font file SHA-256, name table hash and base weight. It keeps the original ASS and runs a second C and Wasm comparison with just the selected file and its family as the default. The audit does not establish per-character fallback, exact collection face selection or variable axis positions. The offline viewer checks hashes, re-renders the frames and shows system CSRI, specified-file Wasm and, for audited runs, GDI-file Wasm beside the reference. It embeds no fonts. The separate `--tags` input is optional.

`changed` counts pixels with any CSRI byte that differs from the reference. `percent` sums the maximum absolute channel differences at each pixel and normalizes by reference ink relative to the background. It can exceed 100%. `webMatchesAttached` compares opaque RGBA with identical file inputs. `webMatchesNative` compares Wasm with system-selected CSRI faces. `--strict-files` requires identical C and Wasm results, including the optional replay. `--strict-web` additionally requires the specified-file Wasm output to match system CSRI. A failed render is always an error. Missing files are reported and skipped, so check the frame counts.

In the survey of 2026-12-29 the reference was commit `490ea8c`. The library and the plugin both gave all 924 frames of the filter's own renderer, byte for byte. Native C and Node/Wasm matched on all 924 frames with identical files.

**Known font selection difference.** System CSRI and specified-file Wasm matched on 912/924 frames. The other twelve requested `Segoe UI Variable`. Windows took SimSun for that name on this PC, while the file test passed `SegUIVar.ttf` explicitly. With no attachments or configured default, the Windows renderer now uses the GDI substitute if GDI has no font of that name, also where DirectWrite knows a family by it. Web applications supply their own files. The original file test still fails `--strict-web` here. Replaying the GDI-selected files matched both system CSRI and GDI on 924/924 frames.

The two holdout groups matched GDI on 204/204 frames, the multilingual scripts on 240/240 and the PostScript group on 54/54. These groups have been used for debugging. The final group covers static CFF1 outlines, including generated stem hints. Outlines with changing hint masks or unsupported transforms can still use unhinted rendering. The scores describe the fixed tests only.

These numbers are from one PC, with fonts of its own. On another PC the same survey can come out otherwise: most `.otf` fonts there had other edges in the two renderers, as [the page on libass-vmod](../../../docs/libass-vmod.md#what-looks-different) says.

## Speed on Windows

For the speed of each tag, build `VSFilterMod.dll` twice from the reference commit. Put the `/p:VSFMEnableGPU=false` build in `mainline/cpu-x64` and the default x64 build in `mainline/x64`. Run the CPU and automatic pairs in separate processes. The removal control is outside the timed section. Each CSRI call uses a freshly restored BGRx background. The summary checks all active tags against the requested time ratio using the median of the per-round means. It records pixel differences separately, including the warm-up frames.

```sh
python src/libass-vmod/tests/compare_win64.py --mainline mainline --sdk build-native/libass-vmod.dll --set tags --mode off --engines cpu sdk --positive --check-effect --rounds 7 --high-qos --out cpu.jsonl
python src/libass-vmod/tests/compare_win64.py --mainline mainline --sdk build-native/libass-vmod.dll --set tags --mode auto --engines auto sdk --positive --check-effect --rounds 7 --high-qos --out auto.jsonl
python src/libass-vmod/tests/summarize_win64.py cpu.jsonl auto.jsonl --output results --limit 1.10 --strict
```

The automatic run sets `VSFILTERMOD_GPU_BACKEND=auto` and `LIBASS_VMOD_GPU=auto` in the test process only. The filter normally starts with the GPU switched off. Check dispatch with a separate `--trace` run. Device selection alone does not guarantee that a frame used the GPU.

For a separate ray pass without bloom, use `--themes projection` with `combined_win64.py`. The 1080p timing matrix includes all fifteen groups and four short-line variants of `\q` that stay visible when their long lines leave the viewport. The summary checks all 2,011 cases for pixel differences. Cases where the reference draws nothing in the timed frames have no speed verdict.

```sh
python src/libass-vmod/tests/compare_win64.py --mainline mainline --sdk build-native/libass-vmod.dll --set tags --positive --combinations --mode off --engines cpu sdk --warmup 4 --frames 10 --rounds 3 --high-qos --out mix-cpu.jsonl
python src/libass-vmod/tests/compare_win64.py --mainline mainline --sdk build-native/libass-vmod.dll --set tags --positive --combinations --mode auto --engines auto sdk --warmup 4 --frames 10 --rounds 3 --high-qos --out mix-auto.jsonl
python src/libass-vmod/tests/summarize_win64.py mix-cpu.jsonl mix-auto.jsonl --combinations --output mix-results --limit 1.10 --strict
```

## Speed in a browser

For the browser comparison, install JASSUB 2.5.40, esbuild and Python Playwright with Chromium Headless Shell. `compare_web.py` alternates requests on the same timeline and verifies visible ink and overlap. The timing covers Worker communication and canvas submission. Use `--profile` separately for internal timing. `--isolated` serves the test page with cross-origin isolation, `--offscreen` transfers the vmod canvas, and `--accelerated` adds the WebGL 2 presentation check. Use `--presentation 2d|webgl2|webgpu` to transfer the canvas and require a specific backend. The `--gpu` flag controls effects separately. The scenes use common ASS features. Vmod extensions need separate tests.

```sh
python src/libass-vmod/tests/compare_web.py build-parallel --jassub node_modules/jassub --font /path/to/arial.ttf --width 1920 --isolated --offscreen --accelerated --rounds 7 --frames 84 --report browser-en.json
python src/libass-vmod/tests/compare_web.py build-parallel --jassub node_modules/jassub --language zh --font /path/to/simhei.ttf --width 1920 --isolated --offscreen --accelerated --rounds 7 --frames 84 --report browser-zh.json
```

The Worker benchmark excludes presentation and uses a generated font. For playback timing, pass the offline page, subtitle and actual font or image files to `preview.py`. The test checks every 30 fps timestamp, including the last frame, and records canvas submission times, Worker round trips, particle steps and actual GPU passes. Its `fps` measures submissions over the interval between the first and last canvas writes. Inspect the selected backend and pass count for each run. Run with other benchmarks stopped.

```sh
python src/libass-vmod/tests/preview.py bin/libass-vmod-web/libass-vmod.html docs/samples/sand.ass C:/Windows/Fonts/georgiab.ttf --modes auto webgpu auto --report playback.json
```

## Where a difference comes from

First find out which kind it is. When a line or a whole layer is missing or in another place, when a jump back changes the picture, or when the GPU changes a pixel, something is wrong. A few pixels along the edge of a letter come from its outline.

1. **The input.** Fix the video frame, its format, the script, the attached fonts, the time and the frame rate.
2. **The font.** Look at which file each letter really came from. The name in the script does not tell. Then draw the same scene with a drawing (`\p1`) in place of the words: when the difference is gone, it is in the letters.
3. **One tag at a time.** Take tags out until the difference goes. The tests above write down the first pixel that differs.
4. **The GPU.** Switch it off and compare again.

The table with the places in the source for every step is on [a page in Chinese](../../../docs/libass-vmod-diagnostics.zh-CN.md), with the results of the longer runs.
