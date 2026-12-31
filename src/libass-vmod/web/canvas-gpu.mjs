// Direct presentation on the worker's destination. The private packet is
// the same one used by bitmap.mjs. Never transfer it to the main thread.
const shader = `
@group(0) @binding(0) var<storage,read> words: array<u32>;
struct Frame { origin: vec2u, width: u32, packet: i32 };
@group(0) @binding(1) var<uniform> frame: Frame;

struct Surface {
  @builtin(position) pos: vec4f,
  @location(0) @interpolate(flat) rect: vec4u,
  @location(1) @interpolate(flat) mask: vec4u,
};
@vertex fn vertex(@builtin(vertex_index) i:u32,@builtin(instance_index) n:u32) -> Surface {
  var v:Surface;
  if (n==0u) {
    let p=vec2f(f32((i<<1u)&2u),f32(i&2u));
    v.pos=vec4f(p*2.0-1.0,0.0,1.0);
    return v;
  }
  let k=5u+words[1]*((words[3]+31u)>>5u)+(n-1u)*8u;
  let xy=vec2u(words[k],words[k+1u]);
  let wh=vec2u(words[k+2u],words[k+3u]);
  let corner=vec2u((0x32u>>i)&1u,(0x2cu>>i)&1u);
  let pt=vec2f(xy+corner*wh)*2.0/vec2f(f32(frame.width),f32(words[3]));
  v.pos=vec4f(pt.x-1.0,1.0-pt.y,0.0,1.0);
  v.rect=vec4u(xy,wh);
  v.mask=vec4u(words[k+4u]&0x3fffffffu,(wh.x+15u)>>4u,words[k+6u],words[2]);
  return v;
}
fn isolated(p:vec2u,r:vec4u,m:vec4u)->vec4f {
  let d=p-r.xy;
  if(any(d>=r.zw)){return unpack4x8unorm(m.w);}
  let ptr=words[m.x+(d.y>>3u)*m.y+(d.x>>4u)];
  if(ptr==0u){return unpack4x8unorm(m.w);}
  var a=m.z>>24u;
  if(ptr!=1u){
    let off=ptr+(d.y&7u)*16u+(d.x&15u);
    let k=(words[off>>2u]>>(8u*(off&3u)))&255u;
    a=(k*a+127u)/255u;
  }
  let c=vec4u((m.z>>16u)&255u,(m.z>>8u)&255u,m.z&255u,255u);
  let b=vec4u(m.w&255u,(m.w>>8u)&255u,(m.w>>16u)&255u,m.w>>24u);
  return vec4f((b*(255u-a)+c*a+vec4u(127u))/255u)/255.0;
}
fn layers(p: vec2u) -> vec4f {
  let band = 4u + (p.y >> 5u) * 4u;
  var dst = vec4u(0u);
  if (i32(p.x) >= i32(words[band+2u]) && i32(p.x) < i32(words[band+3u])) {
    for (var i = words[band]; i < words[band+1u]; i++) {
      let j = 260u + 12u*i;
      let d = p - vec2u(words[j], words[j+1u]);
      if (any(d >= vec2u(words[j+2u], words[j+3u]))) { continue; }
      var idx: u32;
      if (frame.packet == -3 || frame.packet == -4) {
        idx = words[j+4u] + d.y * words[j+5u] + d.x;
      } else {
        let m = p + vec2u(words[j+4u], words[j+5u]);
        idx = 2u * words[3] + m.y * words[1] + m.x;
      }
      let pair = words[idx >> 1u] >> (16u*(idx & 1u));
      let r = pair & 255u;
      let g = (pair >> 8u) & 255u;
      let mode = words[j+6u];
      let k = select(select(max(r,g)-r, g, mode==1u), r, mode==0u);
      if (k==0u) { continue; }
      let c = words[j+select(9u,8u,i32(d.x)<i32(words[j+7u]))];
      let a = (k * (c >> 24u) + 127u) / 255u;
      let rgb = vec4u((c >> 16u)&255u, (c >> 8u)&255u, c&255u, 255u);
      dst = (dst * (255u-a) + rgb*a + vec4u(127u)) / 255u;
    }
  }
  return vec4f(dst) / 255.0;
}
// A negative packet tag distinguishes this from old 32x8 pixel
// tiles. Evaluate the same two integer /255 roundings as PlainRow128.
fn sharedInk(p: vec2u, at: u32, op: u32, length: u32, base: vec4u) -> vec4u {
  let size=vec2u(words[op+2u],words[op+3u]);
  let map=words[op+4u]&0x3fffffffu;
  let pitch=(size.x+15u)>>4u;
  let ink=words[op+6u];
  let rgb=vec2u(((ink>>16u)&255u)|((ink&255u)<<16u),((ink>>8u)&255u)|0x00ff0000u);
  var dst=base.xy|(base.zw<<vec2u(16u));
  var v=words[op+7u];
  for(var j=0u;j<length;j++){
    if(j!=0u){v=words[at+j];}
    let d=p-vec2u(v&4095u,(v>>12u)&4095u);
    if(any(d>=size)){continue;}
    let ptr=words[map+(d.y>>3u)*pitch+(d.x>>4u)];
    if(ptr==0u){continue;}
    var a=v>>24u;
    if(ptr!=1u){
      let row=ptr+(d.y&7u)*16u+(d.x&15u);
      let k=(words[row>>2u]>>(8u*(row&3u)))&255u;
      let prod=k*a+128u;
      a=(prod+(prod>>8u))>>8u;
    }
    // All weighted sums are at most 255*255+128 so the 16-bit lanes
    // cannot carry. The correction also stays within each lane.
    let sums=dst*(255u-a)+rgb*a+vec2u(0x00800080u);
    let mask=vec2u(0x00ff00ffu);
    let shift=vec2u(8u);
    dst=((sums+((sums>>shift)&mask))>>shift)&mask;
  }
  return vec4u(dst&vec2u(255u),dst>>vec2u(16u));
}
fn atlas(p: vec2u) -> vec4f {
  // A helper invocation in a 2x2 quad can be outside the scissor.
  // Reject it before indexing cells, including unsigned origin underflow.
  if (p.x >= frame.width || p.y >= words[3]) { return vec4f(0.0); }
  let cell = 4u + (p.y>>5u)*(words[1]&65535u) + (p.x>>5u);
  let base = words[2];
  var dst = vec4u(base & 255u, (base>>8u)&255u, (base>>16u)&255u, base>>24u);
  let first = words[cell];
  // Match the CPU list limit even if a packet is malformed.
  let count = min(128u, words[cell+1u]-first);
  // All flagged operations share a single immutable screen-alpha matte.
  // Decode its level once per fragment, before testing the source block.
  var level = 257u;
  for (var i=0u; i<count; i++) {
    let record=words[first+i];
    if ((record&0x80000000u)!=0u) {
      let run=clamp((record>>16u)&255u,1u,count-i);
      dst=sharedInk(p,first+i,record&65535u,run,dst);
      i+=run-1u;
      continue;
    }
    let op=record;
    let d = p - vec2u(words[op],words[op+1u]);
    let w = words[op+2u];
    let height = words[op+3u];
    if (d.x>=w || d.y>=(height&0x7fffffffu)) {continue;}
    let masked = (height&0x80000000u)!=0u;
    if (masked) {
      if (level==257u) {
        let row = words[op+7u] + 3u*p.y;
        let edges = words[row];
        let lo = edges&65535u;
        level = 0u;
        if (p.x>=lo && p.x<(edges>>16u)) {
          let span = words[row+1u];
          let left = span&65535u;
          let right = span>>16u;
          level = 256u;
          if (p.x<left || p.x>=right) {
            let pos = words[row+2u]+p.x-lo-select(0u,right-left,p.x>=right);
            let alpha = (words[pos>>2u]>>(8u*(pos&3u)))&255u;
            level = alpha+select(0u,1u,alpha==255u);
          }
        }
      }
      if (level==0u) {continue;}
    }
    let start = words[op+4u];
    var k = 255u;
    var off = start + d.y*w + d.x;
    if ((start>>30u)==3u) {
      let view = start & 0x3fffffffu;
      off = words[view] + d.y*words[view+1u] + d.x;
    } else if ((start & 0x40000000u)!=0u) {
      let row = (start & 0x3fffffffu) + 3u*d.y;
      let lr = words[row];
      let left = lr & 65535u;
      let right = lr >> 16u;
      if (d.x>=left && d.x<right) {
        off = words[row+2u]+d.x-left;
      } else {
        let other = words[row+1u];
        let begin = other & 65535u;
        if (d.x<begin || d.x>=(other>>16u)) {continue;}
        off = words[row+2u]+right-left+d.x-begin;
      }
    } else if ((start & 0x80000000u)!=0u) {
      let block = words[(start & 0x7fffffffu) + (d.y>>3u)*((w+15u)>>4u) + (d.x>>4u)];
      if (block == 0u) {continue;}
      off = select(block + (d.y&7u)*16u + (d.x&15u),0u,block==1u);
    }
    if (off!=0u) {k = (words[off>>2u] >> (8u*(off&3u))) & 255u;}
    if (k==0u) {continue;}
    let split = words[op+5u];
    let flatInk = op+select(7u,6u,d.x<split);
    let rowInk = (split&0x7fffffffu)+d.y;
    let c = words[select(flatInk,rowInk,(split&0x80000000u)!=0u)];
    let opacity = c>>24u;
    let scaled = select(opacity,(opacity*level)>>8u,masked);
    let a = (k*scaled+127u)/255u;
    var rgb = vec4u((c>>16u)&255u, (c>>8u)&255u, c&255u, 255u);
    if ((split&0x40000000u)!=0u) {
      let full = vec3u(255u);
      if (split==0x40000000u) {
        rgb = vec4u(max(dst.rgb,rgb.rgb)-min(dst.rgb,rgb.rgb),255u);
      } else if (split==0x40000001u) {
        rgb = vec4u(full-(full-dst.rgb)*(full-rgb.rgb)/full,255u);
      } else {
        rgb = vec4u(dst.rgb*rgb.rgb/full,255u);
      }
    }
    dst = (dst*(255u-a)+rgb*a+vec4u(127u))/255u;
  }
  return vec4f(dst)/255.0;
}

@fragment fn pixel(v:Surface) -> @location(0) vec4f {
  let xy=v.pos;
  if(v.rect.z!=0u){return isolated(vec2u(xy.xy),v.rect,v.mask);}
  let p = vec2u(xy.xy) - frame.origin;
  if (frame.packet == -2) { return atlas(p); }
  if (frame.packet > 0 || frame.packet == -3 || frame.packet == -4) { return layers(p); }
  var index = p.y*frame.width+p.x;
  if (frame.packet < 0) {
    let code = words[4u + (p.y>>3u) * (frame.width>>5u) + (p.x>>5u)];
    let off = code & 0xffffffu;
    let stride = max(1u, code>>24u) * 32u;
    index = select(off + stride*(p.y&7u) + (p.x&31u), 2u, off==0u);
  }
  let c = unpack4x8unorm(words[index]);
  return min(c, c.wwww);
}`;

