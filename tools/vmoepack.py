"""vmoepack.py: packs the lines of an ASS script, and opens them again.

    python vmoepack.py pack   in.ass out.ass [--method zlib|zstd|xz] [--span SECONDS | --span LEAST-MOST] [--piece KB]
    python vmoepack.py unpack in.ass out.ass
    python vmoepack.py info   in.ass

A packed script is still an ASS script. The lines that start at about the same time are compressed together, and
each such piece is carried inside one ordinary line as {\\~vmoe~pack(method,size,data)}. A piece says where its
lines stand in the script ("ReadOrder: n"), so the script is drawn as before, and unpacking gives the first file
back, byte for byte. VSFilterMod opens the pieces as it reads the script or the Matroska track; another renderer
draws nothing for them. docs/packed-lines.md says what each method is for.

Only Python is needed. zstd takes Python 3.14, or the module "zstandard"."""
import argparse, base64, concurrent.futures, lzma, os, re, sys, zlib

TAG = b'{\\~vmoe~pack('
# the 85 letters: those of RFC 1924 (Python's b85) with [ ] . / for ( ) { }, so that no letter ends an argument,
# a tag or a block
OURS, THEIRS = b'[]./', b'(){}'
TO_OURS, TO_THEIRS = bytes.maketrans(THEIRS, OURS), bytes.maketrans(OURS, THEIRS)
MOST_PIECE = 64 << 20  # what a reader opens at most, bytes
MOST_PLACE = 2147483647
MOST_TIGHT, TIGHT_ROOM = 256, 4096  # and to at most so many times the bytes of its data, and some more
PLACE = re.compile(rb'[ \t]*readorder:[ \t]*(\d{1,10})[ \t\r]*\n?', re.I)


def zstd():
    try:
        from compression import zstd as z  # Python 3.14
        return (lambda d: z.compress(d, 19)), z.decompress
    except ImportError:
        pass
    try:
        import zstandard as z
        # (a frame need not say how many bytes it holds: no more than a piece may have are taken from it)
        return (lambda d: z.ZstdCompressor(level=19).compress(d)), (lambda d: z.ZstdDecompressor().decompress(d, max_output_size=MOST_PIECE))
    except ImportError:
        sys.exit('zstd needs Python 3.14 or the module "zstandard"')


def xz(d):
    # a dictionary no larger than the piece: a reader needs no more
    size = 1 << max(16, min(26, (len(d) - 1).bit_length()))
    return lzma.compress(d, format=lzma.FORMAT_XZ, check=lzma.CHECK_CRC32,
                         filters=[{'id': lzma.FILTER_LZMA2, 'preset': 6, 'dict_size': size}])


def method(name):
    """how a method packs and opens"""
    if name == 'zlib': return (lambda d: zlib.compress(d, 9)), zlib.decompress
    if name == 'xz': return xz, (lambda d: lzma.decompress(d, format=lzma.FORMAT_XZ))
    if name == 'zstd': return zstd()
    sys.exit('no such method: ' + name)


def threads():
    return concurrent.futures.ThreadPoolExecutor(max(1, min(8, (os.cpu_count() or 2) - 1)))


class Line:
    """a line of [Events]: its bytes with their line end, and its times if it is a Dialogue line that can be read"""
    def __init__(s, raw, form):
        s.raw, s.start, s.end, s.text, s.fields = raw, None, None, None, None
        body = raw.rstrip(b'\r\n')
        low = body[:9].lower()
        s.kind = 'line' if low == b'dialogue:' else 'note' if low[:8] == b'comment:' else 'other' if body.strip() else 'blank'
        if s.kind != 'line': return
        f = body[9:].split(b',', form)
        try:
            s.start, s.end = clock(f[1]), clock(f[2])
            s.text, s.fields = f[form].lstrip(b' \t'), f
        except (IndexError, ValueError):
            s.kind = 'other'  # not a line the filter reads either


def clock(t):
    """a time as the filter reads it: three whole numbers and hundredths, in milliseconds"""
    m = re.fullmatch(rb'\s*(\d{1,9}):(\d{1,9}):(\d{1,9})\.(\d{1,9})\s*', t)
    if not m: raise ValueError(t)
    h, mi, sec, cs = map(int, m.groups())
    return ((h * 60 + mi) * 60 + sec) * 1000 + cs * 10


