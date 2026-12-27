r"""t_drawing_scale.py: \p<n>. A drawing written n - 1 times twice as large at \p<n> is the drawing at \p1: as large, seen in the same
perspective, as far away, and moved as far by \rnd and \jitter, on a \3d card as well. The same for the scale of a \clip. How wide a turned
square and one far away must be is worked out here too."""
import math, numpy as np
from csri import Dll
from head import head
d = Dll(); bad = 0; W, H = 480, 270
def say(name, ok, text=''):
    global bad; bad += not ok; print('%-88s %s %s' % (name, 'ok' if ok else 'WRONG', text), flush=True)
def draw(line, t=1.0, k=1, keys='', others=()):
    s = d.open((head(W, H, keys) + ''.join('Dialogue: 0,0:00:00.00,0:00:04.00,Bare,,0,0,0,,' + l + '\n' for l in (*others, line))).encode('utf-8-sig'), None, W * k, H * k)
    r = s.draw(t)[..., :3].astype(int); s.close(); return r
def path(points, n, kind='l'): return 'm %d %d %s ' % (points[0][0] << n - 1, points[0][1] << n - 1, kind) + ' '.join('%d %d' % (x << n - 1, y << n - 1) for x, y in points[1:])
BOX = [(150, 60), (330, 60), (330, 210), (150, 210)]; BLOB = [(160, 200), (60, 30), (420, 20), (330, 190)]
LOOK = r'{\an7\pos(0,0)\bord2\3c&H2040FF&\1c&HF0D080&\org(240,135)'
CASES = [('flat', ''), ('turned about x', r'\frx50'), ('turned about y', r'\fry-60'), ('turned about z', r'\frz33'), ('turned all ways', r'\frx35\fry40\frz-20'), ('leaning', r'\fax0.3\fay-.1\frx20'),
         ('far away', r'\z400'), ('near and turned', r'\z-90\fry35'), ('without perspective', r'\ortho1\frx40\fry30'), ('grown', r'\fscx140\fscy70\frx45'), ('shaken by \\rnd', r'\rnd6'),
         ('shaken by \\rnd in depth', r'\rndz30\frx30'), ('shaken by \\jitter', r'\jitter(14,14,14,14,40,7)'), ('blurred, with a shadow', r'\blur3\shad6\frx40'), ('with a box behind it', r'\frx40\fry20'),
         ('pushed down by \\pbo', None), ('turning', r'\t(0,2000,\frx80\fry50)')]
for name, tags in CASES:
    for keys, k in (('', 1), ('', 2), ('LayoutResX: 960\nLayoutResY: 540\n', 1)):
        off = []
        for shape, kind in ((BOX, 'l'), (BLOB, 'b')):
            look = LOOK.replace(r'\bord2', r'\bord8') if 'box' in name else LOOK
            made = [draw(look + (r'\frx40\pbo%d' % (20 << n - 1) if tags is None else tags) + r'\p%d}' % n + path(shape, n, kind), k=k, keys=keys) for n in range(1, 10)]
            seen = (np.abs(made[0] - (64, 48, 32)).max(2) > 40).sum(); off += [int(np.abs(m - made[0]).max()) for m in made[1:]] + ([] if seen > 1000 * k * k else [999])
        say('%s: \\p2 to \\p9 as \\p1%s' % (name, ', a video twice as large' if k == 2 else ', with LayoutRes' if keys else ''), max(off) == 0, 'off by %s' % off if max(off) else '')
# where the corners must be: seen from 20000 units of 1/64 pixel (312.5 pixels) in front of the picture
for n in range(1, 9):
    for tag, turn in ((r'\fry', 1), (r'\frx', 0)):
        a = math.radians(50); a0 = draw(r'{\an7\pos(0,0)\bord0\1c&HFFFFFF&\org(240,135)%s50\p%d}' % (tag, n) + path([(180, 95), (300, 95), (300, 175), (180, 175)], n))
        half = (60, 40)[1 - turn]; z = half * math.sin(a); near, far = (312.5 / (312.5 - z), 312.5 / (312.5 + z)); on = a0.max(2) > 160
        long = np.count_nonzero(on, axis=0 if turn else 1); long = long[long > 0]; want = 2 * (40 if turn else 60)
        say(r'%s50 at \p%d: the near side and the far one' % (tag, n), abs(long.max() - want * near) < 2 and abs(long.min() - want * far) < 2, '%d and %d of %.1f and %.1f' % (long.max(), long.min(), want * near, want * far))
