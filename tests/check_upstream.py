r"""Compare two x64 CSRI builds on scale-sensitive effects at multiple resolutions.

Use the upstream DLL as the first argument. A mismatch is always a failure,
including a one-level change in one channel. Run check_particle_gpu.py and
check_noise_gpu.py with --reference for workloads that can use a worker.
"""
import argparse
import csv
import hashlib
from pathlib import Path
import sys

import numpy as np

from csri import Dll
from head import head


def cases():
    box = r'{\an7\pos(154,87)\1c&H5772F8&%s\p1}m 0 0 l 153 0 153 88 0 88'
    for name, tags in [
        ('blur', r'\blur3.25\bord1.5\shad4'),
        ('be', r'\be1.2\t(0,2000,\be4)'),
        ('shift', r'\fsvp-7\fshp12\t(0,2000,\fsvp13)'),
        ('jitter', r'\jitter(10.5,3.25,0,14.75,40.5,3)'),
        ('shadow', r'\bord0.001\shad9\4c&H1070AE&'),
    ]:
        yield name, [box % tags]
    yield 'perspective', [r'{\an5\pos(240,135)\frx26\fry-45\bord1\fs56}Angle']
    yield 'large', [r'{\an5\pos(240,135)\fs350\fscx37\fscy33\embolden(3)}Big']
    yield 'p2', [r'{\an5\pos(240,135)\fry40\frx15\p2}m 0 0 l 330 0 284 160 0 180']
    yield 'rays', [r'{\an5\move(50,135,420,135,0,2000)\fs45\rays(1,.25,3)\motionblur(360)}Light']
    yield 'aperture', [r'{\camera\dof(340,36,5,15,1,.75)}', r'{\3d\an5\pos(240,135)\fs62}Focus']
    yield 'card', [
        r'{\camera\cpos(290,125,-620)\ctarget(240,135,0)}',
        r'{\an7\pos(0,0)\group(m,hide)\p1}m 0 0 l 243 0 243 162 0 162',
        r'{\3d\an7\pos(170,100)\fry41\mask(m,card)\p1}m 0 0 l 186 0 186 102 0 102',
    ]


def renderers(dlls, data, w, h, times):
    tracks = []
    try:
        for dll in dlls:
            tracks.append(dll.open(data, w=w, h=h))
        for ms in times:
            yield ms, [track.draw(ms/1000, (37, 64, 139)) for track in tracks]
    finally:
        for track in tracks:
            track.close()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('reference', type=Path)
    parser.add_argument('candidate', type=Path)
    args = parser.parse_args()
    if args.reference.samefile(args.candidate):
        parser.error('select a separate reference DLL')
    dlls = [Dll(str(p)) for p in (args.reference, args.candidate)]
    report = csv.writer(sys.stdout, lineterminator='\n')
    report.writerow(('scene', 'width', 'height', 'layout', 'ms', 'different_pixels',
                     'maximum_delta', 'reference_sha256', 'candidate_sha256'))
    frames = failures = 0
    for name, lines in cases():
        configs = [(480, 270, False), (1280, 720, False), (1280, 720, True)]
        if name not in ('rays', 'aperture', 'card'):
            configs.append((3840, 2160, False))
        for w, h, layout in configs:
            extra = 'VideoFPS: 25\n' + ('LayoutResX: 960\nLayoutResY: 540\n' if layout else '')
            events = ''.join(f'Dialogue: {i},0:00:00.00,0:00:03.00,Bare,,0,0,0,,{line}\n'
                             for i, line in enumerate(lines))
            data = (head(480, 270, extra) + events).encode('utf-8-sig')
            times = (1301, 320, 1999, 1301)
            for ms, (ref, actual) in renderers(dlls, data, w, h, times):
                if not np.ptp(ref[:, :, 0]):
                    raise AssertionError((name, w, h, ms, 'empty reference'))
                diff = peak = 0
                if not np.array_equal(ref, actual):
                    delta = np.abs(ref.astype(np.int16) - actual)
                    diff = np.count_nonzero(np.any(delta, axis=-1))
                    peak = delta.max()
                    failures += 1
                report.writerow((name, w, h, int(layout), ms, diff, peak,
                                 hashlib.sha256(ref).hexdigest(), hashlib.sha256(actual).hexdigest()))
                frames += 1
    print(f'{frames} frames, {failures} differ', file=sys.stderr)
    return int(bool(failures))


if __name__ == '__main__':
    sys.exit(main())
