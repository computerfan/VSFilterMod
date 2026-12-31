import { createRenderer } from './libass-vmod.mjs';

const get = name => fetch('./' + name).then(r => r.arrayBuffer());
const check = (ok, message) => { if (!ok) throw new Error(message); };
const same = (bytes, ref) => bytes.length === ref.length && bytes.every((n, i) => n === ref[i]);

// Exercise the private presentation path without passing a packet to
// a caller of renderRegion. Both a successful transfer and a lost source
// must match an ordinary straight-alpha full frame at the same timestamp.
async function checkLayers(gpuCanvas) {
  if (typeof OffscreenCanvas !== 'function') return 'unavailable';
  const { bitmapPresenter } = await import('./bitmap.mjs');
  const w=641, h=361, canvas=new OffscreenCanvas(w,h);
  const presenter = gpuCanvas ? await gpuCanvas(canvas) : bitmapPresenter(canvas);
  if (!presenter?.layers) {
    presenter?.release();
    return presenter ? 'left out' : 'ordinary';
  }
  const r=await createRenderer();
  const g=new OffscreenCanvas(w,h).getContext('2d',{ willReadFrequently: true });
  const lose=presenter.gl?.getExtension('WEBGL_lose_context');
  const lines=[
    '[Script Info]', 'ScriptType: v4.00+', 'PlayResX: 641', 'PlayResY: 361',
    'ScaledBorderAndShadow: yes', '[V4+ Styles]',
    'Style: Default,Arial,45,&H37112233,&H00FFFF00,&H57142FFE,&H80303030,0,0,0,0,100,100,0,0,1,4,3,7,0,0,0,1',
    '[Events]',
  ];
  for (let i=0; i<4; ++i) {
    const move=[i*37-12,i*75+1,i*15+60,i*68+9].join(',');
    lines.push('Dialogue: '+i+',0:00:00.00,0:00:05.00,Default,,0,0,0,,'+
      '{\\an7\\move('+move+')\\1c&H'+(0xace121-i*0x13771).toString(16)+'&'+
      '\\p1\\bord3\\shad3\\kf330}m 0 0 l 490 0 470 83 22 97');
  }
  try {
    r.load(lines.join('\n')+'\n');
    for (const t of [1200,0,3441,1243,1781]) {
      const full = r.render(t,w,h,{copy:true}); // ImageData requires unshared storage.
      g.putImageData(new ImageData(full.data,w,h),0,0);
      const ref=g.getImageData(0,0,w,h).data;
      r.m.vmodPresenter=presenter;
      const frame = r.renderRegion(t,w,h,{premultiplied:true});
      r.m.vmodPresenter=null;
      check(presenter.packet>0 || (gpuCanvas && presenter.packet===-3),'Missing mask packet at '+t);
      if (lose && t===1781) lose.loseContext();
      presenter.draw(frame);
      g.globalCompositeOperation='copy';
      g.drawImage(canvas,0,0);
      check(same(g.getImageData(0,0,w,h).data,ref),'Mask presentation mismatch at '+t);
      if (lose && t===1781) check(!presenter.gl,'Missing 2D fallback on lost mask upload');
      else check(presenter.webgpu || presenter.gl,'Unexpected mask upload fallback at '+t);
      frame.data.fill(93);
    }
    return gpuCanvas ? 'webgpu' : lose ? 'webgl2 / loss / 2d' : 'webgl2';
  } finally {
    presenter.release();
    r.destroy();
  }
}

// A single rotated path has sufficiently many subrow crossings for
// GPU stroke expansion, without requiring an installed font. Include
// odd pitches, non-circular pens, a clip, a seek and a legacy presenter.
export async function checkStrokes(gpuCanvas) {
  const { WebGPUCoverage } = await import('./webgpu.mjs');
  const w=1024,h=576;
  const canvas=new OffscreenCanvas(w,h);
  const presenter=await gpuCanvas(canvas);
  const test=await createRenderer(), ref=await createRenderer();
  const read=new OffscreenCanvas(w,h).getContext('2d',{willReadFrequently:true});
  const expected=new OffscreenCanvas(w,h).getContext('2d',{willReadFrequently:true});
  const path=[];
  for(let i=0;i<23;i++){
    const x=i*35;
    path.push('m',x,8,'l',x+24,0,x+18,85,x+3,81);
  }
  const script=[
    '[Script Info]', 'ScriptType: v4.00+', 'PlayResX: 1024', 'PlayResY: 576',
    'ScaledBorderAndShadow: yes', '[V4+ Styles]',
    'Style: Default,Arial,42,&H00112233,&H00FFFF00,&H57142FFE,&H80303030,0,0,0,0,100,100,0,0,1,3,1,5,0,0,0,1',
    '[Events]',
    'Dialogue: 0,0:00:00.00,0:00:05.00,Default,,0,0,0,,'+
      '{\\an5\\pos(512,288)\\p1\\xbord3\\ybord4\\frz-14\\t(\\frz14)}'+path.join(' '),
    'Dialogue: 0,0:00:05.00,0:00:09.00,Default,,0,0,0,,'+
      '{\\an5\\pos(350,280)\\p1\\clip(123,20,901,521)\\frz11\\t(\\frz-10)}'+path.join(' '),
    ''
  ].join('\n');
  let jobs=0;
  try {
    const gpu=await WebGPUCoverage.create(test.m);
    test.selectGPU(1,()=>gpu);
    await presenter.strokeReady;
    check(presenter.strokePipeline,'Missing stroke pipeline');
    ref.load(script);
    test.load(script);
    for (const t of [800,0,2440,6590,8123,800,1201,1337,4900]) {
      const full=await ref.render(t,w,h,{copy:true});
      expected.putImageData(new ImageData(full.data,w,h),0,0);
      const legacy=t===1201;
      const request=legacy ? {layers:true,webgpu:true} : presenter;
      test.m.vmodPresenter=request;
      const frame=await test.renderRegion(t,w,h,{premultiplied:true});
      test.m.vmodPresenter=null;
      presenter.packet=request.packet;
      if (legacy) check(presenter.packet>=-2,'Sent new masks to an old presenter');
      const passes=presenter.draw(frame);
      if(presenter.packet===-4) {
        check(passes===1,'Wrong stroke pass count');
        ++jobs;
      }
      read.globalCompositeOperation='copy';
      read.drawImage(canvas,0,0);
      check(same(read.getImageData(0,0,w,h).data,expected.getImageData(0,0,w,h).data),
        'Stroke mismatch at '+t+' with packet '+presenter.packet);
      frame.data.fill(213);
    }
    check(jobs>=2 && !presenter.error,'Stroke path not exercised');
    return jobs;
  } finally {
    test.m.vmodPresenter=null;
    test.destroy();
    ref.destroy();
    presenter.release();
  }
}

