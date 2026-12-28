"""CSRI byte parity, random seeks, coloured backgrounds and worker isolation.

Use --require-device to ensure a tested workload actually ran on Vulkan.
The parent captures the trace directly from the DLL, not from the driver.
"""
import argparse
from concurrent.futures import ThreadPoolExecutor
import ctypes as C
import csv
import os
from pathlib import Path
import random
import re
import subprocess
import sys
import time

import numpy as np
from bench_particles import make, header
from csri import Dll, Fmt, Frame

CASES = ['scale', 'plain', 'layer', 'crop', 'flat', 'axis', 'spin', 'spinwide', 'spinuhd', 'flatuhd', 'cross', 'tiny', 'wide',
         'still', 'large', 'small', 'switch', 'fallback']
BGRA, BGRX = 2, 0x102


def shutter(count, angle=180):
    src = make(count)
    return src.replace(rb'{\move', rb'{\motionblur(%d)\move' % angle) if angle else src


def scene(case, count):
    if case in ('scale', 'large', 'still', 'small'):
        return shutter(825 if case == 'small' else count, 0 if case == 'still' else 360)
    if case == 'plain':
        # Moving, shadowed and blurred drawings with no geometry override.
        src = shutter(count, 270)
        return re.sub(rb'\\t\(\d+,2600,.*?\\p1', rb'\\p1', src)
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


def render(track, ms, j, w, h, fmt):
    # Include row padding and two canary rows in every comparison.
    storage = np.full((h+2, w+11, 4), 197, np.uint8)
    buf = storage[1:h+1, 3:w+3]
    if j % 2:
        buf = buf[::-1]
    buf[:] = (0, 0, 0, 255) if fmt == BGRA else (75, 52, 36, 255)
    if j % 3:
        buf[:, :, 0] = np.arange(w, dtype=np.uint8)
        buf[:, :, 2] = np.arange(h, dtype=np.uint8)[:, None]
        buf[:, :, 3] = j % 256
    f = Frame(fmt)
    f.planes[0], f.strides[0] = buf.ctypes.data, buf.strides[0]
    track.d.csri_render(track.p, C.byref(f), ms*.001)
    assert (np.all(storage[[0, -1]] == 197) and np.all(storage[:, :3] == 197)
            and np.all(storage[:, w+3:] == 197)), 'overwrote row padding'
    return storage


