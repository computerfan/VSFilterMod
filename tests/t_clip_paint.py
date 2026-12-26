r"""Reuse a single laid-out word, rebuilding only animated clips and paint."""
import numpy as np
from csri import Dll
from head import head

dll = Dll()
rect = r'\clip(65,0,105,178)'
inv = rect.replace('clip', 'iclip')
path = r'\clip(m 15 30 l 230 35 249 163 37 140)'
full = r'\t(110,2000,\clip(30,15,292,167))'
back = r'\t(2100,3400,\iclip(50,43,234,123))'
paint = r'\t(320,2700,\1c&H00AACC&\3c&H112233&\alpha&H60&)'
vc = r'\1vc(&HFF8800&,&HFF00FF&,&H220055&,&H44FFAA&)\t(0,3200,\1vc(&H330022&,&H444422&,&H3388AA&,&H880055&))'
alt = r'\t(400,1600,\clip(2,20,180,170))'
edge = r'\t(10,3000,\iclip(-32,-12,360,216))'
cases = [rect+full, inv+back, full, full+paint, rect+alt+full, rect+full+paint, inv+paint+back,
         rect+alt+paint+full, inv+full+back+paint, rect+paint, inv+paint, path+back+paint,
         path+paint, path+vc, path+full, rect+vc, rect+vc+full, full+rect+paint,
         rect+full+r'\t(0,2800,\frz39)', inv+edge]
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
