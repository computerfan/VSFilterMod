// WebGPU execution of the numeric DAG produced by Compiler::Grid in
// MadeTags.cpp. The script parser, constant folding, parameter animation,
// row origins, glyph masks, and checkpoints are shared with the CPU.
import { send } from './light.mjs';
const common = /* wgsl */ `
@group(0) @binding(0) var<storage, read_write> plane: array<u32>;
@group(0) @binding(1) var<storage, read> p: array<u32>;
@group(0) @binding(2) var<storage, read> perm: array<u32>;

fn value(i: u32) -> f32 { return bitcast<f32>(p[i]); }
fn texel(i: u32) -> f32 { return bitcast<f32>(plane[i]); }

// The CPU rounds after each operation. An identity on the integer bits
// keeps the shader compiler from contracting a multiply with its neighbour.
// Word zero is reserved, zero initialized, and never written by a job.
var<private> zero: u32;
fn fp(x: f32) -> f32 { return bitcast<f32>(bitcast<u32>(x) ^ zero); }
fn fp4(x: vec4f) -> vec4f { return bitcast<vec4f>(bitcast<vec4u>(x) ^ vec4u(zero)); }
fn fp2(x: vec2f) -> vec2f { return bitcast<vec2f>(bitcast<vec2u>(x) ^ vec2u(zero)); }
fn hold(x: f32) -> f32 { return clamp(x, -1e30f, 1e30f); }
fn blend(a: f32, b: f32, t: f32) -> f32 { return fp(a + fp(t * fp(b-a))); }

// WGSL permits several ulps of error in division and square root. Work on
// the 24-bit significands, using a native estimate and the exact low word
// of the residual to correct that estimate. The residual fits in an i32.
fn mantissa(x: u32) -> u32 { return (x & 0x7fffffu) | 0x800000u; }
fn divide(a: f32, b: f32) -> f32 {
  let u = bitcast<u32>(a);
  let v = bitcast<u32>(b);
  let ea = i32((u >> 23u) & 255u);
  let eb = i32((v >> 23u) & 255u);
  if (ea == 0 || eb == 0) { return 0.0; }
  let d = mantissa(v);
  let extra = u32(mantissa(u) < d);
  let n = mantissa(u) << extra;
  let e = ea - eb + 127 - i32(extra);
  if (e <= 0) { return 0.0; }
  let signBit = (u ^ v) & 0x80000000u;
  if (e >= 255) { return bitcast<f32>(signBit | 0x7f7fffffu); }
  let guess = u32(round((f32(n) * 8388608.0) / f32(d)));
  let rem = i32((n << 23u) - guess*d);
  let delta = (u32(abs(rem)) + d/2u) / d;
  let q = select(guess + delta, guess - delta, rem < 0);
  return bitcast<f32>(signBit | ((u32(e-1) << 23u) + q));
}

fn root(x: f32) -> f32 {
  if (x <= 0.0) { return 0.0; }
  let bits = bitcast<u32>(x);
  let e = i32(bits >> 23u) - 127;
  let n = mantissa(bits) << (u32(e) & 1u);
  var q = u32(round(sqrt(f32(n)*8388608.0)));
  for (var i = 0; i < 4; i++) {
    let rem = i32((n << 23u) - q*q);
    if (rem > i32(q)) { q++; }
    else if (rem <= -i32(q)) { q--; }
    else { break; }
  }
  return bitcast<f32>((u32((e >> 1u)+126) << 23u) + q);
}

fn exponential(v: f32) -> f32 {
  if (v < -87.0) { return 0.0; }
  var x = min(v,69.0);
  let e = floor(fp(fp(x*1.44269504088896341f)+0.5));
  x = fp(x - fp(e*0.693359375f));
  x = fp(x - fp(e*(-2.12194440e-4f)));
  var y = 1.9875691500e-4f;
  y = fp(fp(y*x) + 1.3981999507e-3f);
  y = fp(fp(y*x) + 8.3334519073e-3f);
  y = fp(fp(y*x) + 4.1665795894e-2f);
  y = fp(fp(y*x) + 1.6666665459e-1f);
  y = fp(fp(y*x) + 5.0000001201e-1f);
  y = fp(fp(fp(y*fp(x*x)) + x) + 1.0);
  return fp(y * bitcast<f32>(u32(i32(e)+127) << 23u));
}

// Bilinear sampling in the original order. For a run moving one texel
// per pixel, match ReadAlong's snapped origin (including float rounding).
fn samplePlane(k: u32, c: u32, at: vec2f, span: vec2f, lane: u32) -> f32 {
  let base = p[k+c];
  if (base == 0u) { return 0.0; }
  let origin = vec2f(value(k+8u),value(k+9u));
  let scale = vec2f(value(k+10u),value(k+11u));
  let stepX = fp(fp(fp(span.y-span.x)*scale.x)*(1.0f/7.0f));
  let uv = fp2(fp2(at-origin)*scale);
  var pos = floor(uv);
  var weight = fp2(uv-pos);
  if (stepX > 0.998 && stepX < 1.002) {
    let start = vec2f(fp(fp(span.x-origin.x)*scale.x),uv.y);
    if (all(abs(start) < vec2f(1e6))) {
      let near = vec2f(1.0/1024.0);
      pos = floor(fp2(fp2(start+near)+vec2f(1048576.0))) - vec2f(1048576.0);
      let part = fp2(start-pos);
      weight = select(part,vec2f(0.0),part < near);
      pos.x += f32(lane);
    }
  }
  // Keep the original grid while rounding. Only the storage coordinates
  // use the cropped origin. The border of a point picture is all zero.
  pos -= vec2f(f32(p[k+12u]), f32(p[k+13u]));
  let lo = vec2f(f32(i32(p[k+5u])));
  let hi = vec2f(f32(p[k+6u]), f32(p[k+7u]));
  let a = vec2i(clamp(pos,lo,hi));
  let b = vec2i(clamp(pos+vec2f(1.0),lo,hi));
  let pitch = p[k+4u];
  let r = base + u32(a.y)*pitch;
  let s = base + u32(b.y)*pitch;
  let t0 = blend(texel(r+u32(a.x)),texel(r+u32(b.x)),weight.x);
  let t1 = blend(texel(s+u32(a.x)),texel(s+u32(b.x)),weight.x);
  return blend(t0,t1,weight.y);
}
`;

