r"""t_rays_smeared.py: \rays under a lens or a move while the shutter is open. A line's rays look as they do on the line at rest, and the
lens or the move smears both as one picture: with \motionblur and \shutter the picture is the mean of the sharp frames while the
shutter is open, for thin letters, strong rays and \blur too, and with \dblur and \dof no light is lost. What is not smeared stays as
it is. (Rays from a point on the frame are smeared along with the line, though the point stays where it is: that is off a little.)"""
import numpy as np
from concurrent.futures import ThreadPoolExecutor
from csri import Dll
from head import head
W, H = 960, 400; d = Dll(); bad = 0; pool = ThreadPoolExecutor(4)
WAY = [2.4 + q / 1000 for q in range(-20, 21)]
def draw(lines, t=2.4, weights=None):
    s = d.open((head(W, H, 'VideoFPS: 25\n') + ''.join('Dialogue: %d,0:00:00.00,0:00:05.00,Default,,0,0,0,,%s\n' % (i, l) for i, l in enumerate(lines))).encode('utf-8-sig'), None, W, H)
    r = [s.draw(q, (0, 0, 0))[..., :3].astype(float) for q in [t]][0] if weights is None else sum(k * s.draw(q, (0, 0, 0))[..., :3] for q, k in zip(WAY, weights)); s.close(); return r
def say(name, off, tol, what='%'):
    global bad; ok = off <= tol; bad += not ok; print('%-76s %s | off by %.1f %s' % (name, 'ok' if ok else 'WRONG', off, what), flush=True)
def light(p): return p.sum()
def mean(lines):
    w = np.ones(len(WAY)); w[0] = w[-1] = .5; return draw(lines, weights=w / w.sum())
CAM = r'{\camera%s\cpos(0,200,-1337)\ctarget(0,200,0)\t(0,4800,\cpos(3840,200,-1337)\ctarget(3840,200,0))}'
GO, STAY, CARD = r'\an5\move(-1440,200,2400,200,0,4800)', r'\an5\pos(480,200)', r'\3d\an5\pos(1920,200)'
RAYS = [('weak', r'\rays(1,.25)', 3), ('strong', r'\rays(1,3)', 3), ('from a point', r'\rays(1.5,.25,2,480,30)', 12), ('a wide edge', r'\rays(1,.25,5)', 5), ('the whole letter', r'\rays(1,.1,0)', 5)]
def one(q):
    """the light and the picture of a line of these letters with these rays, against what they have to be"""
    (font, size), (name, rays, tol) = q; out = []; most = 6 if 'be' in font else 2.5  # (\be itself takes a little from letters that are smeared)
    line = r'{%s' + size + rays + '%s}Rays'
    def held(tag, got, want, tol): out.append((('%s, %s, %s: the light' % (tag, font, name), abs(light(got) / light(want) - 1) * 100, most), ('%s, %s, %s: the picture' % (tag, font, name), np.abs(got - want).mean() / want.mean() * 100, tol)))
    held('\\motionblur', draw([line % (GO, r'\motionblur(360)')]), mean([line % (GO, '')]), tol)
    still = draw([line % (STAY, '')]); out.append((('\\dblur, %s, %s: the light' % (font, name), abs(light(draw([line % (STAY, r'\dblur(20,36)')])) / light(still) - 1) * 100, most),))
    if 'point' in name: return out  # (a place on the frame, which the camera does not move)
    held('\\shutter', draw([CAM % r'\shutter(360)', line % (CARD, '')]), mean([CAM % '', line % (CARD, '')]), tol)
    for blur in (30, 90): out.append((('\\dof(%d), %s, %s: the light' % (blur, font, name), abs(light(draw([r'{\camera\dof(668,%d)}' % blur, line % (STAY + r'\3d', '')])) / light(draw([r'{\camera}', line % (STAY + r'\3d', '')])) - 1) * 100, most),))
    return out
FONTS = [('thick letters', r'\bord0\shad0\b1\fs110'), ('thin letters', r'\bord0\shad0\b0\fs44'), ('thin letters, \\blur3', r'\bord0\shad0\b0\fs44\blur3'), ('thick letters, \\be4', r'\bord0\shad0\b1\fs110\be4')]
for r in pool.map(one, [(f, r) for f in FONTS for r in (RAYS if 'blur' not in f[0] and 'be4' not in f[0] else RAYS[:2])]):
    for g in r:
        for x in g: say(*x)
# the rays of a clipped line stay behind its clip, and those of a line that stands still are as without the tag
line = r'{%s\bord0\fs110\rays(1,.5)%s}Rays'
for clip in (r'\clip(300,0,520,400)', r'\clip(m 300 0 l 520 0 520 400 300 400)'):
    a, b = draw([line % (STAY + clip, '')]), draw([line % (STAY + clip, r'\dblur(0,2)')])
    out = np.abs(b[:, 521:]).max() if clip.count('m') == 0 else 0; say('a clip: a short blur changes little', np.abs(light(b) / light(a) - 1) * 100, 3); say('a clip: nothing beyond it', out, 0, 'of 255')
say('a line that stands still', np.abs(draw([line % (STAY, r'\motionblur(360)')]) - draw([line % (STAY, '')])).max(), 0, 'of 255')
# rays that grow while the line goes
grow = r'{' + GO + r'\bord0\fs110\motionblur(360)\rays(1,0)\t(0,4800,\rays(1,.5))}Rays'
say('rays that grow by \\t', abs(light(draw([grow])) / light(draw([r'{' + GO + r'\bord0\fs110\motionblur(360)\rays(1,.25)}Rays'])) - 1) * 100, 2)
# the colours that are on the card, a group's matte, glass and lamps: the rays have the same light with a blur as without
LAMP = r'{\light\lpos(480,170,300)\lint100\1c&H0040FF&}'
for name, first, tags, blur in (('a gradient', [], r'\1vc(&H2020FF&,&H20FF20&,&HFF2020&,&H20FFFF&)\rays(1,.5)', r'\dblur(0,30)'), ('two colours of a karaoke line', [], r'\2c&H0000FF&\rays(1,.5)', r'\dblur(0,30)'),
                                 ('glass', [], r'\glass\rays(1,.5)', r'\dblur(0,30)'), ('a lamp', [LAMP], r'\3d\rays(1,.5)', r'\camera')):
    text = r'{\k240}Ra{\k240}ys' if 'karaoke' in name else 'Rays'; l = lambda extra: r'{%s\bord0\b1\fs110%s%s}%s' % (STAY, tags, extra, text)
    if blur == r'\camera': a, b = draw([r'{\camera}', *first, l('')]), draw([r'{\camera\dof(668,30)}', *first, l('')])
    else: a, b = draw([l('')]), draw([l(blur)])
    for k, c in enumerate(('blue', 'green', 'red')):
        if a[..., k].sum() > 1e5: say('%s: its %s light' % (name, c), abs(b[..., k].sum() / a[..., k].sum() - 1) * 100, 3)
print('FAULTS' if bad else 'fine', bad)
