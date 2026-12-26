r"""Pen expansion may only be reused for exactly matching input spans."""
import numpy as np
from csri import Dll
from head import head

dll = Dll()
line = head(480, 240, '') + r'Dialogue: 0,0:00:01.00,0:00:09.00,Bare,,0,0,0,,'
shape = r'{\an7\pos(70,50)\p1\1a&HFF&\bord%s%s}m 0 0 l 301 0 301 129 0 129 m %d 19 l %d 47 %d 47 %d 19'


def open_line(width, x, extra=''):
    text = shape % (width, extra, x, x, x+58, x+58)
    return dll.open((line + text + '\n').encode('utf-8-sig'), w=480, h=240)


def draw(*args, time=2.):
    sub = open_line(*args)
    try:
        return sub.draw(time, (0, 0, 0))
    finally:
        sub.close()


# These two paths have identical outer dimensions, first/last line,
# number of spans and middle. Move only the inner window.
a, b = draw(7, 30), draw(7, 184)
assert np.any(a != b)
for i in range(6):
    assert np.array_equal(draw(7, 30), a) and np.array_equal(draw(7, 184), b)
    print('ok same key, distinct interior', i)
for i in range(30):
    w = 3+.25*i
    assert np.array_equal(draw(w, 30), draw(w, 30))
    print('ok varied radius', w)
for x in (30, 184):
    for tag in (r'\t(0,5000,\bord13)',r'\blur2\t(0,4000,\xbord9\ybord6)',r'\t(0,3500,\frz7)'):
        sub = open_line(7, x, tag)
        try:
            for t in (1.41, 1., 4.35, 2.5, 1.12, 1.41, 1.12):
                assert np.array_equal(sub.draw(t, (0, 0, 0)), draw(7, x, tag, time=t)), (tag, t)
                print('ok', x, tag, t)
        finally:
            sub.close()



# Thin, widely separated bars put more spans into a few output rows than
# the average input row suggests. Compare the whole outline with batches
# small enough for the serial path. Their borders never touch.
def comb(batch):
    def bar(i):
        x = i*12
        y = 0 if i == 0 else 140
        return 'm %d %d l %d %d %d 148 %d 148' % (x, y, x+3, y, x+3, x)
    data = head(1024, 320, '')
    for lo in range(0, 80, batch):
        data += (r'Dialogue: 0,0:00:01.00,0:00:09.00,Bare,,0,0,0,,'
                 r'{\an7\pos(20,80)\p1\xbord2\ybord60\3c&H00FFFF&}')
        data += ' '.join(bar(i) for i in range(lo, lo+batch)) + '\n'
    sub = dll.open(data.encode('utf-8-sig'), w=1024, h=320)
    try:
        return sub.draw(2., (0, 0, 0))
    finally:
        sub.close()


bars = comb(80)
assert (bars[200, :, 1] > 0).sum() > 400
assert np.array_equal(bars, comb(5))
print('ok dense rows in an otherwise sparse outline')
