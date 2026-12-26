r"""A stagger changes the path, but not the completed layout or the cached font."""
import numpy as np
from csri import Dll
from head import head

d = Dll()
default = 'MMMM'
pop = r'\stagger(pop,200,250,25,100)'
type_in = r'\stagger(type,200,100,0,100)'


def create(tag='', body=default, extra='', scale=1):
    text = r'{\an5\pos(320,180)%s%s}%s' % (extra, tag, body)
    data = head(640, 360, '') + 'Dialogue: 0,0:00:01.00,0:00:09.00,Bare,,0,0,0,,' + text + '\n'
    return d.open(data.encode('utf-8-sig'), w=640*scale, h=360*scale)


def draw(tag='', t=2.5, **kw):
    s = create(tag, **kw)
    try:
        return s.draw(t, (0, 0, 0))[..., :3].astype(np.int16)
    finally:
        s.close()


def same(label, a, b):
    e = np.max(np.abs(a-b))
    assert e == 0, (label, e)
    print('ok', label)


plain = draw()
assert plain.sum() > 100000
for mode in ('pop', 'rise', 'drop', 'left', 'right', 'type', 'wave'):
    t = pop.replace('pop', mode)
    sub = create(t)
    try:
        same(mode+' before', draw(t, 1.04), plain if mode == 'wave' else 0)
        same(mode+' full', draw(t, 1.59), draw(t.replace('\\', '\\~vmoe~'), 1.59))
        same(mode+' after', draw(t), plain)
        mid = draw(t, 1.42)
        assert 0 < mid.sum() and not np.array_equal(mid, plain)
        for p in (1.65, 1.14, 2.07, 1.04, 1.89, 1.42, 1.42, 2.28, 1.04):
            a = sub.draw(p, (0, 0, 0))[..., :3].astype(np.int16)
            same((mode, 'seek', p), a, draw(t, p))
    finally:
        sub.close()
    if mode != 'wave':
        out = t[:-1]+',forward,out)'
        same(mode+' exit start', draw(out, 1.04), plain)
        same(mode+' exit done', draw(out), 0)

a = draw(type_in, 1.2)
b = draw(type_in[:-1] + ',reverse)', 1.2)
assert a.sum() > 0 and b.sum() > 0 and not a[:, 320:].any() and not b[:, :320].any()
print('ok forward and reverse')
early = draw(type_in[:-1]+',center)', 1.2)
ends = draw(type_in[:-1]+',edges)', 1.2)
same('four letters, outer pair', a+b, ends)
assert early.sum() > 0 and early.sum() < plain.sum()
print('ok middle pair')
for body in ('A\u0301B', 'A B', r'A\NB', r'A{\1c&H0000FF&}B', 'A\U00020000'):
    same('two units '+body, draw(type_in, 1.36, body=body), draw(body=body))
for extra, body in [(r'\bord4\shad7\3c&H5CAA25&\blur3', 'HELLO'),
                    (r'\fnMicrosoft YaHei\fs70', '又来一次'),
                    (r'\fsp8\fs66\frz-15', 'Alpha!'),
                    (r'\t(0,1800,\1c&H881188&)', 'COLOR'),
                    (r'\fscx120\fscy85\1a&H77&', r'AB\NCDE')]:
    same('layout retained '+body, draw(pop, 4., body=body, extra=extra), draw('', 4., body=body, extra=extra))
    same('not started '+body, draw(pop, 1.02, body=body, extra=extra), 0)
    assert draw(pop, 1.6, body=body, extra=extra).sum() > 0
    print('ok active', body)
for bad in ('notamode', 'rise,nan', 'pop,10,0', 'pop,-1', 'type,100,10,0,-1',
            'right,20,100,0,100,middle', 'drop,15,70,0,40,reverse,no', 'wave,1,20,4,5,edges,out,1'):
    same('bad '+bad, draw(pop+r'\stagger(%s)' % bad, 1.6), draw(pop, 1.6))
same('reset', draw(pop+r'\stagger()', 1.19), plain)
same('requires parentheses', draw(r'\stagger', 1.2), plain)
same('ignore nested', draw(r'\t(0,2000,'+pop+')', 1.2), plain)
same('defaults', draw(r'\stagger(rise)', 1.22), draw(r'\stagger(rise,60,280,14,0,forward,in)', 1.22))
same('full size at double resolution', draw(pop, scale=2), draw(scale=2))
same('unchanged text cache', draw(), plain)

# Intervals with identical phases can reuse the current outline. The next
# step, reverse seeking, animated paint and full text must still invalidate it.
for tag in (type_in, type_in[:-1]+',reverse,out)', r'\stagger(pop,250,70,20,120)'):
    for extra in ('', r'\bord3\blur2\t(0,1650,\1c&H00AAFF&)'):
        sub = create(tag, extra=extra)
        try:
            for time in (1.62, 1.63, 1.64, 1.1, 1.22, 1.23, 2.5, 1.36, 1.37, 1.38, 1.):
                a = sub.draw(time, (0, 0, 0))[..., :3].astype(np.int16)
                same(('hold', tag, time), a, draw(tag, time, extra=extra))
        finally:
            sub.close()

# An entry and an exit use independent slots. Transforms overlap without
# creating, duplicating or moving the original event.
leave = r'\stagger(right,150,300,50,1400,reverse,out)'
duo = pop + leave
for t in (1.04, 1.33, 1.65, 2.1, 2.36):
    same(('before exit', t), draw(duo, t), draw(pop, t))
for t in (2.4, 2.55, 2.78, 3.2, 4.5):
    same(('after entry', t), draw(duo, t), draw(leave, t))
same('reset both', draw(duo+r'\stagger()', 1.1), plain)
same('replace entry', draw(type_in+duo, 1.34), draw(pop, 1.34))
same('replace exit', draw(duo+type_in[:-1]+',edges,out)', 1.96), 0)
same('keep valid entry', draw(duo+r'\stagger(invalid)', 1.56), draw(pop, 1.56))
overlap = leave.replace('1400', '320')
for entry in (pop, type_in, pop.replace('pop', 'wave')):
    for out in (overlap, overlap.replace('right', 'wave'), overlap.replace('right', 'type')):
        motion = entry + out
        sub = create(motion)
        try:
            for t in (1.35, 1.51, 1.58, 1.84, 2.22, 1.19, 1.84):
                a = sub.draw(t, (0, 0, 0))[..., :3].astype(np.int16)
                same(('overlap', t), a, draw(out + entry, t))
        finally:
            sub.close()
assert not np.array_equal(draw(pop + overlap, 1.64), draw(pop, 1.64))
assert not np.array_equal(draw(pop + overlap, 1.64), draw(overlap, 1.64))
print('ok simultaneous displacement')
