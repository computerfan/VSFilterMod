"""Exercise the embedded compute backends with real CSRI renders, including random seeks.
Use --reference to compare with a separate CPU build, or omit it to use the same DLL.
Use --require-device to fail on fallback (on a machine with both runtimes)."""
import argparse
from concurrent.futures import ThreadPoolExecutor
import csv
import io
import os
from pathlib import Path
import random
import re
import subprocess
import sys
import time

from csri import Dll
from head import head
import numpy as np


def script(w, h, count, fine=False):
    rng = random.Random(9643)
    pick = rng.choice
    lines = []
    for i in range(count):
        scale = pick([.5, .999, 2, 4, 12, 24, 39.99, 40] if fine else [40, 64, 309, 1500])
        octaves = pick([1, 2, 3, 4, 5, 6])
        seed = pick([0, 3, 7, -2, 490, 64964, 9])
        warp = pick([0, .25, -.5, 2.4])
        contrast = pick([1, 1.5, 3, 4, 10, 33, 100, 2, 1.32])
        angle = pick([0, 0, 10, 25, -186, 47.2, 180])
        stretch = pick([100, 123, 180, 15, -120, 0, .001, 123.45])
        offset = pick([1, 2, 3.04, -2, 11, 225, -822.123])
        colors = ','.join('&H%08X&' % rng.randrange(2**32) for _ in range(pick([2, 3, 4, 5, 6, 8])))
        params = (f'{scale},.9,{octaves},{seed},{warp},{contrast},{i%2},{i%3==1:d},'
                  f'{angle},{stretch},{offset},{colors}')
        if i == 0:
            params = '360,.42,1,4,.35,1.25,1,0,0,100,0,&HFF5A2E&,&HF65C8B&,&HE04CC8&'
        tags = r'\1noise(%s)\1a&H20&\fad(310,100)' % params
        if i % 4 == 2:
            tags += r'\clip(10,12,%d,%d)' % (w-8, h-3)
        if i % 3 == 1:
            tags += r'\frz6'
        if i % 5 == 2:
            tags += r'\blur2.3\bord5'
        if i % 8 == 1:
            tags += r'\group(noise)'
        draw = r'{\an7\pos(-2,0)%s\p1}m 0 0 l %d 0 %d %d 0 %d' % (tags, w+10, w+10, h+10, h+10)
        def stamp(t):
            return '0:%02d:%02d.00' % divmod(t, 60)
        lines.append(f'Dialogue: 0,{stamp(i)},{stamp(i+1)},Bare,,0,0,0,,{draw}\n')
    return (head(w, h, '') + ''.join(lines)).encode('utf-8-sig')


def run(args):
    w, h = 648, 368
    data = script(w, h, args.cases, args.fine)
    dll = Dll(str(args.dll))
    os.environ['VSFILTERMOD_NOISE_BACKEND'] = 'cpu'
    reference = Dll(str(args.reference)) if args.reference else dll
    ref = reference.open(data, w=w, h=h)
    first = ref.draw(.33)
    if args.global_mode:
        del os.environ['VSFILTERMOD_NOISE_BACKEND']
        os.environ['VSFILTERMOD_GPU_BACKEND'] = args.mode
    else:
        os.environ['VSFILTERMOD_NOISE_BACKEND'] = args.mode
    os.environ['VSFILTERMOD_NOISE_TRACE'] = '1'
    workers = [dll.open(data, w=w, h=h) for _ in range(args.instances)]
    times = [i + t for i in range(args.cases) for t in (.02, .83, .4, .95, .32)]
    random.Random(124).shuffle(times)
    frames = 0
    try:
        with ThreadPoolExecutor(max_workers=len(workers)) as pool:
            for t in [.33] * 7 + times:
                expected = ref.draw(t)
                if t == .33:
                    assert np.array_equal(expected, first)
                for actual in pool.map(lambda s: s.draw(t), workers):
                    if not np.array_equal(actual, expected):
                        delta = np.abs(actual.astype(np.int16) - expected)
                        raise AssertionError(f'{args.mode} t={t}, {np.count_nonzero(delta)} bytes, max={delta.max()}')
                    frames += 1
                if frames == len(workers):
                    # Also test the fast path once initialization has completed.
                    time.sleep(.65)
    finally:
        for inst in workers:
            inst.close()
        ref.close()
    print(frames)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('dll', type=Path)
    parser.add_argument('--reference', type=Path)
    parser.add_argument('--mode', help=argparse.SUPPRESS)
    parser.add_argument('--modes', nargs='+', default=['cpu', 'vulkan', 'opengl', 'auto'])
    parser.add_argument('--cases', type=int, default=24)
    parser.add_argument('--instances', type=int, default=1)
    parser.add_argument('--require-device', action='store_true')
    parser.add_argument('--fine', action='store_true', help='cover small scales across the SIMD boundary')
    parser.add_argument('--global-mode', action='store_true')
    parser.add_argument('--out', type=Path)
    args = parser.parse_args()
    if args.mode:
        return run(args)
    data = io.StringIO()
    report = csv.writer(data, lineterminator='\n')
    report.writerow(['mode', 'instances', 'frames_equal', 'vk_verified', 'gl_verified',
                     'vk_selected', 'gl_selected', 'cpu_selected', 'fallbacks'])
    for mode in args.modes:
        cmd = [sys.executable, '-X', 'utf8', __file__, args.dll,
               '--mode', mode, '--cases', str(args.cases), '--instances', str(args.instances)]
        if args.reference:
            cmd.extend(['--reference', args.reference])
        if args.global_mode:
            cmd.append('--global-mode')
        if args.fine:
            cmd.append('--fine')
        p = subprocess.run(cmd, capture_output=True, encoding='utf-8', errors='replace')
        sys.stderr.write(p.stderr)
        p.check_returncode()
        verified = [p.stderr.count(f'verified backend={i}') for i in (1, 2)]
        selected = [p.stderr.count(f'selected backend={i}') for i in (1, 2, 0)]
        fallbacks = len(re.findall(r'noise (unavailable|fallback|error) ', p.stderr))
        if 'mismatch' in p.stderr:
            raise AssertionError('commissioning mismatch')
        if mode == 'cpu' and 'VSFM noise' in p.stderr:
            raise AssertionError('unexpected device use')
        if args.require_device and mode != 'cpu':
            # A fast Vulkan path can intentionally skip WGL in auto mode.
            required = {'vulkan': 0, 'opengl': 1}.get(mode)
            if (fallbacks or not any(selected[:2]) or
                    (required is not None and not verified[required])):
                raise AssertionError(f'backend not exercised: {mode}')
        report.writerow([mode, args.instances, int(p.stdout), *verified, *selected, fallbacks])
    print(data.getvalue(), end='')
    if args.out:
        args.out.write_text(data.getvalue(), encoding='utf-8')


if __name__ == '__main__':
    main()
