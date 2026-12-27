"""Draw random scripts with two builds on YUV and RGB clips in VapourSynth: every byte of every plane has to be the same.

    python tests/check_vapoursynth.py old.dll new.dll --vspipe C:/VapourSynth/vspipe.exe

4:2:0, 4:2:2 and 4:4:4 with 8, 10 and 16 bits, and RGB24, in even and odd sizes, with and without the arguments
accurate and blend_video of TextSubMod, each as an ordinary picture and as the two passes of an HDR render (argument hdr:
the light beyond SDR white, and what covers it). The clips are tiles of random colours. VapourSynth has to be of the same kind
(64-bit) as the two builds. The exit code is 1 when anything differs."""
import argparse
import json
from pathlib import Path
import random
import shutil
import subprocess
import sys
import tempfile

import numpy as np

from random_script import Maker

FORMATS = ['YUV%sP%d' % (s, bits) for bits in (8, 10, 16) for s in ('420', '422', '444')] + ['RGB24']
HDR = [0, 800, -1]  # TextSubMod's hdr: an ordinary picture, the light pass and the occluder pass
# run by VapourSynth's own Python, once for each build
CLIPS = r'''
import json, random
import vapoursynth as vs
core = vs.core
core.num_threads = 2
job = json.load(open(%r, encoding='utf-8'))
core.std.LoadPlugin(job['dll'])

def tiles(name, w, h, seed):
    bits = 8 if name == 'RGB24' else int(name.split('P')[1])
    r, rows = random.Random(seed), []
    for y in range(0, h, 32):
        cells, x = [], 0
        while x < w:
            n = min(r.choice([16, 32, 48]), w - x)
            cells.append(core.std.BlankClip(width=n, height=min(32, h - y), format=getattr(vs, name), length=120, fpsnum=24,
                                            fpsden=1, color=[r.randrange(1 << bits) for _ in range(3)]))
            x += n
        rows.append(core.std.StackHorizontal(cells) if len(cells) > 1 else cells[0])
    return core.std.StackVertical(rows)

with open(job['out'], 'wb') as out:
    for c in job['cases']:
        for hdr in job['hdr']:
            clip = core.vsfm.TextSubMod(tiles(c['format'], c['w'], c['h'], c['seed']), file=c['file'], accurate=c['accurate'],
                                        blend_video=c['blend_video'], hdr=hdr)
            for n in c['frames']:
                f = clip.get_frame(n)
                for i in range(3):
                    out.write(memoryview(f.get_read_array(i) if hasattr(f, 'get_read_array') else f[i]).tobytes())
core.std.BlankClip(width=16, height=16, length=1).set_output()
'''


def planes(c):
    """the samples of each plane, and the bytes of one"""
    w, h, f = c['w'], c['h'], c['format']
    small = {'420': w // 2 * (h // 2), '422': w // 2 * h}.get(f[3:6], w * h)
    return (w * h, small, small), 2 if f.endswith(('P10', 'P16')) else 1


def cases(count, seed, folder):
    for i in range(count):
        rng, f = random.Random('%d %d' % (seed, i)), FORMATS[i % len(FORMATS)]
        sizes = [(384, 216), (386, 218), (640, 362), (382, 214)]
        sizes += [(383, 217), (385, 215)] if '444' in f else [(386, 217)] if '422' in f else []
        w, h = rng.choice(sizes)
        path = folder / ('%d.ass' % i)
        path.write_bytes(Maker(rng).script().encode('utf-8-sig'))
        yield dict(file=str(path), format=f, w=w, h=h, accurate=rng.randrange(2), seed=rng.randrange(1 << 30),
                   blend_video=i // len(FORMATS) % 2 if f == 'RGB24' else 0, frames=[rng.randrange(3, 115) for _ in range(3)])


def main():
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument('before', type=Path)
    p.add_argument('after', type=Path)
    p.add_argument('--vspipe', default=shutil.which('vspipe'), help='vspipe.exe, where it is not on the PATH')
    p.add_argument('--cases', type=int, default=50)
    p.add_argument('--seed', type=int, default=1)
    a = p.parse_args()
    if a.before.samefile(a.after) or a.cases < 1 or not a.vspipe:
        p.error('two different builds, positive cases and vspipe.exe required')
    with tempfile.TemporaryDirectory() as temp:
        folder, runs = Path(temp), []
        todo = list(cases(a.cases, a.seed, folder))
        for name, dll in (('before', a.before), ('after', a.after)):
            job, script = folder / (name + '.json'), folder / (name + '.vpy')
            job.write_text(json.dumps(dict(dll=str(dll.resolve()), out=str(folder / name), cases=todo, hdr=HDR)), encoding='utf-8')
            script.write_text(CLIPS % str(job), encoding='utf-8')
            runs.append(subprocess.Popen([a.vspipe, str(script), '-'], stdout=subprocess.DEVNULL, stderr=subprocess.PIPE))
        said = [r.communicate()[1].decode('utf-8', 'replace') for r in runs]
        need = len(HDR) * sum(len(c['frames']) * sum(planes(c)[0]) * planes(c)[1] for c in todo)
        for name, r, text in zip(('before', 'after'), runs, said):
            path = folder / name
            if r.returncode or not path.is_file() or path.stat().st_size != need:
                sys.exit('%s: VapourSynth ended with %d\n%s' % (name, r.returncode, text[-2000:]))
        old, new = ((folder / name).read_bytes() for name in ('before', 'after'))
    at = differ = 0
    for i, c in enumerate(todo):
        counts, size = planes(c)
        for hdr in HDR:
            for n in c['frames']:
                for k, count in enumerate(counts):
                    x, y = (np.frombuffer(b, np.uint16 if size == 2 else np.uint8, count, at) for b in (old, new))
                    at += count * size
                    if not np.array_equal(x, y):
                        off = np.abs(x.astype(int) - y)
                        differ += 1
                        print('case %d (%s, %dx%d, accurate %d, blend_video %d, hdr %d), frame %d, plane %d: %d samples, by %d at most'
                              % (i, c['format'], c['w'], c['h'], c['accurate'], c['blend_video'], hdr, n, k, (off > 0).sum(), off.max()))
    print('cases,frames,bytes_compared,planes_that_differ')
    print(len(todo), len(HDR) * sum(len(c['frames']) for c in todo), at, differ, sep=',')
    return bool(differ)


if __name__ == '__main__':
    sys.exit(main())
