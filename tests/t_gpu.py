"""The graphics card draws only where it was asked to, for one script at a time, and is let go when there is nothing to do.

Each part is tried by itself, then whole frames. Without a card that can do it (as on GitHub) the processor draws all of this,
and only the pictures are compared."""
import os, re, subprocess, sys, time
from concurrent.futures import ThreadPoolExecutor
import numpy as np
from check_noise_gpu import script
from check_particle_gpu import shutter
from check_single_dll import setting
from csri import Dll
from t_glass_gpu import body

W, H = 1280, 720
SCENES = {'particles': shutter(24000, 360), 'noise': script(W, H, 1).replace(b'360,.42,1,4,', b'360,.42,5,4,'),
          'glass': body('lit').replace(b'0:00:01.00', b'0:00:00.00')}
TIMES = [.33 + k * .039 for k in range(12)]


def child(mode, kind):
    """draws, and leaves the filter's own words on standard error"""
    dll = Dll()
    if kind == 'frames':
        for name in ('particles', 'noise'): del SCENES[name]
    elif mode != 'off':
        os.environ['VSFILTERMOD_CANVAS_BACKEND'] = 'cpu'
    os.environ['VSFILTERMOD_GPU_BACKEND'] = 'cpu'
    want = {}
    for name, data in SCENES.items():
        s = dll.open(data, w=W, h=H)
        want[name] = [s.draw(t) for t in TIMES]
        s.close()
    if mode == 'off':
        del os.environ['VSFILTERMOD_GPU_BACKEND']
    else:
        os.environ['VSFILTERMOD_GPU_BACKEND'] = 'vulkan'

    def draw(name, s, times=range(len(TIMES))):
        return all(np.array_equal(s.draw(TIMES[k]), want[name][k]) for k in times)
    same = True
    copies = {name: [dll.open(data, w=W, h=H) for _ in range(3 if mode == 'three' else 1)] for name, data in SCENES.items()}
    with ThreadPoolExecutor(9) as pool:
        def all_draw(which=lambda k: True):
            return all(list(pool.map(lambda a: draw(*a), [(n, s) for n, c in copies.items() for k, s in enumerate(c) if which(k)])))
        same &= all_draw()
        if mode != 'off':
            time.sleep(1.2)
            same &= all_draw()
            print('---', file=sys.stderr, flush=True)
            # Session::WaitedTime or IdleTime, and a little
            if mode == 'three':
                time.sleep(4.2)
                # the ones that waited: one of them starts the card anew. The one that had it finds out
                same &= all_draw(lambda k: k)
                time.sleep(1.2)
            else:
                time.sleep(8)
                same &= all_draw()
                print('---', file=sys.stderr, flush=True)
                time.sleep(21.2)
                same &= all_draw()
                time.sleep(1.2)
            same &= all_draw()
    for c in copies.values():
        for s in c:
            s.close()
    print('same' if same else 'OTHER')


def run(mode, kind='parts'):
    env = {k: v for k, v in os.environ.items() if not k.startswith('VSFILTERMOD_') or k == 'VSFILTERMOD_DLL'}
    env.update(VSFILTERMOD_PARTICLE_TRACE='1', VSFILTERMOD_NOISE_TRACE='1', VSFILTERMOD_GLASS_TRACE='1', VSFILTERMOD_CANVAS_TRACE='1')
    r = subprocess.run([sys.executable, '-X', 'utf8', __file__, mode, kind], env=env, capture_output=True, encoding='utf-8', errors='replace')
    if r.returncode or 'same' not in r.stdout:
        print(r.stderr[-3000:])
    return r.returncode == 0 and r.stdout.strip() == 'same', r.stderr


def check(good, text):
    print('ok' if good else 'BAD', text, flush=True)


def main():
    same, said = run('off')
    check(same, 'without the setting: the pictures of the processor')
    if setting():
        print('(the setting GPU is on here)')
    else:
        check('VSFM' not in said, 'without the setting: no word of the card')
    # (not all at the same time: they would wait for each other's work on the card)
    with ThreadPoolExecutor(2) as pool:
        for kind in ('parts', 'frames'):
            (same, said), (alone, one) = pool.map(run, ('three', 'one'), (kind, kind))
            of = ' of each kind' if kind == 'parts' else ', whole frames'
            check(alone, 'a script%s, with long rests: the pictures of the processor' % of)
            check(same, 'three scripts%s at once: the pictures of the processor' % of)
            look(list(SCENES) if kind == 'parts' else ['canvas'], said, one)


def look(names, said, one):
    before, _, after = said.partition('---')
    for name in names:
        if not re.search('VSFM %s (ready|verified)' % name, before):
            print('(no card for %s here)' % name)
            continue

        def count(word, text):
            return len(re.findall(r'VSFM %s %s\b(?!-)' % (name, word), text))
        check(count('launch', before) == 1 and count('busy', before) == 2, name + ': one of three has the card')
        check(count('launch', after) == 1 and count('render', after), name + ': let go for one that waits, which takes it')
        check(count('released', after) == 1, name + ': the first one finds out')
        first, short, long = one.split('---')
        check(count('launch', first) == 1 and count('render', short) and not count('launch', short), name + ': kept over a short rest')
        check(count('released', long) == count('launch', long) == 1 and count('render', long), name + ': let go after a long rest, and taken again')
        check(not re.search('VSFM %s (mismatch|fallback|unavailable|allocation|error)' % name, said + one), name + ': no fault')


if __name__ == '__main__':
    child(*sys.argv[1:]) if len(sys.argv) > 1 else main()