async function checkTiles(gpuCanvas) {
  if (typeof OffscreenCanvas !== 'function') return 'unavailable';
  const { bitmapPresenter } = await import('./bitmap.mjs');
  const w=1024, h=576, canvas=new OffscreenCanvas(w,h);
  const presenter=gpuCanvas ? await gpuCanvas(canvas) : bitmapPresenter(canvas);
  if (!presenter?.layers) {
    presenter?.release();
    return presenter ? 'left out' : 'ordinary';
  }
  const r=await createRenderer();
  const g=new OffscreenCanvas(w,h).getContext('2d',{ willReadFrequently: true });
  const lose=presenter.gl?.getExtension('WEBGL_lose_context');
  const lines=[
    '[Script Info]', 'ScriptType: v4.00+', 'PlayResX: 1024', 'PlayResY: 576',
    'ScaledBorderAndShadow: yes', '[V4+ Styles]',
    'Style: Default,Arial,45,&H00112233,&H00FFFF00,&H57142FFE,&H80303030,0,0,0,0,100,100,0,0,1,0,0,7,0,0,0,1',
    '[Events]',
    'Dialogue: 0,0:00:00.00,0:00:05.00,Default,,0,0,0,,{\\an7\\pos(0,0)\\p1}m 0 0 l 1024 0 1024 576 0 576',
    'Dialogue: 1,0:00:00.00,0:00:05.00,Default,,0,0,0,,{\\an7\\move(-18,0,930,410)\\p1\\bord7\\1a&H66&\\1c&H035EA0&}m 0 0 l 280 0 170 165 0 71',
    // A dense packet would exceed the borrowed allocation. The usual
    // premultiplied full-frame upload must still work, including the seek.
    'Dialogue: 2,0:00:02.00,0:00:03.00,Default,,0,0,0,,{\\an7\\pos(0,0)\\1c&HF0D2A3&\\p1}m 0 0 l 1024 0 1024 576 0 576',
    // A transparent fill can leave most of a large outline implicit.
    // Such a pair must never be copied into the GPU mask packet.
    'Dialogue: 1,0:00:05.00,0:00:06.00,Default,,0,0,0,,{\\an7\\pos(50,25)\\p1\\bord6\\shad0\\1a&HFF&}m 0 0 l 884 0 816 441 0 512',
    // A transparent surface and a video reader need a working image.
    // All tiles of the first three bands change, so space for the index
    // must be made before packing the more sparsely populated bands.
    'Dialogue: 0,0:00:06.00,0:00:08.00,Default,,0,0,0,,{\\an7\\pos(0,0)\\1a&H71&\\p1}m 0 0 l 1024 0 1024 576 0 576',
    'Dialogue: 1,0:00:06.00,0:00:08.00,Default,,0,0,0,,{\\an7\\pos(1,0)\\1c&H46C181&\\p1}m 0 0 l 1023 0 1023 24 0 24',
    'Dialogue: 1,0:00:07.00,0:00:08.00,Default,,0,0,0,,{\\an7\\pos(1,0)\\1c&H46C181&\\p1}m 0 0 l 1023 0 1023 576 0 576',
    'Dialogue: 2,0:00:06.00,0:00:08.00,Default,,0,0,0,,{\\an7\\move(150,200,780,345)\\1a&H58&\\glass(3,.5,4,2,16)\\p1}m 0 0 l 220 66 55 122 0 99',
  ];
  try {
    r.load(lines.join('\n')+'\n');
    for (const t of [0,1750,2510,4800,5500,3100,1781,6310,7310,1735,6890]) {
      const full=r.render(t,w,h,{copy:true});
      g.putImageData(new ImageData(full.data,w,h),0,0);
      const ref=g.getImageData(0,0,w,h).data;
      // Request the original tile format even on a WebGPU destination.
      // verifyAtlas covers the additional WebGPU-only command stream.
      const request = { layers: true };
      r.m.vmodPresenter=request;
      const frame=r.renderRegion(t,w,h,{premultiplied:true});
      r.m.vmodPresenter=null;
      presenter.packet=request.packet;
      check(presenter.packet===(t===2510 || t===5500 || t===7310 ? 0 : -1),'Unexpected tile packet at '+t);
      if (lose && t===6890) lose.loseContext();
      presenter.draw(frame);
      g.globalCompositeOperation='copy';
      g.drawImage(canvas,0,0);
      check(same(g.getImageData(0,0,w,h).data,ref),'Tile presentation mismatch at '+t);
      if (lose && t===6890) check(!presenter.gl,'Missing 2D fallback on lost tile upload');
      else check(presenter.webgpu || presenter.gl,'Unexpected tile upload fallback at '+t);
      frame.data.fill(179);
    }
    return gpuCanvas ? 'webgpu' : lose ? 'webgl2 / loss / 2d' : 'webgl2';
  } finally {
    presenter.release();
    r.destroy();
  }
}

async function checkBitmap() {
  if (typeof OffscreenCanvas !== 'function') return 'unavailable';
  const { bitmapPresenter } = await import('./bitmap.mjs');
  const width = 273, height = 279;
  const canvas = new OffscreenCanvas(width, height);
  const presenter = bitmapPresenter(canvas);
  if (!presenter) {
    check(canvas.getContext('2d'), 'Bitmap probe claimed the destination');
    return '2d';
  }
  try {
    const make = () => new OffscreenCanvas(width, height).getContext('2d', { willReadFrequently: true });
    const g = make(), ref = make();
    const lose = presenter.gl.getExtension('WEBGL_lose_context');
    const data = new Uint8ClampedArray(256*256*4);
    const converted = new ImageData(256, 256);
    for (let i = 0; i < 65536; ++i) {
      const a = i >> 8;
      data[4*i+3] = converted.data[4*i+3] = a;
      for (let k = 0; k < 3; ++k) {
        const c = (i + k*71) & 255;
        data[4*i+k] = c;
        converted.data[4*i+k] = a ? Math.round(255*c/a) : c;
      }
    }
    const info = () => g.getImageData(0, 0, width, height).data;
    const read = () => {
      g.globalCompositeOperation = 'copy';
      g.drawImage(canvas, 0, 0);
      return info();
    };
    for (const left of [0, 3, 13, 17]) {
      const top = left + 3;
      let returned;
      if (left === 3 && lose) {
        const source = presenter.source;
        const transfer = source.transferToImageBitmap.bind(source);
        source.transferToImageBitmap = () => {
          returned = transfer();
          lose.loseContext();
          return returned;
        };
      }
      const useGPU = !!presenter.gl;
      presenter.draw({ data: useGPU ? data : converted.data, width, height, stride: 1024,
        bounds: { left, top, right: left+256, bottom: top+256 } });
      ref.clearRect(0, 0, width, height);
      ref.putImageData(converted, left, top);
      check(same(read(), ref.getImageData(0, 0, width, height).data), 'Bitmap colour or position at ' + left);
      if (left === 0) check(presenter.gl, 'WebGL upload failed after probe');
      if (left === 3 && lose) {
        check(!presenter.gl, 'Context loss did not switch to 2D');
        check(returned?.width === 0, 'Discarded bitmap was not closed');
      }
    }
    presenter.draw({ data: new Uint8ClampedArray(), width, height, stride: 0,
      bounds: { left: 0, top: 0, right: 0, bottom: 0 } });
    check(!read().some(Boolean), 'Stale bitmap after empty region');
    return lose ? 'webgl2 / loss / 2d' : 'webgl2';
  } finally { presenter.release(); }
}

