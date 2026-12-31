// End-to-end worker latency. Alternate the order to distribute cache,
// warm-up and clock effects. Exclude comparisons and final presentation.
import { createWorkerRenderer } from './worker.mjs';

function median(samples) {
  samples.sort((a, b) => a - b);
  const i = samples.length >> 1;
  return +((samples[i] + samples[samples.length - 1 - i]) / 2).toFixed(2);
}

function compare(frame, reference, name) {
  if (JSON.stringify(frame.bounds) !== JSON.stringify(reference.bounds) ||
      frame.data.length !== reference.data.length) throw new Error(name + ' bounds differ');
  const a = new Uint32Array(frame.data.buffer), b = new Uint32Array(reference.data.buffer);
  for (let i = 0; i < a.length; i++)
    if (a[i] !== b[i]) throw new Error(name + ' pixel differs at ' + i);
}

export async function benchmark({ frames = 15, webgpu = false } = {}) {
  const { family, cases } = await (await fetch('./cases.json')).json();
  const options = { defaultFont: family, fonts: { 'grid.ttf': await (await fetch('./grid.ttf')).arrayBuffer() } };
  const header = cases[0].script.split('Dialogue:')[0] + 'Dialogue: 0,0:00:00.00,0:00:09.00,Bare,,0,0,0,,';
  const workers = [], results = [];
  try {
    const modes = webgpu ? ['off', 'on', 'webgpu'] : ['off', 'on'];
    for (const gpu of modes) {
      const r = await createWorkerRenderer({ ...options, gpu, wholeFrames: false });
      workers.push(r);
      const expected = { off: 'CPU', on: 'WebGL 2', webgpu: 'WebGPU' }[gpu];
      if (r.info.gpu !== expected) throw new Error(expected + ' unavailable. ' + r.info.gpuError);
    }
    const text = String.raw`{\an2\pos(160,164)\fs13\bord0.6}AI十IA I十A AI十I`;
    const simulations = new Map();
    for (const name of ['smoke', 'sand', 'splash'])
      simulations.set(name, await (await fetch('./' + name + '.ass')).arrayBuffer());
    for (const [w, h] of [[640, 360], [960, 540], [1920, 1080], [3840, 2160]]) {
      const shape = String.raw`{\an5\pos(160,90)\p1\bord0\t(0,6000,\frz17)`;
      const grid = w === 960;
      const scenes = grid ? [...simulations.keys()].map(name => [name, 'render'])
        : [['text', 'renderRegion', text], ['text', 'render', text]];
      const effects = w < 3840 ? ['blur9', 'be10', 'be25', 'be60', 'be60.5', 'be120'] : ['be25', 'be60', 'be60.5'];
      if (!grid) for (const tag of effects)
        scenes.push([tag, 'renderRegion', shape + '\\' + tag + '}m 0 0 l 260 8 245 106 30 99 0 30']);
      for (const [name, method, line] of scenes) {
        const timings = workers.map(() => []);
        const passes = workers.map(r => r.info.passes);
        const points = grid && name !== 'smoke';
        const steps = workers.map(() => 0);
        for (const r of workers) await r.load(grid ? simulations.get(name) : header + line + '\n');
        const first = [];
        let bytes;
        for (let i = 0; i < frames + 3; ++i) {
          const images = [];
          // Begin the particle runs in the dense interval. Cold latency
          // includes the seek from time zero, warm samples are consecutive.
          const t = grid ? (points ? 3000 : 1000) + Math.round((i+1)*1000/30) : 1000 + 33*i;
          for (let j = 0; j < workers.length; ++j) {
            const k = (i + j) % workers.length;
            const start = performance.now();
            images[k] = await workers[k][method](t, w, h);
            const elapsed = performance.now() - start;
            steps[k] += images[k].activity.compiledSteps;
            if (!i) first[k] = +elapsed.toFixed(2);
            if (i >= 3) timings[k].push(elapsed);
          }
          bytes = images[0].data.byteLength;
          if (!bytes) throw new Error(name + ' is empty');
          for (const im of images.slice(1)) compare(im, images[0], name);
        }
        const entry = { width: w, height: h, name, method, bytes };
        for (let k = 0; k < workers.length; ++k) {
          const { gpu, fallbacks, passes: total } = workers[k].info;
          const required = grid ? modes[k] === 'webgpu' : k && name !== 'text';
          if (fallbacks || (required && total === passes[k]))
            throw new Error(name + ' did not execute on ' + modes[k]);
          if (points && !steps[k]) throw new Error(name + ' skipped compiled point execution');
          entry[gpu] = { firstMs: first[k], ms: median(timings[k]), passes: total - passes[k] };
          if (points) entry[gpu].compiledSteps = steps[k];
        }
        results.push(entry);
      }
    }
    return results;
  } finally { workers.forEach(r => r.destroy()); }
}
