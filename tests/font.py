"""font.py: makes small fonts whose letters are boxes, as .ttf (glyf) or .otf (CFF), for tests that must know where every edge is.
make(name, glyphs, cff, pages): pages has a bit for each code page the font says it is for (OS/2); glyphs is a list of dicts: code (or None), boxes [(x0, y0, x1, y1)], adv, and for vertical text vadv, vert
(the index of the form for it) - in thousandths of the letter's size. load(font) gives it to Windows, for this process only."""
import ctypes, struct
P = lambda f, *v: struct.pack('>' + f, *v)
UP, ASC, DESC, TYPO = 1000, 900, 300, (875, -125)   # units of a letter; the line of \fs is ASC + DESC; the full letter's top and bottom
def bounds(b): return (min(q[0] for q in b), min(q[1] for q in b), max(q[2] for q in b), max(q[3] for q in b)) if b else (0, 0, 0, 0)
def index(items):
    if not items: return P('H', 0)
    off = [1]
    for i in items: off.append(off[-1] + len(i))
    return P('HB', len(items), 2) + b''.join(P('H', o) for o in off) + b''.join(items)
def num(v): return P('Bh', 28, v)
def cff(name, glyphs, box):
    chars = []
    for g in glyphs:
        x = y = 0; c = b''
        # A Type 2 stem operator encodes the differences between successive edges.
        for key, op in [('hstem', 1), ('vstem', 3)]:
            edges = g.get(key)
            if edges:
                c += b''.join(num(b - a) for a, b in zip((0,) + edges, edges)) + bytes([op])
        for a, b, p, q in g['boxes']:   # the other way round than in glyf, as the format asks
            c += num(a - x) + num(b - y) + b'\x15' + num(p - a) + num(q - b) + num(a - p) + num(b - q) + b'\x06'; x, y = a, b
        chars.append((num(g['adv']) if not c else num(g['adv']) + c) + b'\x0e')
    names = [b'g%d' % i for i in range(1, len(glyphs))]; charset = b'\0' + b''.join(P('H', 391 + i) for i in range(len(names)))
    big = lambda v: P('Bi', 29, v); head = P('BBBB', 1, 0, 4, 2); nm = index([name.encode()]); st = index(names); gs = index([]); cs = index(chars)
    private = num(0) + b'\x14' + num(0) + b'\x15'   # defaultWidthX, nominalWidthX
    def top(a, b, c): return b''.join(num(v) for v in box) + b'\x05' + big(a) + b'\x0f' + big(b) + b'\x11' + big(len(private)) + big(c) + b'\x12'
    at = len(head) + len(nm) + len(index([top(0, 0, 0)])) + len(st) + len(gs)
    return head + nm + index([top(at, at + len(charset), at + len(charset) + len(cs))]) + st + gs + charset + cs + private
