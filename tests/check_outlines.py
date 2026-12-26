"""Compare two x64 CSRI builds on changing outline geometry.
Pass --p1 when both builds include the optional lettering patches."""
import argparse
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path
import random

from head import head
from csri import Dll
import numpy as np


def run(dlls, first, count, p1):
    frames = pixels = 0
    for case in range(first, first+count):
        rng = random.Random(21517+case)
        pick = rng.choice
        w, h = pick([(640, 360), (854, 480), (1280, 720), (1599, 921), (1920, 1080)])
        rx = pick([0, 1.5, 4, 7.375, 8, 12, 14, 28, 48, 76])
        ry = rx if case % 3 else pick([0, 1.375, 9, 20, 47, 62, 80])
        a = rng.uniform(-89, 89)
        tags = (r'\an5\pos(%g,%g)\fs%g\xbord%g\ybord%g\3c&H1B289F&\3a&H21&'
                r'\frz%g\t(0,800,\frz%g)\shad%g' %
                (w/2+.375, h/2-.25, h*pick([.18, .25, .5, .77]), rx, ry, a, a+43, pick([0, 3])))
        label = pick(['ROTATE', 'THICK', 'OOOIII', '圆角文字', '空 隙', '喵！'])
        if case % 9 == 0:
            tags += r'\p1'
            pts = []
            for r in range(4):
                for c in range(9):
                    x, y = c*64+rng.randrange(16), r*84
                    pts.append('m %d %d l %d %d %d %d %d %d' %
                               (x, y, x+40, y+7, x+53, y+69, x+22, y+81))
            label = ' '.join(pts)
        if case % 5 == 0:
            tags += r'\blur3.7'
        if case % 4 == 0:
            tags += r'\clip(30,50,%d,%d)' % (w-20, h-20)
        if p1 and case % 4 == 1:
            tags += r'\mbord(5,&HFFFFFF&,7,&H8051FF&)\blur4'
        if p1 and case % 5 == 2:
            tags += r'\stagger(pop,60,400,32)'
        script = (head(w,h,'') + r'Dialogue: 0,0:00:00.00,0:00:02.00,Bare,,0,0,0,,{' +
                  tags + '}' + label + '\n').encode('utf-8-sig')
        a, b = (d.open(script, w=w, h=h) for d in dlls)
        try:
            for time in (.16, .79, .41):
                ref, test = a.draw(time), b.draw(time)
                if not np.array_equal(ref, test):
                    delta = np.abs(ref.astype(np.int16)-test)
                    raise AssertionError((case, time, delta.max(), np.count_nonzero(delta), tags, label))
                pixels += w*h
                frames += 1
        finally:
            a.close()
            b.close()
    return frames, pixels


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument('before', type=Path)
    p.add_argument('after', type=Path)
    p.add_argument('--cases', type=int, default=96)
    p.add_argument('--threads', type=int, default=2)
    p.add_argument('--p1', action='store_true')
    a = p.parse_args()
    if a.before.samefile(a.after) or a.cases < 1 or not 1 <= a.threads <= 16:
        p.error('different DLLs, positive cases and 1..16 threads required')
    dlls = [Dll(str(d)) for d in (a.before, a.after)]
    with ThreadPoolExecutor(max_workers=a.threads) as pool:
        jobs = []
        for k in range(a.threads):
            start = k*a.cases//a.threads
            size = (k+1)*a.cases//a.threads-start
            jobs.append(pool.submit(run, dlls, start, size, a.p1))
        frames, pixels = map(sum, zip(*(j.result() for j in jobs)))
    print('cases,threads,p1,frames_equal,pixels_compared')
    print(a.cases, a.threads, a.p1, frames, pixels, sep=',')


if __name__ == '__main__':
    main()
