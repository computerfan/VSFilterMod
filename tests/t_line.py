r"""t_line.py: what a line says itself, in the formulas of a script's own tags: k kt kdur kx, c1 to c4, fade, posx posy, fs bord shad, line word.
The numbers are read from the frame: a layer paints them as colours, a block for each."""
import numpy as np
from csri import Dll
from head import head, T

W, H = 640, 360; dll = Dll(); bad = 0
CODE = 'a = clamp(v, -32000, 32000) + 32768; hi = floor(a / 256); lo = a - hi * 256; out = rgba((hi + 0.01) / 255, (floor(lo) + 0.01) / 255, (floor(fract(lo) * 256) + 0.01) / 255, y < 100 ? 1 : 0)'
def tell(names, more='', own=''):
    """a layer that paints these values, blocks of 8 pixels at the top left"""
    v = '0'
    for i in reversed(range(len(names))): v = 'floor(x / 8) == %d ? (%s) : %s' % (i, names[i], v)
    return T('on layer over; reach = 1000' + own, *(['v = ' + v] if not more else [more, 'v = ' + v]), CODE, name='my~tell')
def read(a, n):
    b = 8 * a.shape[1] // W; p = a[b // 2, b // 2:b // 2 + b * n:b].astype(float); return p[:, 2] * 256 + p[:, 1] + p[:, 0] / 256 - 32768
def opened(line, tags, style='Bare', before='', w=W, h=H):
    return dll.open((head(W, H, tags) + before + 'Dialogue: 1,0:00:01.00,0:00:09.00,%s,,0,0,0,,%s\n' % (style, line)).encode('utf-8-sig'), w=w, h=h)
def values(line, names, t, **k):
    s = opened(line, tell(names), **k); r = [read(s.draw(q, (0, 0, 0)), len(names)) for q in (t if isinstance(t, (list, tuple)) else [t])]; s.close()
    return r if isinstance(t, (list, tuple)) else r[0]
def say(ok, what, more=''):
    global bad; bad += not ok; print('%-4s %s%s' % ('ok' if ok else 'BAD', what, '' if ok else ' | ' + str(more)), flush=True)
def near(got, want, tol, what): say(np.abs(np.array(got) - want).max() <= tol, what, (np.round(got, 3), want))
TELL = r'{\an5\pos(320,200)\~my~tell()}'

# karaoke in a layer: the syllable that is being sung
KF = TELL + r'{\kf100}abc{\k50}def{\kf200}ghi'
near(values(KF, ['k', 'kt', 'kdur', 'word'], 1.5), [.5, 500, 1000, 0], .01, 'the first syllable, half sung')
near(values(KF, ['k', 'kt', 'kdur', 'word'], 2.25), [.5, 250, 500, 1], .01, r'the second, a \k')
near(values(KF, ['k', 'kt', 'kdur', 'word'], 4), [.75, 1500, 2000, 2], .01, 'the third')
near(values(KF, ['k', 'kt', 'kdur', 'word'], 7), [1, 4500, 2000, 2], .01, 'and after the last')
near(values(TELL + r'{\k50}{\kf100}abc', ['k', 'kt', 'kdur', 'word'], 1.25), [0, -250, 1000, 0], .01, 'before the first')
near(values(TELL + r'abc def{\1c&H0000FF&}ghi', ['k', 'kt', 'kdur', 'word'], 1.25), [1, 250, 0, 1], .01, r'without a \k it is all sung; a part of the line begins with a tag')

# kx is where the filter's own edge is
def edge(line, t, size=1):
    s = opened(line, tell(['kx']), w=W * size, h=H * size); a = s.draw(t, (0, 0, 0)); s.close()
    row = a[150 * size:250 * size, :, :3].astype(int); sung = (row[..., 1] > 200).any(0); x = np.nonzero(sung)[0]
    return a, (x.max() + 1) / size if len(x) else None
BLOCK = r'{\an7\pos(100.4,150)\2c&H0000FF&\1c&HFFFFFF&\p1\~my~tell()}{\kf100}m 0 0 l 120 0 120 100 0 100{\k50}m 0 0 l 80 0 80 100 0 100{\kf200}m 0 0 l 200 0 200 100 0 100'
for size in (1, 2):
    off = []
    for t in (1.1, 1.5, 1.93, 2.0, 2.3, 2.6, 3.1, 4.2):
        a, x = edge(BLOCK, t, size); off.append(abs(read(a, 1)[0] - x) * size)
    say(max(off) <= 1.1, r'kx is where the edge of the \kf stands, at %d times the size' % size, np.round(off, 2))
# on a fill: its own syllable
s = opened(r'{\an7\pos(0,0)\p1\~my~f()}{\k100}m 0 0 l 100 0 100 100 0 100{\k100}m 0 0 l 100 0 100 100 0 100', T('on fill', 'out = rgba(k, word * 0.5, clamp(kt / 2000 + 0.5, 0, 1), 1)', name='my~f'))
a = s.draw(1.25, (0, 0, 0)); s.close()
near(a[50, 50, 2::-1], [64, 0, 159], 1, 'a fill has the k of its own syllable'); near(a[50, 150, 2::-1], [0, 128, 32], 1, '... also before it is sung')

