import { WebGrid } from './grid.mjs';
import { WebParticles } from './particles.mjs';

// One Wasm Job is a chain of coverage passes. Keep intermediate planes
// on the device and map only the final plane. See gpu/Device.h and blur.comp.
const shader = /* wgsl */ `
override paired: bool;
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

@compute @workgroup_size(16, 16)
fn coverage(@builtin(global_invocation_id) xy: vec3<u32>) {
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

const passWords = 9, passBytes = passWords * 4, maxPasses = 256;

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
    this.particles = new WebParticles(device);
    this.pairedEdges = true;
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

  reserve(bytes) {
    if (this.size >= bytes) return;
    const { device } = this;
    const limit = Math.min(device.limits.maxStorageBufferBindingSize, device.limits.maxBufferSize);
    if (bytes > limit) throw new Error('WebGPU storage buffer too large');
    const size = Math.min(limit, Math.max(4096, 2 ** Math.ceil(Math.log2(bytes))));
    this.storage?.destroy();
    this.readback?.destroy();
    this.storage = device.createBuffer({
      size, usage: GPUBufferUsage.STORAGE | GPUBufferUsage.COPY_SRC | GPUBufferUsage.COPY_DST
    });
    this.readback = device.createBuffer({
      size: size / 2, usage: GPUBufferUsage.MAP_READ | GPUBufferUsage.COPY_DST
    });
    this.group = device.createBindGroup({
      layout: this.pipeline[0].getBindGroupLayout(0), entries: [
        { binding: 0, resource: { buffer: this.storage } },
        { binding: 1, resource: { buffer: this.uniform, size: passBytes } }
      ]
    });
    this.size = size;
  }

  async run(heap, data, words, passes, count) {
    if (this.error) return 0;
    const { device, stride, params } = this;
    const queue = device.queue;
    const input = new Uint32Array(heap.buffer, passes, count * passWords);
    const [w, h] = input;
    const pitch = input[4] >= 2 ? Math.ceil(w / 2) : w;
    if (input[4] >= 2 && words !== pitch * h) {
      this.error = 'Incompatible Wasm and WebGPU edge layouts';
      return 0;
    }
    const bytes = 4 * pitch * h;
    const output = input[(count - 1) * passWords + 3] * 4;
    try {
      device.pushErrorScope('out-of-memory');
      device.pushErrorScope('validation');
      let validation, allocation;
      try {
        this.reserve(words * 4 + bytes);
        for (let i = 0; i < count; i++)
          params.set(input.subarray(i * passWords, (i + 1) * passWords), i * stride / 4);
        queue.writeBuffer(this.storage, 0, heap.buffer, data, 4 * words);
        queue.writeBuffer(this.uniform, 0, params.buffer, 0, count * stride);
        const encoder = device.createCommandEncoder();
        const pass = encoder.beginComputePass();
        pass.setPipeline(this.pipeline[input[4] >= 2 ? 1 : 0]);
        for (let i = 0; i < count; i++) {
          pass.setBindGroup(0, this.group, this.offsets, i, 1);
          pass.dispatchWorkgroups(Math.ceil(pitch / 16), Math.ceil(h / 16));
        }
        pass.end();
        encoder.copyBufferToBuffer(this.storage, output, this.readback, 0, bytes);
        queue.submit([encoder.finish()]);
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
    this.particles.destroy();
    this.uniform.destroy();
    this.storage?.destroy();
    this.readback?.destroy();
    this.device.destroy();
  }
}
