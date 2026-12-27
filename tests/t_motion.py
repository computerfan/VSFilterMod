r"""Flat line motion and directional exposure, through the preview DLL."""
import numpy as np
from csri import Dll
from bench_motion import header
D=Dll()
def script(tags, fps=25, path='m 0 0 l 16 0 16 16 0 16', size=1):
    h=header.replace('1920','640').replace('1080','360').replace('VideoFPS: 25','VideoFPS: %d'%fps)
    return D.open((h+r'Dialogue: 0,0:00:00.00,0:00:02.00,Default,,0,0,0,,{\an5'+tags+r'\p1}'+path+'\n').encode('utf-8-sig'),None,640*size,360*size)
def draw(tags, t=1., **kw):
    s=script(tags,**kw)
    try:return s.draw(t,(0,0,0))[:,:,0].astype(float)
    finally:s.close()
def bounds(m):
    y,x=np.where(m>0)
    return (x.min(),x.max(),y.min(),y.max())
def center(m):
    return np.average(np.arange(m.shape[1]),weights=m.sum(0))
def test(name,ok):
    print('ok' if ok else 'BAD',name)
    assert ok,name
def eq(a,b):return np.array_equal(a,b)
p=r'\pos(320,180)'
q=r'\move(-680,180,1320,180)'
motion=r'\motionblur(180)'
d=r'\dblur(0,20)'
sharp=draw(p)
m=draw(q+motion)
test('motion and directional match at 1000 px/s, 25 fps',eq(m,draw(p+d)))
test('20px horizontal trail',bounds(m)==(302,337,172,187))
test('20px vertical trail',bounds(draw(p+r'\dblur(90,20)'))==(312,327,162,197))
test('area conserved',abs(m.sum()/sharp.sum()-1)<.01)
test('zero shutter / length',eq(sharp,draw(q+r'\motionblur(0)')) and eq(sharp,draw(p+r'\dblur(30,0)')))
test('no movement stays sharp',eq(sharp,draw(p+motion)))
test('double fps halves exposure',eq(draw(q+motion,fps=50),draw(p+r'\dblur(0,10)')))
test('script units',eq(draw(q+motion,size=2),draw(p+d,size=2)))
test('full names',eq(m,draw(q+r'\~vmoe~motionblur(180)')) and eq(m,draw(p+r'\~vmoe~dblur(0,20)')))
for phase in (-180,0):
    test('phase '+str(phase),abs(center(draw(q+r'\motionblur(180,%d)'%phase))-center(m)-(10 if phase==0 else -10))<.15)
test('last tag wins',eq(m,draw(q+r'\dblur(90,20)'+motion)) and eq(m,draw(p+motion+d)))
test('animated shutter',eq(m,draw(q+r'\motionblur(0)\t(0,2000,\motionblur(360))')))
test('animated length',eq(m,draw(p+r'\dblur(0,40)\t(0,2000,\dblur(0,0))')))
test('constant blur on a small moving particle',eq(draw(r'\move(120,80,520,280)'+motion),draw(p+r'\dblur(26.565051,4.472136)')))
for tags in (r'\moves3(30,290,320,40,610,290)',r'\moves4(40,320,200,50,440,310,600,40)',r'\mover(320,180,320,180,0,360,90,90)',p+r'\t(\frz360)',p+r'\t(\fscx220\fscy10)',p+r'\jitter(80,80,80,80,40,7)',q+r'\bord5\shad3\1vc(&H0000FF&,&HFF0000&,&H0000FF&,&HFF0000&)'):
    path='m 0 0 l 132 0 132 14 0 14'
    a=draw(tags,path=path)
    b=draw(tags+motion,path=path)
    test('follows '+tags,b.any() and not eq(a,b))
timed=r'\move(120,180,520,180,800,1200)'
for tags in (timed+motion,p+r'\dblur(20,24)\t(\dblur(135,0))',p+r'\t(\frz360)'+motion,r'\moves3(20,40,320,300,600,40)'+motion):
    s=script(tags)
    for t in (1.,1.5,1.,.3,1.5,.8,.82,1.2,.82,.6):
        test('seek %.2f '%t+tags,eq(s.draw(t,(0,0,0))[:,:,0],draw(tags,t)))
    s.close()

# An independent reconstruction of the bilinear particle kernel. Keep it
# small enough for the fast path, and test the guard pixels on both sides.
dot='m 0 0 l 3 0 3 3 0 3'
src=draw(p,path=dot)[150:210,290:350]
for deg in (17,45,115,220,338):
    length=11.25
    angle=np.radians(deg)
    steps=int(np.ceil(length))+1
    ref=np.zeros_like(src)
    for step in range(steps):
        x,y=((step+.5)/steps-.5)*length*np.array([np.cos(angle),np.sin(angle)])
        for ix in (int(np.floor(x)),int(np.floor(x))+1):
            for iy in (int(np.floor(y)),int(np.floor(y))+1):
                ref+=np.roll(src,(iy,ix),axis=(0,1))*(1-abs(x-ix))*(1-abs(y-iy))/steps
    got=draw(p+r'\dblur(%d,%.2f)'%(deg,length),path=dot)[150:210,290:350]
    test('bilinear particle %d degrees'%deg,np.max(abs(ref-got))<2)
test('long axial exposure has no gaps',np.all(draw(p+r'\dblur(0,200)')[179,220:420]>0))
test('transform before shutter',eq(draw(p+r'\t(\frz360)'+motion),draw(p+motion+r'\t(\frz360)')))
test('animated direction at 90 degrees',eq(draw(p+r'\dblur(0,20)\t(\dblur(180,20))'),draw(p+r'\dblur(90,20)')))
test('static after move',eq(draw(timed+motion,1.8),draw(timed,1.8)))
test('static before move',eq(draw(timed+motion,.1),draw(timed,.1)))
test('reverse speed at symmetric exposure',eq(m,draw(r'\move(1320,180,-680,180)'+motion)))
# The renderer keeps multiple border pairs in separate coverage planes.
# Each one must move exactly once, even with a moving line and subpixel scales.
for rings in (r'\mbord(4,&H20A0F0&)',r'\mbord(3,&H40FFCC&,6,&H2060B0&)\mbsoft(0.75,1.5)'):
    test('border planes '+rings,eq(draw(q+rings+motion),draw(p+rings+d)))
test('fractional scale follows the same path',
     eq(draw(p+r'\fscx110.25\t(\fscx92.75)'+motion),
        draw(p+motion+r'\fscx110.25\t(\fscx92.75)')))
