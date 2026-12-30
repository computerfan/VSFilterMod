"""Draw random scripts with two builds, forwards and back, over a coloured picture: every byte has to be the same.

    python tests/check_random.py old.dll new.dll                       1000 scripts
    python tests/check_random.py old.dll new.dll --lens --seed 7       cards seen through \\dof and \\shutter
    python tests/check_random.py old.dll new.dll --masks               cards in groups that other lines read
    python tests/check_random.py old.dll new.dll --apertures           wide and soft apertures of \\dof
    python tests/check_random.py new.dll                               one build: a frame after jumps against the same
                                                                       frame of the script opened anew

A script that is drawn differently is kept in --out, and --first gives its number again. The exit code is 1 then."""
import argparse
from concurrent.futures import ThreadPoolExecutor
import ctypes as C
from pathlib import Path
import random
import sys

import numpy as np

from csri import Dll, Frame
from random_script import END, H, Maker, W

y, x = np.mgrid[0:H, 0:W]
PICTURE = np.dstack([x * 2 % 256, (y * 3 + x) % 256, (x // 7 * 31 + y // 5 * 17) % 256, np.full_like(x, 255)]).astype(np.uint8)


def draw(sub, when):
    a = PICTURE.copy()
    f = Frame(0x102)
    f.planes[0], f.strides[0] = a.ctypes.data, a.strides[0]
    sub.d.csri_render(sub.p, C.byref(f), when)
    return a


def anew(dll, script, when):
    sub = dll.open(script, w=W, h=H)
    try:
        return draw(sub, when)
    finally:
        sub.close()


def check(dlls, a, case):
    """how many frames are the same or near enough, how many show nothing, what is wrong with the first that differs, and
    of how many near ones how many pixels are off"""
    rng = random.Random('%d %d' % (a.seed, case))
    script = Maker(rng, lens=a.lens, placed=len(dlls) == 1, masks=a.masks, apertures=a.apertures).script().encode('utf-8-sig')
    times = [rng.uniform(.1, END - .1) for _ in range(4)]
    times += [times[1], times[1] + .04, times[0]]
    empty, near, subs = 0, [], [d.open(script, w=W, h=H) for d in dlls]
    try:
        for i, when in enumerate(times):
            got = [draw(s, when) for s in subs]
            want, new = got if len(got) == 2 else (anew(dlls[0], script, when), got[0])
            empty += np.array_equal(want, PICTURE)
            if np.array_equal(want, new):
                continue
            off = np.abs(want.astype(int) - new).max(-1)
            if off.max() <= a.levels:
                near.append(int((off > 0).sum()))
                continue
            say = '%d pixels, by %d levels at most' % ((off > 0).sum(), off.max())
            if len(dlls) == 2:
                # a build that differs from itself is a fault of another kind than two that differ
                again = [anew(d, script, when) for d in dlls]
                say += '; opened anew: old %s, new %s, the two %s' % (
                    *('as before' if np.array_equal(p, q) else 'another frame' for p, q in zip(again, (want, new))),
                    'the same' if np.array_equal(*again) else 'differ')
            a.out.mkdir(parents=True, exist_ok=True)
            path = a.out / ('%d-%d%s.ass' % (a.seed, case, ('-lens' if a.lens else '') + ('-masks' if a.masks else '') + ('-apertures' if a.apertures else '')))
            path.write_bytes(script)
            return i, empty, 'case %d at %.3f s: %s\n    %s' % (case, when, say, path), near
        return len(times), empty, None, near
    finally:
        for s in subs:
            s.close()


def main():
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument('builds', type=Path, nargs='+', metavar='dll', help='the older build and the new one, or one alone')
    p.add_argument('--cases', type=int, default=1000)
    p.add_argument('--first', type=int, default=0, help='the number of the first script')
    p.add_argument('--seed', type=int, default=1)
    p.add_argument('--lens', action='store_true')
    p.add_argument('--masks', action='store_true')
    p.add_argument('--apertures', action='store_true')
    p.add_argument('--threads', type=int, default=2, help='scripts drawn at the same time')
    p.add_argument('--levels', type=int, default=0, help='two frames that differ by no more than this are the same')
    p.add_argument('--out', type=Path, default=Path('bin/random'))
    a = p.parse_args()
    if len(a.builds) > 2 or len(a.builds) == 2 and a.builds[0].samefile(a.builds[1]) or a.cases < 1 or not 1 <= a.threads <= 16:
        p.error('one build or two different ones, positive cases and 1..16 threads required')
    dlls = [Dll(str(b)) for b in a.builds]
    with ThreadPoolExecutor(a.threads) as pool:
        done = list(pool.map(lambda case: check(dlls, a, case), range(a.first, a.first + a.cases)))
    wrong = [w for _, _, w, _ in done if w]
    near = [n for d in done for n in d[3]]
    for w in wrong[:20]:
        print(w)
    if near:
        print('%d frames are off by up to %d levels, in %d pixels at most, %.1f on average' % (len(near), a.levels, max(near), sum(near) / len(near)))
    print('cases,frames_equal,frames_empty,cases_that_differ')
    print(a.cases, sum(d[0] for d in done), sum(d[1] for d in done), len(wrong), sep=',')
    return bool(wrong)


if __name__ == '__main__':
    sys.exit(main())
