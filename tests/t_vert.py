"""t_vert.py: \\vert, text from top to bottom with the font's own letters. The letters of the two fonts used here (one .ttf, one .otf,
made by font.py) are boxes, so every pixel of a line is worked out: which letters stand and which lie, in which form, where, and
how much of the line each takes. The rest is told from two pictures that have to be the same."""
import numpy as np, font
from csri import Dll
from head import head
bad = 0; W, H = 900, 240; X, Y = 40, 40; FS = 96; EM = 80; BASE = Y + 72; AXIS = 375   # \fs96 is 80 pixels a letter
def say(name, ok, more=''):
    global bad
    bad += not ok; print('%s %s%s' % ('ok ' if ok else 'BAD', name, '' if ok else ': ' + str(more)))
B = lambda *b: list(b)
GLYPHS = [dict(code=None, boxes=B((100, 0, 400, 700)), adv=500), dict(code=0x20, boxes=[], adv=300),
          dict(code=0x28, boxes=B((200, -150, 300, 800)), adv=400), dict(code=0x31, boxes=B((150, 0, 250, 700)), adv=500),
          dict(code=0x41, boxes=B((50, 0, 250, 700), (250, 0, 500, 150)), adv=600, vadv=800), dict(code=0x2014, boxes=B((-1000, 300, 2900, 350)), adv=1000),
          dict(code=0x3002, boxes=B((50, -50, 250, 150)), adv=1000, vert=9), dict(code=0x300c, boxes=B((600, 0, 700, 800)), adv=1000, vert=10),
          dict(code=0x30fc, boxes=B((100, 325, 900, 425)), adv=1000),
          dict(code=None, boxes=B((650, 625, 850, 825)), adv=1000, vadv=500), dict(code=None, boxes=B((100, 100, 900, 200)), adv=1000),
          dict(code=0x56fd, boxes=B((100, -50, 500, 750), (500, -50, 900, 250)), adv=1000), dict(code=0x5b57, boxes=B((100, -50, 300, 750), (300, 550, 900, 750)), adv=1000)]
AT = {g['code']: g for g in GLYPHS if g['code']}
FORM = {0x3002, 0x300c}              # have a form for vertical text
STAND = {0x3002, 0x300c, 0x56fd, 0x5b57}
def paint(text, mode, fsp=0):
    """the line as it must be, white boxes on black (mode 0: without the tag). Before \\frz270 it runs to the right"""
    a = np.zeros((H, W), np.uint8); x = 0
    for c in map(ord, text):
        g = AT[c]; stands = mode and (c in STAND or mode == 2 and c in (0x31, 0x41))
        if stands and c in FORM: g = GLYPHS[g['vert']]
        for l, b, r, t in g['boxes']:
            if stands: l, b, r, t = 875 - t, l - g['adv'] / 2 + AXIS, 875 - b, r - g['adv'] / 2 + AXIS   # on its back, in the middle of the column
            q = [X + (x + l) * EM / 1000, BASE - t * EM / 1000, X + (x + r) * EM / 1000, BASE - b * EM / 1000]; assert all(v == int(v) for v in q), q
            a[int(q[1]):int(q[3]), int(q[0]):int(q[2])] = 255
        x += (g.get('vadv', 1000) if stands else g['adv']) + fsp * 1000 / EM
    return a
d = Dll(); names = {}
for k in ('ttf', 'otf'):
    names[k] = 'Vsfm Test ' + k; assert font.load(font.make(names[k], GLYPHS, k == 'otf')), 'Windows does not take the font'
def draw(text, tags='', k='ttf', w=W, h=H, bord=0):
    s = d.open((head(w, h, '') + 'Dialogue: 0,0:00:00.00,0:00:05.00,Default,,0,0,0,,{\\an7\\pos(%d,%d)\\fn%s\\b0\\fs%d\\bord%d\\shad0%s}%s\n' % (X, Y, names.get(k, k), FS, bord, tags, text)).encode('utf-8-sig'), None, w, h)
    a = s.draw(1.0, (0, 0, 0))[..., 1].copy(); s.close(); return a
off = lambda a, b: int(np.abs(a.astype(int) - b).max())
same = lambda name, a, b, most=0: say(name, off(a, b) <= most and a.any(), 'up to %d levels apart, in %d pixels' % (off(a, b), (np.abs(a.astype(int) - b) > most).sum()))
MIX = '国。字「国ーA1(国'
for k in names:
    for mode in (1, 2):
        same('.%s \\vert%d: every letter in its place' % (k, mode), draw(MIX, '\\vert%d' % mode, k), paint(MIX, mode), 1)
    same('.%s without the tag, upright letters' % k, draw(MIX, '', k), paint(MIX, 0), 1)
    same('.%s with @ in the name' % k, draw(MIX, '\\vert1', '@' + names[k]), paint(MIX, 1), 1)
    same('.%s \\fsp' % k, draw(MIX, '\\vert1\\fsp10', k), paint(MIX, 1, 10), 1)
    same('.%s in syllables' % k, draw('{\\k10}国。{\\k10}字「{\\k10}国ーA{\\k10}1(国', '\\vert1', k), draw(MIX, '\\vert1', k))
