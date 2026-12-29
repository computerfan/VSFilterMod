"""Compare repeated drawing programs with ordinary per-event painting."""
import numpy as np

from bench_particles import header
from csri import Dll


def script():
    # Two segments with the same event count but different order, colours,
    # durations, velocities and offsets. Each is above the sharing threshold.
    rows = [header.replace('1920', '640').replace('1080', '360')]
    for part, (begin, end) in enumerate([('00.00', '00.80'), ('00.80', '02.00')]):
        for i in range(1056):
            x, y = (i * 31) % 651 - 7, (i * 57) % 369 - 4
            dx, dy = i * 73 % 255 - 127, i * 47 % 133 - 66
            colour = (i * 115211 + 7711 * part) & 0xffffff
            align = [7, 1, 9, 3, 5, 7][i % 6]
            tag = (r'\move(%d.125,%d.25,%d.625,%d.75,11,729)\an%d'
                   r'\bord0.5\shad1.125\blur1.1\1a&H38&\4a&H90&'
                   r'\1c&H%06X&\3c&H%06X&\4c&H%06X&\fscx180\fscy155'
                   r'\t(60,725,\fscx70\fscy95)') % (
                       x, y, x + dx, y + dy, align, colour,
                       colour ^ 0xc0ffee, colour ^ 0x66ccff)
            # Some programs can share a projection. Others need per-event
            # origins or a colour that changes inside a transform.
            if i % 6 == 4:
                tag += r'\org(245.125,137.25)\t(110,610,\frz37)'
            if i % 6 == 5:
                tag += r'\3c&H332211&\t(40,660,\3c&H998877&)\fad(130,175)'
            if i % 6 < 2:
                tag += r'\motionblur(180)'
            rows.append(('Dialogue: %d,0:00:%s,0:00:%s,Default,,0,0,0,fx,{'
                         '%s' r'\p1}m 0 0 l 2 0 2 2 0 2 0 0') %
                        ((i + part) % 3, begin, end, tag))
    return '\n'.join(rows)


def check():
    source = script()
    dll = Dll()
    tracks = [dll.open(s.encode('utf-8-sig'), None, 641, 361)
              for s in (source.replace(r'{\move', r'{\be0\move'), source)]
    try:
        for ms in [0, 1, 11, 46, 231, 704, 729, 799, 800, 811, 922, 1529,
                   1999, 141, 231, 1298, 1298, 800, 0, 333]:
            a, b = [track.draw(ms/1000., (11, 29, 61)) for track in tracks]
            assert np.ptp(a[:, :, 0])
            assert np.array_equal(a, b), (ms, np.sum(a != b), np.argwhere(a != b)[0])
        print('ok shared transforms, colour, changing segments and seeks')
    finally:
        for track in tracks:
            track.close()


if __name__ == '__main__':
    check()
