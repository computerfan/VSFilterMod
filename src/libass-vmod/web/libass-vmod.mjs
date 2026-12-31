import init from './ass-vmod.mjs';
import { WebGLCoverage } from './gpu.mjs';
import { VideoSurface, VmodError, validateFrame, present, watchVideo } from './player.mjs';

export { VmodError };

const utf8 = new TextEncoder();
function bytes(source) {
  if (typeof source === 'string') return utf8.encode(source);
  if (ArrayBuffer.isView(source))
    return new Uint8Array(source.buffer, source.byteOffset, source.byteLength);
  if (source instanceof ArrayBuffer) return new Uint8Array(source);
  throw new TypeError('Expected text, an ArrayBuffer or a typed array');
}

function integer(n, description) {
  if (!Number.isInteger(n) || n < -2147483648 || n > 2147483647)
    throw new RangeError('Invalid ' + description);
  return n;
}

// Keep the selected device separate from the work actually done for this
// frame. The worker may have already started the next request at presentation.
function frameActivity(m, ctx) {
  const passes = m._vmod_gpu_passes(ctx);
  m.vmodPointSteps = m.vmodInterpretedSteps = 0;
  return () => ({
    gpuPasses: (m._vmod_gpu_passes(ctx) - passes) >>> 0,
    gpuFrame: !!m.vmodGpu?.frame?.kept,
    compiledSteps: m.vmodPointSteps,
    interpretedSteps: m.vmodInterpretedSteps,
  });
}

class Renderer {
  constructor(m) {
    this.m = m;
    this.handle = m._vmod_create();
    if (!this.handle) throw new VmodError('Renderer allocation failed', -3);
    this.frame = this.capacity = 0;
    this.scratch = m._malloc(24); // VmodTrackInfo or rectangle, pointer and presentation flag
    if (!this.scratch) {
      this.destroy();
      throw new VmodError('Frame bounds allocation failed', -3);
    }
  }

  get ctx() {
    if (!this.handle) throw new Error('Renderer has been destroyed');
    return this.handle;
  }

  check(code) {
    if (code) throw new VmodError(this.m.UTF8ToString(this.m._vmod_status(code)), code);
    return this;
  }

  withData(source, use) {
    const buf = bytes(source);
    if (!buf.length) throw new TypeError('Empty input');
    const p = this.m._malloc(buf.length);
    if (!p) throw new VmodError('Input allocation failed', -3);
    try {
      this.m.HEAPU8.set(buf, p);
      return use(p, buf.length);
    } finally {
      this.m._free(p);
    }
  }

  withName(name, use) {
    if (typeof name !== 'string' || !name || name.includes('\0'))
      throw new TypeError('Invalid name');
    return this.withData(name + '\0', use);
  }

  changed(code) {
    this.check(code);
    this.onTrackChange?.();
    return this;
  }

  load(script) {
    return this.withData(script, (p, n) => this.changed(this.m._vmod_load_auto(this.ctx, p, n)));
  }

  addFont(name, source) {
    return this.withName(name, s => this.withData(source,
      (p, n) => this.changed(this.m._vmod_add_font(this.ctx, s, p, n))));
  }

  addPNG(name, source) {
    return this.withName(name, s => this.withData(source,
      (p, n) => this.changed(this.m._vmod_add_png(this.ctx, s, p, n))));
  }

  setDefaultFont(family) {
    return this.withName(family, s => this.changed(this.m._vmod_set_default_font(this.ctx, s)));
  }

  setVideo(fps = 0, hdr = 0) {
    return this.changed(this.m._vmod_set_video(this.ctx, fps, hdr));
  }

  push(packet, startMs, endMs) {
    return this.withData(packet, (p, n) => this.changed(this.m._vmod_push(this.ctx, p, n,
      integer(startMs, 'start time'), integer(endMs, 'end time'))));
  }

  discard(throughMs = -1) {
    return this.changed(this.m._vmod_discard(this.ctx, integer(throughMs, 'cutoff')));
  }

  setGPU(mode = 'auto') {
    const value = ['off', 'auto', 'on'].indexOf(mode);
    if (value < 0) throw new TypeError('GPU mode must be off, auto or on');
    return this.selectGPU(value, () => new WebGLCoverage());
  }

  selectGPU(value, create) {
    const m = this.m;
    const ctx = this.ctx;
    this.gpuError = '';
    m._vmod_set_gpu(ctx, 0);
    m.vmodGpu?.destroy();
    m.vmodGpu = null;
    if (value) {
      try {
        m.vmodGpu = create();
        this.check(m._vmod_set_gpu(ctx, value));
      } catch (e) {
        this.gpuError = String(e);
        m.vmodGpu?.destroy();
        m.vmodGpu = null;
      }
    }
    return this;
  }

