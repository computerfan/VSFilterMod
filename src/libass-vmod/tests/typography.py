"""Measure text rendering independently of the one-scene-per-tag check.

Run on Windows with the original DLL and the fonts listed below. Missing
system fonts are reported, never downloaded. Only the generated fixture
is a portable exactness requirement. Other cases measure real differences.
"""
import argparse
import hashlib
import json
import os
from pathlib import Path
import subprocess
import tempfile

import numpy as np

from interop import HERE, GLYPHS, bind, font
from parity import Dll, W, H, compare, render, web_bundle, web_case


# The additional and variable groups were first measured before the
# weight axis, unprogrammed advances and 16.16 scale changes.
SIZES = (13, 19, 27, 41, 53, 77)
LATIN = 'Ridge 72!'
JAPANESE = '雨の夜 42'
ADDITIONAL = [
    ('Comic Sans MS', 'comic.ttf comicbd.ttf', LATIN),
    ('Georgia', 'georgia.ttf georgiab.ttf', LATIN),
    ('Courier New', 'cour.ttf courbd.ttf', LATIN),
    ('Corbel', 'corbel.ttf corbelb.ttf', LATIN),
    ('Ink Free', 'Inkfree.ttf', LATIN),
    ('Lucida Console', 'lucon.ttf', LATIN),
    ('Microsoft Sans Serif', 'micross.ttf', LATIN),
    ('Impact', 'impact.ttf', LATIN),
    ('DengXian', 'Deng.ttf Dengb.ttf', '山海之间 42'),
    ('MS Mincho', 'msmincho.ttc', JAPANESE),
    ('MS Gothic', 'msgothic.ttc', JAPANESE),
    ('BIZ UDMincho Medium', 'BIZ-UDMinchoM.ttc', JAPANESE),
    ('Yu Gothic', 'YuGothR.ttc YuGothB.ttc', JAPANESE),
    ('UD Digi Kyokasho N', 'UDDigiKyokashoN-R.ttc UDDigiKyokashoN-B.ttc', JAPANESE),
    ('Malgun Gothic', 'malgun.ttf malgunbd.ttf', '별빛 42'),
]
VARIABLE = [
    ('Noto Sans SC', 'NotoSansSC-VF.ttf', '山海之间 42'),
    ('Noto Serif JP', 'NotoSerifJP-VF.ttf', JAPANESE),
]
CJK = [
    ('SimSun', 'simsun.ttc', 'V模字幕123'),
    ('SimHei', 'simhei.ttf', 'V模字幕123'),
    ('KaiTi', 'simkai.ttf', 'V模字幕123'),
    ('FangSong', 'simfang.ttf', 'V模字幕123'),
    ('Microsoft YaHei', 'msyh.ttc msyhbd.ttc', 'V模字幕123'),
    ('Microsoft JhengHei', 'msjh.ttc msjhbd.ttc', 'V模字幕123'),
]
# The first pass on these families uses a separate, frozen revision.
# Once results have been seen, these cases are regressions as well.
UNSEEN_SIZES = (11, 17, 23, 39, 58, 73)
NEW_LATIN = 'Quartz 96?'
NEW_JP = '星と空、96'
HOLDOUT = [
    ('Candara', 'Candara.ttf Candarab.ttf', NEW_LATIN),
    ('Constantia', 'constan.ttf constanb.ttf', NEW_LATIN),
    ('Trebuchet MS', 'trebuc.ttf trebucbd.ttf', NEW_LATIN),
    ('Palatino Linotype', 'pala.ttf palab.ttf', NEW_LATIN),
    ('Ebrima', 'ebrima.ttf ebrimabd.ttf', NEW_LATIN),
    ('Gadugi', 'gadugi.ttf gadugib.ttf', NEW_LATIN),
    ('Lucida Sans Unicode', 'l_10646.ttf', NEW_LATIN),
    ('Sylfaen', 'sylfaen.ttf', NEW_LATIN),
    ('Meiryo', 'meiryo.ttc meiryob.ttc', NEW_JP),
    ('Yu Mincho', 'yumin.ttf yumindb.ttf', NEW_JP),
    ('BIZ UDGothic', 'BIZ-UDGothicR.ttc BIZ-UDGothicB.ttc', NEW_JP),
]
HOLDOUT_VARIABLE = [
    ('Noto Sans JP', 'NotoSansJP-VF.ttf', NEW_JP),
    ('Noto Serif SC', 'NotoSerifSC-VF.ttf', '风过竹林，96'),
    ('Cascadia Code', 'CascadiaCode.ttf', NEW_LATIN),
    ('Bahnschrift', 'bahnschrift.ttf', NEW_LATIN),
    ('Sitka Text', 'SitkaVF.ttf', NEW_LATIN),
    ('Segoe UI Variable', 'SegUIVar.ttf', NEW_LATIN),
]
# Frozen separately from the earlier regression set. Cover scripts,
# supplementary Han characters, a CFF face and real font collections.
SCRIPT_SIZES = (15, 21, 47, 55, 68, 81)
SCRIPTS = [
    ('Franklin Gothic Medium', 'framd.ttf', 'Café 38'),
    ('Gabriola', 'Gabriola.ttf', 'Café 38'),
    ('Segoe Print', 'segoepr.ttf segoeprb.ttf', 'Café 38'),
    ('Segoe Script', 'segoesc.ttf segoescb.ttf', 'Café 38'),
    ('Sans Serif Collection', 'SansSerifCollection.ttf', 'Café 38'),
    ('MiSans', 'MiSans-Regular.otf', '晴雪風雲 38'),
    ('MingLiU-ExtB', 'mingliub.ttc', '𠀀𠮷 38'),
    ('SimSun-ExtB', 'simsunb.ttf', '𠀀𠮷 38'),
    ('SimSun-ExtG', 'SimsunExtG.ttf', '𰻞 38'),
    ('Microsoft Yi Baiti', 'msyi.ttf', 'ꆈꌠ 38'),
    ('Microsoft New Tai Lue', 'ntailu.ttf ntailub.ttf', 'ᦑᦺ 38'),
    ('Microsoft Tai Le', 'taile.ttf taileb.ttf', 'ᥖᥭ 38'),
    ('Microsoft PhagsPa', 'phagspa.ttf phagspab.ttf', 'ꡁꡞ 38'),
    ('Microsoft Himalaya', 'himalaya.ttf', 'བོད 38'),
    ('Javanese Text', 'javatext.ttf', 'ꦧꦱ 38'),
    ('Leelawadee UI', 'LeelawUI.ttf LeelaUIb.ttf', 'หนังสือ 38'),
    ('Myanmar Text', 'mmrtext.ttf mmrtextb.ttf', 'မြန်မာ 38'),
    ('Mongolian Baiti', 'monbaiti.ttf', 'ᠮᠣᠩᠭᠣᠯ 38'),
    ('MV Boli', 'mvboli.ttf', 'ދިވެހި 38'),
    ('Nirmala UI', 'Nirmala.ttc', 'नमस्ते 38'),
]
LATIN_SIZES = (8, 10, 12, 14, 16, 18, 20, 22, 24, 25, 26, 27, 28, 29, 30, 31,
               32, 33, 34, 35, 36, 37, 38, 40, 42, 43, 44, 48, 60, 64, 84, 100, 120, 124)


