// Whole frames on the GPU (web/frame.mjs): against the CPU's, as pixels, as bitmaps and on each kind of canvas. The shaders have
// no 64-bit numbers, so soft light may be a few levels off. What does not stay on the GPU has to come back complete.
import { createRenderer } from './libass-vmod.mjs';
import { createWorkerRenderer } from './worker.mjs';

const most = 3; // levels
function check(ok, message) {
  if (!ok) throw new Error(message);
}

const head = `[Script Info]
ScriptType: v4.00+
VmoeASS: 1.1
PlayResX: 960
PlayResY: 540
LayoutResX: 960
LayoutResY: 540
vmoe tag my~haze: on layer over; reach = 60; amount = 0.5 in 0..1
vmoe formula my~haze: out = rgba(0.2, 0.5, 0.9, amount * smoothstep(0.35, 0.65, noise(x / 40, y / 40, 3)) * exp(-max(sdf(x, y), 0) / 20))
vmoe tag my~shift: on layer behind; reach = 40; move = 6 in 0..40
vmoe formula my~shift: v = video(x + move, y); out = rgba(v.r, v.g, v.b, 0.8 * exp(-max(sdf(x, y), 0) / 15))

[V4+ Styles]
Format: Name, Fontname, Fontsize, PrimaryColour, SecondaryColour, OutlineColour, BackColour, Bold, Italic, Underline, StrikeOut, ScaleX, ScaleY, Spacing, Angle, BorderStyle, Outline, Shadow, Alignment, MarginL, MarginR, MarginV, Encoding
Style: Default,Any,90,&H0060C0FF,&H000000FF,&H00402010,&H80000000,0,0,0,0,100,100,0,0,1,3,2,5,0,0,0,1

[Events]
Format: Layer, Start, End, Style, Name, MarginL, MarginR, MarginV, Effect, Text
`;
const line = (text, layer = 0) => `Dialogue: ${layer},0:00:01.00,0:00:05.00,Default,,0,0,0,,${text}\n`;
const glow = String.raw`\bloom(30,1.4)`;
// name, lines, does it stay on the GPU
const cases = [
  ['words', line(String.raw`{\pos(480,200)\t(\frz20)}Whole frame`) + line(String.raw`{\pos(500,260)\1a&H60&\blur6\kf200}another`), true],
  ['glows', line(String.raw`{\pos(480,200)${glow}}Glow`) + line(String.raw`{\pos(500,240)\bloom(60,0.8)\1c&HFF8040&}over it`, 1), true],
  ['rays', line(String.raw`{\pos(480,300)\rays(1.2,2.5,3,480,120)\shad0}Rays`), true],
  ['dither', line(String.raw`{\pos(480,270)\dither1\blur30\bord0\shad0\fs260}O`) + line(String.raw`{\pos(480,270)${glow}}on top`, 1), true],
  ['glass', line(String.raw`{\pos(420,240)\fs140}behind`) + line(String.raw`{\pos(480,270)\glass(8,1.3,6)\bord0\shad0\fs200}8`, 1), true],
  ['modes', line(String.raw`{\pos(480,260)\fs200}MODE`) + line(String.raw`{\pos(440,250)\blend(scr)\1c&H40C020&\bord0}screen`, 1) +
    line(String.raw`{\pos(520,300)\blend(mult)\1c&H40C0F0&\bord0}times`, 2), null],
  ['card', `Dialogue: 0,0:00:01.00,0:00:05.00,Default,,0,0,0,,{\\camera\\dof(900,40)\\shutter(180)}\n` + line(String.raw`{\pos(480,270)\3d\fry40\frx20\t(\fry-60)${glow}}Card`), null],
  ['layer', line(String.raw`{\pos(480,200)\~my~haze(0.6)}Haze`) + line(String.raw`{\pos(480,330)${glow}}after it`, 1), true],
  ['reads', line(String.raw`{\pos(480,200)}below`) + line(String.raw`{\pos(480,240)\~my~shift(9)}Shift`, 1), false],
];
const w = 960, h = 540, times = [1040, 2500, 4200];

