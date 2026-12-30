r"""Scale/rotation replay must match a fresh parse, including on backwards seeks.

Set VSFILTERMOD_DLL and run python -B tests/t_text_layout.py.
Build with /DVSFM_DISABLE_TEXT_LAYOUT to exercise the original parser.
"""
import random

import numpy as np

from csri import Dll, Fmt
from head import head


SIZE = (416, 232)
ODD = (513, 289)
FIXED = r'\an5\fs76.25\1a&H18&\pos(211.625,113.375)'
MOVE = r'\an5\fs79\move(185,-9,210,139,0,2600)\~vmoe~curve(y=y+14*sin(720*p))'
SCALE = (r'\t(220,1700,\1a&HC1&\fscx46.25\fscy120.375'
         r'\~vmoe~curve(u=0.5+0.5*sin(370*p+t*0.05);out=0.65*u*u))')
TURN = r'\t(650,2570,1.45,\frz-34.5\fscx147.25\1a&H43&)'
DECL = 'vmoe tag my~pow: on curve; a = 2 in 0.1..10\nvmoe formula my~pow: out = p ^ a\n'
CASES = [
    ('successive fields', FIXED + SCALE + TURN, 'WAQ'),
    ('moving origin', MOVE + r'\org(194.75,131.25)\fax-0.21' + TURN + SCALE, 'AX'),
    ('moving centre', MOVE + r'\t(\fr-21\~vmoe~curve(cos(417*p)))', 'B'),
    ('zero and negative', FIXED + r'\t(220,1700,\fscx-25\fscy0\1a&HFF&)', 'Z'),
    ('overrange', FIXED + r'\fs25\fscy27\t(220,1700,\fscx5300\1a&HFF&\~vmoe~curve(1.6*p-0.2))', 'A'),
    ('small delta', FIXED + r'\fr4\fscx100.00001\t(\frz4.00006\fscx100.00002\1a&HFA&)', 'V'),
    # These require more than the fixed-font, one-run command list.
    ('nested', FIXED + r'\t(0,2600,\t(220,1700,\frz27)\fscx81)', 'AB'),
    ('duplicate field', FIXED + r'\t(0,1900,\fscx65\fscx123\frz43)', 'WA'),
    ('later override', FIXED + SCALE + r'\fscx179\1a&H38&' + TURN, 'Q'),
    ('three steps', FIXED + SCALE + TURN + r'\t(900,1800,\fscy70)', 'WX'),
    ('script curve', FIXED + r'\t(0,1800,\fscx120\~my~pow(2.5))', 'T'),
    ('outline and shadow', FIXED + r'\bord2.5\shad2.375' + SCALE, 'OW'),
    ('words and breaks', FIXED + SCALE, r'A B\N{\fs72\t(0,1800,\frz16)}C'),
    ('HTML', FIXED + TURN, '<i>AB</i>C'),
    ('layout pixels', FIXED + SCALE + TURN, 'AV'),
]


def dialogue(tags, text, n=0):
    return f'Dialogue: {n},0:00:01.00,0:00:04.00,Bare,,0,0,0,,{{{tags}}}{text}\n'


def check(dll, name, data, first, visible):
    reused = dll.open(data, w=SIZE[0], h=SIZE[1])
    start = None
    changed = False
    try:
        # Keep the same stream across resolution changes. A fresh stream
        # always sees this timestamp as its first frame.
        for size, times in [(SIZE, (first, 0, 219, 220, 650, 1699, 1700, 2999, first)),
                            (ODD, (1701, 720, 220, 720)), (SIZE, (first,))]:
            if size != (reused.w, reused.h):
                assert reused.d.csri_request_fmt(reused.p, Fmt(0x102, *size)) == 0
                reused.w, reused.h = size
            for ms in times:
                fresh = dll.open(data, w=size[0], h=size[1])
                t = 1 + ms/1000
                try:
                    expected = fresh.draw(t)
                finally:
                    fresh.close()
                got = reused.draw(t)
                if not np.array_equal(got, expected):
                    y, x, c = np.argwhere(got != expected)[0]
                    raise AssertionError((name, size, ms, x, y, c, got[y,x,c], expected[y,x,c]))
                if start is None:
                    start = got
                if size == SIZE and not np.array_equal(start, got):
                    changed = True
        if visible and not changed:
            raise AssertionError((name, 'no visible change'))
    finally:
        reused.close()
    print('ok', name)