// Compact body rows share the presentation storage, never the attached
// effects device. Input intervals are immutable. Only complete R8 words
// at disjoint offsets beyond the uploaded packet are written.
const rowMaskShader = /* wgsl */ `
@group(0) @binding(0) var<storage,read_write> atlasRows: array<u32>;
var<workgroup> edges: array<atomic<i32>,2048>;
var<workgroup> totals: array<i32,256>;
var<workgroup> rowChunks: array<i32,16>;

fn endpoint(x:u32, side:i32) {
  let px=x>>3u;
  if (px<2048u) {
    let cell=(px>>3u)+((px&7u)<<8u);
    atomicAdd(&edges[cell],side*(256-i32(x&7u)));
  }
}
fn moments(i:u32) -> vec4i {
  return vec4i(atomicLoad(&edges[i]),atomicLoad(&edges[i+256u]),
               atomicLoad(&edges[i+512u]),atomicLoad(&edges[i+768u]));
}
fn encode(samples:vec4i) -> u32 {
  let v=(vec4u(samples)*255u+32u)>>vec4u(6u);
  return v.x | (v.y<<8u) | (v.z<<16u) | (v.w<<24u);
}

@compute @workgroup_size(256)
fn fillRow(@builtin(local_invocation_index) lane:u32, @builtin(workgroup_id) group:vec3u) {
  let desc=atlasRows[0]-5u-4u*group.x;
  let first=atlasRows[desc];
  let stop=atlasRows[desc+1u];
  let dst=atlasRows[desc+2u];
  let view=atlasRows[desc+3u];
  let pitch=view&65535u;
  let phase=view>>16u;
  // Workgroup variables begin at zero. A sorted, nonoverlapping set of
  // intervals on one subrow contributes a signed residual in [-7,7]
  // at each pixel. The sum over all eight subrows stays in [-56,56].
  for (var i=first+lane; i<stop; i+=256u) {
    let span=atlasRows[i];
    endpoint((span&65535u)+phase,1);
    endpoint((span>>16u)+phase,-1);
  }
  workgroupBarrier();
  let a=moments(lane);
  let b=moments(lane+1024u);
  let wholeA=(a+128)>>vec4u(8u);
  let wholeB=(b+128)>>vec4u(8u);
  var x=wholeA+vec4i(0,wholeA.xyz);
  var z=wholeB+vec4i(0,wholeB.xyz);
  x+=vec4i(0,0,x.xy);
  z+=vec4i(0,0,z.xy)+vec4i(x.w);
  totals[lane]=z.w;
  workgroupBarrier();
  var carry=0;
  for (var j=lane&240u; j<lane; j++) { carry+=totals[j]; }
  if ((lane&15u)==15u) { rowChunks[lane>>4u]=carry+z.w; }
  workgroupBarrier();
  for (var j=0u; j<(lane>>4u); j++) { carry+=rowChunks[j]; }
  let ix=2u*lane;
  if (ix<pitch) {
    atlasRows[dst+ix]=encode((x+carry)*8+(a-wholeA*256));
  }
  if (ix+1u<pitch) {
    atlasRows[dst+ix+1u]=encode((z+carry)*8+(b-wholeB*256));
  }
}
`;

