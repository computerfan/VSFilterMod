r"""t_embolden.py: \embolden(x,y), wider upright strokes and thicker level ones. The letters of two fonts made by font.py are boxes, so
every pixel is worked out here. A drawing with the tag has to be the drawing of the larger shape under every other tag, whichever way
its figures go round, and mirrored too; nothing that has got too thin may come back."""
import itertools, math, numpy as np, font
from csri import Dll
from head import head, T
d = Dll(); bad = 0; W, H = 900, 200; X, Y = 40, 40; FS = 96; EM = 80; BASE = Y + 72   # \fs96 is 80 pixels a letter
def say(name, ok, more=''):
    global bad; bad += not ok; print('%s %s%s' % ('ok ' if ok else 'BAD', name, '' if ok else ': ' + str(more)), flush=True)
def draw(line, t=1.0, k=1, w=W, h=H, tags='', box=False):
    top = head(w, h, tags); top = top.replace('100,100,0,0,1,0,0,5', '100,100,0,0,3,0,0,5') if box else top
    s = d.open((top + 'Dialogue: 0,0:00:00.00,0:00:05.00,Bare,,0,0,0,,%s\n' % line).encode('utf-8-sig'), None, w * k, h * k)
    a = s.draw(t, (0, 0, 0))[..., :3].astype(int); s.close(); return a
off = lambda a, b: int(np.abs(a - b).max())
def same(name, a, b, most=0): say(name, off(a, b) <= most and b.any(), 'up to %d levels apart, in %d pixels' % (off(a, b), (np.abs(a - b).max(-1) > most).sum()))
# ---- letters
B = lambda *b: list(b)
GLYPHS = [dict(code=None, boxes=B((100, 0, 400, 700)), adv=500), dict(code=0x41, boxes=B((50, 0, 250, 700), (250, 0, 500, 150)), adv=600), dict(code=0x49, boxes=B((100, 0, 300, 700)), adv=400),
          dict(code=0x2e, boxes=B((100, 0, 200, 100)), adv=300), dict(code=0x5341, boxes=B((450, -50, 550, 850), (100, 400, 450, 450), (550, 400, 900, 450)), adv=1000)]
AT = {g['code']: g for g in GLYPHS}; TEXT = 'A十I.十'
def paint(ex, ey, sx=1, k=1):
    a = np.zeros((H * k, W * k, 3), int); x = 0
    for c in map(ord, TEXT):
        for l, b, r, t in AT[c]['boxes']:
            q = [X + (x + l) * EM * sx / 1000 - ex / 2, BASE - t * EM / 1000 - ey / 2, X + (x + r) * EM * sx / 1000 + ex / 2, BASE - b * EM / 1000 + ey / 2]
            if q[2] <= q[0] or q[3] <= q[1]: continue
            q = [v * k for v in q]; assert all(v == int(v) for v in q), q
            a[int(q[1]):int(q[3]), int(q[0]):int(q[2])] = 255
        x += AT[c]['adv']
    return a
