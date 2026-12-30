"""Draw every example of the docs and every script in docs/samples with two builds: every byte has to be the same.

    python tests/check_docs.py old.dll new.dll
    python tests/check_docs.py old.dll new.dll --only tags.md

An example of something the older build does not have yet, or draws another way on purpose, is in the list too: look
at what is there. The exit code is 1 when anything differs."""
import argparse
from pathlib import Path
import re
import sys

import numpy as np

from csri import Dll

DOCS = Path(__file__).resolve().parents[1] / 'docs'
HEAD = '''[Script Info]
ScriptType: v4.00+
VmoeASS: 1.1
PlayResX: 960
PlayResY: 270
ScaledBorderAndShadow: yes
%s
[V4+ Styles]
Format: Name, Fontname, Fontsize, PrimaryColour, SecondaryColour, OutlineColour, BackColour, Bold, Italic, Underline, StrikeOut, ScaleX, ScaleY, Spacing, Angle, BorderStyle, Outline, Shadow, Alignment, MarginL, MarginR, MarginV, Encoding
Style: Default,Arial,96,&H00FFFFFF,&H000000FF,&H00302010,&H80000000,-1,0,0,0,100,100,0,0,1,3,2,5,10,10,10,1

[Events]
Format: Layer, Start, End, Style, Name, MarginL, MarginR, MarginV, Effect, Text
'''
EVENT = 'Dialogue: 0,0:00:00.00,0:00:06.00,Default,,0,0,0,,%s\n'


def examples(only):
    """name, script, size and times of each"""
    for page in sorted(DOCS.glob('*.md')):
        if only not in page.name:
            continue
        text, tags = page.read_text(encoding='utf-8'), ''
        for block in re.finditer(r'```ass\n(.*?)```', text, re.S):
            lines = block.group(1).strip().split('\n')
            own = '\n'.join(l for l in lines if l.startswith('vmoe '))
            tags = own or tags  # a tag made in one example is used in those after it
            events = ''.join(l + '\n' if l.startswith('Dialogue:') else EVENT % l
                             for l in lines if l.startswith(('Dialogue:', '{')))
            if own and not events:
                events = ''.join(EVENT % (r'{\frz10\fscx80\~%s()}Words here' % n) for n in re.findall(r'vmoe tag ([\w~]+):', own))
            if events:
                yield '%s:%d' % (page.name, text.count('\n', 0, block.start()) + 1), HEAD % tags + events, (960, 270), (.4, 1.7, 3.1)
    for path in sorted((DOCS / 'samples').glob('*.ass')):
        if only in path.name:
            yield path.name, path.read_text(encoding='utf-8-sig'), (960, 540), (1.2, 2.6)


def main():
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument('before', type=Path)
    p.add_argument('after', type=Path)
    p.add_argument('--only', default='', help='pages and samples with this in their name')
    p.add_argument('--levels', type=int, default=0, help='two frames that differ by no more than this are the same')
    a = p.parse_args()
    if a.before.samefile(a.after):
        p.error('two different builds required')
    dlls = [Dll(str(d)) for d in (a.before, a.after)]
    count = frames = shown = differ = near = 0
    for name, script, (w, h), times in examples(a.only):
        count += 1
        subs = [d.open(script.encode('utf-8-sig'), w=w, h=h) for d in dlls]
        try:
            for when in times:
                old, new = (s.draw(when) for s in subs)
                frames += 1
                shown += bool((old != old[0, 0]).any())
                if not np.array_equal(old, new):
                    off = np.abs(old.astype(int) - new).max(-1)
                    near += off.max() <= a.levels
                    differ += off.max() > a.levels
                    print('%s at %.1f s: %d pixels, by %d levels at most' % (name, when, (off > 0).sum(), off.max()))
        finally:
            for s in subs:
                s.close()
    if not count:
        p.error('nothing has that in its name')
    if a.levels:
        print('%d frames are off by up to %d levels' % (near, a.levels))
    print('examples,frames,frames_that_show_something,frames_that_differ')
    print(count, frames, shown, differ, sep=',')
    return bool(differ)


if __name__ == '__main__':
    sys.exit(main())
