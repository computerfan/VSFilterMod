"""Compare two native CSRI builds on the same ASS, checking every output byte.

python tests/bench_particles.py old.dll new.dll [--count 50000] [--frames 12] [--runs 3]
"""
import argparse
import ctypes as C
from pathlib import Path
import random
import time

import numpy as np
from csri import Dll, Frame

W,H = 1920,1080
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
    rng=random.Random(492181)
    rows=[]
    for i in range(n):
        x,y=rng.randrange(120,W-120),rng.randrange(100,H-100)
        x1,y1=x+rng.randrange(-99,100),y+rng.randrange(-80,81)
        start=10*(i%25)
        tint=rng.getrandbits(24)
        rows.append((r'Dialogue: 0,0:00:00.00,0:00:03.00,Default,,0,0,0,fx,'
                     r'{\move(%d,%d,%d,%d)\fscx180\fscy180\1c&H%06X&\3c&HFFD194&'
                     r'\1a&H38&\4a&H90&\bord0.5\blur1.5\shad0.5\t(%d,2600,\fscx70\fscy95\shad2.5)'
                     r'\t(100,2700,\3c&H9966FF&)\p1}m 0 0 l 2 0 2 2 0 2 0 0')%(x,y,x1,y1,tint,start))
    return (header+'\n'.join(rows)+'\n').encode('utf-8-sig')


def compare(dlls, src, run, times):
    tracks = [None, None]
    frames = [Frame(0x102) for _ in dlls]
    pixels = [np.empty((H,W,4),np.uint8) for _ in dlls]
    for frame, buf in zip(frames,pixels):
        frame.planes[0] = buf.ctypes.data
        frame.strides[0] = W*4
    ms = np.empty((len(times)+1,2))
    try:
        for i in (run%2, 1-run%2):
            start = time.perf_counter_ns()
            tracks[i] = dlls[i].open(src,None,W,H)
            ms[0,i] = (time.perf_counter_ns()-start)/1e6
        for j,t in enumerate(times):
            first = (j+run)%2
            for i in (first,1-first):
                pixels[i].fill((47+j+17*run)%256)
                tr, frame = tracks[i], C.byref(frames[i])
                start = time.perf_counter_ns()
                tr.d.csri_render(tr.p,frame,t/1000.)
                ms[1+j,i] = (time.perf_counter_ns()-start)/1e6
            if not np.array_equal(*pixels):
                raise RuntimeError('Different pixels at %d ms (run %d)' % (t,run))
            if j == 0 and not np.ptp(pixels[0][:,:,:3]):
                raise RuntimeError('Empty first frame')
    finally:
        for track in tracks:
            if track:
                track.close()
    return ms

if __name__ == '__main__':
    cli = argparse.ArgumentParser(description=__doc__)
    cli.add_argument('before',type=Path)
    cli.add_argument('after',type=Path)
    cli.add_argument('--count',type=int,default=50000)
    cli.add_argument('--frames',type=int,default=12,choices=range(3,66),metavar='3..65')
    cli.add_argument('--runs',type=int,default=3)
    cli.add_argument('--shutter',type=int,help='only for two DLLs that both support line motion blur')
    args = cli.parse_args()
    if args.count < 1 or args.runs < 1:
        cli.error('count and runs must be positive')
    dlls = [Dll(str(path.resolve())) for path in (args.before,args.after)]
    if dlls[0].d._handle == dlls[1].d._handle:
        cli.error('supply two different builds')
    src = make(args.count)
    if args.shutter is not None:
        src = src.replace(rb'{\move',rb'{\motionblur(%d)\move' % args.shutter)
    times = [400+40*i for i in range(args.frames)] + [2170,260,1540]
    ms = np.array([compare(dlls,src,r,times) for r in range(args.runs)])
    print('%d identical frames at 1920x1080, before / after (ms)' % (len(times)*args.runs))
    for label,group in [('open',ms[:,0]),('first',ms[:,1]),('steady',ms[:,3:1+args.frames]),('seek',ms[:,-3:])]:
        p50,p95 = np.percentile(group.reshape(-1,2),[50,95],axis=0)
        print('%-8s median %8.2f / %8.2f   p95 %8.2f / %8.2f' % (label,*p50,*p95))