const strokeShader = /* wgsl */ `
// One workgroup owns eight subrows. No fractional positions or
// ellipse radii are recomputed by the GPU: these are the exact rings
// of the CPU pen, with inclusive left and exclusive right endpoints.
@group(0) @binding(0) var<storage,read_write> plane: array<u32>;
var<workgroup> border: array<atomic<u32>,3072>;
var<workgroup> body: array<atomic<u32>,384>;

fn counts(v:u32)->u32 {
  let a=v-((v>>1u)&0x55555555u);
  let b=(a&0x33333333u)+((a>>2u)&0x33333333u);
  return (b+(b>>4u))&0x0f0f0f0fu;
}
fn paint(r:u32, a:u32, b:u32){
  let x=a>>5u;
  let z=(b-1u)>>5u;
  let left=0xffffffffu<<(a&31u);
  let right=0xffffffffu>>((0u-b)&31u);
  if (x==z){
    atomicOr(&border[r+x],left&right);
  } else {
    atomicOr(&border[r+x],left);
    for(var i=x+1u;i<z;i++){ atomicOr(&border[r+i],0xffffffffu); }
    atomicOr(&border[r+z],right);
  }
}
fn color(x:u32)->u32 {
  return ((x&255u)*255u+32u)>>6u;
}
fn pair(a:u32,b:u32)->u32 {
  return color(a) | (color(b)<<8u) | (color(a>>8u)<<16u) | (color(b>>8u)<<24u);
}
@compute @workgroup_size(256)
fn stroke(@builtin(local_invocation_index) lane:u32,@builtin(workgroup_id) group:vec3u){
  let op=plane[1]+4u*group.x;
  let start=plane[op];
  let dst=plane[op+1u];
  let stride=(plane[op+2u]&65535u)>>2u;
  let h=plane[op+2u]>>16u;
  let y=(plane[op+3u]&65535u)*8u;
  let ry=plane[op+3u]>>16u;
  let at=start+ry+1u;
  let first=(max(y,ry)-ry)>>4u;
  let last=min(y+7u+ry,8u*h-1u)>>4u;
  for (var k=first;k<=last;k++) {
    let begin=plane[at+k]+start;
    let end=plane[at+k+1u]+start;
    for (var i=begin+lane;i<end;i+=256u) {
      let span=plane[i];
      let t=16u*k+(span>>28u);
      let a=span&16383u;
      let b=(span>>14u)&16383u;
      if((t-y)<8u){
        let z=(b-1u)>>5u;
        for(var x=a>>5u;x<=z;x++) {
          let l=select(0xffffffffu,0xffffffffu<<(a&31u),x==(a>>5u));
          let r=select(0xffffffffu,0xffffffffu>>((0u-b)&31u),x==z);
          // Disjoint spans contribute at most 64 counts per byte.
          atomicAdd(&body[x],counts(l&r));
        }
      }
      for(var j=max(y+ry,t)-ry;j<min(t+ry+1u,y+8u);j++) {
        let width=plane[start+max(t,j)-min(t,j)];
        paint((j-y)*stride,a-width,b+width);
      }
    }
  }
  workgroupBarrier();
  for(var x=lane;x<stride;x+=256u){
    var sum=0u;
    for(var i=0u;i<8u;i++){
      sum+=counts(atomicLoad(&border[i*stride+x]));
    }
    let value=atomicLoad(&body[x]);
    plane[dst+2u*x]=pair(value,sum);
    plane[dst+2u*x+1u]=pair(value>>16u,sum>>16u);
  }
}
`;

