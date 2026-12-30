"""Exercise the SDK's private region surface across particle and ordinary layers.

Python, NumPy, Arial and a Vulkan device with particle support are required.
The reference may be a separate CPU-only build. All four region formats
are compared, including seeks after a caller has overwritten its pixels.
"""
import argparse
import ctypes as c
from contextlib import ExitStack
from pathlib import Path

import numpy as np

from gpu_particles import scene
from regions import draw, open_library


def timeline():
    flat = scene("flat", 18000)
    crop = scene("crop", 9800).split(b"Dialogue:", 1)[1]
    crop = (b"Dialogue:" + crop).replace(b"0:00:00.00,0:00:03.00", b"0:00:03.00,0:00:06.00")
    return flat + crop


def mixed():
    content = scene("flat", 6400)
    header, tail = content.split(b"Dialogue:", 1)
    drawings = (b"Dialogue:" + tail).replace(b"Dialogue: 0,", b"Dialogue: 2,")
    solid = (r"{\an7\pos(0,0)\bord0\shad0\1c&H205397&%s\p1}"
             "m 0 0 l 1920 0 1920 1080 0 1080")
    events = []
    for i, tag in enumerate(("", r"\clip(0,0,1919,1080)", r"\iclip(1203,0,1204,1080)",
                             r"\fad(120,60)", r"\1a&H7F&")):
        start, end = i*60, (i+1)*60
        events.append(f"Dialogue: 0,0:00:0{start//100}.{start%100:02},"
                      f"0:00:0{end//100}.{end%100:02},Default,,0,0,0,," + solid % tag)
    events += [r"Dialogue: 1,0:00:00.00,0:00:03.00,Default,,0,0,0,,{\an5\pos(900,411)\fs42\k9}A{\k30}B",
               r"Dialogue: 4,0:00:00.00,0:00:03.00,Default,,0,0,0,,{\an7\pos(340,390)\alpha&H87&\p1}m 0 0 l 907 221 224 25"]
    return header + ("\n".join(events) + "\n").encode() + drawings


def compare(args, name, source, times):
    with ExitStack() as handles:
        pair = [open_library(handles, path, source) for path in (args.reference or args.library, args.library)]
        font = args.font.read_bytes()
        for (api, ctx), mode in zip(pair, (0, args.mode)):
            assert api.vmod_add_font(ctx, b"arial.ttf", font, len(font)) == 0
            assert api.vmod_set_gpu(ctx, mode) == 0
        gpu, track = pair[1]
        frames = 0
        for width, height in [(1920, 1080), (3840, 2160), (1913, 1079), (1920, 1081)]:
            # draw() poisons the returned view before the next call.
            bg = np.empty((height, width, 4), dtype=np.uint8)
            start = gpu.vmod_gpu_passes(track)
            for i, ms in enumerate(times):
                ref, test = [draw(engine, "region", ms, i % 4, bg)[0] for engine in pair]
                assert ref[:2] == test[:2], (name, width, height, i, ms, ref[:2], test[:2])
                if ref[2] != test[2]:
                    a, b = [np.frombuffer(x[2], np.uint8) for x in (ref, test)]
                    diffs = np.flatnonzero(a != b)
                    k = diffs[0]
                    raise AssertionError((name, width, height, i, ms, len(diffs), k, a[k], b[k]))
                frames += 1
            passes = gpu.vmod_gpu_passes(track) - start
            print(name, width, height, len(times), "frames,", passes, "passes", flush=True)
            assert gpu.vmod_gpu_fallbacks(track) == 0
            if args.mode == 2:
                assert passes > 6, (name, width, height, "insufficient GPU activity")
        return frames


