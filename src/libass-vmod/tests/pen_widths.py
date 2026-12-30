"""Check asymmetric pen rounding against an independent Win64 VSFilterMod.
Run python pen_widths.py path/to/VSFilterMod.dll path/to/libass-vmod.dll.
"""
from pathlib import Path
import sys
import numpy as np

sys.path.insert(0, str(Path(__file__).resolve().parents[3] / 'tests'))
from csri import Dll
from head import head


def draw(dll, renderer, script):
    sub = dll.open(script, renderer, 320, 1120)
    try:
        return sub.draw(0)
    finally:
        sub.close()


def main(native, sdk):
    cases = [(160, 255), (76, 4095), (380, 4095), (380, 4096), (380, 4097), (380, 4094)]
    n = 0
    for rx, ry in cases:
        for shape in ('m 0 0 l 1 0 1 1 0 1', 'm 0 0 l 3 0 5 7 2 8 0 9'):
            tags = (rf'\an7\pos(40,140)\xbord{rx/32}\ybord{ry/32}'
                    r'\1a&HFF&\3c&HFFFFFF&\p1')
            text = head(80, 280, '') + 'Dialogue: 0,0:00:00.00,0:00:03.00,Bare,,0,0,0,,{'
            script = (text + tags + '}' + shape + '\n').encode('utf-8-sig')
            a = draw(native, 'vsfiltermod_textsub', script)
            b = draw(sdk, 'libass_vmod', script)
            assert np.any(a != a[0, 0]), (rx, ry, 'blank')
            diff = np.any(a != b, axis=2)
            if diff.any():
                y, x = np.argwhere(diff)[0]
                raise AssertionError((rx, ry, shape, diff.sum(), x, y, a[y, x], b[y, x]))
            n += 1
    print('matching pen frames', n)


if __name__ == '__main__':
    main(Dll(sys.argv[1]), Dll(sys.argv[2]))
