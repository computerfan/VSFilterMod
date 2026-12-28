r"""t_old_tags.py: the tags of VSFilterMod r5.3.1 and older by their numbers. Fractions in \fs, \k and \clip; whole turns; a colour with an
opacity, in every level there is; a gradient of one colour; images: where they lie on blurred letters, see-through inside a border, in a \t,
repeated between two pixels; the units and the random numbers of \rnd, the units of \z; and the frame a line starts on, for times that a float cannot hold."""
import os, re, struct, tempfile, zlib
import numpy as np
from csri import Dll

dll = Dll(); bad = 0; W, H = 320, 180
def draw(lines, k=1, t=1, back=(0, 0, 0), size=None, play=(W, H), keys=''):
    if isinstance(lines, str): lines = [lines]
    s = ('[Script Info]\nScriptType: v4.00+\nPlayResX: %d\nPlayResY: %d\nScaledBorderAndShadow: yes\nWrapStyle: 2\n%s\n[V4+ Styles]\nFormat: Name, Fontname, Fontsize, PrimaryColour, SecondaryColour, OutlineColour, '
         'BackColour, Bold, Italic, Underline, StrikeOut, ScaleX, ScaleY, Spacing, Angle, BorderStyle, Outline, Shadow, Alignment, MarginL, MarginR, MarginV, Encoding\nStyle: A,Arial,60,&H00FFFFFF,&H000000FF,'
         '&H000000FF,&H00000000,0,0,0,0,100,100,0,0,1,0,0,7,0,0,0,1\n\n[Events]\nFormat: Layer, Start, End, Style, Name, MarginL, MarginR, MarginV, Effect, Text\n' % (*play, keys)
         + ''.join('Dialogue: %d,0:00:00.00,0:00:09.00,A,,0,0,0,,%s\n' % (i, l) for i, l in enumerate(lines))).encode('utf-8-sig')
    w, h = size or (int(play[0] * k), int(play[1] * k)); s = dll.open(s, w=w, h=h); a = s.draw(t, back)[..., :3].astype(int); s.close(); return a
def say(ok, what):
    global bad
    bad += not ok; print(('ok  ' if ok else 'BAD ') + what)
def off(a, b): return int((a != b).any(-1).sum())
def box(w, h): return 'm 0 0 l %d 0 %d %d 0 %d' % (w, w, h, h)
def span(m): v = np.nonzero(m)[0]; return (int(v[0]), int(v[-1]) + 1) if len(v) else None
def around(a): m = a.any(-1); return span(m.any(0)), span(m.any(1))
ALL = box(W, H)

# a clip's edge is cut to a whole pixel of the video, after it is scaled
for k in (1, 1.5, 2, 3, 4):
    edge = lambda v: int(np.floor(v * k + 1e-6)); want = ((edge(20.5), edge(100.75)), (edge(10.25), edge(90.5)))
    got = around(draw(r'{\pos(0,0)\p1\clip(20.5,10.25,100.75,90.5)}' + ALL, k)); inv = draw(r'{\pos(0,0)\p1\iclip(20.5,10.25,100.75,90.5)}' + ALL, k); hole = around(255 - inv)
    say(got == want == hole, r'\clip and \iclip with fractions at %g times the size: %s and %s of %s' % (k, got, hole, want))
got = [around(draw(r'{\pos(0,0)\p1\clip(0,0,100,100)\t(0,2000,\clip(0.5,0,101.5,100))}' + ALL, 4, t))[0] for t in (0, .5, 1, 2)]
say(got == [(0, 400), (0, 401), (1, 403), (2, 406)], r'\clip with fractions in a \t: columns %s' % got)

# the size of letters
for size, same in (('30.5', 122), ('30.25', 121), ('+5', 360), ('-2.5', 180)):
    n = off(draw(r'{\pos(10,20)\fs%s}Size' % size, 4), draw(r'{\pos(40,80)\fs%d}Size' % same, play=(4 * W, 4 * H))); say(not n, r'\fs%s is \fs%d of a script four times as large: %d pixels' % (size, same, n))

