"""check_formula_faults.py fault-build.dll: a driver that throws, fails, hangs or gives a wrong picture never shows in a frame of a
script's own formulas. The processor draws in its place, and the program goes on.

    python tests/check_formula_faults.py path/to/VSFilterMod.dll

Only for a build made with /p:VSFMGpuFaultTest=true, on a computer whose GPU can draw formulas (see t_formula_gpu.py)."""
import argparse, os, subprocess, sys, time
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path
import ctypes as C
import numpy as np
from csri import Dll, Frame
from head import head, T

W, H, FRAMES = 1280, 720, 24
SCRIPT = head(W, H, T('on layer behind; reach = 200; pass soft 1', 'out = rgba(x / width, soft(x, y).r, 0.4 + 0.3 * sin(t / 300), soft(x, y).r)') +
              'vmoe formula my~a soft: out = sum(i, -12, 12, body(x + i, y) * exp(-i * i / 50)) / 12\n') + \
    r'Dialogue: 0,0:00:00.00,0:00:09.00,Default,,0,0,0,,{\an5\pos(640,360)\fs200\~my~a()}Formula' + '\n'
# what the driver does: at its start, at its first piece of work, or at its fifth, when the picture is no longer compared
FAULTS = ['', 'startup', 'throw', 'status', 'different', 'timeout', 'late-throw', 'late-status', 'late-timeout']


def child(dll):
    dll = Dll(dll)

    def play(mode):
        os.environ['VSFILTERMOD_FORMULA_BACKEND'] = mode
        s, frames, slowest = dll.open(SCRIPT.encode('utf-8-sig'), w=W, h=H), [], 0
        # with the GPU: until its programs are there, or it has given up, and FRAMES more
        end = time.time() + (8 if mode != 'cpu' else 0)
        while True:
            more = time.time() < end
            for k in range(FRAMES):
                a = np.full((H, W, 4), 60, np.uint8); f = Frame(0x102); f.planes[0] = a.ctypes.data; f.strides[0] = W * 4
                t0 = time.perf_counter(); s.d.csri_render(s.p, C.byref(f), .5 + k * .1); slowest = max(slowest, time.perf_counter() - t0)
                if mode == 'cpu': frames.append(a)
                elif (a != WANT[k]).any(): print('frame %d differs' % k); sys.exit(3)
                if mode != 'cpu': time.sleep(.005)
            if not more: break
        s.close()
        return frames, slowest
    WANT, _ = play('cpu')
    assert (WANT[0] != 60).any() and (WANT[0] != WANT[9]).any()
    _, slowest = play('vulkan')
    # a script opened after that is drawn as well
    play('vulkan')
    print('%.0f' % (slowest * 1000))


def main():
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument('dll', type=Path)
    p.add_argument('--child', action='store_true')
    a = p.parse_args()
    if a.child: return child(str(a.dll))
    if b'VSFM_TEST_FAULT' not in a.dll.read_bytes(): p.error('a build with /p:VSFMGpuFaultTest=true is needed')

    def run(fault):
        env = {k: v for k, v in os.environ.items() if not k.startswith('VSFILTERMOD_')}
        env.update(VSFM_TEST_FAULT=fault, VSFILTERMOD_FORMULA_TRACE='1')
        return subprocess.run([sys.executable, '-X', 'utf8', os.path.abspath(__file__), str(a.dll.resolve()), '--child'], env=env, capture_output=True, encoding='utf-8', errors='replace', timeout=120)
    bad = 0
    with ThreadPoolExecutor(3) as pool:
        for fault, r in zip(FAULTS, pool.map(run, FAULTS)):
            draws = r.stderr.count('formula render')
            gave_up = [w for w in ('mismatch', 'fallback', 'unavailable', 'error') if 'formula ' + w in r.stderr]
            fine = r.returncode == 0 and (draws > 20 and not gave_up if not fault else gave_up and (draws > 0) == fault.startswith('late-'))
            bad += not fine
            print('%-5s %-13s draws of the GPU: %d, then %s; the slowest frame %s ms' % ('ok' if fine else 'WRONG', fault or 'no fault', draws, ' '.join(gave_up) or 'went on', r.stdout.strip() or '?'), '' if fine else r.stderr[-600:])
    print('all ok' if not bad else '%d wrong' % bad)
    return bad > 0


if __name__ == '__main__':
    sys.exit(main())
