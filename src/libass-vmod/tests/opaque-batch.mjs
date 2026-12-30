// Call verifyOpaqueBatch(renderer) on an isolated Wasm renderer.
// The full-frame API flushes at the original limit and serves as an oracle.
// All comparisons, including tile decode and borrowed-view poisoning, stay in memory.
function check(ok, why) {
  if (!ok) throw Error(why);
}

function content(count,alpha='') {
  const w=1024, h=512;
  const lines = [
    '[Script Info]', 'ScriptType: v4.00+', 'PlayResX: 1024', 'PlayResY: 512',
    '[V4+ Styles]',
    'Format: Name, Fontname, Fontsize, PrimaryColour, SecondaryColour, OutlineColour, BackColour, Bold, Italic, Underline, StrikeOut, ScaleX, ScaleY, Spacing, Angle, BorderStyle, Outline, Shadow, Alignment, MarginL, MarginR, MarginV, Encoding',
    'Style: Default,Arial,20,&H00FFFFFF,&H000000FF,&H00000000,&H00000000,0,0,0,0,100,100,0,0,1,0,0,7,0,0,0,1',
    '[Events]', 'Format: Layer, Start, End, Style, Name, MarginL, MarginR, MarginV, Effect, Text'
  ];
  function shape(i,tags,path) {
    lines.push(String.raw`Dialogue: ${i},0:00:00.00,0:00:03.00,Default,,0,0,0,,{\an7\p1\fs1${tags}}${path}`);
  }
  shape(0,String.raw`\1c&H260D19&\pos(-2,-2)${alpha}`,'m 0 0 l 1028 0 1028 516 0 516');
  for(let i=1;i<count;++i) {
    const x=20+i*107%(w-80), y=10+i*89%(h-40);
    const rgb=((i*72319)&0xffffff).toString(16).padStart(6,'0').toUpperCase();
    shape(i,String.raw`\1c&H${rgb}&\1a&H77&\move(${x},${y},${x+15},${y+5})`,'m 0 0 l 9 0 9 3 0 3');
  }
  return lines.join('\n')+'\n';
}

export async function verifyOpaqueBatch(renderer) {
  const m=renderer.m, saved=m.vmodPresenter;
  let frames=0,direct=0;
  try {
    for(const [count,alpha,w,h] of [
      [255,'',1024,512],[256,'',1024,512],[257,'',1024,512],
      [560,'',1024,512],[767,'',1024,512],[768,'',1024,512],
      [1535,'',1024,512],[1536,'',1024,512],[1537,'',1024,512],
      [2049,'',1024,512],[2050,'',1024,512],[2051,'',1024,512],
      [769,'',1024,512],[560,'\\1a&H01&',1024,512],[560,'',1023,511]
    ]) {
      const src=content(count,alpha);
      const times=[69,983,1732,983];
      renderer.load(src);
      const expected=[];
      for(const time of times)
        expected.push(await renderer.render(time,w,h,{copy:true,premultiplied:true}));
      renderer.load(src);
      for(let i=0;i<times.length;i++) {
        const display=(i!==1);
        const presenter=m.vmodPresenter={layers:display,packet:0};
        const r=await renderer.renderRegion(times[i],w,h,{premultiplied:true});
        const test=count+' '+i+' '+w+'x'+h+' '+alpha;
        const a=new Uint32Array(expected[i].data.buffer,expected[i].data.byteOffset,w*h);
        check(JSON.stringify(expected[i].bounds)===JSON.stringify(r.bounds) &&
              r.readsVideo===expected[i].readsVideo && r.data.length===w*h*4,'bounds '+test);
        const b=new Uint32Array(r.data.buffer,r.data.byteOffset,w*h);
        if(presenter.packet===-1) {
          check(b[0]===2048 && b[1]*b[0]<=b.length,'packet '+test);
          let interleaved=false;
          for(let y=0;y<h;y+=8)for(let x=0;x<w;x+=32){
            const encoded=b[4+(y>>3)*(w>>5)+(x>>5)];
            const pos=encoded&0xffffff,step=(encoded>>>24||1)*32;
            interleaved ||= !!(encoded>>>24);
            for(let dy=0;dy<8;dy++)for(let dx=0;dx<32;dx++){
              const px=encoded?b[pos+step*dy+dx]:b[2];
              if(px!==a[(y+dy)*w+x+dx])throw Error('tile '+test);
            }
          }
          if(!interleaved && count>=256 && count<768 && !alpha)++direct;
        } else {
          check(presenter.packet===0,'unexpected mask packet '+test);
          for(let k=0;k<a.length;k++)if(a[k]!==b[k])throw Error('RGBA '+test+' pixel '+k);
        }
        r.data.fill(0xa5);
        ++frames;
      }
    }
  } finally {m.vmodPresenter=saved;}
  check(direct>0,'no direct packed tiles above the old limit');
  return {frames,direct};
}

