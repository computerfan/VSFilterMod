// The light of \blend(bloom) and of \rays, worked out by the GPU. The steps are those of DrawGlow and DrawRays in
// subtitles/OverlayMix.cpp, which plans them, one after another in the working storage `field`. What comes back is a word
// for each pixel: 1 - exp(-light) of blue, green and red in 10, 11 and 11 bits. The CPU lays that onto the frame.
const lens = C => `
// ---- a lens (Rasterizer::WebLens), for pictures of ${C} numbers to a pixel. The picture itself comes in as numbers of 16 bits
fn get${C}(at: i32, i: i32, open: i32) -> vec${C}<f32> {
  if (open != 0) { return ${C === 2 ? 'unpack2x16unorm(field[at + i])' : 'vec4<f32>(unpack2x16unorm(field[at + 2 * i]), unpack2x16unorm(field[at + 2 * i + 1]))'}; }
  let k = at + ${C} * i;
  return vec${C}<f32>(${[...Array(C)].map((_, i) => `number(k + ${i})`).join()});
}
fn put${C}(at: i32, i: i32, v: vec${C}<f32>) { let k = at + ${C} * i; ${[...Array(C)].map((_, i) => `field[k + ${i}] = bitcast<u32>(v[${i}]);`).join(' ')} }
// Smaller or larger. 0: from, 1: width, 2: height, 3: to, 4: its width, 5: its height, 6: pixels taken across, 7: down, 8: which, 9: which, 10: 1 adds, 11: packed
@compute @workgroup_size(8, 8) fn scale${C}(@builtin(global_invocation_id) id: vec3<u32>) {
  let q = vec2<i32>(id.xy);
  if (q.x >= n(4u) || q.y >= n(5u)) { return; }
  let c = n(8u) + q.x * (n(6u) + 1); let w = n(9u) + q.y * (n(7u) + 1);
  let x0 = bitcast<i32>(field[c]); let y0 = bitcast<i32>(field[w]);
  var sum = vec${C}<f32>(0.0);
  for (var j = 0; j < n(7u); j++) {
    let v = number(w + 1 + j);
    if (v == 0.0) { continue; }
    let row = clamp(y0 + j, 0, n(2u) - 1) * n(1u);
    var line = vec${C}<f32>(0.0);
    for (var i = 0; i < n(6u); i++) { line += number(c + 1 + i) * get${C}(n(0u), row + clamp(x0 + i, 0, n(1u) - 1), n(11u)); }
    sum += v * line;
  }
  let to = q.y * n(4u) + q.x;
  if (n(10u) != 0) { sum += get${C}(n(3u), to, 0); }
  put${C}(n(3u), to, sum);
}
// Sums along the rows. 0: from, 1: width, 2: height, 3: to, 4: packed
@compute @workgroup_size(64) fn run${C}(@builtin(global_invocation_id) id: vec3<u32>) {
  let y = i32(id.x); let width = n(1u);
  if (y >= n(2u)) { return; }
  var sum = vec${C}<f32>(0.0);
  put${C}(n(3u), y * (width + 1), sum);
  for (var x = 0; x < width; x++) { sum += get${C}(n(0u), y * width + x, n(4u)); put${C}(n(3u), y * (width + 1) + x + 1, sum); }
}
// The iris. 0: from, 1: width, 2: height, 3: to, 4: reach, 5: its rows or its weights, 6: times, 7: the sums, 8: packed
fn spot${C}(x: i32, y: i32) -> vec${C}<f32> { if (x < 0 || x >= n(1u)) { return vec${C}<f32>(0.0); } return get${C}(n(0u), y * n(1u) + x, n(8u)); }
@compute @workgroup_size(8, 8) fn even${C}(@builtin(global_invocation_id) id: vec3<u32>) {
  let q = vec2<i32>(id.xy); let width = n(1u); let reach = n(4u);
  if (q.x >= width || q.y >= n(2u)) { return; }
  var sum = vec${C}<f32>(0.0);
  for (var j = max(-reach, -q.y); j <= min(reach, n(2u) - 1 - q.y); j++) {
    let y = q.y + j; let t = n(5u) + 4 * (j + reach); let a = bitcast<i32>(field[t]); let b = bitcast<i32>(field[t + 1]);
    if (b < a) { continue; }
    sum += spot${C}(q.x + a, y) * number(t + 2);
    if (a == b) { continue; }
    let row = y * (width + 1);
    sum += (get${C}(n(7u), row + clamp(q.x + b, 0, width), 0) - get${C}(n(7u), row + clamp(q.x + a + 1, 0, width), 0)) + spot${C}(q.x + b, y) * number(t + 3);
  }
  put${C}(n(3u), q.y * width + q.x, sum * r(6u));
}
@compute @workgroup_size(8, 8) fn fall${C}(@builtin(global_invocation_id) id: vec3<u32>) {
  let q = vec2<i32>(id.xy); let width = n(1u); let reach = n(4u);
  if (q.x >= width || q.y >= n(2u)) { return; }
  var sum = vec${C}<f32>(0.0);
  for (var j = max(-reach, -q.y); j <= min(reach, n(2u) - 1 - q.y); j++) {
    let t = n(5u) + (j + reach) * (2 * reach + 1) + reach;
    for (var i = max(-reach, -q.x); i <= min(reach, width - 1 - q.x); i++) {
      let w = number(t + i);
      if (w != 0.0) { sum += spot${C}(q.x + i, q.y + j) * w; }
    }
  }
  put${C}(n(3u), q.y * width + q.x, sum * r(6u));
}
// Packed again. 0: from, 1: width, 2: height, 3: to, 4: the most that may come out
@compute @workgroup_size(8, 8) fn close${C}(@builtin(global_invocation_id) id: vec3<u32>) {
  let q = vec2<i32>(id.xy);
  if (q.x >= n(1u) || q.y >= n(2u)) { return; }
  let i = q.y * n(1u) + q.x; let v = clamp(get${C}(n(0u), i, 0), vec${C}<f32>(0.0), vec${C}<f32>(r(4u)));
  ${C === 2 ? 'field[n(3u) + i] = pack2x16unorm(v);' : 'field[n(3u) + 2 * i] = pack2x16unorm(v.xy); field[n(3u) + 2 * i + 1] = pack2x16unorm(v.zw);'}
}
`;
const shader = /* wgsl */ `
struct Values { v: array<vec4<i32>, 5> }
@group(0) @binding(0) var<storage, read_write> field: array<u32>;
@group(0) @binding(1) var<uniform> p: Values;

fn n(i: u32) -> i32 { return p.v[i >> 2u][i & 3u]; }
fn r(i: u32) -> f32 { return bitcast<f32>(n(i)); }
fn box(i: u32) -> vec4<i32> { return vec4<i32>(n(i), n(i + 1u), n(i + 2u), n(i + 3u)); }
fn within(b: vec4<i32>, q: vec2<i32>) -> bool { return all(q >= b.xy) && all(q < b.zw); }
fn number(at: i32) -> f32 { return bitcast<f32>(field[at]); }
fn light(at: i32) -> vec3<f32> { return vec3<f32>(number(at), number(at + 1), number(at + 2)); }
fn keep(at: i32, l: vec3<f32>) {
  field[at] = bitcast<u32>(l.x);
  field[at + 1] = bitcast<u32>(l.y);
  field[at + 2] = bitcast<u32>(l.z);
}
fn packed(u: vec3<f32>) -> u32 {
  let g = clamp(1.0 - exp(-max(u, vec3<f32>(0.0))), vec3<f32>(0.0), vec3<f32>(1.0));
  let v = vec3<u32>(g * vec3<f32>(1023.0, 2047.0, 2047.0) + 0.5);
  return v.x | (v.y << 10u) | (v.z << 21u);
}

// A level half as large as the one before. 0: from, 1: its width, 2: its height, 3: where it has light, 7: to, 8: width, 9: where
fn before(q: vec2<i32>) -> vec3<f32> {
  if (!within(box(3u), q)) { return vec3<f32>(0.0); }
  return light(n(0u) + 3 * (q.y * n(1u) + q.x));
}
@compute @workgroup_size(8, 8) fn half(@builtin(global_invocation_id) id: vec3<u32>) {
  let to = box(9u);
  let q = vec2<i32>(id.xy) + to.xy;
  if (any(q >= to.zw)) { return; }
  let a = 2 * q;
  let b = min(a + 1, vec2<i32>(n(1u), n(2u)) - 1);
  keep(n(7u) + 3 * (q.y * n(8u) + q.x), 0.25 * ((before(a) + before(vec2<i32>(b.x, a.y))) + (before(vec2<i32>(a.x, b.y)) + before(b))));
}

// Along the rows or down the columns. 0: from, 1: its width, 2: where it has light, 6: to, 7: width, 8: where, 12: radius,
// 13: weights, 14: 1 down
@compute @workgroup_size(8, 8) fn blur(@builtin(global_invocation_id) id: vec3<u32>) {
  let to = box(8u);
  let q = vec2<i32>(id.xy) + to.xy;
  if (any(q >= to.zw)) { return; }
  let had = box(2u);
  let radius = n(12u);
  let down = n(14u) != 0;
  let at = select(q.x, q.y, down);
  let first = max(-radius, select(had.x, had.y, down) - at);
  let last = min(radius, select(had.z, had.w, down) - 1 - at);
  let pitch = select(1, n(1u), down);
  var read = n(0u) + 3 * (q.y * n(1u) + q.x + first * pitch);
  var weight = n(13u) + first + radius;
  var sum = vec3<f32>(0.0);
  for (var k = first; k <= last; k++) {
    sum += light(read) * number(weight);
    read += 3 * pitch;
    weight++;
  }
  keep(n(6u) + 3 * (q.y * n(7u) + q.x), sum);
}

// The coarser levels, added up, onto this one. 0: coarse, 1: its width, 2: its height, 3: where it has light, 7: this one,
// 8: width, 9: where it has light, 13: where to put the sum, 17: how much of the coarse one, 18: of this one
fn coarser(q: vec2<i32>) -> vec3<f32> {
  if (!within(box(3u), q)) { return vec3<f32>(0.0); }
  return light(n(0u) + 3 * (q.y * n(1u) + q.x)) * r(17u);
}
@compute @workgroup_size(8, 8) fn sum(@builtin(global_invocation_id) id: vec3<u32>) {
  let to = box(13u);
  let q = vec2<i32>(id.xy) + to.xy;
  if (any(q >= to.zw)) { return; }
  let size = vec2<i32>(n(1u), n(2u)) - 1;
  let s = clamp((vec2<f32>(q) + 0.5) * 0.5 - 0.5, vec2<f32>(0.0), vec2<f32>(size));
  let a = vec2<i32>(s);
  let b = min(a + 1, size);
  let f = s - vec2<f32>(a);
  var l = (coarser(a) * (1.0 - f.x) + coarser(vec2<i32>(b.x, a.y)) * f.x) * (1.0 - f.y)
        + (coarser(vec2<i32>(a.x, b.y)) * (1.0 - f.x) + coarser(b) * f.x) * f.y;
  let at = n(7u) + 3 * (q.y * n(8u) + q.x);
  if (within(box(9u), q)) { l += light(at) * r(18u); }
  keep(at, l);
}

// The finished glow. 0: from, 1: width, 2: where, 6: to, 7: strength, 8: less than this is nothing
@compute @workgroup_size(8, 8) fn glow(@builtin(global_invocation_id) id: vec3<u32>) {
  let b = box(2u);
  let q = vec2<i32>(id.xy) + b.xy;
  if (any(q >= b.zw)) { return; }
  let l = light(n(0u) + 3 * (q.y * n(1u) + q.x));
  field[n(6u) + i32(id.y) * (b.z - b.x) + i32(id.x)] = select(packed(l * r(7u)), 0u, l.x + l.y + l.z < r(8u));
}

// The light summed up along each ray. 0: from, four floats to a cell, 1: its width, 2: the box of the cells that are there, the first of
// which is at 0, 6: the source, 8: how far from it the rays begin, 9: steps, 10: rays, 11: the angle of the first,
// 12: from one to the next, 13: seven words for each step (RaysPath::steps), 14: before the first, 15: to
fn cell(q: vec2<i32>) -> vec3<f32> {
  let b = box(2u);
  if (!within(b, q)) { return vec3<f32>(0.0); }
  return light(n(0u) + 4 * ((q.y - b.y) * n(1u) + q.x - b.x));
}
fn along(way: vec2<f32>, k: i32) -> vec3<f32> {
  if (k >= n(9u)) { return vec3<f32>(0.0); }
  let q = vec2<f32>(r(6u), r(7u)) + f32(n(8u) + k) * way - 0.5;
  let c = vec2<i32>(floor(q));
  let b = box(2u);
  if (any(c < b.xy - 1) || any(c >= b.zw)) { return vec3<f32>(0.0); }
  let f = q - floor(q);
  return mix(mix(cell(c), cell(c + vec2<i32>(1, 0)), f.x), mix(cell(c + vec2<i32>(0, 1)), cell(c + 1), f.x), f.y);
}
// (that of the language need not be more exact than 1/2048)
fn cosSin(t: f32) -> vec2<f32> {
  let k = round(t * 0.636619772367581343);
  let x = ((t - k * 1.5703125) - k * 4.837512969970703125e-4) - k * 7.549789948768648e-8;
  let z = x * x;
  let s = ((-1.9515295891e-4 * z + 8.3321608736e-3) * z - 1.6666654611e-1) * z * x + x;
  let c = ((2.443315711809948e-5 * z - 1.388731625493765e-3) * z + 4.166664568298827e-2) * z * z - 0.5 * z + 1.0;
  switch (i32(k) & 3) {
    case 0: { return vec2<f32>(c, s); }
    case 1: { return vec2<f32>(-s, c); }
    case 2: { return vec2<f32>(-c, -s); }
    default: { return vec2<f32>(s, -c); }
  }
}
@compute @workgroup_size(64) fn rays(@builtin(global_invocation_id) id: vec3<u32>) {
  let j = i32(id.x);
  if (j >= n(10u)) { return; }
  let way = cosSin(r(11u) + f32(j) * r(12u));
  let reach = n(9u);
  let steps = n(13u);
  let to = n(15u) + 3 * j * reach;
  var a = along(way, 0);
  var l = r(14u) * a;
  keep(to, l);
  var i = i32(field[steps + 6]);
  var a0 = along(way, i);
  var a1 = along(way, i + 1);
  var a2 = along(way, i + 2);
  for (var k = 0; k + 1 < reach; k++) {
    let w = steps + 7 * k;
    // (never more than one farther)
    if (i32(field[w + 6]) > i) {
      i++;
      a0 = a1;
      a1 = a2;
      a2 = along(way, i + 2);
    }
    let next = along(way, k + 1);
    l = (number(w) * l + number(w + 1) * a + number(w + 2) * next) - (number(w + 3) * a0 + number(w + 4) * a1 + number(w + 5) * a2);
    a = next;
    keep(to + 3 * (k + 1), l);
  }
}

// The rays brought back to cells. 0: from, 1: to, 2: width, 3: height, 4: the source, 6: where the rays begin, 7: steps, 8: rays,
// 9: the angle of the first, 10: from one to the next, 11: 1 where they go all round
const PI = 3.14159265358979;
fn angle(v: vec2<f32>) -> f32 {
  let a = abs(v);
  let most = max(a.x, a.y);
  let least = min(a.x, a.y);
  if (most == 0.0) { return 0.0; }
  let big = least > 0.414213562 * most;
  let t = select(least / most, (least - most) / (least + most), big);
  let z = t * t;
  var o = (((8.05374449538e-2 * z - 1.38776856032e-1) * z + 1.99777106478e-1) * z - 3.33329491539e-1) * z * t + t;
  if (big) { o += 0.785398163397448; }
  if (a.y > a.x) { o = 1.5707963267948966 - o; }
  if (v.x < 0.0) { o = PI - o; }
  return select(o, -o, v.y < 0.0);
}
@compute @workgroup_size(8, 8) fn back(@builtin(global_invocation_id) id: vec3<u32>) {
  let q = vec2<i32>(id.xy);
  if (q.x >= n(2u) || q.y >= n(3u)) { return; }
  let e = vec2<f32>(q) + 0.5 - vec2<f32>(r(4u), r(5u));
  let far = length(e) - f32(n(6u));
  let reach = n(7u);
  let count = n(8u);
  var l = vec3<f32>(0.0);
  if (far >= 0.0 && far <= f32(reach - 1)) {
    var d = angle(e) - r(9u);
    var ray = 0.0;
    var j = 0;
    var next = 0;
    var on = true;
    if (n(11u) != 0) {
      if (d < 0.0) { d += 2.0 * PI; }
      ray = d / r(10u);
      if (ray >= f32(count)) { ray -= f32(count); }
      j = min(i32(ray), count - 1);
      next = select(0, j + 1, j + 1 < count);
    } else {
      for (var i = 0; i < 2; i++) { if (d >= PI) { d -= 2.0 * PI; } }
      for (var i = 0; i < 2; i++) { if (d < -PI) { d += 2.0 * PI; } }
      ray = d / r(10u);
      on = ray >= 0.0 && ray <= f32(count - 1);
      j = clamp(i32(ray), 0, count - 2);
      next = j + 1;
    }
    if (on) {
      let k = min(i32(far), reach - 2);
      let a = n(0u) + 3 * (j * reach + k);
      let b = n(0u) + 3 * (next * reach + k);
      let fk = far - f32(k);
      l = max(mix(mix(light(a), light(a + 3), fk), mix(light(b), light(b + 3), fk), ray - f32(j)), vec3<f32>(0.0));
    }
  }
  keep(n(1u) + 3 * (q.y * n(2u) + q.x), l);
}

// The finished rays, for each pixel. 0: from, 1: cells across, 2: down, 3: pixels to a cell, 4: width, 5: height, 6: the source,
// 8: strength, 9: to
fn cellOf(q: vec2<i32>) -> vec3<f32> {
  let c = clamp(q, vec2<i32>(0), vec2<i32>(n(1u), n(2u)) - 1);
  return light(n(0u) + 3 * (c.y * n(1u) + c.x));
}
@compute @workgroup_size(8, 8) fn shine(@builtin(global_invocation_id) id: vec3<u32>) {
  let q = vec2<i32>(id.xy);
  if (q.x >= n(4u) || q.y >= n(5u)) { return; }
  var l: vec3<f32>;
  if (n(3u) == 1) { l = cellOf(q); } else {
    let at = (vec2<f32>(q) + 0.5) / f32(n(3u)) - 0.5;
    let c = vec2<i32>(floor(at));
    let f = at - floor(at);
    l = mix(mix(cellOf(c), cellOf(c + vec2<i32>(1, 0)), f.x), mix(cellOf(c + vec2<i32>(0, 1)), cellOf(c + 1), f.x), f.y);
  }
  field[n(9u) + q.y * n(4u) + q.x] = packed(l * (length(vec2<f32>(q) + 0.5 - vec2<f32>(r(6u), r(7u))) * r(8u)));
}
` + [2, 4].map(lens).join('');
const steps = ['scale', 'run', 'even', 'fall', 'close'];
const names = ['half', 'blur', 'sum', 'glow', 'rays', 'back', 'shine', ...steps.map(s => s + 2), ...steps.map(s => s + 4)];
const kinds = [0, 7, 12, 17];
const passWords = 24, stride = 256;

