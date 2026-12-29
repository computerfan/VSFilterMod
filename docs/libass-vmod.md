# libass-vmod

> New in r5.3.1-vmod.1. By qwe7989199 ([#13](https://github.com/computerfan/VSFilterMod/pull/13)).

[中文快速上手](libass-vmod.zh-CN.md)

VSFilterMod asks Windows for its letters. libass-vmod is a renderer that uses libass, HarfBuzz and FreeType for them instead, and the VSFilterMod parser, timeline, rasterizer and effects for the picture. It takes the same [tags](tags.md), [script-defined effects](made-tags.md) and [packed lines](packed-lines.md). A browser, a native player and the Windows plugin can use the same script.

It comes in three forms:

- **In `VSFilterMod.dll`,** beside the filter's own renderer and ordinary libass. [Choose it](#windows-and-native-players) in Aegisub, AviSynth, VapourSynth or a player.
- **As a library for other programs,** with a C interface and CSRI, [built from the source](#building).
- **As a player for web pages,** in WebAssembly, [built from the source](#building) too.

The filter still draws with its own renderer, `vsfiltermod`, unless you choose another, and `libass` is ordinary libass as before. The filter's own renderer is what this one is held against. Drawings are the same in both, and so are many fonts. With others the edges of the letters differ a little, or a letter stands a pixel beside its place, even with the same font file. Compare both the font selection and the glyph outlines when checking differences.

One difference is large: vertical text in `.otf` fonts such as `@Noto Sans CJK SC` has its full size here, also without [`\vert1`](tags.md#vertical-text-vert). The filter's own renderer draws it as small as Windows makes it, so a script that makes up for that with a larger `\fs` comes out too large in libass-vmod.

## Web player

The [build](#building) makes a preview that works without a server, `libass-vmod.html`. It contains the demo, renderer, Worker and Wasm. The bundled sample draws paths and needs no installed fonts. Drag in subtitles, fonts, optional PNGs and a video together. The preview uses local files and browser video decoders. Edits are applied with Ctrl+Enter. Saving produces a download. Legacy encodings are read-only in the editor.

In the preview, click **使用系统字体** under **本地资源** or in the missing-font message to enable [Local Font Access](https://developer.mozilla.org/docs/Web/API/Window/queryLocalFonts). Only this click requests the font list. The [demo helper](../src/libass-vmod/web/demo/local-fonts.mjs) preloads faces referenced by dialogue styles, common overrides and SRT tags. Script attachments and manually supplied files are registered first. Each track can preload up to 32 local faces and 128 MiB. The page keeps the selection in memory, matches again on edits or track changes and redraws at the same time when a font is added. Click **停用系统字体** to unload the local faces. Browser permissions are managed in site settings. Use manual TTF, OTF or TTC files if the browser, origin or permissions block access, or the preview cannot identify the requested names in legacy encodings, packed events or complex effects.

To integrate the SDK, serve the whole `web/` directory at the same origin as the page. Use HTTPS or localhost for WebGPU. Serve `.mjs` as `text/javascript` and `.wasm` as `application/wasm`. For a quick local test run `python -m http.server 8000 --bind 127.0.0.1` from the unpacked SDK and open [the demo](http://127.0.0.1:8000/web/demo/).

Put a dedicated, transparent 2D canvas over the displayed video. Both must cover the same content rectangle, including any scaling. The following module uses the SDK's sample first. Replace the sample and supply fonts for text.

```html
<div style="position:relative">
  <video id="movie" src="./movie.mp4" controls style="width:100%;display:block"></video>
  <canvas id="subtitles" style="position:absolute;inset:0;width:100%;height:100%;pointer-events:none"></canvas>
</div>
<script type="module">
  import { createWorkerRenderer } from './web/worker.mjs';

  async function read(url) {
    const response = await fetch(url);
    if (!response.ok) throw new Error(url + ' HTTP ' + response.status);
    return response.arrayBuffer();
  }

  const subtitles = await createWorkerRenderer({
    script: await read('./web/demo/sample.ass'),
    // fonts: { 'MyFont.ttf': await read('./MyFont.ttf') },
    // defaultFont: 'My Font',   // family name inside the font
    // pictures: { 'tiles.png': await read('./tiles.png') },
    gpu: 'auto',
  });
  const stop = subtitles.attach(document.querySelector('#movie'),
    document.querySelector('#subtitles'), { onError: console.error });
  console.log(subtitles.info);
  window.addEventListener('pagehide', event => {
    if (!event.persisted) {
      stop();
      subtitles.destroy();
    }
  });
</script>
```

- Use one renderer per track. `attach` follows the media clock, seeks, pauses and resolution changes. A new attachment replaces the previous one. Its return value detaches that attachment. Call `destroy()` when the player is disposed.
- During playback, `attach` uses the video's frame presentation time (`mediaTime`) where available. Pausing or seeking samples `currentTime`. Both clocks round to the nearest 100 ns tick as in upstream CSRI. The player then applies `offsetMs` and passes the resulting render timestamp to `onFrame`. Direct calls to `render` still accept fractional milliseconds. Only one draw runs at a time and the most recent pending timestamp replaces earlier ones. A paused attachment redraws after successful track, font, picture and stream changes. Changes issued synchronously from `onFrame` do not trigger another paused draw.
- Overlays use only the video clock. Glass refraction and other effects that sample the picture require `{ onVideo: true }`. This returns the full composite and needs readable video. For cross-origin sources set `video.crossOrigin = 'anonymous'` **before** assigning `src` and serve the video with a suitable CORS header. Protected video may prohibit frame capture. `frame.readsVideo` also reports the need for a background when a script-defined fill or layer calls `video(x,y)` during an overlay render. In a custom player you can redraw that timestamp with `render` and the actual `background`.
- Pass subtitle files as bytes to preserve BOMs and legacy code pages. Strings and stream packets use UTF-8. The SDK itself never requests local font access. Supply TTF, OTF or TTC bytes with the families and characters in the script, or embed them in the script. Supply external PNGs under the names used in the tags.
- Keep all module paths together when bundling. The worker accepts `workerURL`, `wasmURL` or `wasmBinary`. A classic worker needs a self-contained bundle and `workerType: 'classic'`. A strict CSP must allow the worker, modules, Wasm compilation and the resources you load. The SDK does not require shared memory or cross-origin isolation.
- The [typed example](../src/libass-vmod/web/demo/player.mts) accepts local files. [Worker declarations](../src/libass-vmod/web/worker.d.mts) and [direct declarations](../src/libass-vmod/web/libass-vmod.d.mts) accompany the modules.

If the requested family is missing and the host did not specify a default, the first usable attached family becomes the default. A requested family that exists on the host can still resolve differently on another system. The renderer tries to keep each base and its marks in the same face. If the requested face lacks a cluster, it checks an attached `defaultFont` first, then other attachments in order, before system fallback. Script attachments precede externally added files. A collection is searched in face order. Use the internal family name, including a localized family name if needed. Calling `addFont` after loading the track invalidates cached text. An unsupported codepoint may still use the missing-glyph outline.

### Frames and streaming

After initialization the Worker methods return promises. `attach` and `destroy` are synchronous. The direct interface from `libass-vmod.mjs` works in the browser and Node. Its methods are synchronous after `await createRenderer(options)`. Direct frame data is a view into Wasm memory. Pass `{ copy: true }` to retain it across calls. Worker frames already belong to the caller.

```js
import { createRenderer } from './web/libass-vmod.mjs';

const renderer = await createRenderer({ script, fonts, pictures });
try {
  const rgba = renderer.render(2400, 1920, 1080, { copy: true });
  const patch = renderer.renderRegion(2440, 1920, 1080);
  console.log(rgba.bounds, patch.stride, patch.data.byteLength);
} finally {
  renderer.destroy();
}
```

Timestamps are in milliseconds. Pixels are straight RGBA unless `premultiplied` is set. `render` accepts an optional opaque, tightly packed RGBA `background`. `renderRegion` returns a packed transparent rectangle with exclusive right and bottom edges. Its width and height describe the full video. Erase the last bounds even if the new frame has zero bytes. `drawRegion` and the Worker’s default overlay attachment handle this for you. Pass `region: false` to a Worker attachment to receive full overlay frames.

For Matroska, pass the codec private header to `load` and UTF-8 ASS packets to `push(packet, startMs, endMs)`. An ASS packet has `ReadOrder,Layer,Style,Name,MarginL,MarginR,MarginV,Effect,Text`. Call `discard(throughMs)` to drop expired lines or `discard()` to flush the stream on seek. A failed `load` preserves the previous track. Host attachments persist until destruction. `info.track` contains the parsed script dimensions, retained event count and last segment end in milliseconds.

For a still image in the Worker, upload a snapshot once. The caller keeps the original array. Render again with `'cached'` while the image and dimensions stay the same.

```js
await subtitles.setBackground(rgba, width, height);
const frame = await subtitles.render(timeMs, width, height, { background: 'cached' });
await subtitles.setBackground(null);
```

Upload a new image when the dimensions change. For video, continue passing the current frame even if the decoder reuses its array. An opaque background goes through the full composite. A transparent `renderRegion` can reuse the last unchanged literal subtitle segment. Track edits and changes to fonts, video parameters or backend invalidate that result.

### Worker display and hosted parallel rendering

Deploy the modules and Wasm for each Worker together and invalidate cached copies on update. The Worker can initialize its graphics backend while loading Wasm. Keep the matching graphics modules in both directories for parallel and single-threaded playback.

A player with its own clock can transfer a fresh canvas before calling `getContext`. The Worker displays each result locally and returns metadata without a pixel buffer. With an uploaded still, use `{ background: 'cached' }` as the fourth argument to `present`. Otherwise the output is a transparent overlay.

```js
const surface = document.querySelector('canvas').transferControlToOffscreen();
await subtitles.setCanvas(surface, { accelerated: true });
const result = await subtitles.present(timeMs, width, height);
console.log(subtitles.presentation, result.bounds, result.activity);
```

`present` processes requests in order. Keep only the latest pending timestamp while a draw is in flight. `setCanvas(null)` releases the target. Transferring an HTML canvas is permanent, so use a new element for subsequent main-thread drawing. The default presentation is 2D. With `accelerated: true`, the Worker checks alpha round trips and bitmap transfer before selecting WebGL 2. `presentation` reports `'webgl2'` or `'2d'` independently of the compute backend. A device or upload failure falls back to 2D. Browser canvas readbacks can differ by one channel level on ties when converting from premultiplied colour. Compare renderer bytes directly for pixel tests.

The default SDK and offline demo work without shared memory. For a hosted page with the optional `web/parallel/` files, serve the page with `Cross-Origin-Opener-Policy` set to `same-origin` and `Cross-Origin-Embedder-Policy` set to `require-corp`. Make sure fonts, videos and other resources can load under these policies. After checking `crossOriginIsolated` and `SharedArrayBuffer`, pass `workerURL: new URL('./web/parallel/render-worker.mjs', import.meta.url)` to `createWorkerRenderer`. Use the matching Wasm in that directory. Retry with the ordinary Worker if startup fails. The hosted demo implements this with `?parallel=1`. Inspect `info.threaded` and `info.helpers` for the worker pool. The dynamic limit is half the hardware concurrency, rounded down and capped at the build limit.

### Acceleration

| Option | Browser behavior |
|---|---|
| `'off'` | CPU, the SDK default |
| `'auto'` | Choose eligible filters, WebGPU formula grids and dense moving drawings by cost. Workers prefer WebGPU, then WebGL 2. The direct API uses WebGL 2. This is the preview default. |
| `'on'` | Prefer WebGL 2 for supported jobs |
| `'webgpu'` | Worker only. Try WebGPU compute, then WebGL 2, then CPU |

WebGPU requires an available device, a secure context and WebAssembly JSPI. WebGL 2 in a Worker needs OffscreenCanvas. The preview can still run Wasm in a Worker without OffscreenCanvas and capture video on the main thread. On these browsers explicitly selecting WebGL 2 moves rendering to the main thread. Both paths accelerate eligible coverage passes for `\blur`, `\xblur`, `\yblur` and `\be`. The WebGPU edge filter stores two coverage samples per 32-bit word, padding the last sample of odd rows.

When `info.gpuFeatures` includes `'grid'`, WebGPU can run supported `sim` and `pass` formulas as well as single-sample shape and layer formulas. It can also blend a normal layer into the destination in the same dispatch. Text layout, unsupported expressions and complex compositing such as mattes and HDR remain on the CPU. The Worker batches simulation steps up to a checkpoint, keeps intermediate planes on the device and commits history only after a successful readback.

Auto mode considers the size of the affected area, the number of operations and how much data needs to cross the device boundary. A sparse particle layer can be faster on the CPU even with WebGPU selected. Short jobs run on the CPU while shaders compile. Long seeks and explicit WebGPU jobs wait for compilation. A seek may require stepping forward from a checkpoint.

Use `info.gpu`, `gpuFeatures`, `passes`, `fallbacks` and `gpuError` to see what ran. The `'particles'` feature supports dense moving vector drawings. A frame can include several filter and simulation passes. Selecting a mode resets the counters. Work intentionally kept on the CPU does not count as a failure. A failed dispatch is recomputed on the CPU. Call `setGPU` to try a new device.

The `points` stage in effects such as `sand.ass` and `splash.ass` runs on the CPU. After validation, the host WebAssembly engine can compile the metered point program directly. It has no imports, a private fixed-size memory of at most 16 MiB, and the same step and line budgets as the interpreter. WAMR handles programs the host cannot compile or instantiate. A trap stops the step. Seeking restores the saved memory and mutable globals before replaying steps.

Both render methods return `frame.activity` with the GPU pass count (`gpuPasses`) and completed point steps (`compiledSteps` and `interpretedSteps`) for this request. A seek can include many steps. Cached images can require none.

The demo reports the rate of presented frames. Without a video it advances one 30 fps frame at a time, slowing playback under load. Video playback continues to follow the media clock. The browser benchmark runs `smoke.ass`, `sand.ass` and `splash.ass` at 960 × 540 with the test font. Particle measurements start three seconds into the script. The first request includes the cost of seeking there. The warmed Worker median excludes this request and canvas presentation.

## Windows and native players

| Host | How to choose it |
|---|---|
| Aegisub, Windows plugin | `CSRI/libass-vmod_textsub` |
| AviSynth+ | `TextSubMod(clip, "song.ass", renderer="libass-vmod")` or `MaskSubMod(..., renderer="libass-vmod")` |
| VapourSynth | `core.vsfm.TextSubMod(clip, file="song.ass", renderer="libass-vmod")` |
| DirectShow | DWORD `Text\Libass` under `HKEY_CURRENT_USER\Software\Gabest\VSFilterMod`, 0 for the default, 1 for ordinary libass, 2 for libass-vmod. Reopen the player after changing it. |
| Standalone CSRI | `libass_vmod`, also found by `libass-vmod` and `libass-vmod_textsub`. CSRI uses **seconds**. |

Windows can associate the same missing Han glyph with different cell sizes on different installations. On the system-font path with code page 936, the shaper compares one fixed Han character in two fixed families once to distinguish direct association from the shell font's link policy. The Windows font mapper also resolves unavailable family names. Script text goes through HarfBuzz and FreeType for shaping and outlines. This policy check is disabled when the track supplies fonts or a default family. For a repeatable comparison, record the selected font files and use the same files on both hosts.

For native integration see [libass-vmod.h](../src/libass-vmod/libass-vmod.h) and [the C smoke test](../src/libass-vmod/tests/smoke.c). Serialize calls per handle. The C API supports RGBA, BGRA, premultiplied variants, packed regions and in-place video compositing. Status values are defined in the header. `vmod_track_info` and `vmod_warning` expose track metadata and warnings.

The standalone library can use Vulkan for the same coverage operations and selected noise fills on devices supporting FP64. Use `vmod_set_gpu` in the C API. In the standalone CSRI adapter, set `LIBASS_VMOD_GPU=auto` or `on` before opening the stream. The same holds for a Windows plugin [built with `/p:VmodVulkan=true`](building.md#build), where it only applies to `libass-vmod`. The released plugin is built without it. There the filter's own [GPU setting](graphics-card.md) counts for this renderer too: particles, noise and glass. Both are off by default.

In the standalone Win64 CSRI adapter, auto mode opens the Vulkan device on the first eligible job. Forced mode and explicit C calls to `vmod_set_gpu` still try to open it immediately. Empty frames and vector paths can skip font setup until the first text run. Account for this when measuring the first text or filter frame.

On x64, `VMOD_GPU_PARTICLES` reports support for dense vector drawing batches. This path requires AVX2 and Vulkan FP64. Auto mode considers batches with at least 16,384 moving drawings. While a shader compiles in the background, rendering continues on the CPU. The renderer checks initial frames against the CPU result, including bounds, before using the GPU result alone. A mismatch disables this path. Check the change in `vmod_gpu_passes` across a render to confirm dispatch.

Point programs such as those in `sand.ass` and `splash.ass` run on the CPU. The standalone MSVC x64 build enables the WAMR Fast JIT by default with the same validation and instruction limit as the interpreter. If Windows disallows dynamic code, the interpreter remains available. Configure with `-DVMOD_FAST_JIT=OFF` to omit the compiler.

The standalone CSRI adapter can draw directly into four-byte-aligned, top-down `CSRI_F_BGR_` video with pitch equal to four times the width. The C interface also accepts fully opaque BGRA frames on this path with AVX2. The renderer defers the final batch of ordinary masks until it has checked rendering and fonts. Earlier writes save the original intervals for rollback. Other layouts retain their format and stride handling.

## Building

Use CMake 3.20+, Ninja, Python 3.10+, Node and an activated Emscripten SDK (tested with 7.0.5). CMake finds SIMDe or fetches the pinned revision. With the source archive, pass `-DSIMDE_INCLUDE_DIR=<absolute-path-to>/third_party/simde` to use the included headers. Run at the repository root.

```sh
emcmake cmake -S src/libass-vmod -B build-web -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build-web
ctest --test-dir build-web --output-on-failure
cmake --install build-web --prefix dist
python src/libass-vmod/tools/offline.py dist/web dist/libass-vmod.html --esbuild /path/to/esbuild
```

By default Emscripten 7.0.5 uses the earlier Wasm exception encoding. To target only runtimes with standardized Wasm exception references, configure a **separate** build with `-DCMAKE_C_FLAGS=-sWASM_LEGACY_EXCEPTIONS=0 -DCMAKE_CXX_FLAGS=-sWASM_LEGACY_EXCEPTIONS=0`. This build worked in the tested Playwright engines. Node 24.9 rejected it by default. The distributed build retains compatibility with that Node version.

Only the offline bundling step requires esbuild (tested with 0.27.2). To package the SDK with an offline preview, licence files and corresponding sources from a clean checkout, run the following after building. Supply the SIMDe checkout used by CMake and the directory containing emcc.

```sh
python src/libass-vmod/tools/package_web.py build-web bin/libass-vmod-web --simde /path/to/simde --emscripten /path/to/emsdk/upstream/emscripten --esbuild /path/to/esbuild
```

For the optional hosted Worker, configure a second build directory with `-DVMOD_WEB_THREADS=ON`. Set `-DVMOD_WEB_HELPERS=N` for a custom limit from 1 to 15 (default 7). Build and test it separately, then add `--parallel-build build-parallel` to the packaging command above. The single-file preview continues to use the ordinary Worker.

```sh
emcmake cmake -S src/libass-vmod -B build-parallel -G Ninja -DCMAKE_BUILD_TYPE=Release -DVMOD_WEB_THREADS=ON
cmake --build build-parallel
ctest --test-dir build-parallel --output-on-failure
```

For the standalone Windows library run these commands in the x64 Visual Studio developer shell. Install the Vulkan SDK before configuring to enable the Vulkan path. Use `-DVMOD_VULKAN=OFF` or `-DVMOD_CSRI=OFF` to omit optional components. Build the full Windows plugin with [the solution instructions](building.md).

```sh
cmake -S src/libass-vmod -B build-native -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build-native
ctest --test-dir build-native --output-on-failure
cmake --install build-native --prefix dist
```

To distribute the Windows x64 player SDK from a clean Git checkout, leave CSRI enabled and run the command below after the Release build. The archive includes the DLL, import library, C and CSRI headers, [a streaming example](../src/libass-vmod/tests/stream.c), licences, matching source and a [Chinese setup guide](libass-vmod-win64.zh-CN.md).

```sh
python src/libass-vmod/tools/package_win64.py build-native bin/libass-vmod-win64
```

## Verification

For a per-tag Windows speed check, build `VSFilterMod.dll` twice from the same `computerfan/master` commit. Put the `/p:VSFMEnableGPU=false` build in `mainline/cpu-x64` and the default x64 build in `mainline/x64`. Run the CPU and automatic pairs in separate processes. The removal control is outside the timed section. Each CSRI call uses a freshly restored BGRx background. The summary checks all active tags against the requested time ratio using the median of the per-round means. It records pixel differences separately, including the warm-up frames.

```sh
python src/libass-vmod/tests/compare_win64.py --mainline mainline --sdk build-native/libass-vmod.dll --set tags --mode off --engines cpu sdk --positive --check-effect --rounds 7 --high-qos --out cpu.jsonl
python src/libass-vmod/tests/compare_win64.py --mainline mainline --sdk build-native/libass-vmod.dll --set tags --mode auto --engines auto sdk --positive --check-effect --rounds 7 --high-qos --out auto.jsonl
python src/libass-vmod/tests/summarize_win64.py cpu.jsonl auto.jsonl --output results --limit 1.10 --strict
```

The automatic run sets `VSFILTERMOD_GPU_BACKEND=auto` and `LIBASS_VMOD_GPU=auto` in the test process only. Mainline normally starts with GPU drawing disabled. Check dispatch with a separate `--trace` run. Device selection alone does not guarantee that a frame used the GPU.

The multi-tag test combines each tag with fourteen groups of effects, including small bold glyphs, per-character decoration, rotated mixed-script text and Chinese punctuation. Three groups omit the legacy Windows-1251 charset case because they replace its sample text with Chinese characters. The default timeline includes a backward seek and a repeated frame. Use removal controls to detect tags that lost their effect in the combination. The four entries of each frame's `delta` are the number of differing pixels, the number with an RGB difference, the peak RGB error and the peak fourth-byte error. Replay keeps the entire timeline of each failed case.

```sh
python src/libass-vmod/tests/combined_win64.py --mainline mainline --sdk build-native/libass-vmod.dll --controls --out mix.jsonl
python src/libass-vmod/tests/combined_win64.py --mainline mainline --sdk build-native/libass-vmod.dll --controls --replay mix.jsonl --out retry.jsonl
```

For a separate ray pass without bloom, use `--themes projection` with `combined_win64.py`. The 1080p timing matrix includes all fifteen groups and four short-line variants of `\q` that stay visible when their long lines leave the viewport. The summary checks all 2,011 cases for pixel differences. Cases with no visible mainline output in the timed frames have no speed verdict.

```sh
python src/libass-vmod/tests/compare_win64.py --mainline mainline --sdk build-native/libass-vmod.dll --set tags --positive --combinations --mode off --engines cpu sdk --warmup 4 --frames 10 --rounds 3 --high-qos --out mix-cpu.jsonl
python src/libass-vmod/tests/compare_win64.py --mainline mainline --sdk build-native/libass-vmod.dll --set tags --positive --combinations --mode auto --engines auto sdk --warmup 4 --frames 10 --rounds 3 --high-qos --out mix-auto.jsonl
python src/libass-vmod/tests/summarize_win64.py mix-cpu.jsonl mix-auto.jsonl --combinations --output mix-results --limit 1.10 --strict
```

For randomized CSRI checks, use the four scene generators in `mixed.py`. Each script has seven samples, including seeks. The log identifies the generator, seed, script index, DLL hashes, input digest and timeline. Use `--replay` to verify a fix against all failed scripts.

```sh
python src/libass-vmod/tests/random_win64.py --mainline mainline --sdk build-native/libass-vmod.dll --seed 1517 --cases 512 --out random.jsonl
python src/libass-vmod/tests/random_win64.py --mainline mainline --sdk build-native/libass-vmod.dll --replay random.jsonl --out random-retry.jsonl --strict
```

For the browser comparison, install JASSUB 2.5.40, esbuild and Python Playwright with Chromium Headless Shell. `compare_web.py` alternates requests on the same timeline and verifies visible ink and overlap. The timing covers Worker communication and canvas submission. Use `--profile` separately for internal timing. `--isolated` serves the test page with cross-origin isolation, `--offscreen` transfers the vmod canvas, and `--accelerated` adds the WebGL 2 presentation check. The scenes use common ASS features. Vmod extensions need separate tests.

```sh
python src/libass-vmod/tests/compare_web.py build-parallel --jassub node_modules/jassub --font /path/to/arial.ttf --width 1920 --isolated --offscreen --accelerated --rounds 7 --frames 84 --report browser-en.json
python src/libass-vmod/tests/compare_web.py build-parallel --jassub node_modules/jassub --language zh --font /path/to/simhei.ttf --width 1920 --isolated --offscreen --accelerated --rounds 7 --frames 84 --report browser-zh.json
```

The example paths below are for Windows. Use Python with NumPy, Playwright and FFmpeg available. Browser tests default to Playwright Firefox. Use a Playwright-managed browser. Repeated launches of desktop Chrome with fresh profiles on Windows can trigger failed account logons.

```sh
python src/libass-vmod/tests/interop.py build-native/libass-vmod.dll dist/web --all-tags
python src/libass-vmod/tests/private_fonts.py build-native/libass-vmod.dll --plugin "bin/x64/VSFilter/Release (MOD)/VSFilterMod.dll"
python src/libass-vmod/tests/first_use.py build-native/libass-vmod.dll --stack-kib 256
python -m playwright install firefox
python src/libass-vmod/tests/browser.py build-native/libass-vmod.dll dist/web --all-tags --offline dist/libass-vmod.html
python src/libass-vmod/tests/parity.py "bin/x64/VSFilter/Release (MOD)/VSFilterMod.dll" build-native/libass-vmod.dll --upstream path/to/original/VSFilterMod.dll --exact --web dist/web --report parity.json
```

Add `--vulkan` to `first_use.py` to check for the Vulkan loader after an eligible blur. On x64 with AVX2 and Vulkan FP64, run `python src/libass-vmod/tests/gpu_particles.py build-native/libass-vmod.dll` to compare particle pixels, bounds and device changes against the CPU path. `interop.py --vulkan` additionally requires Vulkan dispatch. For a WebGPU benchmark use Playwright Chromium Headless Shell (`python -m playwright install chromium --only-shell`), then add `--browser chromium --gpu --webgpu --benchmark timings.json` to the browser test. The GPU flags require actual dispatch.

The Worker benchmark excludes presentation and uses a generated font. For playback timing, pass the offline page, subtitle and actual font or image files to `preview.py`. The test checks every 30 fps timestamp, including the last frame, and records canvas submission times, Worker round trips, particle steps and actual GPU passes. Its `fps` measures submissions over the interval between the first and last canvas writes. Inspect the selected backend and pass count for each run. Run with other benchmarks stopped.

```sh
python src/libass-vmod/tests/preview.py bin/libass-vmod-web/libass-vmod.html docs/samples/sand.ass C:/Windows/Fonts/georgiab.ttf --modes auto webgpu auto --report playback.json
```

`parity.py` tests one scene per active tag. It compares both existing plugin renderers with an unmodified upstream build, then tests the new plugin and standalone renderer. Use `--exact` to reject even one changed CSRI byte on a matching host. Without it, the libass-vmod comparisons allow small differences across toolchains and font revisions.

`--web` checks the Node/Wasm on-video output against the original at 640 × 270 and 2200 ms. Add `--upstream path/to/original/VSFilterMod.dll` to `browser.py` to run the same check on the main thread and in the Worker. These checks read the Windows Arial and Times New Roman faces locally. They compare opaque RGBA frame hashes after normalizing the unused CSRI video byte. This is independent of `interop.py`, which uses a generated typeface to compare identical inputs across platforms. The tag scenes cover specific combinations of settings, text, times and fonts. Font substitution, synthetic styles, hinting and rotation may still produce different pixels on other scripts.

### Timeline and seeking

Use `timeline.py` to render each tag on one open track at 19 positions. Each sequence covers start and end boundaries, fractional frame times, repeated positions and a backwards seek. The upstream CSRI plugin rounds seconds to the nearest 100 ns tick. The test uses those same timestamps in the millisecond Web API. The API continues to accept fractional milliseconds. The optional `--font-report` identifies exact pairs of matching reference and candidate images from a typography survey. It never removes a difference from the counts.

```sh
python src/libass-vmod/tests/timeline.py build-native/libass-vmod.dll --plugin "bin/x64/VSFilter/Release (MOD)/VSFilterMod.dll" --upstream path/to/original/VSFilterMod.dll --web dist/web --report timeline.json
python src/libass-vmod/tests/browser.py build-native/libass-vmod.dll dist/web --upstream path/to/original/VSFilterMod.dll --timeline timeline.json
```

The timeline check requires identical plugin and standalone libass-vmod CSRI output and verifies Wasm against the standalone visible pixels. Add `--exact` to `timeline.py` to also reject any difference against the original GDI renderer. The browser replay checks the same DLLs, local fonts, scripts and timestamps before comparing main thread and Worker output with the recorded RGBA hashes.

### Complete upstream scripts

Use `samples.py` to load the ASS files in `docs/samples` unmodified, including the motion example, scripted particle simulations, custom formulas, glass, lights and depth of field. It normalizes UTF-8 file framing and line endings across checkouts. Each script stays open for ten 512 × 288 samples covering its event span, including two backwards replays. The report records script and font hashes, CSRI differences against GDI and the system vs attached-font differences separately. It checks both libass-vmod CSRI adapters and the visible RGBA results of the C and Wasm APIs. `--vulkan` also checks CPU vs GPU. Browser replay requires the same DLLs and fonts.

```sh
python src/libass-vmod/tests/samples.py build-native/libass-vmod.dll --plugin "bin/x64/VSFilter/Release (MOD)/VSFilterMod.dll" --upstream path/to/original/VSFilterMod.dll --web dist/web --controls --vulkan --report samples.json
python src/libass-vmod/tests/browser.py build-native/libass-vmod.dll dist/web --upstream path/to/original/VSFilterMod.dll --samples samples.json
```

With `--controls`, two additional scripts replace the text of `sand.ass` and `splash.ass` with the same vector path, retaining both scripts' original timing and particle code. This isolates the simulations from glyph outlines. The controls must match GDI exactly. `--exact` also requires the original, text-based samples to match GDI. On the Windows x64 test host with `computerfan/master` at `490ea8c`, all 110 original samples and 20 vector controls matched. The timeline run also matched 2,546 of 2,546 CSRI frames, including 421 blanks. A small change to glyph coverage can change particle positions over an entire frame.

### Mixed effects and particle batches

Inside a Git checkout, `tag_map.py` compares the tag table, preset dispatch and override parser with a specified upstream commit and writes a source index. It also checks the fixed scene list. By default this requires identical preset source. `--preset-reciprocal` allows and reports the two explicit multiplications by `1.f / 255` in preset colour conversion. Any other source difference still fails. Run the other tests with the same DLLs, Web build and fonts as above, plus SimSun for mixed text.

```sh
python src/libass-vmod/tests/tag_map.py 490ea8cb6e817417f3bc624d6526b0d2aa94b366 --preset-reciprocal --output tag-map.md
python src/libass-vmod/tests/mixed.py build-native/libass-vmod.dll --upstream path/to/original/VSFilterMod.dll --web dist/web --controls --seed 613207 --cases 128 --current-formulas --vulkan --exact --report mixed.json
python src/libass-vmod/tests/mixed.py build-native/libass-vmod.dll --upstream path/to/original/VSFilterMod.dll --web dist/web --controls --cards --seed 132771 --cases 36 --current-formulas --vulkan --exact --report mixed-current.json
python src/libass-vmod/tests/browser.py build-native/libass-vmod.dll dist/web --upstream path/to/original/VSFilterMod.dll --mixed mixed-current.json
python src/libass-vmod/tests/particles.py build-native/libass-vmod.dll --plugin "bin/x64/VSFilter/Release (MOD)/VSFilterMod.dll" --upstream path/to/original/VSFilterMod.dll --web dist/web --report particles.json
```

The mixed test keeps four upstream script modes, the gradient video and the seven timestamps for each script. Controls replace text and inline formatting with drawings. Add `--cards` for five projected masks per script index, one per lens model. They vary tilt, distance, distortion, motion and field of view. The upstream generator includes obsolete variable names. The optional `--current-formulas` run uses `w`, `h` and `body(x,y)` in both renderers and rejects any warning. Use `--first` with the same seed to reproduce a script.

The report separates full CSRI and visible GDI differences from system vs attached fonts, native vs Wasm with identical files, and CPU vs Vulkan. It records the first differing pixel in each comparison. The default rejects any C vs Wasm pixel difference. `--survey` reports those differences and still checks warnings, background reads, repeated timestamps and GPU results. `--exact` also requires the GDI and font comparisons to match. Browser replay verifies the input hashes and compares with Node using the same Wasm. The particle test checks 127, 128, 511 and 512 drawings with and without motion blur at 1920 × 1080.

The Windows and Wasm lens calculations use the same rounding order at projection boundaries and preserve coverage truncation. With `--cards --controls --current-formulas`, the 36-case test above matched all 3,276 samples against the Windows reference with the test fonts. See the [diagnostic guide in Chinese](libass-vmod-diagnostics.zh-CN.md) for additional seeds and source locations.

### Typography survey

Run the following commands on Windows with the DLLs above. The default set has 630 frames. Adding the scripts and PostScript groups brings it to 924 frames across 65 families, including three generated test families.

```sh
python src/libass-vmod/tests/typography.py build-native/libass-vmod.dll --plugin "bin/x64/VSFilter/Release (MOD)/VSFilterMod.dll" --upstream path/to/original/VSFilterMod.dll --web dist/web --strict-files --audit-fonts --group generated --group latin --group cjk --group additional --group variable --group holdout --group holdout-variable --group scripts --group postscript --report fonts.json
python src/libass-vmod/tests/gallery.py build-native/libass-vmod.dll --upstream path/to/original/VSFilterMod.dll --web dist/web --report fonts.json --tags parity.json --output comparison.html
```

`--audit-fonts` probes GDI with the sample's font request and records the primary face, font file SHA-256, name table hash and base weight. It keeps the original ASS and runs a second C and Wasm comparison with just the selected file and its family as the default. The audit does not establish per-character fallback, exact collection face selection or variable axis positions. The offline viewer checks hashes, re-renders the frames and shows system CSRI, specified-file Wasm and, for audited runs, GDI-file Wasm alongside the original. It embeds no fonts. The separate `--tags` input is optional.

`changed` counts pixels with any CSRI byte difference against the original. `percent` sums the maximum absolute channel differences at each pixel and normalizes by reference ink relative to the background. It can exceed 100%. `webMatchesAttached` compares opaque RGBA with identical file inputs. `webMatchesNative` compares Wasm with system-selected CSRI faces. `--strict-files` requires identical C and Wasm results, including the optional replay. `--strict-web` additionally requires the specified-file Wasm output to match system CSRI. A failed render is always an error. Missing files are reported and skipped, so check the frame counts.

The Windows x64 survey on 2026-12-29 used `computerfan/master` at `490ea8c`. The standalone and plugin CSRI adapters both matched all 924 mainline frames byte for byte. Native C and Node/Wasm matched on all 924 frames with identical files.

**Known font selection difference.** System CSRI and specified-file Wasm matched on 912/924 frames. The other twelve requested `Segoe UI Variable`. GDI resolved that name to SimSun on this host, while the file test passed `SegUIVar.ttf` explicitly. With no attachments or configured default, the Windows renderer now uses the GDI substitute if DirectWrite cannot find a family. Web applications supply their own files. The original file test still fails `--strict-web` here. Replaying the GDI-selected files matched both system CSRI and GDI on 924/924 frames.

The two holdout groups matched GDI on 204/204 frames, the multilingual scripts on 240/240 and the PostScript group on 54/54. These groups have been used for debugging. The final group covers static CFF1 outlines, including generated stem hints. Outlines with changing hint masks or unsupported transforms can still use unhinted rendering. The scores describe the fixed tests only.

The filter is distributed under the [GPL version 3](../LICENSE). See [library licences](building.md#libraries), the bundled licence files and SIMDe's COPYING file. The Web projection code adapts polynomial coefficients from [AMD AOCL-LibM](https://github.com/amd/aocl-libm-ose/tree/155b5ab00879dd0d4fcf89aa602415ced5546218/src/optimized). The original notice is in `src/subtitles/WasmLens.h` and the Web package includes it in `licenses/AOCL-LibM.txt`.
