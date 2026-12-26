"""t_layer.py: layers and passes in the real filter against the reference interpreter, given the same glyphs, pixel by pixel; then what is around them, and the \\mask of the line"""
import sys, re, time, numpy as np, ref, head as H; from csri import Dll; from head import head, T
np.seterr(all='ignore'); d=Dll(); BK=(64,48,32); bad=0
SH='m 0 0 l 180 0 90 60 180 150 0 150 60 80'; BOX=(230,100,180,150)   # a shape with a known box, at script pixels
def draw(tags,line,t=2.6,S=1,res=(640,360),more='',back=BK,style='Bare'):
    s=d.open((head(*res,tags)+more+f'Dialogue: 0,0:00:01.00,0:00:05.00,{style},,0,0,0,,{line}\n').encode('utf-8-sig'),None,res[0]*S,res[1]*S); a=s.draw(t,back)[...,:3][...,::-1].astype(float); s.close(); return a
def line(m,pre='\\1a&HFF&\\bord0'): return '{\\an7\\pos(%d,%d)\\p1%s%s}%s{\\p0}'%(BOX[0],BOX[1],pre,m,SH)
def cover(pre,S): return draw('',line('\\1c&HFFFFFF&\\3c&HFFFFFF&',pre),S=S,back=(0,0,0))[...,0]/255
def say(name,got,want,tol):
    global bad; e=np.abs(got-want); ok=e.max()<=tol; bad+=not ok; print('%-66s'%name,'ok' if ok else 'WRONG','| most %.1f mean %.3f'%(e.max(),e.mean()),flush=True)
def filt(decl,code,S,pre,use='\\~my~a()',**k):
    tags='vmoe tag my~a: %s\n'%decl+''.join('vmoe formula my~a%s: %s\n'%(' '+p if p else '',f) for p,fs in code.items() for f in fs); return draw(tags,line(use,pre+'\\1a&HFF&\\3a&HFF&'),S=S,**k)
def want(decl,code,S,pre,frame,t=1600.):
    """the reference's draw() at S video pixels to a script pixel: its frame is the video's, so the places it is given are changed to script pixels"""
    q=ref.Tag('my~a'); q.decl=decl; q.code={k:list(v) for k,v in code.items()}; ref.prepare(q); vals=ref.tagvalues(q,[],None); W=type('W',(),{})()
    W.cov=cover(pre.replace('\\bord8','\\bord0'),S); W.edge=np.maximum(cover(pre,S),W.cov); 
    j,i=np.where(W.edge>0); b=2 if 'blur' in pre else 0; X0,Y0,X1,Y1=BITS(pre,S); rc=int(np.ceil(np.clip(ref.run(q.reach,dict(vals,pics={})),0,1000)*S)); H0,W0=frame.shape[:2]
    X0-=rc; Y0-=rc; X1+=rc; Y1+=rc; bx,by,w,h=BOX; pics={'body':ref.reader(W.cov[None],.5/S,.5/S,1/S,False),'edge':ref.reader(W.edge[None],.5/S,.5/S,1/S,False),'video':ref.reader(np.concatenate([frame.transpose(2,0,1)/255,np.ones((1,H0,W0))]),.5/S,.5/S,1/S,True)}
    env=lambda x,y:dict(vals,x=x,y=y,bx=x-bx,by=y-by,w=float(w),h=float(h),px=1/S,t=t,now=t+1000,dur=4000.,dt=0.,width=640.,height=360.,pics=pics)
    for p in q.passes: pics[p['name']]=lambda x,y: ref.Col([np.zeros(np.broadcast(x,y).shape)]*4)
    for p in q.passes:
        st=1/p['scale']; c0=max(0,-rc-X0)//int(st); c1=int(np.ceil((min(X1,W0+rc)-X0)/st)); r0=max(0,-rc-Y0)//int(st); r1=int(np.ceil((min(Y1,H0+rc)-Y0)/st)); gx,gy=np.meshgrid(X0+(np.arange(c0,c1)+.5)*st,Y0+(np.arange(r0,r1)+.5)*st)
        z=ref.full(ref.paint(None,q.prog[p['name']],env(gx/S,gy/S)),gx.shape); pics[p['name']]=ref.reader(z,(X0+(c0+.5)*st)/S,(Y0+(r0+.5)*st)/S,st/S,False)
    x0,y0,x1,y1=max(X0,0),max(Y0,0),min(X1,W0),min(Y1,H0); gx,gy=np.meshgrid(np.arange(x0,x1)+.5,np.arange(y0,y1)+.5); o=np.clip(ref.full(ref.paint(None,q.prog[''],env(gx/S,gy/S)),gx.shape),0,1); out=frame.copy(); b=frame[y0:y1,x0:x1]/255; s=o[:3].transpose(1,2,0); a=o[3][...,None]
    B={'normal':s,'add':np.minimum(1,b+s),'scr':1-(1-b)*(1-s),'mult':b*s}[q.blend]; out[y0:y1,x0:x1]=(b+(B-b)*a)*255; return out