function full({ data, bounds: b }) {
  const out = new Uint8Array(4 * w * h), row = 4 * (b.right - b.left);
  for (let y = b.top, at = 0; y < b.bottom; y++, at += row) out.set(data.subarray(at, at + row), 4 * (y * w + b.left));
  return out;
}
// as they look over black and over white; a: straight, b: straight or as a canvas gives it
function worst(a, b) {
  let most = 0, painted = false;
  for (let i = 0; i < a.length; i += 4) {
    painted ||= a[i + 3] > 0;
    if (!a[i + 3] && !b[i + 3]) continue;
    const p = a[i + 3] / 255, q = b[i + 3] / 255;
    for (let c = i; c < i + 3; c++) {
      const over = Math.abs(a[c] * p - b[c] * q);
      most = Math.max(most, over, Math.abs(a[c] * p - b[c] * q + 255 * (q - p)));
    }
  }
  return { most, painted };
}
// Light is rounded with a pattern of 4 x 4 pixels, and light that the GPU has worked out for a frame of the CPU has 10 or 11 bits.
// Where many glows lie on one another the same pixels tip over each time, but the mean of the pattern stays
function means(a) {
  const out = new Float32Array(w * h / 4);
  for (let y = 0; y < h - h % 4; y++)
    for (let x = 0; x < w; x++)
      for (let c = 0, i = 4 * (y * w + x), to = 4 * ((y >> 2) * (w >> 2) + (x >> 2)); c < 4; c++)
        out[to + c] += (c < 3 ? a[i + c] * a[i + 3] / 255 : a[i + 3]) / 16;
  return out;
}
const surface = new OffscreenCanvas(w, h), reader = surface.getContext('2d', { willReadFrequently: true });
function pixels(image, { left, top } = { left: 0, top: 0 }) {
  reader.clearRect(0, 0, w, h);
  if (image) reader.drawImage(image, left, top);
  return reader.getImageData(0, 0, w, h).data;
}

export async function checkFrames(options) {
  const stats = {}, cpu = await createRenderer(options);
  const worker = await createWorkerRenderer({ ...options, gpu: 'webgpu', wholeFrames: true });
  try {
    check(['light', 'frames'].every(k => worker.info.gpuFeatures.includes(k)), 'No whole frames: ' + JSON.stringify(worker.info));
    const video = new Uint8Array(4 * w * h);
    for (let i = 0; i < video.length; i++) video[i] = (i & 3) === 3 ? 255 : 40 + (i >> 9) % 160;
    for (const [name, events, stays] of cases) {
      cpu.load(head + events);
      await worker.load(head + events);
      let off = 0, kept = 0;
      check(!cpu.info.warning, name + ': ' + cpu.info.warning);
      for (const t of times) {
        const want = cpu.renderRegion(t, w, h, { copy: true }), ref = full(want);
        const back = await worker.renderRegion(t, w, h);
        check(back.data && !back.activity.gpuFrame, name + ': pixels were asked for');
        const shown = await worker.renderRegion(t, w, h, { bitmap: true });
        check(!shown.data && shown.bitmap, name + ': a bitmap was asked for');
        check(shown.bitmap.width === shown.bounds.right - shown.bounds.left && shown.bitmap.height === shown.bounds.bottom - shown.bounds.top,
          name + ': the size of the bitmap');
        kept += shown.activity.gpuFrame;
        const got = [worst(ref, full(back)), worst(ref, pixels(shown.bitmap, shown.bounds))];
        shown.bitmap.close();
        const film = cpu.render(t, w, h, { background: video, copy: true }), other = await worker.render(t, w, h, { background: video });
        got.push(worst(film.data, other.data));
        check(got[0].painted, name + ': nothing to see at ' + t);
        off = Math.max(off, ...got.map(g => g.most));
        check(off <= most, `${name} at ${t}: ${got.map(g => g.most.toFixed(1)).join(', ')} levels off`);
      }
      if (stays !== null) check(kept === (stays ? times.length : 0), `${name}: ${kept} of ${times.length} frames stayed on the GPU`);
      stats[name] = [kept, +off.toFixed(1)];
    }
    const empty = await worker.renderRegion(9000, w, h, { bitmap: true });
    check(empty.bitmap === null && empty.bounds.left === empty.bounds.right, 'An empty frame has a bitmap');
    check(!worker.info.fallbacks && !worker.info.gpuError, 'Whole frames failed: ' + JSON.stringify(worker.info));
    stats.canvases = await checkCanvases(worker, cpu);
  } finally { worker.destroy(); }
  try {
    stats.choice = await checkChoice(options, cpu);
    stats.lost = await checkLoss(cpu, options);
  } finally { cpu.destroy(); }
  return stats;
}