def segment_slots(args):
    """Move ordinary lines around a fixed drawing run, then replace a writer."""
    header = scene("flat", 1).split(b"Dialogue:", 1)[0]
    lines = []

    def event(layer, start, end, tags, shape="m 0 0 l 5 0 5 4 0 4"):
        lines.append(f"Dialogue: {layer},0:00:0{start},0:00:0{end},Default,,0,0,0,,"
                     r"{\an7" + tags + r"\p1}" + shape)

    # The first piece stays long enough for the device. The short CPU run
    # after it leaves real image pointers in slots later occupied by gaps.
    for i in range(4352):
        x, y = 12+i*61 % 1810, 8+i*37 % 958
        event(2 if i < 4320 else 4, "0.00", "3.00",
              rf"\fs1\motionblur(360)\move({x},{y},{x+46},{y+18})\1c&H74DFD1&")
    for layer, start, end, x in [(1, "0.30", "0.90", 30), (3, "0.60", "1.20", 62),
                                 (5, "0.90", "1.20", 94)]:
        event(layer, start, end, rf"\fs1\pos({x},44)\1c&H18ACF4&\1a&H48&",
              "m 0 0 l 350 0 350 186 0 186")
    # Equal counts need not mean equal writers, even with the same path.
    for start, end, color in [("1.50", "1.80", "0000FE"), ("1.80", "2.10", "FE0000")]:
        event(3, start, end, rf"\fs1\move(45,40,126,110)\motionblur(180)\1c&H{color}&",
              "m 0 0 l 25 0 25 20 0 20")
    # Exactly 127, then 128 eligible flat entries among \fs drawings.
    for i in range(128):
        event(6, "2.40" if i < 127 else "2.70", "3.00",
              rf"\move({20+i*10},200,{22+i*10},220)\1c&H3440E3&")
    source = header + ("\n".join(lines) + "\n").encode()
    with ExitStack() as handles:
        cpu, ref = open_library(handles, args.reference or args.library, source)
        lib, ctx = open_library(handles, args.library, source)
        assert cpu.vmod_set_gpu(ref, 0) == lib.vmod_set_gpu(ctx, args.mode) == 0
        # Keep every event but revoke the SDK's immutable-event guarantee.
        # The CPU oracle must never take the same cross-segment shortcut.
        assert cpu.vmod_discard(ref, 0) == 0
        bg = np.empty((1079, 1913, 4), np.uint8)
        times = [20, 140, 299, 300, 599, 600, 899, 900, 1199, 1200, 650, 650,
                 365, 930, 1499, 1500, 1660, 1799, 1800, 1920, 2100, 2250, 2400,
                 2699, 2700, 2999, 1825, 1630, 1250, 1280, 610, 315, 220, 225]
        for i, ms in enumerate(times + [630, 1980, 210, 2790]):
            if i == len(times):
                packet = rb"9001,3,Default,,0,0,0,,{\an7\pos(70,45)\p1}m 0 0 l 310 0 280 103"
                for api, handle in ((cpu, ref), (lib, ctx)):
                    assert api.vmod_push(handle, packet, len(packet), 300, 2300) == 0
            a, b = [draw(engine, "region", ms, i % 4, bg)[0]
                    for engine in ((cpu, ref), (lib, ctx))]
            assert a == b, ("slots", i, ms, a[:2], b[:2])
        assert lib.vmod_gpu_fallbacks(ctx) == 0
        if args.mode == 2:
            assert lib.vmod_gpu_passes(ctx) > 6
        return len(times) + 4


