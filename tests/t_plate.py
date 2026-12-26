r"""Line boxes, tags and rounded outside strokes on the built-in \plate."""
import numpy as np
from csri import Dll
from head import head

d = Dll()
pic = r'{\an7\pos(220,130)\1a&HFF&\p1%s}m 0 0 l 200 0 200 100 0 100'
red = r'\plate(20,10,0,&H0000FF&,4,&H00FF00&)'
pill = r'\plate(20,10,28,&H0000FF&,4,&H00FF00&)'
tail = r'\tail(320,320,40)'


def draw(tags='', template=pic, scale=1, t=2., more=''):
    data = head(640, 360, '') + more + 'Dialogue: 0,0:00:01.00,0:00:09.00,Bare,,0,0,0,,' + template % tags + '\n'
    s = d.open(data.encode('utf-8-sig'), w=640*scale, h=360*scale)
    try:
        return s.draw(t, (0, 0, 0))[..., :3].astype(np.int16)
    finally:
        s.close()


def same(label, a, b, tol=0):
    error = np.max(np.abs(a-b))
    assert error <= tol, (label, error)
    print('ok', label)


for s in (1, 2):
    ref = np.zeros((360*s, 640*s, 3), dtype=np.int16)
    ref[116*s:244*s, 196*s:444*s] = (0, 255, 0)
    ref[120*s:240*s, 200*s:440*s] = (0, 0, 255)
    same('square', draw(red, scale=s), ref)
    curved = draw(pill, scale=s)
    same('round corners', curved[116*s, 196*s], 0)
    same('top edge stroke', curved[118*s, 320*s], (0, 255, 0))
    same('fill', curved[120*s, 320*s], (0, 0, 255))
    same('bottom pointer', draw(pill + tail, scale=s)[270*s, 320*s], (0, 0, 255))

a = draw(pill)
same('full', draw(pill.replace('\\', '\\~vmoe~')), a)
same('animate padding', draw(pill + r'\t(0,2000,\plate(40,16))'), draw(pill.replace('20,10', '30,13')))
same('reset', draw(red + r'\plate()'), 0)
same('empty with negative padding', draw(r'\plate(-110,-55)'), 0)
same('offset', draw(red[:-1] + ',13,-9)')[:-9, 13:], draw(red)[9:, :-13], 1)
same('animate colour', draw(r'\plate(20,10,28,&HFFFFFF&)\t(0,2000,\plate(,,,&H000000&))'),
     draw(r'\plate(20,10,28,&H808080&)'), 1)
same('behind text', draw(pill, template=pic.replace(r'\1a&HFF&', ''))[130:230, 220:420], 255)
same('alpha', draw(r'\alpha&H70&\1a&HFF&' + pill), a * (143./255), 1)
same('fade', draw(pill + r'\fad(2000,0)'), a*.5, 1.5)
same('independent of border blur', draw(pill + r'\bord8\blur5\3a&HFF&'), a)
same('group', draw(pill + r'\group(test)'), a, 1)
same('no standalone pointer', draw(tail), 0)
same('inside', draw(pill + r'\tail(320,150)'), a)
same('reset pointer', draw(pill + tail + r'\tail()'), a)
same('long pointer', draw(pill + tail.replace('\\', '\\~vmoe~')), draw(pill + tail))
same('inline', draw(pill[:-1] + ',,,block,320,320,40)'), draw(pill + tail))
same('animated tip', draw(pill + tail + r'\t(0,2000,\tail(400,290,20))'),
     draw(pill + r'\tail(360,305,30)'))
for pos, pt in [((320, 0), (320, 80)), ((40, 180), (105, 180)), ((640, 180), (590, 180))]:
    img = draw(pill + r'\tail(%d,%d,36)' % pos)
    same('side', img[pt[1], pt[0]], (0, 0, 255))
for bad in ('nan', '0,10,-1', '10,,,&HFGABCD&', '0,10,20,,inf', ',,,,,,,,word', ',,,,,,,,,,,,12'):
    same('ignore ' + bad, draw(pill + r'\plate(%s)' % bad), a)
for bad in ('90', '30,', '42,500,-1', '42,500,3,5'):
    same('ignore tail ' + bad, draw(pill + tail + r'\tail(%s)' % bad), draw(pill + tail))
for clip in ('0,0,310,360', 'm 0 0 l 310 0 310 360 0 360'):
    same('clip', draw(pill + r'\clip(%s)' % clip) + draw(pill + r'\iclip(%s)' % clip), a)
matte = (r'Dialogue: 1,0:00:01.00,0:00:09.00,Bare,,0,0,0,,'
         r'{\an7\pos(0,0)\group(q,hide)\p1}m 0 0 l 310 0 310 360 0 360' + '\n')
same('mask', draw(pill + r'\mask(q)', more=matte), draw(pill + r'\clip(0,0,310,360)'), 1)

fmt = r'{\an5\pos(320,180)\1a&HFF&%s}WIDE TEST\NI'
plate = r'\plate(12,22,8,&H800000FF&,0,,,,lines)'
lines = draw(plate, fmt)
block = draw(plate.replace('lines', 'block'), fmt)
assert lines[..., 2].max() <= 128 and lines[:180].sum() > 1.8*lines[180:].sum()
assert 0 < lines.sum() < block.sum()
print('ok separate rows')
same('single row', draw(plate), draw(plate.replace('lines', 'block')))

# A tail and a second row may touch the same partially transparent fill.
# Compare one long run with independent thin crops, across the run boundary.
for colour in ('00C50787','33C50787','BBC50787','FFC50787'):
    label = r'\plate(36,24,34,&H%s&,4,&H88C50787&)' % colour + tail
    wide = draw(label)
    narrow = sum(draw(label+r'\clip(%d,0,%d,360)' % (x,x+43)) for x in range(0,640,43))
    same('translucent union ' + colour, wide, narrow)
