"""Group opacity and colour channels against the scalar compositor."""
from csri import Dll
from head import head
import numpy as np

dll = Dll()
W, H = 371, 211
matte = (r'{\an7\pos(12,18)\group(m,hide)\blur7\1a&H14&'
         r'\1vc(&H2010F0&,&HE04020&,&H20D060&,&HF0E0A0&)\p1}'
         r'm 0 0 l 329 6 297 191 12 167')
shape = r'm 0 0 l 361 0 341 191 22 171'


def draw(spec, modifier, label, width):
    def event(tag):
        return 'Dialogue: 0,0:00:01.00,0:00:05.00,Bare,,0,0,0,,' + tag + '\n'
    data = head(W, H, '') + event(matte)
    for x in range(0, W, width):
        data += event(r'{\an5\pos(183.375,107.125)\fs96\bord3\shad4\1a&H21&\3a&H61&'
                      r'\1c&H9F5FCA&\3c&HFFE012&\mask(m,%s)\clip(%d,0,%d,%d)%s}%s' %
                      (spec, x, min(W, x+width), H, modifier, label))
    inst = dll.open(data.encode('utf-8-sig'), w=W, h=H)
    try:
        return inst.draw(1.33, (93, 28, 31))
    finally:
        inst.close()


for channel in ('a', 'r', 'g', 'b', 'l', 'rgb'):
    for levels in ('', ',1,0', ',.1,.95,1.6', ',.5,.5,.5'):
        for modifier, label in [(r'\p1', shape), ('', 'KARA'), (r'\frz13\blur3', 'INK')]:
            full, strips = [draw(channel+levels, modifier, label, w) for w in (W, 23)]
            assert np.array_equal(full, strips), (channel, levels, modifier, np.count_nonzero(full != strips))
            print('ok', channel, levels, label[:4])
