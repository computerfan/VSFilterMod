"""Compare two native x64 CSRI filters and check every frame, including warm-up.

python tests/bench_render.py main.dll candidate.dll --mode cpu --high-qos > tags.csv
python tests/bench_render.py main.dll candidate.dll --mode auto --high-qos --combinations > mix.csv
"""
import argparse
import csv
import ctypes as C
from contextlib import ExitStack
import os
from pathlib import Path
import random
from statistics import mean, median
import sys
from tempfile import TemporaryDirectory
from time import perf_counter_ns as clock

import numpy as np

from csri import Dll, Frame
from tag_scenes import combinations, picture, tag_inputs


def gradient(w, h):
    bg = np.empty((h, w, 4), dtype=np.uint8)
    x = np.arange(w, dtype=np.int32)[None, :]
    y = np.arange(h, dtype=np.int32)[:, None]
    bg[:, :, 0] = 23 + x*141//w
    bg[:, :, 1] = 35 + y*147//h
    bg[:, :, 2] = 52 + (x+y)*126//(w+h)
    bg[:, :, 3] = 255
    return bg


def measure(dlls, src, bg, warm, frames, idx, rep):
    h, w = bg.shape[:2]
    randomizer = random.Random(8192 + idx*104729 + rep)
    elapsed = [[], []]
    pixels = [np.empty_like(bg) for _ in dlls]
    tracks = [None, None]
    buffers = [Frame(0x102) for _ in dlls]
    visible = False
    different = []
    with ExitStack() as stack:
        first = (idx + rep) % 2
        for k in (first, 1-first):
            tracks[k] = dlls[k].open(src, 'vsfiltermod_textsub', w, h)
            stack.callback(tracks[k].close)
            buffers[k].planes[0] = pixels[k].ctypes.data
            buffers[k].strides[0] = 4*w
        calls = [(t.d.csri_render, t.p, C.pointer(f)) for t, f in zip(tracks, buffers)]
        # Both filters go first once in each pair, in random order.
        order = []
        for i in range(-warm, frames):
            ms = 2200 + round(1000*i/30)
            if i == 0 or not order:
                seq = [0, 1]
                randomizer.shuffle(seq)
                order = [seq, seq[::-1]]
                randomizer.shuffle(order)
            seconds = ms / 1000
            for k in order.pop():
                render, instance, buffer = calls[k]
                np.copyto(pixels[k], bg)
                start = clock()
                render(instance, buffer, seconds)
                elapsed[k].append(clock() - start)
            if not np.array_equal(*pixels):
                different.append(ms)
            if i >= 0 and not visible:
                visible = not np.array_equal(pixels[0], bg)
    return [mean(times[warm:])/1e6 for times in elapsed], visible, different


