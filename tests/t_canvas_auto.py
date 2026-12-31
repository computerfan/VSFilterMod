"""t_canvas_auto.py: with the GPU setting on, the time of whole frames says who draws them (FrameChoice.h). Light lines never start
the GPU, heavy ones do, and whoever draws, the picture is the processor's, or 1 level off under glows and rays.

Without a GPU that can do it (as on GitHub) the processor has to draw all of it, and fewer frames are enough."""
import os, re, subprocess, sys, tempfile, time
import ctypes as C
import numpy as np
from csri import Dll, Frame
from head import head
from t_canvas_gpu import film, line, rows, GLOW, CORNERS

W, H = 1920, 1080
STEP = 1 / 24
HEAVY = ''.join(line(r'\an5\move(%d,%d,%d,%d)\fs90\bord3' % (110 + 180 * (k % 11), 90 + 150 * (k // 11), 140 + 180 * (k % 11), 70 + 150 * (k // 11)) + tags, 'Heavy', k % 3)
                for k in range(77) for tags in (GLOW % ('18,%d,5' % (30 + k % 40)) + r'\1c&H%06X&' % ((k * 3344551 + 0x4080FF) & 0xffffff), r'\rays(1.2,2)\1c&H60C0FF&', CORNERS))
LIGHT = rows(r'\bord3\shad2\c&H40C0FF&', 'Dialogue')
SCENES = {
    # the lines, how many frames, and whether the GPU is to be asked for
    'light': (LIGHT, 60, False),
    'heavy': (HEAVY, 70, True),
    'heavy, all of it dithered': (HEAVY.replace(r'\an5', r'\dither1\an5'), 40, True),
}


def child(log):
    dll = Dll()

    def draw(s, t, back):
        a = back.copy(); f = Frame(0x102); f.planes[0] = a.ctypes.data; f.strides[0] = a.shape[1] * 4
        s.d.csri_render(s.p, C.byref(f), t)
        return a

    def said():
        sys.stderr.flush()
        with open(log, encoding='utf-8', errors='replace') as f: return f.read().rpartition('--- ')[2]

    # (whether there is no GPU is known once the first heavy lines have asked for it)
    back = film(W, H); times = [1.3 + k * STEP for k in range(12)]; none = False; kept = {}
    for name, (lines, n, asks) in SCENES.items():
        start = time.time()
        data = (head(W, H, '') + lines).encode('utf-8-sig')
        os.environ['VSFILTERMOD_GPU_BACKEND'] = 'cpu'
        s = dll.open(data, w=W, h=H); at = times[:2] if none else times; want = kept[name] = [draw(s, t, back) for t in at]; s.close()
        os.environ['VSFILTERMOD_GPU_BACKEND'] = 'auto'
        print('--- ' + name, file=sys.stderr, flush=True)
        s = dll.open(data, w=W, h=H); worst = 0; end = time.time() + 8; k = 0
        # until the GPU is there and one of the two has won, or there is none
        while k < (2 if none else n) or (asks and not none and time.time() < end and not re.search('canvas (selected|cpu|unavailable|fallback)', said())):
            worst = max(worst, int(np.abs(draw(s, at[k % len(at)], back).astype(int) - want[k % len(at)]).max())); k += 1
            none = none or 'canvas unavailable' in said()
        for i in range(2 if none else 12): worst = max(worst, int(np.abs(draw(s, at[i], back).astype(int) - want[i]).max()))
        s.close(); words = said()
        print('%s|%.0f|%d|%d|%d|%s' % (name, time.time() - start, k, worst, len(re.findall('canvas render', words)), ' '.join(dict.fromkeys(re.findall(r'canvas (launch|ready|selected|cpu|unavailable|mismatch|fallback|error)', words)))), flush=True)
    # two scripts that are drawn by turns: only one has the GPU
    data = (head(W, H, '') + HEAVY).encode('utf-8-sig')
    print('--- two', file=sys.stderr, flush=True); start = time.time()
    two = [dll.open(data, w=W, h=H) for _ in range(2)]; worst = 0; want = kept['heavy']; n = 4 if none else 48
    for k in range(n): worst = max(worst, int(np.abs(draw(two[k % 2], times[k // 2 % 12], back).astype(int) - want[k // 2 % 12]).max()))
    for s in two: s.close()
    print('two at once|%.0f|%d|%d|%d|%s' % (time.time() - start, n, worst, len(re.findall('canvas render', said())), 'busy' if 'busy' in said() else ''), flush=True)


if __name__ == '__main__':
    if len(sys.argv) > 1:
        child(sys.argv[1]); sys.exit()
    env = {k: v for k, v in os.environ.items() if not k.startswith('VSFILTERMOD_') or k == 'VSFILTERMOD_DLL'}
    env.update(VSFILTERMOD_CANVAS_TRACE='1', PYTHONIOENCODING='utf-8')
    n, log = tempfile.mkstemp(prefix='vsfm_t_canvas_auto_', suffix='.txt'); bad = 0
    try:
        r = subprocess.run([sys.executable, '-X', 'utf8', os.path.abspath(__file__), log], env=env, stdout=subprocess.PIPE, stderr=n, encoding='utf-8', errors='replace', timeout=400)
        code, out = r.returncode, r.stdout
    except subprocess.TimeoutExpired as e:
        # (the parts that were done are shown all the same)
        code, out = 'no result after 400 s', e.stdout or ''
    finally:
        with open(log, encoding='utf-8', errors='replace') as f: words = f.read()
        os.close(n); os.remove(log)
    if code: bad += 1; print('WRONG: ended with', code, words[-2000:])
    has = 'canvas ready' in words
    print('GPU: %s' % ('there' if has else 'none'))
    seen = 0
    for q in out.splitlines():
        name, took, frames, worst, trips, said = q.split('|'); seen += 1
        ok = int(worst) <= (1 if has else 0) and not re.search('mismatch|error', said)
        if name == 'light': ok = ok and not said and trips == '0' and worst == '0'
        elif name == 'two at once': ok = ok and (not has or said == 'busy')
        elif has: ok = ok and 'launch' in said and 'ready' in said and bool(re.search('selected|cpu', said)) and (int(trips) > 0) == (name == 'heavy')
        else: ok = ok and trips == '0'
        bad += not ok; print('ok   ' if ok else 'WRONG', '%s: %s frames, worst %s, GPU %s (%s), %s s' % (name, frames, worst, trips, said, took))
    if seen != len(SCENES) + 1: bad += 1; print('WRONG: %d of %d parts' % (seen, len(SCENES) + 1))
    sys.exit(bad > 0)