export async function gpuCanvas(canvas) {
  const adapter = await navigator.gpu?.requestAdapter();
  if (!adapter) throw new Error('WebGPU presentation is unavailable');
  // Coverage can be changed or disabled during playback. Its device has
  // a separate lifetime and must not invalidate this canvas.
  const device = await adapter.requestDevice();
  try {
    const format = navigator.gpu.getPreferredCanvasFormat();
    const module = device.createShaderModule({ code: shader });
    const pipeline = await device.createRenderPipelineAsync({
      layout: 'auto', vertex: { module, entryPoint: 'vertex' },
      fragment: { module, entryPoint: 'pixel', targets: [{ format }] }
    });
    const target = canvas.getContext('webgpu');
    if (!target) throw new Error('A fresh WebGPU canvas is required');
    target.configure({ device, format, alphaMode: 'premultiplied' });
    const presenter = new GPUCanvas(canvas, target, device, pipeline);
    presenter.strokeReady = presenter.prepareStroke().catch(() => {});
    return presenter;
  } catch (e) {
    device.destroy();
    throw e;
  }
}

class GPUCanvas {
  constructor(canvas, target, device, pipeline) {
    Object.assign(this, { canvas, target, device, pipeline, packet: 0, layers: true, webgpu: true, maskStream: 1 });
    this.params = new Int32Array(4);
    this.uniform = device.createBuffer({ size: 16, usage: GPUBufferUsage.COPY_DST | GPUBufferUsage.UNIFORM });
    device.lost.then(info => { this.error = info.message || 'WebGPU device lost'; });
    device.addEventListener('uncapturederror', e => { this.error = e.error.message; });
  }

