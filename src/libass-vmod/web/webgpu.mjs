import { WebGrid } from './grid.mjs';
import { WebLight, send } from './light.mjs';
import { WebFrame } from './frame.mjs';
import { WebParticles } from './particles.mjs';

// One Wasm Job is a chain of coverage passes. Keep intermediate planes
// on the device and map only the final plane. See gpu/Device.h and blur.comp.
const shader = /* wgsl */ `
override paired: bool;
override verticalRows: u32 = 8u;
struct Pass {
  w: u32, h: u32, src: u32, dst: u32,
  operation: u32, radius: u32, loss: u32, fine: u32, factor: f32,
}
@group(0) @binding(0) var<storage, read_write> plane: array<u32>;
@group(0) @binding(1) var<uniform> p: Pass;

// Edge blur stores two samples in one word. No sum can carry into
// the other lane. A 3x3 pass is bounded by 16 * (255 * 16) = 65280.
fn across(i: u32, before: u32, after: u32) -> u32 {
  let c = plane[i];
  let left = (c << 16u) | (plane[i-before] >> 16u);
  let right = (c >> 16u) | (plane[i+after] << 16u);
  return 2u*c + left + right;
}

fn split(v: u32) -> vec2<u32> {
  return vec2<u32>(v & 65535u, v >> 16u);
}

fn edgePair(x: u32, y: u32, i: u32) -> u32 {
  let pitch = (p.w+1u) >> 1u;
  let c = plane[i];
  let first = x == 0u;
  let last = x+1u == pitch;
  let odd = 2u*x+1u == p.w;
  if (p.operation == 2u) {
    if (y == 0u || y+1u == p.h) { return c; }
    // Keep the outermost pixel, including a single pixel in the last word.
    let before = select(1u,0u,first);
    let after = select(1u,0u,last);
    let s = split(across(i-pitch,before,after) + 2u*across(i,before,after) + across(i+pitch,before,after));
    let mid = split(c);
    let loss = vec2<u32>(p.loss);
    let keep = (s == mid*16u) | vec2<bool>(first || odd,last);
    let v = select((max(s,loss)-loss) >> vec2<u32>(4u),mid,keep);
    return v.x | (v.y << 16u);
  }

  // The two fractional passes use zero outside the plane.
  var a = 0u;
  var b = 0u;
  if (p.operation == 4u) {
    if (!first) { a = plane[i-1u]; }
    if (!last) { b = plane[i+1u]; }
    a = (c << 16u) | (a >> 16u);
    b = (c >> 16u) | (b << 16u);
  } else {
    if (y > 0u) { a = plane[i-pitch]; }
    if (y+1u < p.h) { b = plane[i+pitch]; }
  }
  let sum = split(a+b)*p.radius + split(c)*(256u-2u*p.radius);
  let v = (sum + vec2<u32>(128u)) >> vec2<u32>(8u);
  return v.x | select(v.y << 16u,0u,odd);
}

fn filterAxis(x: u32, y: u32, i: u32) -> u32 {
  let down = p.operation == 1u;
  let at = select(x,y,down);
  let n = select(p.w,p.h,down);
  let d = select(1u,p.w,down);
  let c = plane[i];
  let weights = p.w*p.h;
  var s = c;
  if (p.radius > 0u) {
    s *= plane[weights];
    for (var t = 1u; t <= p.radius; t++) {
      var pair = 0u;
      if (at >= t) { pair += plane[i-d*t]; }
      if (at+t < n) { pair += plane[i+d*t]; }
      s += pair * plane[weights+t];
    }
  }
  let v = f32(s)*p.factor;
  let coverage = u32(round(v));
  if (!down) { return coverage; }
  let fine = select(0u, min(65280u,u32(v*256.0+0.5)), p.fine != 0u);
  return min(255u,coverage) | (fine<<8u);
}

// Four byte samples per invocation. The last word of each input row
// is zero-padded. Lanes past the right edge never cross into other lanes
// in the second pass and the host drops those lanes on unpack.
fn expandBytes(v: u32) -> vec4<u32> {
  return (vec4<u32>(v) >> vec4<u32>(0u,8u,16u,24u)) & vec4<u32>(255u);
}

fn blurRow4(x: u32, index: u32, pitch: u32) {
  let weights = p.src + pitch*p.h;
  let i = p.src + index;
  var l = expandBytes(plane[i]);
  var r = l;
  var s = l;
  if (p.radius > 0u) {
    s *= plane[weights];
    for (var t=1u; t<=p.radius; t+=4u) {
      let d = (t+3u) >> 2u;
      var a = vec4<u32>(0u);
      var b = vec4<u32>(0u);
      if (x >= d) { a = expandBytes(plane[i-d]); }
      if (x+d < pitch) { b = expandBytes(plane[i+d]); }
      s += (vec4<u32>(a.w,l.xyz) + vec4<u32>(r.yzw,b.x)) * plane[weights+t];
      if (t+1u <= p.radius) { s += (vec4<u32>(a.zw,l.xy) + vec4<u32>(r.zw,b.xy)) * plane[weights+t+1u]; }
      if (t+2u <= p.radius) { s += (vec4<u32>(a.yzw,l.x) + vec4<u32>(r.w,b.xyz)) * plane[weights+t+2u]; }
      if (t+3u <= p.radius) { s += (a+b)*plane[weights+t+3u]; }
      l = a;
      r = b;
    }
  }
  // The horizontal result is at most 255*64. Keep the same round()
  // and exact integer representation as the scalar WebGPU path.
  let v = vec4<u32>(round(vec4<f32>(s)*p.factor));
  plane[p.dst+2u*index] = v.x | (v.y<<16u);
  plane[p.dst+2u*index+1u] = v.z | (v.w<<16u);
}

fn load4(i: u32) -> vec4<u32> {
  return vec4<u32>(split(plane[i]),split(plane[i+1u]));
}

fn colSum4(y: u32, i: u32, pitch: u32) -> vec4<u32> {
  let weights = p.dst + pitch*p.h;
  let at = p.src+2u*i;
  var s = load4(at);
  if (p.radius > 0u) {
    s *= plane[weights];
    for (var t=1u; t<=p.radius; t++) {
      let d = 2u*t*pitch;
      var pair = vec4<u32>(0u);
      if (y >= t) { pair += load4(at-d); }
      if (y+t < p.h) { pair += load4(at+d); }
      s += pair*plane[weights+t];
    }
  }
  return s;
}

fn writeCol4(i: u32, s: vec4<u32>) {
  let v = min(vec4<u32>(255u),vec4<u32>(round(vec4<f32>(s)*p.factor)));
  plane[p.dst+i] = v.x | (v.y<<8u) | (v.z<<16u) | (v.w<<24u);
}

// Each nonzero byte of loss is one symmetric, unit-weight box radius.
// Taps from 1 outwards are checked on the host. The centre is truncated
// differently from its neighbours, so its signed correction is separate.
// Addition and subtraction are modulo 2^32, as in the original sum.
fn slideCol4(y: u32, i: u32, pitch: u32) {
  let weights = p.dst + pitch*p.h;
  let centre = plane[weights] - plane[weights+1u];
  let stride = 2u*pitch;
  var s = colSum4(y,i,pitch);
  writeCol4(i,s);
  for (var j = 1u; j < verticalRows && y+j < p.h; j++) {
    let row = y+j;
    let at = p.src+2u*(i+j*pitch);
    if (centre != 0u) { s += (load4(at)-load4(at-stride))*centre; }
    for (var boxes = p.loss; boxes != 0u; boxes >>= 8u) {
      let r = boxes & 255u;
      if (row+r < p.h) { s += load4(at+r*stride); }
      if (row > r) { s -= load4(at-(r+1u)*stride); }
    }
    writeCol4(i+j*pitch,s);
  }
}

@compute @workgroup_size(16, 16)
fn coverage(@builtin(global_invocation_id) xy: vec3<u32>) {
  if (!paired && p.fine == 4u) {
    let quads = (p.w+3u) >> 2u;
    if (xy.x >= quads || xy.y >= p.h) { return; }
    if (p.operation == 1u && p.loss != 0u) {
      let y = xy.y*verticalRows;
      if (y < p.h) { slideCol4(y,y*quads+xy.x,quads); }
      return;
    }
    let at = xy.y*quads + xy.x;
    if (p.operation == 0u) { blurRow4(xy.x,at,quads); }
    else { writeCol4(at,colSum4(xy.y,at,quads)); }
    return;
  }
  let pitch = select(p.w,(p.w+1u) >> 1u,paired);
  if (xy.x >= pitch || xy.y >= p.h) { return; }
  let i = xy.y*pitch + xy.x;
  if (paired) {
    plane[p.dst+i] = edgePair(xy.x,xy.y,p.src+i);
  } else {
    plane[p.dst+i] = filterAxis(xy.x,xy.y,p.src+i);
  }
}
`;

