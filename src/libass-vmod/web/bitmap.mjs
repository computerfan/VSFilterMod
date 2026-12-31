// Optional presentation on a transferred canvas. Keep the WebGL context
// off the destination so its loss cannot prevent switching back to 2D.
import { present } from './player.mjs';

// The target takes ownership only on success. A lost source can also
// return an empty bitmap between the draw and transfer.
function transfer(target, source, gl) {
  const image = source.transferToImageBitmap();
  try {
    if (gl?.isContextLost()) throw new Error('WebGL context lost during transfer');
    target.transferFromImageBitmap(image);
  } catch (error) {
    image.close();
    throw error;
  }
}

const vertex = `#version 300 es
void main() {
  vec2 p = vec2((gl_VertexID << 1) & 2, gl_VertexID & 2);
  gl_Position = vec4(p * 2.0 - 1.0, 0.0, 1.0);
}`;
const fragment = `#version 300 es
precision highp float;
precision highp int;
uniform highp usampler2D pixels;
uniform ivec2 origin;
uniform int tileColumns;
out vec4 outputColor;
uvec4 fetchAt(int i) {
  return texelFetch(pixels, ivec2(i & 2047, i >> 11), 0);
}
void main() {
  ivec2 xy = ivec2(gl_FragCoord.xy);
  ivec2 p = ivec2(xy.x-origin.x, origin.y-xy.y);
  uvec4 c;
  if (tileColumns!=0) {
    uvec4 info = fetchAt(4+(p.y>>3)*tileColumns+(p.x>>5));
    int offset = int(info.r | (info.g<<8u) | (info.b<<16u));
    int rowWidth = 32 * max(1,int(info.a));
    c = offset==0 ? fetchAt(2) : fetchAt(offset+rowWidth*(p.y&7)+(p.x&31));
  } else c = texelFetch(pixels, p, 0);
  outputColor = vec4(min(c, c.wwww)) / 255.0;
}`;

const layersFragment = `#version 300 es
precision highp float;
precision highp int;
uniform highp usampler2D masks;
uniform ivec2 origin;
uniform ivec4 records[208];
out vec4 outputColor;
void main() {
  ivec2 xy = ivec2(gl_FragCoord.xy);
  ivec2 p = ivec2(xy.x-origin.x, origin.y-xy.y);
  ivec4 band = records[p.y >> 5];
  uvec4 dst = uvec4(0u);
  if (p.x >= band.z && p.x < band.w) {
    for (int i=band.x; i<band.y; ++i) {
      int j = 64 + 3*i;
      ivec4 box = records[j];
      ivec2 d = p-box.xy;
      if (any(lessThan(d,ivec2(0))) || any(greaterThanEqual(d,box.zw))) continue;
      ivec4 s = records[j+1];
      uvec2 cover = texelFetch(masks,p+s.xy,0).rg;
      uint k = s.z==0 ? cover.r : s.z==1 ? cover.g : max(cover.g,cover.r)-cover.r;
      if (k==0u) continue;
      uint c = uint(d.x < s.w ? records[j+2].x : records[j+2].y);
      uint a = (k*(c>>24u)+127u)/255u;
      uvec4 rgb = uvec4((c>>16u)&255u,(c>>8u)&255u,c&255u,255u);
      dst = (dst*(255u-a) + rgb*a + 127u)/255u;
    }
  }
  outputColor = vec4(dst)/255.0;
}`;

// The in-flight mask buffer remains owned by the renderer until the
// worker finishes this frame. Reconstruct it if the GL upload fails.
function expandLayers(frame) {
  const { data, stride } = frame;
  const code = new Int32Array(data.buffer,data.byteOffset,4+208*4);
  const w = code[1], offset = code[3]*4;
  const out = new Uint8ClampedArray(data.length);
  for (let i=0; i<code[0]; ++i) {
    const j=4+64*4+12*i, mode=code[j+6];
    for (let b=0;b<code[j+3];++b) for (let a=0;a<code[j+2];++a) {
      const x=code[j]+a, y=code[j+1]+b;
      const u=offset+2*((y+code[j+5])*w+x+code[j+4]);
      const k=mode===2 ? Math.max(0,data[u+1]-data[u]) : data[u+mode];
      if (!k) continue;
      const col=code[j+8+Number(a>=code[j+7])], alpha=Math.floor((k*(col>>>24)+127)/255);
      const dst=y*stride+4*x;
      for (let c=0;c<4;++c) {
        const v=c===3 ? 255 : (col>>>(16-8*c))&255;
        out[dst+c]=Math.floor((out[dst+c]*(255-alpha)+v*alpha+127)/255);
      }
    }
  }
  return { ...frame, data: out };
}