for kind in ('ttf', 'otf'):
    name = 'Vsfm Bold ' + kind; assert font.load(font.make(name, GLYPHS, kind == 'otf')), 'Windows does not take the font'
    L = r'{\an7\pos(%d,%d)\fn%s\b0\fs%d%%s}%s' % (X, Y, name, FS, TEXT)
    same('.%s: \\embolden0 is the font itself' % kind, draw(L % r'\embolden0'), draw(L % ''))
    for ex, ey in ((0, 0), (4, 0), (0, 4), (4, 4), (8, 2), (-2, 0), (0, -2), (-4, 6), (-2, -2), (-6, 0), (-8, 0), (-10, 0), (0, -4), (0, -8), (0, -12), (-10, -10), (-14, -14)):
        same('.%s: \\embolden(%d,%d), every stroke as wide as it must be' % (kind, ex, ey), draw(L % r'\embolden(%d,%d)' % (ex, ey)), paint(ex, ey), 1)
    for ex, ey in ((-30, -30), (-200, 10), (10, -200), (-1000, -1000)): a = draw(L % r'\embolden(%d,%d)' % (ex, ey)); say('.%s: \\embolden(%d,%d) leaves nothing' % (kind, ex, ey), not a.any(), (a > 0).sum())
    same('.%s: a video twice as large' % kind, draw(L % r'\embolden(3,-1)', k=2), paint(3, -1, k=2), 1)
    same('.%s: \\fscx does not stretch it' % kind, draw(L % r'\fscx50\embolden(2,4)'), paint(2, 4, .5), 1)
    a, b = draw(L % r'\fscx50\fscy50\embolden(3,1)'), draw((L % r'\embolden(3,1)').replace(r'\fs96', r'\fs48')); same('.%s: half the size by \\fs or by \\fscx and \\fscy' % kind, a, b, 40)
    for tag, line in (('one value counts for both', r'\embolden4'), ('one in brackets', r'\embolden(4)'), ('the full form', r'\~vmoe~embolden(4,4)'), ('the last one counts', r'\embolden(9,1)\embolden(4,4)'), ('a missing second value', r'\embolden(4,)')):
        same('.%s: %s' % (kind, tag), draw(L % line), draw(L % r'\embolden(4,4)'))
    for tag, line in (('without a value it ends', r'\embolden(9,1)\embolden'), ('\\r ends it', r'\embolden(9,1)\r\fn%s\b0\fs%d' % (name, FS))): same('.%s: %s' % (kind, tag), draw(L % line), draw(L % ''))
    same('.%s: \\t goes from nothing' % kind, draw(L % r'\t(0,2000,\embolden(8,-2))'), draw(L % r'\embolden(4,-1)'))
    same('.%s: \\t goes from another value' % kind, draw(L % r'\embolden(-2,6)\t(0,2000,\embolden(4))'), draw(L % r'\embolden(1,5)'))
    a = draw((L % r'\embolden(8,8)').replace('十I', r'十{\embolden0}I')); same('.%s: the letters behind stay in their place' % kind, a[:, 180:], draw(L % '')[:, 180:])
    a, b = (draw((L % t).replace(r'\pos', r'\bord20\1a&HFF&\3c&H4080FF&\pos'), box=True) for t in (r'\embolden(8,8)', '')); same('.%s: the box behind the letters stays as it is' % kind, a, b)
    t = [draw((L % t).replace(TEXT, 'I十'), w=300, h=300) for t in (r'\embolden(0,6)\frz90\org(100,100)', r'\frz90\org(100,100)')]; grown = [(q[..., 0] > 128).any(0).sum() for q in t]
    say('.%s: turned by \\frz90, y still thickens the level strokes, which now stand' % kind, grown[0] == grown[1] + 6, grown)