def underlay(args):
    """Use full-frame CPU rendering as an oracle, even with just one library."""
    header, rest = scene("crop", 9800).split(b"Dialogue:", 1)
    particles = (b"Dialogue:" + rest).replace(b"Dialogue: 0,", b"Dialogue: 2,")
    # The named matte below disables the particle batch for one frame.
    # Keep that fallback from dispatching thousands of tiny Gaussian jobs.
    particles = particles.replace(rb"\blur0.8", b"").replace(rb"\blur1.25", b"")
    lines = []

    def event(layer, start, end, tags, path="m 0 0 l 139 0 139 81 0 81"):
        lines.append(f"Dialogue: {layer},0:00:0{start},0:00:0{end},Default,,0,0,0,,"
                     r"{\an7\bord0\shad0" + tags + r"\p1}" + path)

    # Overscan the opaque plate to cover fractional resizes. A one-column
    # clip and a one-step transparency must each disqualify the shortcut.
    plate = r"\pos(-8,-8)\1c&H205397&"
    for start, end, suffix in [("0.00", "2.00", ""), ("2.00", "2.20", r"\clip(0,0,1919,1080)"),
                               ("2.20", "2.40", r"\1a&H01&")]:
        event(0, start, end, plate + suffix, "m 0 0 l 1936 0 1936 1096 0 1096")
    # Oblique coverage, a fading row colour, and a second draw over rows
    # which already contain ink. The two islands also exercise interior holes.
    slope = "m 0 0 l 231 0 979 1080 327 1080"
    vertical = r"\1va(&HE0&,&HE0&,&HFF&,&HFF&)"
    event(1, "0.00", "0.40", r"\pos(307,0)\1c&HE9F8FF&\fad(390,0)" + vertical, slope)
    event(1, "0.00", "0.40", r"\pos(211.375,-7.125)\1a&H63&" + vertical, slope)
    event(1, "0.40", "0.50", r"\pos(-23.625,-9.5)\clip(11,15,933,919)"
          r"\1vc(&H3067CF&,&H3067CF&,&HDC4936&,&HDC4936&)",
          "m 0 0 l 190 0 330 1080 1 1080 m 587 0 l 913 0 1041 925 609 925")
    # A horizontal difference or a moving vector mask needs the full mixer.
    event(1, "0.50", "0.60", r"\pos(291,3)\1va(&H21&,&HE0&,&HFF&,&HFF&)", slope)
    event(1, "0.60", "0.90", r"\pos(11,7)\clip(m 6 1 l 1010 425 300 995)\movevc(5,7)" + vertical, slope)
    # Separate and overlapping spans before/after the cropped particle run.
    event(1, "0.00", "2.00", r"\pos(1810,23)\1a&H70&")
    event(3, "0.00", "2.00", r"\pos(-9,35)\1va(&H14&,&H84&,&H21&,&HAF&)")
    event(3, "0.00", "2.00", r"\pos(1395,857)\1a&H40&\clip(m 1398 839 l 1513 879 1439 954)"
                              r"\movevc(-8,1,12,4,0,2000)")
    event(3, "0.50", "0.90", r"\pos(95,24)\bord5\shad4\clip(123,31,205,93)\clipblur(8)")
    event(1, "0.90", "1.20", r"\pos(487,39)\group(g,hide)")
    event(3, "0.90", "1.20", r"\pos(550,42)\mask(g)")
    event(3, "1.20", "1.50", r"\pos(800,255)\blend(add)")
    event(3, "1.50", "1.70", r"\pos(969,405)\sticker(4,16,&H384F23&,5,&H6B9D42&,outline,2)")
    event(3, "1.70", "2.00", r"\pos(780,581)\rays(26,1)")
    # Sparse patches use several cropped rectangles per 16-row band.
    # Exercise first/last tile edges, holes and the probe-to-publish switch.
    event(0, "4.00", "7.00", plate, "m 0 0 l 1936 0 1936 1096 0 1096")
    event(1, "4.00", "7.00", r"\pos(307,0)\1va(&H00&,&H00&,&HFE&,&HFE&)",
          "m 0 0 l 231 0 979 1080 327 1080")
    event(3, "4.00", "7.00", r"\pos(1811,1013)\1a&H79&")
    sparse = b"Dialogue:" + scene("patches", 5800).split(b"Dialogue:", 1)[1]
    sparse = sparse.replace(b"Dialogue: 0,", b"Dialogue: 2,")
    for second in (0, 2, 3):
        sparse = sparse.replace(f"0:00:0{second}.".encode(), f"0:00:0{second+4}.".encode())
    source = header + ("\n".join(lines) + "\n").encode() + particles + sparse
    # The first frame primes the private surface. Repeat the same draw in
    # four formats, cross into a borrowed particle-only result, then seek.
    times = [200, 350, 350, 350, 350, 499, 500, 702, 900, 1200, 1500, 1700,
             1999, 2000, 2199, 2200, 2399, 2400, 2440, 2480, 2520, 2560, 2600,
             350, 350, 3000, 4100, 4389, 4550, 4777, 5100, 5210, 5270, 6200, 355, 375]
    with ExitStack() as handles:
        cpu, ref = open_library(handles, args.reference or args.library, source)
        gpu, ctx = open_library(handles, args.library, source)
        font = args.font.read_bytes()
        for lib, handle, mode in ((cpu, ref, 0), (gpu, ctx, args.mode)):
            assert lib.vmod_add_font(handle, b"arial.ttf", font, len(font)) == 0
            assert lib.vmod_set_gpu(handle, mode) == 0
        frames = 0
        # Include exactly 512 Ki pixels, one column below, and odd row tails.
        for w, h in [(1920, 1080), (1913, 1079), (1024, 512), (1023, 512)]:
            full = np.empty((h, w, 4), np.uint8)
            rect = (c.c_int * 4)()
            for i, ms in enumerate(times):
                fmt = i % 4
                key = ("underlay", w, h, ms, fmt)
                assert not cpu.vmod_render(ref, ms, full.ctypes.data, full.nbytes,
                                           w, h, 4*w, fmt, 0, rect), key
                # draw copies the borrowed bytes in memory, then poisons the view.
                (bounds, reads, data), _ = draw((gpu, ctx), "region", ms, fmt, full)
                assert (tuple(rect), cpu.vmod_reads_video(ref)) == (bounds, reads), (key, bounds, reads)
                if args.mode == 2 and w == 1920 and i == 4:
                    # Only the cropped particle run can dispatch before the first matte.
                    assert gpu.vmod_gpu_features(ctx) & 16 and gpu.vmod_gpu_passes(ctx), key
                if ms < 2000 or 4000 <= ms < 7000:
                    assert bounds == (0, 0, w, h), (key, bounds)
                if ms == 1200:
                    assert reads, key
                x, y, r, b = bounds
                expected = full[y:b, x:r]
                actual = np.frombuffer(data, np.uint8).reshape(expected.shape)
                assert np.array_equal(actual, expected), (key, bounds)
                frames += 1
        assert gpu.vmod_gpu_fallbacks(ctx) == 0
        if args.mode == 2:
            assert gpu.vmod_gpu_passes(ctx) > 6, "insufficient GPU activity for underlay test"
        print("underlay", frames, "frames,", gpu.vmod_gpu_passes(ctx), "passes", flush=True)
        return frames


