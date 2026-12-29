"""Compare CSRI page layouts, guard bytes and public C error handling.

Run buffers.py libass-vmod.dll [reference.dll ...] on Windows.
Each library must render its tight, padded, unaligned and inverted frames
identically. Additional libraries are compared over the complete allocation.
"""
import argparse
from contextlib import ExitStack
import ctypes as c
import os
from pathlib import Path

import numpy as np

from interop import HERE, bind
from csri import Dll, Fmt, Frame
from head import T, script


def inputs():
    samples = HERE.parents[2] / 'docs' / 'samples'
    yield 'text', script(320, 180, '', r'{\fs35\bord2\shad2\pos(155,100)}Frame A'), 3.
    op = T('on fill', 'c = video(x, y); out = rgba(c.g, c.b, c.r, 1)')
    yield 'video', script(320, 180, op, r'{\an5\bord0\pos(160,90)\~my~a()\p1}m 0 0 l 170 0 160 50 0 50'), 3.
    glass = r'{\an5\pos(160,90)\glass(10,.6,6,4,48)\p1}m 0 0 l 206 0 201 72 47 89 0 21'
    yield 'glass', script(320, 180, '', glass), 3.
    for name in ('sand', 'splash'):
        yield name, (samples / (name + '.ass')).read_bytes(), 1.35


def check_format(tracks, fmt, w, h):
    for track in tracks:
        assert track.d.csri_request_fmt(track.p, Fmt(fmt, w, h)) == 0
        storage = c.create_string_buffer(b'\x6b' * (4*w*h))
        before = storage.raw
        frame = Frame(fmt)
        frame.planes[0] = c.addressof(storage)
        for pitch, time in ((4*w-1, 3.), (4*w, float('nan'))):
            frame.strides[0] = pitch
            track.d.csri_render(track.p, c.byref(frame), time)
            assert storage.raw == before


def check_layouts(tracks, fmt, rgba, time, visible):
    h, size = rgba.shape
    canonical = None
    for padding, step, offset in ((0, 1, 0), (0, 1, 1), (0, -1, 0), (16, 1, 0), (7, -1, 1)):
        pitch = size + padding
        start = 48 + offset
        original = np.full(start + h*pitch + 48, 0x99, np.uint8)
        rows = original[start:-48].reshape(h, pitch)
        rows[::step, :size] = rgba
        for track in tracks:
            data = original.copy()
            frame = Frame(fmt)
            frame.planes[0] = data.ctypes.data + start + (pitch*(h-1) if step < 0 else 0)
            frame.strides[0] = step * pitch
            track.d.csri_render(track.p, c.byref(frame), time)
            pixels = data[start:-48].reshape(h, pitch)[::step, :size]
            if canonical is None:
                canonical = pixels.copy()
                if visible and fmt != 2:
                    assert np.any(pixels != rgba), 'empty video composite'
            # Restore only the active pixels. Prefix, suffix and inter-row
            # padding are still compared against the original allocation.
            assert np.array_equal(pixels, canonical), (track.d._name, fmt, pitch, step, offset, time)
            pixels[:] = rgba
            assert np.array_equal(original, data), 'changed guard bytes'


def check_api(path, video, rng):
    api = bind(path)
    ctx = api.vmod_create()
    assert ctx
    try:
        w, h = 320, 180
        dst = rng.integers(0, 256, (h, w, 4), dtype=np.uint8)
        before = dst.copy()

        def render(t=3000, size=dst.nbytes, stride=w*4, fmt=1):
            return api.vmod_render(ctx, t, dst.ctypes.data, size, w, h, stride, fmt, 1, None)

        assert render() == -6 and np.array_equal(dst, before)
        blob = video.decode('utf-8-sig').encode()
        assert api.vmod_load(ctx, blob, len(blob)) == 0
        for kw in [dict(size=dst.nbytes-1), dict(t=float('nan')), dict(stride=w*4-1), dict(fmt=4)]:
            assert render(**kw) == -1 and np.array_equal(dst, before), path
        assert render() == 0 and (dst[:, :, 3] == 255).all()
        assert api.vmod_reads_video(ctx)
        center = before[h//2, w//2, :]
        assert tuple(dst[h//2, w//2, :3]) == tuple(center[[2, 0, 1]])
    finally:
        api.vmod_destroy(ctx)


def main():
    assert __debug__
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument('libraries', nargs='+', type=Path)
    args = p.parse_args()
    os.environ['LIBASS_VMOD_GPU'] = 'off'
    libs = [Dll(path.resolve()) for path in args.libraries]
    assert len({d.d._handle for d in libs}) == len(libs)
    rng = np.random.default_rng(9211)
    for name, text, active in inputs():
        with ExitStack() as stack:
            tracks = []
            for lib in libs:
                sub = lib.open(text, 'libass-vmod', 320, 180)
                stack.callback(sub.close)
                tracks.append(sub)
            for w, h in ((320, 180), (323, 179)):
                for fmt in (0x102, 0x100, 2):
                    check_format(tracks, fmt, w, h)
                    for t in (active, active+.08, 0., active):
                        rgba = rng.integers(0, 256, (h, w*4), dtype=np.uint8)
                        check_layouts(tracks, fmt, rgba, t, t == active)
        if name == 'video':
            for path in args.libraries:
                check_api(path.resolve(), text, rng)
        print(name, 'OK', flush=True)
    print('600 layouts per library, including guards and seeks,', len(libs), 'libraries')


if __name__ == '__main__':
    main()