// The same frames on the canvases that a worker can have, and on one of the page
async function checkCanvases(worker, cpu) {
  const [, events] = cases.find(c => c[0] === 'glows'), out = [];
  const plain = head + line(String.raw`{\pos(200,100)}small`).replaceAll('0:00:05', '0:00:03');
  for (const accelerated of [false, true, 'webgpu']) {
    const canvas = document.createElement('canvas');
    canvas.width = w;
    canvas.height = h;
    document.body.append(canvas);
    await worker.setCanvas(canvas.transferControlToOffscreen(), { accelerated });
    let off = 0;
    for (const [script, t] of [[head + events, 1500], [plain, 1500], [plain, 4000], [head + events, 2500]]) {
      cpu.load(script);
      await worker.load(script);
      const frame = await worker.present(t, w, h);
      check(!('data' in frame) && !('bitmap' in frame), 'present gave pixels');
      check(frame.activity.gpuFrame === (script !== plain || t < 3000), 'A frame did not stay on the GPU');
      for (let i = 0; i < 3; i++) await new Promise(requestAnimationFrame);
      const got = worst(full(cpu.renderRegion(t, w, h)), pixels(canvas));
      check(got.most <= most, `${worker.presentation} at ${t}: ${got.most.toFixed(1)} levels off`);
      off = Math.max(off, got.most);
    }
    out.push([worker.presentation, +off.toFixed(1)]);
    canvas.remove();
  }
  await worker.setCanvas(null);
  const canvas = new OffscreenCanvas(w, h);
  for (const [script, t] of [[plain, 1500], [head + events, 1500], [plain, 2000]]) {
    cpu.load(script);
    await worker.load(script);
    const frame = await worker.drawRegion(canvas, t);
    check(!frame.data && !('bitmap' in frame), 'drawRegion kept its bitmap');
    const got = worst(full(cpu.renderRegion(t, w, h)), pixels(canvas));
    check(got.most <= most, `drawRegion at ${t}: ${got.most.toFixed(1)} levels off`);
  }
  return out;
}

// By itself the GPU is only tried on frames that are heavy, and a script of light ones never makes its shaders
async function checkChoice(options, cpu) {
  const worker = await createWorkerRenderer({ ...options, gpu: 'webgpu' });
  try {
    const count = { light: 0, heavy: 0 };
    for (const [name, events] of [['light', line('.')], ['heavy', cases.map(c => c[1]).slice(0, 5).join('')]]) {
      cpu.load(head + events);
      await worker.load(head + events);
      // (which of the two is faster for the heavy one is up to this computer)
      for (let i = 0; i < (name === 'light' ? 20 : 120) && count[name] < 12; i++) {
        const t = 1040 + 21 * i, frame = await worker.renderRegion(t, w, h, { bitmap: true });
        count[name] += frame.activity.gpuFrame;
        if (i % 13 === 0 || frame.activity.gpuFrame && count[name] === 9) {
          const a = means(full(cpu.renderRegion(t, w, h))), b = means(pixels(frame.bitmap, frame.bounds));
          const off = a.reduce((m, v, i) => Math.max(m, Math.abs(v - b[i])), 0);
          check(off <= 1.5, `${name} at ${t}: ${off.toFixed(2)} levels off`);
        }
        frame.bitmap?.close();
      }
    }
    check(!count.light, count.light + ' light frames went to the GPU');
    await worker.setGPU('off');
    const frame = await worker.renderRegion(1500, w, h, { bitmap: true });
    check(frame.bitmap && !frame.activity.gpuFrame, 'A bitmap needs no GPU');
    frame.bitmap.close();
    return count;
  } finally { worker.destroy(); }
}

// The device goes in the middle of a script: the frame is drawn by the CPU
async function checkLoss(cpu, options) {
  const { WebGPUCoverage } = await import('./webgpu.mjs'), r = await createRenderer(options);
  try {
    const gpu = await WebGPUCoverage.create(r.m), script = head + cases[1][1];
    gpu.frame.use = true;
    r.selectGPU(2, () => gpu).load(script);
    cpu.load(script);
    await r.renderRegion(1500, w, h);
    check(gpu.frame.frames === 1, 'The frame was not drawn by the GPU');
    gpu.device.destroy();
    await gpu.device.lost;
    const got = worst(full(cpu.renderRegion(2500, w, h)), full(await r.renderRegion(2500, w, h)));
    check(!got.most && got.painted && r.info.fallbacks === 1 && r.info.gpu === 'CPU', 'Lost device: ' + got.most + ' ' + JSON.stringify(r.info));
    return true;
  } finally { r.destroy(); }
}