# ---- drawings: a square with the tag is the larger square, whatever else the line has
sq = lambda x0, y0, x1, y1, back=0: 'm %g %g l %g %g %g %g %g %g ' % ((x0, y0, x1, y0, x1, y1, x0, y1) if not back else (x0, y0, x0, y1, x1, y1, x1, y0))
A = r'{\an7\pos(300,40)\org(360,100)%s\p1}'; TAG = T('on layer over', 'out = rgba(1, 0.3, 0.2, body(x - 4, y))')
for tags in ('', r'\bord6\3c&H2040FF&', r'\bord3\shad9\4c&H00FF00&\blur3', r'\frz30', r'\frx40\fry-30', r'\fry180', r'\frx180\frz20', r'\fax.4', r'\fay-.3', r'\fscx60\fscy140', r'\3d\frx40\fry-30', r'\3d\fry150', r'\3d\pos(300,40,150)\bord4', r'\distort(-1,0,-1,1,0,1)',
             r'\distort(1,.2,.9,1,0,.8)', r'\1vc(&HFF0000&,&H00FF00&,&H0000FF&,&HFFFFFF&)', r'\bloom(8,1)', r'\rays(30,1)', r'\glass(20,.6,8,4,48)', r'\k0\kf200', r'\1noise(20)', r'\rnd4', r'\jitter(9,9,9,9,40,3)', r'\be3', r'\alpha&H60&\bord5', r'\blend(add)\1c&H406080&',
             r'\mbord(5,&H00FF00&,3,&H0000FF&)', r'\extrude(12,14,&H806020&)', r'\sticker(6,10,&H00FF00&)', r'\~my~a()', r'\clip(m 300 20 l 420 60 380 170)', r'\ortho1\fry50', r'\motionblur(360)\move(300,40,700,60,0,2000)', r'\dblur(20,30)'):
    for ex, ey, sx, sy in ((6, -4, 1, 1), (-20, 10, 1, 1)):
        fx, fy = (.6, 1.4) if r'\fscx60' in tags else (1, 1); x, y = ex / 2 / fx, ey / 2 / fy; L = A % (tags if r'\pos' not in tags and r'\move' not in tags else tags + '#')
        if L.count('#'): L = L.replace('#', '').replace(r'\pos(300,40)', '', 1)
        if r'\fscx60' in tags: big = 'm %d %d l %d %d %d %d %d %d' % tuple(v for p in ((-x, -y), (120 + x, -y), (120 + x, 90 + y), (-x, 90 + y)) for v in (round(p[0] * 1024), round(p[1] * 1024))); b = draw(L.replace(r'\p1', r'\p11') + big, tags=TAG)
        else: b = draw(L + sq(-x, -y, 120 + x, 90 + y), tags=TAG)
        a = draw(L.replace(r'\p1', r'\embolden(%d,%d)\p1' % (ex, ey)) + sq(0, 0, 120, 90), tags=TAG); same('a square is the larger square: \\embolden(%d,%d) %s' % (ex, ey, tags), a, b, 2 if r'\fscx60' in tags else 0)
# ---- figures with holes, whichever way each of them goes round
def rects(q, w=W, h=H):
    a = np.zeros((h, w), bool)
    for x0, y0, x1, y1, on in q:
        if x1 > x0 and y1 > y0: a[max(y0, 0):y1, max(x0, 0):x1] = on
    return a[..., None] * np.full(3, 255)