// Light that WebGPU works out is rounded a little differently: up to 2 levels of 255, as the pixel is laid over a picture
const lit = /\\(bloom|rays|dof|shutter)\b/;
function near(a, b, most = 2) {
  for (let i = 0; i < a.length; i += 4) {
    if (Math.abs(a[i + 3] - b[i + 3]) > most) return false;
    for (let c = i; c < i + 3; c++) if (Math.abs(a[c] * a[i + 3] - b[c] * b[i + 3]) > most * 255) return false;
  }
  return a.length === b.length;
}

async function checkWorker(options, cases, expected, width, height, direct, gpu = 'on') {
  const { createWorkerRenderer, VmodError } = await import('./worker.mjs');
  const wasmURL = options.workerURL ? './parallel/ass-vmod.wasm' : './ass-vmod.wasm';
  const r = await createWorkerRenderer({ ...options, gpu, wasmURL, wholeFrames: false });
  try {
    check(r.info.threaded === !!options.workerURL, 'Unexpected worker module');
    const canvas = document.createElement('canvas'), full = document.createElement('canvas');
    for (const c of [canvas, full]) {
      c.width = width;
      c.height = height;
      c.getContext('2d', { willReadFrequently: true });
    }
    const snapshot = c => c.getContext('2d').getImageData(0, 0, width, height).data;
    let kept;
    for (const { name, script, video, time } of cases) {
      const background = video ? Uint8Array.from({ length: width*height*4 }, (_, i) => i) : null;
      await r.load(script);
      if (video) {
        const first = await r.renderRegion(time, width, height);
        check(first.readsVideo, 'Missing video requirement for ' + name);
        check(!(await r.renderRegion(6000, width, height)).readsVideo, 'Stale video requirement for ' + name);
        const again = await r.renderRegion(time, width, height);
        check(again.readsVideo && same(again.data, first.data), 'Worker replay differs in ' + name);
      }
      const frame = await r.render(time, width, height, { background });
      const alike = gpu === 'webgpu' && lit.test(script) ? near : same;
      check(alike(frame.data, expected[name]), 'Worker output differs in ' + name);
      if (!kept) kept = frame.data;
    }
    check(same(kept, expected[cases[0].name]), 'Worker reused a returned frame');
    const glass = cases.find(c => c.name === 'glass');
    const g = full.getContext('2d');
    g.fillStyle = '#24a860';
    g.fillRect(0, 0, width, height);
    g.fillStyle = '#9831ff';
    g.fillRect(0, height / 2, width, height / 2);
    const source = snapshot(full);
    await r.load(glass.script);
    const videoFrame = await r.draw(canvas, glass.time, full);
    const reference = direct.load(glass.script).render(glass.time, width, height, { background: source });
    check(videoFrame.readsVideo && same(videoFrame.data, reference.data), 'Worker video compositing');
    check(same(snapshot(full), source), 'Changed source canvas');
    // Queue replacement, render and release without waiting between them.
    // A mutable source (including a subarray) must be snapshotted on upload.
    const still = new Uint8Array(source.length + 16).subarray(7, 7 + source.length);
    still.set(source);
    const upload = r.setBackground(still, width, height);
    still.fill(13);
    const cached = () => r.render(glass.time, width, height, { background: 'cached' });
    const [, saved, live, replay] = await Promise.all([
      upload, cached(), r.render(glass.time, width, height, { background: still }), cached(),
    ]);
    check(same(saved.data, reference.data) && same(replay.data, reference.data) &&
      !same(live.data, saved.data), 'Cached background changed with live input');
    const rejected = async (request, type) => {
      try { await request; } catch (e) { return e instanceof type; }
      return false;
    };
    const show = (time, opts) => r.present(time, width, height, opts);
    check(await rejected(show(glass.time), Error), 'Unexpected default worker canvas');
    check(await rejected(r.setCanvas(canvas), TypeError), 'Transferred an HTML canvas');
    let display;
    if (typeof canvas.transferControlToOffscreen === 'function' && r.canCapture) {
      display = document.createElement('canvas');
      display.width = width;
      display.height = height;
      document.body.append(display);
      const offscreen = display.transferControlToOffscreen();
      // Reading GPU images into an HTML canvas can change its rounding
      // of half-integer straight channels mid-test. Keep the readback
      // backend constant and separately check HTML canvas compositing.
      const readback = gpu === 'webgpu' ? new OffscreenCanvas(width, height) : document.createElement('canvas');
      readback.width = width;
      readback.height = height;
      const ctx = readback.getContext('2d', { willReadFrequently: true });
      const composite = document.createElement('canvas');
      composite.width = width;
      composite.height = height;
      const over = (source, color) => {
        const g = composite.getContext('2d', { willReadFrequently: true });
        g.globalCompositeOperation = 'copy';
        g.fillStyle = color;
        g.fillRect(0, 0, width, height);
        g.globalCompositeOperation = 'source-over';
        g.drawImage(source, 0, 0);
        return snapshot(composite);
      };
      display.matchesFrame = async (expected, source = full) => {
        // Updates to the placeholder arrive on a later animation frame.
        for (let i = 0; i < 12; ++i) {
          await new Promise(resolve => requestAnimationFrame(resolve));
          ctx.globalCompositeOperation = 'copy';
          ctx.drawImage(display, 0, 0);
          if (!same(snapshot(readback), expected)) continue;
          if (r.presentation === 'webgl2') {
            for (const color of ['#000', '#fff', '#67b02d'])
              check(same(over(display, color), over(source, color)), 'HTML composition on ' + color);
          }
          return true;
        }
        const actual = snapshot(readback);
        let pixels = 0, peak = 0, first;
        for (let i = 0; i < actual.length; i += 4) {
          let diff = 0;
          for (let j = i; j < i + 4; ++j) diff = Math.max(diff, Math.abs(actual[j] - expected[j]));
          if (diff) {
            pixels++;
            peak = Math.max(peak, diff);
            if (!first) first = [i, [...expected.slice(i,i+4)], [...actual.slice(i,i+4)]];
          }
        }
        throw new Error('Worker readback ' + JSON.stringify({ pixels, peak, first }));
      };
      const [, shown] = await Promise.all([r.setCanvas(offscreen, { accelerated: gpu === 'webgpu' }),
        show(glass.time, { background: 'cached' })]);
      check(r.presentation === '2d' || (gpu === 'webgpu' && r.presentation === 'webgl2'),
        'Missing presentation backend');
      check(shown.readsVideo && !('data' in shown) && !('stride' in shown) &&
        await display.matchesFrame(snapshot(canvas), canvas), 'Direct worker video compositing');
      check(await rejected(r.present(0, height, width, { background: 'cached' }), RangeError),
        'Worker canvas invalid still geometry');
    }
    check(await rejected(r.render(glass.time, height, width, { background: 'cached' }), RangeError),
      'Cached background geometry');
    check(await rejected(r.setBackground(still, width - 1, height), RangeError) &&
      same((await cached()).data, saved.data), 'Invalid upload replaced the still');
    const [, replaced] = await Promise.all([r.setBackground(still.slice().buffer, width, height),
      cached(), r.setBackground(null)]);
    check(same(replaced.data, live.data) && await rejected(cached(), Error), 'Background replacement and release');
    const item = cases.find(c => c.name === 'animated');
    await r.load(item.script);
    direct.load(item.script);
    for (const time of [300, 1400, 3800, 5200, 100, 5100]) {
      const patch = await r.drawRegion(canvas, time);
      const reference = direct.draw(full, time);
      const rebuilt = new Uint8ClampedArray(width * height * 4);
      const { left, top, bottom } = patch.bounds;
      for (let y = top; y < bottom; y++) {
        const p = (y - top) * patch.stride;
        rebuilt.set(patch.data.subarray(p, p + patch.stride), 4 * (y * width + left));
      }
      const describe = (a, b) => {
        let count = 0, peak = 0, first;
        for (let i = 0; i < a.length; i++) if (a[i] !== b[i]) {
          count++;
          peak = Math.max(peak, Math.abs(a[i] - b[i]));
          if (!first) first = [i, a[i], b[i]];
        }
        return JSON.stringify({ count, peak, first, bounds: patch.bounds, ref: reference.bounds });
      };
      check(same(rebuilt, reference.data), 'Worker raw pixels at ' + time + describe(rebuilt, reference.data));
      const shown = snapshot(canvas), target = snapshot(full);
      check(same(shown, target), 'Stale overlay at ' + time + describe(shown, target));
      if (display) {
        const summary = await show(time);
        check(!('data' in summary) && summary.stride === patch.stride &&
          JSON.stringify(summary.bounds) === JSON.stringify(patch.bounds) &&
          await display.matchesFrame(target), 'Direct worker overlay at ' + time);
      }
      check((patch.data.length === 0) === (time >= 5000), 'Empty region');
    }
    if (display) {
      // Repeated transparent presentations may reuse the canvas only
      // within the literal's segment, up to the last rounded CSRI tick.
      const literal = item.script.split('Dialogue:')[0] +
        'Dialogue: 0,0:00:01.00,0:00:02.00,Bare,,0,0,0,,IA十\n';
      await r.load(literal);
      direct.load(literal);
      for (const ms of [1000, 1200, 1999.99994, 1999.99996, 1100, 1000, 999.99994]) {
        const target = direct.draw(full, ms), summary = await show(ms);
        check(JSON.stringify(target.bounds) === JSON.stringify(summary.bounds) &&
              await display.matchesFrame(snapshot(full)), 'Repeated overlay at ' + ms);
      }
      await show(1200);
      check(await rejected(show(NaN), RangeError), 'Cached overlay accepted an invalid timestamp');
      const other = literal.replace('IA十', 'A十IA');
      await show(1200);
      const [, next] = await Promise.all([r.load(other), show(1200)]);
      direct.load(other).draw(full, 1200);
      check(!next.readsVideo && await display.matchesFrame(snapshot(full)), 'Stale cached overlay after load');
      await r.load(item.script);
      direct.load(item.script);
      const small = await r.present(300, width / 2, height / 2);
      check(small.width === width / 2 && small.height === height / 2, 'Direct worker resize');
      await r.setCanvas(null);
      check(r.presentation === null, 'Released worker retained presentation backend');
      check(await rejected(show(300), Error), 'Released worker canvas retained');
      display.remove();
    }
    let error;
    try { await r.load('bad'); } catch (e) { error = e; }
    check(error instanceof VmodError && error.code === -2, 'Worker error code lost');
    check(same((await r.render(item.time, width, height)).data, expected.animated), 'Previous script lost');
    const [first, , next] = await Promise.all([
      r.render(item.time, width, height), r.load(glass.script), r.renderRegion(glass.time, width, height)
    ]);
    check(same(first.data, expected.animated) && next.readsVideo, 'Re-entered a suspended render');
    const info = r.info;
    await r.setGPU('off');
    check(r.info.gpu === 'CPU', 'Worker did not release GPU');
    await r.load(item.script.split('Dialogue:')[0]);
    const packet = '0,0,Bare,,0,0,0,,' + item.script.split(',0,0,0,,').pop().trim();
    check(r.info.track?.eventCount === 0, 'Worker retained old events');
    await r.push(packet, 0, 5000);
    check(r.info.track.endMs === 5000 && r.info.track.eventCount === 1, 'Worker timeline');
    check(same((await r.render(item.time, width, height)).data, expected.animated), 'Worker stream');
    await r.discard();
    check(r.info.track.endMs === 0, 'Worker timeline was not reset');
    check(!(await r.renderRegion(item.time, width, height)).data.length, 'Worker discard');
    const pending = r.render(1200, width, height);
    r.destroy();
    try { await pending; throw new Error('Uncancelled request'); }
    catch (e) { check(e.message.includes('destroyed'), 'Pending request after destroy'); }
    return info;
  } finally { r.destroy(); }
}

