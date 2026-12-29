"""Compare the two Windows CSRI adapters on randomized mixed-tag timelines.

Use the same generator, formulas, picture and seek sequence as mixed.py.
This fast check uses system fonts and preserves all four bytes, including
the fourth byte of BGRx. Run mixed.py separately for Wasm and Vulkan.
"""
import argparse
from contextlib import ExitStack
import json
from pathlib import Path
import sys

from compare_win64 import Comparison, delta, digest, memory, setup
from check_random import PICTURE, draw
from mixed import H, W, MODES, make


def select(args):
    if args.replay:
        with args.replay.open(encoding='utf8') as rows:
            for line in rows:
                row = json.loads(line)
                if any(d[0] for d in row['delta']):
                    yield row['seed'], row['mode'], row['index'], row
    else:
        for mode in args.groups:
            for index in range(args.first, args.first + args.cases):
                yield args.seed, mode, index, None


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument('--sdk', type=Path, required=True)
    p.add_argument('--mainline', type=Path, required=True)
    p.add_argument('--mode', choices=['off', 'auto'], default='off')
    p.add_argument('--seed', type=int, default=1)
    p.add_argument('--first', type=int, default=0)
    p.add_argument('--cases', type=int, default=16, help='number of scripts per group')
    p.add_argument('--groups', nargs='+', choices=MODES, default=MODES)
    p.add_argument('--out', type=Path, required=True)
    p.add_argument('--replay', type=Path, help='repeat the failing scripts from a previous run')
    p.add_argument('--min-commit', type=int, default=1900, help='minimum available commit in MiB')
    p.add_argument('--strict', action='store_true', help='fail if any byte differs')
    p.set_defaults(resolution=f'{W}x{H}', set='random', positive=True, trace=False,
                   high_qos=False, latest=None, plugin=None, prior_sdk=None,
                   fingerprint_font=[], clip_family=None)
    args = p.parse_args()
    if sys.platform != 'win32' or sys.maxsize <= 2**32 or not __debug__:
        p.error('Use 64-bit Python on Windows without -O')
    if args.cases < 1 or args.first < 0 or args.min_commit < 1 or len(args.groups) != len(set(args.groups)):
        p.error('Invalid case range, memory limit or duplicate group')
    if args.replay and args.out.resolve() == args.replay.resolve():
        p.error('Use different paths for input and output')
    args.engines = ['auto' if args.mode == 'auto' else 'cpu', 'sdk']
    setup(args)
    engine = Comparison(args)
    bg = digest(PICTURE)
    totals = dict(cases=0, frames=0, changed=0, rgbPixels=0, peak=0, peakFourth=0)
    with args.out.open('x', encoding='utf8') as log:
        for seed, mode, index, previous in select(args):
            script, times = make(seed, index, mode, False, True)
            data = script.encode('utf-8-sig')
            row = dict(mode=mode, index=index, seed=seed, script=digest(data), times=times,
                       size=[W, H], background=bg)
            if previous and any(previous[k] != v for k, v in row.items()):
                raise ValueError(f'Inputs changed for {seed}/{mode}/{index}')
            with ExitStack() as stack:
                tracks = []
                for key in args.engines:
                    memory(args.min_commit)
                    tr = engine.lib[key].open(data, engine.meta['selected'][key], W, H)
                    stack.callback(tr.close)
                    tracks.append(tr)
                diffs = [delta(draw(tracks[0], t), draw(tracks[1], t)) for t in times]
            row.update(backend=args.mode, sha256=engine.meta['sha256'], delta=diffs)
            print(json.dumps(row, separators=(',', ':')), file=log, flush=True)
            totals['cases'] += 1
            totals['frames'] += len(diffs)
            totals['changed'] += sum(bool(d[0]) for d in diffs)
            totals['rgbPixels'] += sum(d[1] for d in diffs)
            totals['peak'] = max(totals['peak'], max(d[2] for d in diffs))
            totals['peakFourth'] = max(totals['peakFourth'], max(d[3] for d in diffs))
    print(json.dumps(totals))
    return 1 if args.strict and totals['changed'] else 0


if __name__ == '__main__':
    raise SystemExit(main())
