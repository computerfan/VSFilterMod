"""Replay complete upstream ASS examples with the same fonts on Windows and the Web.

The original GDI comparison and the two optional vector controls are kept
separate from cross-platform checks. No host fonts or raw frames are saved.
"""
import argparse
from contextlib import ExitStack
import json
import os
from pathlib import Path
import subprocess

import numpy as np

from interop import HERE, bind, vector_input
from parity import Dll, web_bundle
from timeline import csri_ticks, digest, visible

SAMPLES = HERE.parents[2] / 'docs/samples'
WIDTH, HEIGHT = 512, 288
# Two replays at the end also exercise the simulation checkpoints.
STEPS = (2, 8, 19, 29, 39, 52, 62, 33, 8, 2)


def sample_fonts():
    families = ('arial arialbd arialbi ariali ariblk segoeui segoeuib seguisb seguibl '
                'consola consolab georgia georgiab')
    files = [Path(os.environ['SystemRoot']) / 'Fonts' / (name + '.ttf') for name in families.split()]
    for path in files:
        if not path.is_file():
            raise FileNotFoundError(path)
    return files


def sources(controls):
    for path in sorted(SAMPLES.rglob('*.ass')):
        name = path.relative_to(SAMPLES).as_posix()
        # Use the same lines for a Git archive (LF) and a Windows checkout.
        yield name, path.read_text(encoding='utf-8-sig'), False
    if controls:
        # Same particle dynamics and timelines, independent of text outlines.
        for name in ('sand.ass', 'splash.ass'):
            script = (SAMPLES / name).read_text(encoding='utf-8-sig')
            yield 'vector/' + name, vector_input(script), True


def timestamps(script):
    def milliseconds(value):
        h, m, s = value.split(':')
        return int(h)*3600000 + int(m)*60000 + round(float(s)*1000)
    events = [tuple(map(milliseconds, line.split(',')[1:3]))
              for line in script.splitlines() if line.startswith('Dialogue:')]
    begin = min(start for start, _ in events)
    end = max(stop for _, stop in events)
    for step in STEPS:
        seconds = (begin + (end-begin)*step/64) / 1000
        yield seconds, csri_ticks(seconds)/10000


def diff(a, b):
    change = np.abs(a.astype(np.int16) - b).max(axis=-1)
    return dict(changed=int(np.count_nonzero(change)), peak=int(change.max()), over4=int((change > 4).sum()))


def context(dll, stack, vulkan):
    ctx = dll.vmod_create()
    assert ctx
    stack.callback(dll.vmod_destroy, ctx)
    for path in sample_fonts():
        data = path.read_bytes()
        assert dll.vmod_add_font(ctx, path.name.encode(), data, len(data)) == 0
    assert dll.vmod_set_default_font(ctx, b'Arial') == 0
    if vulkan:
        assert dll.vmod_set_gpu(ctx, 2) == 0, 'Vulkan unavailable'
    return ctx


def render(dll, ctx, ms):
    rgba = np.empty((HEIGHT, WIDTH, 4), np.uint8)
    rgba[:] = (32, 48, 64, 255)
    assert dll.vmod_render(ctx, ms, rgba.ctypes.data, rgba.nbytes, WIDTH, HEIGHT, 4*WIDTH, 0, 1, None) == 0
    assert not dll.vmod_warning(ctx), dll.vmod_warning(ctx)
    return rgba


def inputs(library, upstream):
    return dict(standalone=digest(library.read_bytes()), upstream=digest(upstream.read_bytes()),
                fonts={path.name: digest(path.read_bytes()) for path in sample_fonts()})


