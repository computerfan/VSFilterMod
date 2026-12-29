"""Build a local, network-free viewer from a typography JSON and fresh renders.

Use the same fonts, DLLs and Wasm as the measurement. No font files, DLLs or
absolute input paths are included in the resulting HTML. With --tags, also
check the fixed tag scenes, keeping them separate from the typography survey.
"""
import argparse
import base64
import hashlib
import json
from pathlib import Path
import struct
import subprocess
import tempfile
import zlib

import numpy as np

from interop import HERE, picture
from parity import Dll, W, H, compare, render, reference_fonts, scenes, web_bundle, web_case
from typography import batches


def digest(data):
    return hashlib.sha256(data).hexdigest()


def png(pixels):
    """Base64 PNG for an opaque RGB image or a single-channel difference map."""
    def chunk(name, data):
        return struct.pack('>I', len(data)) + name + data + struct.pack('>I', zlib.crc32(name + data))

    shape = pixels.shape
    if shape not in ((H, W), (H, W, 3)):
        raise ValueError(shape)
    header = struct.pack('>2I5B', W, H, 8, 0 if pixels.ndim == 2 else 2, 0, 0, 0)
    rows = np.zeros((H, pixels.size // H + 1), np.uint8)
    rows[:, 1:] = pixels.reshape(H, -1)
    data = b'\x89PNG\r\n\x1a\n' + chunk(b'IHDR', header) + chunk(b'IDAT', zlib.compress(rows)) + chunk(b'IEND', b'')
    return base64.b64encode(data).decode('ascii')


def checked(name, expected, actual):
    if expected != actual:
        raise ValueError(f'{name} changed since the measurement: {expected!r} vs {actual!r}')


def compare_images(ref, actual):
    stats = compare(ref, actual)
    if stats['changed']:
        delta = np.abs(ref - actual).max(axis=2)
        stats['map'] = png(delta)
        y, x = np.unravel_index(delta.argmax(), delta.shape)
        stats['point'] = [int(x), int(y)]
    return stats


def capture(web, files, inputs, default_font=None):
    payload = web_bundle(inputs)
    if default_font:
        payload['defaultFont'] = default_font
    payload['capture'] = True
    data = subprocess.check_output(['node', HERE / 'parity.mjs', web, *files],
                                   input=json.dumps(payload).encode())
    result = json.loads(data)
    checked('Node frame count', len(inputs), result['count'])
    failures = {}
    for item in result['failures']:
        key = item['name']
        if item.get('error') or item.get('warning'):
            raise ValueError((key, item.get('error'), item.get('warning')))
        raw = base64.b64decode(item['rgba'], validate=True)
        checked(key, item['actual'], digest(raw))
        rgba = np.frombuffer(raw, np.uint8).reshape((H, W, 4))
        checked(key + ' alpha', True, bool(np.all(rgba[:, :, 3] == 255)))
        failures[key] = rgba[:, :, [2, 1, 0, 3]].astype(np.int16)
    return failures


def record_batch(args, ref_dll, dll, group, family, files, cases, expected, tile=None):
    checked(family + ' cases', set(expected), {name for name, _, _ in cases})
    inputs, entries, reference_hashes = [], [], {}
    for name, lines, tag in cases:
        ref = render(ref_dll, 'vsfiltermod_textsub', lines, tag)
        current = render(dll, 'libass-vmod', lines, tag)
        stats = compare_images(ref, current)
        info = expected[name]
        for field, frame in [('originalCsriSha256', ref), ('nativeCsriSha256', current)]:
            if field in info:
                checked(name + ' ' + field, info[field], digest(frame.astype(np.uint8)))
        for field in ('changed', 'over4', 'peak', 'percent'):
            checked(name + ' ' + field, info[field], stats[field])
        entry = dict(group=group, family=family, name=name, csri=stats,
                     original=png(ref[:, :, 2::-1]))
        if stats['changed']:
            entry['native'] = png(current[:, :, 2::-1])
        web_input = web_case(name, lines, tag, tile, current)
        reference_hashes[name] = web_case(name, lines, tag, tile, ref)['expected']
        entry['dialogue'] = '\n'.join(line for line in web_input['script'].splitlines()
                                      if line.startswith('Dialogue:'))
        inputs.append(web_input)
        if 'webMatchesAttached' in info:
            entry['attached'] = info['webMatchesAttached']
        entries.append(entry)
        # Opaque comparisons ignore the inverse coverage byte in the CSRI frame.
        if stats['changed'] and np.any(ref[:, :, 3] != current[:, :, 3]):
            ref[:, :, 3] = current[:, :, 3] = 255
            visible = compare_images(ref, current)
            if visible != stats:
                entry['visible'] = visible

    def append_web(mismatches, aligned):
        field = 'aligned' if aligned else 'web'
        for (name, lines, tag), entry, item in zip(cases, entries, inputs):
            info = expected[name]['selection'] if aligned else expected[name]
            same = name not in mismatches
            entry[field + 'Same'] = same
            if 'webMatchesNative' in info:
                checked(name + ' Wasm vs native', info['webMatchesNative'], same)
            sha = item['expected']
            if not same:
                ref = render(ref_dll, 'vsfiltermod_textsub', lines, tag)
                checked(name, reference_hashes[name], web_case(name, lines, tag, tile, ref)['expected'])
                ref[:, :, 3] = 255
                wasm = mismatches[name]
                entry[field + 'Image'] = png(wasm[:, :, 2::-1])
                entry[field] = compare_images(ref, wasm)
                sha = digest(wasm[:, :, [2, 1, 0, 3]].astype(np.uint8).tobytes())
            if 'webRgbaSha256' in info:
                checked(name + ' Wasm hash', info['webRgbaSha256'], sha)
                checked(name + ' attached C API', info['webMatchesAttached'], sha == info['attachedRgbaSha256'])
            equal = sha == reference_hashes[name]
            if 'webMatchesOriginal' in info:
                checked(name + ' Wasm vs reference', info['webMatchesOriginal'], equal)
            visible = entry.get(field, entry.get('visible', entry['csri']))
            checked(name + ' visible pixels', equal, not visible['changed'])

    append_web(capture(args.web, files, inputs), False)
    selections = {key: row['selection'] for key, row in expected.items() if 'selection' in row}
    if selections:
        from font_selection import FontMapper, selected_batches
        mapper = FontMapper()
        checked(family + ' audited inputs', set(expected), set(selections))
        mismatches = {}
        hashes = {p.name: digest(p.read_bytes()) for p in files}
        for (name, _, tag), entry in zip(cases, entries):
            selected = selections[name]
            current = mapper.identify(family, tag, hashes)
            for k in ('face', 'sha256', 'nameTableSha256', 'supplied', 'baseWeight',
                      'requestedWeight', 'italic', 'variable', 'bytes'):
                checked(name + ' GDI ' + k, selected[k], current[k])
            entry['selection'] = selected
            entry['files'] = list(hashes)
        for path, face, subset in selected_batches(mapper, selections, files, inputs):
            mismatches.update(capture(args.web, [path], subset, face))
        append_web(mismatches, True)
    return entries


def generate(args, work):
    ref, dll = Dll(args.upstream), Dll(args.standalone)
    data = json.loads(args.report.read_text(encoding='utf8'))
    frames, skipped = [], []
    for group, families in data.items():
        seen = set()
        for family, files, cases in batches(group, work):
            seen.add(family)
            sample = families[family]
            if 'missing' in sample:
                skipped.append(family)
                continue
            checked(family + ' files', sample['files'], {f.name: digest(f.read_bytes()) for f in files})
            frames.extend(record_batch(args, ref, dll, group, family, files, cases, sample['cases']))
        checked(group + ' families', set(families), seen)
        print(group, len(frames), 'total font frames', flush=True)
    if not frames:
        raise ValueError('No font frames')
    if args.tags:
        tile = work / 'tile.png'
        tile.write_bytes(picture())
        tags = json.loads(args.tags.read_text(encoding='utf8'))
        # Direct standalone-to-original statistics equal the plugin's
        # measurements only when the plugin/standalone adapter check passed.
        for name, info in tags.items():
            checked(name + ' adapter', 0, info['adapter']['changed'])
        entries = record_batch(args, ref, dll, 'tags', '', reference_fonts(), list(scenes(tile)),
                               {name: info['gdi'] for name, info in tags.items()}, tile)
        frames.extend(entries)
        print(len(entries), 'tag frames', flush=True)
    print(len(frames), 'frames checked,', sum(not f['webSame'] for f in frames), 'Wasm / system differences')
    return dict(frames=frames, skipped=skipped, width=W, height=H, revision=args.revision,
                upstream=args.reference, report=digest(args.report.read_bytes()))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('standalone', type=Path)
    parser.add_argument('--upstream', type=Path, required=True)
    parser.add_argument('--web', type=Path, required=True)
    parser.add_argument('--report', type=Path, required=True, help='typography.py JSON')
    parser.add_argument('--tags', type=Path, help='optional parity.py JSON')
    parser.add_argument('--output', type=Path, required=True)
    parser.add_argument('--revision', default='', help='label for the libass-vmod build')
    parser.add_argument('--reference', default='', help='label for the original build')
    args = parser.parse_args()
    with tempfile.TemporaryDirectory() as folder:
        payload = generate(args, Path(folder))
    template = (HERE / 'gallery.html').read_text(encoding='utf8')
    encoded = json.dumps(payload, ensure_ascii=False, separators=(',', ':'), allow_nan=False)
    html = template.replace('/*GALLERY_DATA*/', encoded.replace('<', r'\u003c'))
    args.output.write_text(html, encoding='utf8', newline='\n')
    print(args.output, args.output.stat().st_size, 'bytes')


if __name__ == '__main__':
    main()