  async prepareStroke() {
    const {device} = this;
    device.pushErrorScope('out-of-memory');
    device.pushErrorScope('validation');
    let candidate;
    try {
      const module = device.createShaderModule({code:strokeShader});
      candidate = device.createComputePipelineAsync({layout:'auto',compute:{module,entryPoint:'stroke'}});
    } catch {}
    const bad = device.popErrorScope(), oom = device.popErrorScope();
    const [pipeline,invalid,noMemory] = await Promise.all([candidate,bad,oom]);
    if (!invalid && !noMemory) this.strokePipeline = pipeline;
  }

  async prepareRows() {
    const {device} = this;
    device.pushErrorScope('out-of-memory');
    device.pushErrorScope('validation');
    let candidate;
    try {
      const module = device.createShaderModule({code:rowMaskShader});
      candidate = device.createComputePipelineAsync({layout:'auto',compute:{module,entryPoint:'fillRow'}});
    } catch {}
    const bad = device.popErrorScope(), oom = device.popErrorScope();
    const [pipeline,invalid,noMemory] = await Promise.all([candidate,bad,oom]);
    if (!invalid && !noMemory) this.rowPipeline = pipeline;
  }

  fillRows(encoder, count) {
    const stroke = this.packet === -4;
    const pipeline = stroke ? this.strokePipeline : this.rowPipeline;
    const name = stroke ? 'strokeGroup' : 'rowGroup';
    this[name] ??= this.device.createBindGroup({
      layout:pipeline.getBindGroupLayout(0),
      entries:[{binding:0,resource:{buffer:this.storage}}]
    });
    const pass = encoder.beginComputePass();
    pass.setPipeline(pipeline);
    pass.setBindGroup(0,this[name]);
    pass.dispatchWorkgroups(count);
    pass.end();
  }