# syllables: hundredths of a second and their parts, summed up without loss
for each, n in (('12.5', 10), ('0.4', 50), ('33.3', 6)):
    text = r'{\pos(10,60)\fs30\2c&H0000FF&\k%s}' % each + (r'{\k%s}' % each).join('i' * n) + r'{\k999}I'; start = float(each) * n / 100
    red = [int(((a[..., 2] > 150) & (a[..., 0] < 60)).sum()) for a in (draw(text, t=start + d) for d in (-.0015, .0015))]
    say(red[0] > 5 and not red[1], r'%d times \k%s: the next syllable starts at %.4g s (%d pixels to come before, %d after)' % (n, each, start, *red))
# a syllable without a length changes at its own time, not with the one before
def sung(text, x0, x1): # when the columns x0 to x1 have changed colour, to a tenth of a second
    for i in range(30):
        a = draw(r'{\pos(0,60)\2c&H0000FF&%s' % text, t=i / 10 + .05)[:, x0:x1]
        if not ((a[..., 2] > 150) & (a[..., 0] < 60)).any(): return i / 10
bars = 'm 0 0 l 20 0 20 60 0 60 m 30 0 l 30 0'
for name, tags, want in ((r'\k0', (r'\k100', r'\k0', r'\k100'), (0, 1, 1)), (r'\k0 and \k50', (r'\k100', r'\k0\k50', r'\k100'), (0, 1, 1.5)), (r'\ko0', (r'\ko100', r'\ko0', r'\ko100'), (0, 1, 1)), (r'\kt behind a word', ('', r'\kt80', r'\k100'), (0, .8, .8)), (r'\k0 first', (r'\k0', r'\k50', r'\k100'), (0, 0, .5))):
    text = r'\p1' + tags[0] + '}' + bars + ''.join('{%s}%s' % (q, bars) for q in tags[1:]); got = tuple(sung(text, x, x + 20) for x in (0, 30, 60)); say(got == want, '%s: three bars change at %s s (expected %s)' % (name, got, want))

# a whole turn is no turn, however far away the point it goes round
for tag in 'frx', 'fry', 'frz':
    for deg in (360, -360, 3600, 36000):
        n = off(draw(r'{\pos(150,90)\org(900,700)\%s%d\p1}' % (tag, deg) + box(60, 40)), draw(r'{\pos(150,90)\org(900,700)\%s0\p1}' % tag + box(60, 40))); 
        if n or deg == 36000: say(not n, r'\%s%d: %d pixels other than \%s0' % (tag, deg, n, tag))
n = [off(draw(r'{\pos(160,90)\frz%d\p1}' % d + box(60, 40)), draw(r'{\pos(160,90)\p1}m 0 0 l %s' % ' '.join('%d %d' % (round(x * c + y * s), round(y * c - x * s)) for x, y in ((60, 0), (60, 40), (0, 40))))) for d, c, s in ((90, 0, 1), (180, -1, 0), (270, 0, -1))]
say(not any(n), r'a box at \frz90, 180 and 270 has sharp edges: %s pixels other than the box drawn so' % n)

# \rnd: 1 is 1/8 of a pixel of the video, or of one of LayoutRes where the script names it; on cards and at every \p too
def reach(tag, k=1, n=1, seeds=60, keys='', first=r'\an7'): # how far the left edge of a box goes to either side, over many seeds, in pixels of the video
    path = 'm 0 0 l %s' % ' '.join('%d %d' % (x << n - 1, y << n - 1) for x, y in ((100, 0), (100, 6), (0, 6))); go = []
    for i in range(1, seeds):
        a = draw(r'{%s\pos(100,90)\rnds%x%s\p%d}' % (first, i, tag, n) + path, k, keys=keys); go.append(a.any(-1).any(0).argmax() - 100 * k)
    return min(go), max(go)
