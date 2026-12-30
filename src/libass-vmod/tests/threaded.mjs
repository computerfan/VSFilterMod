// node threaded.mjs <ordinary CMake Web build> <VMOD_WEB_THREADS build>
// The scenes use no system fonts. Check complete pixel buffers, including
// transparent rows and the backing surface after an in-place conversion.
import assert from 'node:assert/strict';
import { resolve } from 'node:path';
import { pathToFileURL } from 'node:url';

const paths = process.argv.slice(2);
assert.equal(paths.length, 2);
const engines = await Promise.all(paths.map(async dir => {
  const { createRenderer } = await import(pathToFileURL(resolve(dir, 'libass-vmod.mjs')));
  return createRenderer();
}));
const header = [
  '[Script Info]', 'ScriptType: v4.00+', 'VmoeASS: 1.1', 'PlayResX: 1920', 'PlayResY: 1080',
  'ScaledBorderAndShadow: yes', '[V4+ Styles]',
  'Style: Default,Arial,60,&H00FAFAFA,&H008AD2FF,&H0018232D,&H80303030,0,0,0,0,100,100,0,0,1,3,1,2,0,0,0,1',
  '[Events]', ''
].join('\n');
function script(lines) {
  return header + lines.map((text, i) =>
    'Dialogue: ' + i + ',0:00:00.00,0:00:03.50,Default,,0,0,0,,' + text + '\n').join('');
}
function load(lines) {
  const s = script(lines);
  for (const r of engines) r.load(s);
}
let comparisons = 0;
function compare(method, ms, width, height, options) {
  const [a,b] = engines.map(r => r[method](ms, width, height, options));
  const { data: first, ...ref } = a, { data: second, ...got } = b;
  assert.deepEqual(got, ref);
  const bytes = v => Buffer.from(v.buffer, v.byteOffset, v.byteLength);
  assert.ok(bytes(first).equals(bytes(second)), [method, ms, width, height].join(' '));
  if (ms < 3500 && !options?.background) {
    const words = new Uint32Array(first.buffer, first.byteOffset, first.length / 4);
    assert.ok(words.some(w => (w >>> 24) > 0), 'Blank ' + method + ' at ' + ms);
  }
  comparisons++;
  return b;
}
try {
  assert.equal(engines[0].info.threaded, false);
  assert.equal(engines[1].info.threaded, true);
  assert.equal(engines[0].info.helpers, 0);
  assert.ok(Number.isInteger(engines[1].info.helpers));
  const times = [0, 333, 1400, 3500, 2480, 3300, 333];
  for (let lens=1; lens<=3; lens++) {
    load([
      '{\\camera\\cpos(-450,540,-1870)\\ctarget(960,540,0)\\lens(' + lens + ')}',
      '{\\an5\\pos(880,490)\\bord0\\shad0\\group(m,hide)\\p1}m 0 0 l 900 0 900 363 0 363',
      '{\\an5\\move(680,410,1140,680)\\3d\\fry29\\frx-33\\bord0\\shad0\\z11' +
      '\\mask(m,card)\\p1}m 0 0 l 760 0 760 410 0 410',
    ]);
    for (const ms of times) {
      const b = compare('renderRegion', ms, 1920, 1080);
      // A client can edit the borrowed rectangular view. Reusing it must
      // not leave any of those writes on the next transparent surface.
      b.data.fill(199);
    }
  }
  const lines = Array.from({length: 18}, (_,i) =>
    '{\\an7\\move(' + (i*51-40) + ',' + (58*i) + ',' + (800-i*11) + ',' + (9+58*i) + ')' +
    '\\1a&H' + (13*i).toString(16) + '&\\bord' + (i%9) + '\\shad' + (i%4) +
    '\\t(0,3100,\\frz' + (i%7-3) + ')\\p1}m 0 0 l 405 0 430 11 350 42 4 48');
  load(lines);
  for (const [w,h] of [[641,369], [1375,799], [1920,1080], [783,623]]) {
    const background = Uint8Array.from({ length: w*h*4 }, (_,i) => i*47 + (i>>>8));
    for (const ms of times) {
      compare('renderRegion', ms, w, h);
      compare('renderRegion', ms, w, h, { premultiplied: true, copy: true });
      compare('render', ms, w, h, { background });
    }
  }
  // Overlapping pieces span several row jobs and exceed one batch. A
  // fractional shadow changes its own mask before the body. A vector clip,
  // patterned fill or background reader must consume earlier draws first.
  const panels = Array.from({ length: 53 }, (_, i) => {
    const x = 370+i*47%480, y = 110+i*193%630;
    return '{\\an7\\move(' + [x,y,x-140,y+60].join(',') + ')\\bord3\\shad2' +
      '\\1c&H' + (0x401937+i*77293).toString(16) + '&\\1a&H76&\\3a&H32&\\4a&H88&' +
      '\\p1}m 0 0 l 401 0 371 29 389 114 0 67';
  });
  const canvas = Uint8Array.from({ length: 960*540*4 }, (_,i) => i*17+(i>>6));
  for (const extra of ['', '\\xshad1.375\\yshad-1.25', '\\clip(m 100 80 l 910 410 66 670)',
                       '\\glass(10,.6,6,4,48)', '\\rays(26,1)', '\\dither1\\blur2']) {
    const group = [...panels];
    if (extra) group[28] = group[28].replace('\\p1',extra+'\\p1');
    load(group);
    for (const ms of [300, 2710, 702, 300]) {
      compare('renderRegion', ms, 1920, 1080, { premultiplied: true });
      compare('render', ms, 960, 540, { background: canvas });
    }
  }
  // Moving translucent shapes exercise the geometry pass, two-plane
  // shutter, subpixel cache and ordered composition across worker bands.
  const shapes = Array.from({ length: 1103 }, (_,i) => {
    const x = i*397%1934-7, y = i*241%1090-5;
    const color = (i*65537 & 0xffffff).toString(16).padStart(6,'0');
    const move = [x,y,x+58-i%117,y-69+i%139].join(',');
    return '{\\an7\\motionblur(' + [90,180,270,360][i%4] + ')\\move(' + move + ')' +
      '\\1c&H' + color + '&\\1a&H31&\\3a&H85&\\bord' + [0,0.5,1][i%3] + '\\shad0.5' +
      '\\blur' + [0.8,1.5,2,2.4,3][i%5] + '\\t(40,2900,\\fscx180\\fscy130\\shad2.5)' +
      '\\p1}m 0 0 l 2 0 2 2 0 2';
  });
  for (const fallback of [false, true]) {
    load(shapes);
    // An explicit wrapping mode is immaterial to these drawings, but
    // excludes the ordinary reference stream from the batch parser.
    if (fallback) engines[0].load(script(shapes.map(s => s.replace('{','{\\q2'))));
    for (const [w,h] of [[1920,1080],[983,567]]) {
      for (const ms of [80,550,810,2300,3201,99,810]) {
        const frame = compare('renderRegion',ms,w,h);
        frame.data.fill(123);
        compare('renderRegion',ms,w,h,{premultiplied:true});
      }
    }
  }
  // A literal font size has no effect on an explicitly placed, valid
  // drawing. Keep a full-parser reference and mix in lines that need
  // layout, clipping, animated sizes or more than a single drawing.
  const motes = Array.from({length: 313}, (_,i) => {
    const x=31+i*23%1812, y=40+i*79%972;
    const at=[x,y,x+i%37-18,y+35-i%71,0,3000].join(',');
    const rotation=i%7 ? '' : '\\org(920,530)\\frz-7\\t(0,3000,\\frz14)';
    return '{\\an' + (1+i%9) + '\\fs' + [1,21.5,351][i%3] +
      '\\p1\\motionblur(360)\\move(' + at + ')\\1a&H73&\\bord0\\shad0' + rotation +
      '}m 0 0 l 2 0 2 2 0 2';
  });
  const special = [
    '\\pos(515,625)\\clip(489,620,537,640)', '', '\\move(650,211,590,265)\\fs+4',
    '\\pos(811,650)\\t(0,3000,\\fs80\\fscx173)', '\\pos(410,220)\\t(0,3000,\\fscy180)',
  ].map(extra => '{\\fs72\\p1\\motionblur(180)' + extra + '}m 0 0 l 81 0 81 51 0 51');
  special.push(special[0] + '{\\fs17\\p1}m 0 0 l 45 0 45 70 0 70');
  for (const group of [motes, [...motes,...special]]) {
    const alt = header.split('\n').find(line => line.startsWith('Style:'))
      .replace('Default,Arial,60','Other,Arial,285');
    const track = script(group).replace('[Events]',alt+'\n[Events]').split('\n')
      .map((line,i) => i%2 ? line.replace(',Default,,',',Other,,') : line).join('\n');
    engines[0].load(track.replaceAll('{','{\\q2'));
    engines[1].load(track);
    for (const [w,h] of [[1920,1080],[961,537]]) {
      for (const ms of [0,740,1330,2770,3160,740]) {
        const frame = compare('renderRegion',ms,w,h,{premultiplied:ms>1200});
        frame.data.fill(137);
      }
    }
  }
  for (const x of [0,222,1100,12]) {
    load(['{\\an7\\pos(' + x + ',11)\\bord0\\shad0\\p1}m 0 0 l 780 0 780 801 0 801']);
    for (const ms of times) {
      const frame = compare('renderRegion',ms,1920,1080);
      frame.data.fill(79);
    }
  }
  // Compare the premultiplied region to a crop of a full render. A
  // borrowed region may be edited. Reuse the same canvas across seeks,
  // changes to the filter margin, an intervening clip and a full queue.
  const paints = Array.from({length: 48}, (_,i) => {
    const x = (i*211)%1510-31, y = (i*163)%930-27;
    return '{\\an7\\pos(' + [x,y].join(',') + ')\\bord3.75\\shad2\\p1' +
      '\\1a&H' + (73*i%256).toString(16) + '&\\3a&H53&\\4a&H9C&' +
      '\\1c&H' + (0x123456+i*61777).toString(16) + '&' +
      '}m 0 0 l 403 0 490 32 354 136 35 128';
  });
  for (const n of [1,9,48]) {
    const group = paints.slice(0,n);
    group[0] = group[0].replace('\\p1','\\p1\\blur1\\t(0,3200,\\blur18)');
    if (n === 9) group[4] = group[4].replace('\\p1','\\p1\\clip(m 42 55 l 1660 580 120 950)');
    load(group);
    for (const ms of [18,100,2900,2390,240,3111,833,333,3111,18,3500,333]) {
      const opts = { premultiplied: true };
      const w=1003, h=563;
      const full = engines[0].render(ms,w,h,opts);
      const region = engines[1].renderRegion(ms,w,h,opts);
      assert.deepEqual(region.bounds,full.bounds);
      assert.equal(region.readsVideo,full.readsVideo);
      const {left,top,right,bottom} = full.bounds;
      assert.equal(region.stride,4*(right-left));
      assert.equal(region.data.length,region.stride*(bottom-top));
      const canvas = Buffer.alloc(w*h*4);
      for (let y=top; y<bottom; ++y) {
        const p=(y-top)*region.stride;
        canvas.set(region.data.subarray(p,p+region.stride),4*(y*w+left));
      }
      assert.ok(canvas.equals(Buffer.from(full.data.buffer,full.data.byteOffset,full.data.length)),'premultiplied region at '+ms+' ms with '+n+' shapes');
      region.data.fill(127);
      comparisons++;
    }
  }
  // The region painter may use a full opaque first piece as its base.
  // Compare to the full-frame API, which never takes this shortcut.
  // Vary subsequent reads and paint barriers on the same dirty surface.
  const fullPath = 'm 0 0 l 1920 0 1920 1080 0 1080';
  const base = (extra='', path=fullPath) =>
    '{\\an7\\pos(0,0)\\bord0\\shad0\\p1\\1c&H6A3F2D&' + extra + '}' + path;
  const back = base('\\t(0,2800,\\1c&H51BDF4&)');
  const hole = fullPath + ' m 990 500 l 990 501 991 501 991 500';
  const transparent = base('\\1a&H01&');
  const scene = [
    [back,...lines], [transparent,...lines], [base('',hole),...lines],
    [lines[0]], [lines[3].replace('\\p1','\\glass(3,.5,4,2,16)\\p1')],
    [lines[1].replace('\\p1','\\group(g)\\p1')], [back,...panels,...panels],
    [lines[2].replace('\\p1','\\xshad1.375\\yshad-1.25\\p1')], [back,...panels], []
  ];
  for (const [w,h] of [[1024,576],[779,441]]) {
    for (const premultiplied of [false,true]) {
      const check = (ms) => {
        const full = engines[0].render(ms,w,h,{premultiplied});
        const region = engines[1].renderRegion(ms,w,h,{premultiplied});
        assert.deepEqual(region.bounds,full.bounds);
        assert.equal(region.readsVideo,full.readsVideo);
        const {left,top,right,bottom} = full.bounds;
        assert.equal(region.stride,(right-left)*4);
        assert.equal(region.data.length,(bottom-top)*region.stride);
        const got = Buffer.alloc(w*h*4);
        for (let y=top; y<bottom; ++y) {
          const offset=(y-top)*region.stride;
          got.set(region.data.subarray(offset,offset+region.stride),4*(y*w+left));
        }
        assert.ok(got.equals(Buffer.from(full.data.buffer,full.data.byteOffset,full.data.length)),
          'full base at ' + ms + ' ms and ' + w + 'x' + h + ' premultiplied=' + premultiplied);
        region.data.fill(179);
        comparisons++;
        return region.data.length;
      };
      for (const group of scene) {
        load(scene[0]);
        check(200);
        check(2880);
        if (group.length) load(group);
        check(group.length ? 1060 : 3500);
      }
      // Keep the same track and seek directly from the dirty full base
      // to moving drawings, a video reader, and an empty frame. A track
      // replacement could discard the surface before the next draw.
      const event = (start, text) => 'Dialogue: 0,0:00:0' + start + '.00,0:00:0' +
        (start+1) + '.00,Default,,0,0,0,,' + text + '\n';
      const track = header + event(0,base()) + shapes.map(s => event(1,s)).join('') +
        event(2,lines[3].replace('\\p1','\\glass(3,.5,4,2,16)\\p1'));
      for (const r of engines) r.load(track);
      for (const ms of [100,1500,500,2500,511,3500,1500,200,1250,3500,2500,600]) {
        const bytes = check(ms);
        if (ms < 1000) assert.equal(bytes,w*h*4);
        else if (ms < 3000) assert.ok(bytes);
        else assert.equal(bytes,0);
      }
    }
  }
  // A connected shape keeps its two endpoints per subrow. The
  // disjoint variant must instead preserve both sides of the hole.
  // The edge chains also exercise nested CPU work in a mixed batch.
  const path = 'm 0 0 l 1714 0 1601 877 70 951';
  const notch = ' m 310 221 l 310 670 1480 670 1480 221';
  for (const [outline,extra] of [[path,''], [path+notch,''], [path,'\\be32'], [path,'\\be48.5']]) {
    const shape = '{\\an7\\move(-9,61,210,109)\\p1\\bord6.5\\shad0\\1a&HFF&' + extra + '}' + outline;
    load([panels[0],shape,panels[1]]);
    for (const ms of [0,2800,1720,0,3310,1720]) {
      const frame = compare('renderRegion',ms,1152,648,{premultiplied:true});
      frame.data.fill(49);
    }
  }
  // Trigger memory growth with the helpers already running, then paint
  // more jobs and check an in-place full-screen conversion and a seek.
  const m = engines[1].m;
  const size = m.HEAPU8.byteLength;
  const p = m._malloc(size);
  assert.ok(p && m.HEAPU8.byteLength > size);
  m._free(p);
  load(['{\\an7\\pos(0,0)\\bord0\\shad0\\1a&H55&\\p1}m 0 0 l 1920 0 1920 1080 0 1080',...lines]);
  for (const ms of times) {
    const frame = compare('renderRegion', ms, 1920, 1080);
    if (ms < 3500) assert.equal(frame.data.length, 1920*1080*4);
    compare('render', ms, 1920, 1080);
  }
  console.log(comparisons + ' parallel frames match serial pixels and metadata, including heap growth');
} finally {
  for (const r of engines) r.destroy();
}