const noise = /* wgsl */ `
fn grad(h: u32, x: f32, y: f32, z: f32) -> f32 {
  let k = perm[h] & 15u;
  let a = select(y, x, k < 8u);
  let b = select(select(z, x, (k & 13u) == 12u), y, k < 4u);
  return fp(select(a,-a,(k & 1u) != 0u) + select(b,-b,(k & 2u) != 0u));
}

fn fade(t: f32) -> f32 {
  let q = fp(fp(t * fp(fp(t*6.0)-15.0)) + 10.0);
  return fp(fp(fp(t*t)*t)*q);
}

fn lattice(f: f32) -> u32 { return u32(f-floor(f/256.0)*256.0) & 255u; }

fn perlin(a: f32, b: f32, c: f32) -> f32 {
  let i = lattice(floor(a));
  let j = lattice(floor(b));
  let k = lattice(floor(c));
  let x = fp(a-floor(a));
  let y = fp(b-floor(b));
  let z = fp(c-floor(c));
  let u = fade(x);
  let v = fade(y);
  let w = fade(z);
  let x1 = fp(x-1.0);
  let y1 = fp(y-1.0);
  let z1 = fp(z-1.0);
  let l = perm[i]+j;
  let r = perm[i+1u]+j;
  let aa = perm[l]+k;
  let ab = perm[l+1u]+k;
  let ba = perm[r]+k;
  let bb = perm[r+1u]+k;
  let front = blend(blend(grad(aa,x,y,z),grad(ba,x1,y,z),u),
                    blend(grad(ab,x,y1,z),grad(bb,x1,y1,z),u),v);
  let back = blend(blend(grad(aa+1u,x,y,z1),grad(ba+1u,x1,y,z1),u),
                   blend(grad(ab+1u,x,y1,z1),grad(bb+1u,x1,y1,z1),u),v);
  return blend(front,back,w);
}

fn octaves(a: f32, b: f32, c: f32, count: u32) -> f32 {
  var x = a;
  var y = b;
  var z = c;
  var sum = 0.0f;
  var norm = 0.0f;
  var amp = 1.0f;
  for (var i = 0u; i < count; i++) {
    if (i != 0u) {
      x = hold(fp(fp(x*2.03)+17.1));
      y = hold(fp(fp(y*2.03)+3.7));
      z = hold(fp(fp(z*1.6)+5.3));
    }
    sum = fp(sum + fp(amp*perlin(x,y,z)));
    norm += amp;
    amp *= 0.5;
  }
  return divide(sum,norm);
}
`;

