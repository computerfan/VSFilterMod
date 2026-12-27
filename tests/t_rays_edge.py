r"""t_rays_edge.py: letters hide the rays behind them by as much as they cover, and no more: a pixel is the letter by its coverage over
the picture with the rays on it ("over"). So there is no dark line between letters and strong rays, and letters that \shutter smears are
not grey in them: with one lamp and with two, on any picture, with \blur, at the frame's edge, and in every one of its columns.
The rays are so strong here that the picture under them is white (or what the lamp's colour leaves of it) wherever they reach."""
import numpy as np
from csri import Dll
from head import head
W, H = 960, 400; d = Dll(); bad = 0
def draw(lines, under=(0, 0, 0), w=W):
    s = d.open((head(w, H, 'VideoFPS: 25\n') + ''.join('Dialogue: %d,0:00:00.00,0:00:05.00,Default,,0,0,0,,%s\n' % (i, l) for i, l in enumerate(lines))).encode('utf-8-sig'), None, w, H)
    r = s.draw(2.4, under)[..., :3].astype(float); s.close(); return r
INK = np.array((60., 120., 200.)) # blue, green, red
def over(name, line, rays, under=(0, 0, 0), lit=(255, 255, 255), tol=1.5, w=W, first=(), cols=slice(None)):
    global bad; cover = draw([*first, line % ''], (0, 0, 0), w) @ (INK / INK.dot(INK)); got = draw([*first, line % rays], under, w)
    part = np.zeros_like(cover, bool); part[:, cols] = ((cover > .08) & (cover < .92))[:, cols]
    want = INK * cover[part][:, None] + np.array(lit, float) * (1 - cover[part][:, None])
    off = np.abs(got[part] - want).mean() if part.any() else 999; ok = off <= tol and part.sum() > 20; bad += not ok
    print('%-62s %s | %6d pixels, off by %.1f levels, at most %.0f' % (name, 'ok' if ok else 'WRONG', part.sum(), off, np.abs(got[part] - want).max() if part.any() else 0), flush=True)
FULL, L = r'\rays(2,4000,2)', r'{\an5\pos(480,200)\bord0\shad0\b1\fs110\1c&H3C78C8&@%s}RAYS'
for name, more in (('sharp letters', ''), ('\\blur3', r'\blur3'), ('\\be4', r'\be4')):
    for under in ((0, 0, 0), (90, 60, 40)): over('%s, on %s' % (name, 'black' if not any(under) else 'a colour'), L.replace('@', more), FULL, under)
# a line that is smeared is the line at rest, letters and rays, smeared as one picture
def smeared(name, line, tag, far, under):
    global bad; still = draw([line % ''], under); got = draw([line % tag], under); want = sum(np.roll(still, k, 1) * (.5 if abs(k) == far else 1) for k in range(-far, far + 1)) / (2 * far)
    off = np.abs(got - want)[:, far:-far]; ok = off.mean() <= .6 and off.max() <= 6; bad += not ok; print('%-62s %s | off by %.2f levels, at most %.0f' % (name, 'ok' if ok else 'WRONG', off.mean(), off.max()), flush=True)
for name, more in (('\\dblur', ''), ('\\dblur of \\blur3', r'\blur3')):
    for rays in (r'\rays(1,.5)', r'\rays(1,6)', r'\rays(.4,4000,2)'):
        for under in ((0, 0, 0), (90, 60, 40)): smeared('%s with %s, on %s' % (name, rays, 'black' if not any(under) else 'a colour'), r'{\an5\pos(480,200)\bord0\shad0\b1\fs110\1c&H3C78C8&%s%s%%s}RAYS' % (more, rays), r'\dblur(0,40)', 20, under)
# lamps behind a card, each with rays of its own colour: a red and a green one leave of the picture its blue
LAMPS = [r'{\light\lpos(450,170,300)\lint100\1c&H0000FF&}', r'{\light\lpos(510,230,300)\lint100\1c&H00FF00&}']
face = r'{\3d\an5\pos(480,200)\bord0\shad0\b1\fs110\1c&H%s&%s}RAYS'
cover = draw([r'{\light\ltype(ambient)\lint100}', face % ('FFFFFF', '')])[..., 0] / 255; part = (cover > .08) & (cover < .92); got = []
for name, lamps, lit in (('one lamp', LAMPS[:1], (40, 90, 255)), ('two lamps', LAMPS, (40, 255, 255)), ('two lamps, the other first', LAMPS[::-1], (40, 255, 255))):
    ink = draw([*lamps, face % ('3C78C8', '')])[part]; got.append(draw([*lamps, face % ('3C78C8', FULL)], (40, 90, 60))[part])
    off = np.abs(got[-1] - ink - np.array(lit, float) * (1 - cover[part][:, None])); ok = off.mean() <= 1.5; bad += not ok
    print('%-62s %s | %6d pixels, off by %.1f levels, at most %.0f' % ('a card with ' + name, 'ok' if ok else 'WRONG', part.sum(), off.mean(), off.max()), flush=True)
for x in range(8): over('at the right edge, a frame of %d columns' % (W + x), r'{\an5\pos(%d,200)\bord0\shad0\b1\fs110\1c&H3C78C8&%%s}RAYS' % (W + x - 40), r'\rays(9,4000,2,20,200)', w=W + x, cols=slice(-8, None))
print('FAULTS' if bad else 'fine', bad)
