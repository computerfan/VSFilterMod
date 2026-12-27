"""Compare the ordinary painter with the batched one, including backward seeks."""
import numpy as np
from bench_particles import header
from csri import Dll

dll = Dll()
base = header.replace('1920', '640').replace('1080', '360')
line = 'Dialogue: 0,0:00:00.00,0:00:02.00,Default,,0,0,0,,'
box = 'm 0 0 l 13 0 13 9 0 9'
# Padding changes the number of active entries without touching visible pixels.
padding = (line + r'{\pos(-140,-140)\p1}' + box + '\n') * 540

def compare(name, effects):
    lines = []
    for i in range(96):
        x, y = 55 + (i % 8)*19, 49 + (i % 12)*15
        move = r'\move(%d,%d,%d,%d,300,1500)' % (x, y, 640-x, 350-y)
        paint = r'\1c&H%06X&\1a&H%02X&' % (i*311359 % 0xffffff, i*41 % 256)
        anim = r'\t(100,1100,1.3,\1c&H763ADE&)\t(600,1700,\1a&H43&)'
        fx = effects[i % len(effects)]
        tags = r'\an%d' % (1+i%9) + move + paint + anim + fx
        lines.append(line + '{' + tags + r'\p1}' + box + '\n')
    data = base + ''.join(lines)
    a, b = [dll.open((data+extra).encode('utf-8-sig'), None, 640, 360) for extra in ('', padding)]
    try:
        for ms in (80, 120, 279, 280, 290, 299, 300, 310, 320, 501, 891, 1500,
                   1520, 1830, 1550, 1519, 1501, 1000, 1000, 715, 300, 20):
            expected, actual = a.draw(ms/1000.), b.draw(ms/1000.)
            assert np.array_equal(expected, actual), (name, ms, np.sum(expected != actual))
        print('ok', name)
    finally:
        a.close()
        b.close()

compare('regular moves, overlap and stop boundaries', [r'\fad(200,300)'])
compare('shutter, overlap and stop boundaries', [r'\motionblur(360)\fad(200,300)'])
compare('mixed run with transparent fills', [
    '', r'\dblur(15,22)', r'\clip(70,88,558,275)', r'\fade(100,50,255,10,200,1300,1990)',
    r'\motionblur(180)\iclip(100,0,170,162)', r'\bord2', r'\shad4', r'\blur1.1',
    r'\motionblur(270)\org(320,180)\frz20', r'\motionblur(180)\t(\fscx130)',
])
