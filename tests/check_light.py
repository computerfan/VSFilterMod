"""Compare two CSRI renderers on variable radii, positions, colours and edge cases."""
import argparse
import random
import numpy as np

from csri import Dll
from head import head


def scene(rng, i, effect):
    w, h = rng.randrange(163, 689), rng.randrange(99, 375)
    lines = []
    for j in range(1 + (i % 4 == 0) + (i % 11 == 0)):
        x, y = rng.randrange(-w//8, w*9//8), rng.randrange(-h//8, h*9//8)
        code = r'{\an5\pos(%d,%d)\fs%d\bord%d\blur%g\1c&H%06X&\1a&H%02X&' % (
            x, y, rng.randrange(30, 200), rng.randrange(0, 6), rng.choice([0, 0, 1, 4]),
            rng.randrange(1 << 24), rng.randrange(205))
        if i % 7 == 1:
            code += r'\1vc(&H1256FF&,&HFF22AB&,&HFFFF00&,&HABCDEF&)'
        if i % 5 == 2:
            code += r'\clip(3,12,%d,%d)' % (w-7, h-9)
        if effect == 'bloom':
            code += r'\bloom(%g,%g,%d,%g)' % (
                rng.choice([.5, 1, 3.5, 5, 9, 14, 24, 44, 90]),
                rng.uniform(.1, 4), rng.randrange(1, 7), rng.uniform(.1, 2.2))
        else:
            code += r'\rays(%g,%g,%g,%g,%g)' % (
                rng.uniform(.2, 4), rng.uniform(.4, 6),
                rng.choice([0, .3, .5, 1, 2.5, 3, 4, 6, 15, 62, 150, 512]),
                rng.uniform(-w, 2*w), rng.uniform(-h, 2*h))
        code += r'\t(0,2200,\frz13\1a&H33&)'
        if i % 2:
            code += r'\p1}m 0 0 l 213 0 183 99 4 99'
        else:
            code += '}LUMEN'
        lines.append('Dialogue: 0,0:00:01.00,0:00:09.00,Bare,,0,0,0,,' + code)
    data = head(w, h, '') + '\n'.join(lines) + '\n'
    return w, h, data.encode('utf-8-sig')


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument('original')
    p.add_argument('candidate')
    p.add_argument('--cases', type=int, default=160)
    p.add_argument('--effects', choices=['bloom', 'rays'], nargs='+', default=['bloom', 'rays'])
    opt = p.parse_args()
    first, second = Dll(opt.original), Dll(opt.candidate)
    for name in opt.effects:
        rng = random.Random(131)
        frames = pixels = 0
        for i in range(opt.cases):
            w, h, data = scene(rng, i, name)
            a = first.open(data, w=w, h=h)
            b = second.open(data, w=w, h=h)
            try:
                for t in (1., 2.5, 1.44):
                    bg = tuple(rng.randrange(256) for _ in range(3))
                    u, v = a.draw(t, bg), b.draw(t, bg)
                    if not np.array_equal(u, v):
                        raise AssertionError((name, i, t, np.count_nonzero(u != v), data))
                    frames += 1
                    pixels += w*h
            finally:
                a.close()
                b.close()
        print(name, frames, 'identical frames,', pixels, 'pixels', flush=True)


if __name__ == '__main__':
    main()