// Collapse a left-to-right reduction of offset samples into a small
// loop. sum() is expanded by the original compiler. Re-emitting dozens
// of copies of the bilinear sampler can stall a driver for seconds.
function reduction(nodes, end) {
  let item = end, offsets = [], sample;
  for (;;) {
    const limit = nodes[item];
    const add = limit[0] === 28 && nodes[limit[1]];
    const more = add && add[0] === 4;
    const [op, u, v, along, channel] = nodes[more ? add[2] : item];
    if (op !== 3 || !along) return;
    const axis = nodes[v];
    if ((axis[0] !== 4 && axis[0] !== 5) || nodes[axis[2]][0] !== 0) return;
    const offset = nodes[axis[2]][1];
    if (!sample) sample = { u, y: axis[1], channel, op: axis[0] };
    if (u !== sample.u || axis[1] !== sample.y || channel !== sample.channel || axis[0] !== sample.op) return;
    offsets.push(offset);
    if (!more) break;
    item = add[1];
  }
  if (offsets.length < 4) return;
  offsets.reverse();
  const stride = offsets[1]-offsets[0];
  if (stride <= 0 || !offsets.every((n,i) => n === offsets[0] + i*stride)) return;
  return { ...sample, first: offsets[0], stride, count: offsets.length };
}

// Only the compiler and the sim scheduler can establish alignment.
// Everything else goes through the ordinary checked sampler.
function neighbour(nodes, index, axis) {
  const [op, a, b, , aux] = nodes[index];
  if (op === 1 && aux === axis) return 0;
  if ((op !== 4 && op !== 5) || nodes[b][0] !== 0 || !nodes[b][4]) return;
  if (nodes[a][0] === 1 && nodes[a][4] === axis) return op === 4 ? 1 : -1;
}

// The op numbers are the enum Op in MadeTags.cpp. Constant nodes here
// refer to whole-picture values in the dispatch parameters. A node always
// refers to earlier nodes. Code generation is bounded by the C++ compiler.
const pictureWords = 14;

