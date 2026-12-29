"""Compare VSFilterMod, the libass-vmod plugin, and its standalone CSRI adapter.

On Windows with Arial and Times New Roman, run:
  python parity.py path/to/VSFilterMod.dll path/to/libass-vmod.dll [--report result.json]
The scenes come from the current tag table test, plus the full-form curve, images,
vertical text, and the expected SDR / Unicode behavior of HDR / charset tags.
"""
import argparse
import base64
import hashlib
import json
import os
import subprocess
from pathlib import Path
import tempfile

import numpy as np
from interop import HERE, picture
from csri import Dll
from tag_scenes import SHOWN, W, H, rows, scenes, script


def render(dll, renderer, lines, tag):
    source = script(lines, tag).encode('utf-8-sig')
    sub = dll.open(source, renderer, W, H)
    try:
        return sub.draw(2.2).astype(np.int16)
    finally:
        sub.close()


def compare(a, b):
    delta = np.abs(a-b).max(axis=-1)
    # Normalize by the visible ink so a small line on a large frame still counts.
    ink = np.abs(a - np.array([64, 48, 32, 255], np.int16)).max(axis=-1).sum()
    assert ink > 0, 'blank reference'
    return dict(changed=int((delta > 0).sum()), over4=int((delta > 4).sum()),
                peak=int(delta.max()), percent=float(100.0*delta.sum()/ink))


def reference_fonts():
    root = Path(os.environ['SystemRoot']) / 'Fonts'
    files = [root / n for n in ('arial.ttf', 'arialbd.ttf', 'arialbi.ttf', 'ariali.ttf', 'timesbd.ttf')]
    for path in files:
        if not path.is_file():
            raise FileNotFoundError(path)
    return files


def web_case(name, lines, tag, png, gdi):
    # CSRI's fourth byte tracks inverse coverage. Opaque video in the
    # public Web API uses 255 regardless of the subtitle coverage.
    rgba = gdi[:, :, [2, 1, 0, 3]].astype(np.uint8)
    rgba[:, :, 3] = 255
    if png is not None:
        tag = tag.replace(png.as_posix(), 'tile.png')
    return dict(name=name, script=script(lines, tag),
                expected=hashlib.sha256(rgba.tobytes()).hexdigest())


def web_bundle(cases):
    return dict(width=W, height=H, cases=cases, picture=base64.b64encode(picture()).decode('ascii'))


def web_reference(upstream):
    dll = Dll(upstream)
    with tempfile.TemporaryDirectory() as work:
        png = Path(work)/'字幕.png'
        png.write_bytes(picture())
        return web_bundle([web_case(name, lines, tag, png, render(dll, 'vsfiltermod_textsub', lines, tag))
                           for name, lines, tag in scenes(png)])


def check_web(result, expected_count):
    assert result['count'] == expected_count and expected_count > 0
    assert not result['failures'], result['failures'][:10]
    print(f"{result['gpu']} matches {expected_count} original on-video frames, "
          f"{result['passes']} GPU passes, {result['fallbacks']} fallbacks", flush=True)


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument('plugin', type=Path)
    p.add_argument('standalone', type=Path)
    p.add_argument('--report', type=Path)
    p.add_argument('--exact', action='store_true', help='require exact CSRI agreement for every tag')
    p.add_argument('--web', type=Path, help='compare the Node/Wasm on-video API using local Windows fonts')
    p.add_argument('--upstream', type=Path,
                   help='also compare both existing renderers against an unmodified upstream DLL')
    args = p.parse_args()
    plugin, standalone = Dll(args.plugin), Dll(args.standalone)
    upstream = Dll(args.upstream) if args.upstream else None
    if upstream:
        assert upstream.d._handle != plugin.d._handle, 'use a separate upstream DLL'
    result, errors, web_cases = {}, [], []
    with tempfile.TemporaryDirectory() as work:
        png = Path(work)/'字幕.png'
        png.write_bytes(picture())
        for name, lines, tag in scenes(png):
            gdi = render(plugin, 'vsfiltermod_textsub', lines, tag)
            vmod = render(plugin, 'libass-vmod', lines, tag)
            native = render(standalone, 'libass-vmod', lines, tag)
            if upstream:
                reference = render(upstream, 'vsfiltermod_textsub', lines, tag)
                vanilla = render(upstream, 'libass_textsub', lines, tag)
                for kind, expected, actual in [
                    ('vsfiltermod_textsub', reference, gdi),
                    ('libass_textsub', vanilla, render(plugin, 'libass_textsub', lines, tag))
                ]:
                    if not np.array_equal(expected, actual):
                        errors.append((name, kind, 'upstream differs', int(np.max(np.abs(expected-actual)))))
                gdi = reference
            if args.web:
                web_cases.append(web_case(name, lines, tag, png, gdi))
            original, adapter = compare(gdi, vmod), compare(vmod, native)
            result[name] = dict(gdi=original, adapter=adapter)
            # Keep the tolerance mode for different font revisions, CPUs
            # and toolchains. Use --exact on the matching reference host.
            if (original['percent'] > 1.0 or adapter['peak'] > 1 or
                    (args.exact and (original['changed'] or adapter['changed']))):
                errors.append((name, original, adapter))
            if SHOWN[name] is None:
                for dll, renderer, frame in [(plugin, 'vsfiltermod_textsub', gdi),
                                              (plugin, 'libass-vmod', vmod), (standalone, 'libass-vmod', native)]:
                    base = render(dll, renderer, lines, '')
                    if np.array_equal(frame, base) != (name in ('fe', 'hdr')):
                        errors.append((name, renderer, 'incorrect effect on Unicode SDR script'))
    assert len(result) == sum(kind != 'Gone' for _, kind, _ in rows)
    if args.report:
        args.report.write_text(json.dumps(result, indent=2)+'\n', encoding='utf8')
    worst = max(result, key=lambda tag: result[tag]['gdi']['percent'])
    print('%d active tags, largest normalized GDI difference %.4f%% (%s), maximum adapter delta %d' %
          (len(result), result[worst]['gdi']['percent'], worst, max(r['adapter']['peak'] for r in result.values())))
    for key, title in [('gdi', 'Plugin vs original'), ('adapter', 'Standalone vs plugin')]:
        failed = [name for name, report in result.items() if report[key]['changed']]
        print(f'{title} matched {len(result) - len(failed)}/{len(result)} scenes exactly')
    if args.web:
        output = subprocess.check_output(['node', HERE/'parity.mjs', args.web, *reference_fonts()],
                                         input=json.dumps(web_bundle(web_cases)).encode())
        check_web(json.loads(output), len(result))
    if errors:
        raise AssertionError(errors)
    if upstream:
        print('Both existing renderers match upstream byte for byte across %d scenes' % len(result))


if __name__ == '__main__':
    main()