# the line's style, as it is now
C = ['c%d.%s' % (i, c) for i in range(1, 5) for c in 'rgba']
near(values(TELL + r'{\1c&H102030&\2c&H405060&\3c&H708090&\4c&HA0B0C0&\1a&H40&\2a&H80&\3a&HC0&\4a&H20&}abc', C, 2)[:16],
     np.array([0x30, 0x20, 0x10, 0xbf, 0x60, 0x50, 0x40, 0x7f, 0x90, 0x80, 0x70, 0x3f, 0xc0, 0xb0, 0xa0, 0xdf]) / 255, .006, 'the four colours and their opacity')
near(values(TELL + r'{\1c&H000000&\t(0,2000,\1c&HFFFFFF&)}abc', ['c1.r', 'c1.g'], 2), [.5, .5], .01, r'... as a \t has them')
near(values(r'{\an5\pos(320,200)\fs60\bord4\shad7\t(0,2000,\fs100\bord8)\~my~tell()}abc', ['fs', 'bord', 'shad'], 2, style='Default'), [80, 6, 7], .05, r'\fs, \bord and \shad')
near(values(r'{\an5\pos(320,200)\fs60\bord4\shad7\~my~tell()}abc', ['fs', 'bord', 'shad'], 2, style='Default', w=1280, h=720), [60, 4, 7], .01, '... the same on a larger video')
for an in (1, 5, 9): near(values(r'{\an%d\pos(200.5,150)\~my~tell()}abc' % an, ['posx', 'posy'], 2), [200.5, 150], .14, r'\pos, with \an%d' % an)
near(values(r'{\an5\move(100,100,300,200,0,4000)\~my~tell()}abc', ['posx', 'posy'], 3), [200, 150], .14, r'\move')
s = opened(r'{\an7\fad(1000,1000)\pos(0,0)\bord0\p1\~my~f()}m 0 0 l 100 0 100 100 0 100', T('on fill', 'out = fade > 0.4 ? rgba(1, 1, 1, 1) : rgba(0, 0, 1, 1)', name='my~f'))
got = [s.draw(t, (0, 0, 0))[50, 50, :3].astype(int) for t in (1.3, 1.5, 4, 8.5, 8.8)]; s.close()
say(got[0][2] < 5 and got[1][2] > 120 and got[2][2] == 255 and got[3][2] > 120 and got[4][2] < 5, r'fade is what \fad leaves', got)
FIRST = ''.join('Dialogue: 0,0:00:0%d.00,0:00:09.00,Bare,,0,0,0,,x\n' % i for i in (2, 3, 1))
near(values(TELL + 'abc', ['line'], 1.5, before=FIRST), [3], 0, 'line is its number in the script')

# names of the tag's own go first
s = opened(TELL + 'abc', T('on layer over; reach = 1000; k = 7 in 0..9; fade = 3 in 0..9', 'word = 5', 'v = floor(x / 8) == 0 ? k : floor(x / 8) == 1 ? fade : floor(x / 8) == 2 ? word : sum(line, 1, 4, line)', CODE, name='my~tell'))
near(read(s.draw(2, (0, 0, 0)), 4), [7, 3, 5, 10], .01, "a tag's own names go before the line's"); s.close()

# in a sim: the karaoke at the time of each step, whichever way the frame is come to
SIM = 'vmoe tag my~s: on layer over; reach = 40; sim ink 1 every 40\nvmoe formula my~s ink: out = ink(x, y).r + (abs(x - kx) < 3 && k > 0 && k < 1 ? 0.25 : 0)\nvmoe formula my~s: out = rgba(1, 1, 1, clamp(ink(x, y).r, 0, 1))\n'
LINE = r'{\an5\pos(320,200)\1a&HFF&\2a&HFF&\~my~s()\kf200}wide{\kf200}line'
s = opened(LINE, SIM); played = [s.draw(1 + i * .1, (0, 0, 0)) for i in range(1, 45)]; s.close()
s = opened(LINE, SIM); jumped = s.draw(5.4, (0, 0, 0)); back = s.draw(2.5, (0, 0, 0)); s.close()
say(np.array_equal(jumped, played[43]) and np.array_equal(back, played[14]), 'a sim that goes by kx is the same played and jumped to')
say((back[..., 0] > 100).sum() > 500 and (jumped[..., 0] > 100).sum() > 1.6 * (back[..., 0] > 100).sum(), '... and leaves its trace behind the song', ((back[..., 0] > 100).sum(), (jumped[..., 0] > 100).sum()))
s = opened(LINE.replace(r'\kf200}line', r'\kf100}line'), SIM); other = s.draw(5.4, (0, 0, 0)); s.close()
say(not np.array_equal(other, jumped), '... with another \\k it is another')
for name in ('fade', 'c1.r', 'posx', 'fs'):
    s = opened(LINE, SIM.replace('0.25', '0.25 * ' + name)); a = s.draw(3, (0, 0, 0)); s.close(); say(not a[..., :3].any(), name + ' is not there in a sim: the tag is off')
s = opened(r'{\an5\pos(320,200)\t(0,4000,\1c&H000000&\~my~c())}abc', T('on curve', 'out = p * k', name='my~c')); a = s.draw(3, (0, 0, 0)); s.close()
b = opened(r'{\an5\pos(320,200)\t(0,4000,\1c&H000000&)}abc', ''); say(np.array_equal(a, b.draw(3, (0, 0, 0))), 'nor in a curve: the \\t goes evenly'); b.close()
print('all ok' if not bad else '%d BAD' % bad); raise SystemExit(bad > 0)
