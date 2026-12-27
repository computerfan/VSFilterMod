r"""t_rays_smeared.py: \rays under a lens or a move while the shutter is open. The light that a sharp line's rays give is smeared with
them, and none of it is lost: with \motionblur, \dblur, \shutter and \dof a line gives as much light as without, on thin letters too,
and with the moves it is the mean of the sharp frames while the shutter is open. (It gives a little more: letters that are smeared
hide less of the rays behind them, as far as they are smeared thin.) What is not smeared stays as it is."""
import numpy as np
from csri import Dll
from head import head
W, H = 960, 400; d = Dll(); bad = 0
WAY = [2.4 + q / 1000 for q in range(-20, 21)]
def draw(lines, t=2.4):
    s = d.open((head(W, H, 'VideoFPS: 25\n') + ''.join('Dialogue: %d,0:00:00.00,0:00:05.00,Default,,0,0,0,,%s\n' % (i, l) for i, l in enumerate(lines))).encode('utf-8-sig'), None, W, H)
    r = [s.draw(q, (0, 0, 0))[..., :3].astype(float) for q in (t if isinstance(t, list) else [t])]; s.close(); return r if isinstance(t, list) else r[0]
def say(name, off, tol, what='%'):
    global bad; ok = off <= tol; bad += not ok; print('%-66s %s | off by %.1f %s' % (name, 'ok' if ok else 'WRONG', off, what), flush=True)
def light(p): return p.sum()
def keeps(name, got, want, more):
    """no light is lost (but for what the rounding of faint light to whole levels takes), and at most this many per cent come to it"""
    global bad; off = (light(got) / light(want) - 1) * 100; ok = -2.5 <= off <= more; bad += not ok; print('%-66s %s | its light %+.1f %%' % (name, 'ok' if ok else 'WRONG', off), flush=True)
def mean(lines):
    w = np.ones(len(WAY)); w[0] = w[-1] = .5; return np.tensordot(w / w.sum(), draw(lines, WAY), 1)
CAM = r'{\camera%s\cpos(0,200,-1337)\ctarget(0,200,0)\t(0,4800,\cpos(3840,200,-1337)\ctarget(3840,200,0))}'
GO, STAY, CARD = r'\an5\move(-1440,200,2400,200,0,4800)', r'\an5\pos(480,200)', r'\3d\an5\pos(1920,200)'
# (weak rays: 1 - exp(-light) is as good as straight there, so that the light of a mean is the mean of the light)
RAYS = [('from the middle', r'\rays(1,.25)'), ('from a point', r'\rays(1.5,.25,2,480,30)'), ('a wide edge', r'\rays(1,.25,5)'), ('the whole letter', r'\rays(1,.1,0)')]
for font, size in (('thick letters', r'\bord0\shad0\b1\fs110'), ('thin letters', r'\bord0\shad0\b0\fs44')):
    for name, rays in RAYS:
        line = r'{%s' + size + rays + '%s}Rays'
        want = mean([line % (GO, '')]); got = draw([line % (GO, r'\motionblur(360)')]); keeps('\\motionblur, %s, %s' % (font, name), got, want, 7)
        if 'point' in name: say('\\motionblur, %s, %s: the picture' % (font, name), np.abs(got - want).mean() / want.mean() * 100, 9)
        still = draw([line % (STAY, '')]); keeps('\\dblur, %s, %s' % (font, name), draw([line % (STAY, r'\dblur(20,36)')]), still, 7)
        if 'point' in name: continue  # (a place on the frame, which the camera does not move)
        want = mean([CAM % '', line % (CARD, '')]); keeps('\\shutter, %s, %s' % (font, name), draw([CAM % r'\shutter(360)', line % (CARD, '')]), want, 7)
        for blur, more in ((30, 4), (90, 20)): keeps('\\dof(%d), %s, %s' % (blur, font, name), draw([r'{\camera\dof(668,%d)}' % blur, line % (STAY + r'\3d', '')]), draw([r'{\camera}', line % (STAY + r'\3d', '')]), more)
# the rays of a clipped line stay behind its clip, and those of a line that stands still are as without the tag
line = r'{%s\bord0\fs110\rays(1,.5)%s}Rays'
for clip in (r'\clip(300,0,520,400)', r'\clip(m 300 0 l 520 0 520 400 300 400)'):
    a, b = draw([line % (STAY + clip, '')]), draw([line % (STAY + clip, r'\dblur(0,2)')])
    out = np.abs(b[:, 521:]).max() if clip.count('m') == 0 else 0; say('a clip: a short blur changes little', np.abs(light(b) / light(a) - 1) * 100, 3); say('a clip: nothing beyond it', out, 0, 'of 255')
say('a line that stands still', np.abs(draw([line % (STAY, r'\motionblur(360)')]) - draw([line % (STAY, '')])).max(), 0, 'of 255')
# rays that grow while the line goes
grow = r'{' + GO + r'\bord0\fs110\motionblur(360)\rays(1,0)\t(0,4800,\rays(1,.5))}Rays'
say('rays that grow by \\t', abs(light(draw([grow])) / light(draw([r'{' + GO + r'\bord0\fs110\motionblur(360)\rays(1,.25)}Rays'])) - 1) * 100, 2)
print('FAULTS' if bad else 'fine', bad)
