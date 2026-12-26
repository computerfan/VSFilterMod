r"""t_turned.py: the plate and the marker of a line that is turned lie in the plane of its letters. The yardstick is a drawing: what they draw behind a
box that is not seen has to be where a drawing of that size is, turned by the same tags, under \frz, \frx, \fry, \z, \org, \fscx and on \3d cards."""
import numpy as np
from csri import Dll
from head import head

W, H = 640, 360; dll = Dll(); bad = 0
def draw(*lines, k=1, keys='', t=2., v=None):
    d = head(W, H, keys) + ''.join('Dialogue: %d,0:00:01.00,0:00:09.00,Bare,,0,0,0,,%s\n' % l for l in lines); v = v or (W * k, H * k)
    s = dll.open(d.encode('utf-8-sig'), w=v[0], h=v[1]); p = s.draw(t, (0, 0, 0))[..., :3].astype(int); s.close(); return p
def say(ok, what):
    global bad
    bad += not ok; print(('ok  ' if ok else 'BAD ') + what)
def box(w, h, tags='', colour=r'\1c&H0000FF&'): return (0, r'{\an5\pos(320,180)%s%s\p1}m 0 0 l %d 0 %d %d 0 %d' % (tags, colour, w, w, h, h))
CAM = (0, r'{\camera\cpos(320,180,-700)\ctarget(300,170,0)\fov(35)}')
TURNS = [(r'\frz30', ()), (r'\frz-117.3', ()), (r'\frx40', ()), (r'\fry55', ()), (r'\frx30\fry-35\frz20', ()), (r'\fry40\z60', ()), (r'\frz25\org(250,120)', ()), (r'\frz20\fscx150\fscy70', ()),
         (r'\3d1', ()), (r'\3d1\fry45', ()), (r'\3d1\frx50\frz15', ()), (r'\3d1\fry45', (CAM,)), (r'\3d1\frx-35\pos(320,180,90)', (CAM,))]
def differ(a, b): d = np.abs(a - b); return d.max(), d.mean() / max(1e-9, b.mean()) * 100
def alike(a, b, most): return b.max() == 255 and (np.abs(a - b).max(-1) > 40).sum() <= 8 and differ(a, b)[0] <= 96 and differ(a, b)[1] < most # (the pixels at the corners)

for turn, more in TURNS:
    sx, sy = (1.5, .7) if r'\fscx' in turn else (1, 1)
    want = round((200 * sx + 60) / sx), round((100 * sy + 14) / sy) # a drawing is scaled by \fscx and the padding is not
    for k in (1, 2):
        ref = draw(*more, box(*want, turn), k=k)
        got = draw(*more, box(200, 100, turn + r'\1a&HFF&\plate(30,7,0,&H0000FF&)', ''), k=k); m, d = differ(got, ref)
        say(alike(got, ref, .2), 'plate %s%s, %d times: at most %d levels, %.2f %% of its light other than a drawing' % (turn, ' with a camera' if more else '', k, m, d))
    mark = r'\1a&HFF&\marker(28,.5,30,&H0000FF&,0,0,0,0,0,right,block,0,0)'
    ref = draw(*more, box(want[0], round(28 / sy), turn)); got = draw(*more, box(200, 100, turn + mark, '')); m, d = differ(got, ref)
    say(alike(got, ref, .6), 'marker %s%s: at most %d levels, %.2f %%' % (turn, ' with a camera' if more else '', m, d))

# where nothing is turned, or only the letters are bent, it is as it was
P = r'\1a&HFF&\plate(20,10,14,&H0000FF&,4,&H00FF00&)'
a = draw(box(200, 100, P, ''))
for s in (r'\frz0', r'\fax0', r'\frz360'): m, d = differ(draw(box(200, 100, P + s, '')), a); say(m <= (0 if '360' not in s else 2), 'plate %s: %d' % (s, m))
g = draw(box(200, 100, P + r'\fax.4', '')); say((g[180] > 0).any(-1).sum() == (g[130] > 0).any(-1).sum(), r'\fax leaves the plate straight')
m, d = differ(draw(box(200, 100, P + r'\3d1', '')), a); say(m <= 2, 'a card that faces the camera: %d' % m)
m, d = differ(draw(box(200, 100, P + r'\frz90', '')), draw(box(100, 200, r'\1a&HFF&\plate(10,20,14,&H0000FF&,4,&H00FF00&)', ''))); say(m <= 3, 'a quarter turn is the plate of the turned box: %d' % m)
g = draw(box(200, 100, P + r'\fry90', '')); say(not g.any(), 'from its edge nothing is seen')

