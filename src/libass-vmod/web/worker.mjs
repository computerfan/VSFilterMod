import { VideoSurface, VmodError, validateFrame, present, watchVideo } from './player.mjs';

export { VmodError };

function exception({ name, message, code }) {
  if (name === 'VmodError') return new VmodError(message, code);
  if (name === 'TypeError') return new TypeError(message);
  if (name === 'RangeError') return new RangeError(message);
  const error = new Error(message);
  error.name = name || 'Error';
  return error;
}

// A decoded frame may arrive between two retries. A paused player can
// also expose pixels without firing a presentation callback.
function waitForPixels(video, delay) {
  return new Promise(resolve => {
    let id;
    const done = () => {
      clearTimeout(timer);
      if (id != null) video.cancelVideoFrameCallback?.(id);
      resolve();
    };
    const timer = setTimeout(done, delay);
    id = video.requestVideoFrameCallback?.(done);
  });
}

// Some Chromium versions fire loadeddata before VideoFrame can capture
// the first decoded picture. The image bitmap path is also available in
// browsers that do not expose WebCodecs. Preserve origin security errors.
async function capture(video, current) {
  if (video.localName !== 'video') return createImageBitmap(video);
  for (let attempt = 0; current(); attempt++) {
    if (typeof VideoFrame === 'function') {
      try { return new VideoFrame(video); }
      catch (e) { if (e.name !== 'InvalidStateError' && e.name !== 'NotSupportedError') throw e; }
    }
    try { return await createImageBitmap(video); }
    catch (e) {
      if (e.name !== 'InvalidStateError' || attempt >= 12 || video.error) throw e;
      // A new decoder may take longer than the first five refreshes to
      // produce a picture. Retry only the transient empty-frame error.
      await waitForPixels(video, Math.min(128, 16 * (attempt + 1)));
    }
  }
}

// One worker per subtitle stream. Only setCanvas transfers a drawing
// surface. Normal draw and attach calls keep the player's canvas local.
class WorkerRenderer {
  constructor(worker) {
    this.worker = worker;
    this.pending = new Map();
    this.next = 0;
    this.presentation = null;
    worker.onmessage = ({ data: { id, error, info, frame, canCapture, presentation } }) => {
      const request = this.pending.get(id);
      if (!request) return;
      this.pending.delete(id);
      if (error) request.reject(exception(error));
      else {
        if (canCapture != null) this.canCapture = canCapture && typeof createImageBitmap === 'function';
        if (presentation !== undefined) this.presentation = presentation;
        this.info = info;
        request.resolve(frame);
      }
    };
    worker.onerror = event => {
      event.preventDefault();
      this.close(new Error(event.message || 'Could not load the libass-vmod worker'));
    };
    worker.onmessageerror = () => this.close(new Error('Cannot read worker response'));
  }

  request(action, args, transfer = []) {
    return new Promise((resolve, reject) => {
      if (!this.worker) throw new Error('Renderer has been destroyed');
      const id = ++this.next;
      this.worker.postMessage({ id, action, args }, transfer);
      this.pending.set(id, { resolve, reject });
    });
  }

  async set(action, args) {
    const redraw = this.onTrackChange;
    await this.request(action, args);
    if (action !== 'setGPU' && redraw === this.onTrackChange) redraw?.();
    return this;
  }

  load(script) { return this.set('load', [script]); }
  addFont(name, source) { return this.set('addFont', [name, source]); }
  addPNG(name, source) { return this.set('addPNG', [name, source]); }
  setDefaultFont(family) { return this.set('setDefaultFont', [family]); }
  setVideo(fps, hdr) { return this.set('setVideo', [fps, hdr]); }
  push(packet, startMs, endMs) { return this.set('push', [packet, startMs, endMs]); }
  discard(throughMs) { return this.set('discard', [throughMs]); }
  setGPU(mode) { return this.set('setGPU', [mode]); }

