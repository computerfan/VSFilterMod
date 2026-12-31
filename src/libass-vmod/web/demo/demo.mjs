import { createRenderer, VmodError } from '../libass-vmod.mjs';
import { createWorkerRenderer } from '../worker.mjs';
import { present } from '../player.mjs';
import { fontRequests, indexFonts, addLocalFonts } from './local-fonts.mjs';

const $ = id => document.getElementById(id);
const option = name => document.querySelector('input[name="' + name + '"]:checked').value;
const canvas = $('screen'), art = $('art'), video = $('video'), seek = $('seek'), source = $('source');
const pad = n => String(n).padStart(2, '0');
const clock = ms => pad(Math.floor(ms / 60000)) + ':' + pad(Math.floor(ms / 1000) % 60) + '.' + pad(Math.floor(ms / 10) % 100);
let renderer, sample, assets, parallelURL, detach, media, loop, playing = false, loading = false;
let background, worker = false, generation = 0, drawing = false, pending = false;
const hasStill = new WeakSet();
let track, videoName = '', time = 2400, duration = 8000;
let frameCount = 0, sampleStart = 0, playSession = 0;
let fonts = new Map(), pictures = new Map();
const systemButton = $('systemFonts');
const canQueryFonts = window.isSecureContext && typeof window.queryLocalFonts === 'function';
const workerGL = typeof OffscreenCanvas === 'function';
let lookup, local;

