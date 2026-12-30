"""Compare animated integer edge blur to the SDK CPU path.

The large single-contour cases exercise odd and even pass counts, both
sides of tile boundaries, changing row pitches, clipping, multiple layers
and gaps. Run in a separate process with LIBASS_VMOD_PACKED_EDGES=0 for the
unpaired Vulkan fallback. Requires NumPy and a Vulkan-capable SDK.
"""
import argparse
from contextlib import ExitStack
from pathlib import Path

import numpy as np

from gpu_particles import scene
from regions import draw, open_library


def source(n, k):
    header = scene("flat", 1).split(b"Dialogue:", 1)[0]
    w = 1300 + (k % 5) * 7
    h = 355 + (k % 7) * 13
    x, y = w // 2, h // 2
    e, f = int(.276 * x), int(.276 * y)
    path = (f"m 0 {y} b 0 {f} {e} 0 {x} 0 b {w-e} 0 {w} {f} {w} {y} "
            f"b {w} {h-f} {w-e} {h} {x} {h} b {e} {h} 0 {h-f} 0 {y}")
    clip = ["", r"\clip(19,21,1777,1010)", r"\iclip(511,435,1200,480)"][k % 3]
    border = [1, 9, 24][k % 3]
    tags = (r"\an5\move(910.25,540.5,1040.75,522.25)\fs1\p1\1a&HFF&"
            rf"\bord{border}\shad0\3a&H68&\3c&HFF69BD&\be{n}"
            rf"\frz-42\t(0,3000,\frz42)\fad(90,160){clip}")
    events = [
        r"Dialogue: 0,0:00:00.00,0:00:03.00,Default,,0,0,0,,{\an7\pos(710,620)\fs1\p1\bord0\shad0\1a&H2F&}m 0 0 l 532 211 127 150",
        "Dialogue: 1,0:00:00.00,0:00:03.00,Default,,0,0,0,,{" + tags + "}" + path,
        r"Dialogue: 3,0:00:00.30,0:00:02.25,Default,,0,0,0,,{\an7\pos(1,387)\fs1\p1\bord2\shad0\1c&H8010DE&\1a&HA4&}m 0 0 l 1293 54 432 94",
    ]
    return header + ("\n".join(events) + "\n").encode()


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("candidate", type=Path)
    p.add_argument("--reference", type=Path)
    p.add_argument("--mode", type=int, choices=[0, 1, 2], default=2)
    a = p.parse_args()
    total = passes = 0
    for k, n in enumerate((15, 16, 17, 23, 24, 31, 39, 40, 59, 60, 61, 64, 65, 93, 127, 128, 255, 256)):
        text = source(n, k)
        with ExitStack() as stack:
            pair = [open_library(stack, path, text) for path in (a.reference or a.candidate, a.candidate)]
            for (api, ctx), mode in zip(pair, (0, a.mode)):
                assert api.vmod_set_gpu(ctx, mode) == 0
            gpu, track = pair[1]
            w, h = [(1921, 1079), (2559, 1440), (3840, 2160), (3072, 1729)][k % 4]
            bg = np.empty((h, w, 4), dtype=np.uint8)
            for i, t in enumerate((63, 1500, 777, 2700, 1520, 1520, 3000, 1500)):
                ref, got = [draw(engine, "region", t, i % 4, bg)[0] for engine in pair]
                assert ref[:2] == got[:2], (n, w, h, t, ref[:2], got[:2])
                if t < 3000:
                    assert len(ref[2]), (n, w, h, t, "blank")
                if ref[2] != got[2]:
                    x, y = [np.frombuffer(r[2], np.uint8) for r in (ref, got)]
                    j = int(np.flatnonzero(x != y)[0])
                    raise AssertionError((n, w, h, t, j, int(x[j]), int(y[j])))
                total += 1
            assert gpu.vmod_gpu_fallbacks(track) == 0
            dispatches = gpu.vmod_gpu_passes(track)
            passes += dispatches
            print(n, w, h, dispatches, "passes", flush=True)
    if a.mode == 2:
        assert passes > 0
    print(total, "edge comparisons,", passes, "passes")


if __name__ == "__main__":
    main()
