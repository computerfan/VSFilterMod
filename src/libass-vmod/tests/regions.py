"""Compare two native C libraries on identical overlays, regions and video.

Every render checks the returned bounds, video dependency and output bytes.
Times exclude preparing video and comparing pixels. The default cases use
vector artwork, so the test does not require a system font.
"""
import argparse
import ctypes as c
import json
from contextlib import ExitStack
from pathlib import Path
import statistics
import time

import numpy as np

from interop import bind, head

cases = {
    'lower': [r'{\an5\move(820,985,1110,945)\bord4\shad6\1a&H35&\p1}m 0 0 l 1140 0 1130 119 56 102'],
    'middle': [r'{\an5\move(850,530,1080,540)\bord3\shad2\1a&H72&\p1}m 0 0 l 1440 1 1440 539 10 510'],
    'panel': [r'{\an7\move(60,30,115,45)\bord0\shad0\1a&HAA&\p1}m 0 0 l 1754 30 1670 920 7 897'],
    'screen': [r'{\an7\pos(-30,-40)\bord0\shad0\1a&H77&\p1}m 0 0 l 2090 0 2090 1240 0 1240'],
    'layers': [r'{\an7\move(155,100,520,410)\group(g,scr)\bord4\shad2\1a&H31&\p1}m 0 0 l 1079 1 1110 585 9 390',
               r'{\an5\move(1050,876,1260,800)\blend(add)\bord9\shad1\1c&H661102&\p1}m 0 0 l 710 0 690 151 15 170'],
    'sparse': [r'{\an5\move(%d,%d,%d,%d)\bord%d\shad1\1a&H37&\p1}m 0 0 l 420 0 387 59 10 61'
               % (290+120*i, 125+77*i, 476+75*i, 180+62*i, i%7) for i in range(11)],
}


def script(lines):
    return (head(1920, 1080, '') + ''.join(
        'Dialogue: %d,0:00:01.00,0:00:09.00,Bare,,0,0,0,,%s\n' % item for item in enumerate(lines))).encode()


def open_library(stack, path, text):
    api = bind(path)
    render = api.vmod_render_region
    render.argtypes = [c.c_void_p, c.c_double, c.c_int, c.c_int, c.c_int, c.c_void_p, c.c_void_p]
    render.restype = c.c_int
    ctx = api.vmod_create()
    assert ctx
    stack.callback(api.vmod_destroy, ctx)
    assert api.vmod_load(ctx, text, len(text)) == 0, api.vmod_warning(ctx)
    return api, ctx


def draw(engine, mode, ms, fmt, bg, guard=0):
    api, ctx = engine
    h, w, _ = bg.shape
    rect = (c.c_int * 4)()
    if mode == 'region':
        pixels = c.c_void_p()
        start = time.perf_counter_ns()
        rc = api.vmod_render_region(ctx, ms, w, h, fmt, rect, c.byref(pixels))
        us = (time.perf_counter_ns() - start) / 1e3
        assert rc == 0, rc
        x0, y0, x1, y1 = rect
        assert 0 <= x0 <= x1 <= w and 0 <= y0 <= y1 <= h, list(rect)
        n = 4*(x1-x0)*(y1-y0)
        assert bool(n) == bool(pixels)
        data = c.string_at(pixels, n)
        if n:
            # Simulate a client scribbling on the view before a seek.
            c.memset(pixels, 0xa5, n)
    else:
        pitch = 4*w + guard
        dst = np.full((pitch*h + 2*guard,), 151, dtype=np.uint8)
        body = dst[guard:guard+pitch*h].reshape(h, pitch)
        if mode == 'video':
            body[:, :4*w] = bg.reshape(h, 4*w)
        start = time.perf_counter_ns()
        rc = api.vmod_render(ctx, ms, body.ctypes.data, pitch*(h-1)+4*w, w, h, pitch, fmt, int(mode == 'video'), rect)
        us = (time.perf_counter_ns()-start) / 1e3
        assert rc == 0, rc
        if guard:
            assert (body[:, 4*w:] == 151).all() and (dst[:guard] == 151).all() and (dst[-guard:] == 151).all()
        data = body[:, :4*w].tobytes()
    return (tuple(rect), api.vmod_reads_video(ctx), data), us


def compare(args, name, width, height):
    bg = np.random.default_rng(509).integers(0, 256, (height, width, 4), dtype=np.uint8)
    if args.opaque:
        bg[:, :, 3] = 255
    with ExitStack() as handles:
        engines = [open_library(handles, p, script(cases[name])) for p in (args.reference, args.candidate)]
        for mode in args.modes:
            times = [[], []]
            visible = 0
            for i in range(-4, args.frames):
                fmt = args.format if args.format is not None else i % 4
                ms = ([500, 1880, 9000, 6500][i] if i < 0 else 1700 + (i*40) % 6400)
                results = [None, None]
                for j in ((1, 0) if i % 2 else (0, 1)):
                    results[j], us = draw(engines[j], mode, ms, fmt, bg, 13 if i < 0 else 0)
                    if i >= 0:
                        times[j].append(us)
                assert results[0] == results[1], (name, mode, fmt, ms, results[0][:2], results[1][:2])
                if ms >= 1000 and ms < 9000:
                    x, y, r, b = results[1][0]
                    assert x < r and y < b
                    if i < 0:
                        data = np.frombuffer(results[1][-1], dtype=np.uint8).reshape(-1,4)
                        if mode == 'video':
                            assert (data[:,3] == 255).all() and (data[:,:3] != bg.reshape(-1,4)[:,:3]).any()
                        else:
                            assert data[:,3].any()
                    visible += 1
            avg = [statistics.mean(v)/1000 for v in times]
            print(f'{name:9} {mode:9} {width:4}x{height:4} {avg[0]:7.3f} {avg[1]:7.3f} ms  x{avg[0]/avg[1]:4.2f}', flush=True)
            yield dict(name=name, mode=mode, width=width, height=height, format=args.format,
                       us=times, visible=visible, identical=len(times[0])+4)


if __name__ == '__main__':
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument('reference', type=Path)
    p.add_argument('candidate', type=Path)
    p.add_argument('--names', choices=cases, nargs='+', default=list(cases))
    p.add_argument('--modes', nargs='+', choices=['region', 'overlay', 'video'], default=['region', 'overlay', 'video'])
    p.add_argument('--format', type=int, choices=range(4))
    p.add_argument('--opaque', action='store_true', help='Set every input video alpha byte to 255')
    p.add_argument('--sizes', nargs='+', default=['983x551','1920x1080'])
    p.add_argument('--frames', type=int, default=12)
    p.add_argument('--report', type=Path)
    p.add_argument('--high-qos', action='store_true', help='Request full speed only for this Windows test process')
    args = p.parse_args()
    assert __debug__ and args.frames > 0
    if args.high_qos:
        kernel = c.WinDLL('kernel32', use_last_error=True)
        kernel.GetCurrentProcess.restype = c.c_void_p
        ctl = (c.c_uint32*3)(1, 1, 0)
        if not kernel.SetProcessInformation(c.c_void_p(kernel.GetCurrentProcess()), 4, c.byref(ctl), c.sizeof(ctl)):
            raise c.WinError(c.get_last_error())
    rows = [row for size in args.sizes for name in args.names
            for row in compare(args, name, *map(int,size.split('x')))]
    print(sum(row['identical'] for row in rows), 'identical native frames, including seeks')
    if args.report:
        args.report.write_text(json.dumps(rows, indent=2), encoding='utf-8')