// Compare the actual private WebGPU texture with a fresh CPU full frame.
// This avoids the unpremultiply/re-premultiply round trip of a 2D canvas.
async function checkAtlasColors(renderer, reference, presenter) {
  const {device,target} = presenter, m = renderer.m, saved = m.vmodPresenter;
  const format = navigator.gpu.getPreferredCanvasFormat();
  const setup = {device,format,alphaMode:'premultiplied'};
  const cfg = target.getConfiguration?.() ?? setup;
  const counters = {frames:0, atlas:0, tile:0, raw:0, video:0, modes:0, fallback:0};
  const T = String.raw;
  const head = content(1).split('Dialogue:')[0].replace('[Script Info]', '[Script Info]\nVmoeASS: 1.1');
  const rect = (w,h) => 'm 0 0 l '+w+' 0 '+w+' '+h+' 0 '+h;
  const event = (i,tags,path=rect(763,307)) =>
    'Dialogue: '+i+',0:00:00.00,0:00:03.00,Default,,0,0,0,,{\\an7\\fs1\\p1'+tags+'}'+path+'\n';
  const bg = event(0,T`\pos(-2,-2)\1c&H3F21A6&`,rect(1028,516));
  const ramp = T`\1vc(&H8307FE&,&H8307FE&,&HE7932C&,&HE7932C&)\1va(&H19&,&H19&,&HBF&,&HBF&)`;
  const moving = event(1,T`\move(-22.5,9.25,122.5,53.75)\clip(11,40,999,469)\fad(320,240)`+ramp,rect(971,460));
  const diff = event(2,T`\move(916.5,37.25,-63.75,129.125)\1c&HAA43B2&\1a&H46&\blend(diff)`);
  const screen = event(3,T`\pos(72.375,127.25)\bord6.25\3c&H049EF2&\1c&H80A4B1&\blend(scr)`);
  const rim = event(4,T`\pos(210.5,62.25)\1a&H7C&\bord7.5\3a&H63&\3c&H2537FF&\1c&H33FEC1&\blend(mult)`,
                    'm 0 0 l 720 3 660 151 732 415 0 393');
  const late = event(5,T`\pos(80,110)\1a&H75&\1c&H6B71E3&\dither1`);
  const many = (n,fn) => Array.from({length:n},(_,i)=>fn(i+6)).join('');
  const iris = event(2,T`\group(iris,hide)\pos(-47.25,17.125)\fscx78\fscy84\t(0,3000,\fscx113\fscy121)`,
                     'm 0 5 l 880 0 987 281 816 493 173 490 13 373');
  const smallIris = event(2,T`\group(iris,hide)\pos(360.625,29.75)\fscx77\t(0,3000,\fscx113)`,
                          'm 0 5 l 129 0 242 175 110 208 2 173');
  const cover = event(3,T`\pos(-3,-2)\mask(iris)\1c&H95FA29&`,rect(1030,518));
  const stain = event(4,T`\pos(7.125,18.375)\mask(iris,a)\1a&H48&\1c&HF5308A&`,
                      'm 0 145 l 802 3 825 433 45 422');
  const cases = [
    ['matte',bg+iris+cover+stain,'matte'],
    ['small matte',bg+smallIris+stain+cover,'matte'],
    ['matte and rows',bg+iris+moving+cover+stain,'matte'],
    ['matte flush',bg+iris+cover+stain+late,'cpu'],
    ['matte channel',bg+iris+cover+stain.replace('iris,a','iris,r'),'cpu'],
    ['matte gamma',bg+iris+cover+stain.replace('iris,a','iris,a,0,1,0.6'),'cpu'],
    ['matte inversion',bg+iris+cover+stain.replace('iris,a','iris,a,1,0'),'cpu'],
    ['matte source alpha',bg+iris.replace('\\pos','\\1a&H2B&\\pos')+cover,'cpu'],
    ['two matte writers',bg+iris+smallIris+cover,'cpu'],
    ['matte cell limit',bg+iris+cover+many(132,i=>event(i,T`\pos(70,83)\mask(iris)\1a&H65&`,rect(26,18))),'cpu'],
    ['matte byte budget',bg+iris+cover+many(9,i=>event(i,T`\pos(0,0)\mask(iris)\1a&H51&`,rect(1024-i,512-i))),'cpu'],
    // Rows, both colour planes, inverse-alpha edges and clipped coordinates.
    ['vertical',bg+moving,'atlas'],
    ['transparent rows',moving,'atlas'],
    ['three blends',bg+diff+screen+rim,'atlas'],
    ['mixed rows',bg+moving+diff+screen+rim,'atlas'],
    ['outer high byte',bg+screen+event(5,T`\pos(-3.25,67.125)\bord6.5\blur2.1\blend(scr)\clip(40,70,1024,492)`,rect(1028,430)),'atlas'],
    ['difference border',bg+rim.replace('mult','diff')+screen.replace('scr','mult'),'atlas'],
    // A direct draw after a queued read must consume pending masks first.
    ['forced flush',bg+moving+diff+screen+rim+late,'cpu'],
    ['mask replacement',bg+diff+event(3,T`\pos(157,81)\xshad2.375\yshad1.5\bord2.25\blend(scr)`)+rim,'cpu'],
    // Touch every interior sample when proving opacity, including one hole.
    ['translucent base',bg.replace('\\pos','\\1a&H01&\\pos')+diff+screen+rim,'cpu'],
    ['hole in base',bg.trimEnd()+' m 288 211 l 288 213 292 213 292 211\n'+screen+rim,'cpu'],
    ['no underlay',diff+screen+rim,'cpu'],
    ['gradient underlay',moving+diff+screen,'cpu'],
    ['other blend',bg+moving+diff+screen.replace('scr','add')+rim,'cpu'],
    ['other blend first',bg+diff.replace('diff','add')+screen+rim,'cpu'],
    ['HDR',bg+diff.replace('\\blend','\\hdr800\\blend')+rim,'cpu',4],
    // A partial palette or tile map must never be submitted. Exercise
    // both the packed strip replay and the ordinary unconverted replay.
    ['palette pressure',bg+diff+many(11,i=>event(i,T`\pos(27,4)`+ramp,rect(170+i,500))),'cpu'],
    ['coverage budget',bg+many(9,i=>event(i,T`\pos(-1,1)\1a&H70&\1c&H764ABB&\blend(scr)`,
                                          rect(1023-i,502-i)))+event(16,T`\pos(-4,-4)\blend(diff)`,rect(1039,544)),'cpu'],
    ['cell limit',bg+diff+many(133,i=>event(i,T`\pos(82,82)\1a&H77&\blend(mult)`,rect(21,17))),'cpu'],
    ['queue limit',bg+diff+many(2051,i=>event(i,'\\pos('+(i*71%974)+','+(i*137%464)+')\\1a&H55&\\blend(scr)',rect(17,13)))+rim,'cpu'],
  ];
  function validatePacket(frame,which) {
    const packet = presenter.packet;
    if (packet !== -2) {
      if (packet===-1) ++counters.tile; else ++counters.raw;
      return;
    }
    ++counters.atlas;
    const words = new Uint32Array(frame.data.buffer,frame.data.byteOffset,frame.data.byteLength/4);
    const cells = words[1]*Math.ceil(words[3]/32);
    check(words[0]<=words.length && words[4+cells]<=words[0],which+' atlas limits');
    let mask=0;
    for(let i=words[4];i<words[4+cells];++i) {
      const op=words[i], split=words[op+5];
      check(op+7<words[0],which+' atlas op');
      if(words[op+3]&0x80000000) {
        check(split===words[op+2],which+' unnormalized masked colour');
        check(!mask || mask===words[op+7],which+' multiple matte bases');
        mask=words[op+7];
        check(mask>=words[4+cells] && mask+3*words[3]<=words[0],which+' matte header');
      }
      if(split&0x80000000) {
        check((split&0x7fffffff)+words[op+3]<=words[0],which+' colour table');
        counters.modes|=1;
      } else if(split&0x40000000) {
        check((split&0x3fffffff)<3,which+' local blend');
        counters.modes|=2<<(split&3);
      }
    }
    if(mask) for(let y=0;y<words[3];++y) {
      const row=mask+3*y, lo=words[row]&65535, hi=words[row]>>>16;
      const l=words[row+1]&65535, r=words[row+1]>>>16, at=words[row+2];
      check(lo<=l && l<=r && r<=hi && hi<=frame.bounds.right-frame.bounds.left,which+' matte span');
      check(at>=(mask+3*words[3])*4 && at+(l-lo)+(hi-r)<=words[0]*4,which+' matte edges');
    }
    return mask;
  }
  // The raw and tile shader clamps overbright channels to alpha for a
  // premultiplied canvas. Verify the original region separately, before
  // applying this presentation rule to the independent CPU reference.
  function compareRegion(frame,full,label) {
    const p=presenter.packet;
    if (p!==0 && p!==-1) return;
    const {left,top,right,bottom}=frame.bounds, w=right-left;
    const raw=new Uint32Array(frame.data.buffer,frame.data.byteOffset,frame.data.byteLength/4);
    const ref=new Uint32Array(full.data.buffer,full.data.byteOffset,full.data.byteLength/4);
    for(let y=0;y<bottom-top;++y) for(let x=0;x<w;++x) {
      let k=y*w+x;
      if(p===-1) {
        const code=raw[4+(y>>3)*(w>>5)+(x>>5)], off=code&0xffffff;
        k=off ? off+Math.max(1,code>>>24)*32*(y&7)+(x&31) : 2;
      }
      if(raw[k]!==ref[(y+top)*full.width+left+x])
        throw Error(label+' raw region '+[x+left,y+top,raw[k],ref[(y+top)*full.width+left+x]]);
    }
  }
  async function compareTexture(full,label) {
    const {width:w,height:h}=full, pitch=Math.ceil(w/64)*256;
    const texture=target.getCurrentTexture();
    check(texture.width===w && texture.height===h,label+' size');
    const out=device.createBuffer({size:pitch*h,usage:GPUBufferUsage.MAP_READ|GPUBufferUsage.COPY_DST});
    try {
      const e=device.createCommandEncoder();
      e.copyTextureToBuffer({texture},{buffer:out,bytesPerRow:pitch},[w,h]);
      device.queue.submit([e.finish()]);
      await out.mapAsync(GPUMapMode.READ);
      const src=new Uint8Array(out.getMappedRange());
      const swap=texture.format==='bgra8unorm';
      check(swap || texture.format==='rgba8unorm',texture.format);
      for(let y=0;y<h;++y) for(let x=0;x<w*4;++x) {
        const at=y*w*4+x;
        const want=presenter.packet===0 || presenter.packet===-1 ?
          Math.min(full.data[at],full.data[at|3]) : full.data[at];
        const got=src[y*pitch+(swap && !(x&1) ? x^2 : x)];
        if(want!==got) throw Error(label+' pixel '+[x>>2,y,x&3,want,got]);
      }
    } finally { out.destroy(); }
  }
  target.configure({...setup,usage:GPUTextureUsage.RENDER_ATTACHMENT|GPUTextureUsage.COPY_SRC});
  try {
    for(const [name,lines,route,hdr=0] of cases) {
      const source=head+lines;
      renderer.load(source).setVideo(30,hdr);
      reference.load(source).setVideo(30,hdr);
      const times=name==='queue limit' ? [747] : [143,2051,143];
      for(let i=0;i<times.length;++i) {
        const t=times[i], [w,h]=i===1?[997,503]:[1024,512];
        const label=name+' at '+t+' '+w+'x'+h;
        const expected=await reference.render(t,w,h,{premultiplied:true,copy:true});
        m.vmodPresenter=presenter;
        const frame=await renderer.renderRegion(t,w,h,{premultiplied:true});
        m.vmodPresenter=saved;
        check(expected.readsVideo===frame.readsVideo &&
              JSON.stringify(expected.bounds)===JSON.stringify(frame.bounds),label+' bounds or readsVideo');
        const matte=validatePacket(frame,label);
        if(route==='matte') check(presenter.packet===-2 && matte,label+' missing matte packet');
        if(route==='atlas') check(presenter.packet===-2,label+' missing atlas');
        if(route==='cpu') {
          check(presenter.packet!==-2,label+' unexpected atlas');
          ++counters.fallback;
        }
        presenter.draw(frame);
        compareRegion(frame,expected,label);
        await compareTexture(expected,label);
        frame.data.fill(0xa5);
        ++counters.frames;
        if(name==='three blends' || name==='no underlay') {
          // Both live and cached video must revoke any deferred overlay.
          const background=new Uint8Array(4*w*h);
          for(let k=0;k<background.length;k++) background[k]=(k&3)===3?255:(k*71+t)&255;
          const video=await reference.render(t,w,h,{copy:true,background});
          renderer.setBackground(background,w,h);
          for(const bgInput of ['cached',background]) {
            const actual=await renderer.render(t,w,h,{background:bgInput});
            check(actual.readsVideo===video.readsVideo && actual.data.length===video.data.length &&
                  actual.data.every((b,k)=>b===video.data[k]),label+' video');
            ++counters.video;
          }
          renderer.setBackground(null);
        }
      }
    }
    check(counters.modes===15,'unexercised atlas colours '+counters.modes);
    return counters;
  } finally {
    m.vmodPresenter=saved;
    renderer.setBackground(null).setVideo(0);
    reference.setVideo(0);
    target.configure(cfg);
  }
}

