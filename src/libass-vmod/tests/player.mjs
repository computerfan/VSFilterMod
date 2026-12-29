// Exercise scheduling with a controllable media clock. Real decoding and
// canvas presentation are covered separately by browser.py.
import assert from 'node:assert/strict';
import { resolve } from 'node:path';
import { pathToFileURL } from 'node:url';
import { setImmediate as drain } from 'node:timers/promises';

const { watchVideo, present } = await import(pathToFileURL(resolve(process.argv[2], 'player.mjs')));
{
  // An independent full-surface reference for overlapping, shrinking,
  // disjoint and empty regions, including a change from full video.
  const width = 37, height = 19;
  const pixels = new Uint8ClampedArray(width*height*4).fill(255);
  let cleared = 0;
  const canvas = {
    width, height, getContext() { return this; }, save() {}, restore() {}, resetTransform() {},
    clearRect(x, y, w, h) {
      cleared += w*h;
      for (let r=y; r<y+h; ++r) pixels.fill(0, (r*width+x)*4, (r*width+x+w)*4);
    },
    putImageData({ data, width: w, height: h }, x, y) {
      for (let r=0; r<h; ++r)
        pixels.set(data.subarray(r*w*4, (r+1)*w*4), ((r+y)*width+x)*4);
    },
  };
  const original = globalThis.ImageData;
  globalThis.ImageData = class {
    constructor(data, width, height) { Object.assign(this, { data, width, height }); }
  };
  try {
    for (let i=0; i<320; ++i) {
      if (i%41===0)
        present(canvas, { width, height, data: new Uint8ClampedArray(pixels.length).fill(128) });
      const left = i*23%width, top = i*11%height;
      const w = i%17 ? 1+(i*13)%(width-left) : 0;
      const h = w ? 1+(i*3)%(height-top) : 0;
      const bounds = { left, top, right: left+w, bottom: top+h };
      const buffer = i%2 ? new SharedArrayBuffer(w*h*4) : new ArrayBuffer(w*h*4);
      const data = new Uint8ClampedArray(buffer);
      const expected = new Uint8ClampedArray(pixels.length);
      for (let r=0; r<h; ++r) {
        for (let c=0; c<w; ++c)
          if ((r+c+i)%4) data.fill(255, (r*w+c)*4, (r*w+c+1)*4);
        expected.set(data.subarray(r*w*4, (r+1)*w*4), ((r+top)*width+left)*4);
      }
      const frame = { width, height, bounds, data, stride: w*4 };
      present(canvas, frame);
      assert.deepEqual(pixels, expected);
      cleared = 0;
      present(canvas, frame);
      assert.equal(cleared, 0);
    }
  } finally {
    if (original) globalThis.ImageData = original;
    else delete globalThis.ImageData;
  }
}
class Video extends EventTarget {
  videoWidth = 320;
  videoHeight = 180;
  currentTime = 1;
  readyState = 4;
  paused = false;
  seeking = false;
  callbacks = new Map();
  serial = 0;
  requestVideoFrameCallback(fn) {
    this.callbacks.set(this.serial, fn);
    return this.serial++;
  }
  cancelVideoFrameCallback(id) { this.callbacks.delete(id); }
  next() {
    assert.equal(this.callbacks.size, 1);
    const [[id, callback]] = this.callbacks;
    this.callbacks.delete(id);
    return callback;
  }
  tick(pts) { this.next()(0, { mediaTime: pts }); }
  send(type) { this.dispatchEvent(new Event(type)); }
}

{
  // Upstream CSRI rounds to the nearest tick. A double slightly below a
  // millisecond boundary must not delay the first visible subtitle frame.
  const video = new Video(), painted = [], notified = [];
  video.currentTime = 1.001;
  const stop = watchVideo({}, video, null, ms => { painted.push(ms); return {}; }, {
    offsetMs: -20, onFrame: (_, ms) => notified.push(ms),
  });
  video.tick(1001 / 24000);
  video.tick(1.001);
  video.tick(0.00000005);
  video.tick(-0.00000005);
  video.currentTime = 0.125;
  video.send('seeked');
  video.paused = true;
  video.currentTime = 1.001;
  video.send('pause');
  assert.deepEqual(painted, [1001, 41.7083, 1001, 0.0001, -0.0001, 125, 1001].map(t => t - 20));
  assert.deepEqual(notified, painted);
  stop();
}

