r"""Reuse a single laid-out word, rebuilding only animated rectangle and feather."""
import numpy as np
from csri import Dll
from head import head

dll = Dll()
rect = r'\clip(65,0,105,178)'
inv = rect.replace('clip', 'iclip')
path = r'\clip(m 15 30 l 230 35 249 163 37 140)'
soft = r'\clipblur(6)'
full = r'\t(110,2000,\clip(30,15,292,167))'
back = r'\t(2100,3400,\iclip(50,43,234,123))'
blur = r'\t(0,2000,\~vmoe~clipblur(16))'
off = r'\t(1500,3000,\clipblur(0))'
paint = r'\t(320,2700,\1c&H00AACC&\3c&H112233&\alpha&H60&)'
vc = r'\1vc(&HFF8800&,&HFF00FF&,&H220055&,&H44FFAA&)\t(0,3200,\1vc(&H330022&,&H444422&,&H3388AA&,&H880055&))'
cases = [rect+full, inv+back, soft+full, full+paint, rect+soft+full, rect+blur+full, inv+soft+blur+back,
         rect+soft+off+full, inv+soft+full+back+paint, rect+paint, inv+soft+paint, path+soft+paint,
         path+paint, path+soft+blur+off, path+soft+full, rect+soft+vc, rect+soft+vc+full, full+rect+paint,
         rect+full+r'\t(0,2800,\frz39)', inv+soft+r'\t(10,3000,\iclip(-32,-12,360,216)\clipblur(17))']
for i, tags in enumerate(cases):
    for w, h in ((320, 180), (533, 299)):
        line = r'{\an5\move(113,70,177,100)\fs73\bord5\shad3\blur1.4%s}WIPE' % tags
        data = (head(320, 180, '')+'Dialogue: 0,0:00:01.00,0:00:07.00,Bare,,0,0,0,,'+line+'\n').encode('utf-8-sig')
        sub = dll.open(data, w=w, h=h)
        try:
            for t in (1.8, 3.1, 4.6, 1.12, 2.35, 5.98, 1.8, 1.):
                fresh = dll.open(data, w=w, h=h)
                try:
                    a, b = sub.draw(t), fresh.draw(t)
                finally:
                    fresh.close()
                assert np.array_equal(a, b), (i, w, t, np.argwhere(a != b)[0])
                print('ok', i, w, t)
        finally:
            sub.close()
