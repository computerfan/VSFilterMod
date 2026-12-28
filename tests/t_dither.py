"""t_dither.py: \\dither. Every pixel has to be what the picture would be without rounding (worked out here, or had from the
same thing drawn in white, whose steps are finer) with the 8 x 8 pattern added and then cut to a whole level, wherever
the pattern begins; none strays by more than a level, and what is a whole level stays that, to the bit"""
import numpy as np; from csri import Dll; from head import head, T; from soft import soft, be
d=Dll(); W,H=640,360; N=8
def draw(lines,tags='',back=(0,0,0),t=2.0):
    lines=[lines] if isinstance(lines,str) else lines; s=d.open((head(W,H,tags)+''.join('Dialogue: 0,0:00:01.00,0:00:09.00,Bare,,0,0,0,,%s\n'%l for l in lines)).encode('utf-8-sig'),w=W,h=H); a=s.draw(t,back)[...,:3].astype(float); s.close(); return a
def check(name,ok,say=''): print('%-72s'%name,'ok' if ok else 'WRONG','| '+say,flush=True)
sq=lambda a: a.reshape(H//N,N,W//N,N,-1).mean((1,3))
Q=np.array([[((x^y)&1)<<5|(y&1)<<4|((x^y)&2)<<2|(y&2)<<1|((x^y)&4)>>1|(y&4)>>2 for x in range(8)] for y in range(8)]); Q=(Q+.5)/64
def even(name,got,true,most=0.06,pixel=1.05):
    """got: the picture; true: without rounding. The share of the soft pixels that are not true + pattern, cut, for the best
    of the 64 places the pattern can begin at; a rounded picture comes to a quarter of them"""
    on=(np.abs(true-np.round(true))>.02).any(-1); on&=(true>.02).any(-1); f=lambda a: min((a!=np.floor(true+np.tile(np.roll(Q,(i,j),(0,1)),(H//8,W//8))[:,:a.shape[1],None]))[on].mean() for i in range(8) for j in range(8))
    e,r,p,m=f(got),f(np.floor(true+.5)),np.abs(got-true).max(),(got-true)[on].mean(); check(name,on.sum()>2000 and e<=most and e<.6*r and p<=pixel and abs(m)<.03,'off the pattern %.1f%% (rounded %.0f%%) of %d; a pixel: most %.2f; mean %.3f'%(100*e,100*r,on.sum(),p,m))
box='{\\an7\\pos(%d,%d)\\bord0%s\\p1}m 0 0 l %d 0 %d %d 0 %d{\\p0}'
B=lambda tags,x=220,y=130,w=200,h=100: box%(x,y,tags,w,w,h,h)
G='\\1c&H503420&'; g=np.array([0x50,0x34,0x20])
# soft edges
for s in (2,6,12,30): even('\\blur%d of a dark box'%s,draw(B(G+'\\dither1\\blur%d'%s)),soft(220,130,420,230,s,s)[...,None]/255*g)
even('\\xblur20',draw(B(G+'\\dither1\\xblur20')),soft(220,130,420,230,20,0)[...,None]/255*g)
even('\\yblur20',draw(B(G+'\\dither1\\yblur20')),soft(220,130,420,230,0,20)[...,None]/255*g)
c=np.zeros((H,W)); c[130:230,220:420]=1; i=(slice(137,223),slice(227,413)); w=be(c,14); a=draw(B(G+'\\dither1\\be14')); e=np.abs(a-w[...,None]/255*g)[i]; check('\\be14 inside a dark box',e.max()<=1.35 and abs((a-w[...,None]/255*g)[i].mean())<0.05,'a pixel: most %.2f, mean %.3f'%(e.max(),(a-w[...,None]/255*g)[i].mean()))
# a dark thing is the same thing in white, times its colour. How white it is without rounding: the mean of 64 lines, one
# after the other, as the pattern begins at another place for each (and near what is drawn without \\dither)
def like(name,line,colour='\\1c&H%s&',t=2.0,near=1.05):
    k=lambda c,q: (lambda l: l if isinstance(l,list) else [l])(line(colour%c,q)); D='Dialogue: 0,%s,%s,Bare,,0,0,0,,%s\n'; at=lambda v: '0:%02d:%05.2f'%divmod(v,60); L=k('FFFFFF','\\dither1')
    L=L if len(L)%2 else ['']+L # (an odd number of lines each time, so that all 64 places come up)
    s=d.open((head(W,H,'')+''.join(D%(at(10*i+1),at(10*i+9),l) for i in range(64) for l in L)).encode('utf-8-sig'),w=W,h=H); w=sum(s.draw(10*i+t,(0,0,0))[...,:3].astype(float) for i in range(64))/64; s.close()
    p=np.abs(w-draw(k('FFFFFF',''),t=t)).max(); check(name+': in white as without it',p<=near,'a pixel: most %.2f'%p); even(name,draw(k('503420','\\dither1'),t=t),w/255*g,0.04)
# (\\be takes a little away wherever the coverage is not even, and the finer one is even nowhere on a slope)
like('\\blur20\\be3',lambda c,q: B(c+q+'\\blur20\\be3'),near=4.05)
like('a blurred border around letters',lambda c,q: '{\\pos(320,180)\\bord6\\blur14\\1a&HFF&%s%s}Glow'%(c,q),'\\3c&H%s&')
like('a blurred shadow',lambda c,q: '{\\pos(320,100)\\xshad0\\yshad150\\blur14\\1c&H000000&%s%s}Glow'%(c,q),'\\4a&H00&\\4c&H%s&')
like('\\kf: the two colours of a line, blurred',lambda c,q: '{\\pos(320,180)\\blur14%s%s\\kf200}Glow{\\kf500}ing'%(c,q),'\\1c&H%s&\\2c&H000000&')
like('a clip',lambda c,q: B(c+q+'\\blur20\\clip(m 200 100 l 440 160 420 260 200 240)'))
CAM='{\\camera(a)\\cpos(320,180,-700)\\ctarget(320,180,0)%s}'
like('\\dof on a card',lambda c,q: [CAM%'\\dof(300,14)','{\\3d(a)\\an5\\pos(320,180,-250)%s%s\\p1}m 0 0 l 200 0 200 60 0 60'%(c,q)])
like('\\dof, then \\blur',lambda c,q: [CAM%'\\dof(300,14)','{\\3d(a)\\an5\\pos(320,180,-250)\\blur3%s%s\\p1}m 0 0 l 200 0 200 60 0 60'%(c,q)])
like('\\shutter: a camera that moves',lambda c,q: ['{\\camera(a)\\shutter(360)\\cpos(-680,180,-700)\\ctarget(-680,180,0)\\t(0,2000,\\cpos(1320,180,-700)\\ctarget(1320,180,0))}','{\\3d(a)\\an5\\pos(320,180)%s%s\\p1}m 0 0 l 200 0 200 60 0 60'%(c,q)])
like('\\1noise with two stops',lambda c,q: B('%s\\1noise(150,0,2,3,0,1,0,0,0,100,0,%s,&H00000000&)'%(q,c),40,40,560,280),'&H00%s&')
like('\\mask with a noise of its own',lambda c,q: B(c+q+'\\mask(150,0,2,3,0,0.2,0.8)',40,40,560,280))
like('light on a card',lambda c,q: [CAM%'','{\\light(a)\\lpos(70,240,-220)\\lint90}','{\\3d(a)\\an5\\pos(320,180)\\mat(0.1,0.9,0)%s%s\\p1}m 0 0 l 560 0 560 280 0 280'%(c,q)])
# gradients. The first colour is top left, then top right, bottom left, bottom right; the bitmap is a pixel or two wider than the box
a=draw(B('\\dither1\\1vc(&H000000&,&H28121A&,&H000000&,&H28121A&)',0,40,640,240)); x=np.arange(W)/642; t=np.zeros((H,W,3)); t[40:280]=x[None,:,None]*np.array([0x28,0x12,0x1a]); even('\\1vc from black to a dark blue',a[:,3:-3],t[:,3:-3],0.12)
a=draw(B('\\dither1\\1c&HFFFFFF&\\1va(&HFF&,&HE0&,&HFF&,&HE0&)',0,40,640,240),back=(20,20,20)); x=(np.arange(W)+0.)/642; t=np.full((H,W,3),20.); t[40:280]=(20+235*x*31/255)[None,:,None]; e=np.abs(sq(a)-sq(t)).max(); check('\\1va: opacity from none to a little',e<0.25,'squares: most %.3f'%e)
# opacity
for back in ((20,20,20),(90,60,30)):
    for al in (0xF7,0xC1,0x80,0x05):
        a=draw(B(G+'\\dither1\\1a&H%02X&'%al,0,0,640,360),back=back); t=np.array(back)+(g-back)*(255-al)/255; check('opacity %02X on %d,%d,%d'%(al,*back),np.abs(sq(a)[1:-1,1:-1]-t).max()<=0.02 and np.abs(a-t)[2:-2,2:-2].max()<1.01,'squares: most %.3f'%np.abs(sq(a)[1:-1,1:-1]-t).max())
a=draw(B(G+'\\dither1\\fad(4000,0)',0,0,640,360),back=(9,9,9)); u=np.unique(a[2:-2,2:-2,0]); check('\\fad: two neighbouring levels, mixed',len(u)==2 and u[1]-u[0]==1,str(u))
# what is a whole level
for c,v in (('503420',(0x50,0x34,0x20)),('FFFFFF',(255,)*3),('000000',(0,)*3),('010203',(1,2,3))):
    a=draw(B('\\1c&H%s&\\dither1'%c,100,100,400,100),back=(77,5,250)); check('a plain box in %s is that, and the picture around it as it was'%c,(a[101:199,101:499]==v).all() and (a[:98]==(77,5,250)).all() and (a[202:]==(77,5,250)).all())
a,b=(draw('{\\pos(320,180)\\bord3%s}Plain text'%q,back=(60,60,60)) for q in ('\\dither1','')); full=(b==255).all(-1)|(b==0).all(-1); check('letters: the same inside, a level at the edge',(a[full]==b[full]).all() and np.abs(a-b).max()<=1.01,'most %d'%np.abs(a-b).max())
# the tag itself
P=lambda q: draw(B(G+'\\blur20'+q)); n,y=P(''),P('\\dither1')
check('\\dither, \\dither1 and \\~vmoe~dither(1) are the same',(P('\\dither')==y).all() and (P('\\~vmoe~dither(1)')==y).all() and (y!=n).any())
check('\\dither0 and \\r end it',(P('\\dither1\\dither0')==n).all() and (draw('{\\dither1\\r\\pos(320,180)\\blur9%s}Glow'%G)==draw('{\\pos(320,180)\\blur9%s}Glow'%G)).all())
check('nothing in a \\t changes it',(P('\\t(\\dither1)')==n).all() and (P('\\dither1\\t(\\dither0)')==y).all())
L='{\\pos(320,180)\\blur20\\dither1%s}Still'%G; check('the same in every frame',all((draw(L,t=q)==draw(L,t=2.0)).all() for q in (1.5,3.04,7.0)))
a=draw('{\\pos(320,180)\\blur20%s}One {\\dither1}two'%G); b=draw('{\\pos(320,180)\\blur20%s}One two'%G); check('for a part of a line: the rest as it was',(a!=b).any() and (a[:,:200]==b[:,:200]).all())
# many on one spot: each has the pattern in another place, so they add up to no grain
for n in (4,16):
    f=lambda q,c: ['{\\an7\\pos(120,80)\\bord0\\blur25%s\\1c&H%s&\\blend(add)\\p1}m 0 0 l 400 0 400 200 0 200'%(q,c)]*n
    a=draw(f('\\dither1','030303')); t=soft(120,80,520,280,25,25)[...,None]/255*3*n*np.ones(3); e=np.abs(sq(a)-sq(t)).max(); s=np.abs(a-t).max(); check('%d faint glows on one spot'%n,e<=0.12*n**.5 and s<=1.2*n**.5,'squares: most %.2f; a pixel: most %.1f'%(e,s))
# blend modes and groups
k=soft(220,130,420,230,20,20)[...,None]/255; bk=np.array([100,60,140.])
for m,f in (('add',lambda s: np.minimum(255,bk+s)),('scr',lambda s: 255-(255-s)*(255-bk)/255),('mult',lambda s: np.floor(bk*s/255))): a=draw(B(G+'\\dither1\\blur20\\blend(%s)'%m),back=(100,60,140)); t=bk+(f(g)-bk)*k; e=np.abs(sq(a)-sq(t)).max(); even('\\blend(%s)'%m,a,t) if m!='mult' else check('\\blend(mult)',e<=0.6,'squares: most %.3f'%e)
# (a group is laid on the film in whole levels and cut down, dither or not: that part stays)
t=bk+(g-bk)*k; on=k[...,0]>.02; a,b=((draw('{\\group(g)}'+B(G+q+'\\blur20'),back=(100,60,140))-t)[on] for q in ('\\dither1','')); check('in a group: as near as without',abs(a.mean())<=abs(b.mean())+.02 and np.abs(a).max()<=2.05,'mean %.2f, without %.2f; a pixel: most %.2f'%(a.mean(),b.mean(),np.abs(a).max()))
# a made tag
a=draw(B('\\~my~a()\\dither1',0,40,640,240),T('on fill','out = rgba(x / 6400, 0.02 + y / 9000, 0.05, 1)')); x,y=np.meshgrid(np.arange(W)+.5,np.arange(H)+.5); t=np.stack([0*x+.05,.02+y/9000,x/6400],-1)*255; t[:40]=t[280:]=0; even('a made tag on fill',a,t)
a=draw(B('\\1c&HFFFFFF&\\~my~a()\\dither1\\blur10',100,80,440,200),T('on fill','out = mix(out, rgba(0.1, 0.2, 0.3, 1), 0.9)')); t=soft(100,80,540,280,10,10)[...,None]/255*np.array([.37,.28,.19])*255; even('a made tag on a blurred fill, from what the paint was',a,t)
