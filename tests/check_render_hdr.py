"""Exercise the native HDR pass through VapourSynth in isolated x64 hosts.

python tests/check_render_hdr.py main.dll candidate.dll
"""
import argparse
import os
from pathlib import Path
import subprocess
import sys
from tempfile import TemporaryDirectory

import numpy as np
from tag_scenes import tag_inputs

FRAMES = (66, 81, 99)
PASSES = (0, 800, -1)
WIDTH, HEIGHT = 1920, 1080
SHAPE = (len(PASSES), 2, len(FRAMES), 3, HEIGHT, WIDTH)


def render(path, directory, mode, renderer):
    for key in list(os.environ):
        if key.startswith('VSFILTERMOD_'):
            del os.environ[key]
    os.environ['VSFILTERMOD_GPU_BACKEND'] = mode
    import vapoursynth as vs
    core = vs.core
    core.num_threads = 1
    core.max_cache_size = 128
    if hasattr(core, 'vsfm'):
        raise RuntimeError('Use a VapourSynth environment without an auto-loaded VSFilterMod')
    core.std.LoadPlugin(str(path.resolve()))
    source = core.std.BlankClip(width=WIDTH, height=HEIGHT, length=126, fpsnum=30, fpsden=1,
                                format=vs.RGB24, color=[52, 35, 23])
    options = {'renderer': renderer} if renderer else {}
    for hdr in PASSES:
        for name in ('tag.ass', 'control.ass'):
            clip = core.vsfm.TextSubMod(source, file=str(directory / name), hdr=hdr,
                                        gpu=int(mode == 'auto'), **options)
            for n in FRAMES:
                frame = clip.get_frame(n)
                for plane in range(3):
                    sys.stdout.buffer.write(memoryview(frame[plane]).tobytes())
                del frame
            del clip


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('baseline', type=Path)
    parser.add_argument('candidate', type=Path)
    parser.add_argument('--candidate-renderer', help='override the TextSubMod renderer on the candidate')
    parser.add_argument('--child', choices=['cpu', 'auto'], help=argparse.SUPPRESS)
    args = parser.parse_args()
    if args.child:
        render(args.baseline, args.candidate, args.child, args.candidate_renderer)
        return
    with TemporaryDirectory() as directory:
        _, tagged, control, _ = next(item for item in tag_inputs() if item[0] == 'hdr')
        (Path(directory) / 'tag.ass').write_bytes(tagged)
        (Path(directory) / 'control.ass').write_bytes(control)
        for mode in ('cpu', 'auto'):
            def read(dll, renderer=None):
                cmd = [sys.executable, '-B', '-X', 'utf8', __file__, str(dll), directory, '--child', mode]
                if renderer:
                    cmd.extend(['--candidate-renderer', renderer])
                return np.frombuffer(subprocess.check_output(cmd), np.uint8).reshape(SHAPE)
            before, after = read(args.baseline), read(args.candidate, args.candidate_renderer)
            for i, hdr in enumerate(PASSES):
                for frame, n in enumerate(FRAMES):
                    if not np.array_equal(before[i, :, frame], after[i, :, frame]):
                        raise AssertionError((mode, hdr, n, 'different output'))
                    changed = (before[i, 0, frame] != before[i, 1, frame]).any(axis=0).sum()
                    if bool(changed) != (hdr == 800):
                        raise AssertionError((mode, hdr, n, 'unexpected HDR activation', changed))
                    print('ok', mode, hdr, n, 'pixels changed by tag', changed)
            del before, after


if __name__ == '__main__':
    main()
