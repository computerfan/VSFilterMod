"""t_glass_gpu.py: glass drawn by the GPU gives the picture of the processor, bit for bit: lines of letters that overlap, with other
lines between them, cards with lights, groups, clips, blends and glows, and the random pieces of check_glass.py. And what the filter
does when the setting is off, when the session ends, and when a card gives another picture.

Without a GPU that can do it (as on GitHub) the processor draws all of this, and only the pictures are compared."""
import os, random, re, subprocess, sys, tempfile, time
from concurrent.futures import ThreadPoolExecutor
import ctypes as C
import numpy as np
from check_glass import scene
from csri import Dll, Frame
from head import head

W, H = 1280, 720
TIMES = [1.3 + k * .37 for k in range(6)]


def line(tags, text='', layer=0):
    return 'Dialogue: %d,0:00:01.00,0:00:09.00,Bare,,0,0,0,,{%s}%s\n' % (layer, tags, text)


def letters(tags, text='Glasswork', y=300, layer=0, after=None, step=88):
    """a line a letter, each with a move of its own, as the scripts of karaoke effects are written"""
    r = ''
    for k, c in enumerate(text):
        at = r'\an5\move(%d,%d,%d,%d)\fs150' % (210 + k * step, y, 214 + k * step, y - 12 + 3 * k)
        r += line(at + tags, c, layer)
        if after: r += line(at + after, c, layer)
    return r


LIT = (line(r'\camera\cpos(640,360,-1100)\ctarget(640,360,0)') + line(r'\light\ltype(ambient)\lint40\1c&HFFEEDA&') +
       line(r'\light\lpos(300,60,-340)\lint130\1c&HA5E7FF&') + line(r'\light\lpos(800,500,300)\lint150\1c&HFF55A0&\lfall(smooth,200,900)') +
       line(r'\light\ltype(spot)\lpos(900,100,-500)\lat(640,300,0)\lcone(50,40)\lint90'))
MAT = r'\3d\mat(60,10,260,60,40,24)\fry18'
DROP = r'\1a&H40&\1vc(&HFFD0A0&,&HFFFFFF&,&H80A0FF&,&HC0FFC0&)'
SCENES = {
    'plain': letters(r'\1a&H30&\1c&HFFE8D0&\glass(9,60)'),
    'bevel': letters(r'\1a&H20&' + DROP + r'\glass(6,60,3,70)', step=70),
    'mixed bevel': letters(r'\1a&H40&\glass(10,60)', 'OVER', 200, step=116) +
                   letters(DROP + r'\glass(7,48,3,70)', 'X', 260, step=90) +
                   letters(r'\1a&H40&\glass(-8,66)', 'under', 322, step=96),
    'wide bevel': letters(r'\1a&H20&\glass(-24,40,30,35,60)', 'BIG', step=170) + letters(r'\blur2\glass(14,60,8)', 'soft', 560, 1),
    'edges': letters(r'\glass(40,60,4,50)', 'Hello', 20) + letters(r'\glass(300,60,4,50)', 'Glass', 700),
    'lit': LIT + letters(MAT + DROP + r'\glass(7,60,2.5,90)'),
    'lit, no lens': LIT.replace(r'\cpos', r'\ortho\cpos') + letters(MAT + r'\glass(7,60,2.5,90)'),
    'fisheye': LIT.replace(r'\cpos', r'\lens(2)\cpos') + letters(MAT + r'\glass(7,60,2.5,90)'),
    'shadows': LIT.replace(r'\lint130', r'\lint130\lshadow(80,20)') + line(r'\an5\pos(400,150)\3d\z-150\cast1\p1\fscx200', 'm 0 0 l 99 0 99 99 0 99') + letters(MAT + r'\glass(7,60,2.5,90)'),
    'between': letters(r'\glass(6,60,2,70)', after=r'\blend(add)\1a&H80&\1c&H40A0FF&\fscy40'),
    'glows': letters(r'\glass(6,60,2,70)', 'Glow', after=r'\blend(bloom)\bloom(14,60,3)\1c&HFF8040&') + letters(r'\glass(6,60)', 'over', 420),
    'group': letters(r'\group(a)\glass(6,60,2,70)', 'Group', 220) + letters(r'\group(a)\blend(normal)\1c&H00FFFF&\fs60', 'abc', 260) + letters(r'\glass(5,60,2,0)', 'frame', 420),
    'matte': letters(r'\glass(8,60,2,70)', 'under', 300) + letters(r'\mask(a)\1c&HFF60FF&', 'matte', 320, 1) + letters(r'\group(a,hide)\blend(normal)', 'AAAAA', 340),
    'clips': letters(r'\clip(m 200 200 l 900 230 700 420 220 400)\glass(8,60,2,70)', 'Clip') + letters(r'\clip(300,440,900,620)\glass(8,60)', 'Clip', 520),
    'karaoke': line(r'\an5\pos(640,300)\fs150\2c&H20C0FF&\glass(8,60,3,60)\k60', 'Gla') + line(r'\an5\pos(640,330)\fs150\2c&H20C0FF&\glass(8,60,3,60){\k90}Ka{\k90}ra{\k90}oke'),
    'light above white': letters(r'\1c&HFFFFFF&@400n\glass(6,90,2,50)', 'HDR'),
    'rays': LIT + letters(r'\glass(6,60,2,70)', 'Rays') + letters(r'\rays(60,90)\1a&H40&', 'ray', 420),
    'rays of its own': LIT + letters(MAT + r'\glass(7,60,2.5,90)\rays(50,60)', 'Rays'),
    'many': letters(r'\fs40\glass(3,60,1.5,70)', 'ABCDEFGHIJKLMNOPQRSTUVWXYZ' * 11, 200, step=3),
}
GLASS = r'\blend(glass)'