def sample(text, family, size, bold, extra=''):
    tag = rf'\fn{family}\b{bold}\fs{size}' + extra
    return (rf'{text} {tag}', r'{@\an5\pos(320,135)}' + text, tag)


def batches(group, work):
    root = Path(os.environ['SystemRoot']) / 'Fonts'
    if group == 'generated':
        family = 'Vmod Grid Test'
        data = font.make(family, GLYPHS)
        assert font.load(data)
        path = work / 'grid.ttf'
        path.write_bytes(data)
        yield family, [path], [sample(text, family, size, 1) for text in ('A十I', 'AIIA', '十I', 'A I')
                               for size in (8, 12, 16, 20, 24, 32, 36, 48, 64, 84, 96, 120)]
    elif group == 'postscript':
        family = 'Vmod CFF Test'
        data = font.make(family, GLYPHS, cffs=True)
        assert font.load(data)
        path = work / 'cubic.otf'
        path.write_bytes(data)
        for family, files, text in [(family, [path], 'A十I A'),
                                    ('ROG Fonts', [root / 'ROGFonts-Regular_0.otf'], 'ABC 38')]:
            yield family, files, [sample(text, family, size, bold, extra)
                                  for extra in ('', r'\i1') for bold in (0, 1) for size in SCRIPT_SIZES]
        # Cover both static stem directions and the -21/-20 bottom/top ghosts.
        family = 'Vmod CFF Stems'
        glyphs = GLYPHS[:2] + [
            dict(code=65, adv=183, boxes=[(40, 40, 143, 143)], hstem=(40, 143), vstem=(40, 143)),
            dict(code=66, adv=817, boxes=[(45, 0, 169, 704), (441, 0, 643, 571)],
                 hstem=(21, 0, 571, 704), vstem=(45, 169, 441, 643)),
            dict(code=67, adv=738, boxes=[(30, 21, 698, 703)], hstem=(703, 683), vstem=(30, 698)),
        ]
        data = font.make(family, glyphs, cffs=True, vertical=False)
        assert font.load(data)
        path = work / 'stems.otf'
        path.write_bytes(data)
        yield family, [path], [sample('ABC B', family, size, bold, extra)
                               for size in (17, 31, 73) for bold, extra in [(0, ''), (1, r'\i1')]]
    elif group == 'latin':
        files = [root / file for file in ('arial.ttf', 'arialbd.ttf', 'arialbi.ttf')]
        yield 'Arial', files, [sample('Words', 'Arial', size, bold, effect) for size in LATIN_SIZES
                               for bold, effect in [(0, ''), (1, ''), (1, r'\i1')]]
    else:
        families = {'additional': ADDITIONAL, 'variable': VARIABLE, 'cjk': CJK,
                    'holdout': HOLDOUT, 'holdout-variable': HOLDOUT_VARIABLE, 'scripts': SCRIPTS}[group]
        sizes = {'cjk': (16, 24, 32, 48, 60, 84), 'holdout': UNSEEN_SIZES,
                 'holdout-variable': UNSEEN_SIZES, 'scripts': SCRIPT_SIZES}.get(group, SIZES)
        for family, files, text in families:
            yield family, [root / f for f in files.split()], [
                sample(text, family, size, bold) for bold in (0, 1) for size in sizes]