  // Explicit opt-in. Never infer immutability from the identity of a
  // typed array: video decoders routinely refill the same buffer.
  async setBackground(pixels, width, height) {
    if (pixels === null) {
      await this.request('background', [null]);
    } else {
      validateFrame(0, width, height);
      if (!(pixels instanceof ArrayBuffer || ArrayBuffer.isView(pixels)))
        throw new TypeError('Expected an ArrayBuffer or a typed array');
      if (pixels.byteLength !== width * height * 4) throw new RangeError('Expected an RGBA video frame');
      // Snapshot only this view. The caller retains the original buffer,
      // including any padding outside a subarray or shared memory.
      const src = ArrayBuffer.isView(pixels)
        ? new Uint8Array(pixels.buffer, pixels.byteOffset, pixels.byteLength) : new Uint8Array(pixels);
      const data = src.slice();
      await this.request('background', [{ width, height, data }], [data.buffer]);
    }
    return this;
  }

  render(timeMs, width, height, options) {
    return this.request('render', [timeMs, width, height, options]);
  }

  renderRegion(timeMs, width, height, options) {
    return this.request('renderRegion', [timeMs, width, height, options]);
  }

  async setCanvas(canvas, { accelerated = false } = {}) {
    if (canvas !== null && (typeof OffscreenCanvas !== 'function' || !(canvas instanceof OffscreenCanvas)))
      throw new TypeError('Expected an OffscreenCanvas or null');
    await this.request('canvas', [canvas, accelerated === 'webgpu' ? accelerated : !!accelerated], canvas ? [canvas] : []);
    return this;
  }

  present(timeMs, width, height, { background = null } = {}) {
    return this.request('present', [timeMs, width, height, { background }]);
  }

  async paint(canvas, time, width, height, video, region, current, latest = current) {
    validateFrame(time, width, height);
    let frame;
    if (video && !this.canCapture) {
      // Some engines expose workers without OffscreenCanvas. Read just
      // the input here and transfer its buffer. All effects stay in Wasm
      // on the worker, and a transparent overlay never reads the video.
      const bitmap = video instanceof Blob || video instanceof ImageData ? await createImageBitmap(video) : null;
      try {
        if (!current()) return;
        const background = (this.surface ??= new VideoSurface()).read(bitmap || video, width, height);
        frame = await this.request('render', [time, width, height, { background }], [background.buffer]);
      } finally { bitmap?.close(); }
    } else if (video) {
      // Snapshot before waiting for the worker. A paused or fast-seeking
      // player can change the video's current frame between messages.
      const source = await capture(video, latest);
      if (!source) return;
      try {
        if (!current()) return;
        frame = await this.request('video', [time, width, height, source], [source]);
      } finally {
        source.close();
      }
    } else {
      frame = await (region ? this.renderRegion(time, width, height, { bitmap: 'kept' }) : this.render(time, width, height));
    }
    if (current()) present(canvas, frame);
    if (frame.bitmap !== undefined) {
      frame.bitmap?.close();
      delete frame.bitmap;
    }
    return frame;
  }

  draw(canvas, timeMs, video = null) {
    return this.paint(canvas, timeMs, canvas.width, canvas.height, video, false, () => !!this.worker);
  }

  drawRegion(canvas, timeMs) {
    return this.paint(canvas, timeMs, canvas.width, canvas.height, null, true, () => !!this.worker);
  }

  attach(video, canvas, options = {}) {
    if (!this.worker) throw new Error('Renderer has been destroyed');
    return watchVideo(this, video, canvas, (time, w, h, current, latest) =>
      this.paint(canvas, time, w, h, options.onVideo ? video : null, options.region !== false, current, latest),
    options);
  }

  close(error) {
    if (!this.worker) return;
    this.detach?.();
    this.worker.terminate();
    this.worker = null;
    this.surface = null;
    for (const request of this.pending.values()) request.reject(error);
    this.pending.clear();
  }

  destroy() { this.close(new Error('Renderer has been destroyed')); }
}

export async function createWorkerRenderer({ workerURL, workerType = 'module', wasmURL, ...options } = {}) {
  const config = { type: workerType, name: 'libass-vmod' };
  if (wasmURL) wasmURL = new URL(wasmURL, globalThis.document?.baseURI || location.href).href;
  const worker = workerURL ? new Worker(workerURL, config)
    : new Worker(new URL('./render-worker.mjs', import.meta.url), { type: 'module', name: 'libass-vmod' });
  const renderer = new WorkerRenderer(worker);
  try {
    return await renderer.set('init', [{ ...options, wasmURL }]);
  } catch (error) {
    renderer.destroy();
    throw error;
  }
}
