"""t_samples.py: "samples 4", 8 and 16 of a made tag: every pixel is the mean of the last formulas at the places that graphics
cards take, worked out here once more; how colours and opacity go into it, what is asked once only, and mistakes"""
import numpy as np; from csri import Dll; from head import head, T
d=Dll(); W,H=640,360; AT={1:((0,0),),4:((-2,-6),(6,-2),(-6,2),(2,6)),8:((1,-3),(-1,3),(5,1),(-3,-5),(-5,5),(-7,-1),(3,7),(7,-7)),16:((1,1),(-1,-3),(-3,2),(4,-1),(-5,-2),(2,5),(5,3),(3,-5),(-2,6),(0,-7),(-4,-6),(-6,4),(-8,0),(7,-4),(6,7),(-7,-8))}
def draw(tags,line,S=1,back=(0,0,0),t=2.0):
    s=d.open((head(W,H,tags)+'Dialogue: 0,0:00:01.00,0:00:05.00,Bare,,0,0,0,,%s\n'%line).encode('utf-8-sig'),w=W*S,h=H*S); a=s.draw(t,back)[...,2::-1].astype(float); s.close(); return a
def check(name,ok,say=''): print('%-66s'%name,'ok' if ok else 'WRONG','| '+say,flush=True)
full='{\\an7\\pos(0,0)\\1c&HFFFFFF&%s\\p1}m 0 0 l 640 0 640 360 0 360{\\p0}'
def mean(f,n,S,back):
    """f(x, y): red, green, blue, opacity, 0 to 1, at script pixels; what the frame must be"""
    c=np.zeros((H*S,W*S,3)); o=np.zeros((H*S,W*S,1)); x,y=np.meshgrid(np.arange(W*S)+.5,np.arange(H*S)+.5)
    for a,b in AT[n]: v=np.stack(np.broadcast_arrays(*f((x+a/16)/S,(y+b/16)/S),x)[:4],-1); c+=v[...,:3]*v[...,3:]; o+=v[...,3:]
    return (np.array(back)*(1-o/n)+c/n*255)
def say(name,got,want,most): e=np.abs(got-want)[2:-2,2:-2]; check(name,e.max()<=most,'most %.2f mean %.3f'%(e.max(),e.mean()))
# (a width at which no edge goes through the middle of a pixel, where the last bit would say which side it is on)
band='fract((x * 0.8 + y * 0.6) / 7.3137) < 0.5'; isband=lambda x,y: (x*.8+y*.6)/7.3137%1<.5
for n in (1,4,8,16):
    q='' if n==1 else '; samples %d'%n
    for S in (1,2):
        f=lambda x,y: (np.where(isband(x,y),.9,.1),np.where(isband(x,y),.2,.7),.4,1.); say('bands on fill, samples %d, %d pixels to a script pixel'%(n,S),draw(T('on fill'+q,'out = '+band+' ? rgba(0.9, 0.2, 0.4, 1) : rgba(0.1, 0.7, 0.4, 1)'),full%'\\~my~a()',S),mean(f,n,S,(0,0,0)),1.1)
