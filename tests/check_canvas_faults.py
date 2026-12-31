"""check_canvas_faults.py fault-build.dll: a driver that throws, fails, hangs or gives a wrong picture never shows in a frame that the
GPU draws whole. The processor draws in its place, and the program goes on.

    python tests/check_canvas_faults.py path/to/VSFilterMod.dll

Only for a build made with /p:VSFMGpuFaultTest=true, on a computer whose GPU can draw whole frames (see t_canvas_auto.py)."""
import argparse, os, re, subprocess, sys, time
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path
import ctypes as C
import numpy as np
from csri import Dll, Frame
from head import head
from t_canvas_auto import HEAVY, W, H
from t_canvas_gpu import line, CORNERS, GLOW

FRAMES = 12
# what the driver does: at its start, at its first piece of work, or at its fifth, when the picture is no longer compared
FAULTS = ['', 'startup', 'throw', 'status', 'different', 'timeout', 'late-throw', 'late-status', 'late-timeout', 'light-different']
# for the last one, light is wrong from the first on, but there is none yet when the GPU has been found right
LATER = ''.join(line(r'\an5\move(%d,%d,%d,%d)\fs90\bord3\shad3' % (110 + 180 * (k % 11), 90 + 150 * (k // 11), 140 + 180 * (k % 11), 70 + 150 * (k // 11)) + CORNERS, 'Heavy', k // 77)
                for k in range(77)) * 5 + line(r'\an5\pos(900,500)' + GLOW % '14,60,3', 'Light', 9).replace('0:00:01.00', '0:00:02.15')


def child(dll):
    dll = Dll(dll)
    later = os.environ.get('VSFM_TEST_FAULT') == 'light-different'
    data = (head(W, H, '') + (LATER if later else HEAVY)).encode('utf-8-sig')

    def play(mode):
        os.environ['VSFILTERMOD_CANVAS_BACKEND'] = mode
        s, frames, slowest = dll.open(data, w=W, h=H), [], 0
        end = time.time() + (10 if mode != 'cpu' else 0)
        while True:
            more = time.time() < end
            for k in range(6 if later and more else FRAMES):
                a = np.full((H, W, 4), 60, np.uint8); f = Frame(0x102); f.planes[0] = a.ctypes.data; f.strides[0] = W * 4
                t0 = time.perf_counter(); s.d.csri_render(s.p, C.byref(f), 1.5 + k * .1); slowest = max(slowest, time.perf_counter() - t0)
                if mode == 'cpu': frames.append(a)
                elif np.abs(a.astype(int) - WANT[k]).max() > 1: print('frame %d differs' % k); sys.exit(3)
            if not more: break
        s.close()
        return frames, slowest
    WANT, _ = play('cpu')
    assert (WANT[0] != 60).any() and (WANT[0] != WANT[9]).any()
    gpu = 'vulkan' if later else 'auto' # (whoever is the faster one)
    _, slowest = play(gpu)
    # a script opened after that is drawn as well
    play(gpu)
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
        env.update(VSFM_TEST_FAULT=fault, VSFILTERMOD_CANVAS_TRACE='1')
        return subprocess.run([sys.executable, '-X', 'utf8', os.path.abspath(__file__), str(a.dll.resolve()), '--child'], env=env, capture_output=True, encoding='utf-8', errors='replace', timeout=180)
    bad = 0
    with ThreadPoolExecutor(3) as pool:
        for fault, r in zip(FAULTS, pool.map(run, FAULTS)):
            draws = r.stderr.count('canvas render')
            gave_up = [w for w in ('mismatch', 'fallback', 'unavailable', 'error') if re.search('canvas .*' + w, r.stderr)]
            fine = r.returncode == 0 and (draws > 20 and not gave_up if not fault else bool(gave_up) and (draws > 0) == fault.startswith(('late-', 'light-')))
            bad += not fine
            print('%-5s %-13s draws of the GPU: %d, then %s; the slowest frame %s ms' % ('ok' if fine else 'WRONG', fault or 'no fault', draws, ' '.join(gave_up) or 'went on', r.stdout.strip() or '?'), '' if fine else r.stderr[-600:])
    print('all ok' if not bad else '%d wrong' % bad)
    return bad > 0


if __name__ == '__main__':
    sys.exit(main())