export async function verifyVideo(file = 'video.webm', blob = true) {
  const { createWorkerRenderer } = await import('./worker.mjs');
  const { cases } = await (await fetch(new URL('./cases.json', import.meta.url))).json();
  const item = cases.find(c => c.name === 'glass');
  const r = await createWorkerRenderer({ script: item.script });
  const canvas = document.createElement('canvas'), video = document.createElement('video');
  const wait = name => new Promise((resolve, reject) => {
    const end = error => {
      clearTimeout(timer);
      video.removeEventListener(name, success);
      video.removeEventListener('error', failed);
      if (error) reject(error);
      else resolve();
    };
    const success = () => end();
    const failed = () => end(new Error('Video error ' + video.error?.code + ' waiting for ' + name));
    const timer = setTimeout(() => end(new Error('Timed out waiting for ' + name)), 15000);
    video.addEventListener(name, success);
    video.addEventListener('error', failed);
  });
  video.muted = video.playsInline = true;
  video.width = 320;
  video.height = 180;
  document.body.append(video);
  const path = new URL(file, import.meta.url);
  const url = blob ? URL.createObjectURL(await (await fetch(path)).blob()) : path.href;
  try {
    const loaded = wait('loadeddata');
    video.src = url;
    await loaded;
    const frames = [], errors = [];
    let hasPixels = false;
    const checkUntil = async test => {
      for (let i = 0; i < 400; i++) {
        if (errors.length) throw errors[0];
        if (test()) return;
        await new Promise(resolve => setTimeout(resolve, 10));
      }
      throw new Error('Timed out waiting for video. Frames ' + frames);
    };
    // A slow decoder can fire loadeddata well before either snapshot API
    // yields a usable frame. Keep this case deterministic on fast machines.
    const makeBitmap = globalThis.createImageBitmap, Frame = globalThis.VideoFrame;
    const simulateDelay = r.canCapture && typeof makeBitmap === 'function';
    let retries = 0, stop;
    if (simulateDelay) {
      if (Frame) globalThis.VideoFrame = class {
        constructor() { throw new DOMException('Decoding', 'InvalidStateError'); }
      };
      globalThis.createImageBitmap = async source => {
        if (source === video && ++retries <= 6) throw new DOMException('Decoding', 'InvalidStateError');
        return makeBitmap.call(globalThis, source);
      };
    }
    try {
      stop = r.attach(video, canvas, { onVideo: true, offsetMs: 12,
        onFrame(frame, ms) {
          frames.push(ms);
          check(frame.readsVideo && frame.data[3] === 255, 'Missing video input');
          if (frame.data[0] || frame.data[1] || frame.data[2]) hasPixels = true;
          check(canvas.width === 320 && canvas.height === 180, 'Wrong video size');
        }, onError: error => errors.push(error) });
      await checkUntil(() => frames.length);
      if (simulateDelay) check(retries > 6, 'Did not wait for a usable first frame');
    } finally {
      if (simulateDelay) {
        if (Frame) globalThis.VideoFrame = Frame;
        globalThis.createImageBitmap = makeBitmap;
      }
    }
    check(frames[0] === 12, 'First presentation time');
    await video.play();
    await checkUntil(() => frames.at(-1) >= 180 && hasPixels);
    video.pause();
    for (const t of [1.4, .2, 1.1]) {
      const sought = wait('seeked');
      video.currentTime = t;
      await sought;
      // Media Foundation can settle a few ms away from the requested seek.
      const actual = video.currentTime;
      check(Math.abs(actual - t) < 1 / 12, 'Seek missed the target frame');
      await checkUntil(() => Math.abs(frames.at(-1) - actual*1000 - 12) < 2);
    }
    stop();
    const n = frames.length;
    const sought = wait('seeked');
    video.currentTime = .3;
    await sought;
    check(frames.length === n, 'Detached renderer drew another frame');
    await r.load(cases.find(c => c.name === 'gradient').script);
    const old = r.attach(video, canvas, { onFrame: () => errors.push(new Error('Stale attachment')) });
    let overlay = false;
    const detach = r.attach(video, canvas, { onFrame: f => { overlay = f.stride > 0; } });
    old();
    await checkUntil(() => overlay);
    detach();
    // A paused player does not supply another video tick. Loading, adding
    // and removing stream events must update the overlay without a seek.
    const gradient = cases.find(c => c.name === 'gradient').script;
    const header = gradient.split('Dialogue:')[0];
    const packet = '0,0,Bare,,0,0,0,,' + gradient.split(',0,0,0,,').pop().trim();
    const verifyPaused = async renderer => {
      const stamp = video.currentTime;
      const edits = [], housekeeping = [];
      await renderer.load(gradient);
      const release = renderer.attach(video, canvas, {
        region: true, onError: error => errors.push(error),
        onFrame(frame, ms) {
          check(ms === Math.round(stamp * 10000000) / 10000 && video.paused, 'Track update moved the video clock');
          edits.push(frame.data.length > 0);
          // A player may do housekeeping here. It must not recursively
          // request another frame just because the video is paused.
          if (edits.length < 8) housekeeping.push(renderer.discard(0));
        }
      });
      try {
        await checkUntil(() => edits.length > 0);
        await renderer.load(header);
        await checkUntil(() => edits.length > 1);
        await renderer.push(packet, 0, 5000);
        await checkUntil(() => edits.length > 2);
        await renderer.discard();
        await checkUntil(() => edits.length > 3);
        await Promise.all(housekeeping);
        check(edits.join() === 'true,false,true,false', 'Paused edits: ' + edits);
        const pixels = canvas.getContext('2d').getImageData(0, 0, canvas.width, canvas.height);
        check(!pixels.data.some(Boolean), 'Discard left stale subtitles');
      } finally { release(); }
    };
    await verifyPaused(r);
    const direct = await createRenderer();
    try { await verifyPaused(direct); }
    finally { direct.destroy(); }
    return frames.length;
  } finally {
    r.destroy();
    video.pause();
    video.removeAttribute('src');
    video.load();
    video.remove();
    if (blob) URL.revokeObjectURL(url);
  }
}