  get trackInfo() {
    const m = this.m;
    const code = m._vmod_track_info(this.ctx, this.scratch);
    if (code === -6) return null;
    this.check(code);
    const i = this.scratch >>> 2;
    const [playResX, playResY, endMs, eventCount] = m.HEAP32.subarray(i, i + 4);
    return { playResX, playResY, endMs, eventCount };
  }

  setBackground(pixels, width, height) {
    const m = this.m;
    if (!this.handle) throw new Error('Renderer has been destroyed');
    if (pixels === null) {
      if (this.still) m._free(this.still.ptr);
      m.vmodGpu?.particles?.releaseStill();
      this.still = null;
      return this;
    }
    validateFrame(0, width, height);
    if (!(pixels instanceof ArrayBuffer || ArrayBuffer.isView(pixels)))
      throw new TypeError('Expected an ArrayBuffer or a typed array');
    const n = 4 * width * height;
    if (pixels.byteLength !== n) throw new RangeError('Expected an RGBA video frame');
    let src = bytes(pixels);
    // A caller may supply a frame borrowed from this renderer. Growing
    // the Wasm heap below can detach the caller's view.
    if (src.buffer === m.HEAPU8.buffer) src = src.slice();
    const reuse = this.still?.size === n;
    const ptr = reuse ? this.still.ptr : m._malloc(n);
    if (!ptr) throw new VmodError('Background allocation failed', -3);
    m.HEAPU8.set(src, ptr);
    m._vmod_pack_still(ptr, width, height);
    if (this.still && !reuse) m._free(this.still.ptr);
    this.still = { width, height, ptr, size: n };
    return this;
  }

  get info() {
    const m = this.m, h = this.ctx;
    const features = m._vmod_gpu_features(h);
    return {
      version: m.UTF8ToString(m._vmod_version()),
      threaded: !!m.PThread,
      helpers: m.vmodHelpers ?? 0,
      track: this.trackInfo,
      warning: m.UTF8ToString(m._vmod_warning(h)),
      gpu: m.UTF8ToString(m._vmod_gpu_name(h)),
      gpuFeatures: ['blur', 'be', 'noise', 'grid', 'particles'].filter((_, i) => features & (1 << i))
        .concat(features & 8 ? ['light', 'frames'].filter(k => this.draws(k)) : []),
      passes: (m._vmod_gpu_passes(h)+(m.vmodGpu?.canvasPasses || 0)) >>> 0,
      fallbacks: m._vmod_gpu_fallbacks(h) >>> 0,
      gpuError: m.vmodGpu?.error || m.vmodGpu?.grid?.error || m.vmodGpu?.particles?.error || m.vmodGpu?.light?.error ||
        m.vmodGpu?.frame?.error || this.gpuError || '',
    };
  }

  // WebGPU can work out the light of a frame, or draw it as a whole
  draws(what) {
    const m = this.m, part = m.vmodGpu?.[what === 'frames' ? 'frame' : what];
    return !!part && !part.error && (what !== 'frames' || !m.PThread && part.use !== false);
  }

  // The picture of the next call may stay on the GPU if it is one that a canvas there can hold
  stays(allowed, width, height) {
    const frames = this.m.vmodGpu?.frame;
    if (frames) frames.direct = allowed && Math.max(width, height) <= frames.device.limits.maxTextureDimension2D;
  }

  // An RGBA view is borrowed until the next call. Use copy:true for frames
  // retained by a player or posted to another worker.
  render(timeMs, width, height, { background = null, copy = false, premultiplied = false } = {}) {
    const m = this.m, ctx = this.ctx;
    validateFrame(timeMs, width, height);
    const n = width * height * 4;
    const cached = background === 'cached';
    if (cached && !this.still) throw new Error('No cached background');
    if (cached && (width !== this.still.width || height !== this.still.height))
      throw new RangeError('Cached background dimensions do not match');
    let src = background == null || cached ? null : bytes(background);
    if (src && src.byteLength !== n) throw new RangeError('Expected an RGBA video frame');
    if (n > this.capacity) {
      // A borrowed region may be larger than the last full frame. The
      // allocation can replace the Wasm buffer before the upload below.
      if (src?.buffer === m.HEAPU8.buffer) src = src.slice();
      m._free(this.frame);
      this.frame = m._malloc(n);
      this.capacity = this.frame ? n : 0;
      if (!this.frame) throw new VmodError('Frame allocation failed', -3);
    }
    if (src) m.HEAPU8.set(src, this.frame);
    if (m.vmodGpu?.particles) m.vmodGpu.particles.still = cached ? this.still : null;
    this.stays(false, width, height);
    const activity = frameActivity(m, ctx);
    const run = cached ? (m.vmodGpu?.renderStill ?? m._vmod_render_still) : (m.vmodGpu?.render ?? m._vmod_render);
    const code = cached
      ? run(ctx, timeMs, this.frame, n, width, height, this.still.ptr, this.scratch)
      : run(ctx, timeMs, this.frame, n, width, height, width * 4, premultiplied ? 2 : 0, src ? 1 : 0, this.scratch);
    const finish = status => {
      this.check(status);
      // The memory may have grown in render. Reacquire both heap views.
      const data = new Uint8ClampedArray(m.HEAPU8.buffer, this.frame, n);
      const i = this.scratch >>> 2;
      const [left, top, right, bottom] = m.HEAP32.subarray(i, i + 4);
      return { width, height, data: copy ? data.slice() : data, activity: activity(),
        bounds: { left, top, right, bottom }, readsVideo: !!m._vmod_reads_video(ctx) };
    };
    return typeof code === 'number' ? finish(code) : code.then(finish);
  }

