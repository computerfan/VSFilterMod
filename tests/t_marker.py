r"""A measured highlighter behind a block or each wrapped line."""
import numpy as np
from csri import Dll
from head import head

d = Dll()
pic = r'{\an7\pos(220,130)\1a&HFF&\p1%s}m 0 0 l 200 0 200 100 0 100'


def draw(tags='', template=pic, scale=1, t=2., more=''):
    data = head(640, 360, '') + more + 'Dialogue: 0,0:00:01.00,0:00:09.00,Bare,,0,0,0,,' + template % tags + '\n'
    s = d.open(data.encode('utf-8-sig'), w=640*scale, h=360*scale)
    try:
        return s.draw(t, (0, 0, 0))[..., :3].astype(np.int16)
    finally:
        s.close()


def same(label, a, b, tol=0):
    error = np.max(np.abs(a-b))
    assert error <= tol, (label, error)
    print('ok', label)


mark = r'\marker(20,.5,10,&H00FFFF&,0,0,0,0,2000,right,line,0,0)'
for s in (1, 2):
    expected = np.zeros((360*s, 640*s, 3), dtype=np.int16)
    expected[170*s:190*s, 210*s:320*s] = (0, 255, 255)
    same('half', draw(mark, scale=s), expected)
    same('left', draw(mark.replace('right', 'left'), scale=s), expected[:, ::-1])
    expected[170*s:190*s, 320*s:430*s] = (0, 255, 255)
    same('end', draw(mark, t=3., scale=s), expected)
    same('instant', draw(mark.replace('2000', '0'), scale=s), expected)
    expected[:, :265*s] = expected[:, 375*s:] = 0
    same('from centre', draw(mark.replace('right', 'center'), scale=s), expected)
a = draw(mark)
same('full form', draw(mark.replace('\\', '\\~vmoe~')), a)
same('reset', draw(mark + r'\marker()'), 0)
same('start', draw(mark, t=1.), 0)
same('empty', draw(mark.replace(',10,', ',-100,')), 0)
same('alpha', draw(r'\alpha&H80&\1a&HFF&'+mark), a*127./255, 1)
same('fade', draw(mark + r'\fad(2000,0)'), .5*a, 1.5)
same('animate', draw(mark + r'\t(0,2000,\marker(40))'), draw(mark.replace('(20,', '(30,')))
same('clip', draw(mark + r'\clip(0,0,281,360)') + draw(mark + r'\iclip(0,0,281,360)'), a)
same('border blur does not bleed', draw(mark + r'\bord12\3a&HFF&\blur4'), a)
same('behind', draw(mark, template=pic.replace(r'\1a&HFF&', ''))[173:187, 235:315], 255)
multi = r'{\an5\pos(320,180)\fs64\1a&HFF&%s}AAAA\NBA'
delay = mark.replace('line,0', 'line,1600')
same('hold second', draw(delay, template=multi)[180:], 0)
assert draw(delay, template=multi, t=4.5)[180:].sum() > 0
assert not np.array_equal(draw(mark, template=multi), draw(mark.replace('line', 'block'), template=multi))
print('ok delayed lines')
ink = r'\marker(38,.9,14,&H40AA00CC&,12,14,5,350,900,center,line,270,.42)'
same('repeatable', draw(ink), draw(ink))
assert draw(ink).sum() > 0
for p in ('-1', '1,inf', ',,nan', ',,,&HZZXY45&', ',,,,,,,0,-1', ',,,,,,,,,up',
          ',,,,,,,,,,run', ',,,,,,,,,,,,1.1', ',,,,,,,,,,,,,8'):
    same('reject '+p, draw(mark+r'\marker(%s)' % p), a)
