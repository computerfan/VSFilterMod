"""Native Vulkan particle tests for the SDK (x64, AVX2 and shaderFloat64).

Run from a checkout with Python, NumPy and a local Arial font. Compare the
entire padded output and returned bounds across renders, seeks, resizes and
script replacements. The CPU reference may also be a previous SDK build.
Scene generator adapted from qwe7989199/VSFilterMod PR #11 (608d2d9),
GPL-2.0-or-later.
"""
import argparse
from contextlib import ExitStack
import ctypes as c
from pathlib import Path
import random
import re

import numpy as np

from interop import bind
from bench_particles import header, make


CASES = ['scale', 'plain', 'layer', 'crop', 'flat', 'axis', 'spin', 'spinwide', 'spinuhd', 'flatuhd', 'cross', 'tiny', 'wide',
         'still', 'large', 'small', 'switch', 'fallback', 'resize', 'overdraw', 'programs', 'unique', 'corners', 'patches']
BGRA, BGRX = 2, 0x102


def shutter(count, angle=180):
    src = make(count)
    return src.replace(rb'{\move', rb'{\motionblur(%d)\move' % angle) if angle else src


def scene(case, count):
    if case in ('scale', 'large', 'still', 'small', 'resize'):
        return shutter(825 if case == 'small' else count, 0 if case == 'still' else 360)
    if case == 'plain':
        # Moving, shadowed and blurred drawings with no geometry override.
        src = shutter(count, 270)
        return re.sub(rb'\\t\(\d+,2600,.*?\\p1', rb'\\p1', src)
    if case == 'patches':
        # Alternate a sparse and a dense footprint in the same renderer.
        # The cluster crosses tile boundaries and screen edges. Its
        # lifetime changes both the job count and the live atlas size.
        # Explicit drawing metrics select the general particle planner.
        # The simpler fill-only batch would bypass the device entirely.
        rng = random.Random(6981)
        lines = []
        for i in range(count):
            x = rng.choice([-1, 15, 16, 31, 1007, 1887, 1919]) if i % 8 == 0 else rng.randrange(1920)
            y = rng.randrange(1080)
            dx, dy = rng.randrange(-10, 11), rng.randrange(-9, 10)
            extra = i >= count - count // 8
            if extra:
                x, y = 783 + i % 21, 411 + i % 16
            times = '0:00:00.50,0:00:02.00' if extra else '0:00:00.00,0:00:03.00'
            tags = (r'\an7\move(%d,%d,%d,%d,0,3000)\motionblur(270)'
                    r'\1c&H%06X&\1a&H63&\fs1\p1') % (x, y, x+dx, y+dy, rng.getrandbits(24))
            shape = 'm 0 0 l 5 0 5 3 0 3' if extra else 'm 0 0 l 2 0 2 1 0 1'
            lines.append('Dialogue: 0,'+times+',Default,,0,0,0,fx,{'+tags+'}'+shape)
        return (header+'\n'.join(lines)+'\n').encode('utf-8-sig')
    if case == 'corners':
        # Share a pose, but vary subpixel phase, speed, direction and move
        # interval per event. Some have no motion mask on the same frame.
        rng = random.Random(732)
        lines = []
        for i in range(count):
            k = i % 12
            x, y = rng.randrange(-17, 1946), rng.randrange(-20, 1096)
            dx, dy = (0, 0) if i % 5 == 0 else (rng.randrange(-70, 99), rng.randrange(-73, 96))
            transform = ['', r'\t(65,2100,\frz-31)', r'\t(150,2700,\fscx97\fscy76)'][k//4]
            tags = (r'\an%d\move(%d.25,%d.75,%d.25,%d.75,%d,%d)\fad(150,270)\motionblur(180)'
                    r'\fscx%d\1c&H%06X&\3c&H%06X&\4c&H%06X&\1a&H40&\4a&H70&'
                    r'\bord%s\shad%s\blur0.5%s\p1') % (
                        [1, 3, 7, 9][k % 4], x, y, x+dx, y+dy, 10*(i % 18), 2490+i % 500,
                        104+k, rng.getrandbits(24), rng.getrandbits(24), rng.getrandbits(24),
                        k % 3 * .5, [.375, 0, 1.5, 1][k % 4], transform)
            lines.append('Dialogue: 0,0:00:00.00,0:00:03.00,Default,,0,0,0,fx,{'+tags+'}m 0 0 l 3 0 3 2 0 2')
        return (header+'\n'.join(lines)+'\n').encode('utf-8-sig')
    if case in ('programs', 'unique'):
        # Some colours are literal, others depend on their initial value
        # and transform order. Vary anchors, shutter, fades and delays
        # independently even for identical sequences of overrides.
        rng = random.Random(194)
        lines = []
        for i in range(count):
            x, y = rng.randrange(20, 1850), rng.randrange(40, 1040)
            pivot = r'\org(%d,%d)' % (x+5, y-3) if i % 7 == 0 else ''
            primary = i if case == 'unique' else [0xAA02BB, 0x40FEC2, 0x9CE945][i % 3]
            tags = (r'\motionblur(%d)\an%d\move(%d,%d,%d,%d,60,2700)%s\fad(%d,275)'
                    r'\1c&H%06X&\3c&H000F35&\3c&H%06X&\4c&H%06X&\alpha&H38&\3a&H10&'
                    r'\bord1\shad1.5\t(130,2200,\fscx135\1c&H820F61&\frz21)'
                    r'\t(600,2400,\1a&HAA&\1c&HDAF304&)\p1') % (
                        i % 4 * 180, 1+i % 9, x, y, x+50, y-36, pivot, 30+i % 140,
                        primary, rng.getrandbits(24), rng.getrandbits(24))
            end = '03.00' if i % 2 else '02.80'
            lines.append('Dialogue: 0,0:00:00.00,0:00:'+end+',Default,,0,0,0,fx,{'+tags+'}m 0 0 l 4 0 4 3 0 3')
        return (header+'\n'.join(lines)+'\n').encode('utf-8-sig')
    if case == 'switch':
        # A mixed run loses its first line. Next, swap half the entries
        # without changing the count, then seek back into both segments.
        lines = shutter(count).decode('utf-8-sig').splitlines()
        base = len(lines)-count
        lines.insert(base, r'Dialogue: 0,0:00:00.00,0:00:00.60,Default,,0,0,0,,{\an5}Lead')
        for i in range(base+1, len(lines), 2):
            row = lines[i]
            lines[i] = row.replace('0:00:03.00,', '0:00:01.50,')
            lines.append(row.replace('0:00:00.00,', '0:00:01.50,').replace(
                'm 0 0 l 2 0 2 2 0 2 0 0', 'm 0 0 l 2 1 0 3 0 0'))
        return ('\n'.join(lines)+'\n').encode('utf-8-sig')
    if case == 'layer':
        lines = shutter(count).decode('utf-8-sig').splitlines()
        idx = len(lines)-count
        # Two CPU drawing runs sandwich the device run. Ordinary translucent
        # text and paths must stay where they were in the sorted list.
        txt = (r'Dialogue: 0,0:00:00.00,0:00:03.00,Default,,0,0,0,,'
               r'{\an5\pos(960,520)\fs124\bord8\shad6\alpha&H70&}Layers')
        drawing = (r'Dialogue: 0,0:00:00.00,0:00:03.00,Default,,0,0,0,,'
                   r'{\an7\pos(780,400)\clip(900,0,1380,900)\1c&H4400FC&\1a&H95&\p1}'
                   r'm 0 0 l 400 0 400 400 0 400')
        lines.insert(len(lines)-224, drawing)
        lines.insert(idx+184, txt)
        lines.insert(idx, drawing)
        lines.append(txt.replace('520', '632'))
        return ('\n'.join(lines)+'\n').encode('utf-8-sig')
    if case == 'overdraw':
        point = (r'Dialogue: 0,0:00:00.00,0:00:03.00,Default,,0,0,0,fx,'
                 r'{\motionblur(180)\move(100,100,106,106)\shad1\blur0.5\p1}m 0 0 l 2 0 2 2 0 2')
        return (header + (point + '\n') * 8250).encode('utf-8-sig')
    rng = random.Random(4732)
    lines = []
    for i in range(count):
        x, y = rng.randrange(-12, 1930), rng.randrange(-12, 1090)
        dx, dy = rng.randrange(41, 107), rng.randrange(14, 68)
        if i & 1:
            dx = -dx
        if i & 2:
            dy = -dy
        if case == 'axis':
            if i % 3:
                dx = 0
            else:
                dy = 0
        if case == 'crop':
            x, y = x % 647 + 1298, y % 419 + 709
        if case == 'fallback':
            # A deliberately long shutter cannot fit into the device masks.
            dx *= 20
            dy *= 12
        pivot = r'\frz7\t(0,3000,\frz-82\fscy84)' if case in ('spin', 'spinwide', 'spinuhd') else ''
        shape = 'm -1 0 b 2 -1 5 1 3 4 l 0 4' if i % 7 == 2 else 'm 0 0 l 3 0 3 2 0 2'
        if case == 'crop' and i % 103 == 0:
            pivot += r'\t(0,3000,\frz35)'
        alpha = [0, 128, 254, 22, 255][i % 5]
        motion = r'\motionblur(360)' if i % 47 else ''
        border, shadow = [.5, 0, 1][i % 3], [0, 1, .625][i % 3]
        blur = [0, .8, 1.25][i % 3]
        if case == 'cross':
            # One top-edge crossing every 13 lines split the whole batch
            # before the shared size/pivot rules were applied here.
            if i % 13 == 0:
                y, dy = -13, 59
                pivot += r'\an5\fscy107\frz12\t(0,2900,\fscy95\frz-27)'
            elif i % 13 == 1:
                y, dy = 21, -65
                pivot += r'\an4\frz8'
        elif case == 'tiny':
            blur = [.125, .21, .25, .27, .28, .3, .5, .825][i % 8]
        elif case in ('wide', 'spinwide'):
            shape = 'm 0 0 l 8 0 8 7 0 7' if i % 3 else 'm 0 0 l 7 0 9 6 0 6'
            border, shadow, blur = .5, 1, [0, .5, 1][i % 3]
        tags = (r'%s\move(%d.125,%d.75,%d.125,%d.75)\1c&H%06X&\3c&H148DE1&'
                r'\1a&H%02X&\4a&H70&\bord%s\shad%s\blur%s\fad(135,210)'
                r'%s\t(180,2300,\shad1.125\3c&HE90CD2&)\p1') % (
                    motion, x, y, x+dx, y+dy, rng.getrandbits(24), alpha, border, shadow, blur, pivot)
        lines.append('Dialogue: 0,0:00:00.00,0:00:03.00,Default,,0,0,0,fx,{'+tags+'}'+shape)
    return (header+'\n'.join(lines)+'\n').encode('utf-8-sig')


def render(lib, ctx, frame, ms, w, h, fmt, flags):
    # An odd offset, row padding and two sentinel rows catch stray writes.
    pitch = frame.strides[0]
    start = pitch + 7
    rect = (c.c_int * 4)()
    status = lib.vmod_render(ctx, ms, frame.ctypes.data + start, (h-1)*pitch + 4*w,
                             w, h, pitch, fmt, flags, rect)
    assert status == 0, (ms, status, lib.vmod_warning(ctx))
    assert np.all(frame[[0, -1]] == 197)
    assert np.all(frame[1:-1, :7] == 197) and np.all(frame[1:-1, 7+4*w:] == 197)
    return tuple(rect)


def check(clients, name, times, sizes):
    rng = np.random.default_rng(3201)
    for i, ms in enumerate(times):
        w, h = sizes[i % len(sizes)]
        canvas = np.full((h+2, w*4+16), 197, dtype=np.uint8)
        view = canvas[1:-1, 7:7+w*4]
        if i % 3:
            view[:] = rng.integers(256, size=view.shape, dtype=np.uint8)
        else:
            view[:] = (17*i) % 256
        flags = int(i % 5 != 2)
        ref, test = canvas.copy(), canvas
        left = render(*clients[0], ref, ms, w, h, i % 4, flags)
        right = render(*clients[1], test, ms, w, h, i % 4, flags)
        if left != right or not np.array_equal(ref, test):
            where = ref != test
            d = np.abs(ref[where].astype(np.int16)-test[where])
            raise AssertionError((name, ms, w, h, i, left, right,
                                  len(d), d.max(initial=0), np.argwhere(where)[:3]))
    return len(times)


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("library", type=Path)
    p.add_argument("--reference", type=Path)
    p.add_argument("--font", type=Path, default=Path("C:/Windows/Fonts/arial.ttf"))
    p.add_argument("--cases", nargs="+", choices=CASES, default=CASES)
    p.add_argument("--count", type=int, default=5800)
    p.add_argument("--extra", type=int, default=6)
    args = p.parse_args()
    if not 5000 <= args.count <= 65536 or args.extra < 0:
        p.error("use 5000 to 65536 events and a nonnegative number of extra frames")
    font = args.font.read_bytes()
    cpu, dll = bind(args.reference or args.library), bind(args.library)
    checked = total = 0
    with ExitStack() as stack:
        clients = []
        for lib, mode in ((cpu, 0), (dll, 2)):
            ctx = lib.vmod_create()
            assert ctx
            stack.callback(lib.vmod_destroy, ctx)
            assert lib.vmod_set_gpu(ctx, mode) == 0
            assert lib.vmod_add_font(ctx, b"arial.ttf", font, len(font)) == 0
            clients.append((lib, ctx))
        assert dll.vmod_gpu_features(ctx) & 16, "Vulkan particles are unavailable"
        print(dll.vmod_gpu_name(ctx).decode(), flush=True)
        random_times = random.Random(7523)
        for case in args.cases:
            src = scene(case, args.count)
            for lib, handle in clients:
                assert lib.vmod_load(handle, src, len(src)) == 0, case
            sizes = [(1920, 1080)]
            if case in ("large", "spinuhd", "flatuhd"):
                sizes = [(3840, 2160)]
            elif case in ("layer", "crop"):
                sizes = [(1913, 1079)]
            elif case == "patches":
                sizes = [(3840, 2160), (640, 360), (1913, 1079), (4095, 2303), (1283, 725)]
            elif case in ("resize", "corners"):
                sizes = [(1280, 720), (1920, 1080), (3840, 2160), (4097, 1080), (1913, 1079)]
            before = dll.vmod_gpu_passes(ctx)
            times = [400, 400, 400, 400, 800, 0, 1, 60, 155, 400, 1663, 799, 800,
                     801, 2800, 2900, 2999, 3100, 264, 700, 888]
            # A three-step diagonal with a binary32 tie at the third
            # tap. Indices 22 and 32 exercise premultiplied and straight
            # overlays respectively, with video in between.
            if case == 'plain':
                times += [1809] * 12
            times += [random_times.randrange(3000) for _ in range(args.extra)]
            checked += check(clients, case, times, sizes)
            passes = dll.vmod_gpu_passes(ctx) - before
            total += passes
            fails = dll.vmod_gpu_fallbacks(ctx)
            print(case, len(times), "frames,", passes, "dispatches,", fails, "failures", flush=True)
            assert not fails and dll.vmod_gpu_features(ctx) & 16, case
            if case in ("axis", "scale", "flat", "spin", "layer", "resize", "switch", "patches"):
                assert passes > 6, (case, "insufficient GPU activity")
            if case in ("small", "overdraw"):
                assert not passes, (case, "expected CPU fallback")
        # Prime a stable draw order, append a live event and remove it.
        # Rebuild the reference from text to avoid sharing an invalidation
        # error with the packet interface.
        src = shutter(args.count, 270)
        sizes = [(1280, 720)]
        for lib, handle in clients:
            assert lib.vmod_load(handle, src, len(src)) == 0
        checked += check(clients, "fixed", [400, 920, 480, 400], sizes)
        title = rb"{\an7\pos(50,80)\fs120\bord3\1c&H08C2EF&}New line"
        packet = b"60000,5,Default,,0,0,0,," + title
        added = src + b"Dialogue: 5,0:00:00.50,0:00:01.50,Default,,0,0,0,," + title + b"\n"
        assert dll.vmod_push(ctx, packet, len(packet), 500, 1500) == 0
        ref = clients[0][1]
        assert cpu.vmod_load(ref, added, len(added)) == 0
        checked += check(clients, "append", [400, 700, 1499, 1500, 720, 200], sizes)
        assert dll.vmod_discard(ctx, 1500) == 0
        assert cpu.vmod_load(ref, src, len(src)) == 0
        checked += check(clients, "discard", [400, 700, 1499, 1500, 720, 200], sizes)
        assert dll.vmod_gpu_fallbacks(ctx) == 0
        # Destroy or replace an auto device immediately after a cold frame,
        # including a possible asynchronous shader compilation.
        src = shutter(max(17000, args.count), 360)
        for lib, handle in clients:
            assert lib.vmod_load(handle, src, len(src)) == 0
        for mode in (1, 0, 2, 1):
            assert dll.vmod_set_gpu(ctx, mode) == 0
            times = [400] if mode != 2 else [400, 500, 600, 700, 800]
            checked += check(clients, "device", times, [(1920, 1080)])
            assert dll.vmod_gpu_fallbacks(ctx) == 0
            if mode == 2:
                assert dll.vmod_gpu_passes(ctx) >= 8
    print(checked, "pixel and bounds comparisons,", total, "scene dispatches")


if __name__ == "__main__":
    main()
