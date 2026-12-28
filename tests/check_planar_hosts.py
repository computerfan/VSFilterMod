"""Compare large planar overlays in real VapourSynth and AviSynth+ hosts.

Run with BEFORE.dll AFTER.dll --out planar.json [--avs avs_frames.exe].
The old and new libraries never share the same process. Both runs include
partially transparent chroma pairs, non-zero offsets and an inactive frame.
"""
import argparse
import hashlib
import json
from pathlib import Path
import subprocess
import sys
import tempfile

import numpy as np
from head import head

MATRICES = ['TV.601', 'PC.601', 'TV.709', 'PC.709', 'TV.2020', 'PC.2020']
FRAMES = 6


def cases():
    for matrix in MATRICES:
        for sampling in (420, 422, 444):
            w = 677 if sampling == 444 else 678
            h = 394 if sampling == 420 else 395
            for depth in (8, 10, 16):
                fmt = f'YUV{sampling}P{depth}'
                for acc in range(1 if depth == 8 else 2):
                    yield matrix, fmt, w, h, acc


def script(matrix):
    content = head(678, 394, 'YCbCr Matrix: '+matrix)
    # The first layer crosses the 131072-pixel threshold. The sparse
    # second half leaves fully transparent groups between opaque edges.
    for layer, end, tags, path in [
        (0, 12, r'\an7\move(1,5,53,11)\1c&HEA420D&\1a&H8B&\clip(7,13,663,377)',
         'm 0 0 l 674 0 674 385 0 385'),
        (1, 20, r'\an7\pos(9,7)\1c&H00FFFF&\bord1.5\blur1.33\shad1.125\3c&HFF0000&',
         'm 0 0 l 632 323 652 356 4 19'),
        (2, 20, r'\an7\pos(5,8)\1c&HF70C81&\fad(0,125)\t(0,200,\1c&HDE0798&)',
         'm 19 367 l 546 0 638 1 45 369'),
        (3, 20, r'\an7\pos(376,81)\1c&H00ED00&\1a&HFE&',
         'm 0 0 l 132 0 132 154 0 154'),
    ]:
        content += (f'Dialogue: {layer},0:00:00.00,0:00:00.{end:02d},Bare,,0,0,0,,'
                    + '{'+tags+r'\p1}'+path+'\n')
    return content.encode('utf-8-sig')


def digest(frame):
    return [hashlib.sha256(bytes(p)).hexdigest() for p in frame]


def vapoursynth(dll, directory):
    import vapoursynth as vs
    core = vs.core
    core.num_threads = 4
    core.std.LoadPlugin(path=str(dll))

    def pattern(n, f):
        frame = f.copy()
        mask = (1 << frame.format.bits_per_sample) - 1
        for p, plane in enumerate(frame):
            arr = np.asarray(plane)
            y, x = np.ogrid[:arr.shape[0], :arr.shape[1]]
            arr[:] = ((x*397 + y*123 + n*3737 + p*7879) ^ (x*y)) & mask
        return frame

    results = {}
    # Exercise simultaneous reads of different matrices/ranges.
    queue = []
    for matrix, fmt, w, h, accurate in sorted(cases(), key=lambda c: c[1:]):
        src = core.std.BlankClip(width=w, height=h, format=getattr(vs, fmt),
                                  length=FRAMES, fpsnum=25, fpsden=1)
        src = core.std.ModifyFrame(src, clips=src, selector=pattern)
        result = core.vsfm.TextSubMod(src, file=str(directory/(matrix+'.ass')), accurate=accurate)
        key = f'{matrix}/{fmt}/{accurate}'
        jobs = [result.get_frame_async(i) for i in (0, 4, 1, 3, 2, 5)]
        queue.append((key, src, result, jobs))
        if len(queue) == 3:
            for name, source, clip, pending in queue:
                frames = []
                for job in pending:
                    with job.result(timeout=60) as f:
                        frames.append(digest(f))
                with source.get_frame(5) as idle, source.get_frame(0) as active:
                    if frames[-1] != digest(idle) or frames[0] == digest(active):
                        raise AssertionError((name, 'inactive or empty'))
                results[name] = frames
            queue.clear()
    if queue:
        raise AssertionError('incomplete group')
    print(json.dumps(results))


def main():
    if sys.argv[1:2] == ['--vs']:
        return vapoursynth(Path(sys.argv[2]), Path(sys.argv[3]))
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('before', type=Path)
    parser.add_argument('after', type=Path)
    parser.add_argument('--avs', dest='helper', type=Path)
    parser.add_argument('--out', type=Path, required=True)
    args = parser.parse_args()
    with tempfile.TemporaryDirectory(prefix='vsfm-large-') as tmp:
        wd = Path(tmp)
        for matrix in MATRICES:
            (wd/(matrix+'.ass')).write_bytes(script(matrix))
        hashes = {}
        for name, dll in [('before', args.before), ('after', args.after)]:
            child = [sys.executable, '-X', 'utf8', __file__, '--vs', dll.resolve(), wd]
            hashes[name] = json.loads(subprocess.check_output(child, timeout=180))
        for key, expected in hashes['before'].items():
            if expected != hashes['after'][key]:
                raise AssertionError(('VapourSynth', key, expected, hashes['after'][key]))
        if hashes['before'] != hashes['after'] or len(set(map(str, hashes['before'].values()))) != len(list(cases())):
            raise AssertionError('expected a distinct result for every format, range and accuracy')
        results = dict(vapoursynth=hashes['after'])
        print('VapourSynth', len(results['vapoursynth'])*FRAMES, 'frames identical', flush=True)
        if args.helper:
            from bench_avisynth import run
            avs = results['avisynth'] = {}
            for matrix, fmt, w, h, acc in cases():
                key = f'{matrix}/{fmt}/{acc}'
                params = (wd/(matrix+'.ass'), fmt, w, h, FRAMES, acc, 1 if w%2 else 2)
                ref = run(args, args.before, *params)
                out = run(args, args.after, *params)
                if ref != out:
                    raise AssertionError(('AviSynth+', key, 'raw planes differ'))
                avs[key] = hashlib.sha256(out).hexdigest()
            print('AviSynth+', len(avs)*FRAMES, 'frames identical', flush=True)
        args.out.write_text(json.dumps(results, indent=2)+'\n', encoding='utf-8')


if __name__ == '__main__':
    main()