def measure(args):
    original, plugin, native = Dll(args.upstream), Dll(args.plugin), Dll(args.library)
    dll = bind(args.library)
    report = dict(inputs=inputs(args.library, args.upstream), plugin=digest(args.plugin.read_bytes()),
                  width=WIDTH, height=HEIGHT, controls=args.controls, scripts={})
    with ExitStack() as library:
        cpu = context(dll, library, False)
        accel = context(dll, library, True) if args.vulkan else None
        for name, script, control in sources(args.controls):
            data = script.encode()
            frames = []
            report['scripts'][name] = dict(sha256=digest(data), control=control, frames=frames)
            with ExitStack() as tracks:
                def opened(handle, renderer='libass-vmod'):
                    track = handle.open(script.encode('utf-8-sig'), renderer, WIDTH, HEIGHT)
                    tracks.callback(track.close)
                    return track
                a, b, d = opened(original, 'vsfiltermod_textsub'), opened(plugin), opened(native)
                assert dll.vmod_load(cpu, data, len(data)) == 0
                if accel:
                    assert dll.vmod_load(accel, data, len(data)) == 0
                for sec, ms in timestamps(script):
                    ref, plug, actual = (t.draw(sec) for t in (a, b, d))
                    system = actual[:, :, [2, 1, 0, 3]].copy()
                    system[:, :, 3] = 255
                    rgba = render(dll, cpu, ms)
                    row = dict(timeMs=ms, original=visible(ref), system=digest(system), expected=digest(rgba),
                               vsOriginal=diff(ref, actual), adapters=diff(plug, actual), vsFiles=diff(system, rgba))
                    if accel:
                        row['vsGPU'] = diff(rgba, render(dll, accel, ms))
                    frames.append(row)
            matches = sum(r['vsOriginal']['changed'] == 0 for r in frames)
            print(f'{name}: {matches}/{len(frames)} exact CSRI frames vs original', flush=True)
        if accel:
            report['vulkan'] = dict(device=dll.vmod_gpu_name(accel).decode(), passes=dll.vmod_gpu_passes(accel),
                                    fallbacks=dll.vmod_gpu_fallbacks(accel))
            print(report['vulkan'])
    return report


def replay(report, library, upstream):
    if report['inputs'] != inputs(library, upstream):
        raise ValueError('Sample DLL or font hashes changed')
    if (report['width'], report['height']) != (WIDTH, HEIGHT):
        raise ValueError('Sample frame size changed')
    cases = []
    names = set()
    for name, script, control in sources(report['controls']):
        names.add(name)
        src = report['scripts'][name]
        if src['sha256'] != digest(script.encode()) or src['control'] != control:
            raise ValueError('Sample script changed: ' + name)
        for index, (row, (_, ms)) in enumerate(zip(src['frames'], timestamps(script), strict=True)):
            if row['timeMs'] != ms:
                raise ValueError('Sample timestamp changed: ' + name)
            item = dict(name=f'{name}/{index}', timeMs=ms, expected=row['expected'])
            if not index:
                item['script'] = script
            cases.append(item)
    if not cases or names != set(report['scripts']):
        raise ValueError('Sample list changed')
    bundle = web_bundle(cases)
    bundle.update(width=WIDTH, height=HEIGHT)
    return bundle


def check_samples(result, count):
    if result['count'] != count or result['failures']:
        raise AssertionError((result['count'], count, result['failures'][:10]))
    print(f"{result['gpu']} matches {count} sample frames vs native C, "
          f"{result['passes']} GPU passes, {result['fallbacks']} fallbacks", flush=True)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('library', type=Path)
    parser.add_argument('--plugin', type=Path, required=True)
    parser.add_argument('--upstream', type=Path, required=True)
    parser.add_argument('--web', type=Path, required=True)
    parser.add_argument('--report', type=Path, required=True)
    parser.add_argument('--vulkan', action='store_true', help='also compare forced Vulkan and CPU output')
    parser.add_argument('--controls', action='store_true', help='also replay sand and splash with vector input')
    parser.add_argument('--exact', action='store_true', help='require exact GDI matches for text samples too')
    args = parser.parse_args()
    report = measure(args)
    bundle = replay(report, args.library, args.upstream)
    module = ['node', HERE/'parity.mjs', args.web, *sample_fonts()]
    result = report['wasm'] = json.loads(subprocess.check_output(module, input=json.dumps(bundle).encode()))
    args.report.write_text(json.dumps(report, indent=2) + '\n', encoding='utf8')
    check_samples(result, len(bundle['cases']))
    if args.vulkan:
        assert report['vulkan']['passes'] and not report['vulkan']['fallbacks']
    failures = []
    for name, src in report['scripts'].items():
        keys = ['adapters']
        if args.vulkan:
            keys.append('vsGPU')
        if src['control'] or args.exact:
            keys.append('vsOriginal')
        for i, frame in enumerate(src['frames']):
            for key in keys:
                if frame[key]['changed']:
                    failures.append((name, i, key, frame[key]))
        if len({r['expected'] for r in src['frames']}) < 2:
            failures.append((name, 'static or blank'))
    if failures:
        raise AssertionError(failures[:10])


if __name__ == '__main__':
    main()