const rowShader = shader + /* wgsl */ `var<workgroup> sums: array<u32, 2048>;
var<workgroup> subtotals: array<u32, 256>;
var<workgroup> blocks: array<u32, 16>;
fn atSum(x:i32) -> u32 {
  return select(sums[u32(clamp(x,0,2047))],0u,x<0);
}
fn fourSums(x:i32) -> vec4<u32> {
  return vec4<u32>(atSum(x),atSum(x+1),atSum(x+2),atSum(x+3));
}
fn blurPrefix(lane:u32, row:u32, pitch:u32) {
  let offset = row*pitch;
  let first = lane*2u;
  var a = vec4<u32>();
  var b = vec4<u32>();
  if (first < pitch) { a = expandBytes(plane[p.src+offset+first]); }
  if (first+1u < pitch) { b = expandBytes(plane[p.src+offset+first+1u]); }
  var x = a + vec4<u32>(0u,a.xyz);
  var z = b + vec4<u32>(0u,b.xyz);
  x += vec4<u32>(0u,0u,x.xy);
  z += vec4<u32>(0u,0u,z.xy)+vec4<u32>(x.w);
  subtotals[lane] = z.w;
  workgroupBarrier();
  let start = lane&240u;
  var partial = 0u;
  for (var j = start; j < lane; j++) { partial += subtotals[j]; }
  if ((lane&15u)==15u) { blocks[lane>>4u] = partial + z.w; }
  workgroupBarrier();
  for (var j=0u; j<(lane>>4u); j++) { partial += blocks[j]; }
  x += vec4<u32>(partial);
  z += vec4<u32>(partial);
  for (var j=0u; j<4u; j++) {
    sums[lane*8u+j]=x[j];
    sums[lane*8u+j+4u]=z[j];
  }
  workgroupBarrier();
  let weights = p.src+pitch*p.h;
  let adjust = plane[weights]-plane[weights+1u];
  for (var j=0u; j<2u && first+j<pitch; j++) {
    let at = i32(4u*(first+j));
    var s = select(a,b,j==1u)*adjust;
    for(var boxes=p.loss; boxes!=0u; boxes>>=8u) {
      let r = i32(boxes&255u);
      s += fourSums(at+r)-fourSums(at-r-1);
    }
    let v = vec4<u32>(round(vec4<f32>(s)*p.factor));
    let dst = p.dst+2u*(offset+first+j);
    plane[dst] = v.x | (v.y<<16u);
    plane[dst+1u] = v.z | (v.w<<16u);
  }
}
@compute @workgroup_size(256,1,1)
fn prefixRow(@builtin(local_invocation_index) lane:u32, @builtin(workgroup_id) group:vec3<u32>) {
  blurPrefix(lane,group.y,(p.w+3u)>>2u);
}
`;

