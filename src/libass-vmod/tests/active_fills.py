"""Exercise karaoke, light, grouped and clipped fills against a CSRI reference.

The four bytes of every pixel are checked, including untouched background.
"""
import argparse
from contextlib import ExitStack
import ctypes as c
from pathlib import Path
import random
import tempfile

import numpy as np

from interop import head, picture
from csri import Dll, Frame
from check_light import scene as light


def karaoke(rng, index, tile):
    width, height = rng.randint(185, 640), rng.randint(111, 324)
    colors = r'vc(&H20BBFF&,&HBBFF32&,&H550033&,&HCCAABB&)'
    opacity = r'va(&HEE&,&H40&,&H00&,&H7F&)'
    image = 'img(' + tile.as_posix() + ')'
    paint = [r'\2' + colors, r'\2' + opacity, r'\1' + colors, r'\1' + opacity,
             r'\2' + image, r'\1' + image, r'\2' + colors + r'\1' + opacity,
             r'\1' + image + r'\2' + colors]
    clips = ['', r'\clip(4,9,%d,%d)' % (width-16, height-34),
             r'\iclip(37,44,168,148)', r'\clip(m 5 5 l 346 20 412 137 35 208)']
    modifiers = ['', r'\blur2\dither1', r'\hdr800', r'\frz-11.5', r'\frz28',
                 r'\fad(310,380)', r'\blend(add)', r'\t(10,2150,\1a&H90&\2a&H20&)']
    line = (r'{\an5\pos(%d,%d)\fs%d\bord%g\shad%g\1a&H%02X&\2a&H%02X&\2c&H8290CC&' %
            (rng.randrange(width), rng.randrange(height), rng.randint(38, 108),
             rng.choice((0, 1.5, 6)), rng.choice((0, 0, 3)), rng.randrange(225), rng.randrange(220)))
    line += paint[index % len(paint)] + rng.choice(clips) + rng.choice(modifiers)
    line += rng.choice([r'\kf', r'\k', r'\ko', r'\K']) + r'150}Alto{\kf95} Wave'
    body = 'Dialogue: 0,0:00:01.00,0:00:04.00,Bare,,0,0,0,,' + line + '\n'
    return width, height, (head(width, height, '') + body).encode('utf-8-sig')


def dither(rng, index):
    w, h = rng.randrange(167, 589), rng.randrange(126, 283)
    colors = ''.join(r'\%dc&H%06X&\%da&H%02X&' % (k, rng.randrange(1 << 24), k, rng.randrange(256))
                     for k in range(1, 5))
    modifiers = ['', r'\fad(500,700)', r'\iclip(33,39,113,115)', r'\frz-16.5',
                 r'\fry31', r'\t(0,2900,\alpha&HBF&)', r'\xbord4\ybord1',
                 r'\kf158', r'\clip(m 0 0 l 400 22 312 174 0 258)', r'\blend(add)']
    shape = rng.choice([r'}AaO8', r'\p1}m 0 0 l 321 9 207 175 95 183 74 9'])
    line = (r'{\dither1\an5\move(%d,%d,%d,%d)\fs85\bord%g\shad%g\blur%g\be%g' %
            (w//2+17, h//2, w//2-60, h//2+17, rng.choice([0, 0, .25, 2, 7]),
             rng.choice([0, 5, -4, 1.5]), rng.choice([0, 2, 3, 11, 30]), rng.choice([0, 0, 2])))
    body = 'Dialogue: 0,0:00:01.00,0:00:04.00,Bare,,0,0,0,,'
    body += line + colors + modifiers[index % len(modifiers)] + shape + '\n'
    return w, h, (head(w, h, '') + body).encode('utf-8-sig')