near = lambda got, want: all(abs(g - w) <= 1 for g, w in zip(got, want))
for name, want, more in ((r'\rndx16', (-2, 2), {}), (r'\rndx20 on a video three times as large', (-3, 2), dict(k=3, seeds=30)), (r'\rndx20 with LayoutRes, on a video three times as large', (-8, 7), dict(k=3, seeds=30, keys='LayoutResX: %d\nLayoutResY: %d\n' % (W, H))),
                         (r'\rndx20 at \p4', (-3, 2), dict(n=4)), (r'\rndx20 on a card', (-3, 2), dict(first=r'\an7\3d')), (r'\rndx80, all to the right', (4, 10), {})):
    got = reach(name.split(',')[0].split(' ')[0], **more); say(near(got, want), '%s: a box begins %d to %d pixels aside (expected %d to %d)' % (name, *got, *want))
word = r'{\an7\pos(40,60)\rnds7f'; ref = draw(word + r'\rnd12}Word')
for name, same in ((r'\rndx12\rndy12\rndz12', True), (r'\rnd12.1', True), (r'\rnd12.2', False), (r'\rnds80\rnd12', False), (r'\rnd3\t(0,1000,\rnd12)', True)):
    n = off(draw(word + name + '}Word'), ref); say((n == 0) == same, r'%s beside \rnd12: %d pixels other' % (name, n))
# the points themselves: the numbers of rand(), for four points at a time, the last of the four first
def rand(seed):
    while 1: seed = (seed * 214013 + 2531011) & 0xffffffff; yield seed >> 16 & 0x7fff
for seed in (0, 1, 0x7f, 0x1234):
    r = rand(seed); way = 200 * 8 * 100; go = [(way - next(r) % (2 * way + 1)) / 6400 for _ in range(12)]; go = [go[9 - 3 * i:12 - 3 * i][:2] for i in range(4)] # \rnd200: x, y and z of each point
    pts = [(x * 16 + dx * 16, y * 16 + dy * 16) for (x, y), (dx, dy) in zip(((0, 0), (90, 0), (90, 60), (0, 60)), go)]
    a = draw(r'{\an7\pos(100,60)\ortho1\rnds%x\rnd200\p1}' % seed + box(90, 60)); b = draw(r'{\an7\pos(100,60)\p5}m %d %d l ' % tuple(map(round, pts[0])) + ' '.join('%d %d' % tuple(map(round, q)) for q in pts[1:]))
    far = int((abs(a - b).max(2) > 40).sum()); say(far == 0 and a.any(), r'\rnds%x\rnd200: the four corners of a box are where the random numbers put them (%d pixels far off)' % (seed, far))

# \z: 1 is 1.25 pixels, seen from 312.5; \pos(x,y,z) sets the same number
for z in (-125, 100, 250, 1000):
    got = span(draw(r'{\an7\pos(20,60)\z%d\p1}' % z + box(100, 40)).any(-1).any(0)); want = 100 * 312.5 / (312.5 + 1.25 * z); say(abs(got[1] - got[0] - want) <= 1, r'\z%d: 100 pixels are %d wide (expected %.1f)' % (z, got[1] - got[0], want))
for a, b in ((r'\pos(60,60,120)', r'\pos(60,60)\z120'), (r'\pos(60,60,120)\z40', r'\pos(60,60)\z40'), (r'\z40\pos(60,60,120)', r'\pos(60,60)\z120'), (r'\z40\pos(60,60)', r'\pos(60,60)\z40'), (r'\pos(60,60)\pos(90,90,120)', r'\pos(60,60)'), (r'\pos(60,60)\t(0,500,\pos(60,60,120))', r'\pos(60,60)')):
    n = off(draw(r'{\an7%s\frx30}Word' % a), draw(r'{\an7%s\frx30}Word' % b)); say(not n, r'%s is %s: %d pixels' % (a, b, n))

