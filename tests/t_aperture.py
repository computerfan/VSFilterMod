r"""t_aperture.py: the spot that \dof makes of a point, narrow and wide, round and with blades, even and soft (its sixth value). A word
and dots of light are drawn sharp and out of focus: the blurred picture has to be the sharp one with the exact iris over it, worked
out here from its formula, on the letters and for what is on them. A blur that widens or gets softer doesn't jump, the light stays
the same, and a piece of a blurred card is that of the whole one."""
import numpy as np
from csri import Dll
from head import head
W, H = 960, 540; FOC = 480 / np.tan(np.radians(19.8)); d = Dll(); bad = 0
MADE = 'vmoe tag my~bars: on fill\nvmoe formula my~bars: out = rgba(step(0.5, fract(x / 40)), 1, 1, out.a)\n'
def draw(cam, line, t=1.0, clip=''):
    ls = [r'{\camera\dof(%s)}' % cam if cam else r'{\camera}', r'{\3d\an5\pos(480,270)\bord0\shad0\1c&HFFFFFF&%s%s' % (clip, line)]
    s = d.open((head(W, H, MADE) + ''.join('Dialogue: %d,0:00:00.00,0:00:05.00,Default,,0,0,0,,%s\n' % (i, l) for i, l in enumerate(ls))).encode('utf-8-sig'), None, W, H)
    r = [s.draw(q, (0, 0, 0))[..., :3].astype(float) for q in (t if isinstance(t, list) else [t])]; s.close(); return r if isinstance(t, list) else r[0]
def iris(R, blades=0, angle=0, soft=0, n8=8):
    n = int(np.ceil(R)) + 1; q = (np.arange(-n8 * n, n8 * n + n8) + .5) / n8 - .5; x, y = np.meshgrid(q, q); way = np.hypot(x, y) / R
    if blades: s = 2 * np.pi / blades; a = (np.arctan2(y, x) + np.pi / 2 - np.radians(angle)) % s - s / 2; way = way * np.cos(a) / np.cos(s / 2)
    # (a lens turns the picture of its iris round: with three blades a corner shows below)
    k = ((way <= 1) * 16. ** (-soft * way ** 2)).reshape(2 * n + 1, n8, 2 * n + 1, n8).mean((1, 3))[::-1, ::-1]; return k / k.sum()
def under(a, k):
    n = k.shape[0] // 2; size = (H + 2 * n, W + 2 * n); K = np.fft.rfft2(k, size)
    return np.stack([np.fft.irfft2(np.fft.rfft2(a[..., c], size) * K, size)[n:n + H, n:n + W] for c in range(3)], -1)
def say(name, off, tol, unit='of 255'):
    global bad; ok = off <= tol; bad += not ok; print('%-66s %s | off by %.2f %s' % (name, 'ok' if ok else 'WRONG', off, unit), flush=True)
cam = lambda R, *more: ','.join('%.9g' % v for v in (FOC / 2, 4 * R) + more) # a card at twice the distance in focus
WORD, BARS = r'\fs200}Blur', r'\fs200\~my~bars()}Blur'
DOTS = r'\1c&HFFFFFF&\p1}m 0 0 b 8 0 8 12 0 12 b -8 12 -8 0 0 0 m 200 100 b 208 100 208 112 200 112 b 192 112 192 100 200 100'
sharp = {k: draw('', k) for k in (WORD, BARS, DOTS)}; assert all(v.max() > 200 for v in sharp.values())
# what the filter does is the iris of the formula: (rows of pixels have their chord through the middle, which counts for narrow ones)
for R, tol in ((5, 8), (12, 4), (14.9, 3), (15.1, 3), (22, 2), (29.9, 2), (31, 2), (45, 2), (90, 2)):
    for blades, angle in ((0, 0), (6, 17), (3, 50)):
        for soft in (0, .3, 1):
            k = iris(R, blades, angle, soft); c = cam(R, blades, angle, 1, soft); more = 1.6 if blades else 1
            off = [np.abs(under(sharp[l], k) - draw(c, l)).max() for l in (WORD, BARS)]
            say('blur of %g, %s, soft %g: a word, stripes' % (2 * R, '%d blades' % blades if blades else 'round', soft), max(off), tol * more)
# dots, made brighter so that their steps count: the spot's shape
for R in (12, 25, 45):
    for soft in (0, 1):
        k = iris(R, 0, 0, soft) * 6; want = np.minimum(under(sharp[DOTS], k), 255); say('dots, blur of %g, soft %g, gain 6' % (2 * R, soft), np.abs(want - draw(cam(R, 0, 0, 6, soft), DOTS)).max() / want.max() * 100, 13 if R < 15 else 11, '% of the brightest')
# nothing jumps while a blur widens or gets softer
for soft in (0, .3, 1):
    for R in (10, 15, 20, 30, 40, 60): say('from a blur of %g to one a little wider, soft %g' % (2 * R, soft), np.abs(draw(cam(R - .01, 0, 0, 1, soft), WORD) - draw(cam(R + .01, 0, 0, 1, soft), WORD)).max(), 2)
for R in (5, 12, 25, 45): say('a blur of %g that begins to be soft' % (2 * R), np.abs(draw(cam(R), WORD) - draw(cam(R, 0, 0, 1, .002), WORD)).max(), 1)
# the light: as much as before
for R in (4, 12, 25, 45):
    for soft in (0, .5, 1): say('the light of a word, blur of %g, soft %g' % (2 * R, soft), abs(draw(cam(R, 0, 0, 1, soft), WORD).sum() / sharp[WORD].sum() - 1) * 100, .6, '%')
# values: the sixth one left out, out of its range, and moving
a, b = draw(cam(20), WORD), draw(cam(20, 0, 0, 1, 1), WORD)
say('soft left out, 0 and below 0 are one', max(np.abs(draw(c, WORD) - a).max() for c in (cam(20, 0, 0, 1, 0), cam(20, 0, 0, 1, -3), cam(20, 0, 0, 1) + ',')), 0)
say('soft above 1 is 1', np.abs(draw(cam(20, 0, 0, 1, 7), WORD) - b).max(), 0); assert np.abs(a - b).max() > 20
go = draw(cam(20) + r')\t(0,2000,\dof(' + cam(20, 0, 0, 1, 1), WORD, [0.0, 1.0, 2.5])
for t, soft, g in zip((0, 1, 2.5), (0, .5, 1), go): say('\\t at %g s' % t, np.abs(g - draw(cam(20, 0, 0, 1, soft), WORD)).max(), 0)
# a piece of what is on a card is that of the whole
for R in (12, 25, 45, 90):
    for soft in (0, 1):
        c = cam(R, 0, 0, 1, soft); whole = draw(c, BARS); want = np.zeros_like(whole); want[211:320, 333:645] = whole[211:320, 333:645]
        say('a piece, blur of %g, soft %g' % (2 * R, soft), np.abs(draw(c, BARS, clip=r'\clip(333,211,645,320)') - want).max(), 1)
raise SystemExit(bad > 0)
