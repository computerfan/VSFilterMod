"""Optional Vulkan check. Compare RGBA output to CPU, time the full render call.

python gpu.py path/to/libass-vmod.dll [--benchmark] [--frames 24]
"""
import argparse
import ctypes as c
from pathlib import Path
from random import Random
from statistics import median
from time import perf_counter_ns

from interop import bind, head


def scene(width, height, effect, shape):
    line = r"{\an7\pos(10,14)\p1\bord0\shad0%s}%s" % (effect, shape)
    return (head(width, height, "") +
            "Dialogue: 0,0:00:00.00,0:00:09.00,Bare,,0,0,0,," + line + "\n").encode()


def noise_cases():
    rng = Random(73865)
    for i in range(96):
        w, h = [(287, 129), (352, 189), (642, 316), (481, 319)][i % 4]
        stops = ",".join("&H%08X&" % rng.randrange(1 << 32) for _ in range(rng.randrange(2, 9)))
        values = [rng.choice([.5, 1.2, 10, 19, 39.4, 40, 56, 77.73, 155, 980]),
                  rng.uniform(-4, 4), rng.randrange(1, 7), rng.randint(-10000, 10000),
                  rng.choice([0, .3, 1.8, .05]), rng.uniform(.4, 3), i // 2 % 2, i % 2,
                  rng.uniform(-180, 180), rng.choice([-350, -60, 0, 50, 100, 115, 160, 230]),
                  rng.uniform(-100, 100)]
        effect = r"\1noise(" + ",".join(map(str, values)) + "," + stops + r")\fad(1600,300)\1a&H37&"
        shape = "m 0 0 l %d 0 %d %d 0 %d" % (w+7, w, h+5, h-3)
        yield w, h, scene(w, h, effect, shape), rng.randrange(600, 8400)


def coverage_cases():
    for tag in (r"\blur3", r"\xblur6\yblur13", r"\blur30\dither1", r"\be5", r"\be12\dither1",
                r"\be7\blur8\bord8", r"\blur6\bord10\dither1", r"\xblur8", r"\yblur23"):
        yield 642, 361, scene(642, 361, tag, "m 0 0 l 382 20 404 184 150 154 0 95"), 1800


class Stream:
    def __init__(self, dll, mode):
        self.dll = dll
        self.handle = dll.vmod_create()
        assert self.handle
        assert dll.vmod_set_gpu(self.handle, mode) == 0, "Vulkan not available"

    def load(self, script, w, h):
        assert self.dll.vmod_load(self.handle, script, len(script)) == 0
        self.w, self.h = w, h
        self.pixels = c.create_string_buffer(4*w*h)

    def render(self, ms):
        start = perf_counter_ns()
        code = self.dll.vmod_render(self.handle, ms, self.pixels, len(self.pixels),
                                    self.w, self.h, self.w*4, 0, 0, None)
        elapsed = perf_counter_ns() - start
        assert code == 0 and not self.dll.vmod_gpu_fallbacks(self.handle), code
        return elapsed/1e6

    def passes(self):
        return self.dll.vmod_gpu_passes(self.handle)

    def close(self):
        self.dll.vmod_destroy(self.handle)


def compare(streams, frames, w, h, script, start, require=False):
    timings = [[] for _ in streams]
    counts = [s.passes() for s in streams]
    for s in streams:
        s.load(script, w, h)
    warmup = 3 if frames > 1 else 0
    for i in range(frames + warmup):
        ms = start + i*33
        # Alternate the order. Keep copying/comparing outside the timer.
        for j in range(len(streams)):
            k = (i + j) % len(streams)
            elapsed = streams[k].render(ms)
            if i >= warmup:
                timings[k].append(elapsed)
        reference = streams[0].pixels.raw
        for s in streams[1:]:
            assert s.pixels.raw == reference, (w, h, ms, script[-300:])
    passes = [s.passes()-n for s, n in zip(streams, counts)]
    if require:
        assert passes[-1] > 0, script[-300:]
    return [median(t) for t in timings], passes


def benchmark(streams, frames):
    print("Median ms, exact RGBA output, %d timed frames" % frames)
    print("size        effect                 CPU     auto   prefer    auto gain    passes (auto/prefer)")
    for w, h in ((640, 360), (1280, 720), (1920, 1080)):
        rw, rh = int(w*.84), int(h*.67)
        shape = "m 0 0 l %d 40 %d %d 210 %d 15 76" % (rw, rw-34, rh, rh-30)
        for tag in (r"\blur9", r"\be10", r"\be25", r"\be60", r"\1noise(74,.85,1,78)",
                    r"\1noise(74,.85,3,78)", r"\1noise(74,.85,6,78,1)"):
            script = scene(w, h, tag if "noise" in tag else tag+r"\t(0,6000,\frz15)", shape)
            (cpu, auto, prefer), (_, a, p) = compare(streams, frames, w, h, script, 1000)
            print("%4dx%-4d   %-18s  %7.2f  %7.2f  %7.2f     %5.2fx     %d/%d" %
                  (w, h, tag, cpu, auto, prefer, cpu/auto, a, p), flush=True)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("library", type=Path)
    parser.add_argument("--benchmark", action="store_true")
    parser.add_argument("--frames", type=int, default=24)
    args = parser.parse_args()
    assert args.frames > 0
    dll = bind(args.library)
    streams = []
    try:
        for mode in range(3):
            streams.append(Stream(dll, mode))
        ctx = streams[2].handle
        features = dll.vmod_gpu_features(ctx)
        print(dll.vmod_gpu_name(ctx).decode(), "features", features)
        assert features & 3 == 3
        for case in coverage_cases():
            compare(streams, 1, *case, require=True)
        assert streams[1].passes() == 0
        print("9 coverage cases passed")
        if features & 4:
            for case in noise_cases():
                compare(streams, 1, *case, require=True)
            print("96 noise cases passed")
        if args.benchmark:
            benchmark(streams, args.frames)
    finally:
        for s in streams:
            s.close()


if __name__ == "__main__":
    main()
