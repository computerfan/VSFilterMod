"""Time the x64 CSRI renderer in isolation. Run separately from run.py.

    python tests/bench.py --heights 1080 2160 --out bin/bench/main
    python tests/bench.py --compare old.dll --cases video video4 video_layer --heights 1080 2160
    python tests/bench.py --ass example.ass --start 3 --fps 24 --out bin/bench/own

Each case and round gets a new process. Only csri_render is timed for frame
statistics. .csv has pooled summaries, .json contains every measurement.
"""
import argparse
from contextlib import ExitStack
import csv
import ctypes as C
import hashlib
import json
import math
import os
from pathlib import Path
import platform
import random
import statistics
import subprocess
import sys
from time import perf_counter_ns, process_time_ns

from head import head, T

HERE = Path(__file__).resolve().parent
SAMPLES = HERE.parent / 'docs' / 'samples'
EXAMPLES = ('curves', 'dissolve', 'melt', 'smoke', 'ink', 'liquid', 'sand', 'splash', 'banner')
CASES = ('idle', 'dialogue', 'karaoke', 'draw600', 'draw600_t', 'turn', 'turn_blur',
         'bloom', 'rays', 'mask', 'fill', 'video', 'video4', 'video_layer',
         'noise', 'cards') + EXAMPLES