def main():
    dll = Dll()
    rng = random.Random(18776)
    for i, (name, tags, body) in enumerate(CASES):
        extra = DECL if name == 'script curve' else ''
        if name == 'layout pixels':
            extra = 'LayoutResX: 480\nLayoutResY: 340\n'
        data = (head(*SIZE, extra) + dialogue(tags, body)).encode('utf-8-sig')
        check(dll, name, data, rng.randrange(1800, 2980), i < 6)
    # Curved motion can change opacity independently of the shape.
    # Drawings can change scale and pen on separate clocks. Exercise
    # a cold parse against the same stream after seeks and size changes.
    path = 'm -71 0 b -66 -50 48 -34 71 0 47 47 -66 55 -71 0'
    p = (r'\an5\p1\pos(209.375,115.625)\bord1.75\1a&H98&\3a&H30&'
         r'\fscx36\fscy70\1c&H89E5FB&')
    grow = r'\t(0,2750,\fscx141\fscy93\~vmoe~curve(0.5-0.5*cos(360*p)))'
    pen = r'\t(0,2750,\bord11\~vmoe~curve(0.5+0.5*sin(720*p)))'
    ink = r'\t(0,2750,\1a&H00&\3a&HC0&\~vmoe~curve(p))'
    for name, tags, text in [
        ('moving alpha', MOVE+r'\1a&H23&\t(0,2750,\1a&HEF&\~vmoe~curve(p))', 'ABC'),
        ('positioned path', p+grow+pen+ink, path),
        ('one step five fields', p+r'\t(0,2750,\fscx184\fscy145\bord7\1a&HA1&\3a&HCF&\~vmoe~curve(1.4*p-0.21))', path),
        ('late sources', p+grow+r'\3a&H91&\bord-1'+pen+ink, path),
        ('single axis', p.replace(r'\fscy70','')+grow.replace(r'\fscy93','')+pen, path),
        ('absolute time', p+pen+ink.replace('curve(p)', 'curve((now-t)/dur+0.35*p)'), path),
        ('four disjoint steps', p+grow+pen+ink.replace(r'\1a&H00&','')+ink.replace(r'\3a&HC0&',''), path),
        ('overlapping fields', p+pen+grow+grow.replace('141','47'), path),
        ('late pen override', p+grow+pen+ink+r'\bord0.75', path),
        ('second clock', p+grow+pen.replace('0,2750', '170,1100')+ink, path),
        ('multiple transforms', p+pen+grow+r'\bord0.5'+pen, path),
        ('implicit pen', p.replace(r'\bord1.75','')+grow+pen, path),
        ('zero scale', p+r'\t(0,650,\fscx-50\fscy0)\t(650,1800,\fscx140\fscy110)', path),
        ('clip and offset', p+r'\clip(0,64,310,201)\pbo3'+grow+pen, path),
    ]:
        data = (head(*SIZE, '') + dialogue(tags, text)).encode('utf-8-sig')
        check(dll, name, data, 2301, True)
    # Interleave eligible words and fallbacks, including clipping,
    # different scales, different subpixel phases and overlapping ink.
    data = head(*SIZE, '')
    for i in range(8):
        tags = rf'\an5\fs106\pos({51 + i%4*101}.375,{54 + i//4*117}.625)'
        if i%3 == 2:
            tags += r'\clip(6,17,402,211)\bord1.875'
        data += dialogue(tags + (SCALE if i%2 else TURN), 'ABOW'[i%4], i)
    check(dll, 'mixed frame', data.encode('utf-8-sig'), 2851, True)
    # Reverse the relative cost of the jobs without changing paint order.
    # A cold parse has no prior span counts. The cached run may have both
    # large and small allocations, and must still blend in layer order.
    data = head(*SIZE, '')
    for i, text in enumerate(('I', 'WAO', 'A', 'Q', 'AOW', 'B', 'V')):
        x, y = 154 + 19*i, 100 + 8*(i%4)
        tags = rf'\an5\pos({x}.375,{y}.625)\fs{80+i*6}\1c&H{0x241126+i*0x112305:06X}&'
        tags += (SCALE + TURN if i%2 else TURN + SCALE)
        data += dialogue(tags, text, i)
    check(dll, 'ordered animated words', data.encode('utf-8-sig'), 2040, True)


if __name__ == '__main__':
    main()
