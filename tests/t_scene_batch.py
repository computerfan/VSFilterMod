r"""A plain batch can be followed by groups and masks at the same entry count."""
import numpy as np

from csri import Dll
from head import head


W, H = 400, 180
d = Dll()
header = head(W, H, '')


def square(x, y, color, tags='', w=20, h=20):
    return (r'{\an7\pos(%d,%d)\p1\1c&H%06X&%s}m 0 0 l %d 0 %d %d 0 %d' %
            (x, y, color, tags, w, w, h, h))


def batch(which):
    items = [(i % 3, square(i % 16 * 24, i // 16 * 24, 0x642D0D + i))
             for i in range(80)]
    # Input order and layer order are different. The mask provider is last.
    if which == 1:
        items.extend([(4, square(15, 127, 0x00ff00, r'\mask(q)', 300, 42)),
                      (3, square(15, 127, 0xff0000, '', 300, 42)),
                      (6, square(35, 129, 0xffffff, r'\group(q,hide)', 70, 38))])
    else:
        items.extend([(4, square(15, 127, 0x0000ff, '', 300, 42)),
                      (3, square(15, 127, 0xff0000, '', 300, 42)),
                      (6, square(350, 129, 0xffffff))])
    return items


def check(picture, which):
    assert tuple(picture[152, 52, :3]) == ((0, 255, 0) if which else (0, 0, 255))
    assert tuple(picture[152, 222, :3]) == ((255, 0, 0) if which else (0, 0, 255))
    assert np.all(picture[10, 10, :3] == (100, 45, 13))
    print('ok scene batch', which)


events = ''.join('Dialogue: %d,0:00:0%d.00,0:00:0%d.00,Bare,,0,0,0,,%s\n' %
                 (layer, a, a+1, body)
                 for a in (1, 2, 3) for layer, body in batch(int(a == 2)))
sub = d.open((header + events).encode('utf-8-sig'), w=W, h=H)
try:
    for a in (1, 2, 3, 2, 1, 3, 2):
        check(sub.draw(a + 0.1), int(a == 2))
finally:
    sub.close()

# The same entries are replaced when a Matroska track is flushed and repopulated.
s = d.stream(header.encode('utf-8-sig'), w=W, h=H)
try:
    for which in (0, 1, 0):
        s.discard()
        for i, (layer, body) in enumerate(batch(which)):
            s.push(('%d,%d,Bare,,0,0,0,,%s' % (i, layer, body)).encode(), 1., 4.)
        check(s.draw(1.5), which)
finally:
    s.close()