const passWords = 9, passBytes = passWords * 4, maxPasses = 256;

// Pack up to four radii, accounting for repeated differences. Return
// zero for arbitrary taps, truncated buffers or small filters. Keep the
// uniform and input layouts identical to the original compact pair.
function compactBoxes(taps, base, r) {
  if (r < 20 || r > 128 || base + r >= taps.length || taps[base+1] > 4) return 0;
  let next = 0, boxes = 0;
  for (let t = r; t >= 1; --t) {
    const w = taps[base+t];
    if (w < next || w > 4) return 0;
    while (next < w) { boxes = (boxes << 8) | t; ++next; }
  }
  return boxes >>> 0;
}

export class WebGPUCoverage {
  static async create(module, adapter) {
    if (typeof WebAssembly.Suspending !== 'function' || typeof WebAssembly.promising !== 'function')
      throw new Error('WebAssembly JSPI unavailable');
    if (adapter === undefined) adapter = await globalThis.navigator?.gpu?.requestAdapter();
    if (!adapter) throw new Error('WebGPU adapter unavailable');
    const device = await adapter.requestDevice();
    try {
      const layout = device.createBindGroupLayout({ entries: [
        { binding: 0, visibility: GPUShaderStage.COMPUTE, buffer: { type: 'storage' } },
        { binding: 1, visibility: GPUShaderStage.COMPUTE,
          buffer: { type: 'uniform', hasDynamicOffset: true, minBindingSize: passBytes } },
      ] });
      // A job contains either packed edge passes or a Gaussian pair.
      // Both kernels share the same bindings and can compile concurrently.
      const bindings = device.createPipelineLayout({ bindGroupLayouts: [layout] });
      const code = device.createShaderModule({ code: shader });
      const compile = paired => device.createComputePipelineAsync({
        layout: bindings, compute: { module: code, entryPoint: 'coverage', constants: { paired } }
      });
      const pipeline = await Promise.all([compile(false), compile(true)]);
      // Dispose of the device below if its worker could not open the track.
      const wasm = await module;
      if (!wasm) throw new Error('Renderer initialization failed');
      return new WebGPUCoverage(wasm, device, pipeline);
    } catch (error) {
      device.destroy();
      throw error;
    }
  }

