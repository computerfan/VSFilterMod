"""Exercise vector runs above, between and below normal subtitle lines."""
from bench_particles import header
from csri import Dll
import numpy as np

D = Dll()
info = header.replace('1920','640').replace('1080','360')
box = 'm 0 0 l 3 0 3 3 0 3'
prefix = 'Dialogue: 0,0:00:00.00,0:00:02.00,Default,Artist,0,0,0,'
text = prefix + r',{\an5\pos(320,180)\fs44\bord3\shad2\1c&H57ADFC&}MIXED'
def scene(reference):
    lines = [text]
    for i in range(733):
        x,y = i%33*8+185,i%17*6+121
        tags = r'\move(%d,%d,%d,%d,100,1400)' % (x,y,640-x,360-y)
        tags += r'\shad0\p1\an%d\fad(250,500)\blur%d\bord%d' % (i%9+1,i%2,1+i%2)
        tags += r'\3c&H%06X&\c&HEDF4FF&\1a&H%02X&\t(\3c&HFFFFFF&)' % ((i*99173)%16777216,(i%3)*42)
        if i%7==0:
            tags = r'\motionblur(180)\move(%d,%d,%d,%d)\p1' % (x,y,640-x,360-y)
        if reference:
            tags = r'\frz0'+tags   # force the general painter
        row = prefix + 'fx,{' + tags + '}' + box
        if i%11==0:
            row = row.replace('02.00','01.17')
        lines.append(row)
        if i in (3,175,320,512,728):
            lines.append(text.replace('MIXED','ABC').replace('320,180','301,165'))
    return (info + '\n'.join(lines)).encode('utf-8-sig')

for w,h in [(640,360),(854,480),(320,180)]:
    a,b = [D.open(scene(ref),None,w,h) for ref in (True,False)]
    try:
        for ms in (0,30,190,510,800,1150,1170,1320,1790,1200,1110,400,600,10):
            x,y = a.draw(ms/1000.),b.draw(ms/1000.)
            assert np.array_equal(x,y),(w,h,ms,np.sum(x!=y))
        print('ok mixed order, blur, fades and outline colour',w,h)
    finally:
        a.close()
        b.close()

tags = (r'\fscx170\fscy140\blur1\fad(175,230)\move(100,90,350,240)'
        r'\t(140,300,\1c&H1040EB&\3c&H112233&)\bord1'
        r'\t(500,800,\fscx100\fscy100\shad2)\4a&H99&\p1')
data = (info + prefix + 'fx,{' + tags + '}' + box).encode('utf-8-sig')
track = D.open(data,None,640,360)
try:
    for ms in (0,100,139,140,180,299,300,450,499,500,770,800,1100,1400,799,420,40,990):
        fresh = D.open(data,None,640,360)
        try:
            assert np.array_equal(fresh.draw(ms/1000.),track.draw(ms/1000.)),ms
        finally:
            fresh.close()
    print('ok animated vector intervals and seeks')
finally:
    track.close()