// One job at a time, as render-worker.mjs sees to it. The Wasm memory stays untouched until all has come back.
// What goes up at once, in pieces: Chrome 159 takes 8 MB in one piece ten times as slowly as twice 4 MB (8 Workers: 1.1 against 10 GB a second)
export function send(queue, to, at, data, from, bytes) {
  for (let i = 0; i < bytes; i += 4194304) queue.writeBuffer(to, at + i, data, from + i, Math.min(4194304, bytes - i));
}

export class WebLight {
  constructor(device) {
    this.device = device;
    this.pending = [];
    this.pipelines = [];
    device.lost.then(() => { this.lost = true; });
  }

  // The shaders of a kind of light: 0 glows and rays, 1 and 2 a lens for two and for four numbers to a pixel
  prepare(kind) {
    return this.pending[kind] ??= (async () => {
      const { device } = this;
      this.module ??= device.createShaderModule({ code: shader });
      this.layout ??= device.createBindGroupLayout({ entries: [
        { binding: 0, visibility: GPUShaderStage.COMPUTE, buffer: { type: 'storage' } },
        { binding: 1, visibility: GPUShaderStage.COMPUTE, buffer: { type: 'uniform', hasDynamicOffset: true } },
      ] });
      const { module } = this, layout = device.createPipelineLayout({ bindGroupLayouts: [this.layout] }), first = kinds[kind];
      const made = await Promise.all(names.slice(first, kinds[kind + 1]).map(entryPoint =>
        device.createComputePipelineAsync({ layout, compute: { module, entryPoint } })));
      made.forEach((p, i) => { this.pipelines[first + i] = p; });
    })().catch(e => { this.error = e.message || String(e); });
  }