def batches(rng, index):
    """Plain pieces across queue boundaries and interleaved drawing paths."""
    w, h = rng.randrange(319, 711), rng.randrange(162, 340)
    n = [127, 128, 129, 170, 171, 256, 257, 384, 510, 513, 769][index % 11]
    kind = index // 11 % 5
    lines = []
    for i in range(n):
        x, y = rng.randrange(-8, w+8), rng.randrange(-8, h+8)
        color = r'\1c&H%06X&\1a&H%02X&' % (rng.randrange(1 << 24), rng.randrange(220))
        pos = (r'\move(%d,%d,%d,%d)' % (x, y, x-28, y+20)
               if i%3 else r'\pos(%d,%d)' % (x, y))
        fill = r'\bord1\shad2'
        if kind == 1 and i%73 < 4:
            fill = r'\bord0\shad0'
        if kind == 2 and i%101 == 0:
            fill = rng.choice([r'\blend(add)', r'\iclip(53,30,286,203)', r'\dither1\blur3', r'\kf124'])
        if kind == 3:
            fill += r'\shad1.5\frz-12'
        if kind == 4 and i%3:
            fill += r'\p1'
        shape = 'm 0 0 l 21 4 14 18 0 6' if r'\p1' in fill else rng.choice(['A', 'left', 'B8', 'o'])
        line = r'{\an5\fs21' + pos + fill + color + '}' + shape
        lines.append('Dialogue: 0,0:00:01.00,0:00:04.00,Bare,,0,0,0,,' + line + '\n')
    return w, h, (head(w, h, '') + ''.join(lines)).encode('utf-8-sig')