  async prepare(gpu, demand = false) {
    if (this.gaussian || !(gpu?.direct || demand) || !gpu?.prepareCanvas) return;
    // A pipeline diagnostic belongs to this optional path, not to the
    // canvas. Keep ordinary staged coverage available on setup failure.
    const {device} = this;
    device.pushErrorScope('out-of-memory');
    device.pushErrorScope('validation');
    // Pop both scopes immediately after scheduling pipeline creation.
    // No later writes to the display queue belong in these scopes.
    let candidate;
    try { candidate = gpu.prepareCanvas(device); }
    catch {}
    const invalid = device.popErrorScope(), allocation = device.popErrorScope();
    try {
      const [result, bad, oom] = await Promise.all([candidate,invalid,allocation]);
      if (!bad && !oom) this.gaussian = result;
    } catch {}
  }

  upload(data, width, left, top) {
    const { device, packet, params } = this;
    let size = data.byteLength, jobs = 0, scratch = 0, prefix = 0, lo = 0, hi = 0;
    if (packet) {
      const header = new Uint32Array(data.buffer, data.byteOffset, 4);
      if (packet === -4) {
        size = header[0]*4;
        jobs = -header[2];
        scratch = header[3]*4;
        if (!this.strokePipeline || !header[2] || header[2]>4096 ||
            header[1]<260 || header[1]+4*header[2]>header[0] ||
            !scratch || scratch>16*1024*1024) throw new RangeError('Invalid stroke header');
      } else if (packet === -3) {
        size = header[0]*4;
        prefix = header[1]*4;
        lo = header[2];
        hi = header[3];
        if (prefix < 260*4 || prefix > size) throw new RangeError('Invalid mask packet');
      } else if (packet === -2) {
        size = header[0]*4;
        jobs = header[1]>>>16;
        if (size>data.byteLength) throw new RangeError('Invalid atlas header');
        if (jobs & 0x8000) {
          const count = jobs & 0x7fff;
          if (!this.rowPipeline || !count || count>2048 || header[0]<4*count+5)
            throw new RangeError('Invalid canvas row count');
          scratch = new Uint32Array(data.buffer,data.byteOffset+size-4,1)[0]*4;
          if (!scratch || scratch>1536*1024) throw new RangeError('Invalid canvas row storage');
          jobs = -count;
        } else if (jobs) scratch = this.gaussian.plan(new Uint32Array(data.buffer,data.byteOffset,header[0]),jobs);
      }
      else if (packet === -1) size = header[0]*header[1]*4;
      else size = header[3]*4 + header[1]*header[2]*2;
      size = Math.ceil(size / 4) * 4;
    }
    const bytes = size+scratch;
    if (size > data.byteLength || bytes > device.limits.maxStorageBufferBindingSize)
      throw new RangeError('Presentation packet exceeds GPU storage limit');
    if (!this.storage || this.storage.size < bytes) {
      this.storage?.destroy();
      // A failed allocation or bind must not leave a destroyed buffer
      // eligible for reuse on the next, potentially smaller, frame.
      this.storage = this.group = this.rowGroup = this.strokeGroup = null;
      const storage = device.createBuffer({
        size: Math.min(device.limits.maxStorageBufferBindingSize, Math.ceil(bytes / 65536) * 65536),
        usage: GPUBufferUsage.COPY_DST | GPUBufferUsage.STORAGE
      });
      try {
        this.group = device.createBindGroup({ layout: this.pipeline.getBindGroupLayout(0), entries: [
          { binding: 0, resource: { buffer: storage } },
          { binding: 1, resource: { buffer: this.uniform } }
        ] });
        this.storage = storage;
      } catch (e) {
        storage.destroy();
        throw e;
      }
    }
    if (this.newParams !== true || params[0] !== left || params[1] !== top ||
        params[2] !== width || params[3] !== packet) {
      params.set([left, top, width, packet]);
      device.queue.writeBuffer(this.uniform, 0, params);
      this.newParams = true;
    }
    // A mask serial identifies the complete immutable payload within
    // one Wasm instance. Other packets and reallocations break the link.
    const same = prefix && (lo || hi) && lo === this.lo && hi === this.hi &&
      prefix === this.maskPrefix && size === this.maskSize &&
      this.heap === data.buffer && this.previousStorage === this.storage;
    this.lo = this.hi = 0;
    this.heap = this.previousStorage = null;
    if (jobs>0 && this.gaussian.upload) this.gaussian.upload(this.storage,data,size);
    else device.queue.writeBuffer(this.storage, 0, data.buffer, data.byteOffset, same ? prefix : size);
    if (prefix) {
      this.lo = lo;
      this.hi = hi;
      this.maskPrefix = prefix;
      this.maskSize = size;
      this.heap = data.buffer;
      this.previousStorage = this.storage;
    }
    return jobs;
  }