  // stay: only for the worker, which fetches a picture that has stayed on the GPU (activity.gpuFrame). It has no data
  renderRegion(timeMs, width, height, { copy = false, premultiplied = false, stay = false } = {}) {
    const m = this.m, ctx = this.ctx;
    validateFrame(timeMs, width, height);
    this.stays(stay, width, height);
    const activity = frameActivity(m, ctx);
    // Only the dedicated display worker supplies a private presenter.
    // A transferable or publicly borrowed region always contains pixels.
    const presenter = m.vmodPresenter;
    const masks = presenter?.layers && premultiplied && !copy;
    const run = masks ? (m.vmodGpu?.renderPresent ?? m._vmod_render_present)
      : (m.vmodGpu?.renderRegion ?? m._vmod_render_region);
    const code = run(ctx, timeMs, width, height, masks && presenter.webgpu ? 6 : premultiplied ? 2 : 0,
      this.scratch, this.scratch + 16, this.scratch + 20);
    const finish = status => {
      this.check(status);
      const i = this.scratch >>> 2;
      if (masks) presenter.packet = m.HEAP32[i+5];
      const [left, top, right, bottom, ptr] = m.HEAP32.subarray(i, i + 5);
      const stride = (right - left) * 4;
      const data = new Uint8ClampedArray(m.HEAPU8.buffer, ptr >>> 0, stride * (bottom - top));
      return { width, height, stride, data: copy ? data.slice() : data, activity: activity(),
        bounds: { left, top, right, bottom }, readsVideo: !!m._vmod_reads_video(ctx) };
    };
    return typeof code === 'number' ? finish(code) : code.then(finish);
  }

  drawRegion(canvas, timeMs) {
    const region = this.renderRegion(timeMs, canvas.width, canvas.height);
    present(canvas, region);
    return region;
  }

  draw(canvas, timeMs, video = null) {
    const { width, height } = canvas;
    validateFrame(timeMs, width, height);
    const background = video ? (this.surface ??= new VideoSurface()).read(video, width, height) : null;
    const frame = this.render(timeMs, width, height, { background });
    present(canvas, frame);
    return frame;
  }

  // A video element may play, pause, change resolution or seek in either
  // direction. An overlay only needs its media clock. Pixel access is
  // requested exclusively in the explicit onVideo mode.
  attach(video, canvas, options = {}) {
    if (!this.handle) throw new Error('Renderer has been destroyed');
    return watchVideo(this, video, canvas, (ms, width, height) => {
      if (canvas.width !== width) canvas.width = width;
      if (canvas.height !== height) canvas.height = height;
      if (options.region && !options.onVideo) return this.drawRegion(canvas, ms);
      return this.draw(canvas, ms, options.onVideo ? video : null);
    }, options);
  }

  destroy() {
    if (!this.handle) return;
    this.detach?.();
    this.setBackground(null);
    const m = this.m;
    m._vmod_destroy(this.handle);
    m._free(this.scratch);
    m._free(this.frame);
    m.vmodGpu?.destroy();
    m.vmodGpu = null;
    m.PThread?.terminateAllThreads();
    this.surface = null;
    this.handle = this.frame = this.scratch = this.capacity = 0;
  }
}

export async function createRenderer({ moduleOptions, gpu = 'off', fonts, pictures, defaultFont, script } = {}) {
  // Emscripten augments the options object. Each stream must keep its own
  // heap and WebGL context even if many players reuse one options object.
  const config = { ...moduleOptions };
  if (config.wasmBinary) {
    config.wasmBinary = bytes(config.wasmBinary);
    // A bundled module may have an opaque blob: URL with no base path.
    // Emscripten resolves a file name even when the binary is in memory.
    config.locateFile ??= path => path;
  }
  const renderer = new Renderer(await init(config));
  try {
    if (fonts) for (const [name, data] of Object.entries(fonts)) renderer.addFont(name, data);
    if (pictures) for (const [name, data] of Object.entries(pictures)) renderer.addPNG(name, data);
    if (defaultFont) renderer.setDefaultFont(defaultFont);
    if (script != null) renderer.load(script);
    if (gpu !== 'off') renderer.setGPU(gpu);
    return renderer;
  } catch (e) {
    renderer.destroy();
    throw e;
  }
}