def corners(rng, index):
    """Use the same field over changing masks, clips, offsets and destinations."""
    w, h = rng.randrange(329, 771), rng.randrange(186, 401)
    channel = index % 4 + 1
    paint = r'\%dvc(%s)\%dva(%s)' % (
        channel, ','.join('&H%06X&' % rng.randrange(1 << 24) for _ in range(4)),
        channel, ','.join('&H%02X&' % rng.randrange(256) for _ in range(4)))
    if channel == 2:
        paint += r'\kf180'
    extra = ['', r'\fad(1200,1100)', r'\clip(23,19,283,173)', r'\iclip(224,25,297,271)',
             r'\t(0,1800,\1va(&H33&,&H04&,&HBB&,&H65&))', r'\frz-11']
    lines = []
    for i, path in enumerate(['m 0 0 l 312 0 310 123 0 131', 'm 0 0 l 312 0 195 72 310 123 0 131']):
        # The same dimensions can expose different pixels and the same
        # rectangle may be presented against a different background.
        pos = r'\an5\move(%d,%d,%d,%d)' % (w//2-40, h//2-32*i, w//2+31, h//2+4)
        line = r'{\p1\bord5\shad8' + pos + paint + extra[index//4 % len(extra)] + '}' + path
        lines.append('Dialogue: 0,0:00:01.00,0:00:04.00,Bare,,0,0,0,,' + line + '\n')
    return w, h, (head(w, h, '') + ''.join(lines)).encode('utf-8-sig')


def coverage(rng, index):
    """Translated masks crossing all four edges and soft rectangles."""
    w, h = rng.randrange(270, 720), rng.randrange(151, 421)
    tag = r'\iclip' if index&1 else r'\clip'
    if index % 8 < 4:
        clip = tag + r'(m 9 0 l 427 3 384 169 143 182 16 94)'
        clip += r'\movevc(%d,%d,%d,%d,0,2600)' % (
            rng.randrange(-w, 30), rng.randrange(-h, 30), rng.randrange(0, w), rng.randrange(0, h))
        if index % 8 >= 2:
            clip += r'\clipblur4'
    else:
        clip = tag + r'(34,7,281,175)\clipblur%g' % rng.choice([.5, 2, 7, 20])
    paint = rng.choice(['', r'\blur2\bord4', r'\1a&H40&\shad2', r'\bord3\shad4\frz17'])
    line = (r'{\an5\pos(%d,%d)\p1\1c&H7F5AF6&' % (w//2, h//2)) + paint + clip
    body = 'Dialogue: 0,0:00:01.00,0:00:04.00,Bare,,0,0,0,,' + line + '}m 0 2 l 502 3 492 257 3 279\n'
    return w, h, (head(w, h, '') + body).encode('utf-8-sig')


def matte(rng, index):
    width, height = rng.randint(320, 640), rng.randint(188, 350)
    x, y = width//2, height//2
    channel = ['a', 'r', 'g', 'b', 'l', 'rgb', 'a', 'a'][index % 8]
    camera = (r'{\camera\cpos(%d,%d,-670)\ctarget(%d,%d,0)\lens(%s)}' %
              (rng.randrange(-50, width), y, x, y, rng.choice(['0', '1', '2', '3', '4', '0,.15,.05'])))
    source = (r'{\an5\move(%d,%d,%d,%d)\group(m,hide)\bord2\blur%g\1a&H%02X&'
              r'\1vc(&H0ABCF2&,&HE920A7&,&H001000&,&HEFFFFF&)\fs112}HORIZON' %
              (x-32, y, x+58, y-25, rng.choice([0, 1, 6]), rng.randrange(128)))
    levels = rng.choice(['', ',.05,.82', ',1,0,1.45', ',0,.4,2'])
    suffix = ',card' if index % 3 else ''
    tags = rng.choice(['', r'\clip(13,25,300,322)', r'\org(230,145)', r'\fad(250,100)'])
    paint = (r'{\an5\3d\fry%d\frx%d\move(%d,%d,%d,%d)\fs91\bord%d\shad%g'
             r'\1c&H87C4FE&\2c&H00EB81&\1a&H%02X&\2a&H%02X&\mask(m,%s%s%s)%s' %
             (rng.randint(-60, 60), rng.randint(-60, 60), x+50, y+13, x-42, y-30,
              rng.randrange(7), rng.choice([0, 0, -5, 4]), rng.randrange(256),
              rng.randrange(256), channel, levels, suffix, tags))
    paint += (r'\p1}m 0 0 l 361 0 350 179 0 160' if index % 5 < 2
              else r'\kf160}BLUE{\kf90} MOON')
    body = ''.join('Dialogue: %d,0:00:01.00,0:00:04.00,Bare,,0,0,0,,%s\n' % row
                   for row in enumerate([camera, source, paint]))
    return width, height, (head(width, height, '') + body).encode('utf-8-sig')


def blend(rng, index):
    """Use every blend mode both directly and on a finished group."""
    modes = 'normal over add sub mult scr diff rsub isub soft hard color lum dodge burn'.split()
    mode = modes[index % len(modes)]
    width, height = rng.randint(380, 733), rng.randint(195, 391)
    x, y = width//2, height//2
    case = index // len(modes) % 3
    lines = []
    if case == 1:
        paint = r'\group(sheet,%s)' % mode
    elif case == 2:
        lines.append(r'{\an5\pos(%d,%d)\group(sheet,add)\fs136\1c&H78A010&}Layer' % (x, y))
        paint = r'\group(sheet,add)\blend(%s)' % mode
    else:
        paint = r'\blend(%s)' % mode
    extra = rng.choice(['', r'\fad(200,350)', r'\blur2\dither1', r'\frz-8.5', r'\clip(8,4,421,239)'])
    lines.append((r'{\an5\move(%d,%d,%d,%d)%s%s\bord%d\shad%d\1a&H%02X&\1c&H%06X&'
                  r'\p1}m 0 0 l 425 7 428 164 62 183 72 36 1 66') %
                 (x-48, y, x+42, y-30, paint, extra, rng.randrange(8), rng.randrange(7),
                  rng.randrange(228), rng.randrange(1 << 24)))
    body = ''.join('Dialogue: %d,0:00:01.00,0:00:04.00,Bare,,0,0,0,,%s\n' % row
                   for row in enumerate(lines))
    return width, height, (head(width, height, '') + body).encode('utf-8-sig')


def noise(rng, index):
    """Exercise every fill plane, including coverage holes and animated opacity."""
    w, h = rng.randrange(304, 771), rng.randrange(167, 425)
    slot = 1 + index % 4
    stops = ','.join('&H%08X&' % rng.randrange(1 << 32) for _ in range(rng.randint(2, 8)))
    values = [rng.choice([.55, 7.1, 39.5, 40, 80]), 0 if index % 9 else .85,
              rng.randint(1, 6), rng.randint(-900, 900), rng.choice([0, .3]),
              rng.uniform(.25, 3), rng.choice([0, 0, 1, 2]), rng.randrange(3),
              rng.randrange(-180, 180), rng.choice([-50, 100, 120]), rng.randrange(-8, 8)]
    tag = r'\%dnoise(' % slot + ','.join(map(str, values)) + ',' + stops + ')'
    effect = rng.choice(['', r'\fad(500,750)', r'\t(0,1700,\%da&HAA&)' % slot,
                         r'\clip(55,30,353,216)', r'\frz-11\blur1.5', r'\kf220',
                         r'\t(100,1900,\%dnoise(111))' % slot])
    text = r'A{\k900} I{\k25}Words' if slot == 2 else 'Noise'
    pos = (r'\move(158,75,259,160)' if index % 13 == 0 else r'\pos(%d,%d)' % (w//2, h//2))
    ink = r'{\an5%s\fs111\bord7\shad9\%da&H%02X&%s%s}%s' % (
        pos, slot, rng.randrange(165), tag, effect, text)
    body = 'Dialogue: 0,0:00:01.00,0:00:04.00,Bare,,0,0,0,,' + ink + '\n'
    return w, h, (head(w, h, '') + body).encode('utf-8-sig')


def frames(dlls, script, times, pixels, reference='libass-vmod'):
    w, h, data = script
    frame = Frame(0x102)
    frame.strides[0] = 4*w
    with ExitStack() as stack:
        tracks = []
        for engine, name in zip(dlls, (reference, 'libass-vmod')):
            sub = engine.open(data, name, w, h)
            stack.callback(sub.close)
            tracks.append(sub)
        for t in times:
            # Repeat a subtitle over changing video, including the fourth
            # byte. A cached field must still use this frame's destination.
            bg = pixels.integers(0, 256, (h, w, 4), dtype=np.uint8)
            results = []
            for sub in tracks:
                out = bg.copy()
                frame.planes[0] = out.ctypes.data
                sub.d.csri_render(sub.p, c.byref(frame), t)
                results.append(out)
            yield t, bg, results


def compare(dlls, count, tile, effects, reference):
    pixels = np.random.default_rng(3062)
    for effect in effects:
        rng = random.Random(131)
        total = visible = 0
        for i in range(count):
            if effect == 'karaoke':
                script = karaoke(rng, i, tile)
                times = (1., 1.25, 2.489, 2.50, 2.57, 3.35, 3.901, 1.25)
            elif effect in ('dither', 'batches', 'corners', 'coverage'):
                build = {'dither': dither, 'batches': batches, 'corners': corners, 'coverage': coverage}
                script = build[effect](rng, i)
                times = (1., 1.025, 2.15, 2.66, 3.35, 3.901, 1.025, 1., 2.66)
            elif effect in ('matte', 'blend'):
                script = (matte if effect == 'matte' else blend)(rng, i)
                times = (1.05, 2.57, 2.6, 3.35, 1.05)
            elif effect == 'noise':
                script = noise(rng, i)
                times = (1.15, 1.2, 1.27, 2.63, 2.63, 3.4, 3.7, 1.2)
            else:
                script = light(rng, i, effect)
                times = (1., 1., 2.5, 1.44, 3.7, 4.6, 1., 1.)
            for t, bg, (a, b) in frames(dlls, script, times, pixels, reference):
                if not np.array_equal(a, b):
                    raise AssertionError((effect, i, t, np.count_nonzero(a != b), script[2]))
                visible += not np.array_equal(a, bg)
                total += 1
        assert visible > 0
        print(effect, total, 'identical frames,', visible, 'with drawn pixels', flush=True)


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('reference', type=Path)
    parser.add_argument('candidate', type=Path)
    parser.add_argument('--cases', type=int, default=160)
    parser.add_argument('--reference-renderer', default='libass-vmod',
                        help='use vsfiltermod_textsub for the mainline DLL')
    effects = ['karaoke', 'bloom', 'rays', 'matte', 'blend', 'noise', 'dither', 'batches', 'corners', 'coverage']
    parser.add_argument('--effects', nargs='+', choices=effects, default=effects)
    args = parser.parse_args()
    with tempfile.TemporaryDirectory() as work:
        png = Path(work) / 'tile.png'
        png.write_bytes(picture())
        compare((Dll(args.reference), Dll(args.candidate)), args.cases, png, args.effects, args.reference_renderer)
