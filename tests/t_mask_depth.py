r"""t_mask_depth.py: \mask(name,front), behind and z: a matte in a scene of \3d cards, read by how far away it is. The picture has to be
the one that the geometry gives: each card is drawn by itself, three times as large, how far away its points are is worked out here
from its place, its turn and its camera, and the cards are put together from that at every pixel. For every kind of lens, for turned
cards and rolled cameras, for matte groups that are shown and hidden, for soft edges, animated levels and other sizes of the video."""
import math, numpy as np
from concurrent.futures import ThreadPoolExecutor
from csri import Dll
from head import head
d = Dll(); bad = 0; W, H, S = 470, 220, 3
def say(name, ok, text=''):
    global bad; bad += not ok; print('%-86s %s %s' % (name, 'ok' if ok else 'WRONG', text), flush=True)
def script(lines, w=W, h=H): return (head(w, h, 'VideoFPS: 25\n') + ''.join('Dialogue: %d,0:00:00.00,0:00:04.00,Bare,,0,0,0,,%s\n' % x for x in enumerate(lines))).encode('utf-8-sig')
def draw(lines, k=1, t=1.0, back=(64, 48, 32), w=W, h=H):
    s = d.open(script(lines, w, h), None, w * k, h * k); r = s.draw(t, back)[..., :3].astype(np.float32); s.close(); return r
def card(lines):
    """a card by itself: its colours times its coverage, and its coverage"""
    b, w = draw(lines, S, back=(0, 0, 0)), draw(lines, S, back=(255, 255, 255)); return b, 1 - (w - b).mean(2) / 255
def small(p): return p.reshape(H, S, W, S, -1).mean((1, 3)).squeeze()
class Cam:
    """a camera as its \\camera line gives it, and how far away a card is at every pixel (three times as large)"""
    def __init__(s, pos, to, lens=0, roll=0, k1=0, view=39.6):
        s.lens, s.k1 = lens, k1
        s.line = r'{\camera\cpos(%g,%g,%g)\ctarget(%g,%g,%g)\croll%g%s%s}' % (*pos, *to, roll, r'\lens(%d)' % lens if lens and not k1 else '', r'\lens(%d,%g)' % (lens, k1) if k1 else '')
        s.pos = np.array(pos, float); f = np.array(to, float) - s.pos; s.dist = np.linalg.norm(f); f /= s.dist; r = np.cross((0, 1, 0), f); r /= np.linalg.norm(r); n = np.cross(f, r)
        a = math.radians(roll); s.f, s.r, s.d = f, r * math.cos(a) + n * math.sin(a), n * math.cos(a) - r * math.sin(a); half = math.radians(view / 2)
        s.zoom = W / 2 / {0: math.tan(half), 4: math.tan(half), 1: half, 2: 2 * math.sin(half / 2), 3: 2 * math.tan(half / 2)}[lens]
    def way(s, shift=(0, 0)):
        y, x = np.mgrid[0:H * S, 0:W * S]; x = (x + .5) / S - W / 2 + shift[0]; y = (y + .5) / S - H / 2 + shift[1]
        if s.k1:
            r = np.hypot(x, y) / (W / 2); q = r.copy()
            for _ in range(30): q = r / (1 + s.k1 * q * q)
            x, y = x * q / np.maximum(r, 1e-9), y * q / np.maximum(r, 1e-9)
        if s.lens == 4: k = s.dist / s.zoom; return s.pos + (x * k)[..., None] * s.r + (y * k)[..., None] * s.d, np.broadcast_to(s.f, x.shape + (3,))
        x, y = x / s.zoom, y / s.zoom; r = np.hypot(x, y); th = {0: np.arctan(r), 1: r, 2: 2 * np.arcsin(np.minimum(r / 2, 1)), 3: 2 * np.arctan(r / 2)}[s.lens]
        q = np.where(r > 1e-9, np.sin(th) / np.maximum(r, 1e-9), 1) if s.lens else 1; c = np.cos(th) if s.lens else 1
        return s.pos, s.f * np.asarray(c)[..., None] + (x * q)[..., None] * s.r + (y * q)[..., None] * s.d
    def depth(s, at, rx=0, ry=0):
        """along the view, or from the camera itself with a fisheye lens, of the plane through `at` turned by \\frx and \\fry"""
        a, b = math.radians(rx), math.radians(ry); n = np.array([math.sin(b) * math.cos(a), math.sin(a), math.cos(a) * math.cos(b)]); o, w = s.way(); q = w @ n
        t = ((np.array(at, float) - o) @ n) / np.where(np.abs(q) < 1e-9, 1e-9, q); return np.where((t > 0) | (s.lens == 4), t, 1e9)
