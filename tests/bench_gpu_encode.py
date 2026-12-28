"""Compare FFMS2 + AviSynth+ + x264 encodes with and without the GPU.

Requires FFmpeg with AviSynth+ support and libx264, FFprobe, FFMS2 and NumPy.
Each timed invocation includes process startup, source opening, decode, subtitle
loading, GPU initialization, filtering, encoding and writing the MP4. Generate and
index the source, compare raw frame hashes and hash the files outside the timer.
"""
import argparse
import csv
import json
import os
from pathlib import Path
import re
import subprocess
import tempfile
from time import perf_counter

from bench_pipeline import FF, check, inspect, sha
from check_particle_gpu import shutter


def experiment(args, work):
    n = 75
    out = args.out
    h, w = args.height, args.height*16//9
    pix = 'yuv420p10le' if args.depth == 10 else 'yuv420p'
    movie = work/'input.mp4'
    check(FF + ['-f', 'lavfi', '-i', f'testsrc2=size={w}x{h}:rate=25', '-frames:v', n, '-pix_fmt', pix,
                '-c:v', 'libx264', '-preset', 'veryfast', '-crf', 18, '-threads', 6, '-y', movie])
    ass = work/'particle.ass'
    ass.write_bytes(shutter(50000, 180))
    binaries = [args.before, args.after, args.ffms, *args.after.parent.glob('VSFilterMod.*.exe')]
    if args.old_auto:
        binaries.extend(args.before.parent.glob('VSFilterMod.*.exe'))
    info = dict(input=inspect(movie), source_sha256=sha(movie), ass_sha256=sha(ass),
                software={str(p): sha(p) for p in binaries},
                ffmpeg=check(['ffmpeg', '-version']).stdout.decode(errors='replace').splitlines()[0],
                args=vars(args), encoder=dict(name='libx264', preset=args.preset, crf=18, threads=6, decoder_threads=3))
    if info['input']['pix_fmt'] != pix:
        raise AssertionError(info['input'])
    modes = ['clean', 'old_cpu', 'cpu', 'auto']
    if args.old_auto:
        modes.insert(2, 'old_auto')
    for mode in modes:
        dll = args.before if mode.startswith('old_') else args.after
        script = (f'LoadPlugin("{args.ffms}")\n'
                  f'FFVideoSource("{movie}", cachefile="{work}/index.ffindex", threads=3)\n')
        if mode != 'clean':
            script = (f'LoadPlugin("{dll}")\n' + script +
                      f'TextSubMod("{ass}", accurate=true, utf8=true, blend_video=false)\n')
        (work/(mode+'.avs')).write_text(script, encoding='mbcs')

    def invoke(mode, label, flags):
        cmd = FF + ['-f', 'avisynth', '-i', work/(mode+'.avs'), '-map', '0:v:0', '-an', '-pix_fmt', pix, *flags]
        backend = 'auto' if mode.endswith('auto') else 'cpu'
        env = dict(os.environ, VSFILTERMOD_GPU_BACKEND=backend, VSFILTERMOD_NOISE_BACKEND=backend,
                   VSFILTERMOD_PARTICLE_BACKEND=backend, VSFILTERMOD_PARTICLE_TRACE='1',
                   VSFILTERMOD_NOISE_SPLIT='0')
        log = out/f'{label}-{mode}.log'
        with log.open('wb') as err:
            start = perf_counter()
            proc = subprocess.run(list(map(str, cmd)), env=env, stdout=subprocess.PIPE,
                                  stderr=err, timeout=600)
            elapsed = perf_counter()-start
        trace = log.read_text(encoding='utf-8', errors='replace')
        hits = trace.count('VSFM particles render ')
        if proc.returncode:
            raise RuntimeError(f'FFmpeg failed. See {log}\n{trace[-800:]}')
        if re.search(r'VSFM particles (?:mismatch|error|fallback|allocation) ', trace):
            raise AssertionError(log)
        if mode == 'auto' and args.require_device and not hits:
            raise AssertionError('no GPU reads in '+str(log))
        if backend == 'cpu' and hits:
            raise AssertionError(mode)
        return proc.stdout, elapsed, hits

    hashes = {}
    for mode in modes:
        raw, _, hits = invoke(mode, 'pixels', ['-c:v', 'rawvideo', '-threads', 1, '-f', 'framehash',
                                               '-hash', 'sha256', '-'])
        hashes[mode] = [line.split(',')[-1].strip() for line in raw.decode('ascii').splitlines()
                        if line and line[0] != '#']
        print(mode, len(hashes[mode]), 'frame hashes', hits, 'GPU', flush=True)
        if len(hashes[mode]) != n:
            raise AssertionError(mode)
        if mode == 'old_cpu' and hashes[mode] == hashes['clean']:
            raise AssertionError('no subtitles')
        if mode in ['old_auto', 'cpu', 'auto'] and hashes[mode] != hashes['old_cpu']:
            raise AssertionError('raw difference '+mode)
    (out/'raw.json').write_text(json.dumps(hashes, indent=2), encoding='utf8')

    output = work/'timed.mp4'
    enc = ['-c:v', 'libx264', '-preset', args.preset, '-crf', 18, '-threads', 6, '-map_metadata', '-1', '-y', output]
    with (out/'runs.csv').open('w', encoding='utf8', newline='') as stream:
        writer = csv.writer(stream, lineterminator='\n')
        writer.writerow(['run', 'order', 'mode', 'frames', 'elapsed_s', 'fps', 'particle_gpu', 'size', 'mp4_sha256'])
        for rep in range(args.runs):
            # In a full rotation every mode occupies each slot once.
            # Reverse the next block to balance carryover with five modes.
            indices = [0, 1, 4, 2, 3] if args.old_auto else [0, 1, 3, 2]
            if args.old_auto and rep // len(modes) % 2:
                indices.reverse()
            for order, i in enumerate(indices):
                mode = modes[(i+rep) % len(modes)]
                _, elapsed, hits = invoke(mode, str(rep+1), enc)
                size, digest = output.stat().st_size, sha(output)
                key = 'clean' if mode == 'clean' else 'subtitled'
                if key not in info:
                    meta = inspect(output)
                    expected = 'h264', w, h, pix, '25/1', n
                    actual = (meta['codec_name'], meta['width'], meta['height'], meta['pix_fmt'],
                              meta['avg_frame_rate'], int(meta['nb_read_frames']))
                    if actual != expected:
                        raise AssertionError(meta)
                    info[key] = dict(sha256=digest, bytes=size, meta=meta)
                if digest != info[key]['sha256']:
                    raise AssertionError('MP4 mismatch '+mode)
                writer.writerow([rep+1, order, mode, n, round(elapsed, 6), round(n/elapsed, 4), hits, size, digest])
                print(rep+1, mode, round(elapsed, 3), 'seconds', round(n/elapsed, 2), 'fps', hits, 'GPU', flush=True)
                stream.flush()
            (out/'settings.json').write_text(json.dumps(info, indent=2, default=str), encoding='utf8')


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for param in ['before', 'after', 'ffms']:
        parser.add_argument(param, type=lambda x: Path(x).resolve(strict=True))
    parser.add_argument('--runs', type=int, default=4)
    parser.add_argument('--out', type=Path, required=True)
    parser.add_argument('--height', type=int, choices=[1080, 2160], default=1080)
    parser.add_argument('--depth', type=int, choices=[8, 10], default=10)
    parser.add_argument('--preset', default='veryfast')
    parser.add_argument('--require-device', action='store_true')
    parser.add_argument('--old-auto', action='store_true', help='also encode with the previous GPU-enabled build')
    args = parser.parse_args()
    if args.runs <= 0:
        parser.error('need at least one run')
    args.out.mkdir(parents=True)
    with tempfile.TemporaryDirectory(prefix='vsfm-gpu-encode-') as folder:
        experiment(args, Path(folder))


if __name__ == '__main__':
    main()
