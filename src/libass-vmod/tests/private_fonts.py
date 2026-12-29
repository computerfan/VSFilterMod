"""Compare Windows process-private GDI faces with the same supplied files.

Only synthetic test fonts are registered, and only in this process.
"""
import argparse
from contextlib import contextmanager
import ctypes as c
from pathlib import Path

from interop import bind, collection, font, GLYPHS, head, WIDTH, HEIGHT
from parity import Dll


@contextmanager
def private_font(data, faces):
    gdi = c.WinDLL('gdi32')
    add = gdi.AddFontMemResourceEx
    add.argtypes = [c.c_char_p, c.c_uint32, c.c_void_p, c.POINTER(c.c_uint32)]
    add.restype = c.c_void_p
    remove = gdi.RemoveFontMemResourceEx
    remove.argtypes = [c.c_void_p]
    remove.restype = c.c_int
    count = c.c_uint32()
    handle = add(data, len(data), None, c.byref(count))
    assert handle
    try:
        # GDI may register an additional vertical alias.
        assert count.value >= faces, count.value
        yield
    finally:
        assert remove(handle)


def script(family):
    header = head(WIDTH, HEIGHT, '').replace('Arial', family).replace(',-1,0,0,0,', ',0,0,0,0,')
    return header + 'Dialogue: 0,0:00:01.00,0:00:05.00,Bare,,0,0,0,,AA\n'


def native(dll, text, file=None, default=None):
    ctx = dll.vmod_create()
    assert ctx
    try:
        if file:
            name = b'collection.ttc' if file.startswith(b'ttcf') else b'face.ttf'
            assert not dll.vmod_add_font(ctx, name, file, len(file))
        if default:
            assert not dll.vmod_set_default_font(ctx, default.encode())
        source = text.encode()
        assert not dll.vmod_load(ctx, source, len(source))
        pixels = c.create_string_buffer(WIDTH * HEIGHT * 4)
        assert not dll.vmod_render(ctx, 1234, pixels, len(pixels), WIDTH, HEIGHT, WIDTH * 4, 0, 0, None)
        assert any(pixels.raw[3::4])
        return pixels.raw
    finally:
        dll.vmod_destroy(ctx)


def csri(dll, text):
    track = dll.open(text.encode('utf-8-sig'), 'libass-vmod', WIDTH, HEIGHT)
    try:
        return track.draw(1.234).tobytes()
    finally:
        track.close()


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument('library', type=Path)
    p.add_argument('--plugin', type=Path)
    args = p.parse_args()
    dll = bind(args.library)
    adapters = [Dll(args.library)]
    if args.plugin:
        adapters.append(Dll(args.plugin))
    faces = [('Vmod Test First', GLYPHS),
             ('Vmod Test Second', GLYPHS[:3] + [dict(code=65, boxes=[(100, 10, 700, 170)], adv=800)])]
    files = [font.make(name, glyphs) for name, glyphs in faces]
    pair = bytes(collection(*files))
    references = []
    for (family, _), data in zip(faces, files):
        text = script(family)
        expected = native(dll, text, data)
        assert native(dll, text, pair) == expected
        assert native(dll, text) != expected
        with private_font(data, 1):
            assert native(dll, text) == expected
            references.append((text, expected, [csri(a, text) for a in adapters]))
    assert references[0][1] != references[1][1]
    missing = script('Vmod Unknown Family')
    assert native(dll, missing, pair) == references[0][1]
    assert native(dll, missing, pair, faces[1][0]) == references[1][1]
    assert native(dll, missing, bytes(collection(*reversed(files)))) == references[1][1]
    with private_font(pair, 2):
        for text, expected, frames in references:
            assert native(dll, text) == expected
            assert [csri(a, text) for a in adapters] == frames
    print('Private TTF, TTC, first attached family and explicit default passed')


if __name__ == '__main__':
    main()