  constructor(module, device, pipeline) {
    this.webgpu = true;
    this.grid = new WebGrid(device);
    this.light = new WebLight(device);
    this.frame = new WebFrame(device);
    this.particles = new WebParticles(device);
    this.pairedEdges = true;
    this.gaussianBytes = 1;
    this.gaussianBatch = 1;
    this.render = WebAssembly.promising(module._vmod_render);
    this.renderStill = WebAssembly.promising(module._vmod_render_still);
    this.renderRegion = WebAssembly.promising(module._vmod_render_region);
    this.renderPresent = WebAssembly.promising(module._vmod_render_present);
    this.device = device;
    this.pipeline = pipeline;
    this.size = 0;
    const align = device.limits.minUniformBufferOffsetAlignment;
    this.stride = Math.ceil(passBytes / align) * align;
    this.offsets = Uint32Array.from({ length: maxPasses }, (_, i) => i * this.stride);
    this.params = new Uint32Array(this.stride * maxPasses / 4);
    this.uniform = device.createBuffer({
      size: this.params.byteLength, usage: GPUBufferUsage.UNIFORM | GPUBufferUsage.COPY_DST
    });
    device.lost.then(info => { this.error = info.message || 'WebGPU device lost'; });
  }

  reserve(bytes, stream = false) {
    const read = stream ? bytes : Math.ceil(bytes / 2);
    if (this.size >= bytes && this.readback.size >= read) return;
    const { device } = this;
    const limit = Math.min(device.limits.maxStorageBufferBindingSize, device.limits.maxBufferSize);
    if (bytes > limit) throw new Error('WebGPU storage buffer too large');
    const size = stream ? bytes : Math.min(limit, Math.max(4096, 2 ** Math.ceil(Math.log2(bytes))));
    this.storage?.destroy();
    this.readback?.destroy();
    this.storage = device.createBuffer({
      size, usage: GPUBufferUsage.STORAGE | GPUBufferUsage.COPY_SRC | GPUBufferUsage.COPY_DST
    });
    this.readback = device.createBuffer({
      size: stream ? size : size / 2, usage: GPUBufferUsage.MAP_READ | GPUBufferUsage.COPY_DST
    });
    this.group = device.createBindGroup({
      layout: this.pipeline[0].getBindGroupLayout(0), entries: [
        { binding: 0, resource: { buffer: this.storage } },
        { binding: 1, resource: { buffer: this.uniform, size: passBytes } }
      ]
    });
    this.size = size;
  }

