r"""t_layout.py: LayoutResX and LayoutResY in the header: what counts in pixels of the video then counts in pixels of that size. Scripts with the two
keys against scripts without them that have to give the same picture, the same script on videos of several sizes, a video stored narrower than it
is shown, lines that scroll, and headers that say nothing of use."""
import re
import numpy as np
from csri import Dll

P = (384, 216); dll = Dll(); bad = 0; BACK = (90, 60, 40)
STYLES = ('Style: Bare,Arial,%d,&H00FFFFFF,&H000000FF,&H0020C0F0,&H00806020,-1,0,0,0,100,100,0,0,1,0,0,5,0,0,0,1\n'
          'Style: Box,Arial,%d,&H00FFFFFF,&H000000FF,&H0020C0F0,&H00806020,-1,0,0,0,100,100,0,0,3,6,0,5,0,0,0,1\n')
MADE = 'vmoe tag my~a: on layer behind; reach = 20\nvmoe formula my~a: out = rgba(0.3, 0.9, 1, edge(x, y))\n'
def script(line, play=P, layout=None, bas='yes', keys=None, fs=70, style='Bare', effect=''):
    if keys is None: keys = 'LayoutResX: %d\nLayoutResY: %d\n' % layout if layout else ''
    return ('[Script Info]\nScriptType: v4.00+\nVmoeASS: 1.1\nPlayResX: %d\nPlayResY: %d\n%sScaledBorderAndShadow: %s\n%s\n[V4+ Styles]\nFormat: Name, Fontname, Fontsize, PrimaryColour, SecondaryColour, '
            'OutlineColour, BackColour, Bold, Italic, Underline, StrikeOut, ScaleX, ScaleY, Spacing, Angle, BorderStyle, Outline, Shadow, Alignment, MarginL, MarginR, MarginV, Encoding\n' % (*play, keys, bas, MADE)
            + STYLES % (fs, fs) + '\n[Events]\nFormat: Layer, Start, End, Style, Name, MarginL, MarginR, MarginV, Effect, Text\n'
            + (line if line.startswith('Dialogue:') else 'Dialogue: 0,0:00:00.00,0:00:09.00,%s,,0,0,0,%s,%s\n' % (style, effect, line))).encode('utf-8-sig')
def draw(video, *a, t=1, **k):
    s = dll.open(script(*a, **k), w=video[0], h=video[1]); p = s.draw(t, BACK)[..., :3].astype(int); s.close(); return p
def say(ok, what):
    global bad
    bad += not ok; print(('ok  ' if ok else 'BAD ') + what)
def times(size, n): return int(size[0] * n), int(size[1] * n)
def off(a, b): return int((a != b).any(-1).sum())

WORD = r'{\pos(192,108)%s}Word'
LOOKS = [('a border and a shadow', r'\bord5\shad4'), (r'\mbord', r'\bord3\mbord(4,&HFFFFFF&,3,&H20C0F0&)\mbsoft(0,2)'), (r'\blur', r'\bord3\blur4'), (r'\xblur', r'\xblur6'), (r'\frx and \fry', r'\bord3\frx40\fry50'), (r'\z', r'\fry30\z40'),
         (r'\frz, \fax and \fsp', r'\frz30\fax0.3\fsp5'), ('a drawing', r'\frx50\bord4\p1'), ('a card', r'\3d\fry40\bord3\blur2'), (r'\bloom and \rays', r'\bloom(20,1)\rays(1.2,2.5,2)'), ('a tag of its own', r'\frz20\~my~a()')]
def text(tags): return (WORD % tags).replace('Word', 'm 0 0 l 160 0 160 90 0 90') if r'\p1' in tags else WORD % tags

# where the script's own size is named, a script with ScaledBorderAndShadow: yes has it all already but the blur, which it has to write in pixels of the video, and the lean
def blurs(tags, k): return re.sub(r'(\\[xy]?blur|\\fs[vh]p)([\d.]+)', lambda m: '%s%g' % (m[1], float(m[2]) * k), tags)
for name, tags in LOOKS:
    n = [off(draw(times(P, k), text(tags), layout=P), draw(times(P, k), text(blurs(tags, k)))) for k in (1, 1.5, 2, 3)]; leans = re.search(r'^(?!.*\\3d).*\\fr[xy]', tags)
    say((not n[0] and min(n[1:]) > 50) if leans else not any(n), 'the size of PlayRes, %s: %s pixels other than without the keys, at 1, 1.5, 2 and 3 times the size%s' % (name, n, ': it leans less' if leans else ''))
