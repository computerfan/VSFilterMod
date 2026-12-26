"""Rewinds followed by fast-forward, across several simulation checkpoints."""
from pathlib import Path
import numpy as np
from csri import Dll
from head import head

d = Dll()
samples = Path(__file__).resolve().parents[1] / 'docs' / 'samples'
# Recurrent red, freshly computed green, only green displayed. Restoring
# just red is enough to continue, but not to present the restored step.
mixed = (head(640, 360, '''vmoe tag check~s: on layer behind; reach = 9; sim a 1/6 every 16
vmoe formula check~s a: r = a(x, y).r * .91 + body(x, y) * .05
vmoe formula check~s a: out = rgba(r, r * (1 + sin(t / 130)), 0, 1)
vmoe formula check~s: out = rgba(1, .6, .2, a(x, y).g)
''') + r'Dialogue: 0,0:00:01.00,0:00:05.00,Bare,,0,0,0,,{\an5\pos(320,160)\1a&HFF&\~check~s()}Mix'
         + '\n').encode('utf-8-sig')
times = (1000, 1016, 1096, 1104, 1160, 1176, 1448, 1637, 1800, 2176, 2504, 2856, 3112, 3496, 3904)
for label, script in (('mixed', mixed), ('sand', (samples / 'sand.ass').read_bytes())):
    sub = d.open(script, w=512, h=288)
    try:
        frames = [sub.draw(t / 1000.) for t in times]
        assert len(set(frame.tobytes() for frame in frames)) >= 4, label + ' is static'
        for i in (0, 12, 3, 10, 14, 4, 5, 13, 1, 6, 2, 11, 8, 7, 9, 0, 14, 8):
            got = sub.draw(times[i] / 1000.)
            assert np.array_equal(frames[i], got), (label, times[i])
            print('ok', label, times[i])
    finally:
        sub.close()
