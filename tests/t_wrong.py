"""t_wrong.py: a mistake in a made tag turns off that tag alone; impossible values and broken uses are drawn without a fault"""
import numpy as np, head as H; from csri import Dll
d=Dll(); W='{\\pos(320,180)%s}glimmer'; bad=0
def draw(tags,use): s=d.open(H.script(640,360,tags,W%use),None,640,360); a=s.draw(2.6)[...,:3].astype(int); s.close(); return a
base=draw('',''); say=lambda ok,*a:(print('ok   ' if ok else 'WRONG',*a,flush=True),globals().__setitem__('bad',bad+(not ok)))
for n,t,f in (('unknown name','on fill',['out = zoo']),('unknown function','on fill',['out = system(1)']),('no out','on fill',['q = 1']),('not closed','on fill',['out = (1 + 2']),('two values','on fill',['out = 1 2']),('writes a given name','on fill',['x = 1; out = x']),('too many turns','on fill',['out = sum(i, 0, 99999, i)']),('too many steps','on fill',['out = sum(i, 0, 255, noise(x, y, i, 8))']),('turns not fixed','on fill',['out = sum(i, 0, x, i)']),('text in it','on fill',['out = "C:/a.txt"']),('takes the word sum','on fill; sum = 1',['out = 1']),('not declared on','amount = 1',['out = 1']),('101 brackets','on fill',['out = '+'('*101+'1'+')'*101]),('17 parameters','on fill; '+'; '.join('p%d = 1'%i for i in range(17)),['out = 1']),('a formula of 200 KB','on fill',['out = '+'+'.join(['x']*100000)]),('sums in sums','on fill',['out = sum(i, 0, 255, sum(j, 0, 255, sum(k, 0, 255, sum(l, 0, 255, i * j * k * l))))'])):
    say((draw(H.T(t,*f),'\\~my~a()')==base).all(),n)
say((draw(H.T('on fill','out = 1',name='vmoe~a'),'\\~vmoe~a()')==base).all(),'the name vmoe~a')
for n,tag in (('300 KB of code',H.T('on fill',*['q%d = %s'%(i,'+'.join(['x']*1000)) for i in range(150)],'out = 1')),('65 tags, the last one used',''.join(H.T('on fill','out = &H00FF00&',name='my~t%d'%i) for i in range(65)))): say((draw(tag,'\\~my~a()\\~my~t64()')==base).all(),n)
other=H.T('on fill','out = zoo',name='my~b')+H.T('on fill','out = &H00FF00&'); say((draw(other,'\\~my~b()\\~my~a()')==draw('','\\1c&H00FF00&')).all(),'a wrong tag beside a right one: the right one is drawn')
nine=''.join(H.T('on fill','out = out * 0.9',name='my~n%d'%i) for i in range(9)); say((draw(nine,''.join('\\~my~n%d()'%i for i in range(9)))==draw(nine,''.join('\\~my~n%d()'%i for i in range(8)))).all(),'nine tags on a word: eight are used')
for f in ('out = 1 / 0','out = 0 / 0 + 1','out = sqrt(-1) + log(0) + (-8) ^ 0.5','out = exp(1e9) * exp(1e9) - exp(1e9) * exp(1e9)','out = out * 1e30 * 1e30','out = noise(1e30, -1e30, 1e30, 8)','out = video(1e30, -1e30)','out = body(-1e30, 1e30)','out = rand(1e30, -1e30)','out = 5 % 0'): draw(H.T('on fill',f),'\\~my~a()')
print('ok    ten formulas with impossible values drawn, no fault')
for u in ('\\~my~a(','\\~my~a','\\~my~a(,,,,,,,,,,,,,,,,,,,,,,)','\\~my~(1)','\\~~a(1)','\\~my~a((((1)','\\~my~a(1e999,nan,inf)','\\~my~a(&HZZ&)','\\t(\\~my~a(','\\t(0,0,\\~my~a(1))','\\~'+'q'*5000+'~a(1)'): draw(H.T('on fill; k = 1 in 0..1; c = &H0000FF&','out = mix(out, c, k)'),u)
print('ok    eleven broken uses of a tag drawn, no fault')
def glass(b): s=d.open(H.script(10,10,'','{\\an7\\pos(0,0)\\bord0\\1c&HFFC080&\\1a&H60&\\glass(.5,60,%s)\\p1}m 0 0 l 10 0 10 10 0 10'%b),None,1280,720); a=s.draw(2.6)[...,:3].astype(int); s.close(); return a
flat=glass('1000'); say(all((glass(b)==flat).all() for b in ('1e7','59652320','59652323','1e9','1e30')) and (glass('.5')!=flat).any(),'a glass bevel much wider than the line, however wide, is a flat face')
s=draw(H.T('on fill','out = &H00FF00&'),'\\~my~a(1'); v=draw(H.T('on fill','out = &H00FF00&').replace('vmoe tag','Vmoe Tag'),'\\~my~a()'); print('      not closed: drawn',(s!=base).any(),'| "Vmoe Tag" in capitals read as a tag:',(v!=base).any())
print('WRONG:' if bad else 'all as wanted',bad or '')