same('\\vert is \\vert1', draw(MIX, '\\vert'), draw(MIX, '\\vert1'))
same('\\~vmoe~vert(2) is \\vert2', draw(MIX, '\\~vmoe~vert(2)'), draw(MIX, '\\vert2'))
same('\\vert3 changes nothing', draw(MIX, '\\vert1\\vert3'), draw(MIX, '\\vert1'))
same('\\t does not move it', draw(MIX, '\\t(0,100,\\vert1)'), draw(MIX, ''))
same('\\r ends it', draw('{\\vert1\\r\\fn%s\\b0\\fs%d\\bord0\\shad0}国A' % (names['ttf'], FS)), draw('国A'))
same('\\vert0 ends it', draw('国{\\vert0}国', '\\vert1')[:, X + 80:], draw('国')[:, X:-80])
# turned: the line runs down, the start is at the top and the upper side on the right
a = np.rot90(draw(MIX, '\\vert1')[Y:Y + 100, X:X + 740], -1); t = draw(MIX, '\\vert1\\frz270\\org(120,120)', w=300, h=W)[40:780, 100:200]
same('\\frz270 stands it up', t, a, 32)   # (turning any text may move an edge by an eighth of a pixel)
# lines under and through the letters run on from those that stand to those that lie
for tag, y in (('\\u1', 100), ('\\s1', -250)):
    a = draw('国A国', '\\vert1' + tag); b = draw('国A国', '\\vert1'); r = (a > 200) & (b < 50)
    rows = [q for q in range(H) if (a[q, X:X + 208] > 200).all()]
    say('%s is one line along the text' % tag, len(rows) >= 3 and not (a.astype(int) < b.astype(int) - 1).any(), rows)
# a letter the font does not have takes one letter's place, and those after it stay where they are
a = draw('国亜国', '\\vert1'); say('a letter the font does not have', off(a[:, X + 160:X + 240], draw('国', '\\vert1')[:, X:X + 80]) <= 1 and off(a[:, X:X + 80], draw('国', '\\vert1')[:, X:X + 80]) <= 1)
one = draw('国', '\\vert1')[Y:Y + 100, X:X + 80]   # which has to be there, whatever stands beside it, and whether or not another font has that
for name, text in (('a letter beyond 16 bits', '国\U00020000国'), ('a mark alone', '\u3099国'), ('a mark on a letter', '国\u0301国'), ('half a pair', '国\ud840国'), ('Arabic', '国\u0628\u0627国'), ('a zero-width joiner', '国\u200d国')):
    for mode in (1, 2):
        s = head(W, H, '') + 'Dialogue: 0,0:00:00.00,0:00:05.00,Default,,0,0,0,,{\\an7\\pos(40,40)\\fnVsfm Test ttf\\b0\\fs96\\vert%d}%s\n' % (mode, text)
        q = d.open(s.encode('utf-8-sig', 'surrogatepass'), None, W, H); p = q.draw(1.0, (0, 0, 0))[..., 1].copy(); q.close(); say('%s, \\vert%d' % (name, mode), any(off(p[Y:Y + 100, x:x + 80], one) <= 1 for x in range(X, X + 400)))
# a font with no vertical letters: what lies is written as ever, and what stands takes one full letter
same('Arial, \\vert1 leaves Latin letters as they are', draw('AVo1', '\\vert1', 'Arial'), draw('AVo1', '', 'Arial'))
a = draw('HI', '\\vert2', 'Arial'); c = np.where(a[:, :].any(0))[0]
say('Arial, \\vert2 stands them up', a.any() and off(a, draw('HI', '', 'Arial')) > 200)
# the borders of a word, a gradient and a clip go with the letters
for name, tags in (('a border', '\\bord4'), ('a gradient', '\\1vc(&H0000FF&,&HFFFFFF&,&H00FF00&,&HFFFFFF&)'), ('a card', '\\3d\\frx20')):
    say(name, draw(MIX, '\\vert1' + tags).any() and off(draw(MIX, '\\vert1' + tags), draw(MIX, tags)) > 100)
print('WRONG: %d' % bad)
