r"""Separate internal softness from the blur on the outer contour."""
import numpy as np
from csri import Dll
from head import head, T


d = Dll()
base = r'\bord4\3c&H0000FF&'
rings = r'\mbord(5,&H00FF00&,8,&HFF0000&)'
b = base + rings
white, red, green, blue, black = [(255, 255, 255), (0, 0, 255), (0, 255, 0), (255, 0, 0), (0, 0, 0)]


def box(tags, t=2.0, scale=1, scaled=True, made='', more='', content=None, back=black):
    if content is None:
        content = r'{\an7\pos(220,130)\p1%s}m 0 0 l 200 0 200 100 0 100' % tags
    info = head(640, 360, made)
    if not scaled:
        info = info.replace('Shadow: yes', 'Shadow: no')
    script = info + more + 'Dialogue: 0,0:00:01.00,0:00:09.00,Bare,,0,0,0,,' + content + '\n'
    sub = d.open(script.encode('utf-8-sig'), w=640*scale, h=360*scale)
    try:
        return sub.draw(t, back)[..., :3].astype(np.int16)
    finally:
        sub.close()


def same(a, wanted, label, error=0):
    delta = np.abs(a - wanted).max()
    assert delta <= error, (label, delta)
    print('ok', label)


soft = r'\mbsoft(1.7,0)'
a = box(b)
first = box(b+soft)
second = box(b+r'\mbsoft(0,1.7)')
both = box(b+r'\mbsoft(1.7,1.7)')
assert np.all(first[180, 215, 1:] > 30) and first[180, 215, 0] == 0
assert np.all(second[180, 210, :2] > 30) and second[180, 210, 2] == 0
same(first[180, :211], a[180, :211], 'first does not tint the outside')
same(second[180, 216:220], a[180, 216:220], 'second does not tint ordinary border')
same(both[130:230, 220:420], white, 'solid face')
same(both.sum(axis=2), a.sum(axis=2), 'nested coverage', 1)
same(box(soft+b), first, 'before mbord')
same(box(b+soft.replace('\\', '\\~vmoe~')), first, 'long form')
same(box(b+soft+r'\mbsoft()'), a, 'reset')
same(box(b+soft+r'\mbord()'+rings), a, 'reset border stack')
same(box(base+soft), box(base), 'no extra rings')
same(box(b+r'\mbsoft(0,0,0,0)'), a, 'zero')
same(box(b+r'\mbsoft(0,0,6)'), a, 'absent third interface')
same(box(b+r'\mbsoft(0,0)\t(0,2000,\mbsoft(3.4))'), first, 'animate')
same(box(b+soft+r'\mbord(5,&H00FF00&,8,&HFF0000&)'), first, 'change inks')
same(box(b+soft+r'\alpha&H80&'), box(b+r'\alpha&H80&'+soft), 'global alpha')
same(box(b+soft+r'\fad(2000,0)'), first*.5, 'fade', 1.5)
same(box(b+soft+r'\clip(0,0,320,360)') + box(b+soft+r'\iclip(0,0,320,360)'), first, 'clips')
for effect in (r'\shad11', r'\blur3', r'\be2', r'\xblur3', r'\yblur3', r'\blur3\shad12\4a&H60&'):
    neutral = r'\bord4\3c&HCCCCCC&\mbord(5,&HCCCCCC&,8,&HCCCCCC&)'
    same(box(neutral+effect+soft), box(neutral+effect), 'unchanged silhouette '+effect)
    same(box(b+effect+soft)[180, 216:220], box(b+soft)[180, 216:220], 'inner band '+effect, 1)
for bad in ('nan', '1,', ',1', '-2', 'inf', '2,2,2,2,2', '3,65', '12a'):
    same(box(b+soft+r'\mbsoft(%s)' % bad), first, 'reject '+bad)
for slots in (1, 2, 3, 4):
    inks = ['6,&H00FFFF&', '6,&HFF0000&', '6,&H00FF00&', '6,&H00AAFF&'][:slots]
    colors = base+r'\mbord(%s)' % ','.join(inks)
    tag = colors+r'\mbsoft(%s)' % ','.join(['2']*slots)
    for s in (1, 2):
        row = box(tag, scale=s)
        assert not np.array_equal(row, box(colors, scale=s))
        same(row[130*s:230*s, 220*s:420*s], white, ('solid centre', slots, s))
        same(row[:, :(216-6*slots)*s], 0, ('clean outside', slots, s))
same(box(b+r'\mbsoft(2)', scale=2, scaled=False)[360, 411:440], box(b+r'\mbsoft(2)')[180, 191:220],
     'unscaled border')