# the pointer keeps its point in the script, whichever way the plate is turned
F = r'\1a&HFF&\plate(20,10,14,&H0000FF&)'
for turn, more in TURNS[:5] + TURNS[9:12]:
    for tip in ((90, 60), (520, 320)):
        g = draw(*more, box(200, 100, turn + F + r'\tail(%d,%d,40)' % tip, '')); q = draw(*more, box(200, 100, turn + F, '')); n = np.argwhere((np.abs(g - q) > 60).any(-1))
        far = np.hypot(n[:, 1] - 320, n[:, 0] - 180); y, x = n[far.argmax()]
        say(np.hypot(x - tip[0], y - tip[1]) < 14 and not g[tip[1], tip[0]].all(), 'pointer to %s, %s: ends at %d, %d' % (tip, turn, x, y))

g, q = (draw(box(200, 100, r'\fry55' + F + s, '')) for s in (r'\tail(600,180,40)', '')); n = np.argwhere((np.abs(g - q) > 60).any(-1)); x = n[:, 1].max(); say(500 < x < 600 and np.ptp(n[n[:, 1] == x, 0]) < 12 and abs(n[n[:, 1] == x, 0].mean() - 180) < 8, 'a point beyond the horizon of the plane: the pointer goes towards it, to %d' % x)

# nothing shows at the horizon of a steep plane, where the letters' plane has its end on the picture
for turn in (r'\frx30\fry-35\frz20', r'\fry55', r'\frx60', r'\3d1\fry80'):
    for what in (F, F + r'\tail(90,60,40)', r'\1a&HFF&\marker(28,.5,30,&H0000FF&,9,8,3)'):
        g = (draw(box(200, 100, turn + what, '')) > 0).any(-1); seen = np.zeros(g.shape, bool); todo = [tuple(np.argwhere(g & (np.hypot(*(np.indices(g.shape) - np.array([180, 320])[:, None, None])) < 60))[0])]; seen[todo[0]] = True
        while todo:
            y, x = todo.pop()
            for v, u in ((y + b, x + c) for b in (-1, 0, 1) for c in (-1, 0, 1)):
                if 0 <= v < H and 0 <= u < W and g[v, u] and not seen[v, u]: seen[v, u] = True; todo.append((v, u))
        say((g & ~seen).sum() < 4, '%s, %s: %d pixels apart from the rest' % (turn, what[8:12], (g & ~seen).sum()))

# a plate for each line of a turned caption, and what the drawing is cut into gives the same
T = r'{\an5\pos(320,180)\1a&HFF&\frz20%s}WIDE TEXT\NI'
one, two = (draw((0, T % (r'\plate(12,8,8,&H0000FF&,0,,,,%s)' % n))) for n in ('block', 'lines')); say(0 < two.sum() < .8 * one.sum() and not (two > one + 60).any(), 'a plate for each line: %.2f of the one around both' % (two.sum() / one.sum()))
for s in (P + r'\frz33\tail(80,300,50)', r'\1a&HFF&\marker(40,.6,20,&H0000FF&)\3d1\fry35\frx20'):
    w = draw(box(200, 100, s, '')); n = sum(draw(box(200, 100, s + r'\clip(%d,0,%d,360)' % (x, x + 43), '')) for x in range(0, 640, 43)); say(not (w - n).any(), 'cut into strips: %d' % np.abs(w - n).max())
# a video stored narrower than it is shown: the wide picture, squeezed
def squeeze(p): c = p.reshape(p.shape[0], -1, 4, 3).astype(float); return np.stack([(c[:, :, 0] * 3 + c[:, :, 1]) / 4, (c[:, :, 1] + c[:, :, 2]) / 2, (c[:, :, 2] + c[:, :, 3] * 3) / 4], 2).reshape(p.shape[0], -1, 3)
K = 'LayoutResX: 640\nLayoutResY: 360\n'; l = box(200, 100, r'\1a&HFF&\frz30\plate(20,10,0,&H0000FF&)', ''); a, b = squeeze(draw(l, keys=K)), draw(l, keys=K, v=(480, 360)); r = draw(box(200, 100, r'\frz30'), keys=K, v=(480, 360)); d = np.abs(a - b).mean() / a.mean() * 100
say(d < 3 and not (r > b + 40).any(), 'on squeezed video: %.2f %% other than the wide picture, squeezed' % d)
print('BAD: %d' % bad if bad else 'all ok')
