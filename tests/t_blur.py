"""t_blur.py: \\blur, \\xblur and \\yblur of a box against the same blur worked out in Python, \\be against its own rule,
and what a soft edge must be: a faint glow has every level there is, and letters without blur are as they were"""
import math, numpy as np; from csri import Dll; from head import head
d=Dll(); W,H=640,360
def draw(text,style='Bare',back=(0,0,0),t=2.0,S=1):
    s=d.open((head(W,H,'')+'Dialogue: 0,0:00:01.00,0:00:09.00,%s,,0,0,0,,%s\n'%(style,text)).encode('utf-8-sig'),w=W*S,h=H*S); a=s.draw(t,back)[...,:3].astype(int); s.close(); return a
box='{\\an7\\pos(%g,%g)\\bord0%s\\p1}m 0 0 l %d 0 %d %d 0 %d{\\p0}'
def check(name,ok,say=''): print('%-70s'%name,'ok' if ok else 'WRONG','| '+say,flush=True)
def kernel(s):
    """the filter's weights: whole numbers of a Gaussian, as far as one and a half times its width"""
    n=lambda x: math.exp(-(x*x)/(2*s*s))/(s*math.sqrt(2*3.1415926535)); w=max(3,int(s*3+.5)|1); k=np.zeros(w); k[w//2]=int(n(0)*255)
    for x in range(1,w//2+1): k[w//2-x]=k[w//2+x]=int(n(x)*255+.5)
    return k/k.sum()
def soft(x0,y0,x1,y1,sx,sy):
    """the box's coverage blurred, 0 to 255"""
    def line(a,b,n,s): v=np.zeros(n+800); v[400+a:400+b]=1; v=np.convolve(v,kernel(s),'same') if s else v; return v[400:400+n]
    return 255*np.outer(line(y0,y1,H,sy),line(x0,x1,W,sx))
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
def be(a,n):
    """each pass: the mean of nine, less 7.5/16 of a 64th of full coverage where the nine are not the same"""
    a=a*255.0
    for _ in range(n):
        h=a[:,:-2]+2*a[:,1:-1]+a[:,2:]; s=(h[:-2]+2*h[1:-1]+h[2:])/16; m=a[1:-1,1:-1]; f=np.abs(s-m)<1e-9; b=a.copy(); b[1:-1,1:-1]=np.where(f,m,np.maximum(0,s-7.5/16*255/64)); a=b
    return a
c=np.zeros((H,W)); c[130:230,220:420]=1
for n in (1,2,3,5):
    g=draw(box%(220,130,'\\be%d'%n,200,200,100,100))[...,1]; w=be(c,n); w[:129]=w[231:]=0; w[:,:219]=w[:,421:]=0; i=(slice(129+n,231-n),slice(219+n,421-n)); e=np.abs(g-w)[i]; check('\\be%d inside the box'%n,e.max()<=1.2,'most %.2f'%e.max())
# the letters: opaque and not blurred, their edges are 64ths of full coverage; and full coverage is full
g=draw('{\\pos(320,180)}Stay sharp')[...,1]; v=np.unique(g); check('letters without blur have the 65 levels of 8 x 8 points',set(v)<=set((np.arange(65)*255+32)>>6) and v[-1]==255,'%d levels'%len(v))
g=draw(box%(100,100,'\\1c&H336699&',400,400,100,100),back=(9,9,9)); check('a filled box has exactly its colour',(g[110:190,110:490]==(0x33,0x66,0x99)).all() or (g[110:190,110:490]==(0x99,0x66,0x33)).all(),str(g[150,300]))
