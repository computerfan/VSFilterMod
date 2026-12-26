"""Changing a noise fill must not require changing the outlines."""
import numpy as np
from csri import Dll
from head import head


d = Dll()
tag = r'\1noise(98,-.8,3,-3,0.2,1.1,0,0,12,70,-2,&H7040FF&,&HC81058&,&H61ECDC&)'
to = r'\t(0,3000,1.3,\1noise(65,,,,.8,2.1,,,36,130,5,&H347ABD&,&HAED446&,&H307B54&)\1a&H87&)'
offset = r'\t(1600,4100,\1noise(156,,,,.25,,,,70,85,-11))'
cases = [tag, tag+to, tag+to+offset, tag+to+r'\t(3000,4312,\3a&H82&\alpha&H3F&)',
         tag+r'\3noise(62,.93,2,632)\4noise(122,-1.2,2,7)\t(0,3000,\4noise(63))',
         tag.replace('-.8','0')+r'\fad(830,660)', tag+r'\1c&H420F77&'+to,
         tag+r'\frz20'+to, tag+r'\t(0,3444,\fscx166\1noise(100))',
         tag+to+tag.replace('-.8','.51'), tag+to+r'\clip(57,43,240,104)']
shapes = [r'{\an7\pos(14,11)\p1\bord0%s}m 0 0 l 281 0 281 125 0 125',
          r'{\an5\move(154,78,208,90)\fs70\bord4\shad3%s}KEY']
for i, tags in enumerate(cases):
    for j, shape in enumerate(shapes):
        script = (head(320,160,'')+'Dialogue: 0,0:00:01.00,0:00:06.00,Bare,,0,0,0,,'+shape % tags+'\n')
        script = script.encode('utf-8-sig')
        def open_case():
            return d.open(script,w=448+i*2,h=216+i*3)
        reused = open_case()
        try:
            for t in (1.09,2.54,4.25,1.37,5.42,2.54):
                ref = open_case()
                try:
                    a = ref.draw(t)
                finally:
                    ref.close()
                b = reused.draw(t)
                assert np.array_equal(a,b),(i,j,t,np.argwhere(a!=b)[0])
                print('ok',i,j,t)
        finally:
            reused.close()
