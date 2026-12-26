r"""t_two_ways.py: tags that say the same thing in two ways have to give the same picture."""
import os, struct, tempfile, zlib
import numpy as np
from csri import Dll
from head import head

W, H = 640, 270; dll = Dll(); bad = 0
def draw(line, times=(2,), style=lambda s: s):
    s = dll.open((style(head(W, H, '')) + 'Dialogue: 0,0:00:01.00,0:00:05.00,Bare,,0,0,0,,%s\n' % line).encode('utf-8-sig'), w=W, h=H); r = np.stack([s.draw(t) for t in times]); s.close(); return r
def same(name, a, b, times=(2,), style=lambda s: s, plain=lambda s: s):
    global bad
    p, q = draw(a, times, style), draw(b, times, plain); n = int((p != q).any(-1).sum()); ink = int((q[..., :3] != (64, 48, 32)).any(-1).sum()); ok = not n and ink > 500; bad += not ok
    print('%s %s: %d pixels differ, of %d drawn' % ('ok ' if ok else 'BAD', name, n, ink)); return p

# \fscx and \fscy keep what is behind the point, as \fsc does
P = r'{\an5\pos(320,135)%s}Scale'
for v in ('100.5', '50.25', '149.999', '0.9', '250'):
    same(r'\fscx%s\fscy%s and \fsc%s' % (v, v, v), P % (r'\fs160\fscx%s\fscy%s' % (v, v)), P % (r'\fs160\fsc%s' % v)) if v != '0.9' else same(r'\fscx0.9 on a drawing', r'{\an7\pos(60,60)\fscx0.9\fscy0.9\p1}m 0 0 l 50000 0 50000 15000 0 15000', r'{\an7\pos(60,60)\fsc0.9\p1}m 0 0 l 50000 0 50000 15000 0 15000')
same(r'a \t to a fraction', P % r'\t(0,2000,\fscx109.5\fscy109.5)', P % r'\t(0,2000,\fsc109.5)', (1.5, 2, 2.7, 4))
same(r'\fscx alone', P % r'\fscx120.75', P % r'\fscx120.750\fscy100')
a = draw(r'{\an7\pos(100,60)\fscx50.9\p1}m 0 0 l 1000 0 1000 100 0 100')[0]; x = np.nonzero((a[100, :, :3] != (64, 48, 32)).any(-1))[0]; ok = (x[0], x[-1]) == (100, 608); bad += not ok
print('%s \\fscx50.9 makes a drawing of 1000 pixels %d wide, the last pixel but one covered in full' % ('ok ' if ok else 'BAD', x[-1] - x[0] + 1))

# \moves3 and \moves4 whose first two points are the same start slowly from there, by the same formula as any other
def at(line, times):
    r = []
    for a in draw(line, times): x = np.nonzero((a[150, :, :3] != (64, 48, 32)).any(-1))[0]; r.append(int(x[0]) if len(x) else None)
    return r
BOX = r'\p1}m 0 0 l 60 0 60 100 0 100'; times = [1 + k / 8 for k in range(1, 25)]
for name, tag, way in ((r'\moves3', r'\moves3(40,100,40,100,440,100,0,2000)', lambda t: 40 + 400 * t * t), (r'\moves4', r'\moves4(40,100,40,100,200,100,440,100,0,2000)', lambda t: 40 * (1 - t) ** 3 + 120 * t * (1 - t) ** 2 + 600 * t * t * (1 - t) + 440 * t ** 3),
                       (r'\moves4 with three', r'\moves4(40,100,40,100,40,100,440,100,0,2000)', lambda t: 40 + 400 * t ** 3)):
    got = at(r'{\an7' + tag + BOX, times); want = [way(min((t - 1) / 2, 1)) for t in times]; off = max(abs(a - b) if a is not None else 999 for a, b in zip(got, want)); ok = off < 1; bad += not ok
    print('%s %s from two equal points: at most %.2f pixels from its way' % ('ok ' if ok else 'BAD', name, off))
    same(name + ' and the same with an even curve behind it', r'{\an5' + tag + '}Way', r'{\an5' + tag + r'\~vmoe~curve(out = p)}Way', times)
same('all points equal', r'{\an5\moves3(200,100,200,100,200,100,0,2000)}Way', r'{\an5\pos(200,100)}Way', times)
print('BAD: %d' % bad if bad else 'all ok')
