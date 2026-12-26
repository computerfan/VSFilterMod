r"""Check reduced ray grids on odd-sized frames and across backward seeks."""
import numpy as np
from csri import Dll
from head import head

dll = Dll()
line = (head(640, 360, '') + r'Dialogue: 0,0:00:01.00,0:00:08.00,Bare,,0,0,0,,'
        r'{\an5\pos(320,180)\fs118\1c&H2BCDFF&\rays(2.2,2.4,3,85,53)'
        r'\t(0,2200,\rays(2.2,2.4,3,641,309))}LIGHT' + '\n').encode('utf-8-sig')
for w, h in ((321, 189), (903, 617), (1381, 829), (2119, 1143)):
    sub = dll.open(line, w=w, h=h)
    try:
        for t in (1., 2.19, 3.25, 1.75, 1.):
            base = dll.open(line, w=w, h=h)
            try:
                assert np.array_equal(sub.draw(t), base.draw(t))
                print('ok', w, h, t)
            finally:
                base.close()
    finally:
        sub.close()
