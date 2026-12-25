"""t_pack.py: packed lines are drawn as the same lines unpacked, with each of the three methods (zlib, zstd, xz): in a file, beside plain lines, gathered by time with their places written down, moved in time, and pushed as a Matroska track's; one that cannot be opened leaves the lines around it as they are; tools/vmoepack.py gives a script back byte for byte"""
import base64, lzma, os, random, struct, subprocess, sys, tempfile, zlib, numpy as np, head as H
from csri import Dll
d = Dll(); W, Hh = 640, 360; bad = 0; TIMES = (0.5, 1.7, 3.1, 4.4, 6.2, 7.9, 9.5)
def say(ok, *a):
    global bad; bad += not ok; print('ok   ' if ok else 'WRONG', *a, flush=True)
def stamp(ms): return '%d:%02d:%02d.%02d' % (ms // 3600000, ms // 60000 % 60, ms // 1000 % 60, ms // 10 % 100)
def plain(e): return 'Dialogue: %d,%s,%s,Default,,0,0,0,,%s\n' % (e[0], stamp(e[1]), stamp(e[2]), e[3])
def letters(b): return base64.b85encode(b).translate(bytes.maketrans(b'(){}', b'[]./')).decode()
def tag(data, method='zlib', squeeze=lambda b: zlib.compress(b, 9), size=None): return '{\\~vmoe~pack(%s,%d,%s)}' % (method, len(data) if size is None else size, letters(squeeze(data)))
def piece(es): return ''.join(map(plain, es)).encode()
def packed(es, by=0, **k): return 'Dialogue: 0,%s,%s,Default,packed,0,0,0,,%s\n' % (stamp(min(e[1] for e in es) + by), stamp(max(e[2] for e in es) + by), tag(piece(es), **k))
def frames(s): r = np.stack([s.draw(t)[..., :3] for t in TIMES]); s.close(); return r
def draw(body): return frames(d.open((H.head(W, Hh, '') + body).encode('utf-8-sig'), None, W, Hh))
def same(a, b): return a.shape == b.shape and (a == b).all()

# Zstandard frames made by hand, so that the test needs no module for them: the bytes as they are, in raw blocks, and
# one byte many times, in run blocks. A frame made by the library itself stands further down.
def raw_zstd(b, head=None):
    out = (struct.pack('<IBI', 0xFD2FB528, 0xA0, len(b)) if head is None else head) + (b'' if b else b'\1\0\0')
    for i in range(0, len(b), 1 << 17): n = len(b[i:i + (1 << 17)]); out += (n << 3 | (i + n >= len(b))).to_bytes(3, 'little') + b[i:i + n]
    return out
def run_zstd(byte, n): k = (n + (1 << 17) - 1) >> 17; return struct.pack('<IBI', 0xFD2FB528, 0xA0, n) + b''.join((min(1 << 17, n - (i << 17)) << 3 | 2 | (i == k - 1)).to_bytes(3, 'little') + bytes([byte]) for i in range(k))
def xz(b, **k): return lzma.compress(b, **({'check': lzma.CHECK_CRC32} | k))
try: from compression import zstd as _z; real_zstd = lambda b: _z.compress(b, 19)
except ImportError:
    try: import zstandard as _z; real_zstd = lambda b: _z.ZstdCompressor(level=19, write_checksum=True).compress(b)
    except ImportError: real_zstd = None

# lines that lie over each other and push each other aside, so that their order shows
random.seed(11); E = []
for i in range(60):
    a = random.randrange(0, 8000, 10); b = a + random.randrange(300, 2600, 10)
    E.append((i % 2, a, b, '{\\an8\\fs20\\bord1}word %d' % i if i % 3 else '{\\pos(%d,%d)\\fs34\\1c&H%06X&\\frz%d\\blur1}字%d' % (random.randint(60, 580), random.randint(120, 320), random.randrange(1 << 24), random.randint(-40, 40), i)))
want = draw(''.join(map(plain, E)))
say(not same(want[0], want[3]) and want.std() > 5, 'the lines are there to see')
say(same(draw(packed(E)), want), 'all the lines in one packed line')
say(same(draw(''.join(packed(E[i:i + 7]) for i in range(0, 60, 7))), want), 'in nine packed lines')
say(same(draw(''.join(packed(E[i:i + 5]) if i % 15 else ''.join(map(plain, E[i:i + 5])) for i in range(0, 60, 5))), want), 'packed lines and plain lines by turns')
say(same(draw(packed(E, squeeze=lambda b: zlib.compress(b, 0))), want), 'stored, not made smaller')
say(same(draw(''.join(packed(E[i:i + 7], by=2000) for i in range(0, 60, 7))), draw(''.join(plain((l, a + 2000, b + 2000, t)) for l, a, b, t in E))), 'packed lines moved by two seconds take their lines along')
say(same(draw(packed(E).replace('Default,packed,0,0,0,,', 'None,,5,5,5,fx,')), want), 'the packed line\'s own style, name, margins and effect mean nothing')
note = 'Comment: 0,0:00:00.00,0:00:09.00,Default,,0,0,0,,a note\n\n; a remark\nFormat: Layer, Start\n'.encode()
say(same(draw('Dialogue: 0,%s,0:00:11.00,Default,,0,0,0,,' % stamp(min(e[1] for e in E)) + tag(note + piece(E[:30]) + note + piece(E[30:])) + '\n'), want), 'notes, blank lines and other lines inside are passed over')

# the other two methods, and all three in one script
for m, how, sq in (('zstd', 'the bytes as they are', raw_zstd), ('zstd', 'made by the library', real_zstd), ('xz', 'with CRC32', xz), ('xz', 'with CRC64', lambda b: xz(b, check=lzma.CHECK_CRC64)), ('xz', 'with no check', lambda b: xz(b, check=lzma.CHECK_NONE))):
    if not sq: print('     (no zstd in this Python: frames made by the library are tried from the one written down here alone)'); continue
    say(same(draw(packed(E, method=m, squeeze=sq)), want), '%s, %s: all the lines in one packed line' % (m, how))
    say(same(draw(''.join(packed(E[i:i + 7], method=m, squeeze=sq) for i in range(0, 60, 7))), want), '%s, %s: in nine packed lines' % (m, how))
THREE = (('zlib', lambda b: zlib.compress(b, 9)), ('zstd', real_zstd or raw_zstd), ('xz', xz))
say(same(draw(''.join(packed(E[i:i + 7], method=THREE[i % 3][0], squeeze=THREE[i % 3][1]) for i in range(0, 60, 7))), want), 'the three methods by turns in one script')
# a frame as the library makes it at level 19, with a checksum: 24 lines, 1820 bytes
FIXED = [(i % 2, 310 * i, 310 * i + 2400, '{\\an8\\fs20\\bord1}set %d' % i if i % 4 else '{\\pos(%d,%d)\\fs30\\frz%d}定 %d' % (60 + 23 * i, 140 + 7 * i, 3 * i - 30, i)) for i in range(24)]
FRAME = 'D77#BWE=+l3IOI2Ga;ZU9smDx<*KP4YgYe`#;4^2]FEzrZz-irlH.x>Kp7]504V?@0FHx`[SQqFFd54sff8|=!^dd`mqxdO=K*Od=n#@LCI?4hK$rHjD;&B&K`~i88V80UO68@b$@bk_u2Nm9=2TW|baigtjEK1YGyDP^kSHFD6Ojj^xj#;$0=c+L^[^UTro=;I;#uDLqeZ-JpKRsy`SfhKmQ7buyUQr^DgZ=9Tl#-nSH73k_I`Nk=&rYS+qG_LDW#TD]08&dbbUQi4_2r#JYCRIdsgNUOO%Qm5@2u`8pG#6f+rd+fa2Faunn/?tpODUwD5&Ij5Kr9A;iQBUjxA&kps2=k1H6Sk[EFo3NI?@;0-RYO30sYLB/%992XZIxCS<3Apc*%[-n+Nn;wy&$qX1b]8>cJnT1;=BSt379fa=rsKS>]e[0VNa.-Ymx*Gd<h[G/Q1HlaNPy'
say(len(piece(FIXED)) == 1820 and same(draw('Dialogue: 0,0:00:00.00,0:00:09.53,Default,packed,0,0,0,,{\\~vmoe~pack(zstd,1820,%s)}\n' % FRAME), draw(''.join(map(plain, FIXED)))), 'zstd: a frame of the library, written down here')

# as a Matroska track: the header alone is opened, the lines are pushed, in the order of their starts
def pushed(packets):
    s = d.stream((H.head(W, Hh, '')).encode('utf-8-sig'), None, W, Hh)
    for start, end, text in sorted(packets, key=lambda p: p[0]): s.push(text.encode(), start / 1000, end / 1000)
    return s
track = frames(pushed([(a, b, '%d,%d,Default,,0,0,0,,%s' % (i, l, t)) for i, (l, a, b, t) in enumerate(E)]))
say(same(track, want), 'pushed line by line, the track is drawn as the file')
def carriers(n, by=0, turns=False): return [(min(e[1] for e in g) + by, max(e[2] for e in g) + by, '%d,0,Default,packed,0,0,0,,%s' % (k, tag(piece(g), *(THREE[k % 3] if turns else ())))) for k, g in enumerate(E[i:i + n] for i in range(0, 60, n))]
say(same(frames(pushed(carriers(7))), want), 'pushed as nine packed lines')
say(same(frames(pushed(carriers(60))), want), 'pushed as one packed line')
say(same(frames(pushed(carriers(7, turns=True))), want), 'pushed as nine packed lines, the three methods by turns')
say(same(frames(pushed(carriers(7, 2000))), draw(''.join(plain((l, a + 2000, b + 2000, t)) for l, a, b, t in E))), 'a track delayed by two seconds')
s = pushed(carriers(7)); s.draw(3.0); s.discard(True)
for start, end, text in carriers(7): s.push(text.encode(), start / 1000, end / 1000)
say(same(frames(s), want), 'dropped at a seek and pushed again')

# Pieces by time: the lines that start in the same stretch are gathered from wherever they stand, and "ReadOrder: n"
# says where the lines below it belong. The scene shows the order of its lines, so a line in the wrong place is seen.
say(not same(draw(''.join(map(plain, reversed(E)))), want), 'the order of the lines shows in the picture')
def gathered(idx, by=0, text=None, **k):  # the lines idx of E as (start, end, tag), with a ReadOrder line wherever the numbers jump
    idx = sorted(idx); t = b''.join((b'ReadOrder: %d\n' % i if i == idx[0] or i - 1 not in idx else b'') + piece([E[i]]) for i in idx) if text is None else text
    return min(E[i][1] for i in idx) + by, max(E[i][2] for i in idx) + by, tag(t, **k)
def script(carriers): return ''.join('Dialogue: 0,%s,%s,Default,packed,0,0,0,,%s\n' % (stamp(a), stamp(b), t) for a, b, t in carriers)
def track(carriers): return [(a, b, '%d,0,Default,packed,0,0,0,,%s' % (k, t)) for k, (a, b, t) in enumerate(carriers)]
def stretches(span, lines=range(60), **k):
    b = {}
    for i in lines: b.setdefault(E[i][1] // span, []).append(i)
    return [gathered(b[x], **k) for x in sorted(b)]
G = stretches(2000)
say(len(G) > 2 and same(draw(script(G)), want), 'the lines that start within the same two seconds gathered, %d packed lines' % len(G))
say(same(draw(script(G[::-1])), want), 'the same packed lines in the opposite order')
say(same(draw(script(stretches(2000, method='zstd', squeeze=real_zstd or raw_zstd)[::2] + stretches(2000, method='xz', squeeze=xz)[1::2])), want), 'gathered, with zstd and xz by turns')
early, late = [i for i in range(60) if E[i][1] < 3000], [i for i in range(60) if E[i][1] >= 3000]
say(len(early) > 5 and len(late) > 5 and same(draw(script(stretches(700, early) + [gathered(late)])), want), 'stretches of different lengths in one script')
say(same(draw(script(stretches(2000, by=2000))), draw(''.join(plain((l, a + 2000, b + 2000, t)) for l, a, b, t in E))), 'gathered and moved by two seconds')
say(same(frames(pushed(track(G))), want), 'gathered and pushed as a track')
say(same(frames(pushed(track(stretches(2000, by=2000)))), draw(''.join(plain((l, a + 2000, b + 2000, t)) for l, a, b, t in E))), 'gathered, in a track delayed by two seconds')
s = d.stream((H.head(W, Hh, '')).encode('utf-8-sig'), None, W, Hh); late = track(G)
for a, b, t in late[::-1]: s.push(t.encode(), a / 1000, b / 1000)
say(same(frames(s), want), 'gathered and pushed last packet first')
# a line without a number has its count among the lines of the script as it stands, a packed line being one of them
def ruled(items):  # ('plain', i) and ('piece', [(place or None, i), ...]) as they stand -> the lines in the order the rules give
    out, n = [], 0
    for count, (kind, x) in enumerate(items):
        for place, i in ([(None, x)] if kind == 'plain' else x): out.append((count if place is None else place, n, i)); n += 1
    return ''.join(plain(E[i]) for _, _, i in sorted(out))
def written(items): return ''.join(plain(E[x]) if kind == 'plain' else script([gathered([i for _, i in x], text=b''.join((b'' if p is None else b'ReadOrder: %d\n' % p) + piece([E[i]]) for p, i in x))]) for kind, x in items)
say(same(draw(''.join(map(plain, E[:10])) + script(stretches(2000, range(10, 60)))), want), 'plain lines first, then the others gathered: every line where it was')
for name, items in (('plain lines behind the gathered ones', [('piece', [(i, i) for i in range(0, 50, 2)]), ('piece', [(i, i) for i in range(1, 50, 2)])] + [('plain', i) for i in range(50, 60)]),
                    ('a piece without numbers between numbered ones', [('piece', [(i, i) for i in range(20)]), ('piece', [(None, i) for i in range(40, 50)]), ('piece', [(i, i) for i in range(20, 40)]), ('plain', 50), ('piece', [(3, i) for i in range(51, 60)])]),
                    ('lines above the first ReadOrder line of their piece', [('plain', 0), ('piece', [(None, 5), (None, 4), (30, 1), (31, 2), (2, 3)]), ('piece', [(i, i) for i in range(6, 60)])])):
    say(same(draw(written(items)), draw(ruled(items))), name + ': in the order the rules give')
say(same(draw(script([gathered(range(60), text=b''.join(b'ReadOrder: 7\n' + piece([e]) for e in E))])), want), 'every line with the same place: taken as they are read')
say(same(draw(script([gathered(range(20, 60)), gathered(range(20), text=b'ReadOrder: 0\n' + piece(E[:2]) + b'readorder:   2  \r\n' + note + piece(E[6:20]) + b'ReadOrder: 2\n' + piece(E[2:6]))])), want), 'notes and blank lines below a ReadOrder line count as lines; small letters and spaces are read')
for name, mark in (('no number', b'ReadOrder:\n'), ('a word', b'ReadOrder: first\n'), ('a number below nought', b'ReadOrder: -1\n'), ('a number past 2147483647', b'ReadOrder: 2147483648\n'), ('two numbers', b'ReadOrder: 1 2\n'),
                   ('a number with a fraction', b'ReadOrder: 1.5\n'), ('twenty digits', b'ReadOrder: 00000000000000000001\n')):
    say(same(draw(script([gathered(range(30)), gathered(range(30, 60), text=b'ReadOrder: 30\n' + piece(E[30:45]) + mark + piece(E[45:]))])), draw(''.join(map(plain, E[:30])))), 'a ReadOrder line with %s: the piece is left out' % name)
say(same(draw(script([gathered(range(30)), gathered(range(30, 60), text=b'ReadOrder: 2147483646\n' + piece(E[30:]))])), draw(''.join(map(plain, E[:30])))), 'places that run past 2147483647: the piece is left out')
say(same(draw(script([gathered(range(59)), gathered([59], text=b'ReadOrder: 2147483647\n' + piece(E[59:]))])), want), 'the place 2147483647 itself is taken')

# a piece that says one thing over and over: up to 256 times its data and 4096 bytes more
def tight(n): return piece(E) + b';' + b'-' * n + b'\n'
for m, sq in (('zlib', lambda b: zlib.compress(b, 9)), ('xz', xz)):
    a = max(n for n in range(0, 1 << 20, 4096) if len(tight(n)) <= 256 * len(sq(tight(n))) + 4096)
    say(same(draw(packed(E, method=m, squeeze=sq).replace(tag(piece(E), m, sq), tag(tight(a), m, sq))), want), '%s: a piece %d times its data is opened' % (m, len(tight(a)) // len(sq(tight(a)))))
    big = tight(4 << 20); say(same(draw('Dialogue: 0,0:00:00.00,0:00:11.00,Default,packed,0,0,0,,%s\n' % tag(big, m, sq)), draw('')), '%s: one %d times its data is left out' % (m, len(big) // len(sq(big))))

# what cannot be opened is left out, and the lines around it stay
A, B = E[:30], E[30:]; base = draw(''.join(map(plain, A))); good = tag(piece(B)); z = zlib.compress(piece(B), 9)
def beside(t): return draw(''.join(map(plain, A[:15])) + 'Dialogue: 0,%s,0:00:11.00,Default,packed,0,0,0,,' % stamp(min(e[1] for e in B)) + t + '\n' + ''.join(map(plain, A[15:])))
say(same(beside(good), draw(''.join(map(plain, A[:15] + B + A[15:])))) and not same(beside(good), base), 'a packed line between plain lines is drawn in its place')
for name, t in (('a method that is not known', tag(piece(B), 'lzo')), ('a name in capitals', good.replace('zlib', 'ZLIB')), ('no method', good.replace('zlib', '')),
                ('a letter that is none of the 85', good[:60] + '(' + good[61:]), ('a comma in the data', good[:60] + ',' + good[61:]), ('a space in the data', good[:60] + ' ' + good[61:]),
                ('data cut short', good[:-40] + ')}'), ('no bracket at the end', good[:-2]), ('one letter too many', good[:-2] + '0)}'), ('a group of letters past four bytes', good[:-2] + '~~~~~)}'),
                ('bytes behind the end', tag(piece(B), squeeze=lambda b: zlib.compress(b, 9) + b'more')), ('a check that fails', tag(piece(B), squeeze=lambda b: zlib.compress(b, 9)[:-1] + b'\0')),
                ('a size too small', tag(piece(B), size=len(piece(B)) - 1)), ('a size too large', tag(piece(B), size=len(piece(B)) + 1)), ('no size', good.replace(',%d,' % len(piece(B)), ',,')),
                ('a size of 30 digits', tag(piece(B), size=10 ** 29)), ('a size past 64 MiB', tag(piece(B), size=(64 << 20) + 1)), ('a size below nought', tag(piece(B), size=-5)),
                ('not zlib inside', tag(piece(B), squeeze=lambda b: b)), ('xz inside, called zlib', tag(piece(B), squeeze=lzma.compress)), ('nothing inside', '{\\~vmoe~pack(zlib,0,)}'),
                ('a packed line inside a packed line', tag(packed(B).encode())), ('the short name', good.replace('~vmoe~pack', 'pack')), ('the tag behind other text', 'x' + good)):
    r = beside(t); say(same(r, base) or (name == 'the tag behind other text' and not same(r, base)), name + ': left out, the other lines drawn')
bz, bx = raw_zstd(piece(B)), xz(piece(B)); n = len(piece(B)); say(same(beside(tag(piece(B), 'zstd', raw_zstd)), beside(good)) and same(beside(tag(piece(B), 'xz', xz)), beside(good)), 'zstd and xz between plain lines')
for m, name, data, size in (
        ('zstd', 'data cut short', bz[:-5], n), ('zstd', 'bytes behind the end', bz + b'more', n), ('zstd', 'two frames', raw_zstd(piece(B[:15])) + raw_zstd(piece(B[15:])), n),
        ('zstd', 'a frame to be skipped before it', struct.pack('<II', 0x184D2A50, 4) + b'skip' + bz, n), ('zstd', 'a frame to be skipped alone', struct.pack('<II', 0x184D2A50, n) + piece(B), n),
        ('zstd', 'a frame that names a dictionary', raw_zstd(piece(B), struct.pack('<IBBI', 0xFD2FB528, 0xA1, 7, n)), n), ('zstd', 'a frame that says it holds more', raw_zstd(piece(B), struct.pack('<IBI', 0xFD2FB528, 0xA0, n + 1)), n),
        ('zstd', 'a block of a kind there is not', bz[:9] + bytes([bz[9] | 6]) + bz[10:], n), ('zstd', 'a size too small', bz, n - 1), ('zstd', 'a size too large', bz, n + 1), ('zstd', 'zlib inside, called zstd', z, n), ('zstd', 'nothing inside', b'', 0),
        ('xz', 'data cut short', bx[:-9], n), ('xz', 'bytes behind the end', bx + b'more', n), ('xz', 'two streams', xz(piece(B[:15])) + xz(piece(B[15:])), n), ('xz', 'a bit turned over', bx[:40] + bytes([bx[40] ^ 4]) + bx[41:], n),
        ('xz', 'a check by SHA-256', xz(piece(B), check=lzma.CHECK_SHA256), n), ('xz', 'a filter before LZMA2', lzma.compress(piece(B), check=lzma.CHECK_CRC32, filters=[{'id': lzma.FILTER_DELTA, 'dist': 1}, {'id': lzma.FILTER_LZMA2, 'preset': 6}]), n),
        ('xz', 'the old .lzma form', lzma.compress(piece(B), format=lzma.FORMAT_ALONE), n), ('xz', 'a size too small', bx, n - 1), ('xz', 'a size too large', bx, n + 1), ('xz', 'zstd inside, called xz', bz, n), ('xz', 'nothing inside', b'', 0)):
    say(same(beside(tag(data, m, lambda b: b, size)), base), '%s, %s: left out, the other lines drawn' % (m, name))
say(same(beside('{\\~vmoe~pack(zstd,0,%s)}' % letters(raw_zstd(b''))), base) and same(beside('{\\~vmoe~pack(xz,0,%s)}' % letters(xz(b''))), base), 'zstd and xz of no bytes at all: nothing is drawn for them')
say(same(beside('  ' + good.replace('(zlib,', '( zlib ,').replace(',' + letters(z), ', ' + letters(z) + ' ')), beside(good)), 'spaces around the values')
say(same(beside(good + 'anything {\\1c&H0000FF&} behind'), beside(good)), 'what stands behind the tag means nothing')

# at most 1 GiB of all a script's packed lines: fifteen that open to 64 MiB of nothing leave room for one more, sixteen do
# not. (Each begins with bytes that do not pack, so that its data is not too small for what it opens to.)
NOISE = random.Random(5).randbytes(3 << 17).replace(b'\n', b'x'); HOLLOW = NOISE + bytes((64 << 20) - len(NOISE))
def hollow_zstd(): r = raw_zstd(NOISE)[9:]; k = [i for i in range(0, len(NOISE), 1 << 17)]; at = (len(k) - 1) * (3 + (1 << 17)); return struct.pack('<IBI', 0xFD2FB528, 0xA0, 64 << 20) + r[:at] + bytes([r[at] & 0xFE]) + r[at + 1:] + run_zstd(0, (64 << 20) - len(NOISE))[9:]
nothing = 'Dialogue: 0,0:00:00.00,0:00:01.00,Default,packed,0,0,0,,' + tag(HOLLOW) + '\n'
nothing3 = nothing * 13 + ''.join('Dialogue: 0,0:00:00.00,0:00:01.00,Default,packed,0,0,0,,{\\~vmoe~pack(%s,%d,%s)}\n' % (m, 64 << 20, letters(b)) for m, b in (('zstd', hollow_zstd()), ('xz', lzma.compress(HOLLOW, check=lzma.CHECK_CRC32, preset=0))))
say(same(draw(nothing3 + ''.join(map(plain, A)) + packed(B)), want), 'fifteen packed lines of 64 MiB, of the three methods, then one more: drawn')
say(same(draw(nothing3 + nothing + ''.join(map(plain, A)) + packed(B)), base), 'sixteen, then one more: that one is left out')
say(same(draw(''.join(map(plain, A)) + 'Dialogue: 0,0:00:00.00,0:00:11.00,Default,packed,0,0,0,,{\\~vmoe~pack(zstd,%d,%s)}\n' % ((64 << 20) + 1, letters(run_zstd(0, (64 << 20) + 1)))), base), 'zstd: a piece one byte past 64 MiB is left out')

# the tool: a script packed and opened again is the same bytes, and packed it is drawn the same
tool = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', 'tools', 'vmoepack.py')
whole = (H.head(W, Hh, '') + 'Comment: 0,0:00:00.00,0:00:00.00,Default,,0,0,0,,first\n' + ''.join(plain(e) + ('\nComment: 0,0:00:00.00,0:00:00.00,Default,,0,0,0,,between\n' if i % 9 == 4 else '') for i, e in enumerate(E))).replace('\n', '\r\n').encode('utf-8-sig')[:-2]
with tempfile.TemporaryDirectory() as tmp:
    f = lambda n: os.path.join(tmp, n); open(f('a.ass'), 'wb').write(whole)
    for m, more in (('zlib', []), ('zstd', []), ('xz', []), ('zlib', ['--span', '2']), ('zstd', ['--span', '0.5']), ('zlib', ['--span', '1-4', '--piece', '2']), ('xz', ['--span', '0-30', '--piece', '1']), ('zlib', ['--piece', '1'])):
        if m == 'zstd' and not real_zstd: print('     (vmoepack.py with zstd is not tried: it takes Python 3.14 or the module zstandard)'); continue
        run = lambda *a: subprocess.run([sys.executable, tool, *a], capture_output=True, text=True)
        p = run('pack', f('a.ass'), f('p.ass'), '--method', m, *more); u = run('unpack', f('p.ass'), f('u.ass'))
        ok = not p.returncode and not u.returncode and open(f('u.ass'), 'rb').read() == whole and b'~vmoe~pack(' + m.encode() in open(f('p.ass'), 'rb').read() and (not more or open(f('p.ass'), 'rb').read().count(b'~vmoe~pack(') > 1)
        say(ok, 'vmoepack.py, %s: packed and opened again, the same bytes' % ' '.join([m] + more), '' if ok else p.stdout + p.stderr + u.stderr)
        if ok: say(same(frames(d.open(open(f('p.ass'), 'rb').read(), None, W, Hh)), want), 'vmoepack.py, %s: drawn as the script it was made from' % ' '.join([m] + more))
    run = lambda *a: subprocess.run([sys.executable, tool, *a], capture_output=True, text=True)
    p = run('pack', f('p.ass'), f('q.ass')); say(p.returncode and not os.path.exists(f('q.ass')), 'vmoepack.py does not pack a packed script again')
    open(f('b.ass'), 'wb').write(whole.rstrip(b'\r\n')); p = run('pack', f('b.ass'), f('q.ass'), '--span', '3'); u = run('unpack', f('q.ass'), f('v.ass'))
    say(not p.returncode and not u.returncode and open(f('v.ass'), 'rb').read() == whole.rstrip(b'\r\n'), 'vmoepack.py, a script whose last line has no end: the same bytes')
print('WRONG:' if bad else 'all as wanted', bad or '')