def workload(name):
    """Synthetic cases use the test styles at 1920x1080. Keep sample timing intact."""
    if name in EXAMPLES:
        return (SAMPLES / (name + '.ass')).read_bytes()
    if name in ('noise', 'cards'):
        # Remove either the cards (including their lights and camera) or the ground.
        lines = (SAMPLES / 'banner.ass').read_text(encoding='utf-8-sig').splitlines(True)
        return ''.join(s for s in lines if not s.startswith('Dialogue:') or
                       ((r'\1noise(' in s) == (name == 'noise'))).encode('utf-8-sig')
    tags = ''
    if name in ('idle', 'dialogue'):
        lines = [r'{\pos(960,939)\fs62\fnMicrosoft YaHei\bord3\shad2}风吹过一座沉睡的城。',
                 r'{\pos(960,1008)\fs48\bord2}The wind passes through a sleeping city.']
    elif name == 'karaoke':
        lines = []
        for i, c in enumerate('ABCDEFGHIJKLMNOPQRSTUVWXYZ'):
            t = 125 * i
            lines.append(r'{\pos(%d,870)\fs78\bord3\kf325\t(%d,%d,\fscy145\1c&H42CFFF&)'
                         r'\t(%d,%d,\fscy100\1c&HFFFFFF&)}%s' %
                         (110 + 68 * i, t, t + 120, t + 120, t + 340, c))
    elif name in ('draw600', 'draw600_t'):
        lines = []
        for i in range(600):
            x, y = 55 + (i % 30) * 60, 54 + (i // 30) * 50
            change = r'\t(0,4000,\1c&HFF8800&)' if name == 'draw600_t' else ''
            lines.append(r'{\move(%d,%d,%d,%d,0,4000)%s\p1}m 0 0 l 8 0 8 8 0 8' %
                         (x, y, x + 47, y + 29, change))
    elif name in ('turn', 'turn_blur'):
        blur = r'\blur20' if name == 'turn_blur' else ''
        lines = [r'{\pos(960,540)\fs250\bord8\frz-18\t(0,4000,\frz18)%s}ROTATION' % blur]
    elif name == 'bloom':
        lines = [r'{\move(%d,510,%d,560,0,4000)\fs128\1c&HFF9040&\bloom(6,0.8,5,1.3)}%s' %
                 (230 + 92 * i, 272 + 92 * i, c) for i, c in enumerate('ABCDEFGHIJKLMNOP')]
    elif name == 'rays':
        lines = [r'{\pos(960,540)\fs180\1c&H60B8FF&\rays(1.2,2.5,3,240,360)'
                 r'\t(0,4000,\rays(1.2,2.5,3,1680,360))}SUNRISE']
    elif name == 'mask':
        lines = [r'{\an7\move(70,335,930,335,0,4000)\group(m,hide)\p1}m 0 0 l 850 0 850 410 0 410',
                 r'{\pos(960,540)\mask(m)\fs210\bord3}REVEAL']
    elif name in ('fill', 'video', 'video4', 'video_layer'):
        source = 'out' if name == 'fill' else 'video(x + 18, y - 9)'
        target = 'on layer over' if name == 'video_layer' else 'on fill'
        tags = T(target, 'out = mix(%s, &HFF7020&, 0.4)' % source)
        lines = [r'{\pos(960,%d)\~my~a()\fs90}PRISM' % (540 + i * 106)
                 for i in range(4 if name == 'video4' else 1)]
    else:
        raise ValueError(name)
    start = '0:00:07.00' if name == 'idle' else '0:00:01.00'
    events = ''.join('Dialogue: 0,%s,0:00:09.00,Bare,,0,0,0,,%s\n' % (start, s) for s in lines)
    return (head(1920, 1080, tags) + events).encode('utf-8-sig')


def peak_mib():
    # PROCESS_MEMORY_COUNTERS, including the process, Python and both host frames.
    class Counters(C.Structure):
        _fields_ = [('cb', C.c_uint32), ('faults', C.c_uint32), ('sizes', C.c_size_t * 8)]
    info = Counters()
    info.cb = C.sizeof(info)
    if not C.windll.psapi.GetProcessMemoryInfo(C.c_void_p(-1), C.byref(info), info.cb):
        raise C.WinError()
    return round(info.sizes[0] / (1 << 20), 1)


def system_cpu():
    # 100 ns ticks across processors. Kernel time includes idle time on Windows.
    idle, kernel, user = (C.c_uint64() for _ in range(3))
    if not C.windll.kernel32.GetSystemTimes(C.byref(idle), C.byref(kernel), C.byref(user)):
        raise C.WinError()
    total = kernel.value + user.value
    return total, total - idle.value


def measure(a, name, height, round_no):
    import numpy as np
    from csri import Dll, Frame
    width = height * 16 // 9
    script = a.ass or workload(name)
    bg = np.empty((height, width, 4), dtype=np.uint8)
    bg[..., 0] = np.arange(width) % 137
    bg[..., 1] = (np.arange(height) % 173)[:, None]
    bg[..., 2] = 44
    bg[..., 3] = 255
    indices = list(range(1 + a.warmup, 1 + a.warmup + a.frames))
    if a.order == 'seek':
        random.Random(42).shuffle(indices)

    with ExitStack() as stack:
        targets = []
        for path in ([a.dll, a.compare] if a.compare else [a.dll]):
            dll = Dll(path)
            dst = bg.copy()
            frame = Frame(0x102)  # CSRI_F_BGR_ (Windows RGB32)
            frame.planes[0], frame.strides[0] = dst.ctypes.data, dst.strides[0]
            start = perf_counter_ns()
            sub = dll.open(script, renderer='vmoe-vsfiltermod_textsub', w=width, h=height)
            elapsed = perf_counter_ns() - start
            stack.callback(sub.close)
            targets.append((sub, C.byref(frame), dst, dict(open_ns=elapsed, render_ns=[])))
        if a.compare and targets[0][0].d._handle == targets[1][0].d._handle:
            raise ValueError('comparison needs two distinct DLLs')

        def draw(index, measured=False):
            when = a.start + index / a.fps
            # Alternate who goes first. Frame preparation and comparison are outside the timer.
            for sub, ptr, dst, record in (reversed(targets) if (index + round_no) % 2 else targets):
                np.copyto(dst, bg)
                render = sub.d.csri_render
                before = perf_counter_ns()
                render(sub.p, ptr, when)
                elapsed = perf_counter_ns() - before
                if measured:
                    record['render_ns'].append(elapsed)
                elif index == 0:
                    record['first_ns'] = elapsed
            if a.compare and not np.array_equal(targets[0][2].view(np.uint32), targets[1][2].view(np.uint32)):
                raise RuntimeError('%s %dp at %.6fs: frames differ' % (name, height, when))

        for i in range(1 + a.warmup):
            draw(i)
        total, busy = system_cpu()
        cpu = process_time_ns()
        for i in indices:
            draw(i, measured=True)
        process_ns = process_time_ns() - cpu
        end, used = system_cpu()
        # Approximate, particularly for short runs. Includes time between calls.
        other = (used - busy - process_ns / 100) / (end - total) if end > total else None
        peak = peak_mib()
        _, _, dst, record = targets[0]
        # Ignore the padding byte when checking that an active scene actually drew.
        pixels = int(np.count_nonzero(np.any(bg[..., :3] != dst[..., :3], axis=2)))
        if not a.ass and (pixels == 0) != (name == 'idle'):
            raise RuntimeError('unexpected last frame in %s (%d changed pixels)' % (name, pixels))
        if a.compare:
            record['before'] = targets[1][3]
        return dict(case=name, height=height, width=width, indices=indices, last_changed=pixels,
                    process_ns=process_ns, other_cpu_fraction=other,
                    last_sha256=hashlib.sha256(dst).hexdigest(), peak_mib=peak,
                    script_sha256=hashlib.sha256(Path(script).read_bytes() if a.ass else script).hexdigest(),
                    **record)


def timings(runs):
    ns = sorted(t for r in runs for t in r['render_ns'])

    def ms(n):
        return round(n / 1e6, 4)

    return dict(open_ms=ms(statistics.median(r['open_ns'] for r in runs)),
                first_ms=ms(statistics.median(r['first_ns'] for r in runs)),
                mean_ms=ms(statistics.mean(ns)), p50_ms=ms(statistics.median(ns)),
                p95_ms=ms(ns[math.ceil(0.95 * len(ns)) - 1]), max_ms=ms(ns[-1]),
                over60=sum(t * 60 > 1e9 for t in ns), over24=sum(t * 24 > 1e9 for t in ns),
                round_p50_ms='|'.join(str(ms(statistics.median(r['render_ns']))) for r in runs))


def summary(runs):
    load = [max(0, r['other_cpu_fraction']) for r in runs if r['other_cpu_fraction'] is not None]
    row = dict(case=runs[0]['case'], height=runs[0]['height'], n=sum(len(r['render_ns']) for r in runs),
               **timings(runs), other_cpu_pct=round(statistics.median(load) * 100, 1) if load else '',
               peak_mib=max(r['peak_mib'] for r in runs),
               last_hashes=len(set(r['last_sha256'] for r in runs)))
    if 'before' in runs[0]:
        old = timings([r['before'] for r in runs])
        row.update(('before_' + k, v) for k, v in old.items())
        pairs = [(r['before']['render_ns'], r['render_ns']) for r in runs]
        saved = [b - a for before, after in pairs for b, a in zip(before, after)]
        row.update(paired_saving_ms=round(statistics.median(saved) / 1e6, 4),
                   faster_frames=sum(d > 0 for d in saved),
                   faster_rounds=sum(statistics.median(b) > statistics.median(a) for b, a in pairs),
                   rounds=len(runs))
    return row


def main():
    default = HERE.parent / 'bin' / 'x64' / 'VSFilter' / 'Release (MOD)' / 'VSFilterMod.dll'
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument('--dll', type=Path, default=os.getenv('VSFILTERMOD_DLL') or default)
    p.add_argument('--compare', type=Path, metavar='OLD_DLL',
                   help='alternate old and current builds, check every frame byte for byte')
    group = p.add_mutually_exclusive_group()
    group.add_argument('--cases', choices=CASES, nargs='+')
    group.add_argument('--ass', type=Path, help='local file via csri_open_file, may contain blank frames')
    p.add_argument('--heights', type=int, nargs='+', choices=(720, 1080, 1440, 2160), default=[1080])
    p.add_argument('--frames', type=int, default=64)
    p.add_argument('--warmup', type=int, default=11, help='extra frames after the first')
    p.add_argument('--rounds', type=int, default=3)
    p.add_argument('--fps', type=float, default=25)
    p.add_argument('--start', type=float, default=1.04)
    p.add_argument('--order', choices=('play', 'seek'), default='play')
    p.add_argument('--out', type=Path, help='output prefix (default: bin/bench/baseline or comparison)')
    a = p.parse_args()
    if sys.flags.optimize:
        p.error('csri.py needs assertions enabled, remove -O')
    if (min(a.rounds, a.frames) < 1 or a.warmup < 0 or a.fps <= 0 or a.start < 0 or
            not math.isfinite(a.start + a.fps)):
        p.error('invalid timing, frame count or round count')
    if not a.ass and (a.start < 1 or a.start + (a.frames + a.warmup) / a.fps > 4.1):
        p.error('keep built-in scenes within 1.00 to 4.10 seconds to avoid inactive events')
    a.dll = str(a.dll.resolve(strict=True))
    if a.compare:
        a.compare = str(a.compare.resolve(strict=True))
        if os.path.samefile(a.dll, a.compare):
            p.error('--compare and --dll must refer to distinct DLL files')
    if not a.out:
        a.out = HERE.parent / 'bin' / 'bench' / ('comparison' if a.compare else 'baseline')
    if a.out.suffix.lower() in ('.json', '.csv'):
        a.out = a.out.with_suffix('')
    if a.ass:
        a.ass = str(a.ass.resolve(strict=True))
    cases = [Path(a.ass).name] if a.ass else a.cases or CASES
    jobs = list(dict.fromkeys((n, h) for h in a.heights for n in cases))
    data = dict(dll_sha256=hashlib.sha256(Path(a.dll).read_bytes()).hexdigest(),
                os=platform.platform(), cpu=os.getenv('PROCESSOR_IDENTIFIER'), threads=os.cpu_count(),
                python=platform.python_version(), options={k: v for k, v in vars(a).items()
                                                         if k not in ('dll', 'out', 'ass', 'compare')}, runs=[])
    if a.compare:
        data['before_dll_sha256'] = hashlib.sha256(Path(a.compare).read_bytes()).hexdigest()
    a.out.parent.mkdir(parents=True, exist_ok=True)
    for round_no in range(1, a.rounds + 1):
        order = jobs.copy()
        random.Random(42 + round_no).shuffle(order)
        for name, height in order:
            args = {k: v for k, v in vars(a).items() if k != 'out'}
            output = subprocess.check_output([sys.executable, '-X', 'utf8', __file__, '--worker'],
                                             input=json.dumps([args, name, height, round_no]), text=True, encoding='utf-8')
            r = json.loads(output)
            r['round'] = round_no
            data['runs'].append(r)
            print('%d/%d  %4dp  %-16s  p50 %9.4f ms   p95 %9.4f ms   last %d px' %
                  (round_no, a.rounds, height, name, statistics.median(r['render_ns']) / 1e6,
                   summary([r])['p95_ms'], r['last_changed']), flush=True)
            Path(str(a.out) + '.json').write_text(json.dumps(data, indent=2), encoding='utf-8')
    rows = [summary([r for r in data['runs'] if (r['case'], r['height']) == job]) for job in jobs]
    with Path(str(a.out) + '.csv').open('w', encoding='utf-8', newline='') as f:
        csv_out = csv.DictWriter(f, fieldnames=rows[0], lineterminator='\n')
        csv_out.writeheader()
        csv_out.writerows(rows)
    if any(row['last_hashes'] != 1 for row in rows):
        print('Warning: last-frame hashes differ between rounds. Inspect the JSON before comparing.')


if __name__ == '__main__':
    if sys.argv[1:] == ['--worker']:
        opts, case, h, round_no = json.load(sys.stdin)
        print(json.dumps(measure(argparse.Namespace(**opts), case, h, round_no)))
    else:
        main()