# on cards: the depth counts in script pixels, for what is drawn and for the order of the cards
CARD = r'{\3d\an7\bord2\3c&H2040FF&\1c&HF0D080&'; ASIDE = r'{\camera\cpos(420,40,-560)\ctarget(240,140,60)'
for name, tags, camera in (('far away', r'\pos(0,0,300)', ()), ('near', r'\pos(0,0)\z-150', ()), ('from the side', r'\pos(0,0,120)\org(240,135)\fry40', (ASIDE + '}',)), ('going back', r'\pos(0,0)\t(0,2000,\z500)', (ASIDE + '}',)),
                           ('going back by a curve', r'\move(0,0,0,0,0,2000)\~vmoe~curve(p,p,300*p)', ()), ('with borders in the scene', r'\pos(0,0,200)\3dsbas1\bord8\shad6', ()), ('out of focus', r'\pos(0,0,260)', (ASIDE + r'\dof(400,30)}',)),
                           ('with a box behind it', r'\pos(0,0,200)\fry20\bord8', ())):
    for k in (1, 2):
        off = []
        for shape, kind in ((BOX, 'l'), (BLOB, 'b')):
            made = [draw(CARD + tags + r'\p%d}' % n + path(shape, n, kind), k=k, others=camera) for n in range(1, 10)]; seen = (np.abs(made[0] - (64, 48, 32)).max(2) > 40).sum()
            off += [int(np.abs(m - made[0]).max()) for m in made[1:]] + ([] if seen > 1000 * k * k else [999])
        say('a card %s: \\p2 to \\p9 as \\p1%s' % (name, ', a video twice as large' if k == 2 else ''), max(off) == 0, 'off by %s' % off if max(off) else '')
eye = 240 / math.tan(math.radians(39.6 / 2))   # how far the camera is where none is set
for n in range(1, 9):
    for z in (400, -200):
        on = draw(r'{\3d\an7\pos(0,0,%d)\bord0\1c&HFFFFFF&\p%d}' % (z, n) + path([(180, 95), (300, 95), (300, 175), (180, 175)], n)).max(2) > 160; wide, want = on.any(0).sum(), 120 * eye / (eye + z)
        say(r'a card at \p%d and z %d: how wide a square of 120 is' % (n, z), abs(wide - want) < 1.5, '%d of %.1f' % (wide, want))
    behind = r'{\3d\an7\pos(0,0,250)\bord0\1c&H0000FF&\p1}' + path([(100, 50), (380, 50), (380, 220), (100, 220)], 1); mid = draw(r'{\3d\an7\pos(0,0,100)\bord0\1c&HFFFFFF&\p%d}' % n + path([(180, 95), (300, 95), (300, 175), (180, 175)], n), others=(behind,))[135, 240]
    turn = draw(behind, others=(r'{\3d\an7\pos(0,0,100)\bord0\1c&HFFFFFF&\p%d}' % n + path([(180, 95), (300, 95), (300, 175), (180, 175)], n),))[135, 240]
    say(r'a card at \p%d and z 100 lies over one at z 250, whichever is written first' % n, mid.min() > 250 and turn.min() > 250, '%s %s' % (mid, turn))
# a clip made of a drawing
FILL = r'\p1}m 0 0 l 480 0 480 270 0 270'
for tag in ('clip', 'iclip'):
    made = [draw(r'{\an7\pos(0,0)\bord0\%s(%d,%s)' % (tag, n, path(BLOB, n, 'b')) + FILL) for n in range(1, 10)]; plain = draw(r'{\an7\pos(0,0)\bord0\%s(%s)' % (tag, path(BLOB, 1, 'b')) + FILL)
    off = [int(np.abs(m - plain).max()) for m in made]; say(r'\%s(n,...) for n of 1 to 9 is the clip without a number' % tag, max(off) == 0, 'off by %s' % off if max(off) else '')
print('FAULTS' if bad else 'fine', bad)