  // The destination device remains independent of the coverage device.
  // Reuse the exact compact kernel and its relative tap layout there.
  async prepareCanvas(device) {
    const layout = device.createBindGroupLayout({ entries: [
      { binding: 0, visibility: GPUShaderStage.COMPUTE, buffer: { type: 'storage' } },
      { binding: 1, visibility: GPUShaderStage.COMPUTE,
        buffer: { type: 'uniform', hasDynamicOffset: true, minBindingSize: passBytes } }
    ] });
    const module = device.createShaderModule({code: rowShader});
    const bindings = device.createPipelineLayout({ bindGroupLayouts: [layout] });
    const create = (entryPoint,constants={})=>device.createComputePipelineAsync({
      layout: bindings, compute: {module,entryPoint,constants}
    });
    const [pipeline, horizontal] = await Promise.all([create('coverage',{paired:false,verticalRows:32}),create('prefixRow')]);
    const align = device.limits.minUniformBufferOffsetAlignment;
    const stride = Math.ceil(passBytes / align) * align / 4;
    const params = new Uint32Array(stride * 32), factors = new Float32Array(params.buffer);
    let uniform;
    const gaps = new Uint32Array(4*16);
    let gapWords = 0;
    const skip = (start,end) => {
      if (end-start<16384) return;
      gaps[gapWords++]=4*start;
      gaps[gapWords++]=4*end;
    };
    return {
      upload(storage,data,size) {
        let at=0;
        for (let i=0;i<gapWords;i+=2) {
          send(device.queue,storage,at,data.buffer,data.byteOffset+at,gaps[i]-at);
          at=gaps[i+1];
        }
        send(device.queue,storage,at,data.buffer,data.byteOffset+at,size-at);
      },
      // The uploaded prefix contains the images, taps and job table.
      // The shared intermediate follows it on the GPU only.
      plan(words, n) {
        const end = words.length, table = end - 5*n;
        if (n > 16 || table < 4) throw new RangeError('Invalid canvas Gaussian count');
        gapWords=0;
        let scratch = 0, previous=4;
        for (let i=0; i<n; i++) {
          const j=table+5*i, a=i*2*stride;
          const w=words[j]&65535, h=words[j+1]&65535, src=words[j+2], r=words[j+3], divisor=words[j+4];
          const top=words[j]>>>16, tail=words[j+1]>>>16;
          const pitch=Math.ceil(w/4), size=pitch*h;
          if (!w || !h || w>2048 || h>1024 || !r || r>128 || !divisor ||
              size>262144 || top+tail>h || src<previous || src+size+r>=table)
            throw new RangeError('Invalid canvas Gaussian plane');
          previous=src+size+r+1;
          skip(src,src+top*pitch);
          skip(src+size-tail*pitch,src+size);
          scratch = Math.max(scratch, 8*size);
          const slide = size>=16384 && h>=64 ? compactBoxes(words,src+size,r) : 0;
          params.set([w,h,src,end,0,r,slide,4],a);
          factors[a+8] = 64/divisor;
          params.set([w,h,end,src,1,r,slide,4],a+stride);
          factors[a+stride+8] = 1/(64*divisor);
        }
        return scratch;
      },
      encode(encoder, storage, n) {
        // Reused storage is not necessarily zero at this offset. Clear
        // each omitted interval before horizontal or vertical dispatch.
        for (let i=0;i<gapWords;i+=2)
          encoder.clearBuffer(storage,gaps[i],gaps[i+1]-gaps[i]);
        uniform ??= device.createBuffer({
          size: params.byteLength, usage: GPUBufferUsage.UNIFORM | GPUBufferUsage.COPY_DST
        });
        const group = device.createBindGroup({ layout, entries: [
          { binding: 0, resource: { buffer: storage } },
          { binding: 1, resource: { buffer: uniform, size: passBytes } }
        ] });
        device.queue.writeBuffer(uniform,0,params.buffer,0,8*n*stride);
        const pass = encoder.beginComputePass();
        for (let a=0; a<2*n*stride; a+=stride) {
          const scan = params[a+4]===0 && params[a+6];
          pass.setPipeline(scan ? horizontal : pipeline);
          pass.setBindGroup(0,group,[4*a]);
          if (scan) pass.dispatchWorkgroups(1,params[a+1]);
          else pass.dispatchWorkgroups(Math.ceil(params[a]/64),Math.ceil(params[a+1]/(params[a+6] ? 512 : 16)));
        }
        pass.end();
      }
    };
  }

