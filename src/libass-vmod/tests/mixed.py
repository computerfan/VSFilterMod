"""Compare mixed effects on the upstream test picture, including seeks.

Use the Maker and sampling sequence from tests/check_random.py. By default
keep the original, including obsolete formula declarations. Optionally test
current formula syntax on a separate run. Vector controls replace text
(including inline text formatting) and are reported separately.
Only a failing Web frame crosses back into Python. No font or raw frame
data is written to the report.
"""
import argparse
import base64
from collections import Counter
from contextlib import ExitStack
import json
import os
from pathlib import Path
import random
import re
import subprocess

import numpy as np

from interop import HERE, bind
from head import head
from parity import reference_fonts, web_bundle
from samples import diff
from timeline import csri_ticks, digest
from check_random import Dll, PICTURE, draw
from random_script import DRAWINGS, END, H, Maker, W

MODES = ('mixed', 'masks', 'lens', 'apertures')


def rgba(frame):
    out = frame[:, :, [2, 1, 0, 3]].copy()
    out[:, :, 3] = 255
    return out


BACKGROUND = rgba(PICTURE)


def vectors(script):
    def replace(m):
        tags, text = m.groups()
        if not text or r'\p1' in tags:
            return m[0]
        return tags + r'\p1}' + DRAWINGS[0]
    return re.sub(r'^(Dialogue:[^\n{]+{[^}\n]*)}(.*)$', replace, script, flags=re.M)


def card_script(rng, index, lens):
    """An opaque mask exposes single-bit errors in projective sampling."""
    # Keep the card in view at both narrow and wide angles. Include a
    # moving camera, a warped lens and changes to the radius during playback.
    fov = (39.6, 65, 98, 118, 157, 180, 205, 270, 323, 78, 105, 145)[index % 12]
    if lens in (0, 4):
        fov = min(fov, 123)
    distance = max(110, round(W * 54 / fov))
    cx, cy = W // 2, H // 2
    eye_x = cx + round(rng.uniform(-.4, .4) * distance)
    eye_y = cy + round(rng.uniform(-.1, .1) * distance)
    distortion = ',0.13,-0.04' if index % 4 == 2 else ''
    motion = (rf'\t(0,4800,\fov{fov * .84:.2f})' if index % 5 == 4 else
              rf'\t(0,4800,\cpos({2 * cx - eye_x},{eye_y},-{distance}))')
    camera = (rf'\camera\cpos({eye_x},{eye_y},-{distance})\ctarget({cx},{cy},0)'
              rf'\fov{fov}\lens({lens}{distortion})' + motion)
    origin = rf'\an5\pos({cx},{cy})'
    matte = origin + r'\group(g,hide)\p1'
    tilt = rf'\frx{rng.uniform(-76,76):.2f}\fry{rng.uniform(-76,76):.2f}'
    depth = rf'\z{rng.uniform(-.15,.15) * distance:.2f}'
    face = (origin + r'\mask(g,card)\3d' + tilt + depth +
            r'\t(0,4900,\frz12)\1c&H369FFA&\p1')

    def line(layer, tags, drawing=''):
        return f'Dialogue: {layer},0:00:00.00,0:00:05.00,Bare,,0,0,0,,{{{tags}}}{drawing}\n'

    return (head(W, H, '') + line(0, camera) +
            line(1, matte, 'm 0 0 l 296 0 296 184 0 184') +
            line(2, face, 'm 0 0 l 252 0 252 157 0 157'))


