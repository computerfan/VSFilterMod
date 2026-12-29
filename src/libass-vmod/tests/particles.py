"""Exercise the native 128-drawing and 512-particle dispatch boundaries.

Draw the same generated paths on video, with and without motion blur.
Compare full CSRI bytes to upstream and displayed Web pixels to native.
"""
import argparse
from contextlib import ExitStack
import json
from pathlib import Path
import subprocess

from parity import Dll, HERE, web_bundle
from timeline import csri_ticks, digest, visible
from mixed import metric
from bench_particles import W, H, make

COUNTS = (127, 128, 511, 512)
TIMES = (400, 2170, 260, 1540, 400)


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument('library', type=Path)
    p.add_argument('--plugin', type=Path, required=True)
    p.add_argument('--upstream', type=Path, required=True)
    p.add_argument('--web', type=Path, required=True)
    p.add_argument('--report', type=Path, required=True)
    args = p.parse_args()
    dlls = [Dll(f) for f in (args.upstream, args.plugin, args.library)]
    report = dict(upstream=digest(args.upstream.read_bytes()), plugin=digest(args.plugin.read_bytes()),
                  library=digest(args.library.read_bytes()), width=W, height=H, groups={})
    blank = digest(bytes((32, 48, 64, 255)) * (W * H))
    bad = []
    for motion in (False, True):
        for n in COUNTS:
            name = ('motion/' if motion else 'plain/') + str(n)
            data = make(n)
            if motion:
                data = data.replace(rb'{\move', rb'{\motionblur(180)\move')
                assert data.count(rb'\motionblur(180)') == n
            cases = []
            group = report['groups'][name] = dict(scriptHash=digest(data), frames=[])
            with ExitStack() as stack:
                tracks = []
                for lib, renderer in zip(dlls, ('vsfiltermod_textsub', 'libass-vmod', 'libass-vmod')):
                    sub = lib.open(data, renderer, W, H)
                    stack.callback(sub.close)
                    tracks.append(sub)
                for j, ms in enumerate(TIMES):
                    ref, plug, native = (track.draw(ms / 1000) for track in tracks)
                    item = dict(name=f'{name}/{j}', timeMs=csri_ticks(ms / 1000) / 10000,
                                expected=visible(native))
                    row = dict(item, gdi=metric(ref, native), adapters=metric(plug, native))
                    if row['gdi'] or row['adapters'] or row['expected'] == blank:
                        bad.append(row)
                    group['frames'].append(row)
                    if j == 0:
                        item['script'] = data.decode('utf-8-sig')
                    cases.append(item)
            assert cases[0]['expected'] == cases[-1]['expected']
            assert len({c['expected'] for c in cases}) == len(TIMES) - 1
            bundle = web_bundle(cases)
            bundle.update(width=W, height=H)
            web = group['wasm'] = json.loads(subprocess.check_output(
                ['node', HERE / 'parity.mjs', args.web], input=json.dumps(bundle).encode()))
            assert web['count'] == len(cases)
            bad.extend(web['failures'])
            print(name, 'differences vs GDI, plugin, Wasm:',
                  *(sum(bool(r[k]) for r in group['frames']) for k in ('gdi', 'adapters')),
                  len(web['failures']), flush=True)
    args.report.write_text(json.dumps(report, indent=2) + '\n', encoding='utf8')
    if bad:
        raise AssertionError(bad[:3])
    print(len(TIMES) * len(COUNTS) * 2, 'exact full HD particle frames')


if __name__ == '__main__':
    main()
