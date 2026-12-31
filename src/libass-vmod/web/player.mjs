// Playback helpers shared by synchronous and worker-backed renderers.
export class VmodError extends Error {
  constructor(message, code) {
    super(message);
    this.name = 'VmodError';
    this.code = code;
  }
}

export function validateFrame(timeMs, width, height) {
  if (!Number.isInteger(width) || !Number.isInteger(height) ||
      width <= 0 || height <= 0 || width > 16777216 || height > 131072 ||
      width * height > 268435456 || !Number.isFinite(timeMs))
    throw new RangeError('Invalid frame size or timestamp');
}

// Keep source pixels off the presentation canvas. A cross-origin frame can
// taint the capture surface, so release it if reading the pixels fails.
export class VideoSurface {
  read(source, width, height) {
    const canvas = this.canvas ??= typeof OffscreenCanvas === 'function'
      ? new OffscreenCanvas(width, height) : document.createElement('canvas');
    if (canvas.width !== width) canvas.width = width;
    if (canvas.height !== height) canvas.height = height;
    const g = canvas.getContext('2d', { willReadFrequently: true });
    if (!g) throw new Error('A 2D canvas is required');
    try {
      g.globalCompositeOperation = 'copy';
      g.drawImage(source, 0, 0, width, height);
      return g.getImageData(0, 0, width, height).data;
    } catch (error) {
      this.canvas = null;
      throw error;
    }
  }
}

// Only use this path on a dedicated subtitle canvas. Erase the last
// overlay even when the replacement is empty, clipped or in a new place.
const previous = new WeakMap();
const staging = new WeakMap();
function canvasPixels(canvas, pixels) {
  // ImageData cannot borrow a SharedArrayBuffer. Reuse a local view for
  // putImageData, which consumes it before the next frame is processed.
  if (!pixels.length || typeof SharedArrayBuffer !== 'function' ||
      !(pixels.buffer instanceof SharedArrayBuffer)) return pixels;
  const n = pixels.length;
  if (n > 16 * 1024 * 1024) return pixels.slice();
  let data = staging.get(canvas);
  if (!data || data.length < n) {
    data = new Uint8ClampedArray(Math.ceil(n / 262144) * 262144);
    staging.set(canvas, data);
  }
  data.set(pixels);
  return data.subarray(0, n);
}

export function present(canvas, frame) {
  const g = canvas.getContext('2d');
  if (!g) throw new Error('A 2D canvas is required');
  const { width, height, bounds: b } = frame;
  if (canvas.width !== width) canvas.width = width;
  if (canvas.height !== height) canvas.height = height;
  if (frame.bitmap !== undefined) {
    // A picture from the GPU's memory
    g.save();
    g.resetTransform();
    g.globalAlpha = 1;
    g.globalCompositeOperation = 'copy'; // (nothing of the last frame is left)
    if (frame.bitmap) g.drawImage(frame.bitmap, b.left, b.top);
    else g.clearRect(0, 0, width, height);
    g.restore();
    previous.set(canvas, { ...b });
    return;
  }
  const data = canvasPixels(canvas, frame.data);
  if (frame.stride == null) {
    previous.delete(canvas);
    g.putImageData(new ImageData(data, width, height), 0, 0);
    return;
  }
  const old = previous.get(canvas) ?? { left: 0, top: 0, right: width, bottom: height };
  // putImageData replaces transparent pixels too. Only erase the parts
  // of the previous subtitle that the new rectangle will not overwrite.
  const l = Math.max(old.left, b.left), r = Math.min(old.right, b.right);
  const t = Math.max(old.top, b.top), d = Math.min(old.bottom, b.bottom);
  if (old.left < old.right && old.top < old.bottom &&
      (!data.length || l > old.left || r < old.right || t > old.top || d < old.bottom)) {
    g.save();
    g.resetTransform();
    const w = old.right - old.left;
    if (!data.length || r <= l || d <= t) {
      g.clearRect(old.left, old.top, w, old.bottom - old.top);
    } else {
      if (t > old.top) g.clearRect(old.left, old.top, w, t - old.top);
      if (d < old.bottom) g.clearRect(old.left, d, w, old.bottom - d);
      if (l > old.left) g.clearRect(old.left, t, l - old.left, d - t);
      if (r < old.right) g.clearRect(r, t, old.right - r, d - t);
    }
    g.restore();
  }
  if (data.length) {
    const patch = new ImageData(data, b.right - b.left, b.bottom - b.top);
    g.putImageData(patch, b.left, b.top);
  }
  previous.set(canvas, { ...b });
}

