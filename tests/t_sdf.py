r"""t_sdf.py: sdf(x,y) in the formulas of a script's own tags is the distance to the letters' edge. Drawings with corners that are known are
held against the distance worked out from these corners; they are moved by eighths of a pixel, scaled and turned."""
import numpy as np
from csri import Dll
from head import head, T

W, H = 480, 360; dll = Dll(); bad = 0
# the distance as a colour, in 1/256 pixel, from -128 to 127
CODE = 'd = clamp(sdf(x, y), -127, 126) + 128; f = fract(d) * 256; out = rgba((floor(d) + 0.01) / 255, (floor(f) + 0.01) / 255, 0, 1)'
TAG = T('on layer over; reach = 60', CODE, name='my~d')
def draw(line, tags=TAG, w=W, h=H, style='Bare', t=2):
    s = dll.open((head(W, H, tags) + 'Dialogue: 0,0:00:01.00,0:00:09.00,%s,,0,0,0,,%s\n' % (style, line)).encode('utf-8-sig'), w=w, h=h); a = s.draw(t, (255, 0, 0)); s.close(); return a
def field(a):
    seen = a[..., 0] == 0; d = a[..., 2] + a[..., 1] / 256.0 - 128; return seen, d
def say(ok, what, more=''):
    global bad; bad += not ok; print('%-4s %s | %s' % ('ok' if ok else 'BAD', what, more), flush=True)
def truth(points, w=W, h=H):
    """the signed distance of every pixel's middle to a closed polygon"""
    y, x = np.mgrid[0:h, 0:w] + 0.5; best = np.full((h, w), 1e9); inside = np.zeros((h, w), bool)
    p = np.array(points, float)
    for (ax, ay), (bx, by) in zip(p, np.roll(p, -1, 0)):
        vx, vy = bx - ax, by - ay; t = np.clip(((x - ax) * vx + (y - ay) * vy) / max(vx * vx + vy * vy, 1e-12), 0, 1)
        best = np.minimum(best, np.hypot(x - ax - t * vx, y - ay - t * vy)); cross = (ay > y) != (by > y)
        if ay != by: inside ^= cross & (x < ax + (y - ay) * vx / vy)
    return np.where(inside, -best, best), p
def shape(points, at=(0, 0)):
    """a drawing in eighths of a pixel"""
    q = [(int(round(x * 8)), int(round(y * 8))) for x, y in points]
    return r'{\an7\pos(0,0)\1a&HFF&\~my~d()\p4}m %d %d l ' % q[0] + ' '.join('%d %d' % a for a in q[1:]) + r' m 0 0 l 0 0', [(x / 8, y / 8) for x, y in q]
def turned(points, angle, cx, cy):
    c, s = np.cos(np.radians(angle)), np.sin(np.radians(angle)); return [(cx + c * x - s * y, cy + s * x + c * y) for x, y in points]
def check(name, points, tol, mean, corners=True, tip=.6):
    line, q = shape(points); seen, d = field(draw(line)); want, p = truth(q); y, x = np.mgrid[0:H, 0:W] + 0.5
    # the place where half of a pixel is covered cuts a corner off, a right one by .35 to .6 pixel, a sharper one by more. That shows
    # near it, and wherever it is the nearest place
    far = np.min([np.hypot(x - a, y - b) for a, b in p], 0); off = np.abs(d - want); use = seen & (np.abs(want) < 100); flat = use & (far > np.abs(want) + 0.8) if corners else use
    say(use.sum() > 20000 and off[flat].max() <= tol and off[use].mean() <= mean and off[use].max() <= tip, name, 'most %.3f, beside corners %.3f, mean %.4f of %d' % (off[flat].max(), off[use].max(), off[use].mean(), use.sum()))
BOX = [(-70, -45), (70, -45), (70, 45), (-70, 45)]
for a in (0, 90): check('an upright box, turned by %d' % a, turned(BOX, a, 240, 180), .01, .08)
for e in (1, 3, 6): check('... moved by %d/8' % e, turned(BOX, 0, 240 + e / 8, 180 + (e * 3 % 8) / 8), .03, .1)
for a in (7, 22.5, 45, 63): check('a box turned by %g' % a, turned(BOX, a, 240.3, 180.6), .12, .12)
ring = [(np.cos(t) * 80, np.sin(t) * 80) for t in np.linspace(0, 2 * np.pi, 120, endpoint=False)]
check('a disc', turned(ring, 0, 240.4, 180.2), .1, .02, False)
star = [((90 if i % 2 == 0 else 38) * np.cos(i * np.pi / 5), (90 if i % 2 == 0 else 38) * np.sin(i * np.pi / 5)) for i in range(10)]
check('a star', turned(star, 11, 240.4, 180.2), .25, .4, tip=1.1)

