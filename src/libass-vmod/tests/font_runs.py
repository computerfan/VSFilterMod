"""Compare animated sizes with a reference DLL using the same font files.

Requires fontTools. No font installation, GDI mapper, or screenshot tolerance.
For a collection the first face supplies the family name and character set.
"""
import argparse
import ctypes as c
import hashlib
import json
from pathlib import Path

from fontTools.ttLib import TTFont

from interop import bind, head


def renderer(lib):
    dll = bind(lib)
    dll.vmod_render_region.argtypes = [c.c_void_p, c.c_double, c.c_int, c.c_int, c.c_int,
                                       c.c_void_p, c.c_void_p]
    dll.vmod_render_region.restype = c.c_int
    return dll


def frame(dll, ctx, time, width, height, fmt):
    rect = (c.c_int * 4)()
    data = c.c_void_p()
    code = dll.vmod_render_region(ctx, time, width, height, fmt, rect, c.byref(data))
    if code:
        raise RuntimeError((time, code, dll.vmod_warning(ctx)))
    l, t, r, b = rect
    assert 0 <= l <= r <= width and 0 <= t <= b <= height
    size = 4 * (r-l) * (b-t)
    assert not size or data
    return tuple(rect), c.string_at(data, size) if size else b'', dll.vmod_warning(ctx)


def scripts(family, chars):
    # Repeated and out-of-order glyphs, combining marks, fallback runs, and
    # transitions between the ordinary, rotated and artificial bold paths.
    styles = [(r'\b0', chars), (r'\b1\i1\fsp0.35', chars[::-1]),
              (r'\b0\u1', chars[:7] + r'{\frs15}' + chars[7:12] + r'{\frs0}' + chars[3:10]),
              (r'\b0\bord1.25', 'éA\u0301中 ' + chars[:8] + ' שَلَام ' + chars[-5:])]
    for style, text in styles:
        line = r'{\an5\pos(480,180)\fs14\t(0,1600,\fs108)' + style + '}' + text
        yield (head(960, 360, '').replace(',Arial,', ',' + family + ',') +
               'Dialogue: 0,0:00:00.00,0:00:02.00,Bare,,0,0,0,,' + line + '\n').encode()


def compare(engines, path):
    with TTFont(path, fontNumber=0, lazy=True) as f:
        family = f['name'].getBestFamilyName()
        cmap = f.getBestCmap()
        if not cmap:
            cmap = next((t.cmap for t in f['cmap'].tables if (t.platformID, t.platEncID) == (3, 0)), {})
        chars = ''.join(ch for ch in 'WAVegijQaxyzpbd0198ÜÕÅïfi' if ord(ch) in cmap)
        if len(chars) < 8:
            chars = ''.join(chr(n) for n in sorted(cmap)
                            if (0xe000 <= n <= 0xf8ff or
                                (32 < n <= 0x10ffff and chr(n).isprintable() and chr(n) not in '{}\\')))[:26]
    if not family or any(x in family for x in ',\n\r') or len(chars) < 2:
        return dict(file=path.name, skipped='no usable family or text')
    data = path.read_bytes()
    stats = dict(file=path.name, sha256=hashlib.sha256(data).hexdigest(), frames=0,
                 visible=0, warnings=0)
    instances = []
    try:
        for dll in engines:
            ctx = dll.vmod_create()
            assert ctx
            instances.append((dll, ctx))
            assert not dll.vmod_add_font(ctx, path.name.encode(), data, len(data))
            assert not dll.vmod_set_default_font(ctx, family.encode())
        for scene, script in enumerate(scripts(family, chars)):
            for dll, ctx in instances:
                assert not dll.vmod_load(ctx, script, len(script))
            times = [0, 19, 42, 75, 145, 291, 394, 502, 731, 818, 922, 1023, 1301, 1480, 1599,
                     1601, 502, 0, 1599, 19, 394, 1100, 502]
            for i, ms in enumerate(times):
                w, h = (960, 360) if i < 18 or i > 20 else (719, 273)
                a, b = (frame(dll, ctx, ms, w, h, i % 4) for dll, ctx in instances)
                if a != b:
                    raise AssertionError((path.name, scene, i, ms, a[0], b[0], a[2], b[2]))
                stats['frames'] += 1
                stats['visible'] += int(any(a[1][3::4]))
                stats['warnings'] += bool(a[2])
    finally:
        for dll, ctx in instances:
            dll.vmod_destroy(ctx)
    return stats


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('reference', type=Path)
    parser.add_argument('candidate', type=Path)
    parser.add_argument('fonts', type=Path, nargs='+', help='font files or directories')
    parser.add_argument('--report', type=Path)
    args = parser.parse_args()
    files = sorted({p for arg in args.fonts for p in (arg.iterdir() if arg.is_dir() else [arg])
                    if p.is_file() and p.suffix.lower() in ('.ttf', '.otf', '.ttc')})
    engines = [renderer(args.reference), renderer(args.candidate)]
    results = []
    for i, path in enumerate(files):
        row = compare(engines, path)
        results.append(row)
        if 'skipped' in row or (i+1) % 10 == 0:
            print(i+1, '/', len(files), path.name, row.get('skipped', 'ok'), flush=True)
    total = {k: sum(r.get(k, 0) for r in results) for k in ('frames', 'visible', 'warnings')}
    assert total['visible'], 'No visible output'
    print(total)
    if args.report:
        args.report.write_text(json.dumps(dict(total=total, files=results), indent=2), encoding='utf8')


if __name__ == '__main__':
    main()