def make(name, glyphs, cffs=False, vertical=True, pages=1 | 1 << 17, localized=None, feature=b'vert'):
    n = len(glyphs); box = [f(v) for f, v in zip((min, min, max, max), zip(*[bounds(g['boxes']) for g in glyphs if g['boxes']]))]
    t = {}; codes = sorted((g['code'], i) for i, g in enumerate(glyphs) if g.get('code'))
    if cffs: t[b'CFF '] = cff(name, glyphs, box)
    else:
        data, loca = b'', [0]
        for g in glyphs:
            if g['boxes']:
                pts = [p for a, b, c, d in g['boxes'] for p in ((a, b), (a, d), (c, d), (c, b))]; k = len(g['boxes'])
                data += P('hhhhh', k, *bounds(g['boxes'])) + b''.join(P('H', 4 * i + 3) for i in range(k)) + P('H', 0) + b'\1' * len(pts)
                for a in (0, 1):
                    last = 0
                    for p in pts: data += P('h', p[a] - last); last = p[a]
                data += b'\0' * (-len(data) % 4)
            loca.append(len(data))
        t[b'glyf'] = data; t[b'loca'] = b''.join(P('I', o) for o in loca)
    t[b'head'] = P('IIIIHHQQhhhhHHhhh', 0x10000, 0x10000, 0, 0x5F0F3CF5, 11, UP, 0, 0, *box, 0, 8, 2, 1, 0)
    t[b'hhea'] = P('IhhhHhhhhhhhhhhhH', 0x10000, ASC, -DESC, 0, max(g['adv'] for g in glyphs), 0, 0, box[2], 1, 0, 0, 0, 0, 0, 0, 0, n)
    t[b'hmtx'] = b''.join(P('Hh', g['adv'], bounds(g['boxes'])[0]) for g in glyphs)
    t[b'maxp'] = P('IH', 0x5000, n) if cffs else P('IHHHHHHHHHHHHHH', 0x10000, n, 64, 8, 0, 0, 2, 0, 0, 0, 0, 0, 0, 0, 0)
    t[b'OS/2'] = (P('HhHHH', 4, 500, 400, 5, 0) + P('hhhhhhhhhh', 650, 600, 0, 75, 650, 600, 0, 350, 50, 250) + P('h', 0) + b'\2\x0b\6\0\0\0\0\0\0\0' + P('IIII', 0x20000001, 0x28000000, 0, 0)
                  + b'TEST' + P('HHHhhhHH', 0x40, codes[0][0], codes[-1][0], *TYPO, 0, ASC, DESC) + P('II', pages, 0) + P('hhHHH', 500, 700, 0, 32, 2))
    seg = [(c, c, (i - c) & 0xffff) for c, i in codes] + [(0xffff, 0xffff, 1)]; m = len(seg); e = max(k for k in range(9) if 1 << k <= m)
    sub = P('HHHH', 2 * m, 2 << e, e, 2 * m - (2 << e)) + b''.join(P('H', s[1]) for s in seg) + P('H', 0) + b''.join(P('H', s[0]) for s in seg) + b''.join(P('H', s[2]) for s in seg) + b'\0\0' * m
    t[b'cmap'] = P('HHHHI', 0, 1, 3, 1, 12) + P('HHH', 4, len(sub) + 6, 0) + sub
    text = {1: name, 2: 'Regular', 3: name + ' 1', 4: name, 5: 'Version 1.0', 6: name.replace(' ', '')}; s = b''; r = b''
    for k, v in text.items(): v = v.encode('utf-16-be'); r += P('HHHHHH', 3, 1, 0x409, k, len(v), len(s)); s += v
    if localized:
        locale, alias = localized
        v = alias.encode('utf-16-be')
        r += P('HHHHHH', 3, 1, locale, 1, len(v), len(s))
        s += v
    t[b'name'] = P('HHH', 0, len(r) // 12, 6 + len(r)) + r + s
    t[b'post'] = P('IIhhIIIII', 0x30000, 0, -100, 50, 0, 0, 0, 0, 0)
    key = feature.decode('ascii')
    swap = sorted((i, g[key]) for i, g in enumerate(glyphs) if g.get(key))
    if swap:
        k = len(swap); cover = P('HH', 1, k) + b''.join(P('H', a) for a, b in swap); one = P('HHH', 2, 6 + 2 * k, k) + b''.join(P('H', b) for a, b in swap) + cover
        t[b'GSUB'] = (P('IHHH', 0x10000, 10, 30, 44) + P('H', 1) + b'DFLT' + P('H', 8) + P('HH', 4, 0) + P('HHHH', 0, 0xffff, 1, 0)
                      + P('H', 1) + feature + P('H', 8) + P('HHH', 0, 1, 0) + P('HH', 1, 4) + P('HHHH', 1, 0, 1, 8) + one)
    if vertical:
        t[b'vhea'] = P('IhhhHhhhhhhhhhhhH', 0x10000, 500, -500, 0, UP, 0, 0, 0, 0, 1, 0, 0, 0, 0, 0, 0, n)
        t[b'vmtx'] = b''.join(P('Hh', g.get('vadv', UP), TYPO[0] - bounds(g['boxes'])[3]) for g in glyphs)
        if cffs: t[b'VORG'] = P('HHhH', 1, 0, TYPO[0], 0)
    k = len(t); e = max(q for q in range(9) if 1 << q <= k); at = 12 + 16 * k; out = b''; rec = b''
    total = lambda b: sum(struct.unpack('>%dI' % (len(b) // 4), b)) & 0xffffffff
    for tag in sorted(t):
        b = t[tag]; p = b + b'\0' * (-len(b) % 4); rec += tag + P('III', total(p), at + len(out), len(b)); out += p
        if tag == b'head': where = at + len(out) - len(p) + 8
    f = (b'OTTO' if cffs else P('I', 0x10000)) + P('HHHH', k, 16 << e, e, 16 * k - (16 << e)) + rec + out
    return f[:where] + P('I', (0xB1B0AFBA - total(f)) & 0xffffffff) + f[where + 4:]
def load(font):
    n = ctypes.c_uint32(0); f = ctypes.windll.gdi32.AddFontMemResourceEx; f.restype = ctypes.c_void_p; f.argtypes = [ctypes.c_char_p, ctypes.c_uint32, ctypes.c_void_p, ctypes.c_void_p]
    return bool(f(font, len(font), None, ctypes.byref(n))) and n.value > 0