function shader(code, mask) {
  if (!(mask & (1 << 20))) return; // A cached Wasm module has shorter picture records.
  const nodes = [];
  for (let i = 5; i < code.length; i += 5) nodes.push(code.subarray(i, i + 5));
  const live = new Set(), spans = new Set(), loops = new Map(), aligned = new Map();
  for (let i = 0; i < 4; ++i) if (mask & (1 << i)) live.add(code[i]);
  let samples = 0, octaves = 0;
  for (let i = nodes.length - 1; i >= 0; --i) {
    if (!live.has(i)) continue;
    const [op, a, b, c, aux] = nodes[i];
    if (op < 3) continue;
    if (op === 28) {
      const loop = reduction(nodes,i);
      if (loop) {
        loops.set(i,loop);
        live.add(loop.u);
        live.add(loop.y);
        spans.add(loop.u);
        ++samples;
        continue;
      }
    }
    if (op === 3 && c && (mask & (16 << (aux >> 2)))) {
      const x = neighbour(nodes,a,0), y = neighbour(nodes,b,1);
      if (x != null && y != null) {
        const k = 10 + (aux >> 2)*pictureWords + (aux & 3);
        aligned.set(i, `texel(p[${k}] + dst${x ? (x>0 ? ' + 1u' : ' - 1u') : ''}${y ? (y>0 ? ' + ' : ' - ')+'(p[0]+2u)' : ''})`);
        continue;
      }
    }
    live.add(a);
    if (b >= 0) live.add(b);
    if (op === 3) {
      if (c) spans.add(a);
      samples++;
    } else if (c >= 0) live.add(c);
    if (op === 31) octaves += aux;
    if (spans.has(i)) { spans.add(a); spans.add(b); }
  }
  if (samples > 96 || octaves > 32) return;
  const base = 10 + 15*pictureWords;
  const xStart = base + code[4];
  let body = common + (octaves ? noise : '') + `
@compute @workgroup_size(16, 8)
fn run(@builtin(global_invocation_id) id: vec3u) {
  if (id.x >= p[0] || id.y >= p[1]) { return; }
  zero = plane[0];
  let lane = id.x & 127u;
  let dx = value(6u);
  let origin = value(${xStart}u + (id.x >> 7u));
  let y = value(${xStart}u + p[9] + id.y);
  let dx7 = fp(dx*7.0);
  let stepX = fp(dx*f32(lane));
  let x = fp(origin + stepX);
  let bx0 = fp(origin - value(7u));
  let bx = fp(bx0 + stepX);
  let by = fp(y - value(8u));
  let dst = id.y*(p[0]+2u) + id.x;
`;
  const reads = new Map();
  const pair = i => reads.get(i) || 'vec2f(v' + i + ')';
  for (let i = 0; i < nodes.length; i++) {
    if (!live.has(i)) continue;
    const [op, ia, ib, ic, aux] = nodes[i];
    const a = 'v'+ia, b = 'v'+ib, c = 'v'+ic;
    if (aligned.has(i)) {
      body += `  let v${i} = ${aligned.get(i)};\n`;
      continue;
    }
    if (loops.has(i)) {
      const { u, y, channel, op, first, stride, count } = loops.get(i);
      body += `
  var v${i} = 0.0f;
  for (var j = 0u; j < ${count}u + zero; j++) {
    let v = fp(v${y} ${op===4 ? '+' : '-'} value(${base+first}u + j*${stride}u));
    let tap = samplePlane(${10+(channel>>2)*pictureWords}u,${channel&3}u,vec2f(v${u},v),${pair(u)},lane);
    v${i} = select(hold(fp(v${i} + tap)),tap,j == 0u);
  }
`;
      continue;
    }
    let expr, span;
    switch (op) {
      case 0: expr = `value(${base+ia}u)`; break;
      case 1:
        expr = ['x','y','bx','by'][aux];
        if (aux === 0) span = 'vec2f(origin,fp(origin+dx7))';
        if (aux === 2) span = 'vec2f(bx0,fp(bx0+dx7))';
        break;
      case 3: {
        const k = 10 + (aux >> 2)*pictureWords;
        expr = `samplePlane(${k}u,${aux & 3}u,vec2f(${a},${b}),${ic ? pair(ia) : 'vec2f(0.0)'},lane)`;
        break;
      }
      case 4: case 5: case 6: {
        const symbol = ['+', '-', '*'][op-4];
        expr = `fp(${a} ${symbol} ${b})`;
        if (reads.has(ia) || reads.has(ib)) span = `fp2(${pair(ia)} ${symbol} ${pair(ib)})`;
        break;
      }
      case 7: expr = `divide(${a},${b})`; break;
      case 8: expr = `min(${a},${b})`; break;
      case 9: expr = `max(${a},${b})`; break;
      case 10: case 11: case 12: case 13:
        expr = `f32(${a} ${['<','<=','==','!='][op-10]} ${b})`;
        break;
      case 14: case 15: expr = `f32((${a} != 0.0) ${op===14 ? '&' : '|'} (${b} != 0.0))`; break;
      case 18: expr = '-' + a; break;
      case 19: expr = `f32(${a} == 0.0)`; break;
      case 20: expr = `abs(${a})`; break;
      case 21: expr = `sign(${a})`; break;
      case 22: expr = `floor(${a})`; break;
      case 23: expr = `root(${a})`; break;
      case 24: expr = `exponential(${a})`; break;
      case 28: expr = `hold(${a})`; break;
      case 29: expr = a; break;
      case 30: expr = `select(${c},${b},${a} != 0.0)`; break;
      case 31: expr = `octaves(${a},${b},${c},${aux}u)`; break;
      default: return; // Keep unsupported instructions on the CPU.
    }
    body += `  let v${i} = ${expr};\n`;
    if (span && spans.has(i)) {
      body += `  let s${i} = ${span};\n`;
      reads.set(i,'s'+i);
    }
  }
  if (mask & (1 << 19)) {
    // Match LayerRows::Part, in B,G,R,transparency order. Protect each
    // rounded intermediate from multiply-add contraction before truncation.
    body += `
  let coverage = clamp(hold(v${code[3]}), 0.0, 1.0);
  if (coverage > 0.0) {
    let loc = p[2] + id.y*p[3] + id.x;
    let shifts = vec4u(0u,8u,16u,24u);
    let old = vec4f((vec4u(plane[loc]) >> shifts) & vec4u(255u));
    let raw = vec4f(hold(v${code[2]}),hold(v${code[1]}),hold(v${code[0]}),0);
    let src = fp4(clamp(raw,vec4f(0),vec4f(1))*255.0);
    let a = fp(coverage*value(4u));
    let dither = value(p[5] + (id.y&3u)*4u + (id.x&3u));
    let delta = fp4(fp4(src-old)*a);
    let channels = vec4u(clamp(fp4(fp4(old+delta)+vec4f(dither)),vec4f(0),vec4f(255)));
    plane[loc] = channels.x | (channels.y<<8u) | (channels.z<<16u) | (channels.w<<24u);
  }
`;
  } else for (let c = 0; c < 4; c++) {
    if (mask & (1 << c)) body += `  plane[p[${c+2}] + dst] = bitcast<u32>(hold(v${code[c]}));\n`;
  }
  return body + '}\n';
}

