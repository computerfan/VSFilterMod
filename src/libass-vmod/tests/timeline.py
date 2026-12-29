"""Replay the fixed tag scenes through the same open track at different PTS.

The original Windows CSRI entry accepts seconds and rounds to 100 ns.
Pass the same ticks to the millisecond Wasm API. Keep GDI differences and
cross-backend differences separate, including on blank and repeated frames.
"""
import argparse
from contextlib import ExitStack
import hashlib
import json
from pathlib import Path
import subprocess
import tempfile

import numpy as np

from parity import Dll, W, H, HERE, picture, reference_fonts, scenes, script, web_bundle


# Before, at and after the event boundaries, including a 24000/1001 frame
# interval, sub-millisecond positions and a backwards seek after expiry.
POSITIONS_MS = (999, 1000, 1001, 1000 + 1001/24, 1166.667, 1375, 1499.5,
                2000, 2199.875, 2200, 3417.375, 4025, 4999.875, 5000, 5200,
                2200, 1033.375, 4000, 1000)


def digest(data):
    return hashlib.sha256(data).hexdigest()


def csri_ticks(seconds):
    """Match C++ llround, including negative half ticks."""
    value = abs(seconds * 10000000)
    whole = int(value)
    ticks = whole + (value - whole >= 0.5)
    return -ticks if seconds < 0 else ticks


def visible(frame):
    rgba = frame[:, :, [2, 1, 0, 3]].copy()
    rgba[:, :, 3] = 255
    return digest(rgba)


def inputs(library, upstream):
    return dict(standalone=digest(library.read_bytes()), upstream=digest(upstream.read_bytes()),
                fonts={p.name: digest(p.read_bytes()) for p in reference_fonts()})


def measure(args):
    ref, plugin, dll = Dll(args.upstream), Dll(args.plugin), Dll(args.standalone)
    frames, differences, adapters = [], [], []
    signatures = {}
    if args.font_report:
        fonts = json.loads(args.font_report.read_text(encoding='utf8'))
        for group in fonts.values():
            for family in group.values():
                for label, r in family.get('cases', {}).items():
                    signatures[r['originalCsriSha256'], r['nativeCsriSha256']] = label
    with tempfile.TemporaryDirectory() as directory:
        tile = Path(directory) / '字幕.png'
        tile.write_bytes(picture())
        for name, lines, tag in scenes(tile):
            text = script(lines, tag).encode('utf-8-sig')
            with ExitStack() as opened:
                def track(handle, renderer):
                    sub = handle.open(text, renderer, W, H)
                    opened.callback(sub.close)
                    return sub
                original = track(ref, 'vsfiltermod_textsub')
                candidate = track(plugin, 'libass-vmod')
                standalone = track(dll, 'libass-vmod')
                for index, ms in enumerate(POSITIONS_MS):
                    seconds = ms / 1000
                    ticks = csri_ticks(seconds)
                    key = f'{name}/{index}'
                    a, b, c = (t.draw(seconds) for t in (original, candidate, standalone))
                    if not np.array_equal(b, c):
                        adapters.append(dict(name=key, changed=int(np.any(b != c, axis=-1).sum())))
                    expected = visible(c)
                    item = dict(name=key, timeMs=ticks/10000, expected=expected)
                    if index == 0:
                        item['script'] = script(lines, tag.replace(tile.as_posix(), 'tile.png'))
                    if not np.array_equal(a, c):
                        change = np.abs(a.astype(np.int16) - c).max(axis=-1)
                        event = dict(name=key, changed=int(np.count_nonzero(change)), peak=int(change.max()),
                                     original=visible(a), actual=expected)
                        match = signatures.get((digest(a), digest(c)))
                        if match:
                            event['sameFramesAs'] = match
                        differences.append(event)
                    frames.append(item)
    return dict(inputs=inputs(args.standalone, args.upstream), plugin=digest(args.plugin.read_bytes()),
                positionsMs=POSITIONS_MS, originalDifferences=differences, adapterDifferences=adapters,
                cases=frames)


def replay(report, library, upstream):
    if report['inputs'] != inputs(library, upstream):
        raise ValueError('Timeline DLL or font hashes changed')
    if report['adapterDifferences']:
        raise ValueError('Timeline CSRI adapters disagree')
    bundle = web_bundle(report['cases'])
    tags = list(scenes(Path('tile.png')))
    if (report['positionsMs'] != list(POSITIONS_MS) or
            len(bundle['cases']) != len(tags)*len(POSITIONS_MS)):
        raise ValueError('Unexpected timeline samples')
    for i, item in enumerate(bundle['cases']):
        n, pos = divmod(i, len(POSITIONS_MS))
        name, lines, tag = tags[n]
        ticks = csri_ticks(POSITIONS_MS[pos] / 1000)
        if (item['name'] != f'{name}/{pos}' or item['timeMs'] != ticks/10000 or
                item.get('script') != (None if pos else script(lines, tag))):
            raise ValueError(f'Timeline scene or timestamp changed at sample {i}')
    return bundle


def check_timeline(result, count):
    if result['count'] != count or result['failures']:
        raise AssertionError((result['count'], count, result['failures'][:10]))
    print(f"{result['gpu']} matches {count} libass-vmod timeline frames, "
          f"{result['passes']} GPU passes, {result['fallbacks']} fallbacks", flush=True)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('standalone', type=Path)
    parser.add_argument('--upstream', type=Path, required=True)
    parser.add_argument('--plugin', type=Path, required=True)
    parser.add_argument('--web', type=Path, required=True)
    parser.add_argument('--report', type=Path, required=True)
    parser.add_argument('--font-report', type=Path, help='identify identical pairs of static font frames')
    parser.add_argument('--exact', action='store_true', help='require exact matches with the GDI reference too')
    args = parser.parse_args()
    report = measure(args)
    bundle = web_bundle(report['cases'])
    count = len(bundle['cases'])
    result = json.loads(subprocess.check_output(['node', HERE/'parity.mjs', args.web, *reference_fonts()],
                                                 input=json.dumps(bundle).encode()))
    blank = digest(bytes((32,48,64,255)) * (W*H))
    report['blank'] = sum(c['expected'] == blank for c in report['cases'])
    report['distinct'] = len({c['expected'] for c in report['cases']})
    report['wasm'] = result
    args.report.write_text(json.dumps(report, indent=2, ensure_ascii=False) + '\n', encoding='utf8')
    differences = report['originalDifferences']
    print(f"{count} samples, including {report['blank']} blank frames, {report['distinct']} distinct RGBA hashes")
    print(f'{count - len(differences)}/{count} exact CSRI frames vs original GDI, '
          f'{sum(d["changed"] for d in differences)} changed pixels')
    if report['adapterDifferences']:
        raise AssertionError(report['adapterDifferences'][:10])
    print(f'{count} frames match between the two libass-vmod CSRI adapters')
    check_timeline(result, count)
    if args.exact and differences:
        raise AssertionError(differences[:10])


if __name__ == '__main__':
    main()