# a colour over the video: every opacity, each channel rounded to the nearest level, in the drawing's body and in its border
COLOUR, BACK = (0x30, 0xA0, 0xFF), [(0, 0, 0), (128, 128, 128), (255, 255, 255), (201, 37, 90)] # blue, green, red
cell = lambda i: (i % 32 * 10, i // 32 * 20)
want = lambda b: np.array([[[(c * (255 - al) + d * al + 127) // 255 for c, d in zip(COLOUR, b)] for al in range(row * 32, row * 32 + 32)] for row in range(8)])
seen = lambda a: a[10:160:20, 5::10]
LOOKS = [('a plain colour', r'\1c&H30A0FF&\1a&H%02X&', box(10, 20)), (r'\1vc of one colour', r'\1vc(&H30A0FF&,&H30A0FF&,&H30A0FF&,&H30A0FF&)\1va(&H{0}&,&H{0}&,&H{0}&,&H{0}&)', box(10, 20)),
         ('a border', r'\1a&HFF&\bord4\3c&H30A0FF&\3a&H%02X&', 'm 4 4 l 6 4 6 16 4 16')]
for name, tags, shape in LOOKS:
    lines = [r'{\pos(%d,%d)\p1' % cell(i) + (tags.format('%02X' % i) if '{0}' in tags else tags % i) + '}' + shape for i in range(256)]
    for b in BACK:
        got = seen(draw(lines, back=b)) if name != 'a border' else draw(lines, back=b)[10:160:20, 1::10]; d = abs(got - want(b)); say(not d.any(), '%s at 256 opacities over %s: %d levels off at most' % (name, b, d.max()))
for tags, plain in ((r'\1vc(&H4080C0&,&H4080C0&,&H4080C0&,&H4080C0&)', r'\1c&H4080C0&'), (r'\1vc(&H4080C0&,&H4080C0&,&H4080C0&,&H4080C0&)\1va(&H37&,&H37&,&H37&,&H37&)', r'\1c&H4080C0&\1a&H37&'), (r'\2vc(&H4080C0&,&H4080C0&,&H4080C0&,&H4080C0&)\k900', r'\2c&H4080C0&\k900'),
                    (r'\3vc(&H4080C0&,&H4080C0&,&H4080C0&,&H4080C0&)\bord5', r'\3c&H4080C0&\bord5'), (r'\4vc(&H4080C0&,&H4080C0&,&H4080C0&,&H4080C0&)\shad6', r'\4c&H4080C0&\shad6'),
                    (r'\1va(&H00&,&H00&,&H00&,&H00&)\bord4', r'\bord4'), (r'\1va(&H60&,&H60&,&H60&,&H60&)\bord4\shad5', r'\1a&H60&\bord4\shad5')):
    for more in ('', r'\fad(4000,0)', r'\blur3', r'\frz20\fscx130', r'\clip(m 20 20 l 200 30 160 150)'):
        n = off(draw(r'{\pos(30,50)%s}Gradient' % (tags + more), back=(90, 60, 40)), draw(r'{\pos(30,50)%s}Gradient' % (plain + more), back=(90, 60, 40)))
        if n or not more: say(not n, '%s against %s: %d pixels' % (tags + more, plain, n))
# between other corners: what two steps, first along and then up, come to, cut to a whole level
c = [(0x10, 0x40, 0xF0), (0xE0, 0x40, 0x20), (0x90, 0x40, 0x80), (0x05, 0x40, 0xFF)]; a = draw(r'{\pos(0,0)\p1\1vc(%s)}' % ','.join('&H%02X%02X%02X&' % q for q in c) + box(256, 128))[:128, :256]
def corners(w, h, up): # over a bitmap w wide and h high whose lowest row is up below the box
    x = np.arange(256)[None] / w; y = (np.arange(127, -1, -1)[:, None] + up) / h
    return max(np.abs(a[..., j] - np.floor((c[2][j] + (c[3][j] - c[2][j]) * x) * (1 - y) + (c[0][j] + (c[1][j] - c[0][j]) * x) * y)).max() for j in range(3))
best = min((corners(w, h, up), w, h, up) for w in range(256, 260) for h in range(128, 132) for up in range(3))
say(best[0] <= 1 and (a[..., 1] == 0x40).all(), r'\1vc of four colours: %d level from the exact ones at most (%d x %d), the channel they share is itself everywhere' % best[:3])

png = {n: os.path.join(tempfile.gettempdir(), 'vsfm_t_old_tags_%s_%d.png' % (n, os.getpid())).replace('\\', '/') for n in ('marks', 'other', 'clear', 'half', 'tile')}
def chunk(kind, data): return struct.pack('>I', len(data)) + kind + data + struct.pack('>I', zlib.crc32(kind + data))
def write(name, p):
    h, w = p.shape[:2]
    with open(png[name], 'wb') as f: f.write(b'\x89PNG\r\n\x1a\n' + chunk(b'IHDR', struct.pack('>IIBBBBB', w, h, 8, 6, 0, 0, 0)) + chunk(b'IDAT', zlib.compress(b''.join(b'\0' + r.tobytes() for r in p.astype(np.uint8)))) + chunk(b'IEND', b''))
try:
    marks = np.zeros((120, 200, 4)); marks[...] = (0, 0, 80, 255); marks[:, 50] = marks[40] = (255, 255, 0, 255); write('marks', marks)
    other = marks.copy(); other[...] = (0, 90, 0, 255); other[:, 70] = other[30] = (255, 0, 0, 255); write('other', other)
    clear = np.zeros((120, 200, 4)); clear[...] = (0, 255, 0, 0); write('clear', clear); clear[..., 3] = 128; write('half', clear)
    tile = np.zeros((8, 8, 4)); tile[...] = (0, 0, 0, 255); tile[:, 0] = (255, 255, 255, 255); tile[:, 7] = (100, 100, 100, 255); write('tile', tile)
    mark = lambda a: (span((a[..., 2] > 200).sum(0) > 60), span((a[..., 2] > 200).sum(1) > 60)); B = box(140, 100)

    # an image starts where the room of a blur starts, at its left and at its lower end, and that is as wide as the blur reaches: the half of three times \blur, whole
    low = mark(draw(r'{\pos(60,40)\p1\1img(%s)}' % png['marks'] + B))[1][0]
    for blur, room in ((0, 0), (1, 1), (2, 3), (3, 4), (4, 6), (6, 9), (8, 12)):
        got = mark(draw(r'{\pos(60,40)\p1\blur%d\1img(%s)}' % (blur, png['marks']) + B)); want = (110 - room, 111 - room), (low + room, low + room + 1)
        say(got == want, r'\1img under \blur%d: its marks at %s (expected %s)' % (blur, got, want))

    # where an image is see-through, the video is seen, not the border's colour under it
    inside = lambda tags, **k: tuple(int(v) for v in draw(r'{\pos(60,40)\p1%s}' % tags + B, back=(200, 100, 50), **k)[90, 130])
    for tags, want in ((r'\bord6\3c&H0000FF&\1img(%s)' % png['clear'], (200, 100, 50)), (r'\bord6\3c&H0000FF&\1img(%s)' % png['half'], (100, 178, 25)), (r'\bord6\3c&H0000FF&\1vc(%s)\1va(%s)' % (','.join(['&H00FF00&'] * 4), ','.join(['&HFF&'] * 4)), (200, 100, 50)),
                       (r'\bord6\3c&H0000FF&\1img(%s)' % png['marks'], (80, 0, 0))):
        got = inside(tags); say(got == want, '%s: %s inside (expected %s)' % (re.sub(r'\([^)]*_(\w+?)_\d+\.png', r'(\1.png', tags), got, want))
    a = draw(r'{\pos(60,40)\p1\bord6\3c&H0000FF&\1img(%s)}' % png['clear'] + B); say(tuple(a[90, 57]) == (0, 0, 255), 'its border is there: %s' % (tuple(int(v) for v in a[90, 57]),))

    at = lambda tags, t: draw(r'{\pos(60,40)\p1%s}' % tags + B, t=t); I = r'\1img(%s,%d,%d)'
    # a gradient on one of the two fills leaves the other one as it is
    G2 = r'\2vc(%s)' % ','.join(['&H00FF00&'] * 4); G1 = r'\1vc(%s)' % ','.join(['&H00FF00&'] * 4)
    for one, t in ((r'\1c&HFF0000&', 1), (r'\t(0,500,\1c&HFF0000&)', 1), (r'\t(0,2000,\1c&HFF0000&)', 1), (r'\t(0,500,\1a&H80&)', 1), (r'\1img(%s,3,4)' % png['marks'], 1), (r'\1vc(&HFF0000&,&H0000FF&,&HFF0000&,&H0000FF&)', 1)):
        n = [off(at(one + g, t), at(one, t)) for g in (G2, r'\2va(&H40&,&H40&,&H40&,&H40&)', r'\t(0,1000,%s)' % G2)]; two = one.replace(r'\1', r'\2') + r'\kt900\k9' # (not sung yet)
        n += [off(at(two + g, t), at(two, t)) for g in (G1, r'\1va(&H40&,&H40&,&H40&,&H40&)')]
        say(not any(n), '%s beside a gradient on the other fill: %s pixels off' % (re.sub(r'\([^)]*_(\w+?)_\d+\.png', r'(\1.png', one), n))
    n = np.abs(at(r'\t(0,500,\1c&HFF0000&)\t(500,1500,%s)' % G1, 1) - at(r'\1c&H7F7F00&', 1)).max(); say(n <= 1, r'a \t to a gradient begins at the colour that a \t before it brought: %d level off half way' % n)

    # in a \t: an image named there takes over as the \t starts; offsets go from the ones before to the ones named, or to 0
    for t, x, y in ((.5, 20, 10), (2, 10, 5), (3, 0, 0), (5, 0, 0)):
        n = off(at(I % (png['marks'], 20, 10) + r'\t(1000,3000,\1img(%s))' % png['marks'], t), at(I % (png['marks'], x, y), t)); say(not n, r'\1img without offsets in a \t at %g s: as at %d,%d, %d pixels off' % (t, x, y, n))
    for t, name, x, y in ((.5, 'marks', 20, 10), (1.5, 'other', 25, 15), (3, 'other', 40, 30)):
        n = off(at(I % (png['marks'], 20, 10) + r'\t(1000,3000,%s)' % (I % (png['other'], 40, 30)), t), at(I % (png[name], x, y), t)); say(not n, r'another image named in a \t at %g s: %s at %d,%d, %d pixels off' % (t, name, x, y, n))
    n = off(at(r'\1c&H8080FF&\t(1000,3000,\1img(%s))' % png['other'], .5), at(r'\1c&H8080FF&', .5)), off(at(r'\1c&H8080FF&\t(1000,3000,\1img(%s))' % png['other'], 2), at(r'\1img(%s)' % png['other'], 2)); say(not any(n), r'a colour before the \t, an image from its start: %d and %d pixels off' % n)
    n = off(at(I % (png['marks'], 20, 10) + r'\t(1000,3000,\1img(%s_not_there.png,0,0))' % png['marks'], 2), at(I % (png['marks'], 20, 10), 2)); say(not n, r'an image that is not there, in a \t, changes nothing: %d pixels off' % n)
    a, b = (at(r'\1img(%s,0,0)\t(1000,3000,\1img(%s,0,0))' % (png['marks'], png['marks']), t) for t in (.5, 2)); say(not off(a, b), r'a \t to where it is already: %d pixels off' % off(a, b))

    # a \t that has not begun changes nothing: not an image or a noise under a gradient, not where a \jitter stands; and once it has begun it does
    J = r'\jitter(6,6,6,6,40,%s)'; V, A = r'\1vc(&HFF&,&HFF00&,&HFF0000&,&HFFFF&)', r'\1va(&H00&,&HC0&,&H40&,&HFF&)'
    for old, new in [(o, g) for o in (r'\1img(%s)' % png['marks'], r'\1noise(20,1,3)', r'\1c&H8080FF&', V, A) for g in (V.replace('FF00&', '80FF&'), A.replace('C0', '20'))] + [(r'\1noise(20,1,3)', r'\1img(%s)' % png['marks']), (r'\2img(%s)\kt900\k9' % png['marks'], V.replace('1vc', '2vc')),
                     (r'\bord9\3noise(20,1,3)', V.replace('1vc', '3vc')), (r'\shad9\4noise(20,1,3)', A.replace('1va', '4va')), (J % 11, J % 19), (J % 11, r'\jitter(9,9,9,9,40,11)'), (J % 11, r'\jitter(6,6,6,6,900,11)'), ('', J % 11)]:
        s = r'{\pos(60,40)\p1%s\t(1000,2000,%s)}' % (old, new) + B; plain = r'{\pos(60,40)\p1%s}' % old + B
        n = [off(draw(s, t=t), draw(plain, t=t)) for t in (.02, .5, .99, 2.5)]; say(not any(n[:3]) and n[3] > 200, r'%s, %s from 1 s on: %s pixels off before, %d after' % (*(re.sub(r'\([^)]*_(\w+?)_\d+\.png', r'(\1.png', q) or 'nothing' for q in (old, new)), n[:3], n[3]))

    # an image that is moved by a part of a pixel is mixed from two of its columns; the first column of a repeat stands alone
    row = lambda x: [int(v) for v in at(r'\1img(%s,0,0)\t(0,2000,\1img(%s,%d,0))' % (png['tile'], png['tile'], 2 * x), 1)[90, 68:77, 0]] if x else [int(v) for v in at(I % (png['tile'], 0, 0), 1)[90, 68:77, 0]]
    r = row(0); say(r == [255] + [0] * 6 + [100, 255], 'a repeated image on whole pixels: %s' % r)
finally:
    for p in png.values():
        if os.path.exists(p): os.remove(p)

# a line is there with the frame it starts on: the times of frames as programs work them out
HEAD = '[Script Info]\nScriptType: v4.00+\nPlayResX: 64\nPlayResY: 36\n\n[V4+ Styles]\nFormat: Name, Fontname, Fontsize, PrimaryColour, SecondaryColour, OutlineColour, BackColour, Bold, Italic, Underline, StrikeOut, ScaleX, ScaleY, Spacing, Angle, BorderStyle, Outline, Shadow, Alignment, MarginL, MarginR, MarginV, Encoding\nStyle: A,Arial,20,&H00FFFFFF,&H0,&H0,&H0,0,0,0,0,100,100,0,0,1,0,0,7,0,0,0,1\n\n[Events]\nFormat: Layer, Start, End, Style, Name, MarginL, MarginR, MarginV, Effect, Text\n'
clock = lambda c: '%d:%02d:%02d.%02d' % (c // 360000, c // 6000 % 60, c // 100 % 60, c % 100)
cs = range(1, 21000, 7); s = dll.open((HEAD + ''.join('Dialogue: %d,%s,%s,A,,0,0,0,,{\\pos(0,0)\\p1}m 0 0 l 64 0 64 36 0 36\n' % (0, clock(c), clock(c + 3)) for c in cs)).encode('utf-8-sig'), w=64, h=36)
late = sum(s.draw(c / 100, (0, 0, 0))[18, 32, 0] == 0 for c in cs), sum(s.draw(c * .01, (0, 0, 0))[18, 32, 0] == 0 for c in cs), sum(s.draw(c / 100 - .001, (0, 0, 0))[18, 32, 0] != 0 for c in cs); s.close()
say(late == (0, 0, 0), '%d lines at the times they start: %d and %d are not there, %d are there a millisecond before' % (len(cs), *late))
print('BAD: %d' % bad if bad else 'all ok')
