// Exercise the point ABI without a font, Rust compiler or external Wasm tool.
import assert from 'node:assert/strict';
import { resolve } from 'node:path';
import { pathToFileURL } from 'node:url';
const { createRenderer } = await import(pathToFileURL(resolve(process.argv[2], 'libass-vmod.mjs')));

function u(n) { return n < 128 ? [n] : [128 | (n & 127), ...u(n >>> 7)]; }
const block = a => [...u(a.length), ...a];
const section = (id, a) => [id, ...block(a)];
const body = a => block([0, ...a, 0x0b]);
const f32 = x => [0x43, ...new Uint8Array(new Float32Array([x]).buffer)];
const f64 = x => [0x44, ...new Uint8Array(new Float64Array([x]).buffer)];
const get = i => [0x23, i], set = i => [0x24, i];
const store = (offset, value) => [0x41, 0, ...value, 0x38, 2, offset];

// Advance four mutable globals of different types and a float in the
// first page. A stale global or clobbered scratch byte moves the point.
const step = [
  ...get(0), 0x41, 1, 0x6a, ...set(0),
  ...get(1), 0x42, 1, 0x7c, ...set(1),
  ...get(2), ...f32(0.25), 0x92, ...set(2),
  ...get(3), ...f64(0.25), 0xa0, ...set(3),
  ...store(0, [0x41,0,0x2a,2,0, ...f32(0.25), 0x92]),
  ...store(4, [...get(2), ...get(3), 0xb6, 0x92, ...f32(48), 0x92]),
  ...store(8, f32(5)), ...store(16, f32(1)),
  ...store(20, [...get(0), 0xb2, ...get(1), 0xb4, 0x92, ...f32(0.002), 0x94]),
  0x41, 1,
];
// old: with the names of r5.3.1-vmod
function script({ run = step, pages = [8], extra = [], ptr = [0x41,0], old = false } = {}) {
  const names = ['vmoe_cells', 'vmoe_step', old ? 'vmoe_points' : 'vmoe_particles'];
  const module = Buffer.from([
    0,97,115,109,1,0,0,0,
    ...section(1, [3, 0x60,2,127,127,1,127, 0x60,1,127,1,127, 0x60,0,1,127]),
    ...section(3, [3,0,1,2]),
    ...section(5, [1,0,...pages]),
    ...section(6, [4,127,1,0x41,0,11, 126,1,0x42,0,11, 125,1,...f32(0),11, 124,1,...f64(0),11]),
    ...section(7, [3,...names.flatMap((name,i) => [...block(Buffer.from(name)),0,i])]),
    ...extra,
    ...section(10,[3,...body([0x41,128,1]), ...body(run), ...body(ptr)]),
    ...section(11,[1,0,0x41,0,11,...block(new Uint8Array(new Float32Array([80]).buffer))]),
  ]);
  return '[Script Info]\nScriptType: v4.00+\nVmoeASS: 1.1\nPlayResX: 320\nPlayResY: 180\n' +
    'vmoe tag test~points: on layer over; reach = 140; ' + (old ? 'points' : 'particles') + ' dust 1 every 33\n' +
    'vmoe formula test~points: v = dust(x,y); out = rgba(1, v.g, 0, v.r)\n' +
    'vmoe code test~points: ' + module.toString('base64') + '\n' +
    '[V4+ Styles]\nStyle: Default,Arial,30,&H00FFFFFF,&H0,&H0,&H0,0,0,0,0,100,100,0,0,1,0,0,5,0,0,0,1\n' +
    '[Events]\nDialogue: 0,0:00:00.00,0:00:07.00,Default,,0,0,0,,{\\~test~points()\\p1}m 0 0 l 32 0 32 24 0 24\n';
}

const load = async (source, interpreted = false) => {
  const r = await createRenderer();
  const original = WebAssembly.Module;
  try {
    if (interpreted) WebAssembly.Module = class { constructor() { throw new Error('disabled'); } };
    return r.load(source);
  } finally { WebAssembly.Module = original; }
};
const frame = (r, t) => r.render(t, 320, 180, { copy: true });

const main = await load(script()), fallback = await load(script(), true), older = await load(script({ old: true }));
try {
  const first = frame(main, 1000);
  assert.ok(first.activity.compiledSteps > 0 && !first.activity.interpretedSteps, main.info.warning);
  assert.ok(first.data.some((v,i) => v && i % 4 === 3 && i/4 % 320 < 120));
  const reference = frame(fallback, 1000);
  assert.equal(reference.activity.interpretedSteps, first.activity.compiledSteps);
  assert.equal(reference.activity.compiledSteps, 0);
  assert.deepEqual(first.data, reference.data);
  assert.deepEqual(first.data, frame(older, 1000).data);
  assert.equal(frame(main, 1000).activity.compiledSteps, 0);
  for (const t of [1033, 5363, 1234.5, 333, 5999, 24, 1000]) {
    const image = frame(main, t);
    assert.deepEqual(image.data, frame(fallback, t).data);
    if (t === 1000) assert.deepEqual(image.data, first.data);
  }
} finally {
  main.destroy();
  fallback.destroy();
  older.destroy();
}
assert.equal(main.m.vmodPointRuns.size, 0);
assert.equal(main.m.vmodPointCode.size, 0);

// Guest growth by zero may invalidate a JS view. A nonzero growth must
// fail, even when the original module omitted a maximum.
const grow = await load(script({ run: [0x41,0,0x40,0,0x1a, 0x41,1,0x40,0,0x41,127,0x47,0x04,64,0,11,...step] }));
try {
  const image = frame(grow, 1000);
  assert.ok(image.activity.compiledSteps);
  assert.deepEqual(image.data, frame(grow, 1000).data);
} finally { grow.destroy(); }

for (const options of [
  { pages: u(257) },                     // above the 16 MiB cap
  { extra: section(8,[2]) },            // forbidden start
  { run: [0x23,4,0x1a,0x41,0] },       // cannot reference the injected budget
  { run: [0x10,3] },                    // cannot call host checkpoint helpers
  { run: [0x42,0] },                    // ill-typed result
]) {
  const r = await load(script(options));
  try {
    assert.ok(r.info.warning, 'Rejected module did not report a warning');
    assert.ok(!r.m.vmodPointCode?.size);
  } finally { r.destroy(); }
}
for (const options of [
  { ptr: [0x41,124] },                  // point buffer outside memory
  { run: [0,0x41,0] },                  // unreachable
  { run: [0x03,0x40,0x0c,0,0x0b,0x41,0] }, // loop must run out of work
]) {
  const r = await load(script(options));
  try {
    const image = frame(r, 0);
    assert.ok(!image.data.some((v,i) => v && i % 4 === 3 && i/4 % 320 < 120));
    assert.equal(image.activity.interpretedSteps, 0);
    assert.equal(frame(r, 100).activity.compiledSteps, 0);
  } finally { r.destroy(); }
}
console.log('Metered points, raw state, rewind, traps, memory cap and fallback passed');