n = off(draw(times(P, 2), text(r'\frz30'), layout=P, style='Box'), draw(times(P, 2), text(r'\frz30'), style='Box')); say(not n, 'the size of PlayRes, a box behind the text: %d' % n)

# \rnd moves the points by 1/8 of a pixel of the video, or of the size that is named: as rough on every video then, and without the keys half as rough at twice the size
def rough(k, tags, **a): return float(np.abs(draw(times(P, k), text(tags), **a) - draw(times(P, k), text(''), **a)).mean())
for tags in (r'\rnd16', r'\rndx16', r'\rndy16'):
    one = rough(1, tags); r = [rough(k, tags, **a) / one for k, a in ((2, {}), (2, {'layout': P}), (3, {'layout': P}))]
    say(.4 < r[0] < .6 and max(abs(q - 1) for q in r[1:]) < .05, '%s: %.2f times as rough at twice the size without the keys, %.2f and %.2f times at twice and three times with them' % (tags, *r))

# on the video it names, a script without ScaledBorderAndShadow is as without the keys, its perspective too
for name, tags in LOOKS:
    v = times(P, 2); n = off(draw(v, text(tags), layout=v, bas='no'), draw(v, text(tags), bas='no')); say(not n, 'the video it names, ScaledBorderAndShadow: no, %s: %d' % (name, n))
# ... and on others as a script in which the same lengths are written in script pixels
for k in (1, 2, 3):
    v = times(P, k); L = times(P, 2)
    n = off(draw(v, text(r'\bord8\shad6'), layout=L, bas='no'), draw(v, text(r'\bord4\shad3'))); say(not n, 'twice PlayRes, no, a border and a shadow of 8 and 6 against 4 and 3 script pixels, %d times: %d' % (k, n))
    n = off(draw(v, text(r'\bord4\mbord(6,&HFFFFFF&,4,&H20C0F0&)\mbsoft(2,1)'), layout=L, bas='no'), draw(v, text(r'\bord2\mbord(3,&HFFFFFF&,2,&H20C0F0&)\mbsoft(1,.5)'))); say(not n, 'twice PlayRes, no, added borders of twice the width, %d times: %d' % (k, n))
    n = [off(draw(v, text(r'\bord4' + s), layout=L, bas='yes'), draw(v, text(r'\bord4\blur%d' % (3 * k)))) for s in (r'\blur6', r'\xblur6\yblur6')]; say(not any(n), r'twice PlayRes, yes, \blur6 against 3 script pixels, %d times: %s' % (k, n))
    a = draw(v, r'{\pos(192,108)\frx50\fry20\bord4}Word', layout=L); b = draw(v, r'{\pos(384,216)\frx50\fry20\bord8}Word', play=L, layout=L, fs=140); say(not off(a, b), 'twice PlayRes, perspective against a script written at that size, %d times: %d' % (k, off(a, b)))
    a = draw(v, r'{\pos(192,108)\frx50\bord4\p1}m 0 0 l 160 0 160 90 0 90', layout=L); b = draw(v, r'{\pos(384,216)\frx50\bord8\p1}m 0 0 l 320 0 320 180 0 180', play=L, layout=L); say(not off(a, b), '... of a drawing: %d' % off(a, b))
a, b = (draw(P, r'{\pos(192,108)\frx50\p%d}m 0 0 l %d 0 %d %d 0 %d' % (p, 160 * m, 160 * m, 90 * m, 90 * m), layout=times(P, 2)) for p, m in ((1, 1), (3, 4))); say(not off(a, b), r'\p1 and \p3 are seen from the same place: %d' % off(a, b))