// A single outstanding batch is guaranteed by render-worker.mjs. The
// transfer list interleaves GPU dispatches with copies of history planes.
// Wasm memory stays untouched until *all* the requested planes are mapped.
export class WebGrid {
  constructor(device) {
    this.device = device;
    this.pictureWords = pictureWords;
    this.pipelines = new Map();
    this.layout = device.createBindGroupLayout({ entries: [
      { binding: 0, visibility: GPUShaderStage.COMPUTE, buffer: { type: 'storage' } },
      { binding: 1, visibility: GPUShaderStage.COMPUTE, buffer: { type: 'read-only-storage', hasDynamicOffset: true } },
      { binding: 2, visibility: GPUShaderStage.COMPUTE, buffer: { type: 'read-only-storage' } },
    ]});
    this.pipelineLayout = device.createPipelineLayout({ bindGroupLayouts: [this.layout] });
    device.lost.then(() => { this.lost = true; });
  }

  pipeline(code, mask) {
    const key = mask + '/' + code.join(',');
    if (this.pipelines.has(key)) return this.pipelines.get(key);
    const source = shader(code, mask);
    let pipeline;
    if (source) {
      const module = this.device.createShaderModule({ code: source });
      pipeline = {};
      pipeline.pending = this.device.createComputePipelineAsync({
        layout: this.pipelineLayout, compute: { module, entryPoint: 'run' }
      }).then(p => { pipeline.ready = p; }, e => { pipeline.error = e; });
    }
    if (this.pipelines.size >= 64) this.pipelines.delete(this.pipelines.keys().next().value);
    this.pipelines.set(key, pipeline);
    return pipeline;
  }

  reserve(name, bytes, usage) {
    if (this[name]?.size >= bytes) return;
    this[name]?.destroy();
    this[name] = this.device.createBuffer({ size: Math.max(4096,2**Math.ceil(Math.log2(bytes))), usage });
  }

