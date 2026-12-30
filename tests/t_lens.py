r"""t_lens.py: \dof and \shutter blur all that is on a card. Each card is drawn sharp and blurred: with \dof the blurred one has to
be the sharp one with the lens's iris over it, worked out here, and with \shutter the mean of sharp ones while the shutter is
open: there a pattern that is pinned to the frame stays sharp in the moving letters. How near a plain white word comes to that is
the measure for the others. (Two things that lie over one another are blurred each on its own, so only one is seen here.)"""
import numpy as np
from csri import Dll
from head import head
W, H = 960, 540; FOC = 1337.0; d = Dll(); bad = 0
MADE = r'''vmoe tag my~halo: on layer behind; reach = size * 3; size = 12 in 1..100; pass across 1/2; pass down 1/2
vmoe formula my~halo across: out = sum(i, -12, 12, edge(x + i * size / 4, y) * exp(-i * i / 32)) / 10
vmoe formula my~halo down: out = sum(i, -12, 12, across(x, y + i * size / 4).r * exp(-i * i / 32)) / 10
vmoe formula my~halo: out = rgba(1, 0.9, 0.8, clamp(down(x, y).r * 1.2, 0, 1))
vmoe tag my~edge: on layer over
vmoe formula my~edge: out = rgba(1, 1, 1, body(x, y) * step(0.5, fract(x / 40)))
vmoe tag my~bars: on fill
vmoe formula my~bars: out = rgba(step(0.5, fract(x / 40)), 1, 1, out.a)
vmoe tag my~word: on fill
vmoe formula my~word: out = rgba(step(0.5, fract(bx / 40)), 1, 1, out.a)
vmoe tag my~letters: on layer over
vmoe formula my~letters: out = rgba(1, 1, 1, body(x, y) * step(0.5, fract(lx / 40)))
vmoe tag my~holes: on fill
vmoe formula my~holes: out = rgba(1, fract(y / 60), 0, step(0.5, fract(x / 40)))
'''
def draw(cam, lines, t=1.0, back=(0, 0, 0)):
    s = d.open((head(W, H, MADE) + ''.join('Dialogue: %d,0:00:00.00,0:00:05.00,Default,,0,0,0,,%s\n' % (i, l) for i, l in enumerate(cam + lines))).encode('utf-8-sig'), None, W, H)
    r = [s.draw(q, back)[..., :3].astype(float) for q in (t if isinstance(t, list) else [t])]; s.close(); return r if isinstance(t, list) else r[0]
def iris(a, R):
    """a picture with a disc of R pixels in radius over every pixel"""
    n = int(np.ceil(R)) + 1; y, x = np.mgrid[-n*8-4+.5:n*8+4, -n*8-4+.5:n*8+4] / 8
    k = ((x*x + y*y) <= R*R).astype(float).reshape(2*n+1, 8, 2*n+1, 8).mean((1, 3)); k /= k.sum(); size = (H + 2*n, W + 2*n); K = np.fft.rfft2(k, size)
    return np.stack([np.fft.irfft2(np.fft.rfft2(a[..., c], size) * K, size)[n:n+H, n:n+W] for c in range(3)], -1)
def say(name, off, tol):
    global bad; ok = off <= tol; bad += not ok; print('%-58s %s | off by %.1f of 255' % (name, 'ok' if ok else 'WRONG', off), flush=True)