# Without the keys a blur is so many pixels of the video, whatever ScaledBorderAndShadow says, as in Masaiki's VSFilterMod, xy-VSFilter and libass. The
# spread of the edge of a box is the standard deviation of the blur, less what the filter cuts off at its ends; the letters are as with the other value
def spread(p, k): e = np.abs(np.diff(p[108 * k, :192 * k, 0].astype(float))); x = np.arange(len(e)); m = (e * x).sum() / e.sum(); return float(np.sqrt((e * (x - m) ** 2).sum() / e.sum()))
for tag, s in ((r'\blur4', 4), (r'\xblur4', 4), (r'\blur1.5', 1.5)):
    line = r'{\pos(192,108)%s\p1}m 0 0 l 200 0 200 120 0 120' % tag; w = {(b, k): spread(draw(times(P, k), line, bas=b), k) for b in ('yes', 'no') for k in (1, 2, 3)}
    say(max(w.values()) - min(w.values()) < .05 and .7 * s < w['yes', 1] <= 1.05 * s, r'%s without the keys: an edge of %s pixels at 1, 2 and 3 times the size, ScaledBorderAndShadow yes and no' % (tag, ' '.join('%.2f' % x for x in w.values())))
    m = [spread(draw(times(P, k), line, layout=P), k) / k for k in (1, 2, 3)]; say(max(m) - min(m) < .12 * s, '... with the size of PlayRes named: %s times the size' % ' '.join('%.2f' % x for x in m))
for name, tags in ((r'\blur', r'\blur4'), (r'\xblur and \yblur', r'\xblur6\yblur3'), (r'\t(\blur)', r'\blur1\t(0,2000,\blur9)'), ('a card', r'\3d\fry40\blur3')):
    n = [off(draw(times(P, k), text(tags), bas='yes'), draw(times(P, k), text(tags), bas='no')) for k in (1, 2, 3)]; say(not any(n), 'without the keys, %s: %s pixels between ScaledBorderAndShadow yes and no' % (name, n))

# Without the keys the eye of \frx and \fry is 312.5 pixels of the video in front of \org, as in Masaiki's VSFilterMod (a1a0cec5), xy-VSFilter and libass: the
# near and the far edge of a plate, worked out here, in pixels of the video. \z alone puts a line equally far back on every video
def widths(p): ink = (p.astype(int).sum(-1) > 380).sum(1); rows = np.nonzero(ink)[0]; return ink[rows[1]], ink[rows[-2]], len(rows)
for tag, turned in ((r'\frx', 60), (r'\frx', 30), (r'\frx', -45)):
    line = r'{\an5\pos(192,108)%s%d\p1}m 0 0 l 120 0 120 80 0 80' % (tag, turned); worst = 0; got = []
    for k, l, eye in ((1, None, 312.5), (2, None, 312.5), (3, None, 312.5), (2, P, 625), (3, P, 937.5), (2, times(P, 3), 312.5 * 2 / 3), (3, times(P, 3), 312.5)):
        up, down, high = widths(draw(times(P, k), line, layout=l)); a = np.radians(turned); y = 40 * k * np.cos(a); z = 40 * k * np.sin(a); w = [120 * k * eye / (eye + z), 120 * k * eye / (eye - z)]; h = y * eye / (eye + z) + y * eye / (eye - z)
        slope = abs(w[1] - w[0]) / h * 1.5; worst = max(worst, abs(up - w[0]) - slope, abs(down - w[1]) - slope, abs(high - h)); got.append('%d/%d' % (up, down))
    say(worst < 1.6, r'a plate at %s%d, its far and near edge without the keys at 1, 2 and 3 times the size, with PlayRes named at 2 and 3, and with 3 times PlayRes: %s, %.1f pixels from what they should be' % (tag, turned, ' '.join(got), worst))
for tag in (r'\z120', r'\z-60'):
    n = [widths(draw(times(P, k), r'{\an5\pos(192,108)%s\p1}m 0 0 l 120 0 120 80 0 80' % tag, layout=l))[0] / k for k in (1, 2, 3) for l in (None, P)]; say(max(n) - min(n) <= 1, r'%s on a plate, on every video as wide beside the script: %s' % (tag, ' '.join('%.1f' % x for x in n)))
n = [off(draw(times(P, k), text(r'\3d\frx40\z50')), draw(times(P, k), text(r'\3d\frx40\z50'), layout=P)) for k in (1, 2, 3)]; say(not any(n), 'a card is seen by its camera, with the keys and without: %s' % n)
n = [off(draw(times(P, k), text(r'\frx40\fry20'), style='Box'), draw(times(P, k), text(r'\frx40\fry20'), layout=times(P, k), style='Box')) for k in (1, 2, 3)]; say(not any(n), 'a turned box behind the text, without the keys and with the size of the video: %s' % n)