function busy(value) {
  loading = value;
  for (const id of ['play', 'open', 'export', 'reset', 'seek']) $(id).disabled = value || !renderer;
  systemButton.disabled = value || !renderer || !canQueryFonts;
  for (const input of document.querySelectorAll('input[type=radio]')) input.disabled = value;
  source.readOnly = value;
  $('apply').disabled = value || source.disabled;
}
async function createPreview(options) {
  // Wasm and WebGPU can run in a Worker without OffscreenCanvas.
  // WorkerRenderer can capture video on the main thread in that case.
  if (typeof Worker === 'function' && (workerGL || options.gpu !== 'on')) {
    for (const workerURL of parallelURL ? [parallelURL, assets.workerURL] : [assets.workerURL]) {
      try {
        const next = await createWorkerRenderer({ ...options, ...assets, workerURL });
        if (workerGL || options.gpu !== 'webgpu' || next.info.gpu !== 'CPU')
          return { renderer: next, worker: true };
        // An explicit GPU request can still use WebGL on the main thread.
        next.destroy();
        break;
      } catch (e) {
        // An unavailable pool can still use the ordinary worker. Report
        // invalid scripts and attachments once, without retrying them.
        if (e instanceof VmodError || e instanceof RangeError) throw e;
        parallelURL = null;
      }
    }
  }
  const moduleOptions = { wasmBinary: assets.wasmBinary };
  const gpu = options.gpu === 'webgpu' ? 'on' : options.gpu;
  return { renderer: await createRenderer({ ...options, gpu, moduleOptions }), worker: false };
}
async function changeGPU() {
  const gpu = option('gpu');
  const explicit = gpu === 'on' || gpu === 'webgpu';
  if (workerGL || typeof Worker !== 'function' || (worker && !explicit) || (!worker && gpu === 'on'))
    return renderer.setGPU(gpu === 'webgpu' && !worker ? 'on' : gpu);

  // Only a device switch across threads needs a new stream. Keep the
  // current clock and the applied script, including any cached local faces.
  const next = await createPreview({
    gpu, script: track.data, fonts: Object.fromEntries(fonts), pictures: Object.fromEntries(pictures),
  });
  try {
    for (const [face, bytes] of local?.loaded ?? [])
      await next.renderer.addFont(face.postscriptName || face.fullName, bytes);
  } catch (error) {
    next.renderer.destroy();
    throw error;
  }
  renderer.destroy();
  ({ renderer, worker } = next);
}
function durationMs() {
  const end = renderer.info.track?.endMs || 0;
  return end > 0 ? end : 8000;
}
function notice(text = '') {
  $('notice').textContent = text;
  $('notice').hidden = !text;
}
function names(items) {
  const list = [...new Set(items)];
  return list.slice(0, 3).join('、').slice(0, 100) + (list.length > 3 ? ' 等' : '');
}
function fontStatus(message, problem = false) {
  $('fontStatus').textContent = message;
  $('fontStatus').classList.toggle('problem', problem);
}
function describeFonts() {
  systemButton.setAttribute('aria-pressed', String(!!lookup));
  systemButton.textContent = lookup ? '停用系统字体' : '使用系统字体';
  if (!canQueryFonts) return fontStatus(window.isSecureContext
    ? '当前浏览器不支持读取系统字体。可拖入 TTF、OTF 或 TTC 文件。'
    : '读取系统字体需要 HTTPS 或本机网页。也可拖入字体文件。');
  if (!lookup) return fontStatus('授权后自动匹配，也可手动拖入字体。');
  if (typeof track.data !== 'string') return fontStatus('旧编码字幕请手动添加字体，或先转为 UTF-8。', true);
  const issues = [];
  if (local.missing.size) issues.push('系统未找到 ' + names(local.missing) + '。');
  if (local.failed.size) issues.push('未能加载 ' + names(local.failed) + '。');
  if (issues.length) return fontStatus(issues.join('') + '可手动补充字体文件。', true);
  fontStatus(local.loaded.size ? '已按字幕匹配系统字体。' : '已启用，当前没有需要加载的字体。');
}
function fail(error) {
  pause();
  if (error.code === -4) {
    canvas.getContext('2d').clearRect(0, 0, canvas.width, canvas.height);
    $('bytes').textContent = $('bytes').title = '0 B';
    const requested = names((track.requests ??= fontRequests(track.data)).map(r => r.name));
    notice('缺少可用字体。' + (requested && '字幕使用 ' + requested + '。') + '可拖入 TTF、OTF 或 TTC 文件。');
    if (canQueryFonts && !lookup) {
      const button = document.createElement('button');
      button.textContent = '使用系统字体';
      button.onclick = () => systemButton.click();
      $('notice').append(button);
    }
    return;
  }
  notice(error.code === -2 ? '字幕解析失败。请检查文件格式和样式。'
    : error.code === -5 ? '字体或 PNG 无效，或超出资源限制。'
    : error.message || String(error));
}
function timeline() {
  $('clock').textContent = clock(time);
  seek.max = duration;
  seek.value = time;
  $('length').textContent = clock(duration);
}
function report(frame, ms) {
  time = Math.max(0, Math.min(duration, ms));
  timeline();
  if (playing) {
    const now = performance.now();
    ++frameCount;
    if (now - sampleStart >= 500) {
      $('fps').textContent = (frameCount * 1000 / (now - sampleStart)).toFixed(1) + ' fps';
      sampleStart = now;
      frameCount = 0;
    }
  }
  const info = renderer.info;
  $('engine').textContent = info.gpu;
  const { gpuPasses, compiledSteps, interpretedSteps } = frame.activity;
  $('framePasses').textContent = gpuPasses + ' 次';
  const steps = [
    compiledSteps && 'Wasm 编译 ' + compiledSteps + ' 步',
    interpretedSteps && '解释器 ' + interpretedSteps + ' 步',
  ].filter(Boolean).join(' / ');
  $('pointSteps').textContent = steps ? 'CPU · ' + steps : '—';
  $('thread').textContent = worker ? 'Worker' : '主线程';
  if (info.threaded) $('thread').dataset.helpers = info.helpers;
  else delete $('thread').dataset.helpers;
  $('thread').title = info.threaded ? '渲染 Worker 另有 ' + info.helpers + ' 个辅助线程' : '';
  const bytes = frame.data?.byteLength ?? 0; // (a picture that has stayed on the GPU has none)
  $('bytes').textContent = bytes >= 1048576 ? (bytes / 1048576).toFixed(2) + ' MiB'
    : bytes >= 1024 ? (bytes / 1024).toFixed(1) + ' KiB' : bytes + ' B';
  $('bytes').title = bytes + ' B';
  const { eventCount, playResX, playResY } = info.track;
  $('summary').textContent = eventCount + ' 条 · ' + playResX + ' × ' + playResY;
  $('passes').textContent = info.passes;
  $('fallbacks').textContent = info.fallbacks;
  $('size').textContent = frame.width + ' × ' + frame.height;
  const gpu = option('gpu');
  const mainGL = !workerGL && (gpu === 'on' || gpu === 'webgpu');
  const workerCPU = !workerGL && worker && gpu === 'auto' && info.gpu === 'CPU';
  const message = [
    !worker && !mainGL && '后台线程不可用，已切换到主线程。',
    workerCPU && '正在后台使用 CPU。选择 WebGL 2 可在主线程尝试 GPU 加速。',
    gpu === 'webgpu' && info.gpu !== 'WebGPU' && 'WebGPU 不可用，已使用 ' + info.gpu + '。',
    !workerCPU && info.gpuError && gpu !== 'webgpu' && info.gpu === 'CPU' && 'GPU 不可用，已使用 CPU。',
    info.gpuError && info.gpu === 'WebGPU' && !info.gpuFeatures.includes('grid') && '公式计算已切换到 CPU。',
    !workerCPU && info.gpuError,
    frame.readsVideo && option('output') !== 'video' && '此帧需要读取视频，请选择视频合成。',
    info.warning,
  ].filter(Boolean).join(' ');
  $('warning').textContent = message;
  $('warning').hidden = !message;
}
// Draw the latest requested still. A seek, edit or switch of output mode
// invalidates in-flight work before it can overwrite the visible canvas.
async function paint() {
  if (!renderer || media || loading) return;
  if (drawing) { pending = true; return; }
  drawing = true;
  const epoch = generation, ms = time;
  const { naturalWidth: w, naturalHeight: h } = art;
  try {
    const target = renderer, composite = option('output') === 'video';
    if (composite && !hasStill.has(target)) {
      await target.setBackground(background, w, h);
      hasStill.add(target);
      if (epoch !== generation) return;
    }
    const frame = composite
      ? await target.render(ms, w, h, { background: 'cached' })
      : await target.renderRegion(ms, w, h);
    if (epoch === generation) {
      present(canvas, frame);
      report(frame, ms);
    }
  } catch (e) { if (epoch === generation) fail(e); }
  finally {
    drawing = false;
    if (pending) { pending = false; paint(); }
  }
}
function disconnect() {
  ++generation;
  pending = false;
  detach?.();
  detach = undefined;
}
function connect() {
  disconnect();
  if (media) {
    detach = renderer.attach(video, canvas, {
      onVideo: option('output') === 'video', region: true,
      onFrame: report, onError: fail,
    });
  } else paint();
}
function setPlaying(value) {
  playing = value;
  if (value) {
    frameCount = 0;
    sampleStart = performance.now();
    $('fps').textContent = '—';
  }
  $('play').classList.toggle('playing', value);
  $('play').setAttribute('aria-label', value ? '暂停' : '播放');
}
function pause() {
  ++playSession;
  setPlaying(false);
  if (loop != null) cancelAnimationFrame(loop);
  loop = null;
  if (!video.paused) video.pause();
}
function toggle() {
  if (loading || !renderer) return;
  if (playing) return pause();
  notice();
  if (time >= duration - 1) jump(0);
  if (media) {
    video.play().catch(fail);
    return;
  }
  setPlaying(true);
  // Without a media clock this is a frame preview. A stateful effect has
  // to simulate every skipped step. Never let outstanding work accumulate
  // more simulation debt or advance the visible clock before presentation.
  const period = 1000 / 30, session = ++playSession;
  let due = performance.now() + period, fraction = 0;
  const active = () => playing && session === playSession;
  const tick = now => {
    if (!active()) return;
    if (!drawing && !loading && now + 0.5 >= due) {
      if (time >= duration) return pause();
      const step = Math.round(period + fraction);
      fraction += period - step;
      time = Math.min(duration, time + step);
      due = now - due >= period ? now + period : due + period;
      const rendered = paint();
      if (worker) {
        // The Worker may finish just after a display tick. Start the next
        // due job immediately instead of waiting another refresh interval.
        // Keep one job in flight, and stop on pause, replacement or hiding.
        loop = null;
        rendered.then(() => {
          if (!active()) return;
          const end = performance.now();
          if (!document.hidden && end >= due) tick(end);
          else loop = requestAnimationFrame(tick);
        });
        return;
      }
    }
    if (active()) loop = requestAnimationFrame(tick);
  };
  loop = requestAnimationFrame(tick);
}
function jump(ms) {
  ++generation;
  if (!playing) $('fps').textContent = '—';
  notice();
  time = Math.max(0, Math.min(ms, duration));
  timeline();
  if (media) video.currentTime = time / 1000;
  else paint();
}
function resources(keepEditor) {
  const list = $('tracks');
  list.replaceChildren();
  const add = (kind, name) => {
    const row = document.createElement('div');
    const label = document.createElement('small');
    const value = document.createElement('span');
    label.textContent = kind;
    value.textContent = value.title = name;
    row.append(label, value);
    list.append(row);
  };
  add('字幕', track.name);
  add('画面', videoName || '暮色 · 内置背景');
  for (const name of fonts.keys()) add('字体', name);
  if (local) for (const face of local.loaded.keys()) add('系统', face.fullName || face.postscriptName);
  for (const name of pictures.keys()) add('图片', name);
  describeFonts();
  if (keepEditor) return;
  $('filename').textContent = track.name;
  source.disabled = typeof track.data !== 'string';
  source.value = source.disabled ? '当前文件使用旧编码，已按原始字节载入。转换为 UTF-8 后可编辑。' : track.data;
  $('apply').disabled = source.disabled;
}
function decode(buffer) {
  const u = new Uint8Array(buffer);
  const encoding = u[0] === 0xff && u[1] === 0xfe ? 'utf-16le'
    : u[0] === 0xfe && u[1] === 0xff ? 'utf-16be' : 'utf-8';
  try { return new TextDecoder(encoding, { fatal: true }).decode(u); }
  catch { return u; }
}
function clearVideo() {
  disconnect();
  if (media) {
    video.removeAttribute('src');
    video.load();
    URL.revokeObjectURL(media);
    media = null;
  }
  videoName = '';
  video.hidden = true;
  art.hidden = false;
}
function showVideo(file) {
  clearVideo();
  videoName = file.name;
  media = URL.createObjectURL(file);
  video.hidden = false;
  art.hidden = true;
  video.src = media;
}
async function load(files, { reset = false, toggleFonts = false, edit = false } = {}) {
  if (loading) return;
  busy(true);
  pause();
  disconnect();
  notice('正在读取本地资源…');
  let next;
  try {
    let nextLookup = lookup;
    if (toggleFonts) {
      if (lookup) nextLookup = null;
      else {
        // Request permission directly in the click handler, before any I/O.
        notice('正在请求系统字体访问权限…');
        try {
          const faces = await window.queryLocalFonts();
          if (!faces.length) {
            fontStatus('浏览器未返回字体。请检查网站权限，或手动拖入字体文件。', true);
            notice();
            return;
          }
          nextLookup = indexFonts(faces);
        } catch (error) {
          const reason = error.name === 'NotAllowedError' ? '未获得系统字体权限。'
            : error.name === 'SecurityError' ? '网页权限限制了系统字体访问，请尝试 HTTPS 或本机网页。'
            : '未能读取系统字体列表。';
          fontStatus(reason + '可拖入 TTF、OTF 或 TTC 文件。', true);
          notice();
          return;
        }
      }
    }
    let subtitle = reset ? { name: 'sample.ass', data: sample } : track;
    const nextFonts = new Map(reset ? [] : fonts);
    const nextPictures = new Map(reset ? [] : pictures);
    let newVideo;
    for (const file of files) {
      if (/\.(ass|ssa|srt)$/i.test(file.name)) subtitle = { name: file.name, data: decode(await file.arrayBuffer()) };
      else if (/\.(ttf|otf|ttc)$/i.test(file.name)) nextFonts.set(file.name, await file.arrayBuffer());
      else if (/\.png$/i.test(file.name)) nextPictures.set(file.name, await file.arrayBuffer());
      else if (file.type.startsWith('video/')) newVideo = file;
      else throw new Error('无法识别文件 ' + file.name);
    }
    const replacing = subtitle !== track;
    if (!replacing && !toggleFonts && !source.disabled && source.value !== track.data.replace(/\r\n?/g, '\n'))
      subtitle = { name: track.name, data: source.value };
    if (edit && !source.value.trim()) throw new Error('字幕为空，请先输入内容。');
    next = await createPreview({
      script: subtitle.data, fonts: Object.fromEntries(nextFonts),
      pictures: Object.fromEntries(nextPictures), gpu: option('gpu'),
    });
    let nextLocal;
    if (nextLookup) {
      notice('正在匹配系统字体…');
      subtitle.requests ??= fontRequests(subtitle.data);
      nextLocal = await addLocalFonts(next.renderer, subtitle.requests, nextLookup, local?.loaded);
    }
    renderer?.destroy();
    ({ renderer, worker } = next);
    next = null;
    if (reset) clearVideo();
    if (newVideo) showVideo(newVideo);
    if (reset) time = 2400;
    else if (replacing && !media) time = 0;
    track = subtitle;
    $('fps').textContent = '—';
    fonts = nextFonts;
    pictures = nextPictures;
    lookup = nextLookup;
    local = nextLocal;
    if (!media) duration = durationMs();
    if (edit && !media && time >= duration) time = 0;
    resources(!replacing);
    timeline();
    notice();
  } catch (e) {
    next?.renderer.destroy();
    fail(e);
  } finally {
    busy(false);
    if (renderer) connect();
  }
}

