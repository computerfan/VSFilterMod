"""Check the common parser against a Git commit and index every active tag.

Run inside the Git checkout. Supply the fetched computerfan/master commit.
The index links to the upstream parser and gives local source locations.
This checks source and test coverage, not pixel equality or GPU eligibility.
"""
import argparse
from hashlib import sha256
from pathlib import Path
import re
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[3]
sys.path.insert(0, str(ROOT / 'tests'))
from tag_scenes import rows, scenes

SRC = 'src/subtitles/'
RTS = SRC + 'RTS.cpp'
TABLE = SRC + 'TagTable.h'
PRESETS = SRC + 'LayerPresets.h'


def git(*args):
    return subprocess.check_output(['git', '-C', ROOT, *args]).decode('utf-8-sig').replace('\r\n', '\n')


def line(text, needle):
    if text.count(needle) != 1:
        raise ValueError('Expected a single ' + needle)
    return text.count('\n', 0, text.index(needle)) + 1


def parser(text):
    start = text.index("// ---- an override block's tags")
    end = text.index('bool CRenderedTextSubtitle::ParseHtmlTag(', start)
    return text[start:end]


def index(rts, presets):
    # The helpers before ParseSSATag ask for single tags. Only the switch
    # of the parser itself has a case for each.
    body = parser(rts)
    body = body[body.index('bool CRenderedTextSubtitle::ParseSSATag('):]
    shift = rts.count('\n', 0, rts.index(body))
    cases = {}
    for n, source in enumerate(body.splitlines(), shift + 1):
        for name in re.findall(r'\bcase Tag_(\w+):', source):
            if name in cases:
                raise ValueError('Repeated case ' + name)
            cases[name] = n
    if set(cases) != {name for name, _, _ in rows} | {'none'}:
        raise ValueError('Tag table and switch cases disagree')
    # These switch labels do nothing. Dispatch occurs earlier.
    cases['curve'] = line(rts, 'static bool CurveOf(')
    layers = re.findall(r'\bcase tags::Tag_(\w+):', presets)
    for name in layers:
        cases[name] = line(rts, 'if(tag.preset)')
    return cases, set(layers)


def check_presets(before, current, allow_reciprocal):
    if before == current:
        return '图层预设源码也一致。'
    # The Windows Release reference hoists this reciprocal. Portable
    # builds spell it out to retain the same two rounding operations.
    # Validate both complete assignments and the rest of the file.
    assignments = (
        'for(int k = 0; k < 3; k++) v[k] = ((c >> (8 * k)) & 255)',
        'v[3] = (255 - (c >> 24))',
    )
    expected = before
    for prefix in assignments:
        original = prefix + ' / 255.f;'
        if not allow_reciprocal or expected.count(original) != 1:
            raise ValueError(f'Upstream and local tag handling differ in {PRESETS}')
        expected = expected.replace(original, prefix + ' * (1.f / 255);')
    if expected != current:
        raise ValueError(f'Upstream and local tag handling differ in {PRESETS}')
    print('LayerPresets.h differs in the two colour conversions (explicit reciprocal)')
    return ('`LayerPresets.h` 仅有两行颜色换算不同。本地将 `/ 255.f` 写成 '
            '`* (1.f / 255)`，与上游 Windows Release 的舍入顺序对齐。')


def report(reference, allow_reciprocal=False):
    commit = git('rev-parse', '--verify', '--end-of-options', reference + '^{commit}').strip()
    url = f'https://github.com/computerfan/VSFilterMod/blob/{commit}/'
    current = {p: (ROOT / p).read_text(encoding='utf-8-sig') for p in (RTS, TABLE, PRESETS)}
    before = {p: git('show', f'{commit}:{p}') for p in current}
    presets = check_presets(before[PRESETS], current[PRESETS], allow_reciprocal)
    for path in current:
        if path == PRESETS:
            continue
        a, b = before[path], current[path]
        if path == RTS:
            a, b = parser(a), parser(b)
        if a != b:
            raise ValueError(f'Upstream and local tag handling differ in {path}')
    local, layers = index(current[RTS], current[PRESETS])
    remote, _ = index(before[RTS], before[PRESETS])
    tags = {name: tag for name, _, tag in scenes(Path('tile.png'))}
    if set(tags) != {name for name, kind, _ in rows if kind != 'Gone'}:
        raise ValueError('Active tags and fixed test scenes disagree')
    block = parser(current[RTS])
    removed = '、'.join(f'`{n}`' for n, kind, _ in rows if kind == 'Gone')
    lines = [
        '# libass-vmod 标签源码索引', '',
        f'基准为 [computerfan/VSFilterMod]({url}src/subtitles/TagTable.h) 的 `{commit}`。'
        f'共 {len(tags)} 个启用标签。上游标为 Gone 的 {removed} 未计入。', '',
        '本地与主线的 `TagTable.h` 及 `RTS.cpp` 中从标签拆分到 '
        '`ParseSSATag` 函数末尾的源码一致。比较前统一换行并去掉文件头的 BOM。'
        f'{presets}表中行号指向参数处理入口。曲线和图层预设在普通 switch 之前处理。', '',
        f'解析段共 {len(block.splitlines())} 行，SHA-256 为 `{sha256(block.encode()).hexdigest()}`。', '',
        '样例取自 `tests/tag_scenes.py`。本地行号相对 `src/subtitles/`。'
        '图片样例用 `tile.png`，曲线用完整写法。像素比较另见标签和时间轴报告。', '',
        '| 标签 | 固定测试参数 | 原版入口 | 本地入口 |',
        '| --- | --- | --- | --- |'
    ]
    for name, kind, _ in rows:
        if kind == 'Gone':
            continue
        location = f'`RTS.cpp:{local[name]}`'
        if name in layers:
            point = line(current[PRESETS], f'case tags::Tag_{name}:')
            location += f' → `LayerPresets.h:{point}`'
        tag = tags[name].replace('|', '&#124;')
        lines.append(f'| `\\{name}` | `{tag}` | [RTS.cpp:{remote[name]}]({url}{RTS}#L{remote[name]}) | {location} |')
    print(f'{len(tags)} active tags, {len(layers)} preset dispatches, {len(block.splitlines())} matching parser lines')
    return '\n'.join(lines) + '\n'


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument('reference', help='local reference or SHA of computerfan/master')
    p.add_argument('--preset-reciprocal', action='store_true',
                   help='allow and report the two explicit reciprocals in preset colour conversion')
    p.add_argument('--output', type=Path, help='write a Markdown index')
    args = p.parse_args()
    content = report(args.reference, args.preset_reciprocal)
    if args.output:
        args.output.write_text(content, encoding='utf8', newline='\n')


if __name__ == '__main__':
    main()
