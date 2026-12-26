r"""Compare the wide gradient to disjoint narrow strips in the scalar path."""
import numpy as np
from csri import Dll
from head import head

d = Dll()
w,h = 527,166


def render(tags,step,content):
    rows = [r'Dialogue: 0,0:00:01.00,0:00:09.00,Bare,,0,0,0,,'
            r'{\an7\pos(-7.375,4.125)\clip(%d,0,%d,%d)%s}%s' %
            (x,min(w,x+step),h,tags,content) for x in range(0,w,step)]
    src = (head(w,h,'')+'\n'.join(rows)+'\n').encode('utf-8-sig')
    sub = d.open(src,w=w,h=h)
    try:
        return [sub.draw(t,(109,204,29)) for t in (1.08,2.46,3.75)]
    finally:
        sub.close()


for colors in ('&H604282&,&HB9AFD5&,&H684CD6&,&HB62815&',
               '&H00FF00&,&HFF00FF&,&H00FF00&,&HFF00FF&',
               '&H007F30&,&H007F30&,&H007F30&,&H007F30&',
               '&HFE7D21&,&HE43062&,&H68067E&,&HE46129&'):
    for extra in ('',r'\1va(&H11&,&H42&,&HCD&,&H45&)\fad(1800,0)',
                  r'\1a&H79&',r'\t(0,2200,\1vc(&H7070FF&,&HE12547&,&H6315BC&,&HA05F6C&))',
                  r'\blur5\3vc(%s)\bord6\shad2\4vc(%s)' % (colors,colors)):
        for line in (r'{\p1}m 0 0 l 557 0 557 137 0 137',r'{\fs178}GRAD'):
            tag = r'\1vc(%s)' % colors+extra
            for j,(a,b) in enumerate(zip(render(tag,w,line),render(tag,39,line))):
                assert np.array_equal(a,b), (tag,line,j,np.argwhere(a!=b)[0])
                print('ok', tag,j)