def over(p, c, a): return p * (1 - a[..., None].astype(np.float32)) + c.astype(np.float32)
def tag(at, turn='', more=''): return r'{\3d\an5\pos(%g,%g,%g)%s%s}' % (*at, turn, more)
BACK = np.array((64, 48, 32.), np.float32) * np.ones((H * S, W * S, 1), np.float32)
def close(name, got, want, mean=.45, most=60, share=.004):
    """how far apart two pictures are. (The edges of letters are drawn at the video's own size, not three times as large)"""
    off = np.abs(got - want).max(2); say(name, off.mean() <= mean and (off > most).mean() <= share, 'mean %.2f, %.2f%% over %d' % (off.mean(), (off > most).mean() * 100, most))
k = .5523
def ring(R, r, c=205):
    def one(q, s): return ' '.join(['m %g %g b' % (c + q, c)] + ['%g %g' % (c + x, c + y) for x, y in ((q, s * q * k), (q * k, s * q), (0, s * q), (-q * k, s * q), (-q, s * q * k), (-q, 0), (-q, -s * q * k), (-q * k, -s * q), (0, -s * q), (q * k, -s * q), (q, -s * q * k), (q, 0))])
    return one(R, 1) + ' ' + one(r, -1)
RING = r'\1c&H50A8FF&\p1}' + ring(205, 168); AT = (235, 110, 0)
MATTES = [('a ring that lies flat', AT, dict(rx=90), r'\frx90' + RING), ('a turned word', (250, 100, 20), dict(ry=-50), r'\fry50\fs96\1c&H50A8FF&}CROSS'), ('a word behind', (250, 100, 200), {}, r'\fs96\1c&H50A8FF&}CROSS')]
LINE = r'\fs96\1c&HF4F0E8&%s}SATURN'
CAMS = [('perspective', Cam((235, 0, -880), (235, 108, 0))), ('from the side, rolled', Cam((520, -80, -600), (235, 108, 0), roll=17)), ('fisheye', Cam((300, 20, -600), (235, 108, 0), 1)), ('equisolid', Cam((300, 20, -600), (235, 108, 0), 2)),
        ('stereographic', Cam((300, 20, -600), (235, 108, 0), 3)), ('parallel', Cam((330, -60, -600), (235, 108, 0), 4)), ('bent', Cam((235, -20, -640), (235, 108, 0), 0, 0, -.12))]
def one(q):
    (cn, cam), (mn, at, turn, text) = q; out = []; m, l = card([cam.line, tag(at)[:-1] + text]), card([cam.line, tag(AT)[:-1] + LINE % ''])
    zm, zl = cam.depth(at, **turn), cam.depth(AT); front, cov = zl <= zm + .25, m[1]; P = over(BACK, *m)
    def line(ch): return tag(AT)[:-1] + LINE % (r'\mask(m,%s)' % ch)
    # held: the line where the matte lets it; onto: over the matte's own part of a pixel, which it covers whole
    def held(keep, base): return over(base, l[0] * keep[..., None], l[1] * keep)
    def onto(keep, base): return held(cov * keep, base) if base is BACK else over(BACK, over(m[0], l[0] * (cov * keep)[..., None], l[1] * keep), cov)
    for shown in (1, 0):
        g = tag(at)[:-1] + (r'\group(m%s)' % ('' if shown else ',hide')) + text; base = P if shown else BACK
        put = lambda f: np.where(f[..., None], over(P, *l), over(over(BACK, *l), *m)) if shown else held(1 - cov * ~f, BACK)
        for ch, want in (('front', put(front)), ('behind', onto(~front, base)), ('front,0,90', held(1 - cov * (1 - np.clip((zm - zl) / 90, 0, 1)), base)), ('behind,20,120,2', onto(np.clip((zl - zm - 20) / 100, 0, 1) ** .5, base)),
                         ('z,560,900', onto(np.clip((zm - 560) / 340, 0, 1), base)), ('z,900,560', onto(np.clip((900 - zm) / 340, 0, 1), base))):
            out.append(('%s, %s%s: %s' % (cn, mn, '' if shown else ', hidden', ch), draw([cam.line, g, line(ch)]), small(want)))
    return out
