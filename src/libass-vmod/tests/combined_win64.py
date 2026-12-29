r"""Compare Windows CSRI renderers on combinations of tags and effects.

Run in the same environment as compare_win64.py. The default timeline includes
a backward seek and a repeated timestamp. A removal control changes only the
tag under test. The surrounding effects can mask it, so count activation and
pixel agreement separately. CSRI uses SDR. Test the HDR pass separately with
compare_win64.py --check-effect.

python combined_win64.py --mainline builds --sdk libass-vmod.dll --controls --out mix.jsonl
python combined_win64.py --mainline builds --sdk libass-vmod.dll --replay mix.jsonl --out retry.jsonl
"""
import argparse
import json
import re
import sys
from contextlib import ExitStack
from pathlib import Path
from tempfile import TemporaryDirectory

import numpy as np

sys.path.insert(0, str(Path(__file__).resolve().parents[3] / 'tests'))
from tag_scenes import DEFAULT_THEMES, EFFECTS, applicable, combine, combinations


def replay(path, args):
    # Keep the input geometry, samples and seek order of each failing case.
    # A new DLL is expected; the case definitions must still match.
    failed = {}
    with path.open(encoding='utf8') as rows:
        for line in rows:
            row = json.loads(line)
            if any(diff[0] for diff in row['delta']):
                if row['size'] != [args.width, args.height] or row['times'] != args.times:
                    raise ValueError('Use the original --size and --times when replaying failures')
                failed[row['theme'], row['tag']] = row['script']
    return failed


def compare(engine, src, control):
    from compare_win64 import delta, memory
    args = engine.args
    changes = []
    effect = {name: [] for name in args.engines}
    with ExitStack() as stack:
        tagged = [engine.open_track(name, src, stack)[0] for name in args.engines]
        plain = [engine.open_track(name, control, stack)[0] for name in args.engines] if args.controls else []
        for ms in args.times:
            memory(args.min_commit)
            for render, handle, frame, pixels, _ in tagged + plain:
                np.copyto(pixels, engine.bg)
                render(handle, frame, ms / 1000)
            changes.append(delta(tagged[0][3], tagged[1][3]))
            for name, actual, removed in zip(args.engines, tagged, plain):
                effect[name].append(delta(actual[3], removed[3])[1])
    return changes, effect


def run(args):
    from compare_win64 import Comparison, digest, inputs, picture, setup
    args.width, args.height = map(int, args.resolution.split('x'))
    args.engines = ['auto' if args.mode == 'auto' else 'cpu', 'sdk']
    setup(args)
    engine = Comparison(args)
    scenes = {name: (src, ctrl) for name, src, ctrl, _ in inputs(args)}
    if args.names and set(args.names) - scenes.keys():
        raise ValueError('Unknown tags: ' + ', '.join(sorted(set(args.names) - scenes.keys())))
    failed = replay(args.replay, args) if args.replay else None
    totals = dict(cases=0, frames=0, changed=0, rgbPixels=0, peak=0)
    active = {key: set() for key in args.engines}
    activated = {key: 0 for key in args.engines}
    disagreements = []
    with TemporaryDirectory() as temp, args.out.open('x', encoding='utf8') as log:
        tile = Path(temp) / 'tile.png'
        tile.write_bytes(picture())
        for theme in args.themes:
            for name, (src, ctrl) in scenes.items():
                if args.names and name not in args.names:
                    continue
                if not applicable(theme, name):
                    continue
                if failed is not None and (theme, name) not in failed:
                    continue
                script = combine(src, theme)
                sha = digest(script)
                if failed is not None and sha != failed[theme, name]:
                    raise ValueError(f'Script changed for {theme}/{name}')
                code, control = (data.replace(b'tile.png', tile.as_posix().encode())
                                 for data in (script, combine(ctrl, theme)))
                changes, effect = compare(engine, code, control)
                row = dict(size=[args.width, args.height], mode=args.mode, sha256=engine.meta['sha256'],
                           script=sha, theme=theme, tag=name, times=args.times, delta=changes, effect=effect)
                print(json.dumps(row), file=log, flush=True)
                totals['cases'] += 1
                totals['frames'] += len(changes)
                totals['changed'] += sum(bool(d[0]) for d in changes)
                totals['rgbPixels'] += sum(d[1] for d in changes)
                totals['peak'] = max(totals['peak'], max(d[2] for d in changes))
                for key, counts in effect.items():
                    if any(counts):
                        active[key].add(name)
                        activated[key] += 1
                if args.controls:
                    for i, (a, b) in enumerate(zip(effect[args.engines[0]], effect['sdk'])):
                        if bool(a) != bool(b):
                            disagreements.append((theme, name, i))
    if not totals['cases'] and failed != {}:
        raise ValueError('No matching cases')
    if args.controls:
        totals['activeTags'] = {k: len(v) for k, v in active.items()}
        totals['activeCases'] = activated
        totals['activationMismatches'] = disagreements
    print(json.dumps(totals))
    return 1 if args.strict and (totals['changed'] or totals.get('activationMismatches')) else 0


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('--sdk', type=Path, required=True)
    parser.add_argument('--mainline', type=Path, required=True, help='folder with cpu-x64 and x64 subdirectories')
    parser.add_argument('--size', dest='resolution', default='640x270')
    parser.add_argument('--mode', choices=['off', 'auto'], default='off')
    parser.add_argument('--themes', nargs='+', choices=list(EFFECTS), default=DEFAULT_THEMES)
    parser.add_argument('--names', nargs='+')
    parser.add_argument('--times', nargs='+', type=int, default=[1130, 2200, 3791, 1850, 2200])
    parser.add_argument('--out', type=Path, required=True)
    parser.add_argument('--replay', type=Path, help='select cases with at least one non-exact frame')
    parser.add_argument('--controls', action='store_true', help='also render without the tested tag in both engines')
    parser.add_argument('--strict', action='store_true', help='fail on any pixel difference or mismatch in tag activation')
    parser.add_argument('--min-commit', type=int, default=1900, help='minimum available commit in MiB')
    parser.set_defaults(set='tags', positive=True, trace=False, high_qos=False, latest=None, plugin=None,
                        prior_sdk=None, fingerprint_font=[], clip_family=None)
    args = parser.parse_args()
    if sys.platform != 'win32' or sys.maxsize <= 2**32 or not __debug__:
        parser.error('Use 64-bit Python on Windows without -O')
    if not re.fullmatch(r'[1-9]\d*x[1-9]\d*', args.resolution) or args.min_commit <= 0 or min(args.times) < 0:
        parser.error('Invalid size, time or memory limit')
    if args.replay and args.out.resolve() == args.replay.resolve():
        parser.error('Use different paths for input and output')
    if len(set(args.themes)) != len(args.themes):
        parser.error('Duplicate theme')
    return run(args)


if __name__ == '__main__':
    raise SystemExit(main())
