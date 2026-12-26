"""Dense noise can keep its colours, but never a frame or a glyph mask."""
from csri import Dll
from head import head
import numpy as np

d = Dll()
w,h = 455,245
full = 'm 0 0 l 455 0 455 245 0 245'
hole = full + ' m 136 81 l 136 129 209 129 209 81'
noise = r'\1noise(160,0,3,4,.6,1.2,1,0,7,80,5,&H49A8BC&,&HEC247E&,&HCEEA8C&)'
items = [(noise,hole), (noise,full), (noise+r'\1a&H42&',full),
         (noise+r'\fad(500,300)',full),
         (noise.replace('49A8BC','123456'),full),
         (noise.replace(',7,80,5',',19,80,5'),full),
         (noise.replace(',7,80,5',',7,80,10'),full),
         (noise.replace(',1.2,1,0',',1.2,0,0'),full),
         (noise+r'\clip(34,11,405,241)',full),
         (noise.replace('160,0','160,.52'),full),
         (noise+r'\t(0,900,\1noise(192))',full)]
lines = []
for i,(tag,shape) in enumerate(items):
    lines.append((r'Dialogue: 0,0:00:%02d.00,0:00:%02d.00,Bare,,0,0,0,,'
                  r'{\an7\pos(0,0)\p1%s}%s' % (i,i+1,tag,shape)) + '\n')
ass = (head(w,h,'')+''.join(lines)).encode('utf-8-sig')


def one(t,back):
    fresh = d.open(ass,w=w,h=h)
    try:
        return fresh.draw(t,back)
    finally:
        fresh.close()


sub = d.open(ass,w=w,h=h)
try:
    for i in [0,1,0,2,3,4,5,6,7,8,9,10,1,2,0]:
        for j,f in enumerate([.2,.64,.83,.3,.3]):
            back = (17*j, 190-7*i, 1+i)
            actual = sub.draw(i+f, back)
            expected = one(i+f, back)
            assert np.array_equal(actual,expected), (i,j,np.argwhere(actual!=expected)[0])
            if i == 0:
                assert tuple(actual[100,170,:3]) == back
            if i == 1:
                assert actual[87:110,143:197,:3].std() > 5
            print('ok',i,f,back)
finally:
    sub.close()
