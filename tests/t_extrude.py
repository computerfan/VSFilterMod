r"""Sweep coverage, including outside a clip, without multiple opacity hits."""
import numpy as np
from csri import Dll
from head import head

d = Dll()
pic = r'{\an7\pos(220,130)\1a&HFF&\p1%s}m 0 0 l 200 0 200 100 0 100'
face = r'{\an5\pos(320,180)\1a&HFF&\3a&HFF&\bord5%s}Word'
red = r'\extrude(40,0,&H0000FF&,1)'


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


for scale in (1, 2):
    for dx, dy in ((1, 0), (24, 0), (0, -15), (-24, 0), (0, 31), (-22, 22), (-21, -21), (18, 18), (17, -17)):
        tag = r'\extrude(%d,%d,&H0000FF&,1)' % (dx, dy)
        ref = np.zeros((360*scale, 640*scale, 3), dtype=np.int16)
        depth = max(abs(dx), abs(dy))
        for k in range(depth*scale+1):
            x, y = 220*scale + k*dx//depth, 130*scale + k*dy//depth
            ref[y:y+100*scale, x:x+200*scale, 2] = 255
        same(('solid', scale, dx, dy), draw(tag, scale=scale), ref)

same('full spelling', draw(red.replace('\\', '\\~vmoe~')), draw(red))
same('zero', draw(r'\extrude(0,0)'), 0)
same('off', draw(red + r'\extrude()'), 0)
same('animated', draw(red + r'\t(0,2000,\extrude(80,0))'), draw(red.replace('40', '60')))
same('shade', draw(red[:-2] + '0)')[170, 439, 2], 127.5, 1)
same('fraction', draw(red.replace('40', '40.5'))[170, 460, 2], 127.5, 1)
same('no double opacity', draw(red.replace('&H00', '&H8000')), draw(red)*127/255., 1)
same('fade', draw(red + r'\fad(2000,0)'), draw(red)*.5, 1.5)
same('group', draw(red + r'\group(q)'), draw(red), 1)
same('visible face', draw(red, template=pic.replace(r'\1a&HFF&', ''))[130:230, 220:420], 255)
# The cast includes a border, but the body source can be selected instead.
edge = draw(red + r'\bord8\3a&HFF&')
same('outline', edge[122, 325], (0, 0, 255))
same('body', draw(red[:-1] + r',body)\bord8\3a&HFF&'), draw(red))
for bad in ('nan', '25,inf', '30,4,&HGGBBCC&', '23,12,,3', ',,,,bad', ',,,,,1'):
    same('ignore ' + bad, draw(red + r'\extrude(%s)' % bad), draw(red))
for dx, dy in ((37, 3), (-31, 16), (3, -33), (28, 61), (-71, -24), (15.25, -2.125)):
    tag = r'\extrude(%g,%g,&H2F61DF&,.45)' % (dx, dy)
    for ref in (pic, face):
        a = draw(tag, ref)
        assert a.sum() > 0
        for clip in ('185,153,321,252', 'm 185 153 l 321 153 321 252 185 252'):
            same('clip', draw(tag + r'\clip(%s)' % clip, ref) + draw(tag + r'\iclip(%s)' % clip, ref), a)
        same('stable', draw(tag, ref), a)
# The shape itself is off-screen, yet its projection is within the crop.
same('off-screen', draw(red, template=pic.replace('220,130', '-205,130'))[:, :34],
     draw(red)[:, 425:459])

# Identical bounds, but the second path has a hole.
through = pic + ' m 70 22 l 70 80 136 80 136 22'
tag = r'\extrude(6,10,&H0000FF&,1)'
a = draw(tag)
b = draw(tag, template=through)
same('solid', a[175,320], (0,0,255))
same('counter', b[175,320], 0)
same('after switching shape', draw(tag), a)
same('colour after caching', draw(tag.replace('0000FF','00FF00'))[...,1], a[...,2])
same('same rounded depth, fractional coverage', draw(red.replace('40', '40.25'))[170,460,2], 64, 1)
same('different fractional depth', draw(red.replace('40', '40.75'))[170,460,2], 191, 1)
for dx in range(1,10):
    draw(r'\extrude(%d,4)' % dx)
same('after eviction', draw(tag, template=through), b)