def stamp(ms):
    cs = ms // 10
    return b'%d:%02d:%02d.%02d' % (cs // 360000, cs // 6000 % 60, cs // 100 % 60, cs % 100)


def split(data):
    """the lines of some bytes, each with its line end. A line ends at a line feed alone, as a piece's do for the filter."""
    return re.findall(rb'[^\n]*\n|[^\n]+', data)


def read(path):
    """the script's bytes as lines, with the place of [Events] and the form of its lines"""
    data = open(path, 'rb').read()
    if data[:2] in (b'\xff\xfe', b'\xfe\xff'): sys.exit('this script is UTF-16: save it as UTF-8 first')
    try: data.decode('utf-8')
    except UnicodeDecodeError: sys.exit('this script is not UTF-8: save it as UTF-8 first')
    lines = split(data)
    first = next((i + 1 for i, l in enumerate(lines) if l.strip().lower() == b'[events]'), None)
    if first is None: sys.exit('no [Events] in this script')
    last = next((i for i in range(first, len(lines)) if lines[i].lstrip()[:1] == b'['), len(lines))
    return data, lines, first, last, form_of(lines)


def form_of(lines):
    return 10 if b'4.00++' in b''.join(lines[:400]).lower() else 9  # the commas before a line's text


class Group:
    """a Dialogue line with the notes and blank lines below it, which go where it goes: lines at..to of the script"""
    __slots__ = ('at', 'to', 'start', 'end', 'size')


def gather(groups, span, most):
    """The groups as pieces: lists of groups that start at about the same time.

    span (least, longest), in milliseconds. With least = None every piece has the same stretch of the script: the
    lines that start within the same `longest`. Otherwise the stretch varies: a piece is closed when it holds `most`
    bytes and covers `least`, or when it covers `longest`."""
    least, longest = span
    pieces, cur, size, t0 = [], [], 0, None
    for g in sorted(groups, key=lambda g: (g.start, g.at)):
        room = g.size + 24  # (with the line that says its place)
        if cur:
            if least is None: over = g.start // longest != t0 // longest or size + room > most
            else: over = g.start - t0 >= longest or (size >= most and g.start - t0 >= least)
            if over or size + room > MOST_PIECE: pieces.append(cur); cur, size = [], 0
        if not cur: t0 = g.start
        cur.append(g); size += room
    if cur: pieces.append(cur)
    return pieces


def carrier(piece, rest, name, squeeze, form):
    """the ordinary line that carries a piece. Inside, the lines stand in the order they have in the script, which
    packs best, and a line "ReadOrder: n" stands wherever the numbers jump."""
    piece = sorted(piece, key=lambda g: g.at)
    parts, at = [], None
    for g in piece:
        if g.at != at: parts.append(b'ReadOrder: %d\n' % g.at)
        parts.extend(rest[g.at:g.to]); at = g.to
    data = b''.join(parts)
    if len(data) > MOST_PIECE: sys.exit('a single line of this script is larger than a piece may be')
    first = next(l for l in (Line(r, form) for g in piece for r in rest[g.at:g.to]) if l.kind == 'line')
    small = squeeze(data)
    if len(data) > MOST_TIGHT * len(small) + TIGHT_ROOM: name, small = 'zlib', zlib.compress(data, 0)  # as it is
    letters = base64.b85encode(small).translate(TO_OURS)
    end = b'\r\n' if rest[piece[0].at].endswith(b'\r\n') else b'\n'
    return b'Dialogue: %s,%s,%s,%s,packed,%s,,%s%s,%d,%s)}%s' % (
        first.fields[0].strip(), stamp(min(g.start for g in piece)), stamp(max(g.end for g in piece)), first.fields[3].strip(),
        b','.join([b'0'] * (form - 6)), TAG, name.encode(), len(data), letters, end)


def pack(a):
    data, lines, first, last, form = read(a.src)
    squeeze, _ = method(a.method)
    body = lines[first:last]
    kinds = [Line(r, form) for r in body]
    shown = [i for i, l in enumerate(kinds) if l.kind == 'line']
    if not shown: sys.exit('no Dialogue lines in this script: nothing to pack')
    if any(kinds[i].text.startswith(TAG) for i in shown): sys.exit('this script has packed lines already: unpack it first')
    # the Format line stays as it is, with whatever stands above it; every line below gets a number, from 0
    top = max((i + 1 for i in range(shown[0]) if body[i].lstrip()[:7].lower() == b'format:'), default=0)
    rest, kinds = body[top:], kinds[top:]
    if len(rest) > MOST_PLACE: sys.exit('this script has more lines than can be numbered')
    if rest and not rest[-1].endswith(b'\n') and lines[last:]: sys.exit('a line of [Events] has no line end')
    groups = []
    for n, l in enumerate(kinds):
        if l.kind == 'line':
            g = Group(); g.at, g.to, g.start, g.end, g.size = (n if groups else 0), n + 1, l.start, l.end, 0
            groups.append(g)
        elif groups: groups[-1].to = n + 1  # (what stands above the first Dialogue line goes with that line)
    for g in groups: g.size = sum(map(len, rest[g.at:g.to]))

    pieces = gather(groups, a.span, min(a.piece << 10, MOST_PIECE))
    with threads() as pool:
        made = list(pool.map(lambda p: carrier(p, rest, a.method, squeeze, form), pieces))
    packed = b''.join(lines[:first] + body[:top] + made + lines[last:])
    if unpacked(packed) != data: sys.exit('it does not open to the same script: nothing written')
    open(a.dst, 'wb').write(packed)
    print('%s: %.1f MB, packed with %s to %.1f MB (1/%.1f), in %d packed lines, the longest %d KB. It opens to the same bytes.'
          % (os.path.basename(a.dst), len(data) / 1e6, a.method, len(packed) / 1e6, len(data) / max(1, len(packed)), len(made), max(map(len, made)) >> 10))
    if len(packed) >= len(data): print('Packed, this script is no smaller.')


def opened(l, form, opener={}):
    """the lines a packed line carries, each with its place (None: it says none) and its bytes; the method's name;
    and the times at which they start. None if it is no packed line."""
    if l.kind != 'line' or not l.text.startswith(TAG): return None
    try:
        name, size, letters = l.text[len(TAG):l.text.index(b')')].split(b',')
        name = name.strip().decode()
        if name not in opener: opener[name] = method(name)[1]
        data = opener[name](base64.b85decode(letters.strip().translate(TO_THEIRS)))
    except Exception as e:
        sys.exit('a packed line cannot be opened (%s)' % e)
    if len(data) != int(size): sys.exit('a packed line opens to %d bytes, not to the %d it says' % (len(data), int(size)))
    inner, place = [], None
    for r in split(data):
        if r.lstrip()[:10].lower() == b'readorder:':
            m = PLACE.fullmatch(r)
            if not m or int(m[1]) > MOST_PLACE: sys.exit('a packed line has a ReadOrder line without a number it may have')
            place = int(m[1]); continue
        inner.append([place, Line(r, form)])
        if place is not None: place += 1
    starts = [i.start for _, i in inner if i.kind == 'line']
    shift = l.start - min(starts) if starts else 0
    if shift:  # the packed line was moved in time: its lines went with it
        for _, i in inner:
            if i.kind == 'line':
                f = i.raw.split(b',', 3)
                i.raw = b','.join([f[0], stamp(i.start + shift), stamp(i.end + shift), f[3]])
    return [(p, i.raw) for p, i in inner], name, starts


def unpacked(data):
    """The script with its packed lines opened. Every line goes to its place: the number a piece gives it, or, for a
    line that has none, its count among the Dialogue lines of the script as it stands."""
    lines = split(data)
    form = form_of(lines)
    out, at = [], 0
    while at < len(lines):
        out.append(lines[at]); at += 1
        if out[-1].strip().lower() != b'[events]': continue
        to = next((i for i in range(at, len(lines)) if lines[i].lstrip()[:1] == b'['), len(lines))
        placed, count = [], 0
        with threads() as pool:
            for raw, o in zip(lines[at:to], pool.map(lambda r: opened(Line(r, form), form), lines[at:to])):
                if o: placed.extend((count if p is None else p, r) for p, r in o[0])
                else: placed.append((count, raw))
                if o or raw[:9].lower() == b'dialogue:': count += 1
        placed.sort(key=lambda p: p[0])  # (lines with the same place keep the order in which they were read)
        out.extend(r for _, r in placed); at = to
    return b''.join(out)


def unpack(a):
    data = open(a.src, 'rb').read()
    plain = unpacked(data)
    open(a.dst, 'wb').write(plain)
    print('%s: %.1f MB, opened to %.1f MB' % (os.path.basename(a.dst), len(data) / 1e6, len(plain) / 1e6))


def info(a):
    data, lines, first, last, form = read(a.src)
    n, raw, by, longest, apart, numbered, held = 0, 0, {}, 0, [], 0, 0
    for r in lines[first:last]:
        got = opened(Line(r, form), form)
        if not got: continue
        n += 1; raw += sum(len(x) for _, x in got[0]); by[got[1]] = by.get(got[1], 0) + 1; longest = max(longest, len(r))
        numbered += sum(p is not None for p, _ in got[0]); held += len(got[0])
        apart.append((max(got[2]) - min(got[2])) / 1000 if got[2] else 0)
    if not n: print('%s: %.1f MB, no packed lines' % (os.path.basename(a.src), len(data) / 1e6)); return
    apart.sort()
    print('%s: %.1f MB, %d packed lines (%s) that open to %.1f MB, the longest %d KB' % (os.path.basename(a.src), len(data) / 1e6, n,
          ', '.join('%d %s' % (c, m) for m, c in sorted(by.items())), raw / 1e6, longest >> 10))
    print('they hold %d lines, %d of them with their place in the script' % (held, numbered))
    print('the lines of one packed line start within %.1f s of each other in half of them, within %.1f s in 9 of 10, and %.1f s at most'
          % (apart[len(apart) // 2], apart[len(apart) * 9 // 10], apart[-1]))


def stretch(text):
    """--span: one number of seconds, the same for every piece; or least-most, for pieces of different stretches"""
    try:
        least, sep, most = text.partition('-')
        if not sep: least, most = None, float(least)
        else: least, most = float(least), float(most)
        if most <= 0 or (least is not None and not 0 <= least <= most): raise ValueError
    except ValueError:
        raise argparse.ArgumentTypeError('seconds as 10, or as 2-30 for the least and the most')
    return (None if least is None else int(least * 1000)), max(1, int(most * 1000))


def main():
    p = argparse.ArgumentParser(description='Packs the lines of an ASS script for VSFilterMod, and opens them again.')
    sub = p.add_subparsers(dest='what', required=True)
    q = sub.add_parser('pack', help='pack the lines of a script')
    q.add_argument('src'); q.add_argument('dst')
    q.add_argument('--method', default='zlib', choices=('zlib', 'zstd', 'xz'), help='zlib: every program can make it (default). zstd: opens fastest; packing with it takes Python 3.14 or the module zstandard. xz: smallest')
    q.add_argument('--span', type=stretch, default=stretch('10'), metavar='SECONDS', help='the stretch of the script one packed line covers. One number: the lines that start within the same so many seconds go together (default 10). Two, as 2-30: the stretch varies between them, and a packed line is closed when it is full (--piece)')
    q.add_argument('--piece', type=int, default=4096, metavar='KB', help='the most one packed line holds, as kilobytes of script (default 4096, at most 65536); a stretch with more gets several')
    q.set_defaults(run=pack)
    q = sub.add_parser('unpack', help='open the packed lines of a script'); q.add_argument('src'); q.add_argument('dst'); q.set_defaults(run=unpack)
    q = sub.add_parser('info', help='say what is packed in a script'); q.add_argument('src'); q.set_defaults(run=info)
    a = p.parse_args()
    if a.what == 'pack' and a.piece < 1: p.error('--piece: at least 1')
    a.run(a)


if __name__ == '__main__':
    main()