def borrowed(args):
    """Changing the device or reloading a script cannot invalidate a returned view."""
    source = timeline()
    with ExitStack() as handles:
        lib, ctx = open_library(handles, args.library, source)
        font = args.font.read_bytes()
        assert lib.vmod_add_font(ctx, b"arial.ttf", font, len(font)) == 0
        for start in (250, 3500):
            assert lib.vmod_set_gpu(ctx, args.mode) == 0
            before = lib.vmod_gpu_passes(ctx)
            rect = (c.c_int * 4)()
            pixels = c.c_void_p()
            for j in range(8):
                assert lib.vmod_render_region(ctx, start + j * 15, 1920, 1080, 1, rect, c.byref(pixels)) == 0
            if args.mode == 2:
                assert lib.vmod_gpu_passes(ctx) > before + 6
            assert lib.vmod_gpu_fallbacks(ctx) == 0
            x, y, right, bottom = rect
            size = 4 * (right - x) * (bottom - y)
            assert size > 0 and pixels
            original = c.string_at(pixels, size)
            assert lib.vmod_set_gpu(ctx, 3) != 0
            assert lib.vmod_load(ctx, None, 1) != 0
            assert c.string_at(pixels, size) == original
            assert lib.vmod_set_gpu(ctx, 0) == 0
            assert c.string_at(pixels, size) == original
            assert lib.vmod_load(ctx, source, len(source)) == 0
            assert c.string_at(pixels, size) == original
            # A subsequent CPU frame is allowed to invalidate the view.
            blank = draw((lib, ctx), "region", 6100, 0, np.empty((1080, 1920, 4), dtype=np.uint8))
            assert blank[0][2] == b""
    print("borrowed full and cropped views survived device and script replacement", flush=True)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("library", type=Path)
    parser.add_argument("--reference", type=Path)
    parser.add_argument("--mode", type=int, choices=[0, 1, 2], default=2)
    parser.add_argument("--font", type=Path, default=Path("C:/Windows/Fonts/arial.ttf"))
    args = parser.parse_args()
    borrowed(args)
    # Revisit the rounding ties after the first three probe frames.
    times = [250, 300, 350, 400, 400, 400, 400, 440, 2700, 2999,
             3000, 3001, 3500, 3500, 3500, 3500, 3711, 5999, 6000, 6200,
             4999, 1200, 3500, 6210, 1, 0, 400, 3999, 400, 3500]
    checked = compare(args, "pure", timeline(), times)
    times = [1, 122, 250, 350, 498, 599, 600, 777, 980, 1199, 1200, 1500,
             1799, 1800, 1860, 1921, 2010, 2200, 2399, 2400, 2700, 2999, 3000]
    checked += compare(args, "layers", mixed(), times + times[::-1])
    checked += underlay(args)
    checked += segment_slots(args)
    print(checked, "region comparisons")


if __name__ == "__main__":
    main()