def make(seed, index, mode, control, current_formulas=False):
    rng = random.Random('%d %d' % (seed, index))
    card = mode.startswith('card')
    if card:
        script = card_script(rng, index, int(mode[4:]))
    else:
        script = Maker(rng, **({mode: True} if mode != 'mixed' else {})).script()
    if current_formulas and not card:
        # The generator predates the names in docs/made-tags.md. Make a
        # second input for both DLLs, without changing the original tests.
        for old, new in [('bx/bw, by/bh', 'bx/w, by/h'), ('.2, a*.5)', '.2, body(x,y)*.5)')]:
            if script.count(old) != 1:
                raise ValueError('Check formula declarations in tests/random_script.py')
            script = script.replace(old, new)
    seconds = [rng.uniform(.1, END - .1) for _ in range(4)]
    seconds += [seconds[1], seconds[1] + .04, seconds[0]]
    return (vectors(script) if control else script), seconds


def metric(a, b):
    if np.array_equal(a, b):
        return None
    result = diff(a, b)
    y, x = np.argwhere(np.any(a != b, axis=-1))[0]
    result.update(first=[int(x), int(y)], before=a[y, x].tolist(), after=b[y, x].tolist())
    return result


def context(dll, stack, fonts, gpu):
    ctx = dll.vmod_create()
    assert ctx
    stack.callback(dll.vmod_destroy, ctx)
    for path in fonts:
        blob = path.read_bytes()
        assert not dll.vmod_add_font(ctx, path.name.encode(), blob, len(blob))
    assert not dll.vmod_set_default_font(ctx, b'Arial')
    if gpu:
        assert not dll.vmod_set_gpu(ctx, 2), 'Vulkan unavailable'
    return ctx


def render(dll, ctx, ms):
    out = BACKGROUND.copy()
    assert not dll.vmod_render(ctx, ms, out.ctypes.data, out.nbytes, W, H, 4 * W, 0, 1, None)
    return out, bool(dll.vmod_reads_video(ctx)), dll.vmod_warning(ctx).decode()


def web_batch(web, fonts, cases, frames):
    bundle = web_bundle(cases)
    bundle.update(width=W, height=H, pattern=True, capture=True)
    command = ['node', HERE / 'parity.mjs', web, *fonts]
    result = json.loads(subprocess.check_output(command, input=json.dumps(bundle).encode()))
    assert result['count'] == len(cases) == len(frames)
    for item in result['failures']:
        if 'error' in item:
            raise RuntimeError(item)
        row, expected, reference = frames[item['name']]
        data = np.frombuffer(base64.b64decode(item['rgba']), np.uint8).reshape(H, W, 4)
        assert item['actual'] == digest(data) and item['expected'] == row['expected']
        row['web'] = metric(expected, data)
        if row['web']:
            row['wasm'] = item['actual']
            row['webVsGdi'] = metric(reference, data)
        if item['readsVideo'] != row['readsVideo'] or item['warning'] != row['warning']:
            row['webState'] = dict(readsVideo=item['readsVideo'], warning=item['warning'])
    cases.clear()
    frames.clear()


def mixed_fonts():
    return reference_fonts()[:4] + [Path(os.environ['SystemRoot']) / 'Fonts/simsun.ttc']


def inputs(library, upstream, web):
    return dict(upstream=digest(upstream.read_bytes()), library=digest(library.read_bytes()),
                wasm=digest((web / 'ass-vmod.wasm').read_bytes()),
                fonts={p.name: digest(p.read_bytes()) for p in mixed_fonts()})


def groups(controls, cards=False):
    for control in ([False, True] if controls else [False]):
        for mode in MODES:
            yield control, mode, ('vector/' if control else 'original/') + mode
    if cards:
        for lens in range(5):
            yield True, f'card{lens}', f'vector/card{lens}'


