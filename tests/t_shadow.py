"""t_shadow.py: the shadow of a border too thin to be seen. A width that rounds to nothing in the picture leaves no border, and the
shadow is that of the letters: there, and the same as with \\bord0. While a \\t takes the border away the shadow never goes out."""
import numpy as np
from csri import Dll
from head import head

W, H = 640, 240; dll = Dll(); bad = 0; SHADOW = np.array((0, 0, 255))
def draw(text, times=(2,), w=W, h=H):
    s = dll.open((head(W, H, '') + 'Dialogue: 0,0:00:01.00,0:00:09.00,Bare,,0,0,0,,' + text + '\n').encode('utf-8-sig'), w=w, h=h); r = [s.draw(t, (0, 0, 0))[..., :3].astype(int) for t in times]; s.close(); return r
def red(a): return int((a[..., 2] > a[..., 1] + 60).sum())   # the shadow alone is red: the letters are white, the border green
C = r'{\1c&HFFFFFF&\3c&H00FF00&\4c&H0000FF&\4a&H00&\shad9%s}Shadow'
def check(name, ok, what): global bad; bad += not ok; print('%s %s: %s' % ('ok ' if ok else 'BAD', name, what))

for extra in ('', r'\blur2', r'\be2', r'\frz20', r'\frx30\fry30', r'\3d\z100', r'\1a&H80&', r'\1vc(&HFF8080&,&HFFFFFF&,&H80FF80&,&HFFFFFF&)', r'\k300', r'\kf300', r'\fscx150', r'\motionblur(180)\fad(3000,0)', r'\clip(100,60,500,200)'):
    want = draw(C % (r'\bord0' + extra))[0]
    for b in ('0.01', '0.05'):
        got = draw(C % (r'\bord' + b + extra))[0]; n = int((want != got).any(-1).sum()); check('\\bord%s is \\bord0 %s' % (b, extra), not n and red(want) > 200, '%d pixels differ, %d of shadow' % (n, red(want)))
for x, y in ((0, 0.05), (0.05, 0), (0.05, 0.05)):
    want, got = draw(C % r'\bord0')[0], draw(C % (r'\xbord%g\ybord%g' % (x, y)))[0]; check('\\xbord%g\\ybord%g' % (x, y), (want == got).all(), '%d pixels differ' % int((want != got).any(-1).sum()))
for x, y in ((3, 0.05), (0.05, 3)):                            # one of the two is there: a border still
    a = draw(C % (r'\xbord%g\ybord%g' % (x, y)))[0]; n = int((a[..., 1] > a[..., 0] + 60).sum()); check('\\xbord%g\\ybord%g has its border and its shadow' % (x, y), n > 100 and red(a) > 200, '%d pixels of border, %d of shadow' % (n, red(a)))
# as the border goes: every frame of the last quarter of a second at 100 frames a second, and at a small and a large picture
times = [2.75 + i / 100 for i in range(30)]
for w, h in ((W, H), (320, 120), (1280, 480)):
    for extra in ('', r'\blur1', r'\frx20', r'\3d'):
        r = [red(a) for a in draw(C % (r'\bord4\t(1000,2000,\bord0)' + extra), times, w, h)]; check('\\t(\\bord0) at %dx%d %s' % (w, h, extra), min(r) > .75 * r[-1] > 50, 'shadow from %d to %d pixels, %d at the end' % (min(r), max(r), r[-1]))
        r = [red(a) for a in draw(C % (r'\bord0\t(1750,2750,\bord4)' + extra), times, w, h)]; check('\\t(\\bord4) at %dx%d %s' % (w, h, extra), min(r) > .5 * r[0] > 30, 'shadow from %d to %d pixels, %d at the start' % (min(r), max(r), r[0]))
print('WRONG: %d' % bad)
