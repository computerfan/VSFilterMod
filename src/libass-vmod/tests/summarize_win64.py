"""Check a pair of computerfan/master CPU / auto runs and write the full per-tag table.

python summarize_win64.py tags-cpu.jsonl tags-auto.jsonl --output results
Inputs are from compare_win64.py --set tags --check-effect --positive.
For the extra effect matrix pass --combinations to both tools. The matrix
also accepts timings without --check-effect. Blank frames still count for
pixel agreement, and cases with no visible output have no speed verdict.
The speed threshold is evaluated on unrounded durations. Pixel differences
are reported independently, including all warm-up frames.
"""
import argparse
import csv
import json
from collections import defaultdict
from pathlib import Path
from statistics import mean, median

import sys

sys.path.insert(0, str(Path(__file__).resolve().parents[3] / 'tests'))
from tag_scenes import scenes


def require(condition, message):
    if not condition:
        raise ValueError(message)


def summarize(path, mode, reference, expected, limit, *, combined=False):
    groups = defaultdict(list)
    common = None
    with path.open(encoding='utf8') as file:
        for line in file:
            row = json.loads(line)
            name = row['name']
            require(row['engines'] == [reference, 'sdk'] and row['mode'] == mode and row['kind'] == 'tags',
                    f'{path} needs --mode {mode} --engines {reference} sdk --set tags')
            require(row['positive'] and not row['trace'], f'{path} needs --positive and no tracing')
            require(row.get('mainlineGpu') == ('auto' if reference == 'auto' else 'cpu'),
                    f'Unexpected mainline GPU setting in {path}')
            meta = {k: row[k] for k in ('sha256', 'fonts', 'width', 'height', 'backgroundSha256', 'highQos')}
            if common is None:
                common = meta
            require(meta == common, f'Build, fonts, resolution or settings changed in {path}')
            groups[name].append(row)
    require(set(groups) == set(expected), f'Unexpected tag set in {path}: {set(groups) ^ set(expected)}')
    rounds = len(groups[expected[0]])
    require(rounds > 0, f'No rounds in {path}')
    details = {}
    for name in expected:
        rows = sorted(groups[name], key=lambda r: r['rep'])
        require([r['rep'] for r in rows] == list(range(rounds)), f'Incomplete or duplicate rounds for {name}')
        first, active = rows[0], rows[0]['active']
        visible = bool(set(active) - set(first['blank']))
        require(active and (visible or combined), f'Blank reference for {name}')
        for r in rows:
            if combined:
                require(r.get('invisible') is (not visible) and
                        visible == bool(set(active) - set(r['blank'])) and
                        (r['theme'], r['target']) == tuple(name.split('/', 1)),
                        f'Inconsistent visibility or combination for {name}')
            require(all(r.get(k) == first.get(k) for k in ('srcSha256', 'tileSha256', 'times', 'active', 'warm')),
                    f'Inconsistent input or timeline for {name}')
            for engine in (reference, 'sdk'):
                require(len(r['ns'][engine]) == len(first['times']) and min(r['ns'][engine]) > 0,
                        f'Missing timing for {engine} on {name}')
        if not combined or 'effectChecks' in first:
            flags = {}
            for engine in (reference, 'sdk'):
                checks = first['effectChecks'][engine]
                require(checks and all(c['repeat'] for c in checks), f'Unstable {engine} replay for {name}')
                flags[engine] = [(c['ms'], bool(c['diff'][0])) for c in checks]
                if not combined:
                    changed = any(value for _, value in flags[engine])
                    require(changed == (name != 'hdr'), f'Unexpected tag-removal result for {engine} on {name}')
            if combined:
                require(flags[reference] == flags['sdk'], f'Inconsistent tag activation for {name}')
        if name == 'hdr':
            require(any(c['diff'][0] for c in first['hdrChecks']['sdk'] if c['ratio'] > 0),
                    'The SDK HDR control was blank')

        def duration(engine):
            return median(mean(r['ns'][engine][i] for i in active) for r in rows)

        baseline, sdk = duration(reference), duration('sdk')
        diffs = [d for r in rows for d in r['diff']['sdk']]
        details[name] = dict(mainline_ms=baseline/1e6, sdk_ms=sdk/1e6, ratio=sdk/baseline if visible else None,
                             within_limit=sdk <= baseline*limit if visible else None, changed_frames=len(diffs),
                             max_pixels=max((d[1] for d in diffs), default=0),
                             max_rgb=max((d[3] for d in diffs), default=0),
                             max_fourth=max((d[4] for d in diffs), default=0))
    timed = {k: v['ratio'] for k, v in details.items() if v['ratio'] is not None}
    require(timed, f'No visible references in {path}')
    ratios = list(timed.values())
    worst = max(timed, key=timed.get)
    summary = dict(rounds=rounds, tags=len(details), no_slower=sum(x <= 1 for x in ratios),
                   within_limit=sum(d['within_limit'] is True for d in details.values()), median_ratio=median(ratios),
                   worst=worst, max_ratio=max(ratios), samples=sum(len(r['times']) for q in groups.values() for r in q),
                   exact_tags=sum(not d['changed_frames'] for d in details.values()),
                   exact_frames=sum(len(r['times']) - len(r['diff']['sdk']) for q in groups.values() for r in q))
    if combined:
        summary['timed'] = len(timed)
    return common, summary, details, {k: (v[0]['srcSha256'], v[0]['times'], v[0]['active']) for k, v in groups.items()}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('cpu', type=Path)
    parser.add_argument('auto', type=Path)
    parser.add_argument('--output', type=Path, required=True)
    parser.add_argument('--limit', type=float, default=1.10, help='maximum SDK/computerfan/master time ratio')
    parser.add_argument('--combinations', action='store_true', help='validate the full --combinations matrix')
    parser.add_argument('--bloom-fades', action='store_true', help='validate the 12 targeted bloom and fade cases')
    parser.add_argument('--strict', action='store_true', help='fail on time overruns or any combination pixel mismatch')
    args = parser.parse_args()
    if args.bloom_fades and not args.combinations:
        parser.error('--bloom-fades requires --combinations')
    require(0 < args.limit < float('inf'), 'Invalid limit')
    names = [n for n, _, _ in scenes(Path('tile.png'))]
    if args.combinations:
        from combined_win64 import combinations
        from compare_win64 import inputs
        cases = inputs(argparse.Namespace(set='tags', positive=True))
        names = [name for name, *_ in combinations(cases, bloom_fades=args.bloom_fades)]
    out = dict(limit=args.limit, modes={})
    rows = {name: dict(tag=name) for name in names}
    previous = None
    passed = True
    for ref, mode in [('cpu', 'off'), ('auto', 'auto')]:
        meta, summary, measures, samples = summarize(getattr(args, ref), mode, ref, names, args.limit,
                                                       combined=args.combinations)
        inputs = (samples, meta['sha256']['sdk'], {k: v for k, v in meta.items() if k != 'sha256'})
        require(previous is None or previous == inputs, 'CPU and auto runs used different SDKs, frames or settings')
        previous = inputs
        out['modes'][ref] = dict(meta=dict(meta, mainlineGpu=ref), summary=summary)
        print(ref, json.dumps(summary))
        for name, info in measures.items():
            if args.combinations and info['changed_frames']:
                print(ref, name, 'changed frames', info['changed_frames'])
                passed = False
            if info['within_limit'] is False:
                print(ref, name, 'ratio', round(info['ratio'], 5))
                passed = False
            rows[name].update({ref+'_'+k: v for k, v in info.items()})
    out['tags'] = list(rows.values())
    args.output.mkdir(parents=True, exist_ok=True)
    stem = 'bloom-fades' if args.bloom_fades else 'combinations' if args.combinations else 'tags'
    (args.output/f'{stem}.json').write_text(json.dumps(out, ensure_ascii=False, indent=2)+'\n', encoding='utf8')
    with (args.output/f'{stem}.csv').open('w', encoding='utf-8-sig', newline='') as f:
        writer = csv.DictWriter(f, fieldnames=list(out['tags'][0]))
        writer.writeheader()
        writer.writerows(out['tags'])
    if args.strict and not passed:
        raise SystemExit(1)


if __name__ == '__main__':
    main()