  // A grid failure (-1) and loss of the entire device (-2) are distinct.
  async run(heap, batch, background) {
    if (this.lost) return -2;
    const { device } = this;
    const { queue } = device;
    const [calls, count, transfers, moves, params, length, words, perm] = new Uint32Array(heap.buffer,batch,8);
    const [previous, next] = new BigUint64Array(heap.buffer, batch+32, 2);
    const jobs = new Uint32Array(heap.buffer,calls,4*count);
    const copy = new Uint32Array(heap.buffer,transfers,4*moves);
    const input = new Uint32Array(heap.buffer,params,length);
    let bytes = 0, windowSize = 0;
    for (let i = 0; i < copy.length; i += 4) if (copy[i]) bytes += 4*copy[i+3];
    for (let i = 3; i < jobs.length; i += 4) {
      const end = i+4 < jobs.length ? jobs[i+4] : length;
      windowSize = Math.max(windowSize,4*(end-jobs[i]));
    }
    const limit = Math.min(device.limits.maxStorageBufferBindingSize, 128*1024*1024);
    if (!bytes || bytes > limit || words*4 > limit || length*4+windowSize > limit) return 0;

    device.pushErrorScope('out-of-memory');
    device.pushErrorScope('validation');
    let scopes = true;
    try {
      // The per-batch key avoids reparsing the same program for every
      // step. Across batches key on content, never a recycled Wasm address.
      const byAddress = new Map();
      const pipelines = [];
      for (let i = 0; i < jobs.length; i += 4) {
        const key = jobs[i]*2097152 + jobs[i+2];
        if (!byAddress.has(key))
          byAddress.set(key,this.pipeline(new Int32Array(heap.buffer,jobs[i],jobs[i+1]),jobs[i+2]));
        pipelines.push(byAddress.get(key));
      }
      if (pipelines.some(p => !p)) return 0;
      // Don't block playback on shader compilation. While warming up in
      // auto mode, make short jobs on the CPU. A long seek or an explicit
      // WebGPU request waits once and runs the entire batch on the device.
      if (background && pipelines.some(p => !p.ready && !p.error)) return 0;
      if (!background) await Promise.all(pipelines.map(p => p.pending));
      const failed = pipelines.find(p => p.error);
      if (failed) throw failed.error;
      const { STORAGE, COPY_DST, COPY_SRC, MAP_READ } = GPUBufferUsage;
      // The CPU gets every checkpoint even when the next batch can reuse
      // a copy left on the device. Ordinary layers may use spare storage
      // after the retained planes, but must never overwrite one silently.
      const last = this.resident;
      let base = 0;
      if (!next && last && last.end + words*4 <= this.storage.size) base = last.end;
      else this.resident = null;
      this.reserve('storage',words*4,STORAGE | COPY_DST | COPY_SRC);
      const reuse = previous && last?.serial === previous && last.buffer === this.storage ? last : null;
      this.reserve('parameters',length*4 + windowSize,STORAGE | COPY_DST);
      this.reserve('readback',bytes,MAP_READ | COPY_DST);
      if (!this.permutation) {
        this.reserve('permutation',2048,STORAGE | COPY_DST);
        queue.writeBuffer(this.permutation,0,heap.buffer,perm,2048);
      }
      const group = device.createBindGroup({
        layout: this.layout, entries: [
          { binding: 0, resource: { buffer: this.storage, offset: base, size: words*4 } },
          { binding: 1, resource: { buffer: this.parameters, size: windowSize } },
          { binding: 2, resource: { buffer: this.permutation } },
        ],
      });
      queue.writeBuffer(this.parameters,0,input);
      const encoder = device.createCommandEncoder();
      for (let i = 0; i < copy.length; i += 4) {
        if (copy[i]) continue;
        const offset = base + 4*copy[i+1], n = 4*copy[i+3];
        const plane = reuse?.planes.get(copy[i+2]);
        if (plane && plane.offset === offset && plane.size === n) continue;
        if (copy[i+2]) send(queue,this.storage,offset,heap.buffer,copy[i+2],n);
        else encoder.clearBuffer(this.storage,offset,n);
      }
      let pass, cursor = 0, pos = 0;
      for (let j = 0; j < count; j++) {
        const at = jobs[j*4+3];
        pass ??= encoder.beginComputePass();
        pass.setPipeline(pipelines[j].ready);
        pass.setBindGroup(0,group,[4*at]);
        pass.dispatchWorkgroups(Math.ceil(input[at]/16),Math.ceil(input[at+1]/8));
        while (cursor < copy.length && copy[cursor] <= j+1) {
          if (copy[cursor]) {
            pass?.end();
            pass = null;
            const n = 4*copy[cursor+3];
            encoder.copyBufferToBuffer(this.storage,base+4*copy[cursor+1],this.readback,pos,n);
            pos += n;
          }
          cursor += 4;
        }
      }
      pass?.end();
      queue.submit([encoder.finish()]);
      const validation = device.popErrorScope(), allocation = device.popErrorScope();
      scopes = false;
      const [invalid, oom] = await Promise.all([validation, allocation,
        this.readback.mapAsync(GPUMapMode.READ,0,bytes)]);
      if (invalid || oom) throw invalid || oom;
      if (this.lost) return -2;
      const result = new Uint8Array(this.readback.getMappedRange(0,bytes));
      const saved = next && { serial: next, buffer: this.storage, planes: new Map(), end: 0 };
      pos = 0;
      for (let i = 0; i < copy.length; i += 4) {
        if (!copy[i]) continue;
        const n = 4*copy[i+3];
        heap.set(result.subarray(pos,pos+n),copy[i+2]);
        // Intermediate transfers may have been overwritten later in
        // this very batch. Only the last dispatch can establish a match.
        if (saved && copy[i] === count) {
          const offset = 4*copy[i+1];
          saved.planes.set(copy[i+2], { offset, size: n });
          saved.end = Math.max(saved.end, Math.ceil((offset+n)/256)*256);
        }
        pos += n;
      }
      if (saved?.end) this.resident = saved;
      return 1;
    } catch (error) {
      this.error = error.message || String(error);
      return this.lost ? -2 : -1;
    } finally {
      if (scopes) {
        // No work was submitted. In particular do not wait here for
        // validation of a shader being compiled in the background.
        device.popErrorScope().catch(() => {});
        device.popErrorScope().catch(() => {});
      } else if (this.readback.mapState === 'mapped') this.readback.unmap();
    }
  }

  destroy() {
    this.resident = null;
    this.storage?.destroy();
    this.parameters?.destroy();
    this.readback?.destroy();
    this.permutation?.destroy();
    this.pipelines.clear();
  }
}