// Compare the four-lane kernel against the original scalar WebGPU
// kernel. Odd strides exercise row tails. Disabled axes still normalize.
async function checkGaussianJobs(gpu) {
  const pairs = [];
  const tests = [
    [1,1,1,1], [2,7,3,0], [3,1,0,2], [4,5,4,4], [5,3,5,5],
    [15,13,6,6], [16,17,7,0], [17,32,0,8], [63,49,13,13],
    [64,9,32,32], [65,61,50,50], [257,259,128,128],
    // Column tails, partial groups of four packed words, single-axis
    // passes, truncated centre, repeated radii and both threshold edges.
    [253,256,20,20,4,[20,19,14,1]], [254,257,36,36,4,[36,34,21,16]],
    [255,262,95,95,1,[95,42]], [256,259,128,128,1,[128,128]],
    [257,258,96,0,1,[96]], [258,259,0,112,1,[112,67]],
    [1001,67,128,128,2,[128,36]], [254,255,36,36,4,[36,32,21,7]],
    [257,257,19,19,4,[19,17,13,2]],
  ];
  for (const [w,h,rx,ry,centre,boxes] of tests) {
    const taps = Array.from({length: Math.max(rx,ry)+1}, (_,i) =>
      !boxes ? 1+(i%5) : i === 0 ? centre : boxes.filter(r => r >= i).length);
    const sum = taps.reduce((a,b) => a+2*b, -taps[0]);
    const source = Uint8Array.from({length: w*h}, (_,i) => i%3 ? 255 : (i*167) % 256);
    const run = async compact => {
      const pitch = compact ? Math.ceil(w/4) : w;
      const words = pitch*h+taps.length;
      const data = 16, passes = data+4*words;
      const heap = new Uint8Array(passes+72);
      heap.fill(73,0,data);
      const view = compact ? new Uint8Array(heap.buffer,data) : new Uint32Array(heap.buffer,data);
      const stride = compact ? 4*pitch : w;
      for (let y=0; y<h; y++) view.set(source.subarray(y*w,(y+1)*w),y*stride);
      new Uint32Array(heap.buffer,data+4*pitch*h).set(taps);
      const p = new Uint32Array(heap.buffer,passes);
      const f = new Float32Array(heap.buffer,passes);
      p.set([w,h,0,words,0,rx,0,compact?4:0,0,w,h,words,0,1,ry,0,compact?4:0,0]);
      f[8] = 64/(rx ? sum : 1);
      f[17] = 1/(64*(ry ? sum : 1));
      const last = data+4*pitch*h;
      const tail = heap.slice(last);
      const before = compact ? heap.slice(data,passes) : null;
      check(await gpu.run(heap,data,words,passes,2), 'Gaussian dispatch '+gpu.error);
      if (compact) pairs.push({before, after: heap.slice(data,passes), params: p.slice()});
      check(heap.subarray(0,data).every(x=>x===73) && same(heap.subarray(last),tail),
        'Gaussian transfer changed adjacent memory');
      const out = new Uint8Array(w*h);
      for (let y=0; y<h; y++) out.set(view.subarray(y*stride,y*stride+w),y*w);
      return out;
    };
    check(same(await run(false),await run(true)), 'Gaussian mismatch '+[w,h,rx,ry]);
  }
  // Mix pitches and weights in one round trip, including unaligned row
  // tails. Each image, its padding and the taps must match a separate run.
  const data = 16, bytes = pairs.reduce((n,p) => n+p.before.length, 0);
  const words = bytes/4, passes = data+bytes;
  const heap = new Uint8Array(passes+72*pairs.length);
  heap.fill(91,0,data);
  let at = data;
  for (let i=0; i<pairs.length; ++i) {
    const {before, params} = pairs[i];
    heap.set(before,at);
    params[2] = params[12] = (at-data)/4;
    params[3] = params[11] = words;
    new Uint32Array(heap.buffer,passes+72*i,18).set(params);
    at += before.length;
  }
  const tail = heap.slice(passes);
  check(await gpu.run(heap,data,words,passes,2*pairs.length), 'Batch dispatch '+gpu.error);
  check(heap.subarray(0,data).every(v=>v===91) && same(heap.subarray(passes),tail),
    'Batch changed adjacent memory');
  at = data;
  for (const {after} of pairs) {
    check(same(heap.subarray(at,at+after.length),after),'Batch mismatch at '+at);
    at += after.length;
  }
  return tests.length;
}