# it stays the same when the letters move by whole pixels, and changes evenly by parts of one
got = []
for e in range(9):
    line, q = shape(turned(BOX, 20, 240 + e / 8, 180)); got.append(field(draw(line))[1])
say(np.array_equal(got[0][100:260, 150:330], got[8][100:260, 151:331]), 'moved by a pixel: the same')
step = [np.abs((got[i + 1] - got[i])[100:260, 150:330]).max() for i in range(8)]
say(max(step) < .3, 'by an eighth at a time: evenly', np.round(step, 3))

# in script pixels, on a larger video as well, also a stretched one
line, q = shape(turned(BOX, 20, 240, 180))
for w, h in ((960, 720), (960, 360)):
    seen, d = field(draw(line, w=w, h=h)); y, x = np.mgrid[0:h, 0:w]; want, p = truth(q)
    sx, sy = w // W, h // H; a = d.reshape(H, sy, W, sx).mean((1, 3)); m = (np.abs(want) < 50) & (np.abs(want) > 3); s = seen.reshape(H, sy, W, sx).all((1, 3)) & m
    say(np.abs(a - want)[s].max() < .5 and np.abs(a - want)[s].mean() < .05, 'on a video of %d x %d' % (w, h), '%.3f' % np.abs(a - want)[s].max())

# beyond the tag's reach it keeps its value, a tag on fill has it on its letters, and a line of nothing is far from everything
a = draw(r'{\an7\pos(200,150)\bord0\p1\~my~f()}m 0 0 l 60 0 60 60 0 60', T('on fill', 'out = rgba(sdf(x + 500, y) > 0 && sdf(x + 500, y) < 3 ? 1 : 0, -sdf(x, y) / 60, 0, 1)', name='my~f'))
say(a[180, 230, 2] == 255 and abs(int(a[180, 230, 1]) - 29.5 / 60 * 255) < 2, 'on a fill, and beyond the picture', a[180, 230, :3])
plain = r'{\an7\pos(200,150)\bord0\p1%s}m 0 0 l 60 0 60 60 0 60'
fat = draw(plain % r'\~my~s()', T('on shape; reach = 20', 'out = 0.5 - (sdf(x, y) - 10) / px', name='my~s')); black = (fat[..., :2] > 128).all(-1); j, i = np.nonzero(black)
say((i.min(), i.max(), j.min(), j.max()) == (190, 269, 140, 219), 'a shape made fatter by 10 pixels', (i.min(), i.max(), j.min(), j.max()))
say(not black[141, 191] and black[144, 194], '... with round corners')
# names of the tag's own, and the old name of outline
one = T('on layer behind; reach = 9', 'out = rgba(1, 1, 1, %s(x + 3, y))', name='my~o'); a, b = [draw(r'{\an5\pos(240,180)\bord5\~my~o()}abc', one % n, style='Default') for n in ('outline', 'edge')]
say(np.array_equal(a, b) and (a != draw(r'{\an5\pos(240,180)\bord5}abc', style='Default')).any(), 'edge is outline')
a, b = [draw(r'{\an5\pos(240,180)\~my~o()}abc', T('on fill; ' + n + ' = 0.5 in 0..1', 'q = %s + 0.1' % n, 'out = rgba(q, q, q, 1)', name='my~o')) for n in ('outline', 'sdf')]
c = draw(r'{\an5\pos(240,180)\~my~o()}abc', T('on fill', 'sdf = 0.5; outline = 0.1; out = rgba(sdf + outline, sdf + outline, sdf + outline, 1)', name='my~o'))
say(np.array_equal(a, b) and np.array_equal(a, c) and (a[..., 0] == 153).any(), 'a tag may have both names for values of its own')
a = draw(r'{\an5\pos(240,180)\~my~o()}abc', 'vmoe tag my~o: on fill; sim q 1/2 every 40\nvmoe formula my~o q: out = sdf(x, y)\nvmoe formula my~o: out = rgba(0, 0, 0, 1)\n')
say((a == draw(r'{\an5\pos(240,180)}abc')).all(), 'not in a sim: the tag is off')
print('all ok' if not bad else '%d BAD' % bad); raise SystemExit(bad > 0)
