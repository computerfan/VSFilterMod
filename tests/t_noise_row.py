r"""Compare one wide \1noise with narrow, independently clipped scalar strips."""
import numpy as np

from csri import Dll
from head import head


d = Dll()
W, H = 643, 77
stops = '&H207F23FF&,&HFEFF11&,&H77E64000&,&H813370&'


def render(tags, strips, text):
    events = ''.join(
        r'Dialogue: 0,0:00:01.00,0:00:09.00,Bare,,0,0,0,,'
        r'{\an7\pos(-11,-9)\clip(%d,0,%d,%d)%s}%s' % (a, b, H, tags, text) + '\n'
        for a, b in strips)
    sub = d.open((head(W, H, '') + events).encode('utf-8-sig'), w=W, h=H)
    try:
        return [sub.draw(t) for t in (1.08, 3.42, 2.0)]
    finally:
        sub.close()


for n, params in enumerate((
    '900,0,1,4,0.35,1.25,1,0,0,100,0',
    '40,0.07,6,-7,0,1.3,1,0,36,92,32',
    '119,-1,2,0,0.4,0.9,0,1,133,-130,-764',
    '192,0,4,9,-0.25,2.4,1,1,15,200,345',
    '84,0.1,1,4,0,1,0,0,0,100,0',
    '61,0.47,3,412,0.2,3.1,1,0,-60,0,10',
    '180,0.5,2,9,0.1,0.4,0,0,-13,80,-77',
    # Neighbouring lanes cross cells. Fine scales, warped stripes,
    # reversed stretch and the old scalar threshold must agree.
    '.5,.31,6,-37,1.2,1.7,1,1,43,125,0',
    '3,.2,4,18,-.47,1.4,0,0,132,-35,3',
    '12,.7,6,3,.85,1.4,1,0,62,121,13',
    '39.99,.2,2,0,0,1.0,1,1,19,100,0',
    '53,.22,2,4,.75,1.1,1,2,18,100,270',
    '117,.4,3,21,0,1.3,1,2,0,100,330',
)):
    tags = r'\1noise(%s,%s)\1a&H20&\fad(170,0)' % (params, stops)
    if n == 0:
        tags += r'\t(0,3700,\1noise(900,0,1,4,0.35,1.25,1,0,0,100,131))'
    if n == 6:
        text = 'WIDE LETTERS'
    else:
        tags += r'\p1'
        text = 'm 0 0 l 695 0 695 99 0 99'
    full = render(tags, [(3, W - 5)], text)
    strips = render(tags, [(a, min(a + 83, W - 5)) for a in range(3, W - 5, 83)], text)
    for i, (actual, expected) in enumerate(zip(full, strips)):
        assert np.ptp(actual[:, 3:-5, 1]) > 0
        assert np.array_equal(actual, expected), (n, i, np.count_nonzero(actual != expected))
        print('ok noise', n, i)