// Exercise the real shader, including partial blocks, non-opaque layers,
// resize, overlapping masks transparent packets and forced batch flushes.
export async function verifyAtlas(renderer, create) {
  const surface = new OffscreenCanvas(1,1);
  const presenter = await create(surface);
  const {createRenderer} = await import('./libass-vmod.mjs');
  const reference = await createRenderer();
  const m = renderer.m, previous = m.vmodPresenter;
  let frames = 0, packets = 0, transparent = 0, extended = 0, dense = 0;
  try {
    for (const [w,h] of [[1024,512],[1023,511],[1280,720]]) {
      const g = new OffscreenCanvas(w,h).getContext('2d',{willReadFrequently:true});
      const oracle = new OffscreenCanvas(w,h).getContext('2d',{willReadFrequently:true});
      for (const [n,alpha] of [[5,''],[275,''],[559,''],[767,''],[768,''],[769,''],[1535,''],[1536,''],[1537,''],
          [1900,''],[1900,'none'],[2049,''],[2050,''],[2051,''],[275,'none'],[270,'\\1a&H44&']]) {
        const lines = [alpha==='none' ? content(n).replace(/^Dialogue: 0,.*$/m,'') : content(n,alpha)];
        if (alpha==='none') {
          // Shift the same partially clipped mask; change the middle rows
          // of one copy. The other layers differ in colour and opacity.
          for(let j=0;j<6;j++) {
            const tags='\\an7\\p1\\move('+[80+6*j,90,92+6*j,81]+')\\1a&H'+(35+j*11)+'&\\1c&H'+(123454+j*53123)+'&';
            const side=j===3?'l 84 52 160 73':'l 160 52 160 73';
            lines.push('Dialogue: '+(n+j)+',0:00:00.00,0:00:02.00,Default,,0,0,0,,{'+tags+'}m 0 0 l 160 0 '+side+' 160 111 0 111');
          }
        }
        for (let i=0;i<16;i++) {
          const x=61+47*i, y=46+(i%4)*85;
          const tags='\\an7\\p1\\move('+[x,y,x-83,y+22]+')\\bord3\\1a&H58&\\1c&H74AB90&\\3c&H460017&\\clip(8,20,1001,497)';
          lines.push('Dialogue: '+(n+i)+',0:00:00.00,0:00:03.00,Default,,0,0,0,,{'+tags+'}m 0 0 l '+(135+i)+' 0 60 77 0 95');
        }
        // Exceed the cell list limit briefly. Empty and dense frames
        // must not resurrect old pixels when the atlas becomes eligible again.
        for (let i=0;i<140;i++) {
          lines.push('Dialogue: '+(n+16+i)+',0:00:01.10,0:00:01.40,Default,,0,0,0,,'+
            '{\\an7\\p1\\pos(80,80)\\1a&HAA&}m 0 0 l 13 0 13 11 0 11');
        }
        const text = lines.join('\n')+'\n';
        renderer.load(text);
        reference.load(text);
        for (const t of [102,1911,1200,3300,5,1911]) {
          const full = await reference.render(t,w,h,{copy:true});
          oracle.putImageData(new ImageData(full.data,w,h),0,0);
          m.vmodPresenter = presenter;
          const frame = await renderer.renderRegion(t,w,h,{premultiplied:true});
          m.vmodPresenter = previous;
          if (presenter.packet===-2) {
            const header=new Uint32Array(frame.data.buffer,frame.data.byteOffset,4);
            check(header[3]===frame.bounds.bottom-frame.bounds.top,'invalid atlas height');
            check(t!==1200 && t!==3300,'invalid coverage packet at '+t);
            if (alpha) ++transparent;
            if (n>768) ++extended;
            if (n>1536) ++dense;
            ++packets;
          }
          presenter.draw(frame);
          g.globalCompositeOperation='copy';
          g.drawImage(surface,0,0);
          const a=g.getImageData(0,0,w,h).data, b=oracle.getImageData(0,0,w,h).data;
          for (let i=0;i<a.length;++i) {
            if (a[i]!==b[i]) throw Error('WebGPU mismatch at '+[n,w,h,t,alpha,i,a[i],b[i]]);
          }
          frame.data.fill(91);
          ++frames;
        }
      }
    }
    check(packets>0,'WebGPU coverage path was not exercised');
    check(transparent>0 && extended>0,'missing transparent or extended coverage');
    check(dense>0,'dense scatter fell back to tiles throughout');
    const colors=await checkAtlasColors(renderer,reference,presenter);
    const strips = await checkStrips(renderer,reference,presenter,surface);
    const gaussian = await verifyCanvasBlur(renderer,create);
    return {frames,packets,transparent,extended,dense,colors,strips,gaussian};
  } finally {
    m.vmodPresenter=previous;
    reference.destroy();
    presenter.release();
  }
}