// Check the device boundary separately from ASS layout. The scalar reference
// has one value per pixel and never packs adjacent samples into a word.
async function checkEdgeJobs(gpu) {
  const loss = 471; // EdgeBlur, in sixteenths of the intermediate value
  const tests = [
    [1, 3, 0, 32], [2, 1, 0, 63], [3, 3, 1, 0], [4, 6, 1, 41],
    [31, 19, 6, 0], [32, 17, 7, 1], [33, 18, 3, 48], [51, 37, 32, 0],
    [97, 91, 60, 53], [72, 18, 256, 0], [23, 29, 254, 1],
  ];
  for (const [w, h, edges, side] of tests) {
    const pitch = Math.ceil(w / 2), words = pitch*h;
    const count = edges + (side ? 2 : 0), offset = 4*words;
    const heap = new Uint8Array(offset + count*36);
    const pairs = new Uint16Array(heap.buffer, 0, 2*words);
    const params = new Uint32Array(heap.buffer, offset);
    let a = new Uint16Array(w*h), b = a.slice();
    let seed = 7;
    for (let y = 0; y < h; y++) for (let x = 0; x < w; x++) {
      seed = (Math.imul(seed,1664525) + 1013904223) >>> 0;
      // Solid interiors exercise both the 16-bit sum limit and zero loss.
      a[y*w+x] = pairs[2*pitch*y+x] = x > w/2 ? 4080 : seed % 4081;
    }
    for (let t = 0; t < count; t++) {
      const op = t < edges ? 2 : 4 + t - edges;
      params.set([w, h, (t%2)*words, (1-t%2)*words, op, side, loss, 0, 0], t*9);
      for (let y = 0; y < h; y++) for (let x = 0; x < w; x++) {
        const i = y*w+x, c = a[i];
        if (op === 2) {
          b[i] = c;
          if (!x || !y || x+1 === w || y+1 === h) continue;
          let sum = 0;
          for (let j = -1; j <= 1; j++) for (let k = -1; k <= 1; k++)
            sum += a[i+j*w+k] * (j ? 1 : 2) * (k ? 1 : 2);
          if (sum !== 16*c) b[i] = Math.max(0,sum-loss) >> 4;
        } else {
          const d = op === 4 ? 1 : w, at = op === 4 ? x : y, n = op === 4 ? w : h;
          const neighbors = (at ? a[i-d] : 0) + (at+1 < n ? a[i+d] : 0);
          b[i] = (neighbors*side + (256-2*side)*c + 128) >> 8;
        }
      }
      [a,b] = [b,a];
    }
    check(await gpu.run(heap, 0, words, offset, count), 'WebGPU edge dispatch: ' + gpu.error);
    for (let y = 0; y < h; y++) {
      const row = 2*pitch*y;
      check(same(pairs.subarray(row,row+w), a.subarray(w*y,w*y+w)), 'WebGPU edge row ' + [w,h,y]);
      if (w % 2) check(pairs[row+w] === 0, 'Nonzero edge padding');
    }
  }
  return tests.length;
}

// Measure selection by completed work. A device name alone does not prove
// a dispatch. Keep the transparent result identical to the CPU at each size.
async function checkAutomatic(options, sample, direct, webgpu) {
  const { createWorkerRenderer } = await import('./worker.mjs');
  const r = await createWorkerRenderer({ ...options, gpu: 'auto', wholeFrames: false });
  try {
    const header = sample.script.split('Dialogue:')[0] + 'Dialogue: 0,0:00:00.00,0:00:05.00,Bare,,0,0,0,,';
    const device = r.info.gpu;
    if (webgpu) check(device === 'WebGPU', 'Worker auto did not select WebGPU');
    direct.setGPU('off');
    const dispatches = [];
    for (const [width, height, edges] of [[640,360,60], [1920,1080,60], [1920,1080,120]]) {
      const script = header + String.raw`{\an5\pos(160,90)\p1\bord0\be${edges}.5}m 0 0 l 260 8 245 106 30 99 0 30` + '\n';
      const ref = direct.load(script).renderRegion(2200,width,height);
      const before = r.info.passes;
      await r.load(script);
      const frame = await r.renderRegion(2200,width,height);
      const dispatched = r.info.passes - before;
      // The large fixture has enough tiles to share a chain of up to
      // 64 passes between the owner and three or more helpers.
      const tiled = r.info.helpers >= 3 && edges <= 64;
      const useGPU = width > 640 && !tiled &&
        (device === 'WebGPU' || (device === 'WebGL 2' && edges === 120));
      check(ref.data.length && same(frame.data,ref.data), 'Auto coverage changed ' + [width,edges]);
      check(!r.info.fallbacks && dispatched === (useGPU ? edges+2 : 0),
        'Unexpected auto decision ' + [device,width,edges,dispatched] + ' ' + JSON.stringify(r.info));
      dispatches.push(dispatched);
    }
    return { device, dispatches };
  } finally { r.destroy(); }
}

