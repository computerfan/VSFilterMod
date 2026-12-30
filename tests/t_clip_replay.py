r"""Animated rectangles and pulse curves must match a fresh parse at every requested time.

Set VSFILTERMOD_DLL to the candidate and run python -B tests/t_clip_replay.py.
Use /DVSFM_DISABLE_CLIP_REPLAY to build the dispatcher's fallback.
"""
import numpy as np
from csri import Dll
from head import head


SIZE = (540, 300)
STATIC = r'\an5\fs152\1c&HFEC654&\pos(270,145)'
BASE = r'\clip(0,70,141,214)'
CURVE = r'\~vmoe~curve(p<0.5?4*p^3:1-4*(1-p)^3)'
ONE = rf'\t(110,1530,\clip(8,15,531,269){CURVE})'
FOUR = (rf'\t(0,470,\clip(0,70,534,214){CURVE})'
        rf'\t(470,850,\clip(0,28,534,245){CURVE})'
        rf'\t(1920,2230,\clip(0,70,534,214){CURVE})'
        rf'\t(2230,2750,\clip(0,70,141,214){CURVE})')
MOVE = r'\an7\fs136\fad(110,0)\move(5,30,116,85,0,1800)\~vmoe~curve(1-(1-p)^4)'
PATH = 'm 0 0 l 48 0 48 52 0 52'
PULSE = (r'\an7\p1\move(21,37,434,211,0,3000)\~vmoe~curve(x=x+9*sin(720*p);y=y+5*cos(180*p))'
         r'\1c&HB66A23&\alpha&HFF&\t(0,3000,\alpha&H32&\~vmoe~curve(clamp(3*p,0,1)*(1-p^2)))')
CASES = [
    ('moving pulse', PULSE, PATH),
    ('primary pulse', PULSE.replace(r'\alpha', r'\1a'), PATH),
    ('mixed alpha fields', PULSE.replace(r'\alpha', r'\1a', 1), PATH),
    ('stationary grid', r'\an7\p1\pos(26.5,0)\1a&HFF&\t(0,3000,\1a&H00&\~vmoe~curve(0.12*easeout(10*p,3)*(1-easein(6*p-5,3))))',
     'm 0 0 l 1 0 1 300 0 300'),
    ('pulse and outline', PULSE + r'\bord3\3a&H60&', PATH),
    ('pulse and paint', PULSE + r'\t(0,2600,\1c&H11EE67&)', PATH),
    ('single', STATIC + BASE + ONE, 'WEFT'),
    ('four steps', STATIC + BASE + FOUR, 'WEFT'),
    ('coincident endpoints', STATIC + BASE + r'\t(700,700,\clip(33,20,505,279)\~vmoe~curve(p^2))', 'EDGE'),
    ('coincident spans', STATIC + BASE + r'\t(0,1800,\clip(15,40,450,230)\~vmoe~curve(p^3))'
     r'\t(0,1800,2,\iclip(130,17,310,205))', 'EDGE'),
    ('implicit duration', STATIC + r'\t(\~vmoe~curve(1-p)\clip(30,55,140,215))', 'EDGE'),
    ('live time', STATIC + BASE + r'\t(180,620,\clip(0,15,540,270)\~vmoe~curve(0.4*p+0.6*t/dur))', 'WEFT'),
    ('move and clip', MOVE + BASE + ONE + r'\1c&H2AF4CF&\1a&H39&', 'EDGE'),
    ('moving outline', MOVE + r'\bord8\1a&HFF&' + BASE + FOUR + r'\3c&H7744FA&', 'EDGE'),
    ('real HTML', STATIC + BASE + FOUR, '<font color="#0088CC">WEFT</font>'),
    ('other transform', STATIC + BASE + ONE + r'\t(0,1300,\frz27)', 'WEFT'),
    ('paint and clip', STATIC + BASE + r'\t(0,1200,\clip(0,44,520,201)\1c&H00BEEF&' + CURVE + ')', 'WEFT'),
    ('later static clip', STATIC + BASE + FOUR + r'\clip(115,10,421,222)', 'EDGE'),
    ('script curve', STATIC + BASE + r'\t(0,2100,\clip(0,10,540,266)\~my~pow(3))', 'WEFT'),
]

TIMES = (1.25, 1.47, 1.70, 1.85, 2.60, 3.23, 3.75, 1.0, 1.699, 2.21, 1.70, 1.70, 4.31)
DECL = 'vmoe tag my~pow: on curve; a = 2 in 0.1..10\nvmoe formula my~pow: out = p ^ a\n'
# Some neighbouring drawings use one pulse. Others change exactly one
# input to its evaluation, including event-relative time and duration.
lines = []
for i in range(24):
    case = (i // 2) % 10
    start = '1.08' if case == 1 else '1.00'
    end = '4.91' if case == 2 else '5.00'
    lo, hi = (210 if case == 3 else 0), (2220 if case == 4 else 3000)
    a, b = (157 if case == 5 else 255), (83 if case == 6 else 0)
    formula = ['p*p', '1-p', 'sin(180*p)', '0.2+0.5*p'][max(0, case-6)]
    x, y = 14 + (i % 8) * 65, 14 + (i // 8) * 76
    tags = (rf'\an7\p1\move({x},{y},{x+9},{y+5},0,3000)\1c&HB66A23&\alpha&H{a:02X}&'
            rf'\t({lo},{hi},\alpha&H{b:02X}&\~vmoe~curve({formula}))')
    lines.append(rf'Dialogue: {i+1},0:00:0{start},0:00:0{end},Bare,,0,0,0,,{{{tags}}}{PATH}')
CASES.append(('mixed pulses', PULSE, PATH + '\n' + '\n'.join(lines)))

dll = Dll()
tested = 0
for name, tags, body in CASES:
    event = 'Dialogue: 0,0:00:01.00,0:00:05.00,Bare,,0,0,0,,{' + tags + '}' + body + '\n'
    data = (head(*SIZE, DECL if name == 'script curve' else '') + event).encode('utf-8-sig')
    for w, h in (SIZE, (783, 449)):
        reused = dll.open(data, w=w, h=h)
        first = None
        changed = False
        try:
            for t in TIMES:
                fresh = dll.open(data, w=w, h=h)
                try:
                    expected = fresh.draw(t)
                finally:
                    fresh.close()
                got = reused.draw(t)
                if not np.array_equal(got, expected):
                    y, x, channel = np.argwhere(got != expected)[0]
                    raise AssertionError((name, w, h, t, x, y, channel, got[y, x], expected[y, x]))
                if first is None:
                    first = got
                elif not changed:
                    changed = not np.array_equal(got, first)
                tested += 1
                print('ok', name, w, h, t)
            if name in ('single', 'four steps', 'move and clip', 'live time', 'moving pulse', 'primary pulse', 'stationary grid', 'mixed pulses') and not changed:
                raise AssertionError((name, 'expected visible animation'))
        finally:
            reused.close()
print('matching fresh parses', tested)
