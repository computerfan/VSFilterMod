r"""Screen sweep over body, border or both. Relative time is in milliseconds."""
import numpy as np
from csri import Dll
from head import head

dll = Dll()
prefix = head(640, 360, '') + r'Dialogue: 0,0:00:01.00,0:00:09.00,Bare,,0,0,0,,'
shape = r'{\an7\pos(220,130)\p1\1c&H000000&\3c&H000000&%s}m 0 0 l 200 0 200 100 0 100'
scan = r'\shine(0,2000,36,0,&HFFFFFF&,body,0,2,400,single)'


def open_line(tags, scale=1):
    return dll.open((prefix + shape % tags + '\n').encode('utf-8-sig'), w=640*scale, h=360*scale)


def draw(tags, t=2., scale=1):
    sub = open_line(tags, scale)
    try:
        return sub.draw(t, (0, 0, 0))[..., :3].astype(np.int16)
    finally:
        sub.close()


def same(title, a, b, tol=0):
    error = np.max(np.abs(a-b))
    assert error <= tol, (title, error)
    print('ok', title)


a = draw(scan)
same('middle', a[131:229, 303:337], 255)
same('left', a[:, :301], 0)
same('right', a[:, 339:], 0)
same('outside', a[:130], 0)
same('start', draw(scan, 1), 0)
same('pause', draw(scan, 3.1), 0)
same('repeat', draw(scan, 4.4), a)
same('stop', draw(scan, 6.), 0)
same('reset', draw(scan + r'\shine()'), 0)
same('hide fill', draw(scan + r'\1a&HFF&'), a)
same('long form', draw(scan.replace('\\', '\\~vmoe~')), a)
same('alpha', draw(scan + r'\alpha&H80&'), a*127./255, 1)
same('fade', draw(scan + r'\fad(2000,0)'), .5*a, 1)
same('animate', draw(scan+r'\t(0,2000,\shine(,,64))'), draw(scan.replace('36,', '50,')))
same('clip', draw(scan+r'\clip(0,0,311,360)') + draw(scan+r'\iclip(0,0,311,360)'), a)
same('down', draw(scan.replace('36,0', '36,90'))[164:196, 221:419], 255)
same('backwards', draw(scan.replace('36,0', '36,180'), 1.6), draw(scan, 2.4), 1)
same('half tint', draw(scan.replace('FFFFFF', '800000FF'))[180, 320], [0, 0, 127], 1)
same('soft edge', draw(scan.replace('body,0', 'body,1'))[180, 320], 255, 1)
same('echo', draw(scan.replace('single', 'twin'))[180, 292], 166, 1)
same('2x', draw(scan, scale=2)[320:390, 607:673], 255)
rim = r'\bord12' + scan.replace('body', 'rim')
same('rim inside', draw(rim)[130:230], 0)
same('rim top', draw(rim)[124, 320], 255)
same('whole', draw(rim.replace('rim', 'outline')), draw(rim) + a)
for invalid in ('-1', '0,0', ',,0', ',,,nan', ',,,,xyz', ',,,,,face', ',,,,,,2',
                ',,,,,,,0', ',,,,,,,,-1', ',,,,,,,,,bad', ',,,,,,,,,,single'):
    same('ignore ' + invalid, draw(scan + r'\shine(%s)' % invalid), a)
sub = open_line(scan)
try:
    for time in (2., 1.1, 4.4, 3.2, 1.5, 2., 7.):
        same('seek ' + str(time), sub.draw(time, (0, 0, 0))[..., :3], draw(scan, time))
finally:
    sub.close()