P = r'\3d\an5\pos(%d,270)\bord0\shad0\1c&HFFFFFF&\fs%d'
NOISE = r'\1noise(40,0,2,3,0,3,0,&H2030FF&,&H20E0FF&,&HFFE0A0&,&HFF6020&)'
LIGHT = [r'{\light\ltype(spot)\lpos(480,270,-300)\ltarget(480,270,0)\lcone(30,5)\lint150}', r'{\light\ltype(ambient)\lint30}']
CASES = [('a pattern', [r'{%s' + NOISE + '}Blur']), ('a gradient', [r'{%s\1vc(&H000000&,&HFFFFFF&,&H0000FF&,&HFF0000&)}Blur']), ('stripes of a made tag', [r'{%s\~my~bars()}Blur']),
 ('stripes that let the video through', [r'{%s\~my~holes()}Blur']), ('a pattern on the border', [r'{%s\bord12\1a&HFF&' + NOISE.replace('1noise', '3noise') + '}Blur']),
 ('a pattern and \\blur', [r'{%s\blur6' + NOISE + '}Blur']), ('a matte of numbers', [r'{%s\mask(0,1,1,30,0,1,3)}Blur']), ('a half sung word', [r'{%s\2c&H0000FF&\kf400}Blur']), ('a layer over', [r'{%s\1c&H000000&\~my~edge()}Blur']),
 ('a layer behind, with passes', [r'{%s\1a&HFF&\~my~halo()}Blur']), ('two words of a line', [r'{%s\~my~bars()}Bl{\fscx220} {\fscx100\1c&H40A0FF&}r']), ('stripes on the word', [r'{%s\~my~word()}Blur']), ('a layer on the letters', [r'{%s\1c&H000000&\~my~letters()}Blur']), ('the light of a spot', LIGHT + [r'{%s}Blur'])]
# Isolate each border or layer by hiding the letter fill. A moving highlight
# crosses the centre at both the iris and shutter test times.
LETTERING = [
    ('extra borders', [r'{%s\1a&HFF&\bord6\3c&HFF5544&\mbord(8,FFFFFF,12,35B7FF)}Blur']),
    ('soft border transitions', [r'{%s\1a&HFF&\bord4\3c&HFF5544&\mbord(7,FFFFFF,9,35B7FF)\mbsoft(2,4)}Blur']),
    ('a plate', [r'{%s\1a&HFF&\plate(15,9,12,&H4CA7FF&,4,&HFFFFFF&)}Blur']),
    ('a sticker', [r'{%s\1a&HFF&\sticker(9,15,&HBBFFFF&,3,&HEF6B56&)}Blur']),
    ('an extrusion', [r'{%s\1a&HFF&\extrude(12,18,&HFF9900&,.34)}Blur']),
    ('a marker', [r'{%s\1a&HFF&\marker(41,.7,23,&HFFFFFF&,5,10,0,0,0,right,block,0,0)}Blur']),
    ('a highlight', [r'{%s\1a&HFF&\sweep(400,1200,120,12,&HFFFFFF&,body,.7,2,200)}Blur']),
]
fill = lambda ls, x, size: [l % (P % (x, size)) if '%s' in l else l for l in ls]
# \dof: the iris of the filter is the one that fits the plain word
plain = ['{%s}Blur']; a = draw([r'{\camera}'], fill(plain, 480, 200))
for aperture, tol in ((9, 6), (40, 6), (110, 8)):
    lens = r'{\camera\dof(%g,%g)}' % (FOC / 2, aperture); b = draw([lens], fill(plain, 480, 200))
    off, R = min((np.abs(iris(a, r) - b).max(), r) for r in np.arange(max(.5, aperture / 4 - 3), aperture / 4 + 3, .25)); say('\\dof, blur of %.2f pixels: a plain word' % R, off, tol)
    for name, ls in CASES + LETTERING: say('\\dof, blur of %.2f pixels: %s' % (R, name), np.abs(iris(draw([r'{\camera}'], fill(ls, 480, 200)), R) - draw([lens], fill(ls, 480, 200))).max(), tol + 2)
# \shutter: a camera that passes the card, 8 pixels a frame of 25 a second
go = r'\cpos(0,270,-1337)\ctarget(0,270,0)\t(0,4800,\cpos(960,270,-1337)\ctarget(960,270,0))'; times = [2.4 + q / 1000 for q in range(-20, 21)]
for name, ls in [('a plain word', plain)] + CASES:
    # (patterns lie on whole pixels, and jump from one to the next; the edge of a \kf goes on by itself meanwhile)
    if 'pattern' in name or 'numbers' in name or 'sung' in name: continue
    ls = fill(ls, 480, 200); w = np.ones(len(times)); w[0] = w[-1] = .5; want = np.tensordot(w / w.sum(), draw([r'{\camera%s}' % go], ls, times), 1)
    # (hard edges that go along lie on whole pixels in the sharp ones: a pixel is an eighth of the way)
    say('\\shutter: ' + name, np.abs(draw([r'{\camera\shutter(360)%s}' % go], ls, 2.4) - want).max(), 32 if 'on the' in name else 12)
