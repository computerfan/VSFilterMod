"""t_fill.py: a made tag "on fill" in the filter, against the reference interpreter's values at each pixel; then the
tags of ASS around it, pictures, and tags with a mistake"""
import sys, re, numpy as np, ref; from csri import Dll
np.seterr(all='ignore'); d=Dll(); BK=(64,48,32)
def head(w,h,tags): return '[Script Info]\nScriptType: v4.00+\nVmoeASS: 1.1\nPlayResX: %d\nPlayResY: %d\nScaledBorderAndShadow: yes\n'%(w,h)+tags+'\n[V4+ Styles]\nFormat: Name, Fontname, Fontsize, PrimaryColour, SecondaryColour, OutlineColour, BackColour, Bold, Italic, Underline, StrikeOut, ScaleX, ScaleY, Spacing, Angle, BorderStyle, Outline, Shadow, Alignment, MarginL, MarginR, MarginV, Encoding\nStyle: Default,Arial,84,&H00FFFFFF,&H000000FF,&H00000000,&H00000000,-1,0,0,0,100,100,0,0,1,3,0,5,0,0,0,1\nStyle: Bare,Arial,84,&H00FFFFFF,&H000000FF,&H00000000,&H00000000,-1,0,0,0,100,100,0,0,1,0,0,5,0,0,0,1\n\n[Events]\nFormat: Layer, Start, End, Style, Name, MarginL, MarginR, MarginV, Effect, Text\n'
def T(decl,*f,name='my~a'): return 'vmoe tag %s: %s\n'%(name,decl)+''.join('vmoe formula %s: %s\n'%(name,q) for q in f)
def draw(tags,line,t=2.6,style='Default',S=1,res=(640,360),back=BK,more='',end='0:00:05.00'):
    s=d.open((head(*res,tags)+more+f'Dialogue: 0,0:00:01.00,{end},{style},,0,0,0,,{line}\n').encode('utf-8-sig'),None,res[0]*S,res[1]*S); a=s.draw(t,back)[...,:3][...,::-1].astype(int); s.close(); return a
W='{\\pos(320,180)}glimmer'; box='{\\an7\\pos(100,80)\\bord0\\p1%s}m 0 0 l 400 0 400 200 0 200{\\p0}'
def values(tag,forms,decl,S,area,t=2.6,out=None,extra={}):
    """what the reference gives inside a box: area in script pixels x0 y0 x1 y1"""
    q=ref.Tag('my~a'); q.decl=decl; q.code={'':list(forms)}; ref.prepare(q); x0,y0,x1,y1=area; gx,gy=np.meshgrid((np.arange(x0*S,x1*S)+.5)/S,(np.arange(y0*S,y1*S)+.5)/S)
    env=dict(x=gx,y=gy,bx=gx-x0,by=gy-y0,w=float(x1-x0),h=float(y1-y0),px=1/S,t=t*1000-1000,now=t*1000,dur=4000.,dt=0.,width=640.,height=360.,out=ref.Col([1.,1.,1.,1.]),pics={}); env.update({n:v for n,v,*_ in q.par}); env.update(extra)
    return ref.full(ref.paint(None,q.prog[''],env),gx.shape)
def check(name,got,want,tol=1.01):
    e=np.abs(got-want); print('%-62s'%name,'ok' if e.max()<=tol else 'WRONG','| most %.1f mean %.2f'%(e.max(),e.mean()),flush=True)
G=('on fill; amount = 1 in 0..4; speed = 0.5; tint = &HFFFFFF&','n = noise(x / 40, y / 40, now / 1000 * speed, 3)','out = mix(out, tint, clamp(smoothstep(0, 0.4, n) * amount, 0, 1))')
A=(100,80,500,280); on=lambda v,b=BK[::-1]: (np.clip(v[:3],0,1)*255*np.clip(v[3],0,1)+np.array(b)[:,None,None]*(1-np.clip(v[3],0,1))).transpose(1,2,0)
sl=lambda S,p=0:(slice((80+p)*S,(280-p)*S),slice((100+p)*S,(500-p)*S))
for S in (1,2,3):
    g=draw(T(*G),box%'\\1c&HFF4020&\\~my~a(1.5,,&H40A0FF&)',S=S); check('glimmer on a box, frame %d x the script'%S,g[sl(S)],on(values('',G[1:],G[0],S,A,extra=dict(amount=1.5,tint=ref.Col([1,160/255,64/255,1.]),out=ref.Col([32/255,64/255,1.,1.])))))
