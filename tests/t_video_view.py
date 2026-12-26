"""Overlapping reads must not pick up the writes of an earlier run or worker."""
import ctypes as C

import numpy as np

from csri import Dll, Frame
from head import head, T


dll = Dll()
w, h = 960, 540
poly = 'm 0 0 l 384 0 384 176 0 176'
cut = r'\iclip(288,150,332,225)'
vector = r'\clip(m 222 114 l 490 114 490 256 222 256)'


def draw(target, tags, shift, pad, flip):
    dx, dy = shift
    src = T(target, 'c = video(x - %d, y - %d); out = rgba(c.g, c.b, c.r, 1)' % shift)
    line = (r'Dialogue: 0,0:00:01.00,0:00:09.00,Bare,,0,0,0,,'
            r'{\an7\pos(160,96)\p1\~my~a()%s}%s' % (tags, poly))
    sub = dll.open((head(w, h, src) + line + '\n').encode('utf-8-sig'), w=w, h=h)
    try:
        storage = np.full((h, w * 4 + pad), 219, dtype=np.uint8)
        img = storage[:, :w * 4].reshape(h, w, 4)
        if flip:
            img = img[::-1]
        frame = Frame(0x102)
        frame.planes[0], frame.strides[0] = img.ctypes.data, img.strides[0]
        # Probe on both sides of the cut and across the 128-pixel run boundary.
        for seed in (3, 73):
            img[..., :3] = np.random.default_rng(seed).integers(0, 256, (h, w, 3), dtype=np.uint8)
            img[..., 3] = 255
            expected = img[130-dy:250-dy, 240-dx:465-dx, :3][..., [2, 0, 1]]
            hole = img[165:210, 300:320].copy()
            sub.d.csri_render(sub.p, C.byref(frame), 1.2)
            for lo, hi in [(240, 280), (348, 465)]:
                delta = img[130:250, lo:hi, :3].astype(int) - expected[:, lo-240:hi-240]
                assert np.abs(delta).max() <= 1, (target, tags, shift, pad, flip, delta[0, 0])
            if cut in tags:
                assert np.array_equal(hole, img[165:210, 300:320])
            assert np.all(storage[:, w * 4:] == 219)
            print('ok', target, tags, shift, pad, flip, seed)
    finally:
        sub.close()


for target in ('on fill', 'on layer over'):
    # An invisible body keeps the layer's input equal to the video.
    base = '' if target == 'on fill' else r'\1a&HFF&'
    for clip in ('', cut, vector):
        draw(target, base + clip, (128, 27), 12, False)
    for pad, flip in [(0, True), (9, False), (32, False)]:
        draw(target, base, (61, 41), pad, flip)
    draw(target, base + r'\group(view)', (128, 27), 0, False)

# The first part of the fill looks into the shadow/outline of the same word.
draw('on fill', r'\bord20\shad8', (94, 42), 0, False)
