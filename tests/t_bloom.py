"""t_bloom.py: glows of lines that follow one another are drawn as one; the picture must be that of the same glows drawn
one by one, which a line that draws nothing to be seen, put between them, makes them"""
import numpy as np; from csri import Dll; from head import head
d=Dll(); W,H=960,360; rnd=np.random.RandomState(4)
yy,xx=np.mgrid[0:H,0:W]; ramp=np.stack([20+40*xx/W,30+60*yy/H,90-50*xx/W],-1).astype(int)
def draw(lines,t=2.0,back=(24,18,12)):
    """lines: (layer, text)"""
    e=''.join('Dialogue: %d,0:00:01.00,0:00:09.00,Bare,,0,0,0,,%s\n'%l for l in lines); s=d.open((head(W,H,'')+e).encode('utf-8-sig'),w=W,h=H); a=s.draw(t,back)[...,:3].astype(int); s.close(); return a
apart='{\\pos(5,5)\\1a&HFE&\\1c&H000000&\\p1}m 0 0 l 1 0 1 1 0 1{\\p0}' # one pixel of next to nothing in a corner
def both(glows,**k):
    one=[(0,g) for g in glows]; many=[l for g in glows for l in ((0,g),(0,apart))]; return draw(one,**k),draw(many,**k)
