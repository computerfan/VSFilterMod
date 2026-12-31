// Tile compositor adapted from VSFilterMod PR #11 (608d2d9), GPL-2.0-or-later.
// Job layout and coefficient generation live in ParticleData.h and ParticleCompute.inl.
import { send } from './light.mjs';
const shader = `
// Small two-sample shutter, up to 8x8 input, 16x16 result.
struct Config {
  count:u32, width:u32, height:u32, pitch:u32,
  left:u32, top:u32, atlasWords:u32, binWords:u32,
  solid:u32, background:u32, moving:u32, side:u32,
  rotated:u32, maskRows:u32, stillWidth:u32,
}
@group(0) @binding(0) var<uniform> cfg:Config;
@group(0) @binding(1) var<storage,read> jobs:array<u32>;
@group(0) @binding(2) var<storage,read> atlas:array<u32>;
@group(0) @binding(3) var<storage,read> bins:array<u32>;
@group(0) @binding(4) var<storage,read_write> masks:array<u32>;
@group(0) @binding(5) var<storage,read_write> pixels:array<u32>;
@group(0) @binding(6) var<storage,read> still:array<u32>;
fn sharp(src:u32,i:u32) -> u32 { return (atlas[src+8u+(i>>1u)]>>((i&1u)*16u))&65535u; }
var<workgroup> ink:array<u32, 64>;
var<workgroup> mid:array<u32, 100>;
var<workgroup> horiz:array<u32, 160>;
var<workgroup> first:array<i32, 16>;
var<workgroup> coeff:array<f32,16>;
var<workgroup> kernel:array<u32,6>;
fn plane(x:i32, y:i32, p:i32) -> u32 {
  return (ink[y*8+x]>>u32(p*8))&255u;
}
// Materialize a binary32 product before its addition. All products here
// are small (absolute displacement below 16 or coverage no more than 255).
fn product(x:f32,y:f32) -> f32 {
  return bitcast<f32>(min(bitcast<u32>(x*y),0xc4000000u));
}

fn affine(x:i32, y:i32, p:i32, w:i32, h:i32, slope:f32, shift:bool) -> u32 {
  var sum=0.0;
  for (var j=0; j<2; j++) {
    let dir=select(-1.0,1.0,j!=0);
    for(var sy=max(0,y-1); sy<=min(y+1,h-1); sy++) {
      let a=first[p*8+sy];
      let z=select(coeff[8+sy]*dir,coeff[2*j+1],shift);
      let row=y-sy-i32(floor(z));
      if (u32(row)>1u || a>=w) { continue; }
      let fy=z-floor(z);
      let weight=select(fy,1.0-fy,row==0);
      let start=select(coeff[a]*dir,coeff[2*j],shift);
      let dx=slope*dir;
      let together=floor(start)==floor(start+product(7.0,dx));
      var part=0.0;
      for(var sx=max(a,x-1); sx<=min(x+1,w-1); sx++) {
        let u=start+product(f32(sx-a),dx);
        let col=x-sx-i32(floor(u));
        if (u32(col)>1u) {continue;}
        let fx=u-floor(u);
        let v=f32(plane(sx,sy,p))*0.5;
        let q=product(v*select(fx,1.0-fx,col==0),weight);
        if(together){part+=q;}else{sum+=q;}
      }
      sum+=part;
    }
  }
  return min(255u,u32(sum+0.5));
}

fn straight(x:i32, y:i32, p:i32, w:i32, h:i32, shifts:u32)->u32 {
  var sum=0.0;
  for(var sy=max(0,y-1); sy<=min(y+1,h-1); sy++) {
    for(var sx=max(0,x-1); sx<=min(x+1,w-1); sx++) {
      let v=f32(plane(sx,sy,p))*0.5;
      for(var j=0; j<2;j++) {
        let delta=shifts>>u32(2*j);
        let dx=x-sx+1-i32(delta&1u);
        let dy=y-sy+1-i32((delta>>1u)&1u);
        if (u32(dx)<2u && u32(dy)<2u) {
          sum+=product(v,coeff[j*4+dy*2+dx]);
        }
      }
    }
  }
  return min(255u,u32(sum+0.5));
}

fn vertical(x:i32,y:i32,width:i32,h:i32,r:i32,scale:f32,wide:bool)->u32 {
  if (x>=width) {return 0u;}
  var value=0u; var body=0u;
  for(var k=max(0,y-2*r); k<=min(h-1,y);k++) {
    let q=horiz[16*k+x];
    value+=(q&65535u)*kernel[abs(y-r-k)];
    if(k==y-r){body=q>>16u;}
  }
  let out=min(255u,u32(round(f32(value)*scale)));
  return select(out,body|(out<<8u),wide);
}

@compute @workgroup_size(64)
fn expose(@builtin(workgroup_id) gid:vec3u, @builtin(local_invocation_index) lane:u32) {
  let id=gid.x+gid.y*32768u;
  if(id>=cfg.count){return;}
  let a=id*16u;
  let shape=jobs[a+1u]; let flags=shape>>24u;
  let spec=jobs[a+4u];
  if ((flags&4u)==0u || (spec>>31u)!=0u){return;}
  let src=spec&0xffffffu;
  let wide=(flags&1u)!=0u;
  let flat=(flags&8u)!=0u;
  let steps=flags>>4u;
  let w=i32(shape&255u);
  let h=i32((shape>>8u)&255u);
  let r=i32((shape>>16u)&15u);
  let shifts=jobs[a+5u];
  let base=jobs[a+7u]*8u;
  if(lane<6u){kernel[lane]=atlas[src+lane];}
  if(lane<8u){coeff[lane]=bitcast<f32>(jobs[a+8u+lane]);}
  if(lane<u32(h)) {
    let extra=jobs[a+6u];
    if(extra!=0u){coeff[8u+lane]=bitcast<f32>(atlas[extra+lane]);}
    else{coeff[8u+lane]=bitcast<f32>(jobs[a+16u-u32(h)+lane]);}
  }
  let sx=i32(lane)%8;
  let sy=i32(lane)/8;
  if(sx<w && sy<h) {ink[lane]=sharp(src,u32(sy*w+sx));}
  workgroupBarrier();
  if(lane<16u) {
    var l=0;
    while(l<w && plane(l,i32(lane%8u),i32(lane/8u))==0u){l++;}
    first[lane]=l;
  }
  workgroupBarrier();
  let ew=w+2; let eh=h+2;
  for(var i=i32(lane); i<ew*eh; i+=64) {
    let x=i%ew-1; let y=i/ew-1;
    var b=0u;
    if(steps==0u){
      if(u32(x)<u32(w) && u32(y)<u32(h)){b=ink[y*8+x];}
    }else if(flat){
      b=straight(x,y,0,w,h,shifts);
      if(wide){b|=straight(x,y,1,w,h,shifts)<<8u;}
    }else{
      let shift=(spec&0x40000000u)!=0u;
      b=affine(x,y,0,w,h,bitcast<f32>(shifts),shift);
      if(wide){b|=affine(x,y,1,w,h,bitcast<f32>(shifts),shift)<<8u;}
    }
    mid[i]=b;
  }
  workgroupBarrier();
  let width=ew+2*r;
  let scale=bitcast<f32>(atlas[src+6u]);
  for(var i=i32(lane); i<16*eh; i+=64) {
    let x=i%16; let y=i/16;
    if(x>=width){continue;}
    var body=0u;var sum=0u;
    for(var k=max(0,x-2*r); k<=min(ew-1,x); k++) {
      let b=mid[y*ew+k];
      if(k==x-r){body=b&255u;}
      sum+=select(b&255u,b>>8u,wide)*kernel[abs(x-r-k)];
    }
    horiz[i]=(body<<16u)|u32(round(f32(sum)*scale));
  }
  workgroupBarrier();
  let vy=bitcast<f32>(atlas[src+7u]);
  for(var i=i32(lane);i<8*(eh+2*r);i+=64) {
    let x=i%8*2; let y=i/8;
    masks[base+u32(i)]=vertical(x,y,width,eh,r,vy,wide)|(vertical(x+1,y,width,eh,r,vy,wide)<<16u);
  }
}

struct Paint { xy:vec2i, size:vec2u, ink:u32, edge:u32, src:u32, flags:u32, }
var<workgroup> batch:array<Paint,128>;
fn blend(old:u32,tint:u32,coverage:u32) -> u32 {
  let k=coverage*(tint>>24u)+128u; let a=(k+(k>>8u))>>8u;
  let back=255u-a;
  let mask=0xff00ffu;
  let lo=(old&mask)*back+(tint&mask)*a+0x00800080u;
  let hi=((old>>8u)&mask)*back+((tint>>8u)&255u)*a+0x00800080u;
  return (((lo+((lo>>8u)&mask))>>8u)&mask)|((hi+((hi>>8u)&mask))&0xff00ff00u);
}
fn apply(old:u32,xy:vec2i,c:Paint)->u32 {
  let d=vec2u(xy-c.xy);
  if(any(d>=c.size)){return old;}
  var b:u32;
  if((c.flags&4u)!=0u) {
    let ix=d.y*16u+d.x;
    b=(masks[c.src+(ix>>1u)]>>((ix&1u)*16u))&65535u;
  } else {
    b=sharp(c.src,d.y*c.size.x+d.x);
  }
  let fill=b&255u;
  var border=b>>8u;
  if((c.flags&2u)==0u){border-=min(fill,border);}
  var color=old;
  if((c.edge>>24u)!=0u){color=blend(color,c.edge,border);}
  if((c.ink>>24u)!=0u){color=blend(color,c.ink,fill);}
  return color;
}

@compute @workgroup_size(16,8)
fn composite(@builtin(workgroup_id) gid:vec3u, @builtin(local_invocation_id) lid:vec3u,
             @builtin(local_invocation_index) lane:u32) {
  let tile=(gid.y+cfg.top/16u)*cfg.pitch+gid.x+cfg.left/16u;
  let begin=bins[tile]; let end=bins[tile+1u];
  let q=gid.xy*16u+lid.xy;
  let at=vec2i(q+vec2u(cfg.left,cfg.top));
  let idx=q.y*cfg.width+q.x;
  let ok0=q.x<cfg.width && q.y<cfg.height;
  let ok1=q.x<cfg.width && q.y+8u<cfg.height;
  var lo=cfg.background; var hi=lo;
  if(cfg.stillWidth!=0u){
    let src=u32(at.y)*cfg.stillWidth+u32(at.x);
    if(ok0){lo=still[src];}
    if(ok1){hi=still[src+8u*cfg.stillWidth];}
  }else if(cfg.solid==0u){
    if(ok0){lo=pixels[idx];}
    if(ok1){hi=pixels[idx+8u*cfg.width];}
  }
  for(var i=begin;i<end;i+=128u) {
    let n=min(end-i,128u);
    if(lane<n) {
      let j=bins[i+lane]*16u;
      let p=jobs[j]; let shape=jobs[j+1u]; let spec=jobs[j+4u]; let flags=shape>>24u;
      let origin=vec2i(i32(p<<16u)>>16u,i32(p)>>16u);
      var size=vec2u(shape&255u,(shape>>8u)&255u);
      var src=spec;
      if((flags&4u)!=0u){
        size+=vec2u(2u*(((shape>>16u)&15u)+1u));
        let refj=j-16u*(spec>>31u);
        src=jobs[refj+7u]*8u;
      }
      batch[lane]=Paint(origin,size,jobs[j+2u],jobs[j+3u],src,flags);
    }
    workgroupBarrier();
    for(var k=0u; k<n; k++) {
      lo=apply(lo,at,batch[k]);
      hi=apply(hi,at+vec2i(0,8),batch[k]);
    }
    workgroupBarrier();
  }
  if(ok0){pixels[idx]=lo;}
  if(ok1){pixels[idx+8u*cfg.width]=hi;}
}
`;