$('open').onclick = () => $('files').click();
$('files').onchange = e => {
  if (e.target.files.length) load(Array.from(e.target.files));
  e.target.value = '';
};
$('reset').onclick = () => load([], { reset: true });
systemButton.onclick = () => load([], { toggleFonts: true });
async function change(update) {
  if (!renderer || loading) return;
  busy(true);
  disconnect();
  try {
    await update?.();
    notice();
  } catch (e) { fail(e); }
  finally {
    busy(false);
    connect();
  }
}
$('apply').onclick = () => lookup ? load([], { edit: true }) : change(async () => {
  const text = source.value;
  if (!text.trim()) throw new Error('字幕为空，请先输入内容。');
  await renderer.load(text);
  track.data = text;
  track.requests = undefined;
  if (!media) {
    duration = durationMs();
    if (time >= duration) time = 0;
  }
});
$('export').onclick = () => {
  const url = URL.createObjectURL(new Blob([source.disabled ? track.data : source.value]));
  const a = document.createElement('a');
  a.href = url;
  a.download = track.name;
  a.click();
  setTimeout(() => URL.revokeObjectURL(url), 1000);
};
$('play').onclick = canvas.onclick = toggle;
$('full').onclick = async () => {
  try {
    if (document.fullscreenElement) await document.exitFullscreen();
    else await document.querySelector('.player').requestFullscreen();
  } catch (e) { fail(e); }
};
seek.oninput = () => jump(+seek.value);
document.querySelectorAll('input[type=radio]').forEach(input => {
  input.onchange = () => change(input.name === 'gpu' ? changeGPU : null);
});
video.onloadedmetadata = () => {
  if (Number.isFinite(video.duration)) duration = Math.max(1, Math.ceil(video.duration*1000));
  timeline();
};
video.onplay = () => setPlaying(true);
video.onpause = () => setPlaying(false);
video.onerror = () => {
  if (!media) return;
  clearVideo();
  duration = durationMs();
  resources();
  connect();
  fail(new Error('浏览器无法解码此视频。请尝试其他格式。'));
};
document.onkeydown = e => {
  if (e.target === source) {
    if (e.key === 'Enter' && (e.ctrlKey || e.metaKey)) $('apply').click();
  } else if (e.code === 'Space' && e.target === document.body) {
    e.preventDefault();
    toggle();
  }
};
document.ondragover = e => {
  e.preventDefault();
  document.body.classList.add('drag');
};
document.ondragleave = e => { if (!e.relatedTarget) document.body.classList.remove('drag'); };
document.ondrop = e => {
  e.preventDefault();
  document.body.classList.remove('drag');
  if (e.dataTransfer.files.length) load(Array.from(e.dataTransfer.files));
};
window.addEventListener('pagehide', e => {
  pause();
  if (!e.persisted) { clearVideo(); renderer?.destroy(); }
});

// The offline build supplies in-memory URLs and the bundled example.
export async function start({ example, workerURL, workerType, wasmBinary, parallelWorkerURL } = {}) {
  assets = { workerURL, workerType, wasmBinary };
  parallelURL = parallelWorkerURL;
  try {
    if (example == null) {
      const response = await fetch('./sample.ass');
      if (!response.ok) throw new Error('无法读取示例字幕');
      example = await response.text();
    }
    sample = example;
    await art.decode();
    const still = document.createElement('canvas');
    still.width = art.naturalWidth;
    still.height = art.naturalHeight;
    const context = still.getContext('2d');
    context.drawImage(art, 0, 0);
    background = context.getImageData(0, 0, still.width, still.height).data;
    await load([], { reset: true });
  } catch (e) { fail(e); }
}