// Rebuild the private 32x8 tile packet if the GL source was lost.
function expandTiles(frame) {
  const { data, width, height } = frame;
  const src = new Uint32Array(data.buffer,data.byteOffset,width*height);
  const out = new Uint32Array(src.length);
  out.fill(src[2]);
  let i = 4;
  for (let y=0; y<height; y+=8) for (let x=0; x<width; x+=32) {
    const code = src[i++], step = 32 * ((code>>>24) || 1);
    let start = code & 0xffffff;
    if (!start) continue;
    for (let j=0; j<8; ++j, start+=step)
      out.set(src.subarray(start,start+32),(y+j)*width+x);
  }
  return { ...frame, data: new Uint8ClampedArray(out.buffer) };
}

// Straight alpha for the one frame already rendered if the GL upload
// fails. The following frames request straight RGBA from Wasm as usual.
function straight(frame, owned = false) {
  if (frame.stride == null) return frame; // Full video is opaque.
  const data = owned ? frame.data : frame.data.slice();
  for (let i = 0; i < data.length; i += 4) {
    const a = data[i + 3];
    if (!a || a === 255) continue;
    for (let k = i; k < i + 3; ++k)
      data[k] = Math.floor((255 * data[k] + (a >> 1)) / a);
  }
  return { ...frame, data };
}

class BitmapPresenter {
  constructor(canvas) {
    this.canvas = canvas;
    this.source = new OffscreenCanvas(256, 256);
    this.gl = this.source.getContext('webgl2', {
      alpha: true, premultipliedAlpha: true, antialias: false, depth: false, stencil: false,
    });
  }

  prepare() {
    const g = this.gl;
    if (!g) return false;
    const programFor = src => {
      const program = g.createProgram();
      for (const [type, code] of [[g.VERTEX_SHADER, vertex], [g.FRAGMENT_SHADER, src]]) {
        const shader = g.createShader(type);
        g.shaderSource(shader, code);
        g.compileShader(shader);
        g.attachShader(program, shader);
        g.deleteShader(shader);
      }
      g.linkProgram(program);
      return g.getProgramParameter(program, g.LINK_STATUS) ? program : null;
    };
    const texture = () => {
      const tex = g.createTexture();
      g.bindTexture(g.TEXTURE_2D, tex);
      g.texParameteri(g.TEXTURE_2D, g.TEXTURE_MIN_FILTER, g.NEAREST);
      g.texParameteri(g.TEXTURE_2D, g.TEXTURE_MAG_FILTER, g.NEAREST);
      return tex;
    };
    this.packet = 0;
    this.layers = programFor(layersFragment);
    if (this.layers) {
      this.maskTexture = texture();
      this.maskOrigin = g.getUniformLocation(this.layers, 'origin');
      this.ops = g.getUniformLocation(this.layers, 'records[0]');
      this.mw = this.mh = 0;
    }
    const program = this.program = programFor(fragment);
    if (!program) return false;
    g.useProgram(program);
    g.disable(g.DITHER);
    this.texture = texture();
    this.origin = g.getUniformLocation(program, 'origin');
    this.tileColumns = g.getUniformLocation(program, 'tileColumns');
    this.limit = Math.min(g.getParameter(g.MAX_TEXTURE_SIZE), g.getParameter(g.MAX_RENDERBUFFER_SIZE),
      ...g.getParameter(g.MAX_VIEWPORT_DIMS));
    this.tw = this.th = 0;
    // Validate before claiming the caller's canvas. Even loss of a single
    // channel value means this device must stay on the original 2D path.
    if (!this.matches2D()) return false;
    if (this.layers) {
      try {
        if (!this.matchesLayers() || !this.matchesTiles()) this.layers = null;
      } catch {
        this.layers = null;
      } finally {
        this.packet = 0;
        g.useProgram(program);
        g.bindTexture(g.TEXTURE_2D, this.texture);
      }
    }
    this.target = this.canvas.getContext('bitmaprenderer');
    return !!this.target;
  }