// Each invocation in the second pass owns two pixels. A bin's indices
// stay in script order even when several workers prepared it.
export class WebParticles {
  constructor(device) {
    this.device = device;
    this.jobWords = 16;
    this.configWords = 15;
    this.buffers = [];
    device.lost.then(info => {
      this.lost = true;
      this.error = info.message || 'WebGPU device lost';
    });
  }

  prepare() {
    return this.compiling ??= this.compile().catch(e => { this.error = e.message || String(e); });
  }

  async compile() {
    const { device } = this;
    let pending, validation;
    device.pushErrorScope('validation');
    try {
      const module = device.createShaderModule({ code: shader });
      const types = ['uniform', 'read-only-storage', 'read-only-storage', 'read-only-storage',
        'storage', 'storage', 'read-only-storage'];
      this.layout = device.createBindGroupLayout({ entries: types.map((type, binding) => ({
        binding, visibility: GPUShaderStage.COMPUTE, buffer: { type }
      })) });
      const layout = device.createPipelineLayout({ bindGroupLayouts: [this.layout] });
      pending = Promise.all(['expose', 'composite'].map(entryPoint =>
        device.createComputePipelineAsync({ layout, compute: { module, entryPoint } })));
    } finally {
      // Scope only this submission. Other passes can use the same
      // device before these two asynchronous compilations complete.
      validation = device.popErrorScope();
    }
    const [pipelines, problem] = await Promise.all([pending, validation]);
    if (problem) throw problem;
    this.pipelines = pipelines;
  }

