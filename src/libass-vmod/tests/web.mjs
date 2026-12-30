// node web.mjs <CMake Wasm build directory> [interop fixture directory]
import assert from 'node:assert/strict';
import { readFileSync } from 'node:fs';
import { resolve } from 'node:path';
import { pathToFileURL } from 'node:url';

const [build, directory] = process.argv.slice(2);
const { createRenderer, VmodError } = await import(pathToFileURL(resolve(build, 'libass-vmod.mjs')));
const header = '[Script Info]\nScriptType: v4.00+\nPlayResX: 320\nPlayResY: 180\n' +
  '[V4+ Styles]\nStyle: Default,Arial,60,&H00FFFFFF,&H00FFFFFF,&H0,&H0,0,0,0,0,100,100,0,0,1,0,0,5,0,0,0,1\n[Events]\n';
const line = String.raw`{\an7\move(16,42,116,42,0,1000)\p1\blur3\1c&H0091F7&}m 0 0 l 105 0 90 60 0 60`;
const packet = '0,0,Default,,0,0,0,,' + line;
const script = header + 'Dialogue: 0,0:00:01.00,0:00:02.00,Default,,0,0,0,,' + line + '\n';
// Use an unaligned slice and an intentionally missing URL. Some Emscripten
// versions ignore wasmBinary unless it is explicitly enabled at link time.
const binary = readFileSync(resolve(build, 'ass-vmod.wasm'));
const padded = new Uint8Array(binary.length + 2);
padded.set(binary, 1);
const options = {
  wasmBinary: new DataView(padded.buffer, 1, binary.length),
  locateFile: () => resolve(build, 'must-not-be-read.wasm')
};
const a = await createRenderer({ moduleOptions: options, script });
const b = await createRenderer({ moduleOptions: options, script: header });
const frame = (r, t) => r.render(t, 320, 180, { copy: true });
const code = value => e => e instanceof VmodError && e.code === value;
try {
  const meta = { playResX: 320, playResY: 180, endMs: 2000, eventCount: 1 };
  assert.deepEqual(a.info.track, meta);
  assert.deepEqual(b.info.track, { ...meta, endMs: 0, eventCount: 0 });
  const expected = frame(a, 1200);
  assert.equal(a.renderRegion(2500, 320, 180).data.length, 0);
  assert.throws(() => a.renderRegion(0, -10, 180), RangeError);
  const packed = a.renderRegion(1200, 320, 180, { copy: true });
  assert.deepEqual(packed.bounds, expected.bounds);
  assert.ok(packed.data.byteLength < expected.data.byteLength);
  assert.ok(expected.bounds.right > 110);
  assert.ok(!frame(a, 2000).data.some(Boolean));
  assert.ok(!frame(b, 1200).data.some(Boolean));
  b.push(packet, 1000, 2000);
  assert.deepEqual(frame(b, 1200), expected);
  assert.ok(frame(b, 1800).bounds.left > expected.bounds.left);
  assert.deepEqual(frame(b, 1200), expected);
  assert.throws(() => b.push('bad', 1000, 1500), code(-2));
  assert.throws(() => b.push(packet, -1, -2), code(-1));
  assert.throws(() => b.load('invalid'), code(-2));
  assert.deepEqual(b.info.track, meta);
  assert.deepEqual(frame(b, 1200), expected);
  b.discard(1999);
  assert.deepEqual(frame(b, 1200), expected);
  b.discard(2000);
  assert.ok(!frame(b, 1200).data.some(Boolean));
  b.push(packet, 1000, 2000).push(packet, 100, 210);
  assert.deepEqual(b.info.track, { ...meta, eventCount: 2 });
  b.discard(210);
  assert.deepEqual(b.info.track, meta);
  b.discard();
  assert.equal(b.info.track.endMs, 0);
  assert.ok(!frame(b, 1200).data.some(Boolean));
  assert.throws(() => a.addFont('bad', Uint8Array.of(1)), code(-5));
  assert.throws(() => a.addPNG('bad', Uint8Array.of(1)), code(-5));
  assert.throws(() => a.setGPU('bogus'), TypeError);
  assert.throws(() => a.render(NaN, 320, 180), RangeError);
  assert.throws(() => a.render(1200, 320, 180, { background: new Uint8Array(1) }), RangeError);
  const cached = (w, h) => a.render(1200, w, h, { background: 'cached' });
  for (const [w, h] of [[317, 179], [320, 180], [180, 320]]) {
    const raw = new Uint8Array(w*h*4 + 6).subarray(3, -3);
    for (let i = 0; i < raw.length; ++i) raw[i] = i*37 + (i >>> 8);
    const ref = a.render(1200, w, h, { background: raw, copy: true });
    a.setBackground(raw, w, h);
    raw.fill(0);
    assert.deepEqual(cached(w, h), ref);
    cached(w, h).data.fill(17);
    assert.throws(() => cached(h, w), RangeError);
    assert.throws(() => a.setBackground(raw, w-1, h), RangeError);
    assert.deepEqual(cached(w, h), ref);
    const borrowed = cached(w, h).data;
    a.setBackground(borrowed, w, h);
    const again = a.render(1200, w, h, { background: ref.data, copy: true, premultiplied: true });
    assert.deepEqual(cached(w, h), again);
  }
  a.setBackground(null);
  assert.throws(() => cached(180, 320), /No cached background/);
  // Reuse a borrowed overlay as video input. Force growth exactly when
  // allocating the larger destination so the old view can be detached.
  const panel = '{\\an7\\pos(0,0)\\p1\\1c&H446688&}m 0 0 l 320 0 320 180 0 180';
  a.load(script.replace(line, panel));
  const input = a.renderRegion(1200, 640, 360).data;
  assert.equal(input.length, 640*360*4);
  const saved = input.slice(), malloc = a.m._malloc;
  let grew = false;
  try {
    a.m._malloc = n => {
      const size = a.m.HEAPU8.byteLength;
      const block = malloc(size);
      grew = !!block && a.m.HEAPU8.byteLength > size;
      a.m._free(block);
      return malloc(n);
    };
    const back = a.render(0, 640, 360, { background: input, copy: true });
    assert.ok(grew);
    assert.deepEqual(back, a.render(0, 640, 360, { background: saved }));
  } finally {
    a.m._malloc = malloc;
    a.load(script);
  }
  assert.throws(() => a.render(1200, 1.2, 180), RangeError);
  assert.throws(() => a.setVideo(Infinity, 0), code(-1));
  a.setGPU('on');
  assert.equal(a.info.gpu, 'CPU');
  assert.match(a.info.gpuError, /WebGL/);
  assert.deepEqual(frame(a, 1200), expected);
  a.setGPU('off').setVideo(24);
  assert.equal(a.info.gpuError, '');
  a.load(Buffer.from('\ufeff' + script, 'utf16le'));
  assert.deepEqual(a.info.track, meta);
  assert.deepEqual(frame(a, 1200), expected);
  // Reload the reference in a separate Wasm instance for each frame. Force
  // changes in both directions through partially transparent overlaps.
  const lyric = String.raw`{\an7\pos(8,52)\kf95\bord3\shad2\1a&H40&\3a&H51&\1c&H81CCFF&\2c&H990011&\p1}m 0 0 l 255 0 238 49 0 41`;
  const frontShape = String.raw`{\an7\pos(54,38)\1a&H80&\1c&H11CC22&\bord1\shad3\p1}m 0 0 l 107 0 90 70 0 70`;
  for (const effect of ['', '\\iclip(132,41,144,103)', '\\xshad1.375', '\\t(0,900,\\frz-12)']) {
    const track = [lyric.replace('\\p1', effect+'\\p1'), frontShape, frontShape.replace('54,38', '123,62')]
      .reduce((s, text, i) => s+'Dialogue: '+i+',0:00:01.00,0:00:02.00,Default,,0,0,0,,'+text+'\n', header);
    a.load(track);
    let first, changed = false;
    for (const ms of [1011, 1033, 1210, 1217, 1588, 1511, 1600, 1600, 1999, 1011]) {
      const opt = { premultiplied: (ms&1) === 0 };
      const live = a.renderRegion(ms,320,180,opt);
      const cold = b.load(track).renderRegion(ms,320,180,opt);
      assert.deepEqual(live, cold, 'overlapping karaoke at '+ms+' '+effect);
      if (!opt.premultiplied) {
        first ??= Buffer.from(live.data);
        changed ||= !first.equals(Buffer.from(live.data));
      }
      live.data.fill(ms&255);
    }
    assert.ok(changed, 'the split must be visible');
  }
  console.log('Overlapping karaoke, reverse seeks and mask replacement passed');
  // Move by 1/8 px horizontally and 1/64 px vertically per ms. Sweep the
  // subpixel positions, then revisit them in reverse at a new translation.
  const sweep = String.raw`{\an7\move(7,21,135,37,0,1024)\bord3\shad2\1a&H40&\p1}m 0 0 l 171 0 138 67 23 71`;
  const phases = Array.from({ length: 64 }, (_, i) => i);
  for (const effect of ['', '\\blur2\\xshad2.25', '\\be2\\iclip(112,40,119,86)', '\\t(0,900,\\bord6)']) {
    const track = script.replace(line, sweep.replace('\\p1', effect+'\\p1'));
    a.load(track);
    const masks = new Set();
    for (const i of [...phases, ...phases.map(n => 191-n), 46, 832, 127, 0, 21]) {
      const w = i === 832 ? 480 : 320, h = i === 832 ? 270 : 180;
      const opt = { premultiplied: i < 64 || i > 127 };
      const live = a.renderRegion(1000+i, w, h, opt);
      const cold = b.load(track).renderRegion(1000+i, w, h, opt);
      assert.deepEqual(live, cold, 'subpixel movement at '+i+' '+effect);
      if (i < 64) masks.add(Buffer.from(live.data).toString('base64'));
      live.data.fill(i & 255);
    }
    assert.ok(masks.size > 8, 'motion must exercise distinct coverage masks');
  }
  console.log('Subpixel movement, reverse seeks and scale changes passed');
  a.load(script.replace(line, 'AI'));
  assert.throws(() => frame(a, 1200), code(-4));
  console.log('Wasm stream, seek, UTF-16, bounds, errors and fallback passed');
} finally {
  a.destroy();
  a.destroy();
  b.destroy();
}
assert.throws(() => frame(a, 1200), /destroyed/);