def BITS(pre,S):
    """the bitmap's place on the frame, found by a layer that is opaque over all of its area"""
    k=(pre,S)
    if k not in BITS.c: g=filt('on layer over',{'':['out = 1']},S,pre); j,i=np.where((g==255).all(-1)); BITS.c[k]=(int(i.min()),int(j.min()),int(i.max())+1,int(j.max())+1)
    return BITS.c[k]
BITS.c={}
gauss='exp(-i * i / 32)'
CASES=(('beams: 48 reads of body()','on layer behind; blend add; reach = far * 300; strength = 1.2 in 0..4; far = 0.5 in 0..0.9; sx = 320; sy = 60; tint = &H80D0FF&',{'':['s = sum(i, 0, 47, body(mix(x, sx, i / 48 * far), mix(y, sy, i / 48 * far)) * (1 - i / 48)) / 16','out = rgba(tint.r, tint.g, tint.b, clamp(s * strength, 0, 1) ^ 1.5)']},1.1),
 ('halo: two passes at a half','on layer behind; reach = size * 3; size = 12 in 1..100; tint = &HFF8040&; pass across 1/2; pass down 1/2',{'across':['out = sum(i, -12, 12, edge(x + i * size / 4, y) * '+gauss+') / 10'],'down':['out = sum(i, -12, 12, across(x, y + i * size / 4).r * '+gauss+') / 10'],'':['out = rgba(tint.r, tint.g, tint.b, clamp(down(x, y).r * 1.6, 0, 1))']},1.1),
 ('passes at 1, 1/4 and 1/8, all four channels','on layer over; reach = 25; pass p 1; pass q 1/4; pass r 1/8',{'p':['out = rgba(x / 640, body(x, y), y / 360, edge(x + 5, y))'],'q':['c = p(x, y); out = rgba(c.g, c.r, c.a, c.b * 2)'],'r':['c = q(x, y); out = c * 0.5 + p(x + 3, y) * 0.5'],'':['c = r(x, y); out = rgba(c.b, c.g, q(x, y).r, clamp(c.a, 0, 1))']},1.1),
 ('a pass reads itself and one that comes later: 0','on layer over; reach = 9; pass p 1/2; pass q 1/2',{'p':['out = rgba(0.25 + q(x, y).r, 0.5 + p(x, y).g, 0.75, 1)'],'q':['out = 1'],'':['out = p(x, y)']},1.1),
 ('values below 0 and above 1 are kept in a pass','on layer over; reach = 9; pass p 1',{'p':['out = rgba(-3, 7, x * 100, 1)'],'':['c = p(x, y); out = rgba(c.r + 3.5, c.g / 14, fract(c.b / 100 / 64), 1)']},1.6),
 ('video() turned and dimmed','on layer over; reach = 30; pass p 1/2',{'p':['out = video(640 - x, y)'],'':['c = p(x, y); out = rgba(c.r, c.g * 2, c.b, 0.7)']},1.1),
 ('screen','on layer over; reach = 20; blend scr',{'':['out = rgba(bx / w, by / h, 0.5, noise(x / 20, y / 20, now / 500, 2) + 0.5)']},1.1),
 ('multiply (8 bits, as \\blend(mult))','on layer over; reach = 20; blend mult',{'':['out = rgba(bx / w, by / h, 0.5, 0.75)']},2.6))
