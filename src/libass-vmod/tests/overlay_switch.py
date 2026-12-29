"""Alternate full overlays, borrowed regions and video on the same two tracks.

Every mode checks output bounds, video dependency and all visible bytes.
Includes reverse seeks, empty frames, resizes, changed input and an unaligned
output with guard bytes. Pass --tags for all Windows reference font cases.
"""
import argparse
from contextlib import ExitStack
from pathlib import Path

import numpy as np

import regions


def scripts(tags):
    for name, lines in regions.cases.items():
        yield name, regions.script(lines)
    if tags:
        from parity import scenes, script
        for name, lines, tag in scenes(Path('tile.png')):
            yield name, script(lines, tag).encode('utf-8-sig')


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('reference', type=Path)
    parser.add_argument('candidate', type=Path)
    parser.add_argument('--tags', action='store_true')
    parser.add_argument('--gpu', type=int, choices=[0, 1, 2], default=0)
    args = parser.parse_args()
    rng = np.random.default_rng(531)
    sizes = [(640, 360), (779, 447), (360, 640)]
    backgrounds = [rng.integers(0, 256, (h, w, 4), dtype=np.uint8) for w, h in sizes]
    times = [2200, 2217, 500, 1988, 2999, 2000, 6000, 2800, 2200, 2330, 100, 1999, 2000, 2200,
             2217, 2100, 2788, 2300]
    modes = ['overlay', 'overlay', 'overlay', 'region', 'overlay', 'video', 'overlay',
             'region', 'overlay', 'overlay', 'region', 'video', 'region', 'overlay',
             'video', 'video', 'video', 'overlay']
    count = entered = 0
    with ExitStack() as handles:
        first = regions.script(regions.cases['panel'])
        engines = [regions.open_library(handles, p, first) for p in (args.reference, args.candidate)]
        if args.tags:
            from parity import picture, reference_fonts
            png = picture()
            for dll, ctx in engines:
                for path in reference_fonts():
                    data = path.read_bytes()
                    assert dll.vmod_add_font(ctx, path.name.encode(), data, len(data)) == 0
                assert dll.vmod_add_png(ctx, b'tile.png', png, len(png)) == 0
        for dll, ctx in engines:
            if args.gpu:
                assert dll.vmod_set_gpu(ctx, args.gpu) == 0
        for name, text in scripts(args.tags):
            for dll, ctx in engines:
                assert dll.vmod_load(ctx, text, len(text)) == 0, (name, dll.vmod_warning(ctx))
            for i, (mode, ms) in enumerate(zip(modes, times, strict=True)):
                bg = backgrounds[1 if 5 <= i <= 8 else 2 if i == 9 else 0]
                bg[:, :, 0] ^= i
                fmt = (i+entered) % 4
                guard = 3 if i%3 else 0
                if i in (5, 14, 15, 16):
                    # An opaque frame, a single non-opaque alpha near the
                    # end and then another opaque frame on the same track.
                    guard = 0
                    bg[:, :, 3] = 255
                    if i >= 14:
                        fmt = 1 if i != 16 else 3
                    if i == 15:
                        bg[-1, -2, 3] = 254
                elif mode == 'video':
                    bg[:, :, 3] = bg[:, :, 2]
                a, b = [regions.draw(e, mode, ms, fmt, bg, guard)[0] for e in engines]
                if a != b:
                    differing = sum(x != y for x, y in zip(a[-1], b[-1]))
                    raise AssertionError((name, i, ms, mode, fmt, a[:2], b[:2], differing))
                count += 1
            entered += 1
    print(f'{entered} scripts, {count} identical frames across format, size and mode changes')


if __name__ == '__main__':
    main()
