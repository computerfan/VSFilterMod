r"""t_mask_card.py: \mask(name,channel,...,card): the matte lies on the \3d card that reads it. A plate of which the matte leaves a part has
to look like a plate of that part's size: turned in every way, through every lens, on the move, out of focus, with a shutter and under a
lamp. On a card seen straight on it does what the matte on the screen does, for every channel, with borders, shadows, blur, gradients and
karaoke; on a line without \3d the word changes nothing."""
import numpy as np
from concurrent.futures import ThreadPoolExecutor
from csri import Dll
from head import head, T
d = Dll(); bad = 0; W, H = 480, 270
def say(name, ok, text=''):
    global bad; bad += not ok; print('%-92s %s %s' % (name, 'ok' if ok else 'WRONG', text), flush=True)
def draw(lines, t=1.0, k=1, tags='', back=(64, 48, 32)):
    s = d.open((head(W, H, 'VideoFPS: 25\n' + tags) + ''.join('Dialogue: %d,0:00:00.00,0:00:04.00,Bare,,0,0,0,,%s\n' % x for x in enumerate(lines))).encode('utf-8-sig'), None, W * k, H * k); r = s.draw(t, back)[..., :3].astype(float); s.close(); return r
def box(x0, y0, x1, y1): return 'm %d %d l %d %d %d %d %d %d' % (x0, y0, x1, y0, x1, y1, x0, y1)
# the matte leaves 90 of the plate's 200 columns and 70 of its 120 rows. Both plates begin at their \pos, about which they are turned
AT = (150, 80); M = r'{\an7\pos(0,0)\group(m,hide)\bord0\p1}' + box(0, 0, AT[0] + 90, AT[1] + 70); COL = r'\bord0\1c&H70D0FF&'
def plate(tags, part, more=''): return r'{\3d\an7' + (tags if r'\move' in tags or r'\pos' in tags else r'\pos(%d,%d)' % AT + tags) + COL + more + (r'\p1}' + box(0, 0, 90, 70) if part else r'\mask(m,card)\p1}' + box(0, 0, 200, 120))
CAM = r'\cpos(300,60,-560)\ctarget(230,140,0)'
CASES = [('straight on', '', ''), ('turned about y', '', r'\fry50'), ('turned the other way', '', r'\fry-60\frx20'), ('turned about x', '', r'\frx-55'), ('turned about z', '', r'\frz33'), ('turned all ways, deep', '', r'\frx30\fry-40\frz20\z180'),
         (r'\ortho1 on the card', '', r'\frx30\fry-50\frz20\ortho1'), ('a camera beside it', CAM, r'\fry20'), ('a rolled camera', CAM + r'\croll30', r'\frx30'), ('a lens that is bent', CAM + r'\lens(0,-.2)', r'\fry30'), ('bent the other way', CAM + r'\lens(0,.15,.05)', r'\fry30')] + \
        [(r'\lens(%d)' % q, CAM + r'\fov%d\lens(%d)' % (70 if q < 4 else 40, q), r'\fry40\frx15') for q in (1, 2, 3, 4)] + \
        [('its own middle to turn about', CAM, r'\org(230,140)\fry60\frx-20'), ('on the move', CAM, r'\move(150,80,210,120,0,2000)\fry35'), ('on the move about a point', '', r'\move(150,80,210,120,0,2000)\org(230,140)\fry55\frz15'), ('close to the camera', r'\cpos(200,120,-190)\ctarget(200,120,0)', r'\fry20'), ('far away', r'\cpos(200,120,-2400)\ctarget(200,120,0)', r'\fry40'),
         ('out of focus', CAM + r'\dof(300,40)', r'\fry40'), ('out of focus, five blades', CAM + r'\dof(200,60,5)', r'\frx40'), ('a camera with a shutter', r'\shutter(360)\cpos(100,60,-560)\ctarget(100,140,0)\t(0,2000,\cpos(700,60,-560)\ctarget(700,140,0))', r'\fry30'), ('both', r'\shutter(180)\dof(300,30)\cpos(100,60,-560)\ctarget(100,140,0)\t(0,2000,\cpos(700,60,-560)\ctarget(700,140,0))', r'\fry30'), (r'\3dsbas1', r'\cpos(200,120,-1400)\ctarget(200,120,0)', r'\3dsbas1\fry40')]
def one(q):
    name, cam, tags = q; c = r'{\camera%s}' % cam; a, b, w, n = (draw([c, M] + p) for p in ([plate(tags, 0)], [plate(tags, 1)], [plate(tags, 0).replace(r'\mask(m,card)', '')], []))
    off = np.abs(a - b).max(2); return name, off, np.abs(b - n).max(2), np.abs(w - n).max(2)
with ThreadPoolExecutor(4) as pool:
    for name, off, seen, whole in pool.map(one, CASES):
        inside = (seen > 8).sum(); edge = max(4 * np.sqrt(inside), 60)  # (the matte has the video's pixels: its edge is off by a part of one)
        say('a cut plate is a smaller plate: ' + name, inside > 200 and (whole > 8).sum() > 1.5 * inside and (off > 24).sum() < edge and off[seen > 0].mean() < 6, '%d of %d pixels off, mean %.2f' % ((off > 24).sum(), inside, off[seen > 0].mean()))
