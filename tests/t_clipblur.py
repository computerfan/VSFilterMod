r"""A soft clip acts on content once and keeps the shape's screen coordinates."""
import numpy as np
from csri import Dll
from head import head, T
from soft import soft


d = Dll()
rect = r'\clip(220,130,420,230)'
vec = r'\clip(m 220 130 l 420 130 420 230 220 230)'
high = r'\clip(2,m 440 260 l 840 260 840 460 440 460)'
feather = r'\clipblur(10)'


def draw(params, t=2., scale=1, box=(0, 0, 640, 360), source='', content=None, scaled=True, more=''):
    if content is None:
        x, y, w, h = box
        content = r'{\an7\pos(%d,%d)\p1%s}m 0 0 l %d 0 %d %d 0 %d' % (x, y, params, w, w, h, h)
    info = head(640, 360, source)
    if not scaled:
        info = info.replace('Shadow: yes', 'Shadow: no')
    script = info + more + 'Dialogue: 0,0:00:01.00,0:00:09.00,Bare,,0,0,0,,' + content + '\n'
    sub = d.open(script.encode('utf-8-sig'), w=640*scale, h=360*scale)
    try:
        return sub.draw(t, (0, 0, 0))[..., :3].astype(np.int16)
    finally:
        sub.close()


def same(label, got, expected, tolerance=0):
    err = np.abs(got-expected).max()
    assert err <= tolerance, (label, err)
    print('ok', label)


for shape in (rect, vec, high):
    inv = shape.replace(r'\clip', r'\iclip')
    for edge in (shape, inv):
        same('hard clip ' + edge, draw(edge), draw(edge + r'\clipblur(0)'))
    for n in (0.25, 1, 3, 8, 19.5, 75, 128):
        tag = r'\clipblur(%g)' % n
        a = draw(shape + tag)
        same(shape + tag, a[..., 0], soft(220, 130, 420, 230, min(n, 100), min(n, 100)), 0.51)
        same('complement ' + tag, a + draw(inv + tag), 255)
    a = draw(shape + feather)
    same('order', a, draw(feather + shape))
    same('full name', a, draw(shape + r'\~vmoe~clipblur(10)'))
    same('animate', a, draw(shape + r'\clipblur(5)\t(0,2000,\clipblur(15))'))
    same('reset', draw(shape + feather + r'\clipblur(0)'), draw(shape))
    # An over layer, with a transparent body, must sample the same pixel.
    for edge in (shape, inv):
        ref = draw(edge + feather)
        out = draw(edge + feather + r'\1a&HFF&\~my~a()', source=T('on layer over', 'out = &HFFFFFF&'))
        same('layer ' + edge, out, ref, 1)
    # \movevc translates only a vector.
    moved = draw(shape + feather + r'\movevc(30,-15)')[..., 0]
    same('movevc', moved, a[..., 0] if shape == rect else soft(250, 115, 450, 215, 10, 10), 0.51)
    for style in (r'\bord8\3c&H0000FF&', r'\bord4\blur3\1a&H80&\fad(2000,0)',
                  r'\bord7\3c&H00FF00&\dither1'):
        p = (235, 114, 128, 128)
        want = draw(style, box=p) * (a[..., :1]/255.)
        got = draw(style + shape + feather, box=p)
        same('body and border ' + style, got, want, 2.)

same('no shape', draw(feather), draw(''))
for bad in ('', 'foo', '10x', 'nan', '-1', '10,8', 'inf', '10,', ',3'):
    same('invalid ' + bad, draw(rect + feather + r'\clipblur(' + bad + ')'), draw(rect + feather))
# A polygon's antialiasing follows its own path, even where the path crosses the frame.
for path in ('m 60 120 l 210 70 530 141 442 256 214 239',
             'm -103 79 l 219 51 99 281 -30 230'):
    ref = draw('', content=r'{\an7\pos(0,0)\p1\blur8}' + path)
    same('polygon', draw(r'\clip(' + path + r')\clipblur(8)'), ref, 1)
for shape in (r'\iclip(-150,-50,-80,300)', r'\iclip(m -150 -50 l -80 -50 -80 300 -150 300)'):
    same('offscreen inverse', draw(shape + feather), 255)
# Clip coordinates are scaled with PlayRes, independently of border and shadow sizing.
double = draw(rect + feather, scale=2)
same('BAS off', draw(rect + feather, scale=2, scaled=False), double)
same('scaled vector', draw(vec + feather, scale=2), double, 1)
# Combine a fixed rectangle with a moving vector clip.
two = draw(rect + vec + feather + r'\movevc(30,-15)')
want = soft(220, 130, 420, 230, 10, 10) * soft(250, 115, 450, 215, 10, 10) / 255
same('two masks', two[..., 0], want, 1.5)
matte = (r'Dialogue: 1,0:00:01.00,0:00:09.00,Bare,,0,0,0,,'
         r'{\an7\pos(0,0)\group(q,hide)\p1}m 0 0 l 310 0 310 360 0 360' + '\n')
want = draw(rect + feather)
want[:, 310:] = 0
same('named matte', draw(rect + feather + r'\mask(q)', more=matte), want, 1)

# Fractional masks apply once to overlapping passes, including shadows,
# neighboring words, overlapping layers, partly offscreen shapes and groups.
for params, made in [
        (r'\bord6\shad8\4c&HFF1199&', ''),
        (r'\bord6\xshad-10\yshad7\4c&H00FF11&\blur3\group(q)', ''),
        (r'\bord1\shad18\4c&H00FFFF&\alpha&H4C&\dither1', ''),
        (r'\bord9\~my~a()', T('on layer over', 'out = rgba(1, 0.5, 0, 0.6)')),
        (r'\bord3\1a&H80&\~my~a()', T('on layer behind', 'out = rgba(0.1, 0.5, 1, 1)')),
]:
    for shape in (rect, vec, vec.replace(r'\clip', r'\iclip')):
        box = (160, 107, 221, 134)
        ref = draw(params, source=made, box=box)
        m = draw(shape + feather)[..., :1] / 255.
        same('overlap ' + params + shape, draw(params + shape + feather, box=box, source=made), ref*m, 2)
for x, y in [(178, 89), (-26, 180), (467, 291)]:
    p = r'{\an7\pos(%d,%d)\bord9\shad10\4c&HFF2299&\fsp-16%%s}LINE {\1c&HFF0099&}TWO' % (x, y)
    clip = r'\clip(%d,%d,%d,%d)' % (x+62, y-11, x+295, y+315) + feather
    same('words and edges', draw('', content=p % clip),
         draw('', content=p % '') * (draw(clip)[..., :1] / 255.), 2)