{
  const video = new Video(), owner = {}, output = [], errors = [], jobs = [];
  const render = (ms, w, h, current) => new Promise((resolve, reject) => {
    jobs.push({ ms, w, h, current, resolve, reject });
  });
  const stop = watchVideo(owner, video, null, render, {
    offsetMs: -20,
    onFrame: (_, t) => output.push(t),
    onError: error => errors.push(error.message),
  });
  assert.equal(jobs.length, 1);
  assert.equal(jobs[0].ms, 980);
  video.currentTime = 8;
  video.tick(1.125);
  video.tick(1.75);
  assert.equal(jobs.length, 1);
  jobs[0].resolve({});
  await drain();
  assert.equal(jobs.length, 2);
  assert.equal(jobs[1].ms, 1730, 'must coalesce on the latest mediaTime');
  // Setting currentTime sets seeking before the queued seeking event runs.
  video.seeking = true;
  assert.equal(jobs[1].current(), false);
  jobs[1].resolve({});
  await drain();
  assert.deepEqual(output, [980]);
  const staleTick = video.next();
  video.send('seeking');
  video.seeking = false;
  video.currentTime = 0.125;
  video.send('seeked');
  assert.equal(jobs[2].ms, 105);
  staleTick(0, { mediaTime: 999 });
  assert.equal(video.callbacks.size, 1, 'a late callback duplicated the video clock');
  video.videoWidth = 640;
  assert.equal(jobs[2].current(), false);
  video.send('resize');
  jobs[2].reject(new Error('superseded'));
  await drain();
  assert.equal(jobs[3].w, 640);
  jobs[3].resolve({});
  await drain();
  assert.deepEqual(output, [980, 105]);
  assert.deepEqual(errors, []);
  video.tick(0.5);
  stop();
  stop();
  jobs[4].resolve({});
  await drain();
  video.send('loadeddata');
  assert.deepEqual(output, [980, 105]);
  assert.equal(video.callbacks.size, 0);
  assert.equal(owner.detach, null);
}

{
  const video = new Video(), owner = {}, times = [];
  video.paused = true;
  const paint = ms => { times.push(ms); return {}; };
  const stop = watchVideo(owner, video, null, paint);
  video.currentTime = 3.125;
  video.readyState = 1;
  video.send('seeked');
  assert.deepEqual(times, [1000]);
  video.readyState = 3;
  video.send('canplay');
  video.send('canplay');
  assert.deepEqual(times, [1000, 3125]);
  owner.onTrackChange();
  owner.onTrackChange();
  await drain();
  assert.deepEqual(times, [1000, 3125, 3125]);
  assert.equal(video.callbacks.size, 0);
  owner.onTrackChange();
  stop();
  await drain();
  assert.equal(times.length, 3, 'a queued redraw survived detach');
  const errors = [];
  watchVideo(owner, video, null, async () => { throw new Error('decode'); },
    { onError: e => errors.push(e.message) });
  await drain();
  video.send('pause');
  assert.deepEqual(errors, ['decode']);
  assert.equal(owner.detach, null);
}

{
  const owner = {}, video = new Video(), times = [];
  video.requestVideoFrameCallback = undefined;
  const clock = new Video();
  globalThis.requestAnimationFrame = fn => clock.requestVideoFrameCallback(fn);
  globalThis.cancelAnimationFrame = id => clock.cancelVideoFrameCallback(id);
  const stop = watchVideo(owner, video, null, ms => { times.push(ms); return {}; });
  video.currentTime = 2.75;
  clock.next()(9876);
  assert.deepEqual(times, [1000,2750]);
  video.paused = true;
  video.send('pause');
  assert.equal(clock.callbacks.size, 0);
  stop();
}
{
  // A frame advances while the decoder has no readable pixels. The retry
  // must never send the new picture to the worker with the earlier PTS.
  const { createWorkerRenderer } = await import(pathToFileURL(resolve(process.argv[2], 'worker.mjs')));
  const video = new Video(), sent = [], closed = [], errors = [];
  video.localName = 'video';
  let ready = false;
  const unavailable = () => { throw new DOMException('Decoding', 'InvalidStateError'); };
  globalThis.VideoFrame = class { constructor() { unavailable(); } };
  globalThis.createImageBitmap = async element => {
    if (!ready) unavailable();
    const time = element.currentTime;
    return { time, close() { closed.push(time); } };
  };
  globalThis.Worker = class {
    postMessage({ id, action, args }) {
      if (action === 'video') sent.push([args[0], args[3].time]);
      // Only observe the request. Real worker replies and presentation
      // are exercised by browser.py.
      if (action === 'init') queueMicrotask(() => this.onmessage({ data: { id, canCapture: true } }));
    }
    terminate() {}
  };
  const renderer = await createWorkerRenderer();
  try {
    renderer.attach(video, null, { onVideo: true, onError: error => errors.push(error) });
    await Promise.resolve();
    ready = true;
    video.currentTime = 1.5;
    const callbacks = Array.from(video.callbacks.values());
    video.callbacks.clear();
    assert.equal(callbacks.length, 2, 'expected video clock and capture retry');
    for (const tick of callbacks) tick(0, { mediaTime: 1.5 });
    await drain();
    assert.deepEqual(errors, []);
    assert.deepEqual(sent, [[1500, 1.5]]);
  } finally {
    renderer.destroy();
    await drain();
  }
  assert.deepEqual(closed, [1.5]);
  assert.deepEqual(errors, []);
}
console.log('Player clock, backpressure, seeks, capture retries, late callbacks, pause, resize and detach passed');
