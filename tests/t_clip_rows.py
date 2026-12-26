"""A large vector clipped solid agrees with independent narrow cutouts."""
import numpy as np
from csri import Dll
from head import head

W, H = 541, 257
dll = Dll()
path = r'\clip(m 99 40 l 369 16 499 215 222 168 34 229)'


def draw(width, tags, text):
    script = head(W, H, '')
    for x in range(0, W, width):
        row = (r'{\an5\pos(271.125,128.375)\fs144\bord6\shad3\1a&H20&\3a&H71&'
               r'\clip(%d,0,%d,%d)%s}%s' % (x, min(W, x+width), H, tags, text))
        script += 'Dialogue: 0,0:00:01.00,0:00:05.00,Bare,,0,0,0,,' + row + '\n'
    sub = dll.open(script.encode('utf-8-sig'), w=W, h=H)
    try:
        return sub.draw(1.63, (200, 21, 88))
    finally:
        sub.close()


for clip in (path, path.replace(r'\clip', r'\iclip')):
    for more in ('', r'\movevc(15,20)', r'\1a&H00&', r'\fad(1400,0)', r'\blur4', r'\frz-12'):
        for text, p in (('EDGE', ''), ('m 0 0 l 424 0 456 198 0 193', r'\p1')):
            full, strips = (draw(width, clip+more+p, text) for width in (W, 23))
            assert np.array_equal(full, strips), (clip, more, text, np.count_nonzero(full != strips))
            print('ok', clip, more, text[:4])