// Change the visible source rows without changing the mask. A single
// irregular row between two equal runs must stop repetition exactly.
async function checkStrips(renderer, reference, presenter, surface) {
  const m=renderer.m, prev=m.vmodPresenter;
  let frames=0, packets=0;
  try {
    for (const alpha of ['', 'none']) {
      let text=alpha ? content(1).replace(/^Dialogue: 0,.*$/m,'') : content(1);
      for (let j=0;j<8;j++) {
        const x=130*j-16, y=48-j*19;
        const xy=[x,y,x,y+200,0,2000];
        const poly='m 0 0 l 118 0 118 144 '+(89-j)+' 144 '+(89-j)+' 145 118 145 118 484 0 484';
        text+='Dialogue: '+(j+1)+',0:00:00.00,0:00:02.50,Default,,0,0,0,,'+
          '{\\an7\\fs1\\p1\\move('+xy+')\\1a&H47&\\1c&H'+(233019+1531*j)+'&'+
          '\\clip(7,51,1017,462)}'+poly+'\n';
      }
      reference.load(text);
      renderer.load(text);
      for (const [w,h] of [[1024,512],[1278,639],[1024,512]]) {
        const g=new OffscreenCanvas(w,h).getContext('2d',{willReadFrequently:true});
        const oracle=new OffscreenCanvas(w,h).getContext('2d',{willReadFrequently:true});
        for (const t of [0,80,160,240,400,560,80,30,40,2040,3300,0,320,160]) {
          const full=await reference.render(t,w,h,{copy:true});
          oracle.putImageData(new ImageData(full.data,w,h),0,0);
          m.vmodPresenter=presenter;
          presenter.packet=0;
          const frame=await renderer.renderRegion(t,w,h,{premultiplied:true});
          m.vmodPresenter=prev;
          if (presenter.packet===-2) ++packets;
          presenter.draw(frame);
          g.globalCompositeOperation='copy';
          g.drawImage(surface,0,0);
          const a=g.getImageData(0,0,w,h).data, b=oracle.getImageData(0,0,w,h).data;
          for (let i=0;i<a.length;++i) {
            if (a[i]!==b[i]) throw Error('Strip mismatch '+[alpha,w,h,t,i,a[i],b[i]]);
          }
          frame.data.fill(185);
          ++frames;
        }
      }
    }
    check(packets>0,'No atlas packets for repeated rows');
    return {frames,packets};
  } finally {
    m.vmodPresenter=prev;
  }
}

