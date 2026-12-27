r"""t_large_letters.py: letters larger than Windows makes them. Its fonts are refused, or come back folded, above a size that depends
on the font. The letters of the fonts made here are boxes, so every pixel is worked out, at sizes below that edge and far above it."""
import numpy as np, font
from csri import Dll
from head import head, T
d = Dll(); bad = 0; W, H = 480, 360
def say(name, ok, more=''):
    global bad; bad += not ok; print('%s %s%s' % ('ok ' if ok else 'BAD', name, '' if ok else ': ' + str(more)), flush=True)
def draw(line, k=1, w=W, h=H, t=1.0):
    s = d.open((head(w, h, T('on layer over', 'out = rgba(1, 0.3, 0.2, body(x - 4, y))')) + 'Dialogue: 0,0:00:00.00,0:00:05.00,Bare,,0,0,0,,%s\n' % line).encode('utf-8-sig'), None, w * k, h * k)
    a = s.draw(t, (0, 0, 0))[..., :3].astype(int); s.close(); return a
def same(name, a, b, most=1):
    e = np.abs(a - b).max(-1); say(name, e.max() <= most and b.any() and (b == 0).any(), 'up to %d levels apart, in %d pixels' % (e.max(), (e > most).sum()))
G = [dict(code=None, boxes=[(100, 0, 400, 700)], adv=500), dict(code=0x49, boxes=[(100, 0, 300, 700)], adv=400), dict(code=0x41, boxes=[(50, 0, 250, 700), (250, 0, 500, 150)], adv=600),
     dict(code=0x5341, boxes=[(450, -50, 550, 850), (100, 400, 450, 450), (550, 400, 900, 450)], adv=1000)]
WIDE = dict(code=0x2e3b, boxes=[(0, 300, 3000, 400)], adv=3000)   # three letters wide, as the longest dash
def paint(text, fs, x, y, glyphs, k=1, sx=1, sy=1, spacing=0, under=0):
    """the picture of a line whose top left is at x, y: an \\fs of 1200 is 1000 pixels a letter"""
    at = {g['code']: g for g in glyphs}; em = fs / 1.2; a = np.zeros((H * k, W * k, 3)); pen = 0; base = y + .75 * fs * 1.0 * sy * 1.0
    for c in map(ord, text):
        for l, b, r, t in at[c]['boxes']: fill(a, [x + (pen + l * em / 1000) * sx, base - t * em / 1000 * sy, x + (pen + r * em / 1000) * sx, base - b * em / 1000 * sy], k)
        pen += at[c]['adv'] * em / 1000 + spacing
    return np.rint(np.minimum(a, 1) * 255).astype(int)
def fill(a, q, k):
    """a box with edges anywhere, each pixel as far as it is covered"""
    cover = lambda n, p, r: np.clip(np.minimum(np.arange(n) + 1, r) - np.maximum(np.arange(n), p), 0, 1)
    l, t, r, b = (v * k for v in q); a += (cover(a.shape[0], t, b)[:, None] * cover(a.shape[1], l, r)[None])[..., None]
