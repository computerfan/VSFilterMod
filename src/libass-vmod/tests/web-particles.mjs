// Use the same moving drawings as the native particle suite. A successful
// frame must both match the CPU and have run the expected compute passes.
import { createRenderer } from './libass-vmod.mjs';
import { createWorkerRenderer } from './worker.mjs';

function check(ok, message) {
  if (!ok) throw new Error(message);
}

function compare(a, b, name, background) {
  check(a.data.length && a.data.length === b.data.length && a.stride === b.stride &&
    Object.keys(a.bounds).every(k => a.bounds[k] === b.bounds[k]), name + ' particle bounds');
  const words = data => new Uint32Array(data.buffer, data.byteOffset, data.byteLength / 4);
  const x = words(a.data), y = words(b.data), bg = background && words(background);
  let painted = false;
  for (let i = 0; i < x.length; ++i) {
    if (x[i] !== y[i]) throw new Error(name + ' particle pixel ' + i + ': ' + x[i] + ' vs ' + y[i]);
    if (x[i] !== (bg ? bg[i] : 0)) painted = true;
  }
  check(painted, name + ' empty particle output');
}

// Seek from a borrowed, edited full region to particle-only frames on
// the same track. The GPU must see transparent input inside the crop.
async function checkAfterCover(cpu, direct, scale, WebGPUCoverage) {
  const script = scale + '\nDialogue: 0,0:00:03.00,0:00:04.00,Default,,0,0,0,,' +
    '{\\an7\\pos(0,0)\\bord0\\shad0\\1c&H6A3F2D&\\p1}m 0 0 l 1920 0 1920 1080 0 1080\n';
  const gpu = await WebGPUCoverage.create(direct.m);
  const w = 960, h = 540;
  try {
    cpu.load(script);
    direct.selectGPU(2, () => gpu).load(script);
    let passes = 0;
    for (const premultiplied of [false, true]) {
      for (const t of [3500, 750, 3250, 1250, 3710, 4000, 980]) {
        const a = cpu.renderRegion(t, w, h, { premultiplied });
        const b = await direct.renderRegion(t, w, h, { premultiplied });
        check(a.readsVideo === b.readsVideo, 'Particle video read at ' + t);
        if (t === 4000) {
          check(!a.data.length && !b.data.length && !b.stride &&
            Object.keys(a.bounds).every(k => a.bounds[k] === b.bounds[k]), 'Missing empty frame');
          continue;
        }
        compare(a, b, 'after cover ' + t);
        if (t < 3000) {
          check(b.activity.gpuPasses > 0, 'Missing particle dispatch at ' + t);
          passes += b.activity.gpuPasses;
        } else check(b.data.length === w*h*4, 'Incomplete particle cover');
        b.data.fill(179);
      }
    }
    check(!direct.info.fallbacks, 'GPU fallback after cover');
    return passes;
  } finally { direct.setGPU('off'); }
}

// Slanted edges can require more than eight distinct x and y coefficients.
// Require a real spill so replacing the whole run with CPU work cannot pass.
async function checkTall(cpu, direct, scale, WebGPUCoverage) {
  const script = scale.replaceAll('m 0 0 l 2 0 2 2 0 2 0 0', 'm 0 0 l 6 0 6 6 0 0')
    .replaceAll('\\blur1.5', '\\blur0.5');
  const gpu = await WebGPUCoverage.create(direct.m);
  try {
    cpu.load(script);
    direct.selectGPU(2, () => gpu).load(script);
    const run = gpu.particles.run.bind(gpu.particles);
    let spills = 0;
    gpu.particles.run = async (...args) => {
      const [heap, config, jobs] = args;
      const n = new Uint32Array(heap.buffer, config, 1)[0];
      const words = new Uint32Array(heap.buffer, jobs, n * gpu.particles.jobWords);
      for (let j = 6; j < words.length; j += gpu.particles.jobWords)
        if (words[j] !== 0) ++spills;
      return run(...args);
    };
    for (const t of [310, 466, 1050, 820, 400]) {
      const a = cpu.renderRegion(t, 960, 540);
      const b = await direct.renderRegion(t, 960, 540);
      compare(a, b, 'tall ' + t);
    }
    check(spills && !direct.info.fallbacks && direct.info.passes >= 6,
      'Tall particle dispatches ' + spills + ' ' + JSON.stringify(direct.info));
    return spills;
  } finally { direct.setGPU('off'); }
}