  reserve(name, bytes, usage) {
    if (this[name]?.size >= bytes) return false;
    this[name]?.destroy();
    this[name] = this.device.createBuffer({ size: Math.max(65536, 2 ** Math.ceil(Math.log2(bytes))), usage });
    return true;
  }

  // 1: done. 0: not here, or not yet. -1: the light stays with the CPU from here on. -2: the device is gone
  async run(heap, job, background) {
    if (this.lost) return -2;
    if (this.error) return -1;
    const { device } = this, { queue } = device;
    const [data0, data1, words0, words1, at0, at1, words, passes, count, from, out, to] = new Uint32Array(heap.buffer, job, 12);
    const first = new Uint32Array(heap.buffer, passes, 1)[0], kind = first < 7 ? 0 : first < 12 ? 1 : 2;
    if (!this.pipelines[first]) {
      const pending = this.prepare(kind);
      if (background) return 0;
      await pending;
      if (!this.pipelines[first]) return -1;
    }
    const limit = Math.min(device.limits.maxStorageBufferBindingSize, device.limits.maxBufferSize);
    if (4 * words > limit || !out || count * stride > 65536) return 0;
    const { STORAGE, COPY_DST, COPY_SRC, MAP_READ, UNIFORM } = GPUBufferUsage;
    device.pushErrorScope('out-of-memory');
    device.pushErrorScope('validation');
    let scopes = true;
    try {
      const other = this.reserve('storage', Math.min(limit, 2 ** Math.ceil(Math.log2(4 * words))), STORAGE | COPY_DST | COPY_SRC);
      const params = this.reserve('uniform', 65536, UNIFORM | COPY_DST);
      if (other || params) this.group = device.createBindGroup({ layout: this.layout, entries: [
        { binding: 0, resource: { buffer: this.storage } }, { binding: 1, resource: { buffer: this.uniform, size: 80 } } ] });
      this.reserve('readback', 4 * out, MAP_READ | COPY_DST);
      if (words0) send(queue, this.storage, 4 * at0, heap.buffer, data0, 4 * words0);
      if (words1) send(queue, this.storage, 4 * at1, heap.buffer, data1, 4 * words1);
      const list = new Uint32Array(heap.buffer, passes, count * passWords), values = new Uint32Array(count * stride / 4);
      for (let i = 0; i < count; i++) values.set(list.subarray(i * passWords + 4, (i + 1) * passWords), i * stride / 4);
      queue.writeBuffer(this.uniform, 0, values);
      const encoder = device.createCommandEncoder(), pass = encoder.beginComputePass();
      for (let i = 0; i < count; i++) {
        const [shader, x, y] = list.subarray(i * passWords, i * passWords + 3);
        pass.setPipeline(this.pipelines[shader]);
        pass.setBindGroup(0, this.group, [i * stride]);
        pass.dispatchWorkgroups(x, y);
      }
      pass.end();
      encoder.copyBufferToBuffer(this.storage, 4 * from, this.readback, 0, 4 * out);
      queue.submit([encoder.finish()]);
      const validation = device.popErrorScope(), allocation = device.popErrorScope();
      scopes = false;
      const [invalid, oom] = await Promise.all([validation, allocation, this.readback.mapAsync(GPUMapMode.READ, 0, 4 * out)]);
      if (invalid || oom) throw invalid || oom;
      if (this.lost) return -2;
      heap.set(new Uint8Array(this.readback.getMappedRange(0, 4 * out)), to);
      return 1;
    } catch (error) {
      this.error = error.message || String(error);
      return this.lost ? -2 : -1;
    } finally {
      if (scopes) {
        device.popErrorScope().catch(() => {});
        device.popErrorScope().catch(() => {});
      } else if (this.readback.mapState === 'mapped') this.readback.unmap();
    }
  }

  destroy() {
    this.storage?.destroy();
    this.uniform?.destroy();
    this.readback?.destroy();
  }
}