// One render at a time. If drawing falls behind, keep only the latest
// presentation timestamp. A seek or detach invalidates frames in flight.
export function watchVideo(owner, video, canvas, paint, options = {}) {
  const { offsetMs = 0, onFrame, onError } = options;
  if (!Number.isFinite(offsetMs)) throw new RangeError('Invalid time offset');
  owner.detach?.();
  const videoClock = typeof video.requestVideoFrameCallback === 'function';
  let clock, pending, stopped = false, busy = false, waiting = false, generation = 0;
  const cancel = () => {
    const ticket = clock;
    if (!ticket) return;
    clock = null;
    clearTimeout(ticket.timer);
    if (videoClock) video.cancelVideoFrameCallback?.(ticket.id);
    else cancelAnimationFrame(ticket.id);
  };
  const invalidate = () => {
    ++generation;
    pending = undefined;
    waiting = false;
    cancel();
  };
  const stop = () => {
    if (stopped) return;
    stopped = true;
    invalidate();
    for (const [name, fn] of listeners) video.removeEventListener(name, fn);
    if (owner.detach === stop) owner.detach = owner.onTrackChange = null;
  };
  const failure = error => {
    stop();
    if (onError) onError(error);
    else throw error;
  };
  const request = time => {
    if (stopped || video.seeking) return;
    const { videoWidth: width, videoHeight: height } = video;
    waiting = !width || !height || video.readyState < 2;
    if (waiting) return;
    if (busy) {
      pending = time;
      return;
    }
    // Follow CSRI's conversion from media seconds to whole 100 ns ticks
    // before applying the host's millisecond offset. Direct render(ms)
    // still accepts the original fractional millisecond timestamp.
    const ticks = time * 10000000;
    const ms = Math.sign(ticks) * Math.round(Math.abs(ticks)) / 10000 + offsetMs;
    const epoch = generation;
    // The element can already be seeking or resized before its event runs.
    const current = () => !stopped && epoch === generation && !video.seeking &&
      width === video.videoWidth && height === video.videoHeight;
    const notify = frame => {
      if (!current() || !frame || !onFrame) return;
      // A host may discard expired packets from inside onFrame. Do not
      // start a paused redraw loop for updates originating in this callback.
      const redraw = owner.onTrackChange;
      owner.onTrackChange = null;
      try { onFrame(frame, ms); }
      finally { if (owner.detach === stop) owner.onTrackChange = redraw; }
    };
    try {
      // A decoder retry has not captured its picture yet. Once there is
      // a newer video time, only retry for that time. Already captured
      // frames may still finish while a newer frame waits its turn.
      const latest = () => current() && pending == null;
      const result = paint(ms, width, height, current, latest);
      if (typeof result?.then !== 'function') return notify(result);
      busy = true;
      result.then(notify).catch(e => { if (current()) failure(e); }).finally(() => {
        busy = false;
        if (pending != null) {
          const next = pending;
          pending = undefined;
          request(next);
        }
      });
    } catch (error) { failure(error); }
  };
  const schedule = (first = false) => {
    if (stopped || clock || video.seeking || (!first && (video.paused || video.ended))) return;
    const ticket = clock = {};
    const tick = (_, frame) => {
      // A callback already queued by the browser may outlive cancellation.
      if (clock !== ticket) return;
      clearTimeout(ticket.timer);
      clock = null;
      request(!video.paused && Number.isFinite(frame?.mediaTime) ? frame.mediaTime : video.currentTime);
      schedule();
    };
    ticket.id = videoClock ? video.requestVideoFrameCallback(tick) : requestAnimationFrame(tick);
    // A paused decoder may already have pixels without ever presenting its
    // first frame. Try reading them without advancing the player's clock.
    if (first) ticket.timer = setTimeout(() => {
      if (clock !== ticket) return;
      cancel();
      request(video.currentTime);
      schedule();
    }, 50);
  };
  const update = () => {
    invalidate();
    if (videoClock && options.onVideo && !video.seeking && video.readyState >= 2 &&
        video.getVideoPlaybackQuality?.().totalVideoFrames === 0) return schedule(true);
    request(video.currentTime);
    schedule();
  };
  const empty = () => {
    invalidate();
    previous.delete(canvas);
    canvas.getContext('2d')?.clearRect(0, 0, canvas.width, canvas.height);
  };
  const listeners = [
    ['loadeddata', update], ['resize', update], ['seeking', invalidate], ['seeked', update],
    ['canplay', () => { if (waiting) update(); }],
    ['pause', update], ['play', () => schedule()], ['emptied', empty],
  ];
  owner.detach = stop;
  owner.onTrackChange = () => {
    if (stopped || !video.paused || video.seeking) return;
    // Coalesce synchronous edits. In particular, do not re-enter a direct
    // renderer while it still owns a temporary input allocation.
    invalidate();
    const epoch = generation;
    queueMicrotask(() => { if (epoch === generation) update(); });
  };
  for (const [name, fn] of listeners) video.addEventListener(name, fn);
  update();
  return stop;
}