def run(args):
    w, h = ((3840, 2160) if args.case in ('large', 'spinuhd', 'flatuhd') else
            (1913, 1079) if args.case in ('crop', 'layer') else (1920, 1080))
    fmt = BGRA if args.case in ('crop', 'layer', 'axis') else BGRX
    data = scene(args.case, args.count)
    ref_dll = Dll(str(args.reference or args.dll))
    dll = Dll(str(args.dll))
    os.environ.update(VSFILTERMOD_NOISE_BACKEND='cpu', VSFILTERMOD_GPU_BACKEND='cpu',
                      VSFILTERMOD_PARTICLE_BACKEND='cpu', VSFILTERMOD_PARTICLE_TRACE='1')
    ref = ref_dll.open(data, w=w, h=h)
    workers = []
    checked = 0
    stamps = [400]*6+[800, 0, 1, 60, 155, 400, 1663, 799, 800, 801, 2800, 2900, 2999, 3100, 264, 700, 888]
    rng = random.Random(854)
    stamps += [rng.randrange(3000) for _ in range(args.extra)]
    try:
        assert not ref.d.csri_request_fmt(ref.p, Fmt(fmt, w, h))
        first = render(ref, stamps[0], 0, w, h, fmt)
        assert np.ptp(first[1:-1, 3:-8, 1]), 'empty test'
        if args.mode == 'default':
            os.environ.pop('VSFILTERMOD_PARTICLE_BACKEND', None)
            os.environ.pop('VSFILTERMOD_GPU_BACKEND', None)
        elif args.global_mode:
            del os.environ['VSFILTERMOD_PARTICLE_BACKEND']
            os.environ['VSFILTERMOD_GPU_BACKEND'] = args.mode
        else:
            os.environ['VSFILTERMOD_PARTICLE_BACKEND'] = args.mode
        for _ in range(args.instances):
            tr = dll.open(data, w=w, h=h)
            workers.append(tr)
            assert not tr.d.csri_request_fmt(tr.p, Fmt(fmt, w, h))
        with ThreadPoolExecutor(max_workers=args.instances) as pool:
            for j, ms in enumerate(stamps):
                if args.case == 'scale' and j in (16, 29):
                    w, h = (1437, 811) if j == 16 else (1920, 1080)
                    for tr in [ref, *workers]:
                        assert not tr.d.csri_request_fmt(tr.p, Fmt(fmt, w, h))
                    os.environ['VSFILTERMOD_PARTICLE_BACKEND'] = 'cpu'
                    expected = render(ref, ms, j, w, h, fmt)
                    if args.global_mode or args.mode == 'default':
                        del os.environ['VSFILTERMOD_PARTICLE_BACKEND']
                    else:
                        os.environ['VSFILTERMOD_PARTICLE_BACKEND'] = args.mode
                else:
                    expected = first if not j else render(ref, ms, j, w, h, fmt)
                for actual in pool.map(lambda tr: render(tr, ms, j, w, h, fmt), workers):
                    if not np.array_equal(actual, expected):
                        delta = np.abs(actual.astype(np.int16)-expected)
                        raise AssertionError((args.case, j, ms, np.count_nonzero(delta),
                                              delta.max(), np.argwhere(delta)[:4]))
                    checked += 1
                if not j and args.mode != 'cpu' and args.case != 'small':
                    time.sleep(.45)  # startup is deliberately asynchronous
    finally:
        for tr in [*workers, ref]:
            tr.close()
    print(checked)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('dll', type=Path)
    parser.add_argument('--reference', type=Path)
    parser.add_argument('--mode', default='vulkan', choices=['vulkan', 'cpu', 'auto', 'default'])
    parser.add_argument('--global-mode', action='store_true')
    parser.add_argument('--case', choices=CASES, help=argparse.SUPPRESS)
    parser.add_argument('--cases', choices=CASES, nargs='+', default=CASES)
    parser.add_argument('--instances', type=int, default=1)
    parser.add_argument('--count', type=int, default=12500)
    parser.add_argument('--extra', type=int, default=12)
    parser.add_argument('--require-device', action='store_true')
    args = parser.parse_args()
    if args.instances < 1 or args.count < 5000 or args.extra < 0:
        parser.error('need at least one instance, 5000 drawings and a non-negative extra count')
    if args.case:
        return run(args)
    if args.require_device and args.mode != 'cpu' and any(
            c != 'small' and (c != 'still' or args.mode not in ('auto', 'default')) for c in args.cases):
        # Compile the shader set once before timed resize/seek sequences.
        # A cold driver can otherwise spend the whole test compiling, then
        # lose the worker when csri_request_fmt changes the resolution.
        subprocess.run([args.dll.resolve().with_name('VSFilterMod.Particles.exe'), '--probe'],
                       check=True, stdout=sys.stderr, timeout=30)
    writer = csv.writer(sys.stdout, lineterminator='\n')
    writer.writerow(('case', 'mode', 'instances', 'equal', 'direct', 'staged', 'verified',
                     'rendered', 'unsupported', 'errors'))
    for case in args.cases:
        proc = subprocess.run([sys.executable, '-X', 'utf8', __file__, *sys.argv[1:], '--case', case],
                              capture_output=True, encoding='utf-8', errors='replace', timeout=240)
        trace = proc.stderr
        sys.stderr.write(trace)
        proc.check_returncode()
        def hits(key):
            return trace.count('VSFM particles '+key+' ')
        errors = len(re.findall(r'VSFM particles (?:fallback|unavailable|mismatch|allocation) ', trace))
        should_skip = case == 'small' or args.mode == 'cpu' or (case == 'still' and args.mode in ('auto', 'default'))
        if hits('mismatch') or should_skip and hits('launch'):
            raise AssertionError((case, 'incorrect commissioning or unexpected launch'))
        if args.require_device and not should_skip:
            if errors or (case == 'fallback' and not hits('unsupported')):
                raise AssertionError((case, 'expected device or unsupported workload'))
            if case != 'fallback' and (hits('verified') < 3*args.instances or
                                       (args.mode == 'vulkan' and hits('render') < args.instances)):
                raise AssertionError((case, 'device was not exercised'))
        writer.writerow((case, args.mode, args.instances, int(proc.stdout), hits('ready-direct'),
                         hits('ready-staged'), hits('verified'), hits('render'), hits('unsupported'), errors))
        sys.stdout.flush()


if __name__ == '__main__':
    main()