# The shutter moves a finished cutout. Rebuilding it at subpixel positions
# can change which gaps a sticker bridges. Average translations of a single
# sharp image over the eight pixels travelled during this exposure instead.
for name, lines in LETTERING:
    ls = fill(lines, 480, 200)
    mid = draw([r'{\camera%s}' % go], ls, 2.4)
    assert mid.max() > 100, name
    want = sum(np.roll(mid, i, axis=1) * (.5 if abs(i) == 4 else 1) for i in range(-4, 5)) / 8
    got = draw([r'{\camera\shutter(360)%s}' % go], ls, 2.4)
    say('\\shutter: ' + name, np.abs(got - want).max(), 6)
    camera = [r'{\camera\dof(%g,110)}' % (FOC / 2)]
    whole = draw(camera, ls)
    assert whole.max() > 50, name
    clipped = draw(camera, [l.replace('{', r'{\clip(301,200,660,333)', 1) for l in ls])
    want = np.zeros_like(whole)
    want[200:333, 301:660] = whole[200:333, 301:660]
    say('\\dof, clipped: ' + name, np.abs(clipped - want).max(), 1)
# both at once, over stripes that stand still: the lens over the mean
ls = fill(CASES[2][1], 480, 200); both = draw([r'{\camera\dof(%g,40)\shutter(360)%s}' % (FOC / 2, go)], ls, 2.4)
say('\\dof and \\shutter: stripes of a made tag', np.abs(iris(np.tensordot(w / w.sum(), draw([r'{\camera%s}' % go], ls, times), 1), 9.75) - both).max(), 10)
# a card half out of the picture, and one cut by a clip, are pieces of the whole one
for what, more in (('\\dof', r'\dof(%g,40)' % (FOC / 2)), ('\\dof, a wide lens', r'\dof(%g,110)' % (FOC / 2)), ('\\shutter', r'\shutter(360)')):
    word = lambda x: [r'{\3d\an5\move(%d,270,%d,270,0,4800)\bord0\shad0\1c&HFFFFFF&\fs200\~my~word()}Blur' % (x - 200, x + 760)]   # at x after a second
    whole = draw([r'{\camera%s}' % more], word(490)); part = draw([r'{\camera%s}' % more], word(970)); assert part[:, 480:].max() > 100
    say(what + ': half out of the picture', np.abs(part[:, 480:] - whole[:, :480]).max(), 2)
    cut = draw([r'{\camera%s}' % more], [l.replace('{', r'{\clip(301,200,660,333)', 1) for l in word(490)]); want = np.zeros_like(whole); want[200:333, 301:660] = whole[200:333, 301:660]
    say(what + ': in a clip', np.abs(cut - want).max(), 1)
# a gradient with four corners alike is the plain colour, whichever thread comes to it first
for what, more in (('\\dof', r'\dof(%g,40)' % (FOC / 2)), ('\\shutter', r'\shutter(360)' + go)):
    off = 0
    for c, al in (('FFFFFF', '00'), ('FFFFFF', '60'), ('4183C5', '00'), ('070B0D', '20')):
        ls = [r'{\3d\an5\pos(480,270)\bord9\fs150\1a&H%s&\3a&H%s&%%s}up\Ndown' % (al, al)]
        one = draw([r'{\camera%s}' % more], [ls[0] % (r'\1c&H%s&\3c&H%s&' % (c, c))], 2.4)
        four = ''.join(r'\%dvc(%s)' % (k, ','.join(['&H%s&' % c] * 4)) for k in (1, 3))
        for _ in range(6): off = max(off, np.abs(draw([r'{\camera%s}' % more], [ls[0] % four], 2.4) - one).max())
    say(what + ': a gradient of one colour is that colour', off, 0)
print('WRONG: %d' % bad)