  matches2D() {
    // For a <= 255, premultiplication of round(255*c/a) to the nearest
    // byte recovers min(c,a). Some canvas implementations round differently.
    // Check every colour/alpha pair through the actual bitmap transfer.
    const test = new OffscreenCanvas(256, 256);
    const output = test.getContext('bitmaprenderer');
    const g = new OffscreenCanvas(256, 256).getContext('2d', { willReadFrequently: true });
    if (!output || !g) return false;
    const data = new Uint8ClampedArray(256*256*4);
    for (let i = 0; i < 65536; ++i) {
      data[4*i] = i & 255;
      data[4*i+1] = 255 - (i & 255);
      data[4*i+2] = (i + 121) & 255;
      data[4*i+3] = i >> 8;
    }
    const frame = { data, width: 256, height: 256, stride: 1024,
      bounds: { left: 0, top: 0, right: 256, bottom: 256 } };
    g.putImageData(new ImageData(straight(frame).data, 256, 256), 0, 0);
    const reference = g.getImageData(0, 0, 256, 256).data;
    this.upload(frame, output);
    g.globalCompositeOperation = 'copy';
    g.drawImage(test, 0, 0);
    const actual = g.getImageData(0, 0, 256, 256).data;
    for (let i = 0; i < actual.length; ++i) if (actual[i] !== reference[i]) return false;
    return true;
  }

  matchesLayers() {
    // Exercise both mask channels, outline subtraction, partial opacity
    // and a moving colour split against software before using the shader.
    const w = 64, h = 32, size = w*h;
    const data = new Uint8ClampedArray(4*size);
    const words = new Int32Array(data.buffer);
    const start = 4 + 208*4;
    words.set([3,w,h,start,0,3,0,w]);
    for (let i=0; i<3; ++i) {
      words.set([i,0,w-i,h,-i,0,i,17+i*13,
        0xac963bc1+i*4171,0xfe57ad02-i*3139,0,0],4+256+i*12);
    }
    for (let i=0; i<size; ++i) {
      data[start*4+2*i] = i&255;
      data[start*4+2*i+1] = (i*71+(i>>8))&255;
    }
    const frame = { data, width: w, height: h, stride: w*4,
      bounds: { left: 0, top: 0, right: w, bottom: h } };
    const canvas = new OffscreenCanvas(w,h);
    const output = canvas.getContext('bitmaprenderer');
    const g = new OffscreenCanvas(w,h).getContext('2d', { willReadFrequently: true });
    if (!output || !g) return false;
    g.putImageData(new ImageData(straight(expandLayers(frame)).data,w,h),0,0);
    const ref = g.getImageData(0,0,w,h).data;
    this.packet = 3;
    this.upload(frame,output);
    g.globalCompositeOperation = 'copy';
    g.drawImage(canvas,0,0);
    const actual = g.getImageData(0,0,w,h).data;
    for (let i=0; i<ref.length; ++i) if (actual[i] !== ref[i]) return false;
    return true;
  }

  matchesTiles() {
    // Include base-only tiles and non-monotonic offsets on both sides
    // of an atlas row. Parallel strips can arrive in either order.
    const width=128, height=32, data=new Uint8ClampedArray(4*width*height);
    const words=new Uint32Array(data.buffer);
    words.set([2048,2,0xff5f438e,0]);
    let next=14;
    for (let t=0; t<16; ++t) {
      if (t%4===1) continue;
      const start=words[4+t]=256*next--;
      for (let j=0; j<256; ++j) words[start+j]=0xff000000 | (j*0x10123+t*345);
    }
    // Two interleaved tiles use the same pair of blocks.
    words[4]=(2<<24) | (13*256);
    words[6]=words[4]+32;
    const frame={ data, width, height, stride: width*4,
      bounds: { left: 0, top: 0, right: width, bottom: height } };
    const ref=expandTiles(frame).data;
    const test=new OffscreenCanvas(width,height);
    const output=test.getContext('bitmaprenderer');
    const g=new OffscreenCanvas(width,height).getContext('2d', { willReadFrequently: true });
    if (!output || !g) return false;
    this.packet=-1;
    this.upload(frame,output);
    g.drawImage(test,0,0);
    const actual=g.getImageData(0,0,width,height).data;
    for (let i=0; i<ref.length; ++i) if (ref[i]!==actual[i]) return false;
    return true;
  }

