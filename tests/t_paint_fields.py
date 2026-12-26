"""Animated paint fields retain the original units and channels on every seek."""
import numpy as np
from csri import Dll
from head import head

d = Dll()
vc = r'\1vc(&H400090&,&HE65570&,&HFFEE96&,&H8A40FC&)'
va = r'\1va(&H40&,&H60&,&HDB&,&H00&)'
recolor = r'\t(240,2300,\1vc(&H12E847&,&H4AE6FE&,&H1379CE&,&HFADAE8&)\1va(&H20&,&HFF&,&H81&,&H05&))'
bloom = r'\bloom(4,.45,3,1.2)\t(0,3800,\bloom(11,1.8,4,.4))'
rays = r'\rays(.7,.8,1,132,89)\t(0,3000,\rays(1.2,2.5,5,215,32))'
cases = [vc+recolor,vc+va+recolor,va+recolor+recolor,vc+r'\t(\1a&H60&\1c&H709FEA&)',
         vc+recolor+r'\t(1650,3400,\alpha&H60&)',vc+bloom,vc+rays,va+rays,vc+va+recolor+rays,
         bloom,rays,vc+recolor+vc,vc+recolor+r'\t(\frz16)',vc+r'\t(\1c&H40CCFF&@120)',
         r'\1noise(150,.7,2,4)\3vc(&H11CC88&,&HFE628B&,&H6708CE&,&H3399CE&)\t(\3a&H36&)']
# Long spellings preserve empty positions as well as complete parameters.
cases += [s.replace('\\1vc(', '\\~vmoe~1vc(').replace('\\1va(', '\\~vmoe~1va(')
          .replace('\\bloom(', '\\~vmoe~bloom(').replace('\\rays(', '\\~vmoe~rays(')
          for s in (vc+recolor, vc+va+recolor, va+rays, bloom, vc+va+recolor+bloom)]
cases.extend([r'\~vmoe~1noise(120,.4,1,3)\t(0,3500,\~vmoe~1noise(,1.2))',
              r'\~vmoe~bloom(5,.8,3)\t(50,2500,\~vmoe~bloom(,2.1))',
              vc+r'\t(220,3200,\~vmoe~1vc(,&H778899&,,&H1100EE&))'])
for i,tags in enumerate(cases):
    for w,h in ((256,144),(420,226)):
        script = (head(256,144,'') + r'Dialogue: 0,0:00:01.00,0:00:06.00,Bare,,0,0,0,,'
                  r'{\an5\move(115,74,147,76)\fs63\bord3%s}GLO' % tags+'\n').encode('utf-8-sig')
        sub = d.open(script,w=w,h=h)
        try:
            for t in (2.81,1.24,4.62,1.04,2.81,5.21):
                new = d.open(script,w=w,h=h)
                try:
                    ref = new.draw(t)
                finally:
                    new.close()
                got = sub.draw(t)
                assert np.array_equal(got,ref),(i,w,h,t,np.argwhere(got!=ref)[0])
                print('ok',i,w,h,t)
        finally:
            sub.close()