// Exercise the unmodified upstream effect on an in-memory test font. The
// reference uses a different Wasm instance so the two cannot share marks.
async function checkGrids(options, direct, WebGPUCoverage) {
  const source = await get('smoke.ass');
  const cpu = await createRenderer({ ...options, script: source });
  const device = await WebGPUCoverage.create(direct.m);
  try {
    direct.selectGPU(2, () => device);
    direct.load(source);
    check(direct.info.gpuFeatures.includes('grid'), 'Missing grid capability');
    const grid = device.grid, queue = device.device.queue;
    const run = grid.run.bind(grid), write = queue.writeBuffer.bind(queue);
    let uploaded = 0, skipped = 0, reject = false, reset = false, resumed = false;
    queue.writeBuffer = (target, ...args) => {
      if (target === grid.storage) uploaded += args[3];
      return write(target, ...args);
    };
    grid.run = async (heap, batch, warm) => {
      const [previous, next] = new BigUint64Array(heap.buffer, batch+32, 2);
      if (!next) return run(heap, batch, warm);
      if (reject) {
        reject = false;
        reset = true;
        return 0; // Keep the old GPU buffer, but advance one step on the CPU.
      }
      if (reset) {
        check(!previous, 'CPU simulation step left a stale GPU state');
        reset = false;
        resumed = true;
      }
      const [, , moves, n] = new Uint32Array(heap.buffer, batch, 4);
      const transfers = new Uint32Array(heap.buffer, moves, 4*n);
      let expected = 0;
      for (let i = 0; i < transfers.length; i += 4)
        if (!transfers[i] && transfers[i+2]) expected += transfers[i+3]*4;
      uploaded = 0;
      const result = await run(heap, batch, warm);
      if (result > 0 && previous) skipped += expected - uploaded;
      return result;
    };
    const compare = async (t, method = 'render') => {
      const ref = cpu[method](t, 960, 540);
      const frame = await direct[method](t, 960, 540);
      check(ref.data.length && same(frame.data, ref.data), 'Formula grid differs at ' + t);
    };
    await compare(1033);
    check(direct.info.passes > 1, 'No WebGPU simulation steps');
    await compare(1067, 'renderRegion');
    await compare(1100);
    await compare(1133);
    check(skipped > 0, 'No simulation planes reused');
    reject = true;
    await compare(1200);
    check(!reject && resumed, 'Grid did not resume after a CPU step');
    await compare(1627.5);
    await compare(1150);
    await compare(1580, 'renderRegion');
    const stats = direct.info;
    check(!stats.fallbacks && !stats.gpuError, 'Grid failed ' + JSON.stringify(stats));
    device.device.destroy();
    await device.device.lost;
    await compare(1750);
    await compare(1850);
    check(direct.info.fallbacks === 1 && direct.info.gpu === 'CPU' && !direct.info.gpuFeatures.length,
      'Failed grid did not resume on CPU');
    return { ...stats, reusedBytes: skipped };
  } finally {
    direct.setGPU('off');
    cpu.destroy();
  }
}

// Two dispatches share one readback, even with a downscaled intermediate.
// Reject the combined job once to model a shader that's still compiling.
async function checkGridChain(direct, item, WebGPUCoverage) {
  const w = 653, h = 367;
  const background = Uint8Array.from({ length: 4*w*h }, (_, i) => i*71);
  direct.setGPU('off');
  direct.load(item.script);
  const ref = direct.render(item.time, w, h, { background, copy: true });
  const gpu = await WebGPUCoverage.create(direct.m);
  try {
    direct.selectGPU(2, () => gpu);
    const run = gpu.grid.run.bind(gpu.grid);
    const groups = [];
    let reject = false;
    gpu.grid.run = async (heap, batch, warm) => {
      const [,count,moves,n] = new Uint32Array(heap.buffer, batch, 4);
      const transfers = new Uint32Array(heap.buffer, moves, 4*n);
      let reads = 0;
      for (let i = 0; i < n; ++i) if (transfers[4*i]) ++reads;
      groups.push([count, reads]);
      if (reject && count === 2) return 0;
      return run(heap, batch, warm);
    };
    for (reject of [false,true,false]) {
      groups.length = 0;
      const frame = await direct.render(item.time, w, h, { background });
      check(same(frame.data, ref.data), 'Batched layer changed the composite');
      check(groups[0]?.[0] === 2 && groups[0][1] === 1 &&
        (reject ? groups.length > 1 : groups.length === 1), 'Unexpected grid batches ' + JSON.stringify(groups));
      check(!direct.info.fallbacks && frame.activity.gpuPasses === 2, 'Layer replay lost its device');
    }
    return groups;
  } finally { direct.setGPU('off'); }
}

// Drop a device after it accepts the layer but before the readback.
// A partial commit would blend the source over the background twice.
async function checkLayerLoss(direct, item, WebGPUCoverage) {
  const w = 653, h = 367;
  const background = Uint8Array.from({ length: 4*w*h }, (_, i) => i*71);
  direct.setGPU('off');
  direct.load(item.script);
  const expected = direct.render(item.time, w, h, { background, copy: true });
  const gpu = await WebGPUCoverage.create(direct.m);
  try {
    direct.selectGPU(2, () => gpu);
    const queue = gpu.device.queue;
    const submit = queue.submit.bind(queue);
    let submitted = 0;
    queue.submit = commands => {
      submit(commands);
      submitted++;
      gpu.device.destroy();
    };
    const frame = await direct.render(item.time, w, h, { background });
    check(submitted === 1 && direct.info.fallbacks === 1 && !frame.activity.gpuPasses,
      'Layer device loss did not fall back exactly once');
    check(same(frame.data, expected.data), 'Device loss changed the composite');
    check(direct.info.gpu === 'CPU' && !direct.info.gpuFeatures.length, 'Lost layer device still active');
    const again = await direct.render(item.time, w, h, { background });
    check(same(again.data, expected.data) && direct.info.fallbacks === 1,
      'CPU layer replay after device loss');
    return direct.info;
  } finally { direct.setGPU('off'); }
}

