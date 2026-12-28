"""Compare native CSRI frame times, capturing GPU decisions per frame.

Example (from the source root):
python tests/bench_gpu.py old/VSFilterMod.dll new/VSFilterMod.dll --out measurements
python tests/bench_gpu.py old/VSFilterMod.dll new/VSFilterMod.dll --out measurements --case mixed --size 3840x2160
An arbitrary ASS can be supplied with --ass and --start (milliseconds).
"""
import argparse
import csv
import ctypes as C
from datetime import datetime, timezone
import hashlib
import json
import msvcrt
import os
from pathlib import Path
import random
import re
import time

import numpy as np

from check_particle_gpu import scene, shutter
from csri import Dll, Frame

ROOT = Path(__file__).resolve().parents[1]
MODES = ['old_cpu', 'old_auto', 'cpu', 'auto', 'vulkan']
PATTERNS = {
    'cloud': '96,.45,3,4,.35,1.25,1,0,0,100,0',
    'marble': '64,.55,5,29,.74,1.72,1,1,21,138,0',
    'haze': '62,.35,5,1,0,1.42,1,0,0,100,0',
    'heavy': '48,.88,6,17,1.2,1.7,1,1,43,125,0',
}
CASES = ['particles', 'plain', 'axis', 'spin', 'mixed', 'banner', 'light', 'text', *PATTERNS]


def source(args):
    if args.ass:
        return args.ass.read_bytes(), 400
    if args.case == 'particles':
        return shutter(args.count, args.angle), 400
    if args.case in ('plain', 'axis', 'spin'):
        return scene(args.case, args.count), 400
    banner = (ROOT/'docs/samples/banner.ass').read_bytes()
    if args.case == 'banner':
        return banner, 1350
    noise = b'\n'.join(line for line in banner.splitlines()
                       if not line.startswith(b'Dialogue:') or rb'\1noise(' in line)+b'\n'
    template, = [line for line in noise.splitlines() if line.startswith(b'Dialogue:')]
    if args.case == 'text':
        small = (rb'{\an5\pos(960,540)\fs60\bord2\1noise(90,.42,3,9,.25,1.25,1,0,0,100,0,'
                 rb'&HFF5A2E&,&HF65C8B&,&HE04CC8&)}Small noise')
        return noise.replace(template, template.split(b'{')[0]+small), 1350
    if args.case == 'light':
        return noise, 1350
    pattern = PATTERNS['heavy' if args.case == 'mixed' else args.case]
    body = (r'\1noise('+pattern+r',&H674227&,&HCC8844&,&HCECC5A&,&H84DEFF&,&HFFE8F5&)\p1}'
            r'm 0 0 l 1920 0 1920 1080 0 1080').encode('ascii')
    line = template.split(rb'\1noise')[0]+body
    if args.case == 'mixed':
        line = line.replace(b'0:00:01.00,0:00:07.00,Banner,', b'0:00:00.00,0:00:03.00,Default,')
        return shutter(args.count, args.angle).replace(b'Dialogue:', line+b'\nDialogue:', 1), 400
    return noise.replace(template, line), 1350


def sha(data):
    return hashlib.sha256(data).hexdigest()


class Trace:
    """Use one local file handle, so every native trace belongs to one timed call."""
    def __init__(self, path):
        self.file = path.open('w+b', buffering=0)
        self.k = C.WinDLL('kernel32', use_last_error=True)
        self.k.GetStdHandle.restype = C.c_void_p
        self.k.SetStdHandle.argtypes = [C.c_int, C.c_void_p]
        self.previous = self.k.GetStdHandle(-12)
        if not self.k.SetStdHandle(-12, msvcrt.get_osfhandle(self.file.fileno())):
            raise C.WinError(C.get_last_error())

    def begin(self, name):
        self.file.write(('## '+name+'\n').encode('ascii'))
        self.offset = self.file.tell()

    def read(self):
        self.file.seek(self.offset)
        return self.file.read().decode('ascii', 'replace')

    def close(self):
        self.k.SetStdHandle(-12, self.previous)
        self.file.close()


