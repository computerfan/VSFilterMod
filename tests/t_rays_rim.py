r"""The edge of \rays is a square erosion, with zeros outside the coverage box."""
import numpy as np
from csri import Dll
from head import head

dll = Dll()
line = head(480, 240, '') + r'Dialogue: 0,0:00:01.00,0:00:09.00,Bare,,0,0,0,,'
rect = r'{\an7\pos(111,79)\p1%s}m 0 0 l 197 0 197 40 0 40'


def create(edge, gain, shape=rect):
    tags = r'\rays(1.8,%g,%g,54,81)' % (gain, edge)
    return dll.open((line + shape % tags + '\n').encode('utf-8-sig'), w=480, h=240)


def draw(*args):
    sub = create(*args)
    try:
        return sub.draw(2.)
    finally:
        sub.close()


for s in (rect, rect.replace('111,79', '-32,55'), rect.replace('197', '22'),
          r'{\an5\pos(240,120)\fs48\bord3\blur1.5%s}LIGHT'):
    whole = draw(0, 2, s)
    # A radius that exceeds the inscribed square covers the whole face.
    # Adjust the strength to cancel the original 1/radius normalization.
    for r in (64, 128, 512, 4096):
        assert np.array_equal(draw(r, r*.5, s), whole)
        print('ok full coverage', r)
assert np.array_equal(draw(20, 10), draw(0, 2))
assert not np.array_equal(draw(19, 9.5), draw(0, 2))
print('ok exact boundary')
for width in (1, 2, 7, 8, 9, 14, 15, 16, 17, 31, 32, 33, 60, 89):
    shape = rect.replace('197', str(width))
    a = draw(3, 3, shape)
    draw(8, 8)
    assert np.array_equal(a, draw(3, 3, shape))
    print('ok reused scratch', width)