# a colour where nothing is counts for nothing: green at opacity 0 does not come into the red
f=lambda x,y: (np.where(isband(x,y),1.,0.),np.where(isband(x,y),0.,1.),0.,np.where(isband(x,y),1.,0.)); code='out = '+band+' ? rgba(1, 0, 0, 1) : rgba(0, 1, 0, 0)'
for n in (4,8,16): say('opacity: a colour of opacity 0 counts for nothing, samples %d'%n,draw(T('on fill; samples %d'%n,code),full%'\\~my~a()',back=(200,40,100)[::-1]),mean(f,n,1,(200,40,100)),1.6)
for n in (1,8): say('the same as a layer, samples %d'%n,draw(T('on layer over; samples %d'%n,code),full%'\\1a&HFF&\\~my~a()',back=(200,40,100)[::-1]),mean(f,n,1,(200,40,100)),1.1)
f=lambda x,y: (np.where(isband(x,y),.6,0.),0.,.2,1.); t=np.minimum(255,np.array((90,90,90))+mean(f,8,1,(0,0,0))); say('a layer that is added',draw(T('on layer behind; blend add; samples 8','out = rgba('+band+' ? 0.6 : 0, 0, 0.2, 1)'),full%'\\1a&HFF&\\~my~a()',back=(90,90,90)),t,1.1)
# values beyond 0 and 1 are cut in each sample, not in the mean
f=lambda x,y: (np.where(isband(x,y),1.,0.),0.,0.,1.); say('each answer is kept between 0 and 1',draw(T('on fill; samples 8','out = rgba('+band+' ? 9 : -9, 0, 0, 1)'),full%'\\~my~a()'),mean(f,8,1,(0,0,0)),1.1)
# the same without them
soft='out = rgba(x / 640, y / 360, 0.5 + 0.4 * sin(x / 60), 1)'; a,b=(draw(T('on fill'+q,soft),full%'\\~my~a()') for q in ('','; samples 8')); check('a soft formula stays as it is',np.abs(a-b).max()<=1,'most %d'%np.abs(a-b).max())
hard='out = '+band+' ? 1 : 0'; a,b=(draw(T('on fill'+q,hard),full%'\\~my~a()') for q in ('','; samples 1')); check('samples 1 is what there is without the item',(a==b).all())
one='on layer over; pass p 1'; f2=lambda q: 'vmoe tag my~a: %s%s\nvmoe formula my~a p: out = %s ? 1 : 0\nvmoe formula my~a: out = rgba(p(x, y).r, 0, 0, 1)\n'%(one,q,band)
a,b=draw(f2(''),full%'\\1a&HFF&\\~my~a()'),draw(f2('; samples 16'),full%'\\1a&HFF&\\~my~a()'); m=np.abs(a-b)[4:-4,4:-4,0]; check('a pass is made once: read between its pixels',(a!=b).any() and set(np.unique(a[4:-4,4:-4,0]))<={0.,255.},'most %d'%m.max())
# turned letters, inside them: against the mean of the picture moved about within a pixel, in eighths
x='{\\an5\\pos(%g,%g)\\fs150\\frz17\\1c&HFFFFFF&\\~my~a()}bands'; code='out = fract((lx + ly) / 24) < 0.5 ? rgba(0, 0, 0, 1) : out'
v=np.array([.5]+[1]*7+[.5])/8; r=sum(v[i]*v[j]*draw(T('on fill',code),x%(320+(i-4)/8,180+(j-4)/8)) for i in range(9) for j in range(9)); w=draw(T('on fill','out = out'),x%(320,180))[...,0]==255
for i in (1,2): w=w&np.roll(w,i,0)&np.roll(w,-i,0)&np.roll(w,i,1)&np.roll(w,-i,1)
e=[np.sqrt(((draw(T('on fill; samples %d'%n,code),x%(320,180))-r)[w]**2).mean()) for n in (1,4,8,16)]; check('stripes in turned letters: more samples, less error',e[1]<.55*e[0] and e[2]<.75*e[1] and e[3]<=e[2]*1.02,' '.join('%.2f'%q for q in e))
# mistakes, and names
plain=draw('',full%''); on=lambda decl,code='out = 0': (draw(T(decl,code),full%'\\~my~a()')!=plain).any()
check('a good one is drawn',on('on fill; samples 8') and on('samples 16; on fill') and on('on fill;samples   4'))
for q in ('samples','samples 2','samples 3','samples 32','samples 0','samples -4','samples 8.5','samples 08','samples x','samples 4 8','samples 4; samples 4'): check('"%s" turns the tag off'%q,not on('on fill; '+q))
check('a value may be called samples',on('on fill; samples = 3','out = samples > 2.5 && samples < 3.5 ? 0 : 1') and on('on fill; samples = 3; samples 8','out = samples > 2.5 && samples < 3.5 ? 0 : 1'))
long='out = sum(i, 1, 250, sin(x * i)) * 0'; check('the steps of all samples count for the limit',on('on fill',long) and not on('on fill; samples 16',long))
a=draw(T('on shape; samples 4','out = body(x + 9, y)'),full%'\\~my~a()'); check('not for a shape',(a==plain).all())
a=draw(T('on curve; samples 4','out = p'),full%'\\t(\\~my~a()\\1c&H000000&)'); b=draw('',full%'\\t(\\1c&H000000&)'); check('not for a curve: the \\t goes evenly',np.abs(a-b).max()<=1)
