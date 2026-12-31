# libass-vmod on web pages

[中文](libass-vmod-web.zh-CN.md)

> New in r5.3.1-vmod.1. By qwe7989199 ([#13](https://github.com/computerfan/VSFilterMod/pull/13)).

A browser can show subtitles with [all of this filter's tags](tags.md): the renderer [libass-vmod](libass-vmod.md), compiled to WebAssembly, draws them on a transparent canvas over the video. It runs in the browser of the viewer, and the web server only hands out files.

This page is for people who make web pages. The player is [built from the source](#building) and is not in the releases.

**Three words that come back below:** a *worker* is a thread of the browser beside the page, so that the page stays quick while a heavy frame is drawn. *Wasm* is the compiled renderer, `ass-vmod.wasm`. *WebGPU* and *WebGL 2* are the browser's two ways to the GPU.

## Trying a script

The [build](#building) makes one file, `libass-vmod.html`, that works by itself. Double-click it. It opens with a sample that needs no font. Then drag in a script with its fonts, the PNG pictures it names and a video, all together. Everything stays on your computer. The browser has to be able to play the video. Ctrl+Enter applies what you change in the script, and saving downloads it. A script that is not in Unicode can be shown but not edited.

The texts of the preview are in Chinese. To use the fonts of your computer, click **使用系统字体** (*use system fonts*) under **本地资源** (*local files*) or in the message about a missing font. The browser then asks for [Local Font Access](https://developer.mozilla.org/docs/Web/API/Window/queryLocalFonts). Nothing asks for the fonts before that click. The [demo helper](../src/libass-vmod/web/demo/local-fonts.mjs) preloads faces referenced by dialogue styles, common overrides and SRT tags. Script attachments and manually supplied files are registered first. Each track can preload up to 32 local faces and 128 MiB. The page keeps the selection in memory, matches again on edits or track changes and redraws at the same time when a font is added. Click **停用系统字体** (*stop using system fonts*) to unload the local faces. Browser permissions are managed in site settings. Use manual TTF, OTF or TTC files if the browser, origin or permissions block access, or the preview cannot identify the requested names in legacy encodings, packed events or complex effects.

### Trying a simulation

Smoke, sand and water made by [a script's own tags](made-tags.md#simulations) are simulations: each step is worked out from the one before. The preview shows whether a browser keeps up with that, and what does the work.

1. Open [smoke.ass](samples/smoke.ass). It needs the font Segoe UI Black. Take it from your computer as described above, or click **打开文件** (*open files*) and paste `C:\Windows\Fonts\seguibl.ttf` as the file name.
2. Leave **GPU 加速** (*GPU acceleration*) on **自动** (*automatic*), and play from the beginning. The smoke starts after one second.
3. Look at the panel on the right:

![The preview with smoking letters. In the panel beside them, the GPU is set to automatic, and the back end is WebGPU](img/web-preview.webp)

| In the panel | Means | What it can say |
|---|---|---|
| **已选后端** | the back end chosen | `WebGPU`, `WebGL 2` or `CPU` |
| **渲染线程** | the thread that draws | `Worker`, or `主线程`, the main thread |
| **实测帧率** | the frames really shown in a second | a rate, as `30.0 fps`. Without a video the preview plays 30 a second, and slows down if it cannot keep up |
| **本帧 GPU 处理** | the work of the GPU for this frame | the number of passes (`次`). One frame can take many |
| **本帧粒子模拟** | the steps of a particle program for this frame | `Wasm 编译`: the browser has compiled the program. `解释器`: an interpreter runs it, which is slower. `—`: nothing had to move, as when a frame is shown again |
| **CPU 回退** | how often the CPU had to take over | a number |

A browser with WebGPU and WebAssembly JSPI shows `WebGPU` and `Worker`. The first frames may still come from the CPU, since the formulas are compiled in the background.

**Sand and water have a program for their grains and drops.** Try [sand.ass](samples/sand.ass) with Georgia Bold (`georgiab.ttf`) and [splash.ass](samples/splash.ass) with Segoe UI Black. The program always runs on the CPU, so its steps are counted apart from the passes of the GPU.

**`自动` is the best choice for playing.** The CPU works out where the particles are. The formulas for their shapes and colours can go to the GPU, which can also blend an ordinary layer into the picture in the same pass. If only small parts of the picture have to be coloured, sending the data there and back takes longer than the work, and the CPU does it. Then there are 0 passes although the back end is `WebGPU`, as with `sand.ass`. To compare the two, choose **WebGPU** and look at the passes and the frame rate.

**A jump takes longer than playing.** The script says how long a step is and how often it is repeated. After a jump the renderer has to go through all the steps since the last state that it has kept.

**Without WebGPU** the same formulas are drawn with WebGL 2 or by the CPU, and how fast depends on the processor. Some browsers have workers but no `OffscreenCanvas`. There `自动` draws in the worker and shows the frames on the main thread, and choosing **WebGL 2** tries the GPU on the main thread. Your place in the script, the fonts and what you have typed are kept when you switch.

## On your own page

Serve the whole `web/` directory at the same origin as the page. Use HTTPS or localhost for WebGPU. Serve `.mjs` as `text/javascript` and `.wasm` as `application/wasm`. For a quick local test run `python -m http.server 8000 --bind 127.0.0.1` from the unpacked SDK and open [the demo](http://127.0.0.1:8000/web/demo/).

Put a dedicated, transparent 2D canvas over the displayed video. Both must cover the same content rectangle, including any scaling. The following module uses the sample that comes with it first. Replace the sample and supply fonts for text.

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
- During playback, `attach` uses the video's frame presentation time (`mediaTime`) where available. Pausing or seeking samples `currentTime`. Both clocks round to the nearest 100 ns, as the filter does. The player then applies `offsetMs` and passes the resulting render timestamp to `onFrame`. Direct calls to `render` still accept fractional milliseconds. Only one draw runs at a time and the most recent pending timestamp replaces earlier ones. A paused attachment redraws after successful track, font, picture and stream changes. Changes issued synchronously from `onFrame` do not trigger another paused draw.
- Overlays use only the video clock. Glass refraction and other effects that sample the picture require `{ onVideo: true }`. This returns the full composite and needs readable video. For cross-origin sources set `video.crossOrigin = 'anonymous'` **before** assigning `src` and serve the video with a suitable CORS header. Protected video may prohibit frame capture. `frame.readsVideo` also reports the need for a background when a script-defined fill or layer calls `video(x,y)` during an overlay render. In a custom player you can redraw that timestamp with `render` and the actual `background`.
- Pass subtitle files as bytes to preserve BOMs and legacy code pages. Strings and stream packets use UTF-8. The player itself never asks for the fonts of the computer. Supply TTF, OTF or TTC bytes with the families and characters in the script, or embed them in the script. Supply external PNGs under the names used in the tags.
- [`\motionblur`](tags.md#flat-line-motion-blur) and [`\shutter`](tags.md#motion-blur-shutter) reckon with the frame rate, which a browser does not tell. The renderer takes `VideoFPS` from the script, or else 25. If you know the rate of the video, give it with `setVideo(fps)`.
- After loading, `addFont`, `addPNG` and `setDefaultFont` hand over what was missing.
- Keep all module paths together when bundling. The worker accepts `workerURL`, `wasmURL` or `wasmBinary`. A classic worker needs a self-contained bundle and `workerType: 'classic'`. A strict Content Security Policy (CSP) must allow the worker, modules, Wasm compilation and the resources you load. The player does not need shared memory or cross-origin isolation.
- The [typed example](../src/libass-vmod/web/demo/player.mts) accepts local files. [Worker declarations](../src/libass-vmod/web/worker.d.mts) and [direct declarations](../src/libass-vmod/web/libass-vmod.d.mts) accompany the modules.

## Fonts

A browser gives a page no fonts for this. Give the player the font files, or put the fonts into the script.

The name in the script has to be the family name inside the font file, in any of the languages that the file has it in. The file's own name does not matter. For a letter the player looks in this order:

1. the font that the script names
2. the font that the page names as `defaultFont`
3. the fonts in the script, then those that the page gave, each in their order. In a collection (`.ttc`) from the first face on

If the script names a font that is not there and the page has no `defaultFont`, the first usable font given stands in. A letter and its accents are taken from one font where possible. Calling `addFont` after loading the track invalidates cached text. An unsupported codepoint may still use the missing-glyph outline.

## Frames and streaming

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

Timestamps are in milliseconds. Pixels are straight RGBA unless `premultiplied` is set. `render` accepts an optional opaque, tightly packed RGBA `background`. `renderRegion` returns a packed transparent rectangle with exclusive right and bottom edges. Its width and height describe the full video. For a picture that stays in the GPU's memory pass `{ bitmap: true }`, see [Whole frames](#whole-frames). Erase the last bounds even if the new frame has zero bytes. `drawRegion` and the Worker’s default overlay attachment handle this for you. Pass `region: false` to a Worker attachment to receive full overlay frames.

For Matroska, pass the codec private header to `load` and UTF-8 ASS packets to `push(packet, startMs, endMs)`. An ASS packet has `ReadOrder,Layer,Style,Name,MarginL,MarginR,MarginV,Effect,Text`. Call `discard(throughMs)` to drop expired lines or `discard()` to flush the stream on seek. A failed `load` preserves the previous track. Host attachments persist until destruction. `info.track` contains the parsed script dimensions, retained event count and last segment end in milliseconds.

For a still image in the Worker, upload a snapshot once. The caller keeps the original array. Render again with `'cached'` while the image and dimensions stay the same.

```js
await subtitles.setBackground(rgba, width, height);
const frame = await subtitles.render(timeMs, width, height, { background: 'cached' });
await subtitles.setBackground(null);
```

Upload a new image when the dimensions change. For video, continue passing the current frame even if the decoder reuses its array. An opaque background goes through the full composite. A transparent `renderRegion` can reuse the last unchanged literal subtitle segment. Track edits and changes to fonts, video parameters or backend invalidate that result.

## Drawing in the worker

A player with its own clock can transfer a fresh canvas before calling `getContext`. The Worker displays each result locally and returns metadata without a pixel buffer. With an uploaded still, use `{ background: 'cached' }` as the fourth argument to `present`. Otherwise the output is a transparent overlay.

```js
const surface = document.querySelector('canvas').transferControlToOffscreen();
await subtitles.setCanvas(surface, { accelerated: true });
const result = await subtitles.present(timeMs, width, height);
console.log(subtitles.presentation, result.bounds, result.activity);
```

`present` processes requests in order. Keep only the latest pending timestamp while a draw is in flight. `setCanvas(null)` releases the target. Transferring an HTML canvas is permanent, so use a new element for subsequent main-thread drawing. The default presentation is 2D. With `accelerated: true`, the Worker checks alpha round trips and bitmap transfer before selecting WebGL 2. `presentation` reports `'webgl2'` or `'2d'` independently of the compute backend. A device or upload failure falls back to 2D. Browser canvas readbacks can differ by one channel level on ties when converting from premultiplied colour. Compare renderer bytes directly for pixel tests.

For direct presentation on a fresh OffscreenCanvas, use `{ accelerated: 'webgpu' }`. This opt-in mode requires WebGPU in a secure context. Check `worker.presentation === 'webgpu'`. Setup rejects if unavailable. Use a fresh canvas to retry another backend and recreate the renderer after device loss. The same goes for any other error of the device: from then on `present` rejects. A canvas wider or higher than the largest texture of the device, usually 8192 pixels, is refused. Completion indicates submission, not scanout.

A frame that [the GPU has drawn as a whole](#whole-frames) goes from there to the canvas, whichever of the three ways the canvas uses. The rest of this section is about frames that the CPU draws.

The worker uploads premultiplied pixels, packed tiles or mask records to a WebGPU render pass without sending the output pixels to the main thread. Set `gpu: 'off'` for CPU effects with WebGPU presentation. Forced WebGPU effect passes can still read intermediate results back into Wasm.

With an opaque first layer covering the canvas, the worker can upload one-byte coverage masks and ordered paint lists. The fragment shader applies the same opacity, colour and karaoke split rules as the software painter. Large masks are divided into 16 × 8 blocks so empty and fully covered blocks need only an index. Partial outlines retain their explicitly sampled strips. Dense, oversized or incompatible batches use the previous pixel or tile path. No script names or font identities enter this choice.

On a transparent canvas the worker can keep a glyph's fill and outline in a single two-channel mask. A colour change or karaoke split can then update just the paint commands. For eligible unfiltered outlines WebGPU can expand the original scan intervals with the renderer's pen on the same 8 × 8 sample grid. The worker uses the software path while the optional pipeline compiles. Public pixel requests still return ordinary RGBA data.

With forced WebGPU effects, eligible serial draws in one paint batch can reuse a completed Gaussian mask when the subpixel origin, spans, extent and blur parameters match. Each draw retains its own colour and clip. The ordinary Gaussian path transfers four samples per word and stores its intermediate results at 16 bits. Fine coverage and incompatible runtimes keep their original formats. This reduces intermediate readback traffic but does not eliminate it. Deploy the JavaScript modules and Wasm binary from the same build together.

## More than one thread

The player runs on one thread unless the page allows it more, because browsers give shared memory only to pages that shut themselves off from others. For a page with the optional `web/parallel/` files, send `Cross-Origin-Opener-Policy` set to `same-origin` and `Cross-Origin-Embedder-Policy` set to `require-corp`, with the page. Make sure fonts, videos and other resources can load under these policies. After checking `crossOriginIsolated` and `SharedArrayBuffer`, pass `workerURL: new URL('./web/parallel/render-worker.mjs', import.meta.url)` to `createWorkerRenderer`. Use the matching Wasm in that directory. Retry with the ordinary Worker if startup fails. The hosted demo implements this with `?parallel=1`. Inspect `info.threaded` and `info.helpers` for the worker pool. The dynamic limit is half the hardware concurrency, rounded down and capped at the build limit.

## The GPU

It is a choice of the page, given as `gpu` to `createWorkerRenderer` or later with `setGPU`. It has nothing to do with [the GPU setting of the filter](graphics-card.md).

| `gpu` | What the browser does |
|---|---|
| `'off'` | the CPU draws. This is the default |
| `'auto'` | The GPU takes [whole frames](#whole-frames), or else blurs, light, formulas of made tags and dense moving drawings, where that is likely faster. A worker takes WebGPU, or else WebGL 2. The direct interface has WebGL 2 alone. The preview starts with this |
| `'on'` | WebGL 2 for everything it can do, also where the CPU is faster |
| `'webgpu'` | In a worker only: WebGPU for everything it can do, or else WebGL 2, or else the CPU |

WebGPU requires an available device, a secure context and WebAssembly JSPI. WebGL 2 in a Worker needs OffscreenCanvas. The preview can still run Wasm in a Worker without OffscreenCanvas and capture video on the main thread. On these browsers explicitly selecting WebGL 2 moves rendering to the main thread. Both paths accelerate eligible coverage passes for `\blur`, `\xblur`, `\yblur` and `\be`. The WebGPU edge filter stores two coverage samples per 32-bit word, padding the last sample of odd rows.

When `info.gpuFeatures` includes `'grid'`, WebGPU can run supported `sim` and `pass` formulas as well as single-sample shape and layer formulas. It can also blend a normal layer into the destination in the same dispatch. Text layout, unsupported expressions and light brighter than white (HDR) remain on the CPU. The Worker batches simulation steps up to a checkpoint, keeps intermediate planes on the device and commits history only after a successful readback.

Auto mode considers the size of the affected area, the number of operations and how much data needs to cross the device boundary. A sparse particle layer can be faster on the CPU even with WebGPU selected. Short jobs run on the CPU while shaders compile. Long seeks and explicit WebGPU jobs wait for compilation. A seek may require stepping forward from a checkpoint.

With `'light'` in `info.gpuFeatures`, WebGPU works out the glow of [`\bloom`](tags.md#glow-bloom), the light of [`\rays`](tags.md#light-rays-rays) and [the blur of the lens](tags.md#depth-of-field-dof) for a frame that the CPU draws. With `'frames'` it can draw [the whole frame](#whole-frames).

Use `info.gpu`, `gpuFeatures`, `passes`, `fallbacks` and `gpuError` to see what ran. The `'particles'` feature supports dense moving vector drawings. A frame can include several filter and simulation passes. Selecting a mode resets the counters. Work intentionally kept on the CPU does not count as a failure. A failed dispatch is recomputed on the CPU. Call `setGPU` to try a new device.

The `particles` stage in effects such as `sand.ass` and `splash.ass` runs on the CPU. After validation, the host WebAssembly engine can compile the program that moves the particles directly, with a count of its steps built in. It has no imports, a private fixed-size memory of at most 16 MiB, and the same step and line budgets as the interpreter. WAMR handles programs the host cannot compile or instantiate. A trap stops the step. Seeking restores the saved memory and mutable globals before replaying steps.

Both render methods return `frame.activity` with the GPU pass count (`gpuPasses`) and completed steps of particle programs (`compiledSteps` and `interpretedSteps`) for this request. A seek can include many steps. Cached images can require none.

### Whole frames

The GPU can help the CPU with single steps: a blur, a glow, a layer. Each is a trip there and back. When a frame has many of them, the copying takes longer than the work. So a worker with WebGPU can let the GPU draw the frame as a whole, as [the filter does](graphics-card.md#what-the-gpu-draws):

1. The CPU reads the script. It makes the shape of each word, its colours and its place.
2. All of that goes to the GPU in one trip. The GPU lays the pieces over one another in their order, and works out glows, rays, glass and the blur of the lens.
3. The finished picture stays there. It goes to the screen without passing through the memory of the page.

A browser draws its own pages in this way too. In Chrome one process [turns lists of what is to be drawn, and the frames of videos, into tiles in the GPU's memory](https://developer.chrome.com/docs/chromium/renderingng-architecture), and puts the page together from them there.

The renderer finds out by itself where this is faster, [by the same rule as the filter](graphics-card.md#looking-closer): when 3 of the last 8 frames took the CPU more than 4 ms, both draw by turns, and the faster one goes on. The browser needs about a second to make the shaders, and until then the CPU draws. The option `wholeFrames` of `createWorkerRenderer` takes the choice from it: `true` draws every frame on the GPU, `false` none.

**How much it gains** depends on what is on the screen. These are the times of a frame on a PC with a GeForce RTX 5070, the scene at 960 × 540 and the samples at 1920 × 1080:

| Script | CPU | Single steps on the GPU | Whole frames |
|---|---|---|---|
| three glows, rays, glass and a dithered blur | 232 ms | 24 ms | 5 ms |
| [banner.ass](samples/banner.ass) | 570 ms | 523 ms | 478 ms |
| [sparks.ass](samples/sparks.ass) | 44 ms | 32 ms | 36 ms |
| [lettering.ass](samples/lettering.ass) | 14 ms | 10 ms | 13 ms |

Light gains the most. Where the time goes into a script's own tags or into many small pieces, whole frames change little, and the renderer goes back to the single steps if those are faster.

`info.gpuFeatures` includes `'frames'` where the browser can do it, and `frame.activity.gpuFrame` is `true` for each frame that stayed on the GPU.

`attach`, `drawRegion` and `present` need nothing from the page. The frame that `attach` gives to `onFrame` has no `data` when it stayed on the GPU.

**A page that shows the frames itself** asks for an [`ImageBitmap`](https://developer.mozilla.org/docs/Web/API/ImageBitmap) in place of the pixels. That is a handle to a picture in the GPU's memory, and a worker can pass it on without a copy:

```js
const { bitmap, bounds } = await subtitles.renderRegion(timeMs, width, height, { bitmap: true });
context.clearRect(0, 0, width, height);
if (bitmap) {
  context.drawImage(bitmap, bounds.left, bounds.top);
  bitmap.close();
}
```

- The bitmap is as large as `bounds`. It is `null` when nothing is on the screen.
- A frame that the CPU has drawn comes as a bitmap too, so the page needs only one way.
- **Call `close()` when you are done with it.** A Full HD picture takes 8 MB. Without `close()` they stay [until the browser next collects its garbage](https://developer.mozilla.org/docs/Web/API/OffscreenCanvas/transferToImageBitmap).
- With a `background` there is no bitmap. The GPU draws such a frame as well, but the finished picture comes back as `data`.

**A script that is too heavy for real time** can be drawn ahead: several renderers, each with a worker of its own, take a few frames each, and the bitmaps wait until it is their turn. Every renderer has its own memory: 90 to 190 MB for the [samples](samples/README.md) at 1920 × 1080, and on the GPU 3 MB for plain words up to some tens of MB for wide glows. A page [cannot find out](https://developer.mozilla.org/docs/Web/API/GPUSupportedLimits) how much memory a GPU has. So set a limit to the bitmaps that wait: 120 of 1920 × 1080 take 1 GB.

**What to know:**

- **The last digit can differ.** WebGPU's shaders [have no 64-bit numbers](https://www.w3.org/TR/WGSL/#floating-point-types), which the CPU uses in some places. Under soft light a pixel can be up to 3 levels of 255 off. Light that the GPU works out for a frame of the CPU is as bright as the CPU's. Where many glows lie on one another, though, single pixels of its [rounding pattern](tags.md#fine-noise-instead-of-steps-dither) can differ by more. For comparisons use `gpu: 'off'`.
- **Some things bring the picture back in the middle of a frame,** which costs an extra trip each: layers and fills of a script's own tags that read the picture with `video(x,y)`, a [matte](tags.md#a-matte-on-the-card-card) on a card, glass with a shadow on it, `\rays` on letters that [`\shutter`](tags.md#motion-blur-shutter) moves, and light brighter than white. [Dithered](tags.md#fine-noise-instead-of-steps-dither) lines, `\mask`, and all other layers of a script's own tags do not.
- **Very wide glows take an extra trip each.** What the GPU does in one go is limited, as a slower one would stop responding. There is room for a glow over the whole frame with a radius of 81 pixels at 1280 × 720, or 36 at 1920 × 1080. A glow with a larger one is left to the single steps.
- **The player for [more than one thread](#more-than-one-thread)** has no whole frames. There the GPU takes the single steps.

The demo reports the rate of presented frames. Without a video it advances one 30 fps frame at a time, slowing playback under load. Video playback continues to follow the media clock. 

## Building

You need CMake 3.20+, Ninja, Python 3.10+, Node and an activated Emscripten SDK (tested with 7.0.5). CMake finds SIMDe or fetches the pinned revision. With the source archive, pass `-DSIMDE_INCLUDE_DIR=<absolute-path-to>/third_party/simde` to use the included headers. Run at the repository root.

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

## Licences

The filter is distributed under the [GPL version 3](../LICENSE). See [library licences](building.md#libraries), the bundled licence files and SIMDe's COPYING file. The Web projection code adapts polynomial coefficients from [AMD AOCL-LibM](https://github.com/amd/aocl-libm-ose/tree/155b5ab00879dd0d4fcf89aa602415ced5546218/src/optimized). The original notice is in `src/subtitles/WasmLens.h` and the Web package includes it in `licenses/AOCL-LibM.txt`.

How the player is held against the filter's own renderer, and with what result, is in [Finding picture differences](libass-vmod-diagnostics.md).
