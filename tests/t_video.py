"""Each video() reader sees the picture at its own place in the draw order."""
import ctypes as C

import numpy as np

from csri import Dll, Fmt, Frame
from head import head, T


def box(x, tags):
    return (r'Dialogue: 0,0:00:01.00,0:00:09.00,Bare,,0,0,0,,{\an7\pos(%d,32)\p1%s}'
            r'm 0 0 l 64 0 64 64 0 64' % (x, tags)) + '\n'


# Read a patch outside the first box. Each successive reader changes the colour
# of that patch. The next line has to see all four operations on the first line.
tags = (T('on layer behind', 'out = video(x + 128, y + 32)', name='my~back') +
        T('on fill', 'c = video(x, y); out = rgba(c.g, c.b, c.r, 1)', name='my~turn') +
        T('on layer over', 'c = video(x, y); out = rgba(1 - c.r, 1 - c.g, 1 - c.b, 1)', name='my~neg') +
        T('on layer over', 'c = video(x, y); out = rgba(c.b, c.g, c.r, 1)', name='my~swap') +
        T('on fill', 'out = video(x - 128, y)', name='my~copy'))
script = (head(256, 144, tags) +
          box(32, r'\~my~back()\~my~turn()\~my~neg()\~my~swap()') +
          box(160, r'\~my~copy()')).encode('utf-8-sig')


def check(sub, scale, when, seed, flip):
    # Reconfigure one instance across the small/large block and parallel copy thresholds.
    w, h = 256 * scale, 144 * scale
    assert sub.d.csri_request_fmt(sub.p, Fmt(0x102, w, h)) == 0
    storage = np.full((h, w + 7, 4), 255, np.uint8)
    a = storage[::-1, :w] if flip else storage[:, :w]
    a[..., 0] = (np.arange(w) + seed) % 256
    a[..., 1] = (np.arange(h)[:, None] + 2 * seed) % 256
    a[..., 2] = seed
    # Check the interiors, away from antialiased edges. The channels here are BGR.
    rows = slice(36 * scale, 92 * scale)
    cols = slice(164 * scale, 220 * scale)
    expected = 255 - a[68 * scale:124 * scale, cols, :3][..., [1, 0, 2]]
    frame = Frame(0x102)
    frame.planes[0], frame.strides[0] = a.ctypes.data, a.strides[0]
    sub.d.csri_render(sub.p, C.byref(frame), when)
    for name, x in (('layers and fill', 36), ('next line', 164)):
        got = a[rows, x * scale:(x + 56) * scale, :3]
        error = np.abs(got.astype(int) - expected).max()
        print('video() %s at %dx, frame %d' % (name, scale, seed),
              'ok' if error <= 1 else 'WRONG', 'max delta', error)
    print('row padding', 'ok' if np.all(storage[:, w:] == 255) else 'WRONG')


dll = Dll()
sub = dll.open(script, w=256, h=144)
try:
    # Repeat a timestamp on different input pictures, then seek and resize.
    for args in [(1, 2.0, 20, False), (1, 2.0, 91, True), (4, 3.0, 61, False),
                 (2, 1.2, 73, True), (4, 2.0, 83, True), (1, 3.1, 55, False)]:
        check(sub, *args)
finally:
    sub.close()
