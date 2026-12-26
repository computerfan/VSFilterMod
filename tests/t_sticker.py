r"""Euclidean expansion and closing on two glyphs, one with a counter."""
import numpy as np
from csri import Dll
from head import head

d = Dll()
path = 'm 0 0 l 64 0 64 80 0 80 m 14 20 l 14 36 30 36 30 20 m 88 6 l 144 6 144 77 88 77'


def draw(tags, source=False, x=180, y=100, scale=1):
    alpha = '' if source else r'\1a&HFF&'
    line = r'{\an7\pos(%d,%d)\p1%s%s}' % (x, y, alpha, tags) + path
    data = head(640, 360, '') + 'Dialogue: 0,0:00:01.00,0:00:08.00,Bare,,0,0,0,,' + line + '\n'
    s = d.open(data.encode('utf-8-sig'), w=640*scale, h=360*scale)
    try:
        return s.draw(2., (0, 0, 0))[..., :3].astype(np.int16)
    finally:
        s.close()


def same(label, a, b, tol=0):
    err = np.max(np.abs(a-b))
    assert err <= tol, (label, err)
    print('ok', label)


def distance(a):
    # Brute force along each axis, independent of the filter's algorithm.
    h, w = a.shape
    f = np.where(a, 0, 10**8).astype(np.int32)
    d = (np.arange(w, dtype=np.int32)[:, None] - np.arange(w, dtype=np.int32)) ** 2
    for i in range(h):
        f[i] = (d + f[i]).min(axis=1)
    d = (np.arange(h, dtype=np.int32)[:, None] - np.arange(h, dtype=np.int32)) ** 2
    for i in range(w):
        f[:, i] = (d + f[:, i]).min(axis=1)
    return np.sqrt(f)


crop = np.s_[45:235, 128:376]
a = draw('', source=True)[crop][..., 0] >= 128
base = distance(a)
assert not a[85, 76] and not a[105, 128]
for width, join, stroke, soft in ((4, 0, 2, 0), (0, 4, 0, 0), (5, 12, 1, 0),
                                  (2.5, 9, 2, 1), (7, 0, 0, 3), (3.75, 6.5, 3, 0)):
    tag = r'\sticker(%g,%g,&H0000FF&,%g,&H00FF00&,body,%g)' % (width, join, stroke, soft)
    r = int(np.ceil(width + join + stroke + soft)) + 1
    q = distance(base > r) - r - .5 if join else .5-base
    coverage = lambda n: np.clip(.5+(q+n)/max(1, soft*2), 0, 1)
    expect = np.zeros((360, 640, 3))
    expect[crop][..., 2] = 255*coverage(width)
    expect[crop][..., 1] = 255*(coverage(width+stroke)-coverage(width))
    b = draw(tag)
    same(tag, b, expect, 1.01)
    same('full form', b, draw(tag.replace('\\', '\\~vmoe~')))
    same('reset', draw(tag+r'\sticker()'), 0)
    same('group', draw(tag+r'\group(a)'), b, 1)
    for shape in ('164,75,263,156', 'm 164 75 l 263 75 263 156 164 156'):
        same('clip', draw(tag+r'\clip(%s)' % shape) + draw(tag+r'\iclip(%s)' % shape), b)
    same('offscreen', draw(tag, x=-20)[:, :440], b[:, 200:], 1)
    same('fixed threshold', b, draw(r'\bord6\3a&HFF&' + tag))
bridge = r'\sticker(4,15)'
no = r'\sticker(4,0)'
for t, v in ((bridge, 255), (no, 0)):
    b = draw(t)
    same('counter', b[128, 202], v)
    same('gap', b[140, 256], v)
same('animate width', draw(r'\sticker(2,15)\t(0,2000,\sticker(6))'), draw(bridge))
same('opacity', draw(bridge+r'\alpha&H75&\1a&HFF&'), draw(bridge)*(138/255.), 1)
same('outline', draw(bridge+r'\bord4\3a&HFF&')[140, 172], 255)
same('scaled', draw(bridge, scale=2)[280, 512], 255)
for bad in ('-1', 'nan', '10,inf', '10,0,&H123&', ',,,,,both', '0,1,,,,-1,0', ',,,,,,,1'):
    same('ignore ' + bad, draw(bridge+r'\sticker(%s)' % bad), draw(bridge))

# Same bounds, different hole. Switching scripts must invalidate the field
# even if coordinates, output dimensions and effect parameters all match.
saved = path
thin = r'\sticker(1,0)'
a = draw(thin)
path = path.replace('14 20 l 14 36 30 36 30 20', '36 20 l 36 36 52 36 52 20')
other = draw(thin)
assert a[128,202,0] == other[128,224,0] == 0
assert other[128,202,0] == a[128,224,0] == 255
same('same shape in a new colour', draw(r'\sticker(1,0,&H0000FF&)')[...,2], other[...,0])
moved = draw(thin, x=207)
same('translate with frame rounding', moved[:,27:], other[:,:-27], 1)
same('exact at the same location', draw(thin, x=207), moved)
path = saved
same('restore hole', draw(thin), a)
for radius in range(2,12):
    draw(r'\sticker(%d,0)' % radius)
same('after eviction', draw(thin), a)