def measure(args):
    original, native = Dll(args.upstream), Dll(args.library)
    dll = bind(args.library)
    fonts = mixed_fonts()
    report = dict(seed=args.seed, first=args.first, cases=args.cases, width=W, height=H,
                  controls=args.controls, cards=args.cards, currentFormulas=args.current_formulas,
                  inputs=inputs(args.library, args.upstream, args.web), groups={})
    with ExitStack() as stack:
        cpu = context(dll, stack, fonts, False)
        gpu = context(dll, stack, fonts, True) if args.vulkan else None
        for control, mode, key in groups(args.controls, args.cards):
            group = report['groups'][key] = []
            batch, frames = [], {}
            for i in range(args.first, args.first + args.cases):
                script, times = make(args.seed, i, mode, control, args.current_formulas)
                source = script.encode()
                assert not dll.vmod_load(cpu, source, len(source))
                if gpu:
                    assert not dll.vmod_load(gpu, source, len(source))
                with ExitStack() as tracks:
                    data = script.encode('utf-8-sig')
                    ref = original.open(data, 'vsfiltermod_textsub', W, H)
                    tracks.callback(ref.close)
                    sub = native.open(data, 'libass-vmod', W, H)
                    tracks.callback(sub.close)
                    for pos, seconds in enumerate(times):
                        name = f'{key}/{i}/{pos}'
                        ms = csri_ticks(seconds) / 10000
                        a, b = draw(ref, seconds), draw(sub, seconds)
                        out, reads, warning = render(dll, cpu, ms)
                        item = dict(name=name, timeMs=ms, expected=digest(out),
                                    readsVideo=reads, warning=warning)
                        reference, system = rgba(a), rgba(b)
                        row = dict(item, blank=np.array_equal(out, BACKGROUND),
                                   gdi=metric(a, b), files=metric(system, out))
                        if row['gdi']:
                            row['visible'] = metric(reference, system)
                        row['filesVsGdi'] = row['webVsGdi'] = metric(reference, out)
                        if not pos:
                            item['script'] = script
                            row['scriptHash'] = digest(source)
                        if gpu:
                            accelerated, read_gpu, warn_gpu = render(dll, gpu, ms)
                            row['gpu'] = metric(out, accelerated)
                            if (reads, warning) != (read_gpu, warn_gpu):
                                row['gpuState'] = dict(readsVideo=read_gpu, warning=warn_gpu)
                        group.append(row)
                        batch.append(item)
                        frames[name] = row, out, reference if row['filesVsGdi'] else out
                # Bound memory even if every Web frame differs.
                if len(batch) >= 70:
                    web_batch(args.web, fonts, batch, frames)
            if batch:
                web_batch(args.web, fonts, batch, frames)
            print(key, len(group), 'frames, differences',
                  {k: sum(bool(r.get(k)) for r in group) for k in ('gdi', 'visible', 'files', 'web', 'webVsGdi')},
                  flush=True)
        if gpu:
            report['vulkan'] = dict(device=dll.vmod_gpu_name(gpu).decode(), passes=dll.vmod_gpu_passes(gpu),
                                    fallbacks=dll.vmod_gpu_fallbacks(gpu))
    return report


def replay(report, library, upstream, web):
    """Recreate the stimuli and compare each browser with Node running the same Wasm.

    Keep native differences in the report, even in a browser-only regression.
    """
    if (report['inputs'] != inputs(library, upstream, web) or
            (report['width'], report['height']) != (W, H)):
        raise ValueError('Mixed image size, binaries or fonts changed')
    cases = []
    first = report['first']
    for control, mode, key in groups(report['controls'], report.get('cards', False)):
        rows = report['groups'][key]
        if len(rows) != 7 * report['cases']:
            raise ValueError('Unexpected frame count for ' + key)
        for i in range(first, first + report['cases']):
            script, times = make(report['seed'], i, mode, control, report['currentFormulas'])
            for j, sec in enumerate(times):
                row = rows[(i-first) * 7 + j]
                name = f'{key}/{i}/{j}'
                if (name != row['name'] or row['timeMs'] != csri_ticks(sec)/10000 or
                        row.get('webState') or bool(row.get('web')) != ('wasm' in row)):
                    raise ValueError('Unexpected mixed frame or state at ' + name)
                item = dict(name=name, timeMs=row['timeMs'], expected=row.get('wasm', row['expected']),
                            warning=row['warning'], readsVideo=row['readsVideo'])
                if j == 0:
                    if digest(script.encode()) != row['scriptHash']:
                        raise ValueError('Mixed script changed at ' + name)
                    item['script'] = script
                cases.append(item)
    if not cases or len(cases) != sum(map(len, report['groups'].values())):
        raise ValueError('Unexpected mixed script count')
    bundle = web_bundle(cases)
    bundle.update(width=W, height=H, pattern=True)
    return bundle


