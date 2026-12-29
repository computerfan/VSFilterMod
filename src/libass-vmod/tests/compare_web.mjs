import JASSUB from './jassub.js';
import { createWorkerRenderer } from './web/worker.mjs';
import { present } from './web/player.mjs';

const header = [
  '[Script Info]', 'ScriptType: v4.00+', 'PlayResX: 1920', 'PlayResY: 1080', 'WrapStyle: 2',
  'ScaledBorderAndShadow: yes', 'YCbCr Matrix: None', '', '[V4+ Styles]',
  'Format: Name, Fontname, Fontsize, PrimaryColour, SecondaryColour, OutlineColour, BackColour, Bold, Italic, ' +
  'Underline, StrikeOut, ScaleX, ScaleY, Spacing, Angle, BorderStyle, Outline, Shadow, Alignment, MarginL, MarginR, MarginV, Encoding',
  'Style: Default,Arial,68,&H00FAFAFA,&H008AD2FF,&H0018232D,&H80303030,0,0,0,0,100,100,0,0,1,3,1,2,40,40,48,1',
  '', '[Events]', 'Format: Layer, Start, End, Style, Name, MarginL, MarginR, MarginV, Effect, Text',
].join('\n') + '\n';
const path = 'm 0 0 l 410 0 457 55 410 110 0 110 36 55';
const words = 'The last train leaves at midnight.';
export const scenes = {
  dialogue: [words],
  karaoke: ['{\\kf55}The {\\kf60}last {\\kf55}train {\\kf60}leaves {\\kf45}at {\\kf75}midnight.'],
  move: ['{\\an5\\move(560,240,1360,800,0,3500)}' + words],
  rotate: ['{\\an5\\pos(960,540)\\frz-25\\t(0,3500,\\frz25)}' + words],
  blur: ['{\\an5\\pos(960,540)\\bord6\\blur2\\t(0,3500,\\blur14)}' + words],
  vector: ['{\\an5\\move(340,400,1500,680)\\1c&H61CDFF&\\t(0,3500,\\frz34)\\p1}' + path],
  mixed: Array.from({ length: 12 }, (_, i) => {
    const y = 80 + 82*i, x = 170 + i%3*125;
    return '{\\an4\\fs50\\move(' + x + ',' + y + ',' + (x+380) + ',' + (y+10) + ')' +
      (i%3 === 0 ? '\\blur3' : i%3 === 1 ? '\\t(0,3500,\\frz-3)' : '\\1c&H71CDFF&') +
      '}Line ' + (i+1) + '   ' + words;
  }),
};

function canvas(width, height) {
  const c = document.createElement('canvas');
  c.width = width;
  c.height = height;
  c.style.cssText = 'display:block;width:' + width + 'px;height:' + height + 'px';
  document.body.append(c);
  return c;
}

function timings(worker) {
  const { port1, port2 } = new MessageChannel();
  return new Promise(resolve => {
    port1.onmessage = ({ data }) => { port1.close(); resolve(data); };
    worker.postMessage({ getTimings: true }, [port2]);
  });
}

function summary(samples) {
  const sorted = [...samples].sort((a,b) => a-b);
  return {
    mean: +(samples.reduce((a,b) => a+b,0) / samples.length).toFixed(3),
    p95: +sorted[Math.ceil(samples.length*0.95)-1].toFixed(3),
    over30: samples.filter(ms => ms > 1000/30).length,
    over60: samples.filter(ms => ms > 1000/60).length,
  };
}

// Canvas readback is deliberately outside timing. These engines use
// different font rasterizers and blend equations. Report both bounds
// and coverage, including differences inside the common visible area.
function compare(a, b, width, height) {
  const extents = [a,b].map(() => [width,height,0,0,0]);
  let either = 0, both = 0, delta = 0, different = 0;
  if (a.length !== width*height*4 || a.length !== b.length) throw Error('Frame size changed');
  for (let i=0; i<a.length; i+=4) {
    const av = a[i+3], bv = b[i+3];
    if (!(av || bv)) continue;
    const x = i/4 % width, y = Math.floor(i/4 / width);
    for (let j=0; j<2; ++j) {
      if (!(j ? bv : av)) continue;
      const rect = extents[j];
      rect[0] = Math.min(rect[0],x); rect[1] = Math.min(rect[1],y);
      rect[2] = Math.max(rect[2],x+1); rect[3] = Math.max(rect[3],y+1);
      ++rect[4];
    }
    ++either;
    if (av && bv) ++both;
    let d = Math.abs(av-bv);
    for (let k=0; k<3; ++k) d = Math.max(d,Math.abs(a[i+k]*av-b[i+k]*bv)/255);
    delta += d;
    if (d > 0) ++different;
  }
  if (!extents.every(e => e[4])) throw Error('Blank output: ' + JSON.stringify(extents));
  return { vmod: extents[0], jassub: extents[1], different, overlap: both/either, meanDelta: delta/either };
}

