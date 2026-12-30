"""Differential test of glass slopes over a padded, textured video surface.
Usage: python -B tests/glass_rows.py official.dll native.dll [libass-vmod.dll]
"""
import ctypes as C
import sys
import numpy as np
from csri import Dll, Frame
from head import head


def frame(dll, name, src, bg, reverse, time):
    h, w = bg.shape[:2]
    padded = np.full((h + 2, w + 9, 4), 37, np.uint8)
    view = padded[1:-1, 4:-5]
    if reverse:
        view = view[::-1]
    view[:] = bg
    sub = dll.open(src, name, w, h)
    try:
        f = Frame(0x102)
        f.planes[0] = view.ctypes.data
        f.strides[0] = view.strides[0]
        sub.d.csri_render(sub.p, C.byref(f), time)
    finally:
        sub.close()
    assert np.all(padded[:, :4] == 37) and np.all(padded[:, -5:] == 37)
    assert np.all(padded[[0, -1]] == 37)
    return view


def main(paths):
    names = ['vsfiltermod_textsub', 'vsfiltermod_textsub', 'libass_vmod']
    assert 2 <= len(paths) <= 3
    builds = [(Dll(path), name) for path, name in zip(paths, names)]
    rng = np.random.default_rng(953)
    pairs = visible = 0
    for h in (3, 4, 7, 15, 16, 17, 31, 32, 33, 49, 87, 217, 279):
        w = 437
        base = head(w, h, '') + 'Dialogue: 0,0:00:00.00,0:00:03.00,Bare,,0,0,0,,'
        bg = rng.integers(0, 256, (h, w, 4), np.uint8)
        for style in (r'\glass(35)', r'\glass(-17,65,0,29)\1c&H5571EE&\frz-11',
                      r'\glass(20,90,5)\blur1.5', r'\glass(8)\1a&H20&\be2\bord3'):
            row = (r'{\an7\pos(-3,-1)\p1' + style +
                   r'}m 0 0 l 424 0 437 36 349 286 56 276 1 75')
            src = (base + row + '\n').encode('utf-8-sig')
            for flip in (False, True):
                out = [frame(d, name, src, bg, flip, 1.13) for d, name in builds]
                visible += not np.array_equal(out[0], bg)
                for k, got in enumerate(out[1:], 1):
                    if not np.array_equal(out[0], got):
                        y, x, c = np.argwhere(got != out[0])[0]
                        raise AssertionError((paths[k], h, style, flip, x, y, c, out[0][y, x], got[y, x]))
                    pairs += 1
    assert visible >= 90, visible
    print('matching glass frames', pairs, 'visible references', visible)


if __name__ == '__main__':
    main(sys.argv[1:])
