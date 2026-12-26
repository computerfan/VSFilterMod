"""Solid multiborders against the general compositor in narrow clipped strips."""
import random
import numpy as np
from csri import Dll
from head import head

d = Dll()
r = random.Random(219)
full = [r'\clip(%d,0,%d,360)' % (x, min(x+21, 640)) for x in range(0,640,21)]


def draw(tags, text, xy, mask, t):
    data = head(640, 360, '')
    for clip in full if mask else ['']:
        line = r'{\an5\pos(%g,%g)%s%s}%s' % (*xy, tags, clip, text)
        data += 'Dialogue: 0,0:00:01.00,0:00:05.00,Bare,,0,0,0,,' + line + '\n'
    s = d.open(data.encode('utf-8-sig'), w=640, h=360)
    try:
        return s.draw(t, (37, 53, 197))
    finally:
        s.close()


for i in range(120):
    count = i % 4 + 1
    colours = ','.join('%.2f,&H%08X&' % (r.uniform(.05, 10), r.randrange(1 << 32)) for _ in range(count))
    tag = r'\bord%.2f\3c&H%06X&\3a&H%02X&\mbord(%s)' % (
        r.uniform(0, 11), r.randrange(1 << 24), r.randrange(256), colours)
    tag += (r'\blur3', r'\be1', r'\fad(2000,0)', r'\1a&HFF&', r'\alpha&H90&', '', r'\shad9')[i % 7]
    if i % 3:
        text = ('Edge', r'{\ko80}LEFT', '7!')[i % 3]
        tag += r'\frz%.1f\fs%d' % (r.uniform(-48, 48), r.randint(12, 109))
    else:
        tag += r'\p1'
        text = 'm 0 0 l %d 0 49 63 0 28' % (i+2)
    xy = (r.randint(-20, 660)+.375, r.randint(-4, 364)+.125)
    t = r.uniform(1.1, 2.45)
    a, b = (draw(tag, text, xy, mask, t) for mask in (False, True))
    assert np.array_equal(a, b), (i, tag, np.count_nonzero(a != b))
    print('ok', i)