E=lambda *f,decl='on fill',**k:(decl,)+f
for name,f,tol in (('bx, by, w, h','out = rgba(bx / w, by / h, w / 1000, 1)',1.01),('t, now, dur, width, height, px','out = rgba(t / dur, now / 10000, width / 1000, height / 400 + px)',1.01),('opacity from the formula','out = rgba(1, 0.5, 0, x / 640)',1.6),('rand and cells','out = rgba(rand(floor(x / 8), floor(y / 8)), rand(floor(x), floor(y), 7), 0, 1)',1.01),('sin, cos, atan2, exp, log, ^','q = atan2(y - 180, x - 300); out = rgba(sin(q * 5) / 2 + 0.5, exp(-length(x - 300, y - 180) / 90), log(x) / 7 * (y / 360) ^ 1.7, 1)',1.01),('a sum of sines','out = sum(i, 1, 9, sin(x * i + t / i) / i) / 4 + 0.5; out = rgba(out.r, out.g, out.b, 1)',1.01)):
    for S in (1,2): check(name+', %d x'%S,draw(T('on fill',f),box%'\\~my~a()',S=S)[sl(S)],on(values('',[f],'on fill',S,A)),tol)
# what is around it
plain=lambda m,**k:draw('',box%m,**k)[sl(1)]; one=T('on fill; k = 1 in 0..1','out = mix(out, &H00FF00&, k)')
gr=draw(one,box%'\\~my~a(1)')[sl(1)]
check('\\~my~a(1) is the plain colour',gr,plain('\\1c&H00FF00&'))
check('an empty value is the default',draw(one,box%'\\~my~a()')[sl(1)],gr,0)
check('\\t from 0 to 1, half way',draw(one,box%'\\~my~a(0)\\t(0,3200,\\~my~a(1))')[sl(1)],plain('\\1c&H80FF80&'),1.01)
check('\\r takes it off',draw(one,'{\\an7\\pos(100,80)\\p1\\~my~a(1)\\rBare}m 0 0 l 400 0 400 200 0 200{\\p0}')[sl(1)],plain(''),0)
check('\\fad holds, with the formula at a = 1',draw(T('on fill','out = &H00FF00&'),box%'\\fad(3200,0)\\~my~a()')[sl(1)],plain('\\1c&H00FF00&\\fad(3200,0)'),1.01)
check('\\1a goes into out.a',draw(T('on fill','out = rgba(0, 1, 0, out.a)'),box%'\\1a&H80&\\~my~a()')[sl(1)],plain('\\1c&H00FF00&\\1a&H80&'),1.01)
check('\\1vc under it',draw(T('on fill','out = out'),box%'\\1vc(&H0000FF&,&H00FF00&,&HFF0000&,&HFFFFFF&)\\~my~a()\\fad(2000,0)',t=2.)[sl(1)],plain('\\1vc(&H0000FF&,&H00FF00&,&HFF0000&,&HFFFFFF&)\\fad(2000,0)',t=2.),1.01)
check('\\mask over it',draw(one,box%'\\mask(40)\\~my~a(1)')[sl(1)],plain('\\1c&H00FF00&\\mask(40)'),1.01)
check('\\blend(add)',draw(one,box%'\\blend(add)\\~my~a(1)')[sl(1)],plain('\\1c&H00FF00&\\blend(add)'),0)
check('two tags, in the order of the line',draw(one+T('on fill','out = out.r * 0 + out.g * &H0000FF&',name='my~b'),box%'\\~my~a(1)\\~my~b()')[sl(1)],plain('\\1c&H0000FF&'),1.01)
V=draw('',W.replace('{','{\\blur0')); w1=draw(T('on fill','out = out'),W.replace('{','{\\~my~a()'))
check('out = out changes nothing, letters with a border',w1,V,1.01)
check('... in a line that fades',draw(T('on fill','out = out'),W.replace('{','{\\fad(3000,0)\\~my~a()')),draw('',W.replace('{','{\\fad(3000,0)')),1.01)
check('on fill 3: the border',draw(T('on fill 3','out = &H0000FF&'),W.replace('{','{\\~my~a()')),draw('',W.replace('{','{\\3c&H0000FF&')),1.01)
check('on fill 4: the shadow',draw(T('on fill 4','out = &H0000FF&'),W.replace('{','{\\shad6\\~my~a()')),draw('',W.replace('{','{\\shad6\\4c&H0000FF&')),1.01)
check('a body with holes: the border does not show in them',draw(T('on fill','out = rgba(1,1,1,0)'),W.replace('{','{\\~my~a()')),draw('',W.replace('{','{\\1a&HFE&')),4)
check('\\kf: both colours go through it',draw(T('on fill','out = rgba(out.b, out.g, out.r, out.a)'),'{\\pos(320,180)\\kf320\\~my~a()}glimmer'),draw('',"{\\pos(320,180)\\1c&HFFFFFF&\\2c&HFF0000&\\kf320}glimmer"),1.01)
check('\\clip',draw(one,W.replace('{','{\\clip(300,100,360,190)\\~my~a(1)')),draw('',W.replace('{','{\\clip(300,100,360,190)\\1c&H00FF00&')),1.01)
check('\\iclip with a drawing',draw(one,W.replace('{','{\\iclip(m 300 100 l 360 100 330 240)\\~my~a(1)')),draw('',W.replace('{','{\\iclip(m 300 100 l 360 100 330 240)\\1c&H00FF00&')),1.01)
check('on a \\3d card, turned and lit',draw(one,'{\\pos(320,180)\\3d(1)\\fry40\\~my~a(1)}glimmer'),draw('','{\\pos(320,180)\\3d(1)\\fry40\\1c&H00FF00&}glimmer'),1.01)
check('\\blend(bloom)',draw(one,W.replace('{','{\\blend(bloom)\\~my~a(1)')),draw('',W.replace('{','{\\blend(bloom)\\1c&H00FF00&')),1.01)
check('half off the frame',draw(one,'{\\pos(20,350)\\~my~a(1)}glimmer'),draw('','{\\pos(20,350)\\1c&H00FF00&}glimmer'),1.01)
check('the tag on some words only',draw(one,'{\\pos(320,180)}ab {\\~my~a(1)}cd {\\r}ef'),draw('','{\\pos(320,180)}ab {\\1c&H00FF00&}cd {\\r}ef'),1.01)
# pictures
m='Dialogue: 0,0:00:00.00,0:00:09.00,Bare,,0,0,0,,{\\an7\\pos(0,0)\\p1\\1c&H0000FF&}m 0 0 l 300 0 300 360 0 360{\\p0}\n'
want=np.zeros((200,400,3),int); want[:]=BK[::-1]; want[:,:200]=(255,0,0); want=want[:,::-1]
g=draw(T('on fill','out = video(600 - x, y)'),box%'\\~my~a()',more=m)[sl(1)]; e=np.abs(g-want).max(-1); print('%-62s'%'video(): the frame before the line, turned about x = 300','ok' if (e>1).any(0).sum()<=1 else 'WRONG','|',int((e>1).any(0).sum()),'columns differ')
g=draw(T('on fill','out = video(x, y)'),W.replace('{','{\\bord6\\3c&H00FF00&\\~my~a()'),more=m); full=draw('',W,style='Bare',back=(0,0,0))[...,0]>=255; bg=np.zeros((360,640,3),int); bg[:]=BK[::-1]; bg[:,:300]=(255,0,0); print('%-62s'%'video() does not see the line\'s own border','ok' if np.abs(g-bg)[full].max()<=1 else 'WRONG','|',np.abs(g-bg)[full].max())
g=draw(T('on fill','out = rgba(body(x, y), edge(x - 4, y), body(x + 0.5, y), 1)'),W.replace('{','{\\~my~a()')); print('%-62s'%'body() inside the letters is 1','ok' if g[...,0][full].min()>=254 else 'WRONG','|',g[...,0][full].min())
# mistakes
for n,tg in (('not known',''),('a mistake',T('on fill','out = zoo')),('not declared','vmoe formula my~a: out = 1\n')): check('a tag that is '+n+' leaves the line as it is',draw(tg,W.replace('{','{\\~my~a(1,2,&H11&)')),V,0)
