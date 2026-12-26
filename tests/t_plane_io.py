"""A single requested plane and an aligned read spanning either end of a row."""
import numpy as np
from csri import Dll
from head import head

d = Dll()


def frame(channel, dx, dy, w):
    pos = 'x + (%g), y + (%g)' % (dx, dy)
    decl = 'vmoe tag io~a: on layer over; reach = 24'
    if channel is None:
        decl += '\n'
        v = 'body(%s)' % pos
    else:
        values = ['0', '0', '0', '0']
        values['rgba'.index(channel)] = 'body(x, y)'
        decl += '; pass a 1\nvmoe formula io~a a: out = rgba(' + ','.join(values) + ')\n'
        v = 'a(%s).%s' % (pos, channel)
    decl += 'vmoe formula io~a: out = rgba(1,0.25,0.7,%s)\n' % v
    text = (head(640, 360, decl) + r'Dialogue: 0,0:00:01.00,0:00:05.00,Bare,,0,0,0,,'
            r'{\an7\pos(60,80)\1a&HFF&\~io~a()\p1}m 0 0 l %d 0 %d 95 0 95' % (w, w) + '\n')
    sub = d.open(text.encode('utf-8-sig'), w=640, h=360)
    try:
        return sub.draw(2., (0, 0, 0))
    finally:
        sub.close()


for w in (9, 77, 123, 128, 391):
    for dx, dy in ((0, 0), (1, 0), (-1, 0), (-99, 8), (126, 3), (15.5, -7.25), (-550, 1), (550, 0)):
        expected = frame(None, dx, dy, w)
        if dx == 0:
            assert expected[..., 2].max() > 240
        for c in 'rgba':
            assert np.array_equal(frame(c, dx, dy, w), expected), (w, dx, dy, c)
            print('ok', w, dx, dy, c)