def render_attached(dll, files, inputs, default_font=None):
    """Use the exact same files as Wasm. CSRI normally selects by system family name."""
    ctx = dll.vmod_create()
    assert ctx
    hashes, failures = {}, {}
    try:
        for path in files:
            data = path.read_bytes()
            assert dll.vmod_add_font(ctx, path.name.encode(), data, len(data)) == 0, path
        if default_font:
            assert dll.vmod_set_default_font(ctx, default_font.encode()) == 0
        pixels = np.empty((H, W, 4), dtype=np.uint8)
        for case in inputs:
            data = case['script'].encode('utf8')
            assert dll.vmod_load(ctx, data, len(data)) == 0, case['name']
            pixels[:] = [32, 48, 64, 255]
            code = dll.vmod_render(ctx, 2200, pixels.ctypes.data, pixels.nbytes, W, H, W * 4, 0, 1, None)
            warning = dll.vmod_warning(ctx)
            empty = not code and not np.any(pixels != [32, 48, 64, 255])
            if code or warning or empty:
                failures[case['name']] = dict(code=code, warning=warning.decode('utf8', 'replace'), empty=empty)
                continue
            hashes[case['name']] = hashlib.sha256(pixels.tobytes()).hexdigest()
    finally:
        dll.vmod_destroy(ctx)
    return hashes, failures


