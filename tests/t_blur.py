"""t_blur.py: \\blur, \\xblur and \\yblur of a box against the same blur worked out in Python, \\be against its own rule,
and what a soft edge must be: a faint glow has every level there is, and letters without blur are as they were"""
import numpy as np; from csri import Dll; from head import head; from soft import soft, be
d=Dll(); W,H=640,360
def draw(text,style='Bare',back=(0,0,0),t=2.0,S=1):
    s=d.open((head(W,H,'')+'Dialogue: 0,0:00:01.00,0:00:09.00,%s,,0,0,0,,%s\n'%(style,text)).encode('utf-8-sig'),w=W*S,h=H*S); a=s.draw(t,back)[...,:3].astype(int); s.close(); return a
box='{\\an7\\pos(%g,%g)\\bord0%s\\p1}m 0 0 l %d 0 %d %d 0 %d{\\p0}'
def check(name,ok,say=''): print('%-70s'%name,'ok' if ok else 'WRONG','| '+say,flush=True)
for s in (0.6,1,2,3.5,5.3,6,8,12,20,33,45,60):
    g=draw(box%(220,130,'\\blur%g'%s,200,200,100,100))[...,1]; e=np.abs(g-soft(220,130,420,230,s,s)); check('\\blur%g of a box'%s,e.max()<=1.01,'most %.2f mean %.3f'%(e.max(),e.mean()))
for s in (2,9,30):
    for n,a in (('x',(s,0)),('y',(0,s))):
        g=draw(box%(220,130,'\\%sblur%g'%(n,s),200,200,100,100))[...,1]; e=np.abs(g-soft(220,130,420,230,*a)); check('\\%sblur%g of a box'%(n,s),e.max()<=1.01,'most %.2f mean %.3f'%(e.max(),e.mean()))
# half outside the frame: the part that shows is the same
g=draw(box%(-100,130,'\\blur20',200,200,100,100))[...,1]; e=np.abs(g-soft(-100,130,100,230,20,20)); check('\\blur20 of a box half outside the frame',e.max()<=1.01,'most %.2f'%e.max())
# a wide edge: another level at every pixel, and in a faint glow every level there is, one after the other
r=draw(box%(120,60,'\\blur40',400,400,240,240))[180,:320,1]; r=r[(r>0)&(r<255)]; check('\\blur40: the edge climbs at every pixel',np.diff(r).min()>=1 and np.diff(r).max()<=4,'%d levels, steps %d to %d'%(len(r),np.diff(r).min(),np.diff(r).max()))
for c in ('FFFFFF','808080','303030'):
    r=draw(box%(120,165,'\\blur60\\1c&H%s&'%c,400,400,30,30))[180,:320,1]; check('\\blur60 of a flat box in %s has every level up to its brightest'%c,list(np.unique(r))==list(range(r.max()+1)) and np.diff(r).max()==1,'%d levels'%len(np.unique(r)))
# opacity: the blurred box half transparent, on grey
g=draw(box%(220,130,'\\blur12\\1a&H80&',200,200,100,100),back=(100,100,100))[...,1]; k=soft(220,130,420,230,12,12)/255*127/255; e=np.abs(g-(100+155*k)); check('\\blur12 at half opacity on grey',e.max()<=1.6,'most %.2f'%e.max())
# \be
c=np.zeros((H,W)); c[130:230,220:420]=1
for n in (1,2,3,5,.5,1.5,2.7,9,20):
    g=draw(box%(220,130,'\\be%g'%n,200,200,100,100))[...,1]; r=int((n/4)**.5+.5); m=int(n+1); w=be(c,n); w[:130-r]=w[230+r:]=0; w[:,:220-r]=w[:,420+r:]=0; i=(slice(129+m,231-m),slice(219+m,421-m)); e=np.abs(g-w)[i]; check('\\be%g inside the box'%n,e.max()<=1.2,'most %.2f'%e.max())
    y,x=np.nonzero(g); o=r-(n%1==0); check('... and to the left and up it reaches as far as in Masaiki\'s VSFilterMod',(220-x.min(),130-y.min())==(o,o),'%d and %d pixels, there %d'%(220-x.min(),130-y.min(),o))
a,b,m=(draw(box%(220,130,q,200,200,100,100),t=5) for q in ('\\be2','\\be1','\\be1\\t(3000,5000,\\be2)')); check('\\t(\\be2) goes from \\be1 to \\be2 through every strength between',(m==draw(box%(220,130,'\\be1.5',200,200,100,100))).all() and not (m==a).all() and not (m==b).all())
# a large \be works in tiles and a wide border of a simple shape has a way of its own: neither may show. A dot far away in the same drawing moves the tiles, and gives the rows more than one piece.
# \be leaves the outermost pixels of its picture as they are, so both drawings have a dot there
oval='m 200 150 b 200 95 270 60 370 60 b 470 60 540 95 540 150 b 540 205 470 240 370 240 b 270 240 200 205 200 150'; slant='m 210 70 l 530 120 420 250 230 200'
for q in ('\\be4','\\be17','\\be60','\\be33.4','\\bord9','\\bord20','\\bord30\\3a&H60&','\\bord10\\be60','\\bord12\\be20\\1a&HFF&\\3c&HFFFFFF&','\\bord9\\blur4'):
    for name,form in (('an oval',oval),('a slanted shape',slant)):
        a,b=(draw('{\\an7\\pos(0,0)\\bord0%s\\p1}%s'%(q,form+more))[30:,100:] for more in (' m 0 0 l 3 0 3 3 0 3',' m 13 9 l 16 9 16 12 13 12 m 15 150 l 18 150 18 153')); check('%s of %s is the same wherever a dot far away in the drawing is'%(q,name),a.any() and (a==b).all(),'most %d'%np.abs(a-b).max())
c=np.zeros((H,W)); c[60:300,100:540]=1; g=draw(box%(100,60,'\\be60',440,440,240,240))[...,1]; e=np.abs(g-be(c,60))[121:239,161:479]; check('\\be60 inside a large box',e.max()<=1.2,'most %.2f'%e.max())
# the letters: opaque and not blurred, their edges are 64ths of full coverage; and full coverage is full
g=draw('{\\pos(320,180)}Stay sharp')[...,1]; v=np.unique(g); check('letters without blur have the 65 levels of 8 x 8 points',set(v)<=set((np.arange(65)*255+32)>>6) and v[-1]==255,'%d levels'%len(v))
g=draw(box%(100,100,'\\1c&H336699&',400,400,100,100),back=(9,9,9)); check('a filled box has exactly its colour',(g[110:190,110:490]==(0x33,0x66,0x99)).all() or (g[110:190,110:490]==(0x99,0x66,0x33)).all(),str(g[150,300]))