def check(name,ok,say=''): print('%-66s'%name,'ok' if ok else 'WRONG','| '+say,flush=True)
def same(name,glows,most=1.5,**k):
    """a glow is rounded to 8 bits as it is laid on, with a pattern of 4 x 4 pixels: so the means of such squares are held
    against each other. (Many glows, each rounded by itself, stray by a few levels at single pixels.)"""
    a,b=both(glows,**k); m=lambda q: q.reshape(H//4,4,W//4,4,3).mean((1,3)); e=np.abs(m(a)-m(b)); one=np.abs(a-b).max(); lit=(np.abs(b-b[0,-1]).max(-1)>2).mean()
    check(name,e.max()<=most and one<=6 and abs((a-b).mean())<0.15 and lit>0.05,'squares: most %.2f, mean %.3f; a pixel: most %d; %.0f%% of the picture lit'%(e.max(),e.mean(),one,100*lit))
word='GLOWING'; at=lambda i,dx=0,dy=0: (150+110*i+dx,180+dy)
L=lambda tag,f=lambda i:'',dy=lambda i:0: ['{\\pos(%.2f,%.2f)%s%s}%s'%(*at(i,0,dy(i)),tag,f(i),c) for i,c in enumerate(word)]
B='\\1c&HFF9040&\\bloom(%s)'
same('a light for each letter',L(B%'6,0.45,5,1.3'))
same('letters that hop and turn',L(B%'6,0.6,5,1.3',lambda i:'\\frz%d\\fscx%d'%(i*13-30,80+i*9),lambda i:(-1)**i*23.7))
same('each of its own colour',L('\\bloom(5,0.8,4,1)',lambda i:'\\1c&H%02X%02X%02X&'%tuple(rnd.randint(0,256,3))))
same('each of its own strength and opacity',L('\\1c&H60C0FF&',lambda i:'\\bloom(5,%.2f,5,1.2)\\1a&H%02X&'%(0.2+0.35*i,i*30)))
same('strong ones over each other',['{\\pos(%d,180)%s}O'%(420+20*i,B%'4,2.5,4') for i in range(5)])
same('a narrow radius, eight levels: each its own',L(B%'0.6,1.2,8,1'),0)
same('a radius of 1, eight levels',L(B%'1,1.2,8,1'))
same('one level',L(B%'9,1.5,1'))
same('two radii in turn',L('\\1c&HFF9040&',lambda i:'\\bloom(%d,0.8,4)'%(3+5*(i%2))))
same('far apart: each its own',['{\\pos(%d,%d)%s}o'%(60+840*(i%2),60+240*(i//2),B%'3,1.5,3') for i in range(4)])
same('borders and shadows glow too',L(B%'4,0.6,4',lambda i:'\\bord4\\shad6\\3c&H3060FF&\\4c&H208020&'))
same('inside a clip',L(B%'6,0.8,5',lambda i:'\\clip(200,120,700,260)'))
same('some inside a clip',L(B%'6,0.8,5',lambda i:'\\clip(200,120,700,260)' if i%2 else ''))
same('inside a vector clip',L(B%'6,0.8,5',lambda i:'\\clip(m 100 100 l 800 60 900 300 60 280)'))
same('in a group that is added',[('{\\group(g,add)}'+l) for l in L(B%'6,0.8,5')])
# n glows on one spot are one glow of n times the strength
for g in ('','{\\group(g,add)}'):
    for n,k in ((5,2.5),(7,0.8),(7,0.2)):
        l=lambda K: g+'{\\pos(480,180)%s}O'%(B%('6,%g,5'%K)); a=draw([(0,l(k))]*n); t=draw([(0,l(k*n))]); m=lambda q: q.reshape(H//4,4,W//4,4,3).mean((1,3)); e=np.abs(m(a)-m(t)).max()
        check('%d x %.1f on one spot%s'%(n,k,', in a group' if g else ''),e<=1 and abs((a-t).mean())<0.05,'squares: most %.2f'%e)
# a strong glow fades out: the rows above and below a long bar get darker by less than a level until nothing is left
def fading(tag):
    """the faintest row of the glow that shows, in levels, and the largest step between two rows darker than 12"""
    v=draw([(0,'{\\an7\\pos(0,0)%s\\p1}m -400 176 l 1360 176 1360 184 -400 184{\\p0}'%tag)],back=(0,0,0))[...,:3].max(-1).astype(float)
    r=v.reshape(H//4,4,W).mean((1,2)); r=r[r>0]; low=r[r<12]; return r.min(),np.abs(np.diff(np.sort(low))).max() if len(low)>1 else 99
for tag in ('\\1c&HFF0000&\\bloom(12,45,3)','\\1c&HFFFFFF&\\bloom(12,45,3)','\\1c&H0000FF&\\bloom(5,16,4)'):
    f,s=fading(tag); check('a strong glow fades out: '+tag[1:],f<1 ,'faintest row %.2f levels, largest step below 12: %.2f'%(f,s))
# one line, and what lies between or above
one='{\\pos(480,180)%s}Alone'%(B%'5,1.6,5'); a,b=both([one]); check('one glow is what it was, to the bit',(np.abs(a-b)[8:]).max()==0)
text='{\\pos(480,180)\\1c&H20FF60&}between'; g1,g2='{\\pos(300,180)%s}First'%(B%'6,1.6,5'),'{\\pos(660,180)%s}Next'%(B%'6,1.6,5')
a=draw([(0,g1),(1,text),(2,g2)]); b=draw([(0,g1),(0,apart),(1,text),(1,apart),(2,g2),(2,apart)]); check('text between two glows is under the second, over the first',np.abs(a-b)[8:].max()==0)
a=draw([(0,g1),(0,g2),(1,text)]); m=draw([(1,text)],back=(0,0,0)); s=m[...,1]>=255; check('text above glows covers them',s.sum()>500 and (np.abs(a[s]-m[s]).max()<=1),'%d pixels'%s.sum())
# a hidden group of glows as a matte: it must be whole when it is read
M=['{\\group(m,hide)}'+l for l in L('\\1c&HFFFFFF&\\bloom(6,1.5,4)')]; full='{\\an7\\pos(0,0)\\1c&H00FFFF&\\mask(m,l)\\p1}m 0 0 l 960 0 960 360 0 360{\\p0}'
a=draw([(0,l) for l in M]+[(1,full)]); b=draw([l for g in M for l in ((0,g),(0,'{\\group(m,hide)}'+apart))]+[(1,full)]); e=np.abs(a-b)[8:]; check('glows of a hidden group are there when a mask reads them',e.max()<=4 and np.abs(a-(24,18,12)).max()>100,'most %d'%e.max())
# moving letters: the shared glow keeps still where the light does
F=['{\\move(%d,180,%d,%.1f,0,2000)%s}%s'%(150+110*i,150+110*i,180+(-1)**i*12,B%'6,0.45,5,1.3',c) for i,c in enumerate(word)]; q=[both(F,t=2+k*0.041) for k in range(8)]; e=max(np.abs(x-y).max() for x,y in q); st=[np.abs((q[k+1][0]-q[k][0])-(q[k+1][1]-q[k][1])).mean() for k in range(7)]; check('moving letters: no flicker from frame to frame',e<=4 and max(st)<=0.8,'most %d, change between frames off by %.3f on average'%(e,max(st)))