// A fresh snapshot at the same address must be uploaded again. A real
// lower layer makes the current surface different from the saved image.
async function checkStill(cpu, direct, plain, layered, WebGPUCoverage) {
  const gpu = await WebGPUCoverage.create(direct.m);
  const w = 971, h = 553, data = new Uint8Array(4*w*h);
  try {
    direct.selectGPU(2, () => gpu);
    const { particles } = gpu, queue = gpu.device.queue;
    const write = queue.writeBuffer.bind(queue);
    let uploads = 0;
    queue.writeBuffer = (target, ...args) => {
      if (target === particles.buffers[6]) ++uploads;
      return write(target, ...args);
    };
    const update = value => {
      for (let i = 0; i < data.length; ++i) data[i] = i*53 + value;
      direct.setBackground(data, w, h);
    };
    const render = async (t, expected) => {
      const a = cpu.render(t, w, h, { background: data });
      const b = await direct.render(t, w, h, { background: 'cached' });
      compare(a, b, 'still ' + t, data);
      check(b.activity.gpuPasses && !direct.info.fallbacks && uploads === expected,
        'Unexpected still uploads ' + uploads + ' at ' + t + ' ' + JSON.stringify(direct.info));
    };
    cpu.load(plain);
    direct.load(plain);
    update(5);
    await render(400, 1);
    await render(780, 1);
    update(130);
    await render(810, 2);
    await render(400, 2);
    cpu.load(layered);
    direct.load(layered);
    update(43);
    await render(1000, 2);
    cpu.load(plain);
    direct.load(plain);
    await render(1200, 3);
    direct.setBackground(null);
    update(139);
    await render(600, 4);
    return uploads;
  } finally {
    direct.setBackground(null);
    direct.setGPU('off');
  }
}

// After the initial three checks an unfamiliar shutter or background
// must still be verified before its pixels reach the caller.
async function checkLateRejection(cpu, direct, script, WebGPUCoverage, boundary) {
  const gpu = await WebGPUCoverage.create(direct.m);
  const w = 960, h = 540;
  try {
    // Make some translations fast enough for the half-shutter at a
    // movement boundary to cover at least a quarter of a pixel.
    if (boundary) script = script.split('\n').map((line, i) => i % 8 ? line : line
      .replace(/\\t\(\d+,2600,.*?\\p1/, '\\p1')
      .replace(/\\move\((\d+),(\d+),[^)]*\)/, (_, x, y) =>
        '\\move(' + [x, y, Number(x)+195, Number(y)+51, 330, 2800].join(',') + ')')).join('\n');
    cpu.load(script);
    direct.selectGPU(2, () => gpu).load(script);
    const run = gpu.particles.run.bind(gpu.particles);
    let calls = 0, damaged = 0;
    const shutters = [];
    gpu.particles.run = async (...args) => {
      const [heap, config, jobs, , , pixels] = args;
      const n = new Uint32Array(heap.buffer, config, 1)[0];
      const words = new Uint32Array(heap.buffer, jobs, n * gpu.particles.jobWords);
      let asymmetric = false;
      for (let j = 4; j < words.length; j += gpu.particles.jobWords)
        if (words[j] & 0x40000000) { asymmetric = true; break; }
      const ok = await run(...args);
      if (ok > 0) {
        shutters.push(asymmetric);
        if (++calls === 5) {
          heap[pixels] ^= 7;
          ++damaged;
        }
      }
      return ok;
    };
    for (const t of [1200, 1250, 1340, 1410]) {
      compare(cpu.renderRegion(t, w, h), await direct.renderRegion(t, w, h), 'warm ' + t);
    }
    check(calls === 4 && !direct.info.fallbacks, 'Could not warm particle probes');
    const t = boundary ? 330 : 1500;
    const data = boundary ? null : new Uint8Array(w*h*4);
    if (data) {
      for (let j = 0; j < data.length; ++j) data[j] = j ^ (j >>> 13);
      direct.setBackground(data, w, h);
    }
    const a = cpu.render(t, w, h, data ? { background: data } : {});
    const b = await direct.render(t, w, h, data ? { background: 'cached' } : {});
    compare(a, b, 'late particle mismatch ' + t, data);
    check(calls === 5 && damaged === 1 && shutters.every((v, i) => v === (boundary && i === 4)) &&
      direct.info.fallbacks === 1 &&
      !direct.info.gpuFeatures.includes('particles'),
      'Unverified particle variant ' + JSON.stringify({ boundary, calls, damaged, shutters, info: direct.info }));
  } finally {
    direct.setBackground(null);
    direct.setGPU('off');
  }
}

