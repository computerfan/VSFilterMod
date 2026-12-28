r"""t_sweep.py: \kf goes over the letters alone and at one speed, whatever is beside them: a border, a blur, a lens, a move of the camera.
Before its time a syllable shows nothing of the colour it will have, not even at its left edge. And a word cut by a clip or by the picture's edge has the colours that it has whole, in every way of drawing it."""
import numpy as np
from csri import Dll
from head import head, T

W, H = 640, 240; dll = Dll(); bad = 0; BACK = (90, 60, 40)
TAGS = T('on fill', 'out = rgba(1, 0.4 + 0.4 * sin(x / 5), 0.2, 1)') + T('on layer behind; reach = 20', 'out = rgba(0.3, 0.9, 1, edge(x, y))', name='my~b')
def opened(line, style='Bare', extra=''):
    return dll.open((head(W, H, TAGS) + extra + 'Dialogue: 1,0:00:01.00,0:00:09.00,%s,,0,0,0,,%s\n' % (style, line)).encode('utf-8-sig'), w=W, h=H)
def say(ok, what):
    global bad
    bad += not ok; print(('ok  ' if ok else 'BAD ') + what)

# a box of 320 pixels, swept in two seconds: its last red column in the middle row
BOX = r'\p1\1c&H0000FF&\2c&H00FF00&\3c&H400000&%s}m 0 0 l 320 0 320 80 0 80'
for name, tags in (('no more', ''), ('a border', r'\bord6'), (r'\blur3', r'\blur3'), (r'\blur12', r'\blur12'), (r'\be4', r'\be4'), (r'a border and \blur6', r'\bord5\blur6'), (r'\xblur20', r'\xblur20'),
                   ('a gradient', r'\blur4\1vc(&H0000FF&,&H0000F8&,&H0000FF&,&H0000F8&)\2vc(&H00FF00&,&H00F800&,&H00FF00&,&H00F800&)'), (r'\dither1', r'\blur5\dither1'),
                   (r'\3d', r'\3d\blur5'), (r'\frz180', r'\frz180'), (r'\frz180\blur8', r'\frz180\blur8')):
    turned = 'frz180' in tags; at = r'\an7\pos(160,80)' if not turned else r'\an7\pos(480,160)'
    s = opened('{' + at + r'\kf200' + BOX % tags); got = []
    for t in (0.25, 0.5, 1.0, 1.5, 1.9):
        row = s.draw(1 + t)[120, :, :3].astype(int); red = np.nonzero((row[:, 2] > 150) & (row[:, 1] < 100))[0]
        got.append(None if not len(red) else (480 - int(red[0]) if turned else int(red[-1]) - 159))
    s.close(); want = [40, 80, 160, 240, 304]
    say(None not in got and max(abs(a - b) for a, b in zip(got, want)) <= 1, '%s: %s columns are sung, %s expected' % (name, got, want))
# before and after its time a word has one colour, with all its soft edge
for tags in ('', r'\blur8', r'\bord4\be3'):
    a, b, c, d = (opened(r'{\an7\pos(160,80)' + k + BOX % tags) for k in (r'\k100\kf200', '', r'\1c&H0000FF&\k0', ''))
    whole = opened(r'{\an7\pos(160,80)\p1\1c&H0000FF&\3c&H400000&%s}m 0 0 l 320 0 320 80 0 80' % tags)
    say(not (a.draw(4.5, BACK) != whole.draw(4.5, BACK)).any(), 'after its time all of it is in the first colour' + (' with ' + tags if tags else ''))
    for s in (a, b, c, d, whole): s.close()