def compare_inputs(stats, api, web, files, inputs, expected, default_font=None):
    attached, failures = render_attached(api, files, inputs, default_font)
    bundle = web_bundle(inputs)
    if default_font:
        bundle['defaultFont'] = default_font
    out = subprocess.check_output(['node', HERE/'parity.mjs', web, *files],
                                  input=json.dumps(bundle).encode())
    results = json.loads(out)
    assert results['count'] == len(inputs)
    failed = {f['name']: f for f in results['failures']}
    for case in inputs:
        key = case['name']
        result = failed.get(key, {})
        digest = result.get('actual', case['expected'])
        stats[key]['webRgbaSha256'] = digest
        stats[key]['attachedRgbaSha256'] = attached.get(key)
        stats[key]['webMatchesNative'] = digest == case['expected']
        stats[key]['webMatchesOriginal'] = digest == expected[key]
        stats[key]['webMatchesAttached'] = key in attached and digest == attached[key]
        stats[key]['systemMatchesAttached'] = key in attached and case['expected'] == attached[key]
        if key in failures:
            stats[key]['nativeError'] = failures[key]
        if result.get('error'):
            stats[key]['webError'] = result['error']
        if result.get('warning'):
            stats[key]['warning'] = result['warning']


def measure(cases, files, upstream, standalone, plugin, web, api, mapper, family, hashes):
    stats, inputs, expected = {}, [], {}
    for name, lines, tag in cases:
        ref = render(upstream, 'vsfiltermod_textsub', lines, tag)
        actual = render(standalone, 'libass-vmod', lines, tag)
        row = stats[name] = compare(ref, actual)
        row['originalCsriSha256'] = hashlib.sha256(ref.astype(np.uint8)).hexdigest()
        row['nativeCsriSha256'] = hashlib.sha256(actual.astype(np.uint8)).hexdigest()
        if plugin:
            row['pluginMatches'] = np.array_equal(actual, render(plugin, 'libass-vmod', lines, tag))
        if web:
            inputs.append(web_case(name, lines, tag, None, actual))
            expected[name] = web_case(name, lines, tag, None, ref)['expected']
    if web:
        compare_inputs(stats, api, web, files, inputs, expected)
        if mapper:
            from font_selection import selected_batches
            selected = {}
            for name, _, tag in cases:
                selected[name] = stats[name]['selection'] = mapper.identify(family, tag, hashes)
            for path, face, subset in selected_batches(mapper, selected, files, inputs):
                compare_inputs(selected, api, web, [path], subset, expected, face)
    return stats


def describe(name, results):
    count = len(results)
    exact = sum(not r['changed'] for r in results)
    changes = sum(r['changed'] for r in results)
    worst = max(r['percent'] for r in results)
    summary = f'{name}: {exact}/{count} native exact, {changes} changed pixels, worst {worst:.4f}%'
    if 'webMatchesNative' in results[0]:
        original = sum(r['webMatchesOriginal'] for r in results)
        native = sum(r['webMatchesNative'] for r in results)
        attached = sum(r['webMatchesAttached'] for r in results)
        summary += (f', Wasm exact {original}/{count} vs original, {native}/{count} vs CSRI, '
                    f'{attached}/{count} vs C with supplied fonts')
    if 'selection' in results[0]:
        picks = [r['selection'] for r in results]
        provided = sum(r['supplied'] for r in picks)
        original = sum(r['webMatchesOriginal'] for r in picks)
        native = sum(r['webMatchesNative'] for r in picks)
        summary += (f', GDI file supplied {provided}/{count}, replay vs original {original}/{count}, '
                    f'replay vs CSRI {native}/{count}')
    print(summary, flush=True)