function dialogue(name, language) {
  if (language !== 'zh' || name === 'vector') return scenes[name];
  if (name === 'karaoke') return [
    '{\\kf55}最后{\\kf60}一班{\\kf55}列车{\\kf60}将在{\\kf45}午夜{\\kf75}准时出发。',
  ];
  return scenes[name].map(text => text.replace(/Line (\d+)   /, '第$1行   ')
    .replace(words, '最后一班列车将在午夜准时出发。'));
}

export async function measure({ width, name, rep, frames, gpu, profile, offscreen, accelerated,
                                family = 'Arial', language = 'en' }) {
  const height = width*9/16;
  const script = header.replace(',Arial,', () => ',' + family + ',') + dialogue(name, language).map((text,i) =>
    'Dialogue: ' + i + ',0:00:00.00,0:00:03.50,Default,,0,0,0,,' + text + '\n').join('');
  const bytes = await (await fetch('./face.ttf')).arrayBuffer();
  const cv = canvas(width,height), cj = canvas(width,height);
  // Two equally sized, non-overlapping canvases in the viewport.
  document.body.style.transform = 'scale(.5)';
  document.body.style.transformOrigin = '0 0';
  let vm, ja;
  const result = { name, rep, init: {}, first: {}, samples: { vmod: [], jassub: [] },
    present: [], gpuPasses: 0, checks: [], summary: {} };
  const order = i => ((rep+i)&1) ? ['jassub','vmod'] : ['vmod','jassub'];
  const now = () => performance.now();
  try {
    for (const engine of order(0)) {
      const start = now();
      if (engine === 'vmod') {
        vm = await createWorkerRenderer({ script, gpu, defaultFont: family, fonts: { 'face.ttf': bytes } });
        if (offscreen) await vm.setCanvas(cv.transferControlToOffscreen(), { accelerated });
      } else {
        ja = new JASSUB({ canvas: cj, subContent: script, defaultFont: family,
          queryFonts: false, fonts: [new Uint8Array(bytes)] });
        await ja.ready;
        await ja.resize(false,width,height);
      }
      result.init[engine] = now()-start;
    }
    await new Promise(resolve => requestAnimationFrame(() => requestAnimationFrame(resolve)));
    for (let i=-10; i<frames; ++i) {
      const ms = Math.round((i+10)*1000/30);
      for (const engine of order(i)) {
        const start = now();
        if (engine === 'vmod' && offscreen) {
          const frame = await vm.present(ms,width,height);
          if ('data' in frame) throw Error('Worker unexpectedly returned a pixel buffer');
          if (i>=0) result.gpuPasses += frame.activity.gpuPasses;
        } else if (engine === 'vmod') {
          const frame = await vm.renderRegion(ms,width,height);
          const t = now();
          present(cv,frame);
          if (i>=0) {
            result.present.push(now()-t);
            result.gpuPasses += frame.activity.gpuPasses;
          }
        } else {
          await ja.manualRender({ width, height, mediaTime: ms/1000, expectedDisplayTime: start });
        }
        const elapsed = now()-start;
        if (i === -10) result.first[engine] = elapsed;
        if (i>=0) result.samples[engine].push(elapsed);
      }
    }
    result.device = vm.info;
    result.presentation = vm.presentation;
    if (vm.info.warning || vm.info.fallbacks) throw Error(JSON.stringify(vm.info));
    for (const engine of order(0)) result.summary[engine] = summary(result.samples[engine]);
    if (profile) {
      result.profile = {};
      for (const [key, worker] of [['vmod',vm.worker],['jassub',ja._worker]]) {
        const rows = await timings(worker);
        if (rows.length !== frames+10) throw Error(key + ' rendered ' + rows.length + ' requests');
        result.profile[key] = rows.slice(10);
      }
    }
    const readback = accelerated ? new OffscreenCanvas(width,height) : document.createElement('canvas');
    readback.width = width;
    readback.height = height;
    const g = readback.getContext('2d', { willReadFrequently: true });
    const mirror = offscreen ? document.createElement('canvas') : cv;
    function capture(canvas) {
      g.globalCompositeOperation = 'copy';
      g.drawImage(canvas,0,0);
      return g.getImageData(0,0,width,height).data;
    }
    for (const ms of [350,1410,2520,350]) {
      const raw = await ja.renderer._drawCapture(ms/1000);
      if (raw.width !== width || raw.height !== height) throw Error('JASSUB changed resolution');
      present(mirror,await vm.renderRegion(ms,width,height));
      let other = capture(mirror), waitFrames = 0;
      if (offscreen) {
        await vm.present(ms,width,height);
        // A worker acknowledgement can precede the compositor's update.
        // Check against our own reference, independently of JASSUB.
        const reference = new Uint32Array(other.buffer);
        for (;;) {
          if (++waitFrames > 12) throw Error('Stale worker canvas in ' + name + ' at ' + ms);
          await new Promise(resolve => requestAnimationFrame(resolve));
          other = capture(cv);
          const view = new Uint32Array(other.buffer);
          let i = 0;
          while (i < view.length && view[i] === reference[i]) ++i;
          if (i === view.length) break;
        }
      }
      result.checks.push({ ms, waitFrames, ...compare(other,raw.data,width,height) });
    }
    return result;
  } finally {
    vm?.destroy();
    await ja?.destroy();
    cv.remove(); cj.remove();
  }
}
