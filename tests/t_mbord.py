r"""Geometry, compositing and legacy-tag interactions for \mbord."""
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


def flat(a, x, end, color, y=180, error=0):
    same(a[y, x:end], color, (y, x, end, color), error)


a = box(b)
for left, right, color in [(192, 203, black), (203, 211, blue), (211, 216, green),
                           (216, 220, red), (220, 420, white), (420, 424, red),
                           (424, 429, green), (429, 437, blue), (437, 447, black)]:
    flat(a, left, right, color)
same(a, box(b.replace(r'\mbord', r'\~vmoe~mbord')), 'full spelling')
same(a, box(rings + base), 'ordinary border after list')
same(box(b + r'\mbord()'), box(base), 'empty list')
same(box(b + r'\rBare'), box(''), 'style reset')
same(box(b + r'\mbord'), a, 'no brackets')
same(box(b + r'\mbord(2,FFFFFF'), a, 'unclosed list')
flat(box(b + r'\k300\ko300', 1.4), 203, 220, black)
same(box(b + r'\k300\ko300', 5.), a, 'karaoke brings back every border')
same(box(b + r'\mbord(7,&HAB1023&)'), box(base + r'\mbord(7,AB1023)'), 'last list, bare hex')
for bad in ['2', '2,foo', '-1,&HFF7799&', ',&H000000&', ',', '3,', 'nan,001122',
            'inf,001122', '5001,000000', '2,112233,', '1,000000,'*4 + '3,000000']:
    same(box(b + r'\mbord(' + bad + ')'), a, 'invalid: ' + bad)
many = box(r'\bord1\mbord(1,0000FF,2,00FF00,3,FF0000,4,FFFFFF)')
flat(many, 209, 213, white)
flat(many, 213, 216, blue)
flat(many, 216, 218, green)
flat(many, 218, 219, red)

for extra in ('', r'\blur4', r'\be2', r'\xblur2\yblur4', r'\dither1\blur4',
              r'\1a&H77&\blur3', r'\iclip(255,110,337,222)', r'\shad10', r'\frz27'):
    same(box(r'\bord0\mbord(8,FF0000)' + extra), box(r'\bord8\3c&HFF0000&' + extra),
         'one ring ' + extra, 1)
    single = box(r'\bord17\3c&HFF0000&' + extra)
    many = box(r'\bord4\3c&HFF0000&\mbord(5,FF0000,8,FF0000)' + extra)
    same(many, single, 'one silhouette ' + extra, 1)

for extra in (r'\blur6', r'\be3', r'\xblur6\yblur1'):
    soft = box(b + extra)
    same(soft[180, :211], box(r'\bord17\3c&HFF0000&' + extra)[180, :211], 'outside ' + extra)
    same(soft[180, 211:429], a[180, 211:429], 'crisp inside ' + extra)
    assert 0 < soft[180, 203, 0] < 255
# A very wide soft edge must not eat into the inner ring.
vertical = box(b + r'\xblur2\yblur7')
same(vertical[:121, 320], box(r'\bord17\3c&HFF0000&\xblur2\yblur7')[:121, 320], 'outer Y')
same(vertical[121:130, 320], a[121:130, 320], 'crisp inner Y')
same(box(b + r'\mbord(5,00FF00,8,FF0000,0,FF00FF)\blur6'), box(b + r'\blur6'), 'empty outside')
flat(box(b + r'\shad20\4c&H00FFFF&'), 440, 457, (0, 255, 255))
flat(box(b + r'\3a&HFF&'), 216, 220, black)
flat(box(b + r'\3a&HFF&'), 211, 216, green)
flat(box(base + r'\mbord(5,&HFF00FF00&,8,&HFF0000&)'), 211, 216, black)
flat(box(base + r'\mbord(5,&H8000FF00&,8,&HFF0000&)'), 211, 216, (0, 127, 0))
for extra, level in ((r'\alpha&H80&', 127), (r'\fad(2000,0)', 128)):
    same(box(b + extra)[180], a[180] * (level/255), extra, 1)
flat(box(b + r'\alpha&H80&\3a&H00&'), 216, 220, red)
flat(box(b + r'\alpha&H80&\3a&H00&'), 211, 216, (0, 127, 0))

gradient = r'\3vc(&H1550FF&,&HF1E305&,&H428F9F&,&H984740&)'
for tail in ('', r'\dither1'):
    c = box(b + gradient + tail)
    same(c[140:220, 216:220], box(r'\bord17' + gradient + tail)[140:220, 216:220], 'gradient ' + tail)
    flat(c, 211, 216, green)
    flat(c, 203, 211, blue)
anim = b + r'\t(0,2000,\mbord(9,FF0000,4,00FF00))'
same(box(anim, 1.), a, 'start')
same(box(anim), box(base + r'\mbord(7,7F7F00,6,7F7F00)'), 'halfway', 1)
same(box(anim, 3.), box(base + r'\mbord(9,FF0000,4,00FF00)'), 'finish')
same(box(base + r'\t(0,2000,\mbord(10,00FF00,16,FF0000))'), a, 'grow from zero')
same(box(b + r'\t(0,2000,\mbord(3,FFFFFF))'), a, 'mismatched count')
for scaled in (True, False):
    s = box(b, scale=2, scaled=scaled)
    u = 2 if scaled else 1
    flat(s, 440-17*u, 440-9*u, blue, 360)
    flat(s, 440-9*u, 440-4*u, green, 360)
    flat(s, 440-4*u, 440, red, 360)
same(box(b + r'\group(m)'), a, 'isolated group', 1)
ref = box(b + r'\clip(0,0,310,360)')
matte = (r'Dialogue: 1,0:00:01.00,0:00:09.00,Bare,,0,0,0,,'
         r'{\an7\pos(0,0)\group(m,hide)\p1}m 0 0 l 310 0 310 360 0 360' + '\n')
same(box(b + r'\mask(m)', more=matte), ref, 'named matte', 1)
for shader, color in [('&H00FFFF&', (0, 255, 255)), ('video(x,y)', (45, 76, 118))]:
    got = box(b + r'\~my~a()', made=T('on fill 3', 'out = ' + shader), back=(45, 76, 118))
    flat(got, 216, 220, color, error=1)
    flat(got, 211, 216, green)
    flat(got, 203, 211, blue)
