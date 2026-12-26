r"""t_clip_place.py: a vector clip whose shape is a box of whole pixels cuts what \clip(x1,y1,x2,y2) cuts, to the pixel: at the edges of the
picture and of the letters, turned into \iclip, moved by \movevc, and in every way of drawing."""
import numpy as np
from csri import Dll
from head import head, T

W, H = 480, 270; dll = Dll(); bad = 0; BACK = (90, 60, 40)
TAGS = T('on fill', 'out = rgba(1, 0.4 + 0.4 * sin(x / 5), 0.2, 1)') + T('on layer behind; reach = 20', 'out = rgba(0.3, 0.9, 1, edge(x, y))', name='my~b') + T('on layer over', 'out = rgba(1, 0.8, 0.1, body(x, y) * 0.5)', name='my~c')
def draw(tags, text, scale=1):
    s = dll.open((head(W, H, TAGS) + 'Dialogue: 0,0:00:01.00,0:00:05.00,Bare,,0,0,0,,{%s}%s\n' % (tags, text)).encode('utf-8-sig'), w=W * scale, h=H * scale); a = s.draw(2, BACK); s.close(); return a
def path(x0, y0, x1, y1): return 'm %d %d l %d %d %d %d %d %d' % (x0, y0, x1, y0, x1, y1, x0, y1)
def say(ok, what):
    global bad
    bad += not ok; print(('ok  ' if ok else 'BAD ') + what)
FULL = r'\an7\pos(0,0)\p1', 'm 0 0 l 480 0 480 270 0 270'
WORD = r'\an5\pos(240.4,135.3)\fs130', 'Clip'

one = draw(FULL[0] + r'\clip(%s)' % path(30, 30, 60, 60), FULL[1]); ys, xs = np.nonzero((one[..., :3] != BACK).any(-1))
say((xs.min(), xs.max(), ys.min(), ys.max()) == (30, 59, 30, 59), 'a box from 30,30 to 60,60 shows columns %d to %d and rows %d to %d' % (xs.min(), xs.max(), ys.min(), ys.max()))
BOXES = [(100, 60, 380, 200), (0, 0, 480, 270), (0, 0, 1, 1), (479, 269, 480, 270), (0, 269, 480, 270), (0, 0, 480, 1), (200, 100, 201, 170), (120, 134, 360, 135), (150, 0, 330, 270)]
for name, (place, text) in (('the whole picture', FULL), ('letters', WORD)):
    wrong = [b for b in BOXES if (draw(place + r'\clip(%s)' % path(*b), text) != draw(place + r'\clip(%d,%d,%d,%d)' % b, text)).any()]
    say(not wrong, r'\clip on %s: %d boxes, wrong: %s' % (name, len(BOXES), wrong))
    wrong = [b for b in BOXES if (draw(place + r'\iclip(%s)' % path(*b), text) != draw(place + r'\iclip(%d,%d,%d,%d)' % b, text)).any()]
    say(not wrong, r'\iclip on %s: %d boxes, wrong: %s' % (name, len(BOXES), wrong))
B = (100, 60, 380, 200); WAYS = [('plain', ''), ('border, shadow and blur', r'\bord5\shad6\blur3'), (r'\be', r'\be5'), ('see-through', r'\1a&H60&\bord3\3a&H80&'), (r'\1vc', r'\1vc(&HFF&,&HFF00&,&HFF0000&,&HFFFF&)'),
        (r'\1noise', r'\1noise(30,1,3)'), (r'\blend(add)', r'\blend(add)'), (r'\blend(mult)', r'\blend(mult)\1c&H4080C0&'), (r'\dither1', r'\blur7\dither1'), ('a fade', r'\fad(2000,0)'), ('a card', r'\3d\fry30\bord3'),
        ('a tag on fill', r'\~my~a()'), ('a layer behind', r'\~my~b()'), ('a layer over', r'\~my~c()'), (r'\kf', r'\kf200\2c&H40E060&')]
for name, tags in WAYS:
    # (a box that cuts off the lower end of a gradient moves the gradient, so there it goes to the picture's lower edge; an \iclip with
    # numbers is drawn as four pieces, each with a gradient place and a pattern of its own, so these two are not compared under it)
    b = (150, 110, 330, H if 'vc(' in tags else 160)
    n = [int((draw(WORD[0] + tags + c + r'(%s)' % path(*b), WORD[1]) != draw(WORD[0] + tags + c + r'(%d,%d,%d,%d)' % b, WORD[1])).any(-1).sum()) for c in (r'\clip', r'\iclip') if c == r'\clip' or not ('dither' in tags or 'vc(' in tags)]
    say(not any(n), r'%s: %s pixels wrong in \clip and \iclip' % (name, n))
for scale in (2, 3):
    n = int((draw(WORD[0] + r'\clip(%s)' % path(*B), WORD[1], scale) != draw(WORD[0] + r'\clip(%d,%d,%d,%d)' % B, WORD[1], scale)).any(-1).sum()); say(not n, 'on a picture %d times the size: %d pixels wrong' % (scale, n))
# \movevc: the clip moved by whole pixels is the clip drawn there, also partly outside the picture
for dx, dy in ((0, 0), (25, 0), (0, 31), (-100, -60), (-170, 40), (99, 69), (100, 70), (200, -130)):
    at = (B[0] + dx, B[1] + dy, B[2] + dx, B[3] + dy); inside = (max(at[0], 0), max(at[1], 0), min(at[2], W), min(at[3], H)); r = []
    for c in (r'\clip', r'\iclip'):
        for place, text in (FULL, WORD): r.append(int((draw(place + c + r'(%s)\movevc(%d,%d)' % (path(*B), dx, dy), text) != draw(place + c + r'(%d,%d,%d,%d)' % inside, text)).any(-1).sum()))
    say(not any(r), r'\movevc(%d,%d): %s pixels wrong' % (dx, dy, r))
# a clip that moves straight down or straight across stays in its column or row in every frame
for tag, axis, want in ((r'\movevc(14,0,14,140,0,4000)', 0, 44), (r'\movevc(0,14,140,14,0,4000)', 1, 44), (r'\movevc(-14,0,-14,140,0,4000)', 0, 16)):
    s = dll.open((head(W, H, '') + 'Dialogue: 0,0:00:00.00,0:00:05.00,Bare,,0,0,0,,{%s\\clip(%s)%s}%s\n' % (FULL[0], path(30, 30, 60, 60), tag, FULL[1])).encode('utf-8-sig'), w=W, h=H)
    seen = {int(np.nonzero((s.draw(k / 24, BACK)[..., :3] != BACK).any((axis, 2)))[0][0]) for k in range(1, 96)}; s.close()
    say(seen == {want}, '%s: its edge is at %s in 95 frames, %d expected' % (tag, sorted(seen), want))
print('BAD: %d' % bad if bad else 'all ok')
