// Serve beside the built Web modules, or pass their directory URL as base.
// Run verifyCoverage() on both single-thread and threaded builds.
const check = (ok, message) => { if (!ok) throw new Error(message); };

function script(w, h, edge) {
  const lines = [
    '[Script Info]', 'ScriptType: v4.00+', 'PlayResX: 1440', 'PlayResY: 810',
    'ScaledBorderAndShadow: yes', '[V4+ Styles]',
    'Style: Default,Arial,45,&H37112233,&H00FFFF00,&H57142FFE,&H80303030,0,0,0,0,100,100,0,0,1,0,0,7,0,0,0,1',
    '[Events]',
  ];
  // CPU runs separate independent edge and Gaussian jobs. Keep the large
  // one first so the rest of this frame can reuse both textures.
  for (let i = 0; i < 13; ++i) {
    const effect = i === 3 ? '\\be' + edge : i === 7 ? '\\blur2' : i === 10 ? '\\be3' : '';
    const x = i === 3 ? w : 67 + i, y = i === 3 ? h : 39 + i;
    lines.push('Dialogue: ' + i + ',0:00:00.00,0:00:03.00,Default,,0,0,0,,' +
      '{\\an7\\pos(' + (4 * i + 8) + ',' + (5 * i + 8) + ')\\p1\\1c&H' +
      (0xfa8011 - i * 0x11401).toString(16) + '&' + effect + '}m 0 0 l ' + x + ' 0 ' + (x - 3) + ' ' + y + ' 0 ' + (y - 5));
  }
  return lines.join('\n') + '\n';
}

function compare(actual, expected, passes, label) {
  check(actual.data.length && actual.data.length === expected.data.length &&
    actual.data.every((v, i) => v === expected.data[i]) &&
    ['left', 'right', 'top', 'bottom'].every(k => actual.bounds[k] === expected.bounds[k]),
    label + ' coverage mismatch');
  check(actual.activity.gpuPasses === passes, label + ' passes ' + actual.activity.gpuPasses);
}

// Consecutive layers can differ in ink and clipping while drawing the
// same mask. Different spans, subpixel origins, axes and dither must miss.
async function checkBlurPairs(worker, cpu) {
  const header = script(1,1,1).split('Dialogue:')[0];
  const shape = 'm 0 0 l 219 0 217 111 0 105';
  const line = (i, tags, path = shape) =>
    'Dialogue: '+i+',0:00:00.00,0:00:03.00,Default,,0,0,0,,{\\an7\\p1\\bord7\\shad0'+
    (i ? '\\1c&H335577&\\clip(0,0,540,270)' : '\\1c&H991133&')+
    tags+'}'+path+'\n';
  const a = '\\pos(271,187)\\blur8';
  for (const [b,passes,path] of [
    [a,2], ['\\pos(288,204)\\blur8',2],
    ['\\pos(271.5,187)\\blur8',4], [a+'\\blur8.1',4],
    [a,4,'m 0 0 l 219 0 211 111 0 105'], [a+'\\bord6.5',4],
    [a+'\\dither1',4], ['\\pos(271,187)\\xblur8',4],
  ]) {
    const text = header+line(0,a)+line(1,b,path);
    await worker.load(text);
    const ref = cpu.load(text).renderRegion(0,1440,810);
    compare(await worker.renderRegion(0,1440,810),ref,passes,'Blur pair '+b);
    check(!worker.info.fallbacks,'Blur pair fallback');
  }
  // A repeated leading pair must wait for its shared mask. The following
  // distinct small masks cross the batch boundary and retain every pass.
  const little = (i,layer) => line(layer,'\\pos(110,100)\\bord0\\blur'+(1+i%4),
    'm 0 0 l '+(13+i%17)+' 0 11 '+(7+i%11)+' 0 4');
  const many = header+little(0,0)+little(0,1)+Array.from({length:66},(_,i)=>little(i+1,i+2)).join('');
  await worker.load(many);
  compare(await worker.renderRegion(0,1440,810),cpu.load(many).renderRegion(0,1440,810),
    2*(1+66),'Gaussian batch');
  check(!worker.info.fallbacks,'Gaussian batch fallback');
  // Every 10 ms advances 1/8 pixel. Revisiting phases 1 and 2 after
  // a whole-pixel translation must return filtered bytes, including
  // the odd tail and the nonzero outline plane of alternate words.
  const shifted=header+[[153,56],[224,112],[353,141],[489,92]].map(([w,h],i)=>{
    const y=62+170*i;
    return 'Dialogue: '+i+',0:00:00.00,0:00:03.00,Default,,0,0,0,,'+
      '{\\an7\\fs1\\p1\\bord'+(i%2 ? 3 : 0)+'\\shad0\\blur'+(3+i)+
      '\\move(100,'+y+',137.5,'+y+',0,3000)}m 0 0 l '+w+' 0 '+(w-17)+' '+h+' 0 '+(h-5)+'\n';
  }).join('');
  await worker.load(shifted);
  cpu.load(shifted);
  const frames=[0,10,20,30,90,100,170,180,10,20,0,90];
  let revisits=0;
  for (const t of frames) {
    const out=await worker.renderRegion(t,1440,810);
    const ref=cpu.renderRegion(t,1440,810);
    check(out.data.length && out.data.length===ref.data.length &&
          out.data.every((v,i)=>v===ref.data[i]) &&
          ['left','right','top','bottom'].every(k=>out.bounds[k]===ref.bounds[k]),
          'Gaussian phase mismatch at '+t);
    if (t===90 || t===100 || t===170 || t===180)
      revisits+=Number(out.activity.gpuPasses<8);
    check(!worker.info.fallbacks,'Gaussian phase fallback');
  }
  check(revisits>0,'No Gaussian phase was reused');
  const animated = '\\move(-22,178,350,22)\\blur12\\t(0,3000,\\blur28)';
  const text = header+line(0,animated)+line(1,animated);
  await worker.load(text);
  cpu.load(text);
  for (const t of [2311,13,775,0,2311,0]) {
    const out = await worker.renderRegion(t,1440,810);
    compare(out,cpu.renderRegion(t,1440,810),2,'Blur seek '+t);
  }
}