// Exercise the producer and consumer together. Keep the reference on CPU,
// present the candidate to a real WebGPU texture and compare in memory.
async function verifyCanvasBlur(renderer, create) {
  const { createRenderer } = await import('./libass-vmod.mjs');
  const { WebGPUCoverage } = await import('./webgpu.mjs');
  const reference = await createRenderer();
  const m = renderer.m, previous = m.vmodPresenter;
  const surface = new OffscreenCanvas(1,1);
  const presenter = await create(surface);
  let frames = 0, jobs = 0;
  try {
    const gpu = await WebGPUCoverage.create(m);
    gpu.direct = true;
    renderer.selectGPU(2, () => gpu);
    await presenter.prepare(gpu);
    check(presenter.gaussian, 'Missing presentation kernel');
    const poly = 'm 0 0 l 371 0 344 156 35 140';
    const shifted = [0,1,2].map((i) => {
      const xy = [24+i*256,30+i*90,70+i*220,55+i*74];
      return 'Dialogue: '+(i+1)+',0:00:00.00,0:00:03.00,Default,,0,0,0,,'+
        '{\\an7\\p1\\fs1\\move('+xy+')\\bord0\\shad0\\blur'+[6,25,58][i]+
        '\\t(0,2500,\\blur'+[9,36,76][i]+')\\1c&H'+[203599,378547,742517][i]+'&}'+poly+'\n';
    }).join('');
    for (const text of [content(1)+shifted, content(2)+shifted+shifted]) {
      reference.load(text);
      renderer.load(text);
      for (const [t,w,h] of [[155,1024,512],[870,1280,640],[2214,1018,509],
                              [3441,1024,512],[108,1024,512],[870,1280,640]]) {
        const full = await reference.render(t,w,h,{copy:true});
        presenter.packet = 0;
        m.vmodPresenter = presenter;
        const frame = await renderer.renderRegion(t,w,h,{premultiplied:true});
        m.vmodPresenter = previous;
        const n = presenter.packet === -2
          ? new Uint32Array(frame.data.buffer,frame.data.byteOffset,4)[1]>>>16 : 0;
        const passes = presenter.draw(frame);
        check(passes === n*2, 'Wrong presentation pass count');
        jobs += n;
        const ctx = new OffscreenCanvas(w,h).getContext('2d',{willReadFrequently:true});
        ctx.drawImage(surface,0,0);
        const pixels = ctx.getImageData(0,0,w,h).data;
        for (let i=0; i<pixels.length; ++i) {
          if (pixels[i]!==full.data[i])
            throw Error('Canvas blur mismatch '+[t,w,h,n,i,pixels[i],full.data[i]]);
        }
        frame.data.fill(207);
        ++frames;
      }
    }
    check(jobs>0 && !presenter.error, 'No GPU masks presented');
    return {frames,jobs};
  } finally {
    m.vmodPresenter = previous;
    renderer.setGPU('off');
    presenter.release();
    reference.destroy();
  }
}