def body(name):
    """the lines say \\blend(glass) by having \\glass, unless they name another"""
    b = SCENES[name]
    assert r'\glass(' in b, name
    b = '\n'.join(q.replace(r'\glass(', GLASS + r'\glass(', 1) if r'\glass(' in q else q for q in b.split('\n'))
    film = ''.join(line(r'\an7\pos(%d,%d)\1c&H%06X&\p1' % (x, y, (x * 7919 + y * 104729) % 0xffffff), 'm 0 0 l 37 0 37 29 0 29', -1)
                   for x in range(0, W, 160) for y in range(0, H, 90))
    return (head(W, H, '') + film + b).encode('utf-8-sig')


def film():
    y, x = np.mgrid[0:H, 0:W]
    a = np.empty((H, W, 4), np.uint8)
    a[..., 0] = x * 255 // W; a[..., 1] = y * 255 // H; a[..., 2] = (x // 24 + y // 24) % 2 * 90 + 60; a[..., 3] = 255
    return a


def child(part, log):
    dll, back = Dll(), film()

    def draw(s, t):
        a = back.copy(); f = Frame(0x102); f.planes[0] = a.ctypes.data; f.strides[0] = W * 4
        s.d.csri_render(s.p, C.byref(f), t)
        return a

    def said():
        sys.stderr.flush()
        with open(log, encoding='utf-8', errors='replace') as f: return f.read().rpartition('--- ')[2]
    todo = {k: body(k) for k in SCENES} if part == 'scenes' else {'random %d' % i: scene(i, random.Random(i), W, H) for i in range(int(part), int(part) + 24)}
    for name, data in todo.items():
        os.environ['VSFILTERMOD_GPU_BACKEND'] = 'cpu'
        s = dll.open(data, w=W, h=H); want = [draw(s, t) for t in TIMES]; s.close()
        shown = any((a != back).any() for a in want)
        os.environ['VSFILTERMOD_GPU_BACKEND'] = 'vulkan'
        print('--- ' + name, file=sys.stderr, flush=True)
        s = dll.open(data, w=W, h=H); worst = 0; pixels = 0; end = time.time() + 6
        def both():
            nonlocal worst, pixels
            for t, a in zip(TIMES, want):
                d = np.abs(draw(s, t).astype(int) - a.astype(int)).max(axis=2); worst = max(worst, int(d.max())); pixels += int((d > 0).sum())
        both()
        while 'launch' in said() and not re.search(r'ready|fallback|unavailable', said()) and time.time() < end: time.sleep(.02); draw(s, TIMES[0])
        both(); both()
        s.close(); words = said()
        print('%s: %s, worst %d, %d pixels, GPU %d (%s)' % (name, 'shown' if shown else 'NOTHING', worst, pixels, len(re.findall(r'glass (?:render|verified|drew|checked)', words)), ' '.join(re.findall(r'fallback|mismatch|error|unavailable', words))), flush=True)


def run(part, **more):
    env = {k: v for k, v in os.environ.items() if not k.startswith('VSFILTERMOD_') or k == 'VSFILTERMOD_DLL'}; env.update(VSFILTERMOD_GLASS_TRACE='1', VSFILTERMOD_CANVAS_BACKEND='cpu', PYTHONIOENCODING='utf-8', **more)
    n, log = tempfile.mkstemp(prefix='vsfm_t_glass_gpu_', suffix='.txt')
    try:
        r = subprocess.run([sys.executable, '-X', 'utf8', os.path.abspath(__file__), part, log], env=env, stdout=subprocess.PIPE, stderr=n, encoding='utf-8', errors='replace', timeout=300)
        os.close(n)
        with open(log, encoding='utf-8', errors='replace') as f: words = f.read()
        return r.returncode, r.stdout, words
    finally:
        os.remove(log)


if __name__ == '__main__':
    if len(sys.argv) > 2:
        child(sys.argv[1], sys.argv[2]); sys.exit()
    wide = int(sys.argv[1]) if len(sys.argv) > 1 else 2
    bad = 0
    # the scenes once more with the picture copied through a buffer of the driver
    jobs = [('scenes', {}), ('scenes', {'VSFILTERMOD_GPU_STAGING': '1'})] + [(str(k * 24), {}) for k in range(wide)]
    with ThreadPoolExecutor(4) as pool: results = list(pool.map(lambda a: run(a[0], **a[1]), jobs))
    has = any('glass ready' in words for _, _, words in results)
    device = re.search(r'glass device (.*)', ''.join(words for _, _, words in results))
    print('GPU: %s' % (device.group(1).strip() if device else 'none'))
    # without a GPU that can do it (as on GitHub) the processor draws all of them, and the pictures must be the same all the more
    fine = ('',) if has else ('', 'unavailable')
    # the processor draws those with shadows of other cards and those of a fisheye lens
    for code, out, words in results:
        if code: bad += 1; print('WRONG: ended with %d' % code, words[-2000:])
        for q in out.splitlines():
            m = re.match(r'(.*): (\w+), worst (\d+), (\d+) pixels, GPU (\d+) \((.*)\)', q); name = m.group(1)
            ok = m.group(3) == '0' and m.group(6) in fine and (name.startswith('random') or (m.group(2) == 'shown' and (not has or (int(m.group(5)) == 0) == (name in ('fisheye', 'shadows')))))
            bad += not ok; print('ok   ' if ok else 'WRONG', q)
    sys.exit(bad > 0)
