"""Compare clipped coverage with an independent crop of the full CSRI frame.

Set VSFILTERMOD_DLL to a local x64 build and run python -B tests/t_raster_clip_rows.py.
"""
import numpy as np
from csri import Dll
from head import head


W, H = 953, 531
BACK = (36, 79, 121)
MASK = 'm 0 13 l 809 0 865 339 511 415 426 89 277 439 15 401'
TEXT = r'\fs332\fscx122'
INK = r'\1c&H7856F4&\3c&H73F055&\3a&H43&'
TIMES = (1.0, 1.5, 2.0, 3.0, 1.0, 2.5, 2.5, 1.25, 1.75)
dll = Dll()
tested = 0


def open_line(tags, content):
    row = 'Dialogue: 0,0:00:01.00,0:00:05.00,Bare,,0,0,0,,{' + INK + tags + '}' + content + '\n'
    return dll.open((head(W, H, '') + row).encode('utf-8-sig'), w=W, h=H)


def check(tags, content, clip, bounds, times=TIMES, inverse=False):
    global tested
    full, part = open_line(tags, content), open_line(tags + clip, content)
    try:
        for t in times:
            left, top, right, end = bounds(t)
            full_frame = full.draw(t, BACK)
            cut = np.s_[max(0, top):min(H, end), max(0, left):min(W, right)]
            if inverse:
                expected = full_frame
                expected[cut] = (*BACK, 255)
            else:
                expected = np.empty_like(full_frame)
                expected[:] = (*BACK, 255)
                expected[cut] = full_frame[cut]
            got = part.draw(t, BACK)
            if not np.array_equal(got, expected):
                y, x, channel = np.argwhere(got != expected)[0]
                raise AssertionError((tags, clip, t, x, y, channel, got[y, x], expected[y, x]))
            tested += 1
            print('ok', tested, 'crop at', t)
    finally:
        full.close()
        part.close()


# All eighth-pixel vertical phases, odd widths, a one-row cut, and
# independent first and last spans for the fill and the outline.
for k in range(8):
    position = rf'\an5\pos({475 + (7-k)/8},{264 + k/8})'
    end = 254 if not k else 289
    check(position + r'\p1\frz-11\bord9', MASK, rf'\clip(41,253,927,{end})',
          lambda t: (41, 253, 927, end), (1.5,))

# Reuse the same phase across a jump of whole pixels. Also exercise the
# single-body move path, moving curved fragments and separate border draws.
cut = r'\clip(0,211,953,261)'
for tags in (r'\an7\move(25,0,25,224,0,2000)',
             r'\an5\move(601,151,375,391,0,2000)\~vmoe~curve(1-(1-p)^4)\fad(240,0)',
             r'\an5\move(310,259,674,259,0,2000)\bord6\1a&HFF&',
             r'\an5\move(300,268,700,268,0,2000)\bord4\frz13\1a&H60&'):
    check(tags + TEXT, 'EDGE', cut, lambda t: (0, 211, W, 261))

# A new clip can leave the previously rasterized rows while the word
# itself is stationary. Include backward seeks, a repeat and a full reveal.
still = r'\an5\pos(475,263)\p1\bord7'
check(still, MASK, r'\clip(0,64,953,112)\t(0,2000,\clip(0,384,953,432))',
      lambda t: (0, 64 + int(160*(t-1)), W, 112 + int(160*(t-1))))
check(still, MASK, r'\clip(0,176,953,211)\t(0,2000,\clip(0,0,953,531))',
      lambda t: (0, 176 - int(88*(t-1)), W, 211 + int(160*(t-1))))

# These passes need the full source. The rectangular clip still applies
# after the spatial filter or the offset shadow.
for extra in (r'\blur3', r'\be4.5', r'\shad13'):
    check(still + extra, MASK, cut, lambda t: (0, 211, W, 261), (1.125,))
check(still, MASK, r'\iclip(0,211,953,261)', lambda t: (0, 211, W, 261), (1.5,), inverse=True)
# A growing polygon crosses the four edges and must rebase at fractional positions. A
# full rectangular clip forces the ordinary path, without changing pixels.
# Revisit earlier sizes after a large allocation and an identical seek.
oval = ('m 0 800 b 0 358 358 0 800 0 b 1242 0 1600 358 1600 800 '
        'b 1600 1242 1242 1600 800 1600 b 358 1600 0 1242 0 800')
for pos in ('38.375,62.875', '893.875,510.125'):
    grow = (rf'\an5\pos({pos})\p1\1a&HAD&\bord6\fscx41\fscy41'
            r'\t(0,1700,\fscx135\fscy135)')
    check(grow, oval, rf'\clip(0,0,{W},{H})', lambda t: (0, 0, W, H),
          (1.14, 2.61, 2.17, 1.92, 3.25, 3.25, 1.14))
print('matching full-frame crops', tested)
