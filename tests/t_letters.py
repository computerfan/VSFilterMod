"""t_letters.py: what is printed on the letters (screen 2 of \1noise and \mask, lx ly lw lh of made tags) goes with them. Where a
point of the word is seen is measured with small marks drawn as part of the word, so with the filter's own outlines; the
pattern there is held against that of the word at rest."""
import numpy as np
from csri import Dll
from head import head, T
d = Dll(); bad = 0; RW, RH = 300, 160; W, H = 640, 360
RECT = 'm 0 0 l %d 0 %d %d 0 %d' % (RW, RW, RH, RH)
CORNERS = 'm 0 0 l 1 0 0 1 m %d %d l %d %d %d %d' % (RW, RH, RW - 1, RH, RW, RH - 1)   # they keep the word's box
POINTS = [(x, y) for x in (40, 95, 150, 205, 260) for y in (30, 80, 130)]
def draw(line, tags='', S=1):
    top = head(W, H, tags).replace('PlayResX', 'LayoutResX: %d\nLayoutResY: %d\nPlayResX' % (W, H), 1)   # (a line leans the same on a larger video)
    s = d.open((top + 'Dialogue: 0,0:00:00.00,0:00:05.00,Default,,0,0,0,,{\\bord0\\shad0\\1c&HFFFFFF&}%s\n' % line).encode('utf-8-sig'), None, W * S, H * S)
    a = s.draw(1.0, (0, 0, 0))[..., :3].astype(float); s.close(); return a
def seen(tag):
    """where the points of the word are on the frame"""
    none = draw('{%s\\p1}%s' % (tag, CORNERS))[..., 1]; yy, xx = np.mgrid[0:H, 0:W]; r = []
    for x, y in POINTS:
        m = np.maximum(0, draw('{%s\\p1}%s m %d %d l %d %d %d %d %d %d' % (tag, CORNERS, x-4, y-4, x+4, y-4, x+4, y+4, x-4, y+4))[..., 1] - none)
        assert m.sum() > 500, 'a mark is not seen'; r.append((float((m * xx).sum() / m.sum()), float((m * yy).sum() / m.sum())))
    return r
def at(a, x, y):
    i, j = int(np.floor(x)), int(np.floor(y)); u, v = x - i, y - j
    return (a[j, i] * (1-u) + a[j, i+1] * u) * (1-v) + (a[j+1, i] * (1-u) + a[j+1, i+1] * u) * v
def say(name, off, tol):
    global bad; ok = off <= tol; bad += not ok; print('%-66s %s | most %.1f' % (name, 'ok' if ok else 'WRONG', off), flush=True)
def far(a, places, want): return max(float(np.abs(at(a, *q) - w).max()) for q, w in zip(places, want))
P = '\\an5\\pos(320,180)'
CASES = [('at rest', P), ('another place', '\\an5\\pos(371.4,150.7)'), ('\\fscx \\fscy', P + '\\fscx60\\fscy90'), ('\\frz', P + '\\frz33'), ('\\frx', P + '\\frx50'), ('\\fry', P + '\\fry-50'),
 ('all of them', P + '\\fscx80\\fscy120\\frz-65\\frx-30\\fry40'), ('\\org', P + '\\org(200,320)\\frz20\\fry30'), ('\\fax \\fay', P + '\\fax0.4\\fay-0.1\\frz15'), ('mirrored', P + '\\fry180'), ('\\z', P + '\\z80\\fry30'),
 ('\\ortho', P + '\\ortho1\\frx55\\frz20'), ('another corner', '\\an7\\pos(150,90)\\frz-12\\fscx90'), ('\\move and \\t', '\\an5\\move(250,150,390,210,0,2000)\\t(0,2000,\\frz80\\fscx60\\fry50)'),
 ('a card', P + '\\3d\\frz30\\frx-35\\fry40\\fscx80'), ('a card far away', P + '\\3d\\z200\\fry20'), ('a card with \\3dsbas1', P + '\\3d\\3dsbas1\\z200\\fry30')]