class Trial:
    def __init__(self, module, name, data, w, h):
        self.name = name
        self.mode = name.removeprefix('old_')
        self.selected = 'cpu'
        self.pending = set()
        self.setup()
        self.px = np.empty((h, w, 4), np.uint8)
        self.frame = Frame(0x102)
        self.frame.planes[0] = self.px.ctypes.data
        self.frame.strides[0] = 4*w
        self.ptr = C.byref(self.frame)
        t = time.perf_counter_ns()
        self.track = module.open(data, w=w, h=h)
        self.open_ms = (time.perf_counter_ns()-t)/1e6

    def setup(self):
        # The selected DLL reads each setting on the first eligible draw of a host.
        mode = 'auto' if self.mode == 'split' else self.mode
        os.environ.update(VSFILTERMOD_GPU_BACKEND='cpu', VSFILTERMOD_PARTICLE_BACKEND=mode,
                          VSFILTERMOD_NOISE_BACKEND=mode, VSFILTERMOD_NOISE_TRACE='1',
                          VSFILTERMOD_PARTICLE_TRACE='1',
                          VSFILTERMOD_NOISE_SPLIT='1' if self.mode == 'split' else '0')

        if mode == 'default':
            for key in ('GPU', 'PARTICLE', 'NOISE'):
                os.environ.pop('VSFILTERMOD_' + key + '_BACKEND', None)

    def draw(self, ms, salt, background, trace, marker):
        self.setup()
        self.px.fill((salt*13+31) % 214)
        if background is not None:
            self.px[:, :, 2] = background
        trace.begin(f'{marker} {self.name}')
        sec = ms*.001
        render = self.track.d.csri_render
        t = time.perf_counter_ns()
        render(self.track.p, self.ptr, sec)
        elapsed = (time.perf_counter_ns()-t)/1e6
        log = trace.read()
        if re.search(r'VSFM \w+ (?:mismatch|unavailable|fallback|error|allocation) ', log):
            raise AssertionError((self.name, ms, log))
        if self.mode == 'cpu' and 'VSFM ' in log:
            raise AssertionError(('non-CPU reference', ms, log))
        for effect, event in re.findall(r'VSFM (particles|noise) ([a-z-]+) ', log):
            if event == 'launch':
                self.pending.add(effect)
            if event in ('cpu', 'selected', 'unsupported', 'render'):
                self.pending.discard(effect)
        particles = 'cpu'
        for action in ('launch', 'verified', 'unsupported', 'render'):
            if f'VSFM particles {action} ' in log:
                particles = action
        # The original noise worker reports only transitions after probing.
        # Keep that choice separate from confirmed per-frame execution.
        for choice in re.findall(r'VSFM noise selected backend=(\d+)', log):
            self.selected = ['cpu', 'vulkan', 'opengl'][int(choice)]
        calls = re.findall(r'VSFM noise render(-split|-probe)? backend=([12])', log)
        noise = '+'.join(('vulkan' if bit == '1' else 'opengl')+part for part, bit in calls) or 'cpu'
        if not calls and self.name.startswith('old_'):
            if 'VSFM noise verified ' in log:
                noise = 'probe'
            elif self.selected != 'cpu':
                noise = 'selected-'+self.selected
        def value(key):
            values = re.findall(rf'\b{key}=(\d+)', log)
            return max(map(int, values), default=0)
        return (round(elapsed, 6), particles, noise, value('jobs'), value('exceptions'), value('localKiB'))


