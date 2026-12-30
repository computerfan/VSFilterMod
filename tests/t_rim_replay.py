r"""Check animated outline reuse across seeks, resizes and reopened scripts.

The control paint excludes column zero, well outside every shape. A nontrivial
clip prevents viewport reuse and exercises the ordinary outline path instead.
"""
import numpy as np

from csri import Dll
from head import head


CIRCLE = ('m 400 0 b 621 0 800 179 800 400 800 621 621 800 400 800 '
          '179 800 0 621 0 400 0 179 179 0 400 0')
INK = r'\an5\pos(831.125,347.625)\bord7\1a&HFF&\3c&HFEBA35&'
GROW = r'\fscx74\fscy72\t(0,2400,\fscx125\fscy122\bord12)'
CASES = [
    ('circle', INK, CIRCLE),
    ('new colour', INK.replace('FEBA35', '1E62AF'), CIRCLE),
    ('phase', INK.replace('831.125', '831.25'), CIRCLE),
    ('shift', INK.replace('831.125', '833.125'), CIRCLE),
    ('other control', INK, CIRCLE.replace('621 0', '629 0', 1)),
    ('other pen', INK.replace('bord7', 'bord5.125'), CIRCLE),
    ('asymmetric', INK + r'\ybord2', CIRCLE),
    ('fill', INK + r'\1a&H52&', CIRCLE),
    ('shadow', INK + r'\shad4', CIRCLE),
    ('blur', INK + r'\blur2.5', CIRCLE),
    ('hole', INK, CIRCLE + ' m 100 400 l 400 700 700 400 400 100'),
    ('circle again', INK, CIRCLE),
]


def source(ink, shape, control):
    clip = r'\clip(1,0,1440,810)' if control else ''
    text = head(1440, 810, '') + 'Dialogue: 0,0:00:00.00,0:00:04.00,Bare,,0,0,0,,'
    text += '{' + ink + GROW + clip + r'\p1}' + shape + '\n'
    return text.encode('utf-8-sig')


def main():
    dll = Dll()
    for name, ink, shape in CASES:
        for width, height in [(1440, 810), (1153, 649)]:
            scripts = [dll.open(source(ink, shape, control), w=width, h=height)
                       for control in (False, True)]
            try:
                for time in (0.24, 1.77, 0.24, 2.31, 1.77, 0.24, 2.31, 1.77):
                    live, control = [s.draw(time) for s in scripts]
                    assert np.any(control[:, :, 0] != 64), (name, 'no visible ink')
                    assert np.all(control[:, :6, 0] == 64), (name, 'clipped control')
                    assert np.array_equal(live, control), (name, width, height, time)
            finally:
                for script in scripts:
                    script.close()
        print('ok', name)


if __name__ == '__main__':
    main()