if (directory) {
  const read = name => readFileSync(resolve(directory, name));
  const { width, height, family, cases } = JSON.parse(read('cases.json'));
  // The 32-bit build allows 192 MiB of unpacked data per track.
  // A no-op discard must preserve this budget. Removing actual events
  // starts a new budget as in the plugin, even if one line stays open.
  const stream = await createRenderer({ script: header });
  try {
    const chunk = read('stream.pkt');
    stream.push(packet, 0, 120000);
    for (let i = 0; i < 65; ++i) {
      stream.push(chunk, i * 1000, (i + 1) * 1000);
      stream.discard(0);
    }
    assert.equal(stream.info.track.eventCount, 65);
    assert.match(stream.info.warning, /Packed lines are left out/);
    stream.discard(64000);
    assert.equal(stream.info.track.eventCount, 1);
    const retained = frame(stream, 64500);
    stream.push(chunk, 64000, 65000);
    assert.equal(stream.info.track.eventCount, 2);
    assert.notDeepEqual(frame(stream, 64500).data, retained.data);
    console.log('Packed stream budget, no-op discard and partial discard passed');
  } finally { stream.destroy(); }
  // Check late attachments and precedence independently of the system and of
  // the [Fonts] decoder. The file names deliberately differ from the families.
  const supplied = await createRenderer();
  try {
    const partial = cases.find(c => c.name === 'fallback-Latin-text').script.split('[Fonts]')[0];
    const snapshot = () => Buffer.from(frame(supplied, 1234).data);
    const reference = read('text.rgba');
    supplied.load(partial);
    assert.throws(snapshot, code(-4));
    supplied.addFont('first.ttf', read('Latin.ttf'));
    assert.ok(!snapshot().equals(reference));
    supplied.addFont('second.ttf', read('Han.ttf'));
    assert.ok(snapshot().equals(reference), 'late fallback did not invalidate the text cache');
    supplied.addFont('third.ttf', read('Alternative.ttf'));
    assert.ok(snapshot().equals(reference), 'later attachment displaced an earlier fallback');
    supplied.load(partial.replaceAll('Vmod Latin', 'Unknown family'));
    assert.ok(snapshot().equals(reference), 'implicit attachment default was ignored');
    supplied.load(partial);
    supplied.setDefaultFont('Vmod Alternative');
    const other = snapshot();
    assert.ok(!other.equals(reference), 'explicit default was ignored');
    supplied.setDefaultFont('备用字体');
    assert.ok(snapshot().equals(other), 'localized name of the default family was ignored');
    supplied.setDefaultFont('vmod han');
    assert.ok(snapshot().equals(reference), 'default family name was case sensitive');
    supplied.setDefaultFont('Unlisted');
    supplied.load(partial.replaceAll('Vmod Latin', 'Unknown family'));
    assert.ok(snapshot().equals(reference), 'failed to choose the first available family');
    const literal = script.replace(line, 'BJ田J').replace('Arial', 'Vmod Latin');
    const strip = ms => supplied.renderRegion(ms,320,180,{ copy:true });
    supplied.load(literal).setDefaultFont('Vmod Han');
    const han = strip(1200);
    assert.ok(han.data.some(Boolean));
    supplied.renderRegion(1550,320,180).data.fill(13);
    assert.deepEqual(strip(1270),han,'writes to a borrowed view leaked into a later frame');
    supplied.setDefaultFont('Vmod Alternative');
    assert.notDeepEqual(strip(1270).data,han.data,'stale fallback after default family change');
    supplied.setDefaultFont('Vmod Han');
    assert.deepEqual(strip(1270),han);
    assert.equal(strip(2000).data.length,0);
    assert.deepEqual(strip(1999),han);
    supplied.renderRegion(1300,180,320);
    assert.deepEqual(strip(1200),han);
    supplied.load(literal.replace('BJ田J','JBJB'));
    assert.notDeepEqual(strip(1200).data,han.data,'stale text after loading a new track');
    supplied.load(literal).push(packet,1300,1700);
    assert.deepEqual(strip(1200),han);
    assert.notDeepEqual(strip(1400).data,han.data,'stale text after appending a packet');
    supplied.discard(1700);
    assert.deepEqual(strip(1400),han);
    console.log('Font attachment order, explicit default and late fallback passed');
  } finally { supplied.destroy(); }
  const renderer = await createRenderer({
    fonts: { 'grid.ttf': read('grid.ttf') },
    pictures: { 'tiles.png': read('tiles.png') },
    defaultFont: family,
  });
  let failures = 0;
  try {
    const draw = (source, ms = 1300, w = 640, h = 360) =>
      renderer.load(source).render(ms, w, h, { copy: true });
    const srt = text => '1\n00:00:01,000 --> 00:00:05,000\n' + text + '\n\n2\n00:00:06,000 --> 00:00:08,000\nAI\n';
    const plain = srt('IAIA');
    const compact = '00:00:01 --> 00:00:05\nIAIA\n00:00:06 --> 00:00:08\nAI';
    for (const ms of [1250, 5000, 6000, 8000])
      assert.deepEqual(draw(compact, ms), draw(plain, ms));
    assert.equal(renderer.info.track.endMs, 8000);
    assert.equal(renderer.info.track.eventCount, 2);
    const black = draw(srt('<font color="#000000">IAIA</font>'));
    assert.ok(black.data.some(Boolean));
    assert.deepEqual(black, draw(srt('{\\1c&H000000&}IAIA')));
    assert.ok(!Buffer.from(black.data).equals(Buffer.from(draw(plain).data)));
    assert.deepEqual(draw(srt('<font color="#ff0000">I<font color="#000000">A</font>I</font>')),
      draw(srt('{\\1c&H0000ff&}I{\\1c&H000000&}A{\\1c&H0000ff&}I')));
    const scene = cases.find(c => c.name === 'text').script;
    // Use the existing generated typeface. A newly loaded track renders
    // its first frame through the parser, including after a reverse seek.
    const oracle = await createRenderer({ fonts: { 'grid.ttf': read('grid.ttf') }, defaultFont: family });
    try {
      const T = String.raw;
      const fixed = T`\an5\pos(150.625,89.375)\fs99\1a&H18&`;
      const moving = T`\an5\fs103\move(134,-12,181,111,0,2600)\~vmoe~curve(y=y+8*sin(711*p))`;
      const scale = T`\t(220,1700,\fscx47.25\fscy121\1a&HBC&\~vmoe~curve(0.4+0.5*sin(390*p+t*0.03)))`;
      const turn = T`\t(630,2570,1.2,\frz-28\fscx154.5\1a&H34&)`;
      const cases = [
        [fixed + scale + turn, 'AI十I'],
        [moving + T`\org(142.5,88.125)\fax-0.17` + turn + scale, 'A十'],
        [moving + T`\t(\fr-17\~vmoe~curve(cos(719*p)))`, 'I'],
        [fixed + T`\t(220,1700,\fscx-24\fscy0)`, 'A'],
        [fixed + T`\fs30\fscy22\t(220,1700,\fscx4900\~vmoe~curve(1.5*p-0.1))`, '十'],
        [fixed + T`\t(0,2600,\t(220,1700,\frz27)\fscx79)`, 'AI'],
        [fixed + scale + T`\fscx170` + turn, 'IA'],
        [fixed + T`\bord2.25\xshad1.375` + scale, T`I A{\fs58}I`],
      ];
      // Overlapping animated words can be prepared on different helpers.
      // Vary their relative work over the same backwards seek schedule.
      const cue = ([tags, text], layer) =>
        'Dialogue: ' + layer + ',0:00:01.00,0:00:04.00,Bare,,0,0,0,,{' + tags + '}' + text + '\n';
      const words = [
        [fixed + T`\1c&H367ADC&` + scale + turn, 'IAI'],
        [moving + T`\1c&HAB8813&` + turn, 'A'],
        [fixed + T`\fs125\1c&H18D8DC&` + turn + scale, '十I'],
        [moving + T`\fs121\1c&H416EEC&` + scale, 'A十IA'],
      ];
      const scripts = cases.map(entry => cue(entry, 0));
      scripts.push(words.map(cue).join(''));
      scripts.push([words[0], cases[7], words[2], words[3]].map(cue).join(''));
      for (const [id, body] of scripts.entries()) {
        const source = scene.slice(0, scene.indexOf('Dialogue:')) + body;
        renderer.load(source);
        let fps = -1, first, changed = false;
        for (const [w, h, rate, times] of [
          [320, 180, 30, [2821, 0, 219, 220, 1699, 1700, 2999, 2821]],
          [407, 233, 24000/1001, [780, 230]],
          [407, 233, 60, [1699, 1700]],
          [320, 180, 30, [2821]],
        ]) {
          if (fps !== rate) renderer.setVideo(fps = rate);
          for (const t of times) {
            const want = oracle.load(source).setVideo(rate).render(1000+t, w, h);
            const got = renderer.render(1000+t, w, h);
            const label = 'text replay ' + [id, w, h, rate, t];
            assert.deepEqual(got.bounds, want.bounds, label);
            assert.equal(got.readsVideo, want.readsVideo, label);
            const actual = Buffer.from(got.data.buffer, got.data.byteOffset, got.data.length);
            assert.ok(actual.equals(Buffer.from(want.data.buffer, want.data.byteOffset, want.data.length)), label);
            first ??= Buffer.from(actual);
            if (w === 320 && !actual.equals(first)) changed = true;
          }
        }
        if (id < 4) assert.ok(changed, 'expected visible text animation ' + id);
      }
    } finally {
      renderer.setVideo(0);
      oracle.destroy();
    }
    const effect = tags => scene.replace('AI十I', '{' + tags + '}AI十I');
    // The usual Unicode SDR gallery cannot exercise a charset override
    // or the extra-light pass. U+5341 is A4 51 in Big5.
    const legacy = Buffer.from(effect('\\fe136').replace('十', '\xa4Q'), 'latin1');
    assert.deepEqual(draw(legacy), draw(scene));
    const hdr = effect('\\hdr800');
    assert.deepEqual(draw(hdr), draw(scene));
    renderer.setVideo(25, 4);
    assert.ok(!Buffer.from(draw(hdr).data).equals(Buffer.from(draw(scene).data)));
    renderer.setVideo(0);
    for (const blur of ['\\blur4', '\\xblur4', '\\yblur4']) {
      const script = effect('\\bord0\\shad0' + blur);
      assert.deepEqual(draw(script), draw(script.replace('ScaledBorderAndShadow: yes', 'ScaledBorderAndShadow: no')));
    }
    // No LayoutRes means that the eye is 312.5 video pixels away.
    // The same eye must be used when the explicit layout matches the video.
    const layout = (script, w, h) => script.replace('[Script Info]',
      '[Script Info]\nLayoutResX: ' + w + '\nLayoutResY: ' + h);
    for (const tags of ['\\frx60', '\\fry-50', '\\frx32\\fry24\\z40', '\\rndz12\\rnds2']) {
      const plate = scene.replace('AI十I', '{\\bord0\\shad0' + tags + '\\p1}m 0 0 l 92 0 92 62 0 62');
      const picture = draw(plate);
      assert.ok(picture.data.some(Boolean));
      assert.deepEqual(draw(layout(plate, 640, 360)), picture, tags);
      if (tags.startsWith('\\fr'))
        assert.ok(!Buffer.from(draw(layout(plate, 320, 180)).data).equals(Buffer.from(picture.data)), tags);
    }
    const shadow = border => draw(effect('\\shad9\\4c&H0000FF&\\bord' + border), 1300, 320, 180);
    assert.deepEqual(shadow('0.01'), shadow('0'));
    console.log('SRT timing, nested colors, perspective, video blur units and fractional borders passed');
    for (const { name, script, video, time } of cases) {
      const background = video ? Uint8Array.from({ length: width * height * 4 }, (_, i) => i) : null;
      renderer.load(script);
      if (video) {
        const first = renderer.renderRegion(time, width, height, { copy: true });
        assert.ok(first.readsVideo, name);
        assert.deepEqual(renderer.renderRegion(time, width, height), first, name + ' repeated region');
        assert.equal(renderer.renderRegion(6000, width, height).readsVideo, false, name);
        assert.deepEqual(renderer.renderRegion(time, width, height), first, name + ' after seek');
      }
      const { data, readsVideo } = renderer.render(time, width, height, { background });
      assert.equal(renderer.info.warning, '', name);
      if (video || name === 'layer-sweep') assert.ok(readsVideo, name);
      const reference = read(name + '.rgba');
      assert.equal(reference.byteLength, data.byteLength);
      let count = 0, max = 0;
      for (let i = 0; i < data.length; ++i) {
        if (data[i] !== reference[i]) {
          ++count;
          max = Math.max(max, Math.abs(data[i] - reference[i]));
        }
      }
      // Reconstruct the entire transparent frame, including all zero
      // pixels outside the bounds. Also check on-video tags in overlay mode.
      for (const premultiplied of [false, true]) {
        const full = renderer.render(time, width, height, { premultiplied, copy: true });
        const region = renderer.renderRegion(time, width, height, { premultiplied });
        assert.deepEqual(region.bounds, full.bounds, name);
        assert.equal(region.readsVideo, full.readsVideo, name);
        if (video) assert.ok(full.readsVideo, name);
        const { left, top, right, bottom } = region.bounds;
        assert.equal(region.stride, 4 * (right - left), name);
        assert.equal(region.data.length, region.stride * (bottom - top), name);
        const rebuilt = new Uint8ClampedArray(width * height * 4);
        for (let y = top; y < bottom; y++) {
          const p = region.stride * (y - top);
          rebuilt.set(region.data.subarray(p, p + region.stride), 4 * (y * width + left));
        }
        assert.ok(Buffer.from(rebuilt).equals(Buffer.from(full.data)), name + ' packed overlay');
      }
      if (count) {
        ++failures;
        console.error(name, count, 'different bytes, max error', max);
      }
    }
    assert.equal(failures, 0, 'native/Wasm comparison');
    // Use a second stream so the full-frame reference never shares the
    // cache or packed prefix of the region renderer. Include interrupted
    // sequences, empty frames and resizes that preserve the pixel count.
    const patches = await createRenderer({
      fonts: { 'grid.ttf': read('grid.ttf') },
      pictures: { 'tiles.png': read('tiles.png') },
      defaultFont: family,
    });
    let checked = 0;
    const comparePatch = (name, ms, w, h, premultiplied) => {
      const full = renderer.render(ms, w, h, { premultiplied });
      const patch = patches.renderRegion(ms, w, h, { premultiplied });
      assert.deepEqual(patch.bounds, full.bounds, name);
      const { top, left, bottom } = patch.bounds;
      const packed = new Uint8ClampedArray(w * h * 4);
      for (let y = top; y < bottom; ++y) {
        const src = (y - top) * patch.stride;
        packed.set(patch.data.subarray(src, src + patch.stride), (y * w + left) * 4);
      }
      assert.ok(Buffer.from(full.data).equals(Buffer.from(packed)), name + ' after region ' + checked);
      ++checked;
    };
    try {
      for (const { name, script, time } of cases) {
        renderer.load(script);
        patches.load(script);
        comparePatch(name, time, width, height, true);
        comparePatch(name, time - 340, width, height, false);
        comparePatch(name, 6000, width, height, false);
      }
      for (const { name, script } of cases.filter(c => ['animated', 'edge-fine', 'glass'].includes(c.name))) {
        renderer.load(script);
        patches.load(script);
        const video = new Uint8Array(width * height * 4).fill(82);
        patches.render(810, width, height, { background: video });
        for (const [w, h] of [[width,height], [height,width], [503,237], [width,height]])
          for (const ms of [1400, 70, 3300, 5000, 6000, 821])
            comparePatch(name, ms, w, h, ms === 70);
      }
    } finally { patches.destroy(); }
    console.log(checked, 'consecutive region frames match independent full renders');
    console.log(cases.length, 'native/Wasm RGBA frames match byte for byte');
  } finally {
    renderer.destroy();
  }
}