if __name__=='__main__':
    m='Dialogue: 0,0:00:00.00,0:00:09.00,Bare,,0,0,0,,{\\an7\\pos(0,0)\\p1\\1vc(&H2060A0&,&H80C040&,&H604080&,&H20E0E0&)}m 0 0 l 640 0 640 360 0 360{\\p0}\n'
    for n,dc,code,tol in CASES:
        for S,pre in ((1,'\\bord0'),(1,'\\bord8'),(2,'\\bord8')):
            fr=draw('','',S=S,more=m); say('%s, %d x%s'%(n,S,', a border' if '8' in pre else ''),filt(dc,code,S,pre,more=m),want(dc,code,S,pre,fr),tol)
    # ---- around them
    P=lambda c,k='on layer over; reach = 20': 'vmoe tag my~a: %s\nvmoe formula my~a: out = %s\n'%(k,c); full=P('&H00FF00&'); x0,y0,x1,y1=BITS('\\bord0',1); x0-=20; y0-=20; x1+=20; y1+=20
    def rect(a,b,c,e,col=(0,255,0),al=1.): f=np.zeros((360,640,3)); f[:]=BK[::-1]; f[b:e,a:c]=f[b:e,a:c]*(1-al)+np.array(col)*al; return f
    L=lambda m='',pre='\\bord0\\1a&HFF&\\3a&HFF&': line('\\~my~a()'+m,pre)
    say('a full layer covers the bitmap and its reach',draw(full,L()),rect(x0,y0,x1,y1),0)
    say('\\clip',draw(full,L('\\clip(300,120,330,200)')),rect(300,120,330,200),0)
    g=rect(x0,y0,x1,y1); g[120:200,300:330]=BK[::-1]; say('\\iclip',draw(full,L('\\iclip(300,120,330,200)')),g,0)
    say('\\clip with a drawing',draw(full,L('\\clip(m 300 120 l 330 120 330 200 300 200)')),rect(300,120,330,200),1)
    say('\\iclip with a drawing',draw(full,L('\\iclip(m 300 120 l 330 120 330 200 300 200)')),g,1)
    say('\\movevc moves the clip',draw(full,L('\\clip(m 300 120 l 330 120 330 200 300 200)\\movevc(20,10)')),rect(320,130,350,210),1)
    say('\\fad: half way',draw(full,L('\\fad(3200,0)')),rect(x0,y0,x1,y1,al=.5),1.1)
    say('\\r does not take it off',draw(full,L('\\r\\1a&HFF&\\bord0')),rect(x0,y0,x1,y1),0)
    v='vmoe tag my~a: on layer over; k = 0; reach = k * 10\nvmoe formula my~a: out = rgba(k / 4, 0, 0, 1)\n'
    say('\\t: half way from 0 to 4',draw(v,line('\\~my~a(0)\\t(0,3200,\\~my~a(4))','\\1a&HFF&\\bord0')),rect(x0,y0,x1,y1,(127.5,0,0)),1)
    glyph=line('\\1c&HFFFFFF&','\\bord0'); base=draw('',glyph)
    b1=draw(P('&H00FF00&','on layer behind; reach = 20'),line('\\1c&HFFFFFF&\\~my~a()','\\bord0')); c=cover('\\bord0',1)[...,None]; say('behind: the glyphs lie on it',b1,rect(x0,y0,x1,y1)*(1-c)+255*c,2.1)
    say('video() of a layer over the line sees the line',draw(P('rgba(1 - video(x, y).r, 0, 0, 1)'),line('\\1c&HFFFFFF&\\~my~a()','\\bord0'))[y0:y1,x0:x1,0],255-base[y0:y1,x0:x1,0],1)
    say('an edge fill with a hole shows the layer under it',draw(P('&H00FF00&','on layer behind')+'vmoe tag my~b: on fill\nvmoe formula my~b: out = rgba(1, 1, 1, 0)\n',line('\\~my~a()\\~my~b()','\\bord0')),rect(x0+20,y0+20,x1-20,y1-20),0)
    e=lambda **k:'{\\an7\\pos(100,100)}ab cd{\\b0}ef\\Ngh%s'%k.get('m','')
    one=draw(P('rgba(body(x, y), bx / w, by / h, 1)','on layer over; reach = 5'),e().replace('}ab','\\~my~a()}ab')); bod=draw('',e(),back=(0,0,0)); j,i=np.where(one[...,2]!=BK[0]); a=slice(j.min(),j.max()+1),slice(i.min(),i.max()+1)
    say('many words and two lines: one picture, one box',one[a][...,0],bod[a][...,0],1); print('   the box runs from',one[a][...,1:].min((0,1)),'to',one[a][...,1:].max((0,1)))
    gr='{\\group(q)\\an7\\pos(230,100)\\p1\\bord0%s}'+SH+'{\\p0}'; say('in a \\group',draw(P('&H00FF00&','on layer behind; reach = 20'),gr%'\\1a&HFF&\\~my~a()'),rect(x0,y0,x1,y1),1)
    say('in a \\group, half opaque',draw(P('rgba(0, 1, 0, 0.5)','on layer behind; reach = 20'),gr%'\\1a&HFF&\\~my~a()'),rect(x0,y0,x1,y1,al=.5),2)
    say('an unknown blend turns it off',draw(P('&H00FF00&','on layer over; blend glass'),L()),rect(0,0,0,0),0)
    say('off the frame: nothing',draw(full,line('\\~my~a()','\\bord0').replace('pos(230,100)','pos(-900,100)')),rect(0,0,0,0),0)
    f2='vmoe tag my~a: on fill; pass p 1/2\nvmoe formula my~a p: out = rgba(bx / w, by / h, body(x, y), 1)\nvmoe formula my~a: out = p(x, y)\n'; f1='vmoe tag my~a: on fill\nvmoe formula my~a: out = rgba(bx / w, by / h, 1, 1)\n'
    m=np.zeros((360,640,1)); m[110:240,295:312]=1; say('a pass on a fill',draw(f2,line('\\~my~a()','\\bord0'))*m,draw(f1,line('\\~my~a()','\\bord0'))*m,1.1)
    # ---- \mask(name) covers the layers as it does the letters
    M=lambda t: 'Dialogue: 0,0:00:01.00,0:00:05.00,Bare,,0,0,0,,{\\an7\\pos(0,0)\\bord0\\group(m,hide)%s\n'%t; hole=M('\\p1}m 300 120 l 330 120 330 200 300 200')
    say('\\mask(m): a full layer in the box of the matte',draw(full,L('\\mask(m)'),more=hole),rect(300,120,330,200),0)
    say('\\mask(m,a,1,0): outside of it',draw(full,L('\\mask(m,a,1,0)'),more=hole),g,0)
    say('\\mask in a \\t',draw(full,L('\\mask(m,a,0,1)\\t(0,3200,\\mask(m,a,1,3))'),more=hole),rect(300,120,330,200,al=1/3),1.1)
    say('no such group: nothing',draw(full,L('\\mask(none)')),rect(0,0,0,0),0); say('no such group, turned around: all of it',draw(full,L('\\mask(none,a,1,0)')),rect(x0,y0,x1,y1),0)
    say('\\mask alone takes it off',draw(full,L('\\mask(m)\\mask'),more=hole),rect(x0,y0,x1,y1),0)
    say('\\mask with numbers leaves the layer whole',draw(full,L('\\mask(2,3,1)')),rect(x0,y0,x1,y1),0)
    say('\\mask(m) in a \\group',draw(P('&H00FF00&','on layer behind; reach = 20'),gr%'\\1a&HFF&\\~my~a()\\mask(m)',more=hole),rect(300,120,330,200),1)
    soft=M('\\blur12\\1vc(&H2010F0&,&HE04020&,&H20D060&,&HF0E0A0&)\\p1}m 180 90 l 380 90 380 230 180 230'); two='vmoe tag my~a: on layer over%s\nvmoe formula my~a: out = rgba(0.2, 0.8, 0.4, body(x, y))\n'
    for ch in ('m','m,l','m,r','m,g','m,b','m,rgb','m,l,0.2,0.7,2','m,a,0.9,0.1'):
        say('\\mask(%s): a layer as the letters'%ch,draw(two%'',L('\\mask(%s)'%ch),more=soft),draw('',line('\\1c&H66CC33&\\mask(%s)'%ch,'\\bord0'),more=soft),2.1)
    for bl in ('add','scr','mult','over'):
        for ch in ('m','m,rgb'): say('... blend %s, \\mask(%s)'%(bl,ch),draw(two%('; blend '+bl),L('\\mask(%s)'%ch),more=soft),draw('',line('\\1c&H66CC33&\\blend(%s)\\mask(%s)'%(bl,ch),'\\bord0'),more=soft),2.6)
    w2=lambda a,b: draw(P('rgba(1, 0, 0, 0.5)','on layer over; reach = 5'),'{\\an7\\pos(240,110)\\1a&HFF&\\~my~a()%s}ab {%s}cd'%(a,b),more=hole)
    say('the \\mask at the first letters counts',w2('\\mask(m)','\\mask'),w2('\\mask(m)',''),0); say('... and none there is none',w2('','\\mask(m)'),w2('',''),0)
    print('WRONG: %d'%bad if bad else 'all as wanted')