# the same script on a small and a large video looks the same
def shrink(p, k): h, w = p.shape[0] // k, p.shape[1] // k; return p.reshape(h, k, w, k, 3).mean((1, 3))
for name, tags in LOOKS[:8]:
    d = [[np.abs(shrink(draw(times(P, k), text(tags), layout=l, bas='no'), k) - draw(P, text(tags), layout=l, bas='no')).mean() for k in (2, 3)] for l in (P, None)]
    say(max(d[0]) < 1.2 and (name[:2] in (r'\f', r'\z') or min(d[1]) > 2 * max(d[0])), 'ScaledBorderAndShadow: no, %s: %.2f and %.2f levels from the small video on one of 2 and 3 times its size; without the keys %.2f and %.2f' % (name, *d[0], *d[1]))

# a video stored narrower than it is shown (three pixels for four): the wide picture, squeezed
def squeeze(p): c = p.reshape(p.shape[0], -1, 4, 3).astype(float); return np.stack([(c[:, :, 0] * 3 + c[:, :, 1]) / 4, (c[:, :, 1] + c[:, :, 2]) / 2, (c[:, :, 2] + c[:, :, 3] * 3) / 4], 2).reshape(p.shape[0], -1, 3)
S = [('letters', WORD % '', 'Bare'), (r'\fsp', WORD % r'\fsp12', 'Bare'), (r'\fscx', WORD % r'\fscx60\fscy120', 'Bare'), (r'\frz', WORD % r'\frz40', 'Bare'), (r'\frx and \fry', WORD % r'\frx40\fry50\frz20', 'Bare'),
     (r'\org', WORD % r'\frz60\org(150,60)', 'Bare'), ('a border', WORD % r'\bord6\blur2', 'Bare'), ('a drawing', text(r'\p1'), 'Bare'), ('a turned drawing', text(r'\p1\frz35'), 'Bare'), ('a box behind', WORD % r'\frz20', 'Box')]
for name, line, style in S:
    wide = squeeze(draw((768, 432), line, layout=(768, 432), style=style)); d = [np.abs(draw((576, 432), line, layout=l, style=style) - wide).mean() for l in ((768, 432), None)]
    say(d[0] < 1.5 and (name == 'a drawing' or d[1] > 2 * d[0]), 'a video stored narrower than shown, %s: %.2f levels from the wide picture, squeezed; without the keys %.2f' % (name, *d))

# \fsvp, \fshp and \jitter move by pixels of the video, or of the size that is named; \be goes over the edges so many more times
def corner(p): ink = (p != BACK).any(-1); return np.array((np.nonzero(ink.any(0))[0][0], np.nonzero(ink.any(1))[0][0]))
BLOCK = r'{\an7\pos(150,100)%s\p1}m 0 0 l 60 0 60 60 0 60'
for name, tags, way in ((r'\fsvp12', r'\fsvp12', (0, -12)), (r'\fsvp-7', r'\fsvp-7', (0, 7)), (r'\fshp12', r'\fshp12', (-12, 0)), (r'\t(\fsvp20) at half', r'\t(0,2000,\fsvp20)', (0, -10))):
    for l, unit in ((None, lambda k: 1), (P, lambda k: k), (times(P, 2), lambda k: k / 2)):
        got = [tuple(int(x) for x in corner(draw(times(P, k), BLOCK % tags, layout=l)) - corner(draw(times(P, k), BLOCK % '', layout=l))) for k in (1, 2, 3)]
        want = [tuple(w * unit(k) for w in way) for k in (1, 2, 3)]; say(max(abs(a - b) for g, w in zip(got, want) for a, b in zip(g, w)) <= .5, '%s, LayoutRes %s, on a video of 1, 2 and 3 times the size: %s' % (name, l, got))
def shaken(k, l, tags, t): return corner(draw(times(P, k), BLOCK % tags, layout=l, t=t)) - corner(draw(times(P, k), BLOCK % '', layout=l))
for tags in (r'\jitter(16,16,16,16,40,7)', r'\jitter(10.5,3.25,0,14.75,40.5,3)'):
    T = (.1, .3, .5, .9, 1.3); one = [shaken(1, None, tags, t) for t in T]
    for l, unit in ((None, lambda k: 1), (P, lambda k: k)):
        m = max(np.abs(shaken(k, l, tags, t) - o * unit(k)).max() for k in (2, 3) for t, o in zip(T, one)); say(m <= unit(3) / 2 + .5 and np.ptp(one) > 6, '%s, LayoutRes %s: at most %.1f pixels from the place it has on a small video' % (tags, l, m))