  reserve(lengths) {
    const { buffers, device } = this, usage = GPUBufferUsage;
    const limit = Math.min(device.limits.maxStorageBufferBindingSize, device.limits.maxBufferSize);
    for (let i = 0; i < lengths.length; i++) {
      const bytes = Math.max(16, lengths[i]);
      if (bytes > limit) throw new Error('WebGPU particle buffer too large');
      if (buffers[i]?.size >= bytes) continue;
      buffers[i]?.destroy();
      const size = Math.min(limit, 2**Math.ceil(Math.log2(bytes)));
      buffers[i] = device.createBuffer({ size, usage: usage.COPY_DST |
        (i ? usage.STORAGE : usage.UNIFORM) | (i === 5 ? usage.COPY_SRC : 0) });
      if (i === 5) {
        this.readback?.destroy();
        this.readback = device.createBuffer({ size, usage: usage.COPY_DST | usage.MAP_READ });
      }
      if (i === 6) this.uploaded = null;
      this.group = null;
    }
    this.group ??= device.createBindGroup({ layout: this.layout,
      entries: buffers.map((buffer, binding) => ({ binding, resource: { buffer } })) });
  }

  releaseStill() {
    this.still = this.uploaded = null;
    this.buffers[6]?.destroy();
    this.buffers.length = Math.min(this.buffers.length, 6);
    this.group = null;
  }