SIZES = (120, 192, 240, 288, 336, 480, 504, 528, 600, 720, 960, 1200, 1920, 2400, 4800, 9600, 15360)
for kind in ('ttf', 'otf'):
    for wide in (0, 1):
        name = 'Vsfm Large %s%d' % (kind, wide); glyphs = G + [WIDE] * wide; at = {g['code']: g for g in glyphs}; assert font.load(font.make(name, glyphs, kind == 'otf')), 'Windows does not take the font'
        L = r'{\an7\pos(%%d,%%d)\fn%s\b0\fs%%d%%s}%%s' % name; about = '.%s%s: ' % (kind, ', one letter three times as wide' * wide)
        for fs in SIZES:
            em = fs / 1.2; y = round(180 - .75 * fs + .15 * em * 2)
            for text, n in (('IA', 0), ('十I', 1), ('AAAAAAI', 6)) + ((('I⸻I', 1), ('I⸻I', 2)) if wide else ()):
                pen = sum(at[ord(c)]['adv'] for c in text[:n]) + at[ord(text[n])]['boxes'][0][0]; x = round(200 - pen * em / 1000)   # so that the edge of the n-th letter is on the picture
                a = draw(L % (x, y, fs, '', text)); label = about + '\\fs%d %s, letter %d' % (fs, ''.join('\\u%x' % ord(c) if ord(c) > 126 else c for c in text), n + 1)
                wide_, high = (sum(at[ord(c)]['adv'] for c in text) * em / 1000, max(b[3] for c in text for b in at[ord(c)]['boxes']) * em / 1000)
                if wide_ * high > 1.3 * 2 ** 28: say(label + ': too many pixels for one word', not a.any()); continue
                same(label, a, paint(text, fs, x, y, glyphs), 33 if '⸻' in text else 2)   # (an edge lies on an eighth of a pixel, and the wide letter's end may round to the next)
        for fs in (240, 480, 960):
            same(about + '\\fs%d on a video twice as large' % fs, draw(L % (100, 200 - fs // 2, fs, '', 'IA'), k=2), paint('IA', fs, 100, 200 - fs // 2, glyphs, k=2), 2)
            same(about + '\\fs%d with \\fsp' % fs, draw(L % (20, 200 - fs // 2, fs, r'\fsp-%d' % (fs // 4), 'IIA')), paint('IIA', fs, 20, 200 - fs // 2, glyphs, spacing=-(fs // 4)), 2)
            same(about + '\\fs%d with \\fscx50\\fscy25' % fs, draw(L % (20, 150 - fs // 8, fs, r'\fscx50\fscy25', 'AI')), paint('AI', fs, 20, 150 - fs // 8, glyphs, sx=.5, sy=.25), 3)
    # ---- the same letters, small ones stretched: every other tag draws both alike
    name = 'Vsfm Large %s1' % kind; big = r'{\an5\pos(240,180)\fn%s\b0\fs%d%%s}A十I' % (name, 960); small = r'{\an5\pos(240,180)\fn%s\b0\fs96%%s}A十I' % name; Z = r'\fscx%d\fscy%d'
    for tags in ('', r'\bord8\3c&H2040FF&', r'\bord3\shad9\4c&H00FF00&\blur3', r'\frz30', r'\frx40\fry-30', r'\fry180', r'\3d\frx20\fry-15', r'\3d\pos(240,180,400)', r'\fax.4', r'\distort(1,.2,.9,1,0,.8)', r'\1vc(&HFF0000&,&H00FF00&,&H0000FF&,&HFFFFFF&)',
                 r'\bloom(8,1)', r'\rays(30,1)', r'\glass(20,.6,8,4,48)', r'\k0\kf200', r'\embolden(-14,10)', r'\~my~a()', r'\vert1', r'\vert2\frz270', r'\fsp12', r'\t(\fscx30)', r'\stagger(pop,0,400,80,30)'):
        for fscx in (100, 30):
            a, b = draw(big % (Z % (fscx, fscx) + tags)), draw(small % (Z % (fscx * 10, fscx * 10) + tags.replace(r'\fsp12', r'\fsp1.2').replace(r'\fscx30', r'\fscx300'))); e = np.abs(a - b).max(-1)
            say('.%s: \\fs960%s as \\fs96 enlarged: %s' % (kind, ' at %d %%' % fscx, tags), b.any() and (e > 24).mean() < .004 and e.mean() < .6, '%.2f %% of the pixels differ, %.2f on average' % (100 * (e > 24).mean(), e.mean()))
    # ---- lines under and through the letters
    for tag in (r'\u1', r'\s1', r'\vert2\u1', r'\vert2\s1'):
        a, b = (draw(r'{\an5\pos(240,180)\fn%s\b0\fs%d\fscx%d\fscy%d%s\org(240,180)\frz%d}I十' % (name, f, z, z, tag, -90 if 'vert' in tag else 0)) for f, z in ((960, 25), (240, 100))); e = np.abs(a - b).max(-1)
        say('.%s: %s at \\fs960' % (kind, tag), b.any() and (e > 40).mean() < .004, '%.2f %% of the pixels differ' % (100 * (e > 40).mean()))
# ---- growing past the edge: no jump (the places across are eighths of a pixel)
for kind in ('ttf', 'otf'):
    L = r'{\an5\pos(240,180)\fnVsfm Large %s1\b0\fs%%d}I' % kind; w = [draw(L % fs)[180, :, 0].sum() / 255 for fs in range(196, 212)] + [draw(L % fs)[180, :, 0].sum() / 255 for fs in range(505, 520)]; want = [fs / 1.2 * .2 for fs in [*range(196, 212), *range(505, 520)]]
    say('.%s: the strokes grow evenly with \\fs' % kind, max(abs(a - b) for a, b in zip(w, want)) < .13, max(abs(a - b) for a, b in zip(w, want)))
# ---- sizes that make no sense
for fs in ('16384', '20000', '99999', '1000000', '30000000', '2147483647', '1e30', '-960', '0', '.5'):
    for text in ('IA', '⸻' * 40, 'I' * 9000): draw(r'{\an7\pos(0,0)\fnVsfm Large otf1\b0\fs%s}%s' % (fs, text)); draw(r'{\an7\pos(0,0)\fnVsfm Large ttf1\b0\fsp5\bord9\fs%s}%s' % (fs, text[:300]))
say('sizes that make no sense stop nothing', True)
print('FAULTS' if bad else 'fine', bad)