for tags in ('\\be2', '\\be3', '\\be1.5'):
    n = float(tags[3:]); line = BLOCK % (r'\bord4' + tags); say(not off(draw(times(P, 2), line, bas='no'), draw(times(P, 2), line, layout=times(P, 2), bas='no')), '%s on the video that is named is as without the keys' % tags)
    m = draw(times(P, 3), line, layout=P)[108 * 3, :150 * 3, 0]; w = draw(times(P, 3), BLOCK % (r'\bord4\be%g' % (n * 3)))[108 * 3, :150 * 3, 0]; rim = lambda q: int(np.ptp(np.nonzero(np.diff(q))[0]) + 1)
    say(abs(m - w).max() <= 40 and rim(m) >= rim(w), '%s on a video three times as large as LayoutRes is \\be%g there, with more room: a soft edge of %d pixels, without the keys %d' % (tags, n * 3, rim(m), rim(w)))

# lines that scroll: as far on every video
def place(p, axis): q = np.nonzero((p != BACK).any(-1).any(1 - axis))[0]; return (q[0], q[-1] + 1) if len(q) else None
BOX = r'{\p1}m 0 0 l 40 0 40 40 0 40'
for effect, axis, t in (('Banner;1', 1, .15), ('Banner;0', 1, .2), ('Banner;7;1', 1, 1.2), ('Scroll up;0;216;1', 0, .1), ('Scroll down;0;216;5', 0, .6)):
    r = [[place(draw(times(P, k), BOX, layout=l, effect=effect, t=t), axis) for k in (1, 2, 3)] for l in (times(P, 2), None)]; m = [max(abs(b / k - a) for k in (2, 3) for a, b in zip(q[0], q[k - 1])) if all(q) else 999 for q in r]
    say(m[0] <= 1, '%s: at most %.1f pixels elsewhere on a video of 2 or 3 times the size; without the keys %.1f' % (effect, *m))

# a width that is remembered is the one that was measured, also where it falls on the edge between two eighths of a pixel
n = [off(*(draw(P, r'{\pos(228.8,69.9)\fs%d}up\Ndown' % f, layout=(1440, 1080)) for i in range(2))) for f in range(30, 90, 3)]; say(not any(n), 'words drawn for the first time and again, in %d sizes: %d differ' % (len(n), sum(map(bool, n))))

# headers that say nothing of use are as none, and the script is read
line = text(r'\bord5\blur3\frx30'); none = {b: draw(times(P, 2), line, bas=b) for b in ('yes', 'no')}; X, Y = 'LayoutResX: %s\n', 'LayoutResY: %s\n'
for name, keys in (('only the width', X % 384), ('only the height', Y % 216), ('a 0', X % 0 + Y % 216), ('below 0', X % -384 + Y % -216), ('no number', X % 'wide' + Y % 216), ('nothing', X % '' + Y % ''), ('a shape no picture has', X % 1 + Y % 2000000000), ('numbers too large', X % 99999999999 + Y % 5)):
    n = [off(draw(times(P, 2), line, bas=b, keys=keys), none[b]) for b in none]; say(not any(n), '%s: %s pixels other than without the keys' % (name, n))
full = draw(times(P, 3), line, layout=P, bas='no')
for name, keys in (('the height first', Y % 216 + X % 384), ('in small letters', (X % 384 + Y % 216).lower()), ('without spaces', 'LayoutResX:384\nLayoutResY:216\n'), ('given twice, the last counts', X % 50 + Y % 50 + X % 384 + Y % 216)):
    n = off(draw(times(P, 3), line, bas='no', keys=keys), full); say(not n, '%s: %d pixels other' % (name, n))
for size in ((1, 1), (2, 1), (20000, 12000), (2147483647, 2147483647)): draw(P, line, layout=size, bas='no'); draw(P, BOX, layout=size, effect='Banner;1', t=8); draw(P, BOX, layout=size, effect='Scroll up;0;200;0', t=8)
say(True, 'very small and very large sizes are drawn without a fault')
# the lines of a Matroska track come after the header
s = dll.stream(script('Dialogue: 9\n', layout=P, bas='no').replace(b'Dialogue: 9\n', b''), w=P[0] * 3, h=P[1] * 3); s.push(('0,0,Bare,,0,0,0,,' + line).encode(), 0, 9); n = off(s.draw(1, BACK)[..., :3].astype(int), full); s.close(); say(not n, 'in a Matroska track: %d pixels other' % n)
print('BAD: %d' % bad if bad else 'all ok')
