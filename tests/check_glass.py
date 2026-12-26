"""Compare animated glass on a nonuniform background in two CSRI builds."""
import argparse
import ctypes as C
from pathlib import Path
import random

from csri import Dll, Frame
from head import head
import numpy as np


def scene(i, rng, w, h):
    def event(tags, text=''):
        return 'Dialogue: 0,0:00:01.00,0:00:08.00,Bare,,0,0,0,,{' + tags + '}' + text + '\n'
    pick = rng.choice
    s = head(w, h, '')
    if i % 3:
        lens = pick(['', '', r'\lens(1)', r'\lens(2)', r'\lens(3)', r'\ortho'])
        s += event(r'\camera\cpos(%d,%d,-900)\ctarget(%d,%d,0)%s' % (w//2, h//2, w//2, h//2, lens))
        s += event(r'\light\ltype(ambient)\lint45\1c&HFFEEDA&')
        s += event(r'\light\lpos(123,-40,-340)\lint120\1c&HA5E7FF&')
        if i % 4:
            s += event(r'\light\lpos(171,311,280)\lint140\1c&HFF55A0&')
    n = pick([0, .01, .99, 1, 2, 3.75, 7, 12, 20, 36, 60, 155])
    tag = (r'\an5\pos(%.3f,%.3f)\1a&H%02X&\1c&H%06X&\bord%.1f\glass(%g,.6,%g,%g,48)'
           r'\frz-9\t(0,4000,\frz9)' %
           (w*rng.uniform(.22,.78), h*rng.uniform(.28,.72), rng.randrange(160), rng.randrange(1<<24),
            pick([0,0,1,3]), pick([0,8,17,36,64]), n, pick([0,7,50,100])))
    if i % 3:
        tag += r'\3d\mat(60,10,260,60,%d,%d)\fry%g' % (pick([0,40]), pick([0,24]), pick([0,-8,24]))
    if i % 8 == 0:
        tag += r'\blur3'
    if i % 7 == 0:
        tag += r'\clip(m 0 0 l %d 0 %d %d 0 %d)' % (w, w//2, h, h)
    if i % 11 == 2:
        tag += r'\group(iso)'
    if i % 2:
        s += event(tag + r'\fs105', pick(['Glass', '薄荷', 'RGB']))
    else:
        s += event(tag + r'\p1', 'm 20 0 l 190 0 b 260 0 240 150 180 150 l 0 113 85 62')
    return s.encode('utf-8-sig')


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument('old', type=Path)
    p.add_argument('new', type=Path)
    p.add_argument('--cases', type=int, default=180)
    a = p.parse_args()
    if a.old.samefile(a.new) or a.cases <= 0:
        p.error('two distinct builds and a positive number of cases required')
    dlls = [Dll(str(path)) for path in (a.old, a.new)]
    rng = random.Random(4901)
    frames, pixels = 0, 0
    for i in range(a.cases):
        w,h = rng.choice([(259,137),(416,235),(372,201),(493,285),(640,360),(255,193)])
        script = scene(i,rng,w,h)
        bg = np.random.default_rng(i).integers(0,256,(h,w,4),dtype=np.uint8)
        subs = [d.open(script,w=w,h=h) for d in dlls]
        try:
            for t in (1.03, 4.56, 2.17):
                pair = []
                for inst in subs:
                    dst = bg.copy()
                    f = Frame(0x102)
                    f.planes[0],f.strides[0] = dst.ctypes.data,w*4
                    inst.d.csri_render(inst.p,C.byref(f),t)
                    pair.append(dst)
                if not np.array_equal(*pair):
                    delta = np.abs(pair[0].astype(int)-pair[1])
                    raise AssertionError((i, t, np.count_nonzero(delta), delta.max(), script.splitlines()[-1]))
                frames += 1
                pixels += w*h
        finally:
            for inst in subs:
                inst.close()
    print('cases,frames_equal,pixels_compared')
    print(a.cases, frames, pixels, sep=',')


if __name__ == '__main__':
    main()
