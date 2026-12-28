"""Render a 3 s, 25 fps 1080p YUV420P10 clip in actual host processes.
The pixel passes compare every plane. Uncached sequential timings include
device startup and CPU commissioning, without sleeps. Requires VapourSynth
and/or the helper built from tests/avs_frames.cpp.
"""
import argparse
import csv
import hashlib
import io
import json
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import time

import numpy as np

N = 75


def vapoursynth(dll, ass, pixels):
    import vapoursynth as vs
    core = vs.core
    core.num_threads = 3
    core.std.LoadPlugin(path=str(dll))
    clip = core.std.BlankClip(width=1920, height=1080, format=vs.YUV420P10, length=N,
                              color=[234, 488, 779], fpsnum=25, fpsden=1)
    result = core.vsfm.TextSubMod(clip, file=str(ass), accurate=True)
    values = []
    for i in range(N):
        before = time.perf_counter_ns()
        with result.get_frame(i) as frame:
            dt = (time.perf_counter_ns()-before)/1e6
            if pixels:
                h = hashlib.sha256()
                for plane in frame:
                    h.update(bytes(plane))
                values.append(h.hexdigest())
            else:
                values.append(dt)
    print(json.dumps(values))


def invoke(engine, args, dll, ass, mode, output, log):
    env = dict(os.environ, VSFILTERMOD_GPU_BACKEND=mode, VSFILTERMOD_NOISE_BACKEND=mode,
               VSFILTERMOD_PARTICLE_BACKEND=mode, VSFILTERMOD_PARTICLE_TRACE='1',
               VSFILTERMOD_NOISE_TRACE='1', VSFILTERMOD_NOISE_SPLIT='0')
    if mode == 'default':
        for effect in ('GPU', 'NOISE', 'PARTICLE'):
            env.pop('VSFILTERMOD_' + effect + '_BACKEND', None)
    if engine == 'vs':
        cmd = [sys.executable, '-X', 'utf8', __file__, '--child', dll, ass, output]
    else:
        cmd = [args.avs, dll, ass, 'YUV420P10', '1920', '1080', str(N), '1', '0', output]
    with log.open('wb') as err:
        if engine == 'avs' and output == 'pixels':
            # Consume the helper's stdout without keeping two raw clips in RAM.
            with tempfile.TemporaryFile() as tmp:
                subprocess.run(cmd, env=env, stderr=err, stdout=tmp, check=True, timeout=300)
                size = 1920*1080*3
                assert tmp.tell() == size*N
                tmp.seek(0)
                values = [hashlib.sha256(tmp.read(size)).hexdigest() for _ in range(N)]
        else:
            run = subprocess.run(cmd, env=env, stdout=subprocess.PIPE, stderr=err, check=True, timeout=300)
            if engine == 'vs':
                values = json.loads(run.stdout)
            else:
                rows = csv.DictReader(io.StringIO(run.stdout.decode('ascii')))
                values = [float(row['milliseconds']) for row in rows]
    trace = log.read_text(encoding='utf-8', errors='replace')
    if len(values) != N or any(k in trace for k in (' mismatch ', ' fallback ', ' unavailable ', ' error ')):
        raise AssertionError(log)
    rendered = trace.count('VSFM particles render ')
    noise = trace.count('VSFM noise render ')
    if args.require_device and dll == args.after and mode != 'cpu' and not rendered:
        raise AssertionError(f'no confirmed particle render in {log}')
    return values, rendered, noise


def main():
    if sys.argv[1:2] == ['--child']:
        return vapoursynth(sys.argv[2], sys.argv[3], sys.argv[4] == 'pixels')
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('before', type=Path)
    parser.add_argument('after', type=Path)
    parser.add_argument('--avs', type=Path, help='path to avs_frames.exe')
    parser.add_argument('--engines', nargs='+', choices=['avs', 'vs'], default=['vs'])
    parser.add_argument('--runs', type=int, default=3)
    parser.add_argument('--require-device', action='store_true')
    parser.add_argument('--implicit', action='store_true', help='leave backend preferences unset in the candidate')
    parser.add_argument('--old-auto', action='store_true', help='also time the previous GPU-enabled build')
    parser.add_argument('--out', type=Path, required=True)
    parser.add_argument('--ass', type=Path)
    args = parser.parse_args()
    if 'avs' in args.engines and not args.avs:
        parser.error('supply --avs for AviSynth+')
    if args.runs < 1:
        parser.error('need at least one run')
    args.before, args.after = args.before.resolve(), args.after.resolve()
    args.out.mkdir(exist_ok=True, parents=True)
    with tempfile.TemporaryDirectory(prefix='vsfm-gpu-') as wd:
        ass = args.ass.resolve() if args.ass else Path(wd)/'particle.ass'
        if not args.ass:
            from check_particle_gpu import shutter
            ass.write_bytes(shutter(50000, 180))
        for engine in args.engines:
            automatic = 'default' if args.implicit else 'auto'
            candidates = [('old_cpu', args.before, 'cpu'), ('cpu', args.after, 'cpu'),
                          (automatic, args.after, automatic)]
            if args.old_auto:
                candidates.insert(1, ('old_auto', args.before, 'auto'))
            hashes = {}
            for name, dll, mode in candidates:
                log = args.out/f'{engine}-{name}-pixels.log'
                hashes[name], _, _ = invoke(engine, args, dll, ass, mode, 'pixels', log)
                differences = [i for i in range(N) if hashes['old_cpu'][i] != hashes[name][i]]
                if differences:
                    raise AssertionError((engine, name, differences))
            (args.out/f'{engine}-pixels.json').write_text(json.dumps(hashes, indent=2), encoding='utf-8')
            print(engine, N, 'identical frames', flush=True)
            with (args.out/f'{engine}.csv').open('w', newline='') as f:
                wr = csv.writer(f, lineterminator='\n')
                wr.writerow(['run', 'mode', 'order', 'frame', 'time_ms', 'run_particle_gpu', 'run_noise_gpu'])
                for run in range(1, args.runs+1):
                    # Rotate the starting mode and reverse the next block.
                    start = (run - 1) % len(candidates)
                    modes = candidates[start:] + candidates[:start]
                    if (run - 1) // len(candidates) % 2:
                        modes.reverse()
                    for order, (name, dll, mode) in enumerate(modes):
                        log = args.out/f'{engine}-{name}-{run}.log'
                        ms, n, noise = invoke(engine, args, dll, ass, mode, 'time', log)
                        for frame, t in enumerate(ms):
                            wr.writerow([run, name, order, frame, round(t, 6), n, noise])
                        f.flush()
                        print(engine, name, run, 'P50/P95', np.round(np.percentile(ms, [50, 95]), 2),
                              'GPU', n, noise, flush=True)


if __name__ == '__main__':
    main()
