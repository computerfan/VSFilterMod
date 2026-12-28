"""Measure an entire CSRI clip from a fresh process, including warm-up.

Each mode owns a Windows Job object for accounting only. CPU milliseconds
include the host, its compute threads and any legacy child processes. There is no
pre-roll, frame pacing, video decoding, display, or per-frame pixel hashing.
Use bench_gpu.py for the separate matched-frame equivalence pass.
"""
import argparse
import csv
import ctypes as C
import hashlib
import json
from pathlib import Path
import subprocess
import sys
import time

import numpy as np
from bench_gpu import CASES, MODES, Dll, Trace, Trial, source


class Accounting(C.Structure):
    _fields_ = [(k, C.c_int64) for k in ('user', 'kernel', 'user_period', 'kernel_period')] + [
        (k, C.c_uint32) for k in ('faults', 'total', 'active', 'terminated')]


class Job:
    def __init__(self):
        k = self.kernel = C.WinDLL('kernel32', use_last_error=True)
        k.CreateJobObjectW.argtypes = [C.c_void_p, C.c_wchar_p]
        k.CreateJobObjectW.restype = C.c_void_p
        k.GetCurrentProcess.restype = C.c_void_p
        k.AssignProcessToJobObject.argtypes = [C.c_void_p, C.c_void_p]
        k.QueryInformationJobObject.argtypes = [C.c_void_p, C.c_int, C.c_void_p, C.c_uint32, C.c_void_p]
        k.CloseHandle.argtypes = [C.c_void_p]
        self.handle = k.CreateJobObjectW(None, None)
        if not self.handle or not k.AssignProcessToJobObject(self.handle, k.GetCurrentProcess()):
            raise C.WinError(C.get_last_error())

    def sample(self):
        a = Accounting()
        if not self.kernel.QueryInformationJobObject(self.handle, 1, C.byref(a), C.sizeof(a), None):
            raise C.WinError(C.get_last_error())
        return (a.user+a.kernel)/10000, a.total

    def close(self):
        self.kernel.CloseHandle(self.handle)


def run(args):
    name = args.child
    dll = args.before if name.startswith('old_') else args.after
    w, h = map(int, args.size.lower().split('x'))
    data, _ = source(args)
    job = Job()
    module = Dll(str(dll.resolve()))
    trace = Trace(args.out/f'{args.index}-{name}.log')
    trial = None
    try:
        trial = Trial(module, name, data, w, h)
        observations = []
        cpu0, _ = job.sample()
        then = time.perf_counter_ns()
        for i in range(args.frames):
            ms = args.start+i*40
            t, particles, noise, _, _, local = trial.draw(ms, i, None, trace, str(i))
            observations.append([round(t, 6), particles, noise, local])
        wall = (time.perf_counter_ns()-then)/1e6
        cpu1, processes = job.sample()
        p = sum(v[1] == 'render' for v in observations)
        n = sum(any(s in ('vulkan', 'opengl') for s in v[2].split('+')) for v in observations)
        if not name.startswith('old_') and processes != 1:
            raise AssertionError('single-DLL candidate started a child process')
        times = np.array([v[0] for v in observations])
        result = dict(run=args.index, mode=name, frames=args.frames, processes=processes, open_ms=trial.open_ms,
                      first_ms=times[0], render_ms=float(times.sum()), elapsed_ms=wall,
                      cpu_ms=cpu1-cpu0, cpu_ms_frame=(cpu1-cpu0)/args.frames,
                      cores=(cpu1-cpu0)/wall, p50=float(np.median(times)), p95=float(np.percentile(times, 95)),
                      fps=1000/float(times.mean()), within40=int(sum(times <= 40)), particle_gpu=p, noise_gpu=n,
                      peak_particle_KiB=max(v[3] for v in observations),
                      source_sha256=hashlib.sha256(data).hexdigest(),
                      last_sha256=hashlib.sha256(trial.px).hexdigest())
        with (args.out/f'{args.index}-{name}.csv').open('w', newline='') as out:
            wr = csv.writer(out, lineterminator='\n')
            wr.writerow(['frame', 'time_ms', 'particles', 'noise', 'local_KiB'])
            for i, entry in enumerate(observations):
                wr.writerow([i, *entry])
        print(json.dumps(result))
    finally:
        trace.close()
        if trial:
            trial.track.close()
        job.close()


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument('before', type=Path)
    p.add_argument('after', type=Path)
    p.add_argument('--case', choices=CASES, default='particles')
    p.add_argument('--size', default='1920x1080')
    p.add_argument('--count', type=int, default=50000)
    p.add_argument('--angle', type=int, default=180)
    p.add_argument('--runs', type=int, default=3)
    p.add_argument('--modes', nargs='+', choices=[*MODES, 'default'], default=['old_cpu', 'cpu', 'auto'])
    p.add_argument('--start', type=int)
    p.add_argument('--frames', type=int, default=75)
    p.add_argument('--out', type=Path, required=True)
    p.add_argument('--ass', type=Path)
    p.add_argument('--child', help=argparse.SUPPRESS)
    p.add_argument('--index', type=int, help=argparse.SUPPRESS)
    args = p.parse_args()
    if min(args.runs, args.frames, args.count) < 1 or len(args.modes) != len(set(args.modes)):
        p.error('need positive counts and distinct modes')
    if args.start is None:
        args.start = 0 if args.case in ['particles', 'plain', 'axis', 'spin', 'mixed'] else 1100
    if args.child:
        return run(args)
    args.out.mkdir(parents=True, exist_ok=True)
    results = []
    for j in range(args.runs):
        start = j % len(args.modes)
        modes = args.modes[start:]+args.modes[:start]
        if j // len(modes) % 2:
            modes.reverse()
        for name in modes:
            child = [sys.executable, '-X', 'utf8', __file__, *sys.argv[1:], '--child', name, '--index', str(j+1)]
            row = json.loads(subprocess.check_output(child, timeout=300))
            results.append(row)
            if any(row[k] != results[0][k] for k in ('source_sha256', 'last_sha256')):
                raise AssertionError((name, 'script or last frame mismatch'))
            print(f"{j+1} {name} median {row['p50']:.2f} p95 {row['p95']:.2f} "
                  f"cpu-ms/frame {row['cpu_ms_frame']:.2f} GPU {row['particle_gpu']}/{row['noise_gpu']}", flush=True)
        with (args.out/'runs.csv').open('w', newline='', encoding='utf-8') as table:
            writer = csv.DictWriter(table, list(results[0]), lineterminator='\n')
            writer.writeheader()
            writer.writerows(results)
    (args.out/'settings.json').write_text(json.dumps(vars(args), default=str, indent=2), encoding='utf-8')


if __name__ == '__main__':
    main()