def test(args):
    data, start = source(args)
    if args.start is not None:
        start = args.start
    w, h = map(int, args.size.lower().split('x'))
    label = args.name or (f'{args.case}-{args.angle}-{args.count}-{w}x{h}-{args.background}')
    dst = args.out/label
    dst.mkdir(parents=True, exist_ok=True)
    if args.save_ass:
        (dst/'scene.ass').write_bytes(data)
    modes = args.modes
    dlls = [Dll(str(d.resolve())) for d in (args.before, args.after)]
    background = np.arange(w, dtype=np.uint8) if args.background == 'ramp' else None
    trials = {}
    trace = Trace(dst/'backend.log')
    rows = []
    rng = random.Random(args.seed)
    sequence = []
    begin = datetime.now(timezone.utc).isoformat()
    fields = ('phase', 'run', 'frame', 'ms', 'order', 'mode', 'time_ms', 'particles',
              'noise', 'jobs', 'cpu_masks', 'local_KiB', 'equal')
    try:
        for mode in modes:
            module = dlls[0 if mode.startswith('old_') else 1]
            trials[mode] = Trial(module, mode, data, w, h)
        with (dst/'frames.csv').open('w', newline='', encoding='utf-8') as f:
            wr = csv.writer(f, lineterminator='\n')
            wr.writerow(fields)

            def draw(phase, run, i, ms):
                # Randomized blocks of cyclic orders give each mode an
                # equal number of first, last and intermediate slots.
                if not sequence:
                    keys = list(modes)
                    rng.shuffle(keys)
                    sequence.extend(keys[k:]+keys[:k] for k in range(len(keys)))
                    rng.shuffle(sequence)
                order = sequence.pop()
                cur = {}
                for rank, mode in enumerate(order):
                    stat = trials[mode].draw(ms, ms//40+run, background, trace, f'{phase} {run} {i} {ms}')
                    cur[mode] = (phase, run, i, ms, rank, mode, *stat)
                ref = trials[modes[0]].px
                if phase == 'first' and np.ptp(ref[:, :, :2]) == 0:
                    raise AssertionError('empty first frame')
                for mode in modes:
                    image = trials[mode].px
                    equal = np.array_equal(ref, image)
                    row = (*cur[mode], int(equal))
                    wr.writerow(row)
                    rows.append(dict(zip(fields, row)))
                    if not equal:
                        diff = np.abs(ref.astype(np.int16)-image)
                        raise AssertionError((label, phase, ms, mode, np.count_nonzero(diff),
                                              diff.max(), np.argwhere(diff)[:4]))

            draw('first', 0, 0, start)
            # Continuous draws, without a sleep. Include the initial wait
            # and CPU/GPU verification overhead in the startup measurements.
            warm = 0
            warm_start = time.monotonic()
            while (warm < 8 or (warm < 80 and time.monotonic()-warm_start < args.warmup)
                   or (any(t.pending for t in trials.values()) and time.monotonic()-warm_start < 11)):
                draw('startup', 0, warm, start+40*((warm+1) % min(args.frames, 24)))
                warm += 1
            if any(t.pending for t in trials.values()):
                raise AssertionError(('unfinished commissioning', {k: t.pending for k, t in trials.items()}))
            f.flush()
            for run in range(1, args.runs+1):
                sequence.clear()
                for i in range(args.frames):
                    draw('steady', run, i, start+i*40)
                for i, offset in enumerate((.84, .03, .61, .15, .97, .3)):
                    draw('seek', run, i, start+int(40*(args.frames-1)*offset))
                f.flush()
        results = {}
        for key, tr in trials.items():
            group = [r for r in rows if r['mode'] == key]
            hot = [r for r in group if r['phase'] == 'steady']
            durations = np.array([r['time_ms'] for r in hot])
            results[key] = dict(
                open_ms=tr.open_ms, first_ms=group[0]['time_ms'],
                startup_max=max(r['time_ms'] for r in group if r['phase'] in ('first', 'startup')),
                frames=len(hot), checked=len(group), p50=float(np.median(durations)),
                p95=float(np.percentile(durations, 95)), mean=float(durations.mean()),
                fps=float(1000/durations.mean()), within40=int(sum(durations <= 40)),
                within16=int(sum(durations <= 1000/60)),
                seek_p95=float(np.percentile([r['time_ms'] for r in group if r['phase'] == 'seek'], 95)),
                rounds=[float(np.median([r['time_ms'] for r in hot if r['run'] == k]))
                        for k in range(1, args.runs+1)],
                particle_gpu=sum(r['particles'] == 'render' for r in hot),
                particle_checks=sum(r['particles'] == 'verified' for r in hot),
                noise_gpu=sum(any(s in ('vulkan', 'opengl') for s in r['noise'].split('+')) for r in hot),
                noise_split=sum('-split' in r['noise'] for r in hot),
                noise_checks=sum('probe' in r['noise'] for r in hot),
                old_noise_selected=sum(r['noise'].startswith('selected-') for r in hot),
                local_max_KiB=max(r['local_KiB'] for r in hot),
                last_sha256=sha(tr.px))
        report = dict(name=label, begin=begin, end=datetime.now(timezone.utc).isoformat(),
                      args=vars(args), source_sha256=sha(data), start_ms=start, width=w, height=h,
                      binaries={str(p): sha(p.read_bytes()) for d in (args.before, args.after)
                                for p in [d, *d.parent.glob('VSFilterMod.*.exe')]},
                      startup_frames=warm, results=results)
        (dst/'summary.json').write_text(json.dumps(report, indent=2, default=str), encoding='utf-8')
        print(label, ' | '.join(f"{k} {v['p50']:.2f}/{v['p95']:.2f} ms "
                               f"P{v['particle_gpu']} N{v['noise_gpu']}/{v['frames']}"
                               for k, v in results.items()), flush=True)
    finally:
        trace.close()
        for tr in trials.values():
            tr.track.close()


def main():
    cli = argparse.ArgumentParser(description=__doc__)
    cli.add_argument('before', type=Path)
    cli.add_argument('after', type=Path)
    cli.add_argument('--out', type=Path, required=True)
    cli.add_argument('--name')
    cli.add_argument('--ass', type=Path)
    cli.add_argument('--start', type=int)
    cli.add_argument('--case', choices=CASES, default='particles')
    cli.add_argument('--count', type=int, default=50000)
    cli.add_argument('--angle', type=int, default=180)
    cli.add_argument('--size', default='1920x1080')
    cli.add_argument('--frames', type=int, default=32)
    cli.add_argument('--runs', type=int, default=3)
    cli.add_argument('--seed', type=int, default=7519)
    cli.add_argument('--warmup', type=float, default=1.15)
    cli.add_argument('--background', choices=['solid', 'ramp'], default='solid')
    cli.add_argument('--save-ass', action='store_true')
    cli.add_argument('--modes', nargs='+', choices=[*MODES, 'default', 'opengl', 'split', 'old_vulkan'], default=MODES)
    args = cli.parse_args()
    if (min(args.frames, args.count, args.runs) < 1 or len(set(args.modes)) < 2 or
            len(args.modes) != len(set(args.modes)) or args.angle not in range(721)):
        cli.error('need positive counts, distinct modes and an angle in 0..720')
    test(args)


if __name__ == '__main__':
    main()
