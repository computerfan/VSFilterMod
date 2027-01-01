r"""A reused \t must look exactly like a fresh parse, in either seek direction."""
import numpy as np

from csri import Dll
from head import head


dll = Dll()
W, H = 480, 180
square = 'm 0 0 l 193 0 193 64 0 64'
move = r'\move(141,71,297,123,125,3540)'
colors = (r'\1c&H804400&\1a&H30&\3c&H22FF00&\bord6\shad3'
          r'\t(120,2317,2.3,\1c&H12F934&\3c&HFF80A5&\3a&H70&)'
          r'\t(1145,2713,\c&HCC9933&\1a&HA0&\4a&H40&)')
tests = [
    '{' + move + colors + r'\p1}' + square,
    r'{\pos(225,85)\fs77\blur2.8\fad(300,340)' + colors + '}TEST',
    r'{\bord6\shad4\t(0,4000,\alpha&HE0&)\t(2,\3a&H60&\4c&H108AFF&)}Alpha',
    r'{\pos(240,90)\t(\1c&HFF8800&)}PRISM',
    r'{\an7\move(94,20,271,92)\t(1.6,\1a&HE0&)\p1}' + square,
    # Ineligible cases keep their full parse. The second override or later
    # reset must not accidentally reuse a cached value from the first.
    r'{\pos(225,90)' + colors + r'\1c&HFF9011&}STATIC',
    r'{\pos(225,90)' + colors + r'}A{\r\1c&HFF9011&}B',
    r'{\pos(215,90)' + colors + r'\t(0,2000,\frz40\bord9)}TURN',
    r'{\pos(215,90)\1vc(&H00FF00&,&HFF0000&,&HFFFFFF&,&H0000FF&)' + colors + '}VC',
    r'{\pos(215,90)\t(0,2000,\1c&HFF8800&@160)}LIGHT',
    r'{\pos(215,90)\c&H118822&\t(0,2000,\1c)}RESET',
    r'{\pos(215,90)' + colors + r'\t(0,2300,\clip(50,0,430,180))}Clip',
    r'{\pos(215,90)' + colors + r'}Two Words',
    r'{\pos(215,90)\embolden(5,-1)' + colors + r'}Weight',
    r'{\pos(215,90)' + colors + r'\t(0,2000,\embolden(6))}Weight',
    # A fade with a curve, and another transform behind the first letters
    r'{\pos(150,90)\alpha&H20&\blur2\t(0,2500,\alpha&HE0&\~vmoe~curve(ease))}Pulse',
    r'{\pos(150,90)\alpha&H20&\blur2\t(0,2500,\alpha&HE0&\~vmoe~curve(ease))}A{\t()}B',
    r'{\pos(150,90)\1a&H20&\blur2\t(0,2500,\1a&HE0&\~vmoe~curve(p))}A{\t(0,900,)}B',
    r'{\pos(150,90)\alpha&H20&\blur2\t(0,2500,\alpha&HE0&\~vmoe~curve(p))}A{\t(0,3000,\fs50)}B',
]


for i, body in enumerate(tests):
    ass = (head(W, H, '') + 'Dialogue: 0,0:00:01.00,0:00:09.00,Bare,,0,0,0,,' +
           body + '\n').encode('utf-8-sig')
    reused = dll.open(ass, w=W, h=H)
    try:
        for time in (1.01, 1.4, 3.68, 2.27, 8.91, 1.4, 1.4, 4.13):
            reference = dll.open(ass, w=W, h=H)
            try:
                expected = reference.draw(time)
            finally:
                reference.close()
            actual = reused.draw(time)
            assert np.array_equal(actual, expected), (i, time, np.count_nonzero(actual != expected))
            print('ok repaint', i, time)
    finally:
        reused.close()