# under a lamp, with a shadow of it on another card
LAMP = r'{\light\lpos(260,60,-200)\lint120\1c&H60C0FF&}'
for name, more in (('under a lamp', ''), ('under a lamp, shining', r'\mat(100,60,80,40)')): a, b = (draw([r'{\camera' + CAM + '}', LAMP, M, plate(r'\fry35', p, more)]) for p in (0, 1)); off = np.abs(a - b).max(2); say(name, (off > 24).sum() < 300, '%d pixels' % (off > 24).sum())
# straight on: the same as the matte on the screen
MC = r'{\an5\pos(240,135)\group(m,hide)\bord0\fs170\blur4\1vc(&H2010F0&,&HE04020&,&H20D060&,&HF0E0A0&)}WAVE'; L = r'{\an5\pos(240,135)\fs110\1c&H9F5FCA&%s\mask(m%s)}%s'
for more, text in ((r'\bord0', 'BLIND'), (r'\bord5\3c&H2020C0&', 'BLIND'), (r'\bord3\shad8\4c&H00FF00&\3a&H40&', 'BLIND'), (r'\bord3\blur4', 'BLIND'), (r'\bord0\1vc(&H2010F0&,&HE04020&,&H20D060&,&HF0E0A0&)', 'BLIND'), (r'\bord3\2c&H0000FF&', r'{\kf80}BL{\kf200}IND'), (r'\bord2\blend(add)', 'BLIND'), (r'\bord3\dither1\blur2', 'BLIND'), (r'\bord0\mbord(3,&H00FF00&,3,&HFF0000&)', 'BLIND')):
    for ch in ('', ',l', ',g', ',rgb', ',a,.2,.8', ',l,.7,.2,1.5'):
        a, b, c = draw([MC, L % (r'\3d' + more, ch + ',card', text)]), draw([MC, L % (r'\3d' + more, ch, text)]), draw([MC, L % (more, ch + ',card', text)]); e = draw([MC, L % (more, ch, text)])
        if np.abs(a - b).max() > 3 or np.abs(c - e).max() > 0: say('straight on, or without \\3d: %s, %s' % (more, ch or 'a'), False, 'off by %g, %g' % (np.abs(a - b).max(), np.abs(c - e).max()))
say('on a card seen straight on, and on a line without \\3d, as on the screen', not bad)
G = L.replace(r'\pos(240,135)', r'\move(200,120,280,150,0,2000)'); a = draw([MC, G % (r'\3d\bord3', ',card', 'BLIND')]); b = draw([MC.replace(r'\pos(240,135)', r'\move(240,135,320,165,0,2000)'), G % (r'\3d\bord3', '', 'BLIND')]); say('the matte goes along with \\move', np.abs(a - b).max() <= 4, 'off by %g' % np.abs(a - b).max())
# levels that move, and what of the card would lie outside the picture
a, b = (draw([MC, L % (r'\3d\fry40', q[0] + ',card)' + q[1] + r'\k(0', 'BLIND')]) for q in ((',l,0,.4', r'\t(0,2000,\mask(m,l,.4,.8,card))'), (',l,.2,.6', ''))); say('the levels move with \\t', np.abs(a - b).max() <= 1)
a, b = (draw([r'{\camera\cpos(300,135,-650)\ctarget(300,135,0)}', r'{\an7\pos(0,0)\group(m,hide)\p1}' + box(-300, -300, 900, 900), r'{\3d\an7\pos(380,60)\bord0%s\p1}' % q + box(0, 0, n, 100)]) for q, n in ((r'\mask(m,card)', 200), ('', 100))); say('beyond the picture the matte reads nothing', (np.abs(a - b).max(2) > 24).sum() < 210, '%d pixels' % (np.abs(a - b).max(2) > 24).sum())
# the layers of a line's own tags are cut as its letters are, out of focus too
TAG = T('on layer over', 'out = rgba(1, 0.3, 0.2, body(x, y))')
for name, cam, tags in CASES[1:2] + CASES[-5:-1]:
    a, b = (draw([r'{\camera%s}' % cam, M, plate(tags, p, r'\~my~a()\1a&HFF&')], tags=TAG) for p in (0, 1)); off = np.abs(a - b).max(2); seen = np.abs(b - (64, 48, 32)).max(2) > 8
    say("a layer of the line's own tags: " + name, seen.sum() > 200 and (off > 24).sum() < max(4 * np.sqrt(seen.sum()), 60) and off[seen].mean() < 6, '%d of %d pixels off, mean %.2f' % ((off > 24).sum(), seen.sum(), off[seen].mean()))
# a line in the group that it reads finds there what was drawn before it, and nothing of its own
for name, cam, tags in CASES[:8] + CASES[-5:-1]:
    for what, more in (('', ''), (", with a layer of its own tags", r'\~my~a()')):
        c = r'{\camera%s}' % cam; shown = M.replace(r'\group(m,hide)', r'\group(m)\1c&H50A8FF&'); own = plate(tags, 0, r'\group(m)' + more); other = plate(tags, 0, more).replace(r'\mask(m,', r'\mask(h,')
        R = [draw([c, shown, own], tags=TAG) for _ in range(3)]; b = draw([c, M.replace('(m,', '(h,'), shown.replace(r'\group(m)', ''), other], tags=TAG); off = np.abs(R[0] - b).max()
        say('a line in the group it reads%s: %s' % (what, name), off <= 3 and all((R[0] == r).all() for r in R[1:]), 'off by %g' % off)
print('FAULTS' if bad else 'fine', bad)