  async run(heap, data, words, passes, count) {
    if (this.error) return 0;
    const { device, stride, params } = this;
    const queue = device.queue;
    const input = new Uint32Array(heap.buffer, passes, count * passWords);
    const [w, h] = input;
    const compact = input[4] === 0 && input[7] === 4;
    const pitch = compact ? Math.ceil(w / 4) : input[4] >= 2 ? Math.ceil(w / 2) : w;
    if (input[4] >= 2 && words !== pitch * h) {
      this.error = 'Incompatible Wasm and WebGPU edge layouts';
      return 0;
    }
    // Independent compact Gaussian pairs use one prefix for their images
    // and taps, followed by a single reusable 16-bit intermediate plane.
    const batch = compact && count > 2;
    const bytes = 4 * (batch ? words : pitch * h);
    const output = batch ? 0 : input[(count - 1) * passWords + 3] * 4;
    try {
      device.pushErrorScope('out-of-memory');
      device.pushErrorScope('validation');
      let validation, allocation;
      try {
        let stream = false;
        if (batch) {
          let scratch = 0;
          for (let i = 0; i < count * passWords; i += 2 * passWords)
            scratch = Math.max(scratch, 8 * Math.ceil(input[i] / 4) * input[i+1]);
          // Split a single job's storage + readback budget equally
          // if the complete batch would overflow its readback buffer.
          const cap = 2 ** Math.ceil(Math.log2(1.5 * scratch));
          const half = cap * 0.75;
          stream = bytes > cap/2 && bytes <= half && 1.5*scratch+516 <= half;
          if (stream) this.reserve(half, true);
          else this.reserve(Math.max(2 * bytes, bytes + scratch));
        } else this.reserve(words * 4 + (compact ? bytes * 2 : bytes));
        const taps = compact ? new Uint32Array(heap.buffer, data, words) : null;
        for (let i = 0; i < count; i++) {
          const j = i * passWords, dest = i * stride / 4;
          params.set(input.subarray(j, j + passWords), dest);
          if (stream) {
            const n = Math.ceil(input[j]/4)*input[j+1]+input[j+5]+1;
            params[dest+2] = (i & 1) ? n : 0;
            params[dest+3] = (i & 1) ? 0 : n;
          }
          if (compact && input[j+4] === 1 && input[j+7] === 4) {
            const cols = Math.ceil(input[j] / 4), rows = input[j+1];
            params[dest+6] = cols*rows >= 16384 && rows >= 64
              ? compactBoxes(taps, input[j+3]+cols*rows, input[j+5]) : 0;
          }
        }
        queue.writeBuffer(this.uniform, 0, params.buffer, 0, count * stride);
        // Independent pairs may reuse the same GPU input and
        // intermediate. Keep their outputs disjoint until the common
        // map succeeds, so a failed dispatch never changes the input.
        const chunk = stream ? 2 : count;
        for (let base = 0; base < count; base += chunk) {
          const at = stream ? input[base * passWords + 2] : 0;
          const end = base + chunk < count ? input[(base+chunk) * passWords + 2] : words;
          const length = 4 * (end-at);
          send(queue, this.storage, 0, heap.buffer, data + 4*at, length);
          const encoder = device.createCommandEncoder();
          const pass = encoder.beginComputePass();
          pass.setPipeline(this.pipeline[input[4] >= 2 ? 1 : 0]);
          for (let i = base; i < base + chunk; i++) {
            pass.setBindGroup(0, this.group, this.offsets, i, 1);
            if (compact) {
              const j = i * passWords;
              const slide = input[j+4] === 1 && params[i * stride / 4 + 6] !== 0;
              pass.dispatchWorkgroups(Math.ceil(input[j] / 64), Math.ceil(input[j+1] / (slide ? 128 : 16)));
            } else pass.dispatchWorkgroups(Math.ceil(pitch / 16), Math.ceil(h / 16));
          }
          pass.end();
          encoder.copyBufferToBuffer(this.storage, output, this.readback, 4*at, stream ? length : bytes);
          queue.submit([encoder.finish()]);
        }
      } finally {
        validation = device.popErrorScope();
        allocation = device.popErrorScope();
      }
      const [invalid, oom] = await Promise.all([validation, allocation,
        this.readback.mapAsync(GPUMapMode.READ, 0, bytes)]);
      try {
        if (invalid || oom) throw invalid || oom;
        if (this.error) return 0;
        heap.set(new Uint8Array(this.readback.getMappedRange(0, bytes)), data);
        return 1;
      } finally { this.readback.unmap(); }
    } catch (error) {
      this.error = error.message || String(error);
      return 0; // The original input is intact. The CPU retries this job.
    }
  }

  destroy() {
    this.grid.destroy();
    this.light.destroy();
    this.frame.destroy();
    this.particles.destroy();
    this.uniform.destroy();
    this.storage?.destroy();
    this.readback?.destroy();
    this.device.destroy();
  }
}