NOISE = lambda s: '\\1noise(60,0,2,3,0,1.6,%d,&H2030FF&,&H20E0FF&,&HFFE0A0&,&HFF6020&)' % s
MASK = '\\mask(0,1,1,80,0,2,3,0,0,0,100,0,0,2)'
PLACE = T('on fill', 'out = rgba(lx / 300, ly / 160, lw / 600 + lh / 640, 1)')
rest = [(320 - RW/2 + x - .5, 180 - RH/2 + y - .5) for x, y in POINTS]
noise, mask = [[at(draw('{%s%s\\p1}%s' % (P, t, RECT)), *q) for q in rest] for t in (NOISE(2), MASK)]
place = [np.array([(300/600 + 160/640) * 255, y / RH * 255, x / RW * 255]) for x, y in POINTS]
assert np.std(noise, 0).min() > 20 and np.std(mask, 0).min() > 20, 'the pattern is flat'
for name, tag in CASES:
    q = seen(tag)
    say(name + ': \\1noise', far(draw('{%s%s\\p1}%s' % (tag, NOISE(2), RECT)), q, noise), 6)
    say(name + ': \\mask', far(draw('{%s%s\\p1}%s' % (tag, MASK, RECT)), q, mask), 6)
    say(name + ': lx ly lw lh', far(draw('{%s\\~my~a()\\p1}%s' % (tag, RECT), PLACE), q, place), 3)
tag = P + '\\frz30\\fscx80\\fry30'; q = seen(tag); full = [np.array([0, y / RH * 255, x / RW * 255]) for x, y in POINTS]
for where in ('behind', 'over'):
    a = draw('{%s\\1a&HFF&\\~my~a()\\p1}%s' % (tag, RECT), T('on layer ' + where + '; reach = 10', 'out = body(x, y) > 0.5 ? rgba(lx / lw, ly / lh, 0, 1) : rgba(0, 0, 0, 0)')); say('a layer ' + where + ': lx / lw, ly / lh', far(a, q, full), 3)
a = draw('{%s%s\\p1}%s' % (tag, NOISE(2), RECT), S=2); a = (a[0::2, 0::2] + a[1::2, 0::2] + a[0::2, 1::2] + a[1::2, 1::2]) / 4; say('drawn twice as large', far(a, q, noise), 6)
one = draw('{%s%s\\p1}%s' % (tag, NOISE(1), RECT)); say('screen 0 and 1 are not on the letters', 20 - min(20, far(one, q, noise), far(draw('{%s%s\\p1}%s' % (tag, NOISE(0), RECT)), q, noise)), 0)
# a tag that has these names for something of its own is drawn as with other names
V = '{%s\\frz20\\~my~a(%s)}Words'
for what, val, code in (('names it gives values to', '', ('on fill', 'lx = x / 7; ly = sin(lx) * 0.5 + 0.5; lw = 0.2', 'out = rgba(ly, lw, lx % 1, 1)')), ('a value of the tag', '6', ('on fill; lx = 3 in 0..9', 'out = rgba(lx / 9, 0, 0, 1)')),
                        ('the number of a sum', '', ('on fill', 'out = rgba(sum(lx, 1, 4, lx) / 12, 0, 0, 1)')), ('a pass', '', ('on fill; pass lx', 'out = out'))):
    if what == 'a pass': A, B = ['vmoe tag my~a: on fill; pass %s 1/2\nvmoe formula my~a %s: out = rgba(fract(x / 9), 0, 0, 1)\nvmoe formula my~a: out = %s(x, y)\n' % (n, n, n) for n in ('lx', 'qx')]
    else: A = T(*code); B = T(*[c.replace('lx', 'qx').replace('ly', 'qy').replace('lw', 'qw') for c in code])
    a, b = draw(V % (P, val), A), draw(V % (P, val), B); assert np.abs(a - draw(V % (P, val))).max() > 40, 'the tag draws nothing: ' + what; say('lx, ly, lw are ' + what, float(np.abs(a - b).max()), 0)
print('WRONG: %d' % bad)