  upload({ data, bounds, width, height, stride }, target) {
    const { gl: g, source } = this;
    if (width > this.limit || height > this.limit || g.isContextLost())
      throw new Error('WebGL surface unavailable');
    let changed = source.width !== width || source.height !== height;
    if (source.width !== width) source.width = width;
    if (source.height !== height) source.height = height;
    if (changed && (g.drawingBufferWidth !== width || g.drawingBufferHeight !== height))
      throw new Error('WebGL surface resized');
    const { left, top, right, bottom } = stride == null
      ? { left: 0, top: 0, right: width, bottom: height } : bounds;
    const w = right - left, h = bottom - top;
    g.clear(g.COLOR_BUFFER_BIT);
    if (this.packet > 0) {
      const words = new Int32Array(data.buffer,data.byteOffset,4+64*4+this.packet*12);
      const mw = words[1], mh = words[2];
      if (mw > this.limit || mh > this.limit) throw new Error('Mask texture too large');
      g.useProgram(this.layers);
      g.bindTexture(g.TEXTURE_2D, this.maskTexture);
      if (mw>this.mw || mh>this.mh) {
        this.mw = Math.min(this.limit, Math.ceil(mw/128)*128);
        this.mh = Math.min(this.limit, Math.ceil(mh/128)*128);
        changed = true;
        g.texImage2D(g.TEXTURE_2D,0,g.RG8UI,this.mw,this.mh,0,g.RG_INTEGER,g.UNSIGNED_BYTE,null);
      }
      const bytes = new Uint8Array(data.buffer, data.byteOffset+4*words[3], mw*mh*2);
      g.texSubImage2D(g.TEXTURE_2D,0,0,0,mw,mh,g.RG_INTEGER,g.UNSIGNED_BYTE,bytes);
      g.viewport(left, height-bottom, w, h);
      g.uniform2i(this.maskOrigin,left,height-top-1);
      g.uniform4iv(this.ops,words.subarray(4));
      g.drawArrays(g.TRIANGLES,0,3);
      g.useProgram(this.program);
      g.bindTexture(g.TEXTURE_2D, this.texture);
    } else if (w > 0 && h > 0) {
      const tiled = this.packet === -1;
      const [tw,th] = tiled ? new Uint32Array(data.buffer,data.byteOffset,2) : [w,h];
      if (tw>this.limit || th>this.limit) throw new Error('Pixel texture too large');
      if (this.tw < tw || this.th < th) {
        // Round up the current rectangle only. Two differently shaped
        // regions must not reserve a texture as large as both extremes.
        this.tw = Math.min(this.limit, Math.ceil(tw/128)*128);
        // A validation upload or a plain solid surface needs only a
        // few atlas rows. Reserve larger groups for animated content.
        const rows = tiled && th < 16 ? 16 : 128;
        this.th = Math.min(this.limit, Math.ceil(th/rows)*rows);
        changed = true;
        g.texImage2D(g.TEXTURE_2D, 0, g.RGBA8UI, this.tw, this.th, 0, g.RGBA_INTEGER, g.UNSIGNED_BYTE, null);
      }
      const bytes = new Uint8Array(data.buffer, data.byteOffset, tw*th*4);
      g.texSubImage2D(g.TEXTURE_2D, 0, 0, 0, tw, th, g.RGBA_INTEGER, g.UNSIGNED_BYTE, bytes);
      g.uniform1i(this.tileColumns, tiled ? w/32 : 0);
      g.viewport(left, height-bottom, w, h);
      g.uniform2i(this.origin, left, height-top-1);
      g.drawArrays(g.TRIANGLES, 0, 3);
    }
    // getError can synchronize the CPU and GPU. Check every allocation
    // including the probe, and check context loss on every submission.
    if ((changed && g.getError() !== g.NO_ERROR) || g.isContextLost()) throw new Error('WebGL upload failed');
    transfer(target, source, g);
  }

  draw(frame) {
    const { canvas, target } = this;
    if (canvas.width !== frame.width) canvas.width = frame.width;
    if (canvas.height !== frame.height) canvas.height = frame.height;
    if (this.gl) {
      try {
        this.upload(frame, target);
        this.packet = 0;
        return;
      } catch {
        this.release();
        if (this.packet) frame = this.packet === -1 ? expandTiles(frame) : expandLayers(frame);
        frame = straight(frame, !!this.packet);
        this.packet = 0;
      }
    }
    this.cpu ??= new OffscreenCanvas(frame.width, frame.height);
    this.cpu.getContext('2d', { willReadFrequently: true });
    present(this.cpu, frame);
    transfer(target, this.cpu);
  }

  // A picture of the whole canvas from the GPU's memory
  show({ width, height, bitmap }) {
    const { canvas, target } = this;
    if (canvas.width !== width) canvas.width = width;
    if (canvas.height !== height) canvas.height = height;
    target.transferFromImageBitmap(bitmap);
  }

  release() {
    this.gl?.getExtension('WEBGL_lose_context')?.loseContext();
    this.gl = this.source = null;
  }
}

export function bitmapPresenter(canvas) {
  let candidate;
  try {
    candidate = new BitmapPresenter(canvas);
    if (candidate.prepare()) return candidate;
  } catch { /* The original 2D path is still available. */ }
  candidate?.release();
  return null;
}
