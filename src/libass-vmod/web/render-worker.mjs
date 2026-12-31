// Dedicated module worker. An optional OffscreenCanvas stays on this side.
import { VideoSurface, validateFrame, present } from './player.mjs';
import { bitmapPresenter } from './bitmap.mjs';

let renderer, canvas, displayed, bitmap, wholeFrames = 'auto';
function invalidateCanvas() { displayed = null; }
function presentation() { return !canvas ? null : bitmap?.webgpu ? 'webgpu' : bitmap?.gl ? 'webgl2' : '2d'; }

function prepareParticles() {
  // A single event can contribute at most one body and one shadow.
  // Overlap pipeline creation with setup only on potentially large tracks.
  const particles = renderer.m.vmodGpu?.particles;
  if (particles && renderer.trackInfo?.eventCount >= 8192) particles.prepare();
}

async function requestGPU(module) {
  try {
    // The optional shader modules should not delay adapter selection.
    const [adapter, { WebGPUCoverage }] = await Promise.all([
      typeof WebAssembly.Suspending === 'function' && typeof WebAssembly.promising === 'function'
        ? globalThis.navigator?.gpu?.requestAdapter() : null,
      import('./webgpu.mjs')
    ]);
    return { gpu: await WebGPUCoverage.create(module, adapter) };
  } catch (error) {
    // An invalid track may already have rejected the worker init request.
    return { error };
  }
}

async function setGPU(mode = 'auto', pending) {
  const auto = mode === 'auto';
  if (!auto && mode !== 'webgpu') return renderer.setGPU(mode);
  try {
    const { gpu, error } = await (pending || requestGPU(renderer.m));
    if (!gpu) throw error;
    gpu.direct = !auto;
    gpu.frame.use = wholeFrames;
    if (wholeFrames === true && !renderer.m.PThread) gpu.frame.prepare();
    renderer.selectGPU(auto ? 1 : 2, () => gpu);
    await bitmap?.prepare?.(gpu);
    prepareParticles();
  } catch (error) {
    // WebGL 2 is an ordinary choice in auto mode. Expose the WebGPU
    // initialization error when the caller explicitly requested it.
    renderer.setGPU(auto ? 'auto' : 'on');
    if (!auto) renderer.gpuError = [String(error), renderer.gpuError].filter(Boolean).join('. ');
  }
}
const surface = new VideoSurface();
function videoFrame([time, width, height, source]) {
  try {
    validateFrame(time, width, height);
    const background = surface.read(source, width, height);
    return renderer.render(time, width, height, { background, copy: true });
  } finally {
    source.close();
  }
}

// A region as an ImageBitmap. A picture that has stayed on the GPU becomes one there, and all of the canvas where the presenter
// can show nothing less
async function asBitmap({ data, stride, ...frame }, whole = false) {
  if (frame.activity.gpuFrame) return { ...frame, ...renderer.m.vmodGpu.frame.take(frame.bounds, whole ? frame : null) };
  const { left, top, right, bottom } = frame.bounds;
  if (!data.length) return { ...frame, bitmap: null };
  if (renderer.m.PThread) data = data.slice(); // (ImageData cannot borrow shared memory)
  return { ...frame, bitmap: await createImageBitmap(new ImageData(data, right - left, bottom - top)) };
}

// Unlike WebGL, a mapAsync call yields while the C++ render stack still
// owns the stream. Do not enter that stream again until the call returns.
let queue = Promise.resolve();
self.onmessage = ({ data }) => { queue = queue.then(() => dispatch(data)); };