P = r'{\an7\pos(0,0)%s\p1}'
RING = [(40, 20, 240, 180, 1), (80, 60, 200, 140, 0), (110, 80, 160, 120, 1)]; DOT = [(300, 30, 340, 90, 1)]; RING2 = [(400, 20, 600, 180, 1), (440, 60, 560, 140, 0)]
for ex, ey in ((8, 4), (-10, -6), (20, 20), (-34, 2), (0, 50), (90, 90), (-44, -44), (-90, -90)):
    want = rects([q for x0, y0, x1, y1, on in RING + DOT + RING2 for g in [(1 if on else -1)] for q in [(x0 - g * ex // 2, y0 - g * ey // 2, x1 + g * ex // 2, y1 + g * ey // 2, on)]])
    for way in itertools.product((0, 1), repeat=3):  # a hole goes the other way than its shape
        lines = [RING, DOT, RING2]; text = ''.join(sq(*q[:4], back=w ^ (i == 1)) for fig, w in zip(lines, way) for i, q in enumerate(fig))
        a = draw(P % r'\embolden(%d,%d)' % (ex, ey) + text); a = (a > 127) * 255
        if off(a, want): break
    say('rings, an island and a dot, all eight ways round: \\embolden(%d,%d)' % (ex, ey), not off(a, want), 'way %s, %d pixels off' % (way, (a != want).any(-1).sum()))
same('a shape written twice stays filled', draw(P % r'\embolden(6,6)' + sq(40, 40, 140, 140) * 2 + sq(60, 60, 90, 90)), rects([(37, 37, 143, 143, 1)]))
same('shapes that lie over one another', draw(P % r'\embolden(-10,-10)' + sq(40, 40, 140, 140) + sq(100, 80, 240, 160)), rects([(45, 45, 135, 135, 1), (105, 85, 235, 155, 1)]))
same('shapes that share an edge, one the other way round', draw(P % r'\embolden(6,6)' + sq(40, 40, 140, 140) + sq(140, 40, 240, 140, 1)), rects([(37, 37, 243, 143, 1)]))
for mirror in (r'\fry180', r'\frx180', r'\3d\fry180'):
    text = ''.join(sq(*q[:4], back=i == 1) for fig in (RING, RING2) for i, q in enumerate(fig)); a, b = (draw(P % (r'\org(300,100)\embolden(-14,10)' + m) + text) for m in (mirror, '')); b = b[::-1] if 'frx' in mirror else b
    b = b if 'frx' in mirror else np.concatenate([b[:, :600][:, ::-1], b[:, 600:]], 1); same('seen from behind: ' + mirror, a, b, 40)
# ---- curves
c = .5522847; ring = lambda x, y, r: 'm %d %d b ' % (x + r, y) + ' '.join('%d %d' % (round(x + u * r), round(y + v * r)) for u, v in ((1, c), (c, 1), (0, 1), (-c, 1), (-1, c), (-1, 0), (-1, -c), (-c, -1), (0, -1), (c, -1), (1, -c), (1, 0))) + ' '
C = r'{\an7\pos(0,0)%s\p5}'
for e in (6, 20, -10, -40, -100):
    a = draw(C % r'\embolden%d' % e + ring(200 * 16, 100 * 16, 60 * 16)); r = 60 + e / 2; yy, xx = np.mgrid[:H, :W]; far = np.hypot(xx + .5 - 200, yy + .5 - 100); got = math.sqrt(a[..., 0].sum() / 255 / math.pi); most = .08 * abs(e / 2) + .1   # the points of a curve are moved, not the curve: a little is lost on the way
    say('a round shape stays round: \\embolden%d' % e, abs(got - r) < most and (a[far < r - 1 - most] == 255).all() and (a[far > r + 1 + most] == 0).all(), 'a radius of %.2f, not %.2f' % (got, r))
a = draw(C % r'\embolden-130' + ring(200 * 16, 100 * 16, 60 * 16)); say('less than nothing of a round shape is nothing', not a.any(), (a > 0).sum())
PTS = [(100, 30), (180, 60), (260, 30), (240, 120), (270, 170), (160, 150), (90, 175), (70, 90)]
def spline(k): q = PTS[k:] + PTS[:k]; return 'm %d %d s ' % q[0] + ' '.join('%d %d' % p for p in q[1:]) + ' c'
S = [draw(P % r'\embolden16' + spline(k)) for k in range(4)]; plain = draw(P % '' + spline(0)); say('a closed B-spline has no seam', all(off(s, S[0]) <= 60 for s in S) and S[0].sum() > plain.sum() * 1.1, [off(s, S[0]) for s in S])
# ---- values that make no sense, and drawings of many figures
for v in ('1e30', '-1e30', 'nan', 'inf', 'x', '(,5)', '(1e9,-1e9)', '(5,5,5)', '-0'):
    draw(P % (r'\embolden' + v) + sq(40, 40, 140, 140)); draw(r'{\an7\pos(40,40)\embolden%s}Words' % v)
for text in ('m 0 0', 'm 5 5 l 5 5', 'm 0 0 l 90 0', 'm 0 0 b 90 0 90 90 0 0', 'm 0 0 l 90 0 90 90 n 20 20 l 40 40 20 60', 'm 9 9 m 20 20 m 40 40 l 90 40 90 90', 'm 0 0 s 90 0 90 90 0 90', 'm 0 0 s 90 0 90 90 c', 'm 0 0 l 90 0 90 90 p 3 4 5 6'):
    draw(P % r'\embolden(6,-3)' + text); draw(P % r'\embolden(-60,-3)' + text)
say('values and drawings that make no sense stop nothing', True)
many = [(x, y, x + 8, y + 8, 1) for y in range(4, 190, 12) for x in range(4, 890, 12)]
same('%d figures in one drawing, every other one the other way round' % len(many), draw(P % r'\embolden(2,-2)' + ''.join(sq(*q[:4], back=i & 1) for i, q in enumerate(many))), rects([(a - 1, b + 1, c + 1, e - 1, 1) for a, b, c, e, _ in many]))
print('FAULTS' if bad else 'fine', bad)