export async function verifyCoverage({ base = import.meta.url, webgpu = false } = {}) {
  const { createRenderer } = await import(new URL('libass-vmod.mjs', base));
  const { createWorkerRenderer } = await import(new URL('worker.mjs', base));
  const direct = await createRenderer({ gpu: 'on' });
  let worker, cpu;
  try {
    cpu = await createRenderer();
    worker = await createWorkerRenderer({ wholeFrames: false });
    const gl = direct.m.vmodGpu?.gl;
    check(gl, 'WebGL 2 required');
    const calls = { texImage2D: 0, checkFramebufferStatus: 0 };
    for (const key of Object.keys(calls)) {
      const fn = gl[key].bind(gl);
      gl[key] = (...args) => { calls[key]++; return fn(...args); };
    }
    for (const [w, h] of [[335, 182], [287, 139], [330, 179]]) {
      const text = script(w, h, 6.5);
      const ref = cpu.load(text).renderRegion(0, 1440, 810);
      compare(direct.load(text).renderRegion(0, 1440, 810), ref, 13, 'WebGL');
      check(calls.texImage2D === 2 && calls.checkFramebufferStatus === 2, 'Reallocated reusable planes');
    }
    // Check the actual pool after an animation switches aspect ratio
    // and after it leaves a large effect for a small one.
    const pool = direct.m.vmodGpu;
    for (const [w, h] of [[1920, 1080], [800, 1440], [640, 180], [219, 177]]) {
      pool.reserve(w, h);
      check(pool.width >= w && pool.height >= h, 'Short WebGL backing plane');
      check((pool.width * pool.height - w * h) * 8 <= 1024 * 1024, 'Excess WebGL storage');
    }
    for (const mode of ['on', 'off', ...(webgpu ? ['webgpu'] : []), 'auto']) {
      await worker.setGPU(mode);
      const text = mode === 'auto' ? script(1347, 744, 120.5) : script(341, 187, 6.5);
      await worker.load(text);
      const ref = cpu.load(text).renderRegion(0, 1440, 810);
      const out = await worker.renderRegion(0, 1440, 810);
      compare(out, ref, mode === 'off' ? 0 : mode === 'auto' ? 122 : 13, mode);
      if (mode === 'webgpu') await checkBlurPairs(worker,cpu);
      if (mode === 'webgpu') check(worker.info.gpu === 'WebGPU', 'Expected JSPI WebGPU');
      check(!worker.info.fallbacks, 'Unexpected device fallback');
    }
    if (worker.info.helpers >= 3) {
      // A short chain can share the worker pool with other CPU words
      // without a device round trip. The following forced dispatch must
      // still execute, including the two fractional edge passes.
      const text = script(1260,690,60.5);
      const ref = cpu.load(text).renderRegion(0,1440,810);
      for (const [mode,passes] of [['auto',0],['off',0],['on',67]]) {
        await worker.setGPU(mode);
        await worker.load(text);
        compare(await worker.renderRegion(0,1440,810),ref,passes,'Tiled '+mode);
        check(!worker.info.fallbacks,'Unexpected short-chain fallback');
      }
    }
    return { ...calls, helpers: worker.info.helpers };
  } finally {
    worker?.destroy();
    cpu?.destroy();
    direct.destroy();
  }
}