  isolated(data, width, height) {
    if (this.packet!==-2 || !width || !height) return 0;
    const q=new Uint32Array(data.buffer,data.byteOffset,data.byteLength>>>2);
    const cols=Math.ceil(width/32);
    if (q[1]!==cols || q[3]!==height) return 0;
    const begin=5+cols*Math.ceil(height/32), end=q[4];
    if (end<=begin || end>begin+64*8 || end>q[0] || (end-begin)%8) return 0;
    for (let i=begin;i<end;i+=8) {
      if (q[i+2]!==q[i+5] || q[i+4]>>>30!==2 ||
          q[i]+q[i+2]>width || q[i+1]+q[i+3]>height) return 0;
      for (let j=begin;j<i;j+=8) {
        if (q[i]<q[j]+q[j+2] && q[j]<q[i]+q[i+2] &&
            q[i+1]<q[j+1]+q[j+3] && q[j+1]<q[i+1]+q[i+3]) return 0;
      }
    }
    const bg=q[2];
    this.clear=[(bg&255)/255,((bg>>>8)&255)/255,((bg>>>16)&255)/255,(bg>>>24)/255];
    return (end-begin)/8;
  }

  draw({width, height, data, bounds, stride}) {
    if (this.error) throw new Error(this.error);
    const { canvas, target, device } = this;
    if (Math.max(width, height) > device.limits.maxTextureDimension2D)
      throw new RangeError('WebGPU canvas is too large');
    if (canvas.width !== width) canvas.width = width;
    if (canvas.height !== height) canvas.height = height;
    const { left, top, right, bottom } = stride == null
      ? { left: 0, top: 0, right: width, bottom: height } : bounds;
    const w = right-left, h = bottom-top;
    const jobs = w && h ? this.upload(data, w, left, top) : 0;
    const layers=(!left && !top && w===width && h===height)?this.isolated(data,w,h):0;
    const encoder = device.createCommandEncoder();
    if (jobs<0) this.fillRows(encoder,-jobs);
    else if (jobs) this.gaussian.encode(encoder,this.storage,jobs);
    const pass = encoder.beginRenderPass({ colorAttachments: [{
      view: target.getCurrentTexture().createView(), clearValue: layers ? this.clear : [0,0,0,0],
      loadOp: 'clear', storeOp: 'store'
    }] });
    if (w && h) {
      pass.setScissorRect(left, top, w, h);
      pass.setPipeline(this.pipeline);
      pass.setBindGroup(0, this.group);
      if (layers) pass.draw(6,layers,0,1); else pass.draw(3);
    }
    pass.end();
    device.queue.submit([encoder.finish()]);
    return jobs<0 ? 1 : 2*jobs;
  }

  // A picture from the GPU's memory, which another device has drawn
  show({ width, height, bounds, bitmap }) {
    if (this.error) throw new Error(this.error);
    const { canvas, target, device } = this;
    if (Math.max(width, height) > device.limits.maxTextureDimension2D)
      throw new RangeError('WebGPU canvas is too large');
    if (canvas.width !== width) canvas.width = width;
    if (canvas.height !== height) canvas.height = height;
    if (!this.copies) {
      target.configure({ device, format: navigator.gpu.getPreferredCanvasFormat(), alphaMode: 'premultiplied',
        usage: GPUTextureUsage.RENDER_ATTACHMENT | GPUTextureUsage.COPY_DST });
      this.copies = true;
    }
    const texture = target.getCurrentTexture(), encoder = device.createCommandEncoder();
    encoder.beginRenderPass({ colorAttachments: [{ view: texture.createView(), clearValue: [0,0,0,0], loadOp: 'clear', storeOp: 'store' }] }).end();
    device.queue.submit([encoder.finish()]);
    if (bitmap) device.queue.copyExternalImageToTexture({ source: bitmap },
      { texture, origin: [bounds.left, bounds.top], premultipliedAlpha: true }, [bitmap.width, bitmap.height]);
  }

  release() {
    this.target.unconfigure();
    this.device.destroy();
  }
}
