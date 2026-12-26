"""Compare the normal layer with disjoint single-column crops (scalar path)."""
import numpy as np
from csri import Dll
from head import head, T

d = Dll()
formula = T('on layer over', 'out = rgba(x/27-1,fract(x*.13+y*.43),y/41,fract(x*.1875+y*.125)*1.8-.35)')
source = head(128, 80, formula)


def draw(clips, fade, back):
    script = source + ''.join(r'Dialogue: 0,0:00:01.00,0:00:06.00,Bare,,0,0,0,,'
                              r'{\an7\pos(3,8)\p1\1a&HFF&\~my~a()%s%s}m 0 0 l 120 0 120 52 0 52' %
                              (fade, clip) + '\n' for clip in clips)
    sub = d.open(script.encode('utf-8-sig'), w=128, h=80)
    try:
        return sub.draw(2., back).copy()
    finally:
        sub.close()


for back in ((17, 244, 129), (0, 0, 0), (255, 255, 255)):
    for fade in ('', r'\fad(2200,0)'):
        for left, right in ((0,128), (11,76), (4,52), (17,59), (25,90)):
            clips = lambda x, end: r'\clip(%d,0,%d,80)' % (x, end)
            a = draw([clips(left,right)], fade, back)
            b = draw([clips(x,x+1) for x in range(left,right)], fade, back)
            assert a[13:45,26:46,:3].std() > 5
            assert np.array_equal(a,b), (back, fade, left, right, np.sum(a != b))
            print('ok', back, fade, left, right)
