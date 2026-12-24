"""t_sim.py: sims in the real filter against the rules written once more in Python (ref.py works out the formulas); then seeking, playing, moving"""
import sys, time, random, numpy as np, ref, t_layer as L; from t_layer import draw, line, cover, BOX, BK, SH, d, head
np.seterr(all='ignore'); bad=0; PRE='\\bord0'; R=ref
def say(n,g,w,tol):
    global bad; e=np.abs(g-w); ok=e.max()<=tol; bad+=not ok; print('%-70s'%n,'ok' if ok else 'WRONG','| most %.1f mean %.3f'%(e.max(),e.mean()),flush=True)
def tags(decl,code): return 'vmoe tag my~a: %s\n'%decl+''.join('vmoe formula my~a%s: %s\n'%(' '+p if p else '',f) for p,fs in code.items() for f in fs)
def filt(decl,code,t,S=1,use='\\~my~a()',pos='',**k):
    l=line(use,PRE+'\\1a&HFF&\\3a&HFF&'); l=l.replace('\\pos(%d,%d)'%BOX[:2],pos) if pos else l; return draw(tags(decl,code),l,t=t,S=S,**k)
def want(decl,code,t,S=1,vals=None,move=None,frame=None):
    """vals(ms) -> {name: value}; move(ms) -> dx, dy script pixels since the start; t: seconds of the script, the line starts at 1"""
    ms=(t-1)*1000.; q=R.Tag('my~a'); q.decl=decl; q.code={k:list(v) for k,v in code.items()}; R.prepare(q); base=R.tagvalues(q,[],None); V=lambda m: dict(base,**{k:R.value(repr(x)) if not isinstance(x,float) else x for k,x in (vals(m) if vals else {}).items()}); mv=move or (lambda m:(0.,0.))
    cov=cover(PRE,S); bx,by,w,h=BOX; reach=max(float(np.clip(R.run(q.reach,dict(V(m),pics={})),0,1000)) for m in (0,1e9)); ends=[mv(0),mv(1e9)]
    A=(max(0,bx+min(e[0] for e in ends)-reach),max(0,by+min(e[1] for e in ends)-reach),min(640,bx+w+max(e[0] for e in ends)+reach),min(360,by+h+max(e[1] for e in ends)+reach))
    sims=[p for p in q.passes if p['sim']]; ev=sims[0]['every']; G={}; st={}
    for p in sims:
        c=int(round(1/p['scale'])); c0,r0=int(A[0]//c),int(A[1]//c); W,H=int(np.ceil(A[2]/c))-c0,int(np.ceil(A[3]/c))-r0; x,y=np.meshgrid((c0+np.arange(W)+.5)*c,(r0+np.arange(H)+.5)*c)
        k=c*S; big=np.pad(cov,((0,(-cov.shape[0])%k),(0,(-cov.shape[1])%k))); mean=big.reshape(big.shape[0]//k,k,-1,k).mean((1,3)); G[p['name']]=(x,y,c,mean); st[p['name']]=np.zeros((4,H,W))
    rd=lambda n,z: R.reader(z,G[n][0][0,0],G[n][1][0,0],G[n][2],False)
    pics={n:rd(n,z) for n,z in st.items()}; prev=dict(st); at=min(ms/ev,1800); K=min(int(at)+1,1800)
    def env(x,y,m,px,dt): dx,dy=mv(m); return dict(V(m),x=x,y=y,bx=x-bx-dx,by=y-by-dy,w=float(w),h=float(h),px=px,t=m,now=m+1000,dur=DUR,dt=dt,width=640.,height=360.,pics=pics)
    for i in range(1,K+1):
        prev=dict(st); m=i*ev; dx,dy=mv(m)
        for p in sims:
            n=p['name']; x,y,c,mean=G[n]; b=R.reader(mean[None],c/2+dx,c/2+dy,c,False); pics['body']=pics['edge']=b
            for _ in range(p['repeat']): st[n]=R.full(R.paint(None,q.prog[n],env(x,y,float(m),float(c),ev/1000)),x.shape); pics[n]=rd(n,st[n])
    f=at-(K-1)
    for n in st: pics[n]=rd(n,prev[n]+(st[n]-prev[n])*f)
    b=draw('','',t=t,S=S)/255 if frame is None else frame/255; dx,dy=mv(ms); pics['body']=pics['edge']=R.reader(cov[None],.5/S+dx,.5/S+dy,1/S,False); gx,gy=np.meshgrid((np.arange(640*S)+.5)/S,(np.arange(360*S)+.5)/S)
    o=np.clip(R.full(R.paint(None,q.prog[''],env(gx,gy,ms,1/S,0.)),gx.shape),0,1); q=L.BITS(PRE,S); u=lambda v:int(np.ceil(v)); B=(min(q[0]-u(reach*S)+int(np.floor(dx*S)),int(A[0]*S)),min(q[1]-u(reach*S)+int(np.floor(dy*S)),int(A[1]*S)),max(q[2]+u(reach*S)+u(dx*S),u(A[2]*S)),max(q[3]+u(reach*S)+u(dy*S),u(A[3]*S))); o[3]*=(gx*S>=B[0])&(gx*S<B[2])&(gy*S>=B[1])&(gy*S<B[3]); return (b+(o[:3].transpose(1,2,0)-b)*o[3][...,None])*255
DUR=4000.
drift=('on layer behind; reach = 60; speed = 60; life = 1200; sim cloud 1/2 every 33',{'cloud':['vx = noise(bx / 45, by / 45, t / 4000, 2) * speed * 2; vy = (noise(bx / 45 + 9, by / 45, t / 4000, 2) * 2 - 0.7) * speed','out = max(cloud(x - vx * dt, y - vy * dt).r * exp(-dt * 1000 / life), body(x, y))'],'':['out = rgba(0.9, 0.7, 0.5, cloud(x, y).r * 0.8)']})
fluid=('on layer behind; reach = 60; rise = 90; swirl = 60; sim push 1/4 every 33; sim press 1/4 every 33 repeat 12; sim flow 1/4 every 33; sim ink 1/3 every 33',{'push':['v = flow(x - flow(x, y).r * dt, y - flow(x, y).g * dt); d = ink(x, y).r','out = rgba(v.r * 0.995 + d * swirl * noise(bx / 25, by / 25, t / 900, 2) * dt * 8, v.g * 0.995 - d * rise * dt * 4, (push(x + px, y).r), 1)'],
 'press':['g = push(x + px, y).r - push(x - px, y).r + push(x, y + px).g - push(x, y - px).g','out = (press(x - px, y).r + press(x + px, y).r + press(x, y - px).r + press(x, y + px).r - g * px / 2) / 4'],'flow':['v = push(x, y); out = rgba(v.r - (press(x + px, y).r - press(x - px, y).r) / 2 / px, v.g - (press(x, y + px).r - press(x, y - px).r) / 2 / px, 0, 1)'],'ink':['v = flow(x, y); out = max(ink(x - v.r * dt, y - v.g * dt).r * 0.985, body(x, y) * 0.9)'],'':['out = rgba(0.88, 0.88, 0.94, ink(x, y).r)']})
if __name__=='__main__':
    for n,c in (('drift',drift),('fluid',fluid)):
        for t,S in ((1.0,1),(1.02,1),(1.5,1),(3.21,1),(2.2,2)): say('%s at %.2f s, %d x'%(n,t-1,S),filt(*c,t,S),want(*c,t,S),1.6)
    # values on the way, a line that moves
    g=(drift[0]+'; many = 1; hue = &HFF8040&',dict(drift[1],cloud=[drift[1]['cloud'][0],drift[1]['cloud'][1].replace('body(x, y)','body(x, y) * many')])); th=lambda m:{'many':float(np.clip((m-300)/500,0,1)**1.0)*1.0}
    say('a value by \\t: none, then more and more',filt(*g,2.1,use='\\~my~a(,,0)\\t(300,800,\\~my~a(,,1))'),want(*g,2.1,vals=th),1.6)
    mv=lambda m:(np.trunc((BOX[0]*8+np.clip((m-200)/1500,0,1)*75*8))/8-BOX[0],np.trunc((BOX[1]*8+np.clip((m-200)/1500,0,1)*40.5*8))/8-BOX[1])
    a=filt(*drift,2.35,pos='\\move(230,100,305,140.5,200,1700)'); w=want(*drift,2.35,move=mv); say('\\move: the cloud stays behind',a,w,8)
    mvs=[filt(*drift,x,pos='\\move(230,100,305,140.5,200,1700)') for x in (2.3,2.31,2.35)]; say('\\move: the same after other frames',mvs[2],a,0)
    # playing, seeking, going back
    for n,c in (('drift',drift),('fluid',fluid)):
        s=d.open((head(640,360,tags(*c))+'Dialogue: 0,0:00:01.00,0:00:05.00,Bare,,0,0,0,,'+line('\\~my~a()',PRE+'\\1a&HFF&')+'\n').encode('utf-8-sig'),None,640,360); T=[1+i/24 for i in range(96)]; play=[s.draw(t,BK).copy() for t in T]; s.close(); X=T[:]; random.seed(3); random.shuffle(X)
        # another copy of the code, so that nothing kept can help
        c2=(c[0],dict(c[1],**{'':[c[1][''][0]+'; zz = 1']})); s=d.open((head(640,360,tags(*c2))+'Dialogue: 0,0:00:01.00,0:00:05.00,Bare,,0,0,0,,'+line('\\~my~a()',PRE+'\\1a&HFF&')+'\n').encode('utf-8-sig'),None,640,360); t0=time.time(); e=max(int(np.abs(s.draw(t,BK).astype(int)-play[T.index(t)]).max()) for t in X); s.close(); bad+=e>0
        print('%s: 96 frames played, and in any order: largest difference %d (%.0f ms a frame out of order)'%(n,e,(time.time()-t0)/96*1e3),'ok' if not e else 'WRONG',flush=True)
    f=('on fill; sim s 1/2 every 50',{'s':['out = max(s(x, y).r * 0.9, body(x, y) * step(rand(floor(x / 8), floor(y / 8), floor(t / 200)), 0.2))'],'':['out = mix(out, &H0000FF&, s(x, y).r)']}); x=draw(tags(*f),line('\\~my~a()\\1c&H00FF00&',PRE),t=2); print('a sim on a fill: %d red pixels, %d green'%((x[...,0]>150).sum(),(x[...,1]>150).sum()))
    print('WRONG: %d'%bad if bad else 'all as wanted')
