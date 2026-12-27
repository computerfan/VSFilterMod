"""Motion blur CSRI benchmark. Set VSFILTERMOD_DLL and put tests on PYTHONPATH."""
import ctypes as C, time, sys, statistics as st, csv, random, hashlib
from pathlib import Path
import numpy as np
from csri import Dll, Frame

W,H=1920,1080

header=r"""[Script Info]
ScriptType: v4.00+
VmoeASS: 1.1
VideoFPS: 25
PlayResX: 1920
PlayResY: 1080
WrapStyle: 2
ScaledBorderAndShadow: yes

[V4+ Styles]
Format: Name, Fontname, Fontsize, PrimaryColour, SecondaryColour, OutlineColour, BackColour, Bold, Italic, Underline, StrikeOut, ScaleX, ScaleY, Spacing, Angle, BorderStyle, Outline, Shadow, Alignment, MarginL, MarginR, MarginV, Encoding
Style: Default,Arial,20,&H00FFFFFF,&H000000FF,&H00000000,&H00000000,0,0,0,0,100,100,0,0,1,0,0,7,0,0,0,1

[Events]
Format: Layer, Start, End, Style, Name, MarginL, MarginR, MarginV, Effect, Text
"""
def make(n):
    rng=random.Random(32191)
    lines=[]
    colors=['60C5FF','FFDB53','FF6DCA','FFFFFF']
    for i in range(n):
        x,y=rng.randint(380,1535),rng.randint(260,815)
        dx,dy=rng.randint(-360,360),rng.randint(-240,240)
        if abs(dx)+abs(dy)<120:dx+=150 if dx>=0 else -150
        lines.append(r'Dialogue: 0,0:00:00.00,0:00:01.00,Default,,0,0,0,,{\move(%s,%s,%s,%s)\1c&H%s&\1a&H18&\t(\1a&H80&)\p1}m 0 0 l 3 0 3 3 0 3'%(x-dx,y-dy,x+dx,y+dy,colors[i%4]))
    return (header+'\n'.join(lines)+'\n').encode('utf-8-sig')

def run(dll,src,angles,seq):
    buf=np.empty((H,W,4),np.uint8)
    frame=Frame(0x102);frame.planes[0]=buf.ctypes.data;frame.strides[0]=W*4
    tracks={}
    data={a:[] for a in angles}
    for a in angles:
        script=src.replace(b'{\\move',b'{\\motionblur(%d)\\move'%a) if a else src
        t=time.perf_counter_ns()
        tracks[a]=dll.open(script,None,W,H)
        data[a].append((time.perf_counter_ns()-t)/1e6)
    # Rotate first renderer every frame, preserving playback order for each.
    for j,i in enumerate(seq):
        k=j%len(angles)
        for a in angles[k:]+angles[:k]:
            buf.fill(0)
            t=time.perf_counter_ns()
            dll.d.csri_render(tracks[a].p,C.byref(frame),i/25.)
            data[a].append((time.perf_counter_ns()-t)/1e6)
            if j==len(seq)-1:
                assert buf[:,:,:3].any()
                data[a].append(hashlib.sha256(buf).hexdigest()[:16])
    for s in tracks.values():s.close()
    return data

if __name__=='__main__':
    dll=Dll()
    dst=Path(sys.argv[1])
    rounds=int(sys.argv[2])
    with dst.open('w',newline='') as f:
        wr=csv.writer(f);wr.writerow(['case','angle','run','load','first','median','p95','mean','fps','last_hash','frames_ms'])
        for case in sys.argv[3:]:
            art=case.endswith('.ass')
            src=Path(case).read_bytes() if art else make(int(case))
            seq=list(range(48,68) if art else range(2,22))
            print(case,src.count(b'{\\move'),flush=True)
            for r in range(rounds):
                angles=([0,180,360],[180,360,0],[360,0,180])[r%3]
                result=run(dll,src,angles,seq)
                for a,v in result.items():
                    ms=v[3:-1]
                    metrics=[v[0],v[1],st.median(ms),np.percentile(ms,95),st.mean(ms),1000/st.mean(ms)]
                    row=[Path(case).stem,a,r]+[round(float(x),3) for x in metrics]+[v[-1]]
                    print(*row,flush=True)
                    wr.writerow(row+[' '.join('%.4f'%x for x in v[1:-1])]);f.flush()