  async run(heap, cfg, jobs, atlas, bins, pixels, background) {
    if (this.error) return this.lost ? -2 : -1;
    try {
      if (!this.pipelines) {
        const ready = this.prepare();
        if (background) return 0;
        await ready;
        if (this.error) return this.lost ? -2 : -1;
      }
      const params = new Uint32Array(heap.buffer, cfg, this.configWords);
      const [count, w, h, , left, top, words, indices, solid, , , side, rotated, rows, stillWidth] = params;
      if (rotated || side !== 16 || !w || !h || !count) return 0;
      const still = stillWidth ? this.still : null;
      if (stillWidth && (still?.width !== stillWidth || left+w > stillWidth || top+h > still.height))
        throw new Error('WebGPU still dimensions do not match');
      const { device, buffers, pipelines } = this, { queue } = device;
      const bytes = 4*w*h;
      const sizes = [params.byteLength, 4*this.jobWords*count, 4*words, 4*indices, 32*rows, bytes, still?.size ?? 0];
      const addresses = [cfg, jobs, atlas, bins];
      device.pushErrorScope('out-of-memory');
      device.pushErrorScope('validation');
      let validation, allocation;
      try {
        this.reserve(sizes);
        for (let i = 0; i < addresses.length; ++i)
          send(queue, buffers[i], 0, heap.buffer, addresses[i], sizes[i]);
        if (!still && !solid) send(queue, buffers[5], 0, heap.buffer, pixels, bytes);
        if (still && this.uploaded !== still) {
          queue.writeBuffer(buffers[6], 0, heap.buffer, still.ptr, still.size);
          this.uploaded = still;
        }
        const encoder = device.createCommandEncoder();
        const pass = encoder.beginComputePass();
        pass.setBindGroup(0, this.group);
        if (rows) {
          pass.setPipeline(pipelines[0]);
          pass.dispatchWorkgroups(Math.min(32768, count), Math.ceil(count/32768));
        }
        pass.setPipeline(pipelines[1]);
        pass.dispatchWorkgroups(Math.ceil(w/16), Math.ceil(h/16));
        pass.end();
        encoder.copyBufferToBuffer(buffers[5], 0, this.readback, 0, bytes);
        queue.submit([encoder.finish()]);
      } finally {
        validation = device.popErrorScope();
        allocation = device.popErrorScope();
      }
      const [invalid, oom] = await Promise.all([validation, allocation,
        this.readback.mapAsync(GPUMapMode.READ, 0, bytes)]);
      if (invalid || oom) throw invalid || oom;
      if (this.lost) return -2;
      // A separate scratch buffer keeps the video untouched until both
      // the readback and the CPU-side verification have succeeded.
      heap.set(new Uint8Array(this.readback.getMappedRange(0, bytes)), pixels);
      return 1;
    } catch (error) {
      this.error = error.message || String(error);
      return this.lost ? -2 : -1;
    } finally {
      if (this.readback?.mapState === 'mapped') this.readback.unmap();
    }
  }

  destroy() {
    this.readback?.destroy();
    for (const buffer of this.buffers) buffer.destroy();
  }
}