def activation(dlls, src, control, bg):
    """At each probe compare both tagged frames and both controls."""
    h, w = bg.shape[:2]
    with ExitStack() as stack:
        calls = []
        for data in (src, control):
            for dll in dlls:
                track = dll.open(data, 'vsfiltermod_textsub', w, h)
                stack.callback(track.close)
                dst = np.empty_like(bg)
                frame = Frame(0x102)
                frame.planes[0] = dst.ctypes.data
                frame.strides[0] = w*4
                calls.append((track, frame, dst))
        changed = False
        for ms in (2200, 2700, 3300):
            for track, frame, dst in calls:
                np.copyto(dst, bg)
                track.d.csri_render(track.p, C.byref(frame), ms/1000)
            tagged, candidate, plain, other = (entry[2] for entry in calls)
            if not np.array_equal(tagged, candidate) or not np.array_equal(plain, other):
                raise AssertionError(('control replay differs between builds', ms))
            changed |= not np.array_equal(tagged, plain)
        return changed


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('baseline', type=Path)
    parser.add_argument('candidate', type=Path)
    parser.add_argument('--mode', choices=['cpu', 'auto'], required=True)
    parser.add_argument('--combinations', action='store_true')
    parser.add_argument('--names', nargs='+')
    parser.add_argument('--check-effect', action='store_true',
                        help='replay the single tags with and without each override in SDR')
    parser.add_argument('--rounds', type=int)
    parser.add_argument('--warmup', type=int)
    parser.add_argument('--frames', type=int)
    parser.add_argument('--high-qos', action='store_true',
                        help='opt out of process speed throttling on Windows')
    args = parser.parse_args()
    if args.check_effect and args.combinations:
        parser.error('Other overrides can mask a tag. Check individual tags with --check-effect.')
    for name, default in zip(('rounds', 'warmup', 'frames'),
                             (3, 4, 10) if args.combinations else (7, 6, 36)):
        if getattr(args, name) is None:
            setattr(args, name, default)
    if args.rounds < 1 or not 0 <= args.warmup <= 36 or not 1 <= args.frames <= 84:
        parser.error('Use at least one round, 0..36 warm-up frames and 1..84 timed frames')
    for key in list(os.environ):
        if key.startswith('VSFILTERMOD_'):
            del os.environ[key]
    os.environ['VSFILTERMOD_GPU_BACKEND'] = args.mode
    if args.high_qos:
        kernel = C.WinDLL('kernel32', use_last_error=True)
        kernel.GetCurrentProcess.restype = C.c_void_p
        ctl = (C.c_uint32 * 3)(1, 1, 0)
        process = C.c_void_p(kernel.GetCurrentProcess())
        if not kernel.SetProcessInformation(process, 4, C.byref(ctl), C.sizeof(ctl)):
            raise C.WinError(C.get_last_error())
    dlls = [Dll(p) for p in (args.baseline, args.candidate)]
    if dlls[0].d._handle == dlls[1].d._handle:
        parser.error('Both paths resolved to the same library')
    bg = gradient(1920, 1080)
    cases = combinations(tag_inputs()) if args.combinations else tag_inputs()
    selected = {name: (idx, src, control) for idx, (name, src, control, _) in enumerate(cases)
                if not args.names or name in args.names}
    if not selected or (args.names and set(args.names) != set(selected)):
        parser.error('Empty selection or unknown scene name')
    times = {name: [] for name in selected}
    changes = dict.fromkeys(selected, 0)
    visible = set()
    with TemporaryDirectory() as temp:
        tile = Path(temp) / 'tile.png'
        tile.write_bytes(picture())
        for rep in range(args.rounds):
            names = list(selected)
            random.Random(436 + rep).shuffle(names)
            for name in names:
                idx, src, _ = selected[name]
                src = src.replace(b'tile.png', tile.as_posix().encode())
                pair, active, diff = measure(dlls, src, bg, args.warmup, args.frames, idx, rep)
                times[name].append(pair)
                if active:
                    visible.add(name)
                if diff:
                    changes[name] += len(diff)
                    print(name, 'round', rep+1, 'different at ms', diff, file=sys.stderr)
            print('completed round', rep+1, 'of', args.rounds, file=sys.stderr)
        if args.check_effect:
            checked = 0
            for name, (_, src, control) in selected.items():
                data = [s.replace(b'tile.png', tile.as_posix().encode()) for s in (src, control)]
                try:
                    active = activation(dlls, *data, bg)
                except AssertionError as error:
                    raise AssertionError(name, error.args) from error
                if active != (name != 'hdr'):
                    raise AssertionError((name, 'unexpected SDR activation', active))
                checked += int(active)
            print('active in SDR', checked, 'of', len(selected), file=sys.stderr)
    writer = csv.writer(sys.stdout, lineterminator='\n')
    writer.writerow(('scene', 'baseline_ms', 'candidate_ms', 'ratio', 'different_frames'))
    ratios = []
    for name, runs in times.items():
        before, after = map(median, zip(*runs))
        ratio = after / before if name in visible else ''
        if ratio != '':
            ratios.append(ratio)
        writer.writerow((name, before, after, ratio, changes[name]))
    if ratios:
        print('visible', len(ratios), 'median', median(ratios), 'maximum', max(ratios),
              'within 1.10', sum(r <= 1.10 for r in ratios), file=sys.stderr)
    return int(any(changes.values()))


if __name__ == '__main__':
    raise SystemExit(main())