def check_fallback(mapper, ref, standalone, plugin, api):
    """Use a missing family without assuming the host's locale or fallback."""
    missing = 'Vmod Missing Family 85926'
    for bold in (0, 1):
        name, lines, tag = sample('A 72', missing, 37, bold)
        face = mapper.identify(missing, tag, {})['face']
        explicit = tag.replace(missing, face)
        pairs = [(ref, 'vsfiltermod_textsub'), (standalone, 'libass-vmod')]
        if plugin:
            pairs.append((plugin, 'libass-vmod'))
        for dll, renderer in pairs:
            mapped = render(dll, renderer, lines, tag)
            resolved = render(dll, renderer, lines, explicit)
            if not np.array_equal(mapped, resolved) or not np.any(resolved != [64, 48, 32, 255]):
                raise AssertionError((renderer, 'missing system family', face, bold))
        # A configured family must still win over the host substitute.
        for family in ('Arial', 'Times New Roman'):
            chosen = render(standalone, 'libass-vmod', lines, tag.replace(missing, family))
            item = web_case(name, lines, tag, None, chosen)
            hashes, errors = render_attached(api, [], [item], family)
            if errors or hashes.get(name) != item['expected']:
                raise AssertionError(('explicit default', family, bold, errors))
    print('System substitute and explicit default checks passed')


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('standalone', type=Path)
    parser.add_argument('--upstream', type=Path, required=True)
    parser.add_argument('--plugin', type=Path)
    parser.add_argument('--web', type=Path, help='also compare the Node/Wasm on-video API')
    parser.add_argument('--report', type=Path)
    groups = ['generated', 'latin', 'cjk', 'additional', 'variable', 'holdout', 'holdout-variable']
    parser.add_argument('--group', choices=groups + ['scripts', 'postscript'], action='append',
                        help='repeat to select groups. The scripts and postscript surveys are opt-in')
    parser.add_argument('--strict-web', action='store_true', help='also require system CSRI and Wasm to agree')
    parser.add_argument('--strict-files', action='store_true', help='require C and Wasm to agree with the same files')
    parser.add_argument('--audit-fonts', action='store_true',
                        help='probe the GDI primary font and also replay C/Wasm using that file alone')
    args = parser.parse_args()
    mapper = None
    if args.audit_fonts:
        if not args.web:
            parser.error('--audit-fonts requires --web')
        from font_selection import FontMapper
        mapper = FontMapper()
    if (args.strict_web or args.strict_files) and not args.web:
        parser.error('--strict-web and --strict-files require --web')
    api = bind(args.standalone) if args.web else None
    ref, native = Dll(args.upstream), Dll(args.standalone)
    plugin = Dll(args.plugin) if args.plugin else None
    if mapper:
        check_fallback(mapper, ref, native, plugin, api)
    report, errors = {}, []
    with tempfile.TemporaryDirectory() as folder:
        for group in args.group or groups:
            rows = []
            batch = report[group] = {}
            for family, files, cases in batches(group, Path(folder)):
                missing = [p.name for p in files if not p.is_file()]
                if missing:
                    print(f'Skipping {family}, missing {missing}')
                    batch[family] = dict(missing=missing)
                    continue
                hashes = {p.name: hashlib.sha256(p.read_bytes()).hexdigest() for p in files}
                stats = measure(cases, files, ref, native, plugin, args.web, api, mapper, family, hashes)
                batch[family] = dict(files=hashes, cases=stats)
                rows.extend(stats.values())
                describe(family, list(stats.values()))
                generated = group == 'generated' or (group == 'postscript' and files[0].parent == Path(folder))
                for name, row in stats.items():
                    selected = row.get('selection', {})
                    if (selected.get('webError') or selected.get('nativeError') or selected.get('warning') or
                            (args.strict_files and not selected.get('webMatchesAttached', True)) or
                            not row.get('pluginMatches', True) or (generated and row['changed']) or
                            row.get('warning') or row.get('webError') or row.get('nativeError') or
                            ((args.strict_web or generated) and not row.get('webMatchesNative', True)) or
                            ((args.strict_web or args.strict_files or generated) and
                             not row.get('webMatchesAttached', True))):
                        errors.append((name, row))
            if rows:
                describe(group, rows)
            else:
                errors.append((group, 'No matching fonts'))
    if args.report:
        args.report.write_text(json.dumps(report, ensure_ascii=False, indent=2) + '\n', encoding='utf8')
    if errors:
        raise AssertionError(errors[:10])


if __name__ == '__main__':
    main()