// Check an invalid result after a real readback, then a lost device on
// a fresh renderer. The frame must be intact before the client sees it.
async function checkRejection(cpu, direct, script, WebGPUCoverage, corrupt) {
  const gpu = await WebGPUCoverage.create(direct.m);
  try {
    cpu.load(script);
    direct.selectGPU(2, () => gpu).load(script);
    const run = gpu.particles.run.bind(gpu.particles);
    let calls = 0;
    gpu.particles.run = async (...args) => {
      ++calls;
      if (!corrupt) {
        gpu.device.destroy();
        await gpu.device.lost;
      }
      const ok = await run(...args);
      if (corrupt && ok > 0) args[0][args[5]] ^= 7;
      return ok;
    };
    for (const t of [1250, 1340]) {
      const a = cpu.renderRegion(t, 960, 540);
      const b = await direct.renderRegion(t, 960, 540);
      compare(a, b, 'recovery ' + t);
      const info = direct.info;
      check(calls === 1 && info.fallbacks === 1 && !info.gpuFeatures.includes('particles') &&
        (corrupt ? info.gpuFeatures.includes('grid') : info.gpu === 'CPU' && !info.gpuFeatures.length),
        'Particle recovery ' + JSON.stringify(info));
      check(!!info.passes === corrupt, 'Particle device error injection did not run');
    }
  } finally { direct.setGPU('off'); }
}

export async function checkParticles(options, direct, WebGPUCoverage) {
  const scale = await (await fetch('./moving.ass')).text();
  const flat = scale.replace(/\\t\(\d+,2600,.*?\\p1/g, '\\p1');
  const lines = flat.trimEnd().split('\n');
  const layer = String.raw`Dialogue: 0,0:00:00.00,0:00:03.00,Default,,0,0,0,,{\an7\pos(780,400)\clip(900,0,1380,900)\1c&H4400FC&\1a&H95&\p1}m 0 0 l 400 0 400 400 0 400`;
  lines.splice(lines.length - 165, 0, layer);
  lines.splice(lines.length - 5300, 0, layer.replace('780,400', '920,480'));
  const layered = lines.join('\n') + '\n';
  const cases = [
    ['scale', scale, 2],
    ['size', scale.replaceAll('{\\motionblur', '{\\fs1\\motionblur'), 2],
    ['flat', flat, 2],
    ['layers', layered, 2],
    ['still', scale.replaceAll('\\motionblur(180)', ''), 1],
    ['rotation', flat.replaceAll('\\p1', '\\frz7\\t(0,3000,\\frz-82)\\p1'), 0],
  ];
  const cpu = await createRenderer(options);
  const counts = {};
  try {
    const worker = await createWorkerRenderer({ ...options, gpu: 'webgpu', wholeFrames: false });
    try {
      check(worker.info.gpuFeatures.includes('particles'), 'Missing WebGPU particles');
      for (const [name, script, expected] of cases) {
        await worker.load(script);
        // Explicit wrapping keeps this reference out of the batch parser.
        cpu.load(name === 'size' ? script.replaceAll('{', '{\\q2') : script);
        let total = 0;
        for (const [i, t] of [0, 40, 750, 1250, 1809, 2958, 2999, 1250, 740, 2120].entries()) {
          const [w, h] = i < 5 ? [960, 540] : [1053, 591];
          const method = i % 4 < 2 ? 'renderRegion' : 'render';
          const opts = { premultiplied: !!(i % 2) };
          if (i % 4 === 3) {
            const bg = new Uint8Array(4*w*h);
            for (let j = 0; j < bg.length; ++j) bg[j] = (j*13 ^ (j >>> 9)) + i;
            opts.background = bg;
            await worker.setBackground(bg, w, h);
          }
          const a = cpu[method](t, w, h, opts);
          const b = await worker[method](t, w, h, opts.background ? { ...opts, background: 'cached' } : opts);
          compare(a, b, name + ' ' + t, opts.background);
          total += b.activity.gpuPasses;
        }
        counts[name] = total;
        const info = worker.info;
        check(!info.fallbacks && !info.gpuError && total >= expected * 5 && total <= expected * 10,
          name + ' particle dispatches ' + total + ' ' + JSON.stringify(info));
      }
    } finally { worker.destroy(); }
    counts.afterCover = await checkAfterCover(cpu, direct, scale, WebGPUCoverage);
    counts.tallSpills = await checkTall(cpu, direct, scale, WebGPUCoverage);
    counts.stillUploads = await checkStill(cpu, direct, scale, layered, WebGPUCoverage);
    await checkLateRejection(cpu, direct, scale, WebGPUCoverage, true);
    await checkLateRejection(cpu, direct, scale, WebGPUCoverage, false);
    await checkRejection(cpu, direct, scale, WebGPUCoverage, true);
    await checkRejection(cpu, direct, scale, WebGPUCoverage, false);
    return counts;
  } finally { cpu.destroy(); }
}