# a syllable whose time has not come: whatever its first colour is, not a pixel shows it; in its time it is seen
for sung in (r'\k100', r'\kf100', r'\ko100'):
    wrong, n = [], 0
    for tags in ('', r'\bord2', r'\shad3', r'\blur2', r'\be1', r'\bord3\blur1\shad2', r'\frz20', r'\3d\fry20', r'\fscx180', r'\1a&H60&', r'\blend(add)', r'\dither1\blur1', r'\2vc(&HFF00&,&HFFFF&,&HFF00&,&HFFFF&)', r'\2noise(20,1,3)'):
        for x in (100, 100.4, 100.8):
            for start in (r'\k100}o{', r'\kt100'):
                a, b = (opened(r'{\an7\bord0\shad0\fs60\pos(%g,80)' % x + start + sung + tags + first + '}Hill') for first in (r'\1c&HFF&', r'\1c&HFF0000&\1vc(&HFF0000&,&HFF0000&,&HFFFFFF&,&HFFFFFF&)'))
                off = [int((a.draw(1 + t, BACK) != b.draw(1 + t, BACK)).any(-1).sum()) for t in (.1, .97, 1.9)]; a.close(); b.close(); n += 1
                if any(off[:2]) or not off[2]: wrong.append((tags, x, off))
    say(not wrong, r'%s: nothing of its first colour before its time, in %d words%s' % (sung, n, ': ' + str(wrong[:3]) if wrong else ''))

# a word cut to a narrow piece is that piece of the whole word: each way of drawing, at times when the edge is before, in and behind the piece
WORD = r'{\an5\pos(320.3,120.6)\1c&H3040FF&\2c&H40E060&\3c&H602010&\k0%s\kf400}Sweeping'
M = r'Dialogue: 0,0:00:01.00,0:00:09.00,Bare,,0,0,0,,{\group(m,hide)\an5\pos(320,120)\p1\blur6}m 0 0 l 420 0 420 60 0 60' + '\n'
WAYS = [('plain', ''), ('border and blur', r'\bord3\blur2'), (r'\1vc', r'\1vc(&HFF&,&HFF00&,&HFF0000&,&HFFFF&)'), (r'\2vc', r'\2vc(&HFF&,&HFF00&,&HFF0000&,&HFFFF&)'), (r'\1noise', r'\1noise(30,1,3)'),
        (r'\blend(add)', r'\blend(add)'), (r'\blend(mult)', r'\blend(mult)'), (r'\dither1', r'\blur3\dither1'), ('see-through', r'\1a&H50&\2a&HA0&\bord2'), ('a tag on fill', r'\~my~a()'),
        ('a tag behind', r'\~my~b()'), (r'\3d', r'\3d\fry25'), (r'\mask(name)', r'\mask(m)'), (r'\mask with noise', r'\mask(40,1,3)\1noise(30,1,3)'), ('a vector clip', None)]
for name, tags in WAYS:
    wrong = pieces = 0; extra = M if tags and 'mask(m)' in tags else ''
    vector = tags is None; tags = tags or ''
    full = opened(WORD % tags, extra=extra); F = [full.draw(1 + t, BACK) for t in (0.4, 1.9, 3.3)]; full.close()
    for x0, x1 in ((0, 200), (200, 260), (250, 251), (260, 430), (330, 640), (470, 540)):
        clip = r'\clip(m %d 0 l %d 0 %d 240 %d 240)' % (x0, x1, x1, x0) if vector else r'\clip(%d,0,%d,240)' % (x0, x1)
        s = opened(WORD % (tags + clip), extra=extra)
        for t, f in zip((0.4, 1.9, 3.3), F): pieces += 1; wrong += int((s.draw(1 + t, BACK)[:, x0:x1] != f[:, x0:x1]).any(-1).sum())
        s.close()
    colours = len({tuple(p) for p in F[1].reshape(-1, 4)[::7]})
    say(not wrong and colours > 3, '%s: %d pixels wrong in %d pieces of a word' % (name, wrong, pieces))
# and beyond the picture's left edge: a word that is being sung, and one whose time has not come yet
for sung in (r'\kf200', r'\kt500\k100'):
    for tags in ('', r'\blur6', r'\1vc(&HFF&,&HFF00&,&HFF0000&,&HFFFF&)'):
        a = opened(r'{\an7\pos(200,80)' + sung + BOX % tags); b = opened(r'{\an7\pos(-100,80)' + sung + BOX % tags); n = 0
        for t in (0.3, 1.0, 1.7): n += int((a.draw(1 + t, BACK)[:, 300:560] != b.draw(1 + t, BACK)[:, :260]).any(-1).sum())
        a.close(); b.close(); say(not n, '%s beyond the left edge%s: %d pixels wrong' % (sung, ' with ' + tags[:6] if tags else '', n))
print('BAD: %d' % bad if bad else 'all ok')