async function dispatch({ id, action, args }) {
  // Only consecutive presentations to this worker's own canvas may
  // reuse a literal. Any other request, including a failed one, breaks
  // the connection between the visible pixels and the renderer cache.
  const previous = displayed;
  displayed = null;
  try {
    let frame;
    switch (action) {
      case 'init': {
        const [{ wasmURL, wasmBinary, gpu, wholeFrames: whole = 'auto', ...options }] = args;
        if (typeof whole !== 'boolean' && whole !== 'auto') throw new TypeError('wholeFrames must be true, false or auto');
        wholeFrames = whole;
        const moduleOptions = {};
        if (wasmURL) moduleOptions.locateFile = () => wasmURL;
        if (wasmBinary) moduleOptions.wasmBinary = wasmBinary;
        // Parse the Wasm runtime, load the track and select a device in
        // parallel. Both operations must finish before reporting the backend.
        const starting = import('./libass-vmod.mjs').then(
          ({ createRenderer }) => createRenderer({ ...options, moduleOptions }));
        const pending = gpu === 'auto' || gpu === 'webgpu'
          ? requestGPU(starting.then(r => r.m, () => null)) : null;
        renderer = await starting;
        if (gpu && gpu !== 'off') await setGPU(gpu, pending);
        self.postMessage({ id, info: renderer.info, canCapture: typeof OffscreenCanvas === 'function' });
        return;
      }
      case 'background': {
        const bg = args[0];
        renderer.setBackground(bg ? bg.data : null, bg?.width, bg?.height);
        break;
      }
      case 'canvas': {
        const next = !args[0] || !args[1] ? null : args[1] === 'webgpu'
          ? await (await import('./canvas-gpu.mjs')).gpuCanvas(args[0])
          : bitmapPresenter(args[0]);
        if (args[0] !== null && !next && !args[0].getContext('2d', { willReadFrequently: !renderer?.draws('frames') }))
          throw new Error('A 2D canvas is required');
        await next?.prepare?.(renderer?.m.vmodGpu);
        bitmap?.release();
        bitmap = next;
        canvas?.removeEventListener('contextlost', invalidateCanvas);
        canvas?.removeEventListener('contextrestored', invalidateCanvas);
        canvas = args[0];
        canvas?.addEventListener('contextlost', invalidateCanvas);
        canvas?.addEventListener('contextrestored', invalidateCanvas);
        break;
      }
      case 'present':
      case 'render':
      case 'renderRegion': {
        const [time, width, height, { bitmap: asked = false, ...options } = {}] = args;
        const display = action === 'present';
        if (display && !canvas) throw new Error('No worker canvas');
        const method = display ? (options.background == null ? 'renderRegion' : 'render') : action;
        // Present the borrowed view before this queue lets another request
        // resize or overwrite it. Only transferable results need a copy.
        // After an error of the canvas nothing is repeated: draw() reports it.
        const repeat = display && method === 'renderRegion' && previous && !bitmap?.error &&
          previous.width === width && previous.height === height && Number.isFinite(time) &&
          renderer.m._vmod_can_repeat_region(renderer.ctx, time);
        if (display && (bitmap?.gl || bitmap?.webgpu)) {
          options.premultiplied = true;
          if (method === 'renderRegion') renderer.m.vmodPresenter = bitmap;
          bitmap.packet = 0;
        }
        // asked: true for an ImageBitmap in any case, 'kept' for one of a picture that has stayed on the GPU
        const handle = asked === true && method === 'renderRegion';
        if (method === 'renderRegion') options.stay = display || !!asked;
        if (handle) options.premultiplied = false;
        frame = repeat ? previous : await renderer[method](time, width, height, { ...options, copy: !display && !handle });
        const kept = frame.activity.gpuFrame;
        if (kept || handle) frame = await asBitmap(frame, display && !!bitmap && !bitmap.webgpu);
        if (display) {
          if (kept) {
            if (bitmap) bitmap.show(frame);
            else present(canvas, frame);
            frame.bitmap?.close();
          } else if (!repeat) {
            if (bitmap) {
              const passes = bitmap.draw(frame);
              if (bitmap.webgpu && passes) {
                frame.activity.gpuPasses += passes;
                const gpu = renderer.m.vmodGpu;
                gpu.canvasPasses = ((gpu.canvasPasses || 0)+passes)>>>0;
              }
            }
            else present(canvas, frame);
          }
          const { data, bitmap: closed, ...summary } = frame;
          if (method === 'renderRegion' && !Object.values(summary.activity).some(Boolean)) displayed = summary;
          self.postMessage({ id, info: renderer.info, frame: summary, presentation: presentation() });
          return;
        }
        break;
      }
      case 'video':
        frame = await videoFrame(args);
        break;
      case 'setGPU':
        await setGPU(args[0]);
        break;
      case 'load':
        renderer.load(...args);
        prepareParticles();
        break;
      case 'addFont':
      case 'addPNG':
      case 'setDefaultFont':
      case 'setVideo':
      case 'push':
      case 'discard':
        renderer[action](...args);
        break;
      default: throw new Error('Unknown renderer operation');
    }
    self.postMessage({ id, info: renderer.info, frame, presentation: presentation() }, !frame ? [] : frame.data ? [frame.data.buffer] : frame.bitmap ? [frame.bitmap] : []);
  } catch (e) {
    const error = { name: e.name, message: e.message || String(e), code: e.code };
    self.postMessage({ id, error });
  } finally {
    if (renderer) renderer.m.vmodPresenter = null;
  }
}