async function checkPoints(options, webgpu) {
  const { createWorkerRenderer } = await import('./worker.mjs');
  const worker = await createWorkerRenderer({ ...options, gpu: webgpu ? 'webgpu' : 'off', wholeFrames: false });
  const ref = await createRenderer(options);
  const steps = {};
  try {
    for (const name of ['sand.ass', 'splash.ass']) {
      const source = await get(name);
      // Disable synchronous compilation for just the reference track.
      const original = WebAssembly.Module;
      try {
        WebAssembly.Module = class { constructor() { throw new Error('disabled by test'); } };
        ref.load(source);
      } finally { WebAssembly.Module = original; }
      await worker.load(source);
      let n = 0, passes = 0;
      const background = Uint8Array.from({ length: 4*653*367 }, (_, i) => i*71);
      for (const t of [1000, 1033, 2250, 2300, 1280, 2300, 3100, 8200, 3167, 3100]) {
        const method = t === 1280 || t === 3167 ? 'renderRegion' : 'render';
        const [w, h] = t >= 3100 ? [653, 367] : [640, 360];
        const opts = t === 3100 ? { background } : {};
        const a = ref[method](t, w, h, opts);
        const b = await worker[method](t, w, h, opts);
        check(same(a.data, b.data) && Object.keys(a.bounds).every(k => a.bounds[k] === b.bounds[k]),
          name + ' point pixels or bounds differ at ' + t);
        check(!a.activity.compiledSteps && !b.activity.interpretedSteps &&
          a.activity.interpretedSteps === b.activity.compiledSteps, name + ' point engines');
        n += b.activity.compiledSteps;
        passes += b.activity.gpuPasses;
      }
      check(n > 1 && !worker.info.warning, name + ' did not advance');
      check(!worker.info.fallbacks && (passes > 0) === webgpu, name + ' unexpected GPU use');
      steps[name] = { compiled: n, passes };
    }
    return steps;
  } finally {
    worker.destroy();
    ref.destroy();
  }
}

export async function verify({ gpu, workerGPU, webgpu, workerURL }) {
  const { width, height, family, cases } = await (await fetch(new URL('./cases.json', import.meta.url))).json();
  const options = {
    workerURL,
    defaultFont: family,
    fonts: { 'grid.ttf': await get('grid.ttf') },
    pictures: { 'tiles.png': await get('tiles.png') },
  };
  const r = await createRenderer(options);
  try {
    const expected = {};
    for (const { name } of cases) expected[name] = new Uint8Array(await get(name + '.rgba'));
    const stats = {};
    for (const mode of ['off', 'on']) {
      r.setGPU(mode);
      for (const { name, video, script, time } of cases) {
        const background = video ? Uint8Array.from({ length: width*height*4 }, (_, i) => i) : null;
        r.load(script);
        if (video) check(r.render(time, width, height).readsVideo, 'Missing video requirement for ' + name);
        const { data } = r.render(time, width, height, { background });
        check(same(data, expected[name]), mode + ' differs from native in ' + name);
      }
      stats[mode] = r.info;
    }
    const item = cases.find(c => c.name === 'gradient');
    if (gpu) check(r.info.passes > 0 && !r.info.fallbacks, 'No WebGL jobs completed');
    const gl = r.m.vmodGpu?.gl;
    if (gl) {
      check(r.info.gpuFeatures.join() === 'blur,be', 'WebGL feature report');
      const debug = gl.getExtension('WEBGL_debug_renderer_info');
      if (debug) stats.device = gl.getParameter(debug.UNMASKED_RENDERER_WEBGL);
      const ext = gl.getExtension('WEBGL_lose_context');
      if (ext) {
        ext.loseContext();
        const frame = r.load(item.script).render(item.time, width, height);
        check(same(frame.data, expected.gradient), 'Lost context changed the picture');
        check(r.info.gpu === 'CPU' && r.info.fallbacks === 1, 'Context loss was not reported');
        check(!r.info.gpuFeatures.length, 'Lost context reported active GPU features');
        stats.lost = r.info;
        r.setGPU('on');
        const fresh = r.render(item.time, width, height);
        check(same(fresh.data, expected.gradient), 'New context changed the picture');
        check(r.info.passes > 0 && !r.info.fallbacks, 'Device reset failed');
      }
      r.setGPU('auto');
      r.load(item.script).render(item.time, width, height);
      check(!r.info.passes && !r.info.fallbacks, 'Automatic CPU choice counted as a failure');
    }
    stats.bitmap = await checkBitmap();
    stats.layers = await checkLayers();
    stats.tiles = await checkTiles();
    // The presenter tries these packets when it starts, and goes without them if a pixel is wrong.
    check(stats.layers !== 'left out' && stats.tiles !== 'left out', 'The WebGL 2 presenter left out its packets');
    const { verifyOpaqueBatch } = await import('./opaque-batch.mjs');
    const batch = await createRenderer();
    try { stats.opaqueBatch = await verifyOpaqueBatch(batch); }
    finally { batch.destroy(); }
    if (webgpu) {
      const { gpuCanvas } = await import('./canvas-gpu.mjs');
      const { verifyAtlas } = await import('./opaque-batch.mjs');
      const atlas = await createRenderer();
      try { stats.atlas = await verifyAtlas(atlas, gpuCanvas); }
      finally { atlas.destroy(); }
      stats.webgpuLayers = await checkLayers(gpuCanvas);
      stats.webgpuStrokes = await checkStrokes(gpuCanvas);
      stats.webgpuTiles = await checkTiles(gpuCanvas);
    }
    stats.worker = await checkWorker(options, cases, expected, width, height, r);
    if (workerGPU) check(stats.worker.passes > 0 && !stats.worker.fallbacks, 'Worker could not use WebGL 2');
    if (!stats.worker.passes) check(stats.worker.gpu === 'CPU' && stats.worker.gpuError, 'Missing CPU fallback');
    stats.automatic = await checkAutomatic(options, item, r, webgpu);
    stats.pointSteps = await checkPoints(options, webgpu);
    if (webgpu) {
      stats.webgpu = await checkWorker(options, cases, expected, width, height, r, 'webgpu');
      const info = stats.webgpu;
      check(info.gpu === 'WebGPU' && info.passes && !info.fallbacks, 'WebGPU worker: ' + JSON.stringify(info));
      // Deliberately destroy an active device. The current job must
      // recompute from its unchanged input and report just one fallback.
      const { WebGPUCoverage } = await import('./webgpu.mjs');
      const { checkParticles } = await import('./web-particles.mjs');
      stats.particles = await checkParticles(options, r, WebGPUCoverage);
      if (!stats.worker.threaded) stats.frames = await (await import('./web-frames.mjs')).checkFrames(options);
      stats.grid = await checkGrids(options, r, WebGPUCoverage);
      stats.chain = await checkGridChain(r, cases.find(c => c.name === 'layer-chain'), WebGPUCoverage);
      stats.layerLost = await checkLayerLoss(r, cases.find(c => c.name === 'layer-dither'), WebGPUCoverage);
      stats.chainLost = await checkLayerLoss(r, cases.find(c => c.name === 'layer-chain'), WebGPUCoverage);
      const device = await WebGPUCoverage.create(r.m);
      r.selectGPU(2, () => device);
      stats.gaussianJobs = await checkGaussianJobs(device);
      stats.edgeJobs = await checkEdgeJobs(device);
      device.device.destroy();
      await device.device.lost;
      const frame = await r.load(item.script).render(item.time, width, height);
      check(same(frame.data, expected.gradient), 'WebGPU device loss changed the frame');
      check(r.info.gpu === 'CPU' && r.info.fallbacks === 1, 'Missing WebGPU device loss fallback');
      stats.webgpuLost = r.info;
      r.setGPU('off');
    }
    return stats;
  } finally { r.destroy(); }
}