def check_mixed(result, count):
    if result['count'] != count or result['failures']:
        raise AssertionError((result['count'], count, result['failures'][:10]))
    print(f"{result['gpu']} matches {count} mixed frames vs Node/Wasm, "
          f"{result['passes']} GPU passes, {result['fallbacks']} fallbacks", flush=True)


def check(report, args):
    rows = [row for group in report['groups'].values() for row in group]
    assert len(rows) == args.cases * 7 * len(list(groups(args.controls, args.cards)))
    print('Warnings', dict(Counter(r['warning'] for r in rows if r['warning'])))
    print('Cases with no visible change', sum(r['blank'] for r in rows))
    if args.vulkan:
        gpu = report['vulkan']
        print('Vulkan', gpu)
        assert gpu['passes'] and not gpu['fallbacks']
    reject = ['gpu', 'gpuState', 'webState']
    if args.current_formulas:
        reject.append('warning')
    if not args.survey:
        reject.append('web')
    if args.exact:
        reject.extend(('gdi', 'files'))
    for k in ('gdi', 'visible', 'files', 'filesVsGdi', 'gpu', 'web', 'webVsGdi'):
        if k == 'gpu' and not args.vulkan:
            continue
        changed = [r[k] for r in rows if r.get(k)]
        print(f"{k}: {len(rows)-len(changed)}/{len(rows)} exact, "
              f"{sum(d['changed'] for d in changed)} pixels, peak {max((d['peak'] for d in changed), default=0)}")
    failures = [(r['name'], k, r[k]) for r in rows for k in reject if r.get(k)]
    # Both repeated timestamps must be stable despite the intervening seeks.
    for group in report['groups'].values():
        for offset in range(0, len(group), 7):
            for a, b in [(0, 6), (1, 4)]:
                before, after = group[offset + a], group[offset + b]
                for field in ('expected', 'wasm', 'readsVideo', 'warning'):
                    if before.get(field) != after.get(field):
                        failures.append((before['name'], after['name'], field))
    print(f'{len(rows)*2//7} repeated timestamp pairs checked')
    if failures:
        raise AssertionError(failures[:5])


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument('library', type=Path)
    p.add_argument('--upstream', type=Path, required=True)
    p.add_argument('--web', type=Path, required=True)
    p.add_argument('--report', type=Path, required=True)
    p.add_argument('--seed', type=int, default=1)
    p.add_argument('--first', type=int, default=0)
    p.add_argument('--cases', type=int, default=10, help='scripts per mode')
    p.add_argument('--controls', action='store_true', help='also replay with drawings in place of text')
    p.add_argument('--cards', action='store_true', help='include moving card masks under all five lenses')
    p.add_argument('--current-formulas', action='store_true',
                   help='use documented word size and body coverage in both inputs and reject warnings')
    p.add_argument('--vulkan', action='store_true')
    strict = p.add_mutually_exclusive_group()
    strict.add_argument('--exact', action='store_true', help='require original GDI and system-vs-file matches too')
    strict.add_argument('--survey', action='store_true', help='report Web pixel differences without rejecting them')
    args = p.parse_args()
    if args.cases < 1 or args.first < 0:
        p.error('expected a positive case count and a nonnegative first index')
    report = measure(args)
    args.report.write_text(json.dumps(report, ensure_ascii=False, separators=(',', ':')) + '\n', encoding='utf8')
    check(report, args)


if __name__ == '__main__':
    main()