if __name__ == '__main__':
    with ThreadPoolExecutor(3) as pool:
        for r in pool.map(one, [(c, m) for c in CAMS for m in MATTES]):
            for x in r: close(*x)
    cam = CAMS[0][1]; L = lambda ch, more='': tag(AT)[:-1] + LINE % (r'\mask(m,%s)%s' % (ch, more)); G = lambda m, hide='': tag(m[1])[:-1] + r'\group(m%s)' % hide + m[3]
    # no seam: where the letters go behind the ring, the edge of the ring is that of the ring drawn over them
    a = draw([cam.line, G(MATTES[0]), L('front')]); b = draw([cam.line, tag(AT)[:-1] + LINE % '', tag(AT)[:-1] + MATTES[0][3]]); near = small((cam.depth(AT, rx=90) < cam.depth(AT) - 4)[..., None].astype(float)) == 1
    say('the edges where the ring lies over the letters: as when it is drawn over them', np.abs(a - b).max(2)[near].max() <= 2, 'off by %g' % np.abs(a - b).max(2)[near].max())
    c = draw([cam.line, tag(AT)[:-1] + MATTES[0][3], tag(AT)[:-1] + LINE % '']); far = small((cam.depth(AT, rx=90) > cam.depth(AT) + 4)[..., None].astype(float)) == 1
    say('the letters in front of the ring: as without the tag', np.abs(a - c).max(2)[far].max() <= 2, 'off by %g' % np.abs(a - c).max(2)[far].max())
    # borders, shadows and blur go behind it together
    for more in (r'\bord4\3c&H2020C0&\shad6\4c&H00FF00&', r'\bord4\3c&H2020C0&\blur3', r'\1a&H60&', r'\bord3\1a&H60&\3a&H30&', r'\1vc(&H2010F0&,&HE04020&,&H20D060&,&HF0E0A0&)\bord2', r'\dither1\bord2'):
        a = draw([cam.line, G(MATTES[0]), L('front', more)]); b = draw([cam.line, tag(AT)[:-1] + LINE % more, tag(AT)[:-1] + MATTES[0][3]]); c = draw([cam.line, tag(AT)[:-1] + MATTES[0][3], tag(AT)[:-1] + LINE % more]); e = max(np.abs(a - b).max(2)[near].max(), np.abs(a - c).max(2)[far].max())
        say('front with ' + more[:60], e <= 3, 'off by %g' % e)
    # cards that cut through each other, in one group, in any order; a third one behind them shows no fringe
    A, B = [r'{\group(s)\3d\an5\pos(235,110,0)\fry%d\fs100\1c&H%s&\mask(s,front)}%s' % q for q in ((52, '50A8FF', 'CROSS'), (-52, 'F0D080', 'ROADS'))]; C = r'{\group(s)\3d\an5\pos(235,110,260)\fs190\1c&H2020E0&\mask(s,front)}HHHH'; cam = Cam((235, 40, -760), (235, 110, 0))
    plain = [q.replace(r'\group(s)', '').replace(r'\mask(s,front)', '') for q in (A, B, C)]; parts = [card([cam.line, q]) for q in plain]; zs = [cam.depth(AT, ry=-52), cam.depth(AT, ry=52), cam.depth((235, 110, 260))]
    want = np.where((zs[0] < zs[1] - .25)[..., None], over(over(over(BACK, *parts[2]), *parts[1]), *parts[0]), over(over(over(BACK, *parts[2]), *parts[0]), *parts[1]))
    for name, order in (('one way', (A, B, C)), ('the other way', (B, A, C)), ('the far one last', (C, B, A))): close('three cards that cross, ' + name, draw([cam.line, *order]), small(want), .5, 60, .006)
    # a line without \3d lies on the picture, in front of the scene, as matte and as reader
    flat = r'{\an5\pos(235,110)\fs96%s}SATURN'; cam = CAMS[0][1]; g = G(MATTES[1]); base = draw([cam.line, g])
    say('a flat line that reads front is whole', np.abs(draw([cam.line, g, flat % r'\mask(m,front)']) - draw([cam.line, g, flat % ''])).max() <= 1); say('... and behind, gone', np.abs(draw([cam.line, g, flat % r'\mask(m,behind)']) - base).max() == 0)
    g = flat % r'\group(m,hide)\1c&H50A8FF&'; say('a flat matte is in front of a card', np.abs(draw([cam.line, g, L('behind')]) - draw([cam.line, g, L('a')])).max() <= 1)
    say('no such group: front is whole, behind and z are gone', np.abs(draw([cam.line, L('front')]) - draw([cam.line, tag(AT)[:-1] + LINE % ''])).max() <= 1 and all(np.abs(draw([cam.line, L(q)]) - draw([cam.line])).max() == 0 for q in ('behind', 'z,0,1')))
    # levels that move, the full form of the tag, and lengths that are script pixels at every size of the video
    g = G(MATTES[1]); at = lambda q, t=1.0: draw([cam.line, g, L(q[0], q[1] if len(q) > 1 else '')], t=t)
    say(r'the levels move with \t', np.abs(at(('front,0,100', r'\t(0,2000,\mask(m,front,100,300))')) - at(('front,50,200',))).max() <= 1); say('the full form', np.abs(draw([cam.line, g, L('front,0,90')]) - draw([cam.line, g, L('front,0,90').replace(r'\mask', r'\~vmoe~mask')])).max() == 0)
    for ch in ('front', 'front,0,90', 'z,700,1000'): big = draw([cam.line, g, L(ch)], 2); close('twice as large: ' + ch, big.reshape(H, 2, W, 2, 3).mean((1, 3)), draw([cam.line, g, L(ch)]), 1.2, 60, .01)
    print('FAULTS' if bad else 'fine', bad)
