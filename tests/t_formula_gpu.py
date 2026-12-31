"""t_formula_gpu.py: the formulas of a script's own tags give the same picture on the GPU as on the processor, bit for bit: layers
with passes and simulations, fills of eight and of sixteen bits, shapes, blends, clips, the dots of
particles, the samples of the docs, and formulas made at random out of all that a formula can say.

    python tests/t_formula_gpu.py [how many of the random ones, times 12]

Without a GPU that can do it (as on GitHub) the processor draws all of this once more, at fewer moments."""
import os, random, re, subprocess, sys, tempfile, time
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path
import ctypes as C
import numpy as np
from csri import Dll, Frame
from head import head, T

W, H = 960, 540
SAMPLES = Path(__file__).resolve().parents[1] / 'docs' / 'samples'
FILM = r'{\bord0\an7\pos(%d,%d)\1c&H%06X&\p1}m 0 0 l 37 0 37 29 0 29'
BLUR = 'gx = sum(i, -9, 9, body(x + i, y) * exp(-i * i / 30)) / 9.7'


def line(text, layer=0, style='Default'):
    return 'Dialogue: %d,0:00:01.00,0:00:09.00,%s,,0,0,0,,%s\n' % (layer, style, text)


def tag(*f, tags=r'\an5\pos(480,270)', text='Formula', more=''):
    return T(*f), line('{%s\\~my~a()%s}%s' % (tags, more, text))


# the program of the sample sparks
CODE = ''.join(q + '\n' for q in re.findall(r'(?m)^vmoe code \S+: \S+', (SAMPLES / 'sparks.ass').read_text('utf-8-sig'))).replace('my~sparks', 'my~a')
SPARKS = '; many = 100; speed = 420; gravity = 900; life = 900 fixed; particles dot %s'
SCENES = {
    'layer': tag('on layer behind; reach = 40', 'out = rgba(x / width, y / height, 0.4 + 0.3 * sin(t / 300 + x / 40), 0.8 * noise(x / 60, y / 60, t / 900, 3) + 0.4)'),
    'layer over, faint': tag('on layer over; reach = 60; fades = 1', 'd = length(x - posx, y - posy); out = rgba(1, 0.8, 0.5, exp(-d * d / 60000) * 0.35)', tags=r'\an5\pos(480,270)\fad(900,2000)'),
    'passes': tag('on layer behind; reach = 40; pass wide 1/2; pass soft 1/2', 'u = wide(x + 3, y).r; out = rgba(u, soft(x, y).r * 0.7, soft(x + 1.3, y - 2.7).g, soft(x, y).r)'),
    'add': tag('on layer over; reach = 50; blend add', 'out = rgba(0.3 + noise(x / 50, y / 50, t / 700, 2), 0.35, 0.8, outline(x, y) * 0.6 + 0.1)'),
    'screen': tag('on layer over; reach = 50; blend scr', 'out = rgba(0.5, fract(x / 70), fract(y / 50), 0.55)'),
    'multiply': tag('on layer over; reach = 50; blend mult', 'out = rgba(0.5, fract(x / 70), fract(y / 50), 0.8)'),
    'layer, HDR': tag('on layer over; reach = 50', 'out = rgba(0.3, 0.9 * x / width, 0.5, 0.7) * (0.4 + body(x, y))', tags=r'\an5\pos(480,270)\hdr800'),
    'add, HDR': tag('on layer over; reach = 50; blend add', 'out = rgba(0.3, 0.9 * x / width, 0.5, 0.7) * (0.4 + body(x, y))', tags=r'\an5\pos(480,270)\hdr800'),
    'colours': tag('on layer behind; reach = 40', 'u = 0.3 + noise(x / 50, y / 50, 1, 2); v = fract(x / 97 + y / 61); q = rgba(x / width, y / height, 0.77, 1) * u * v * 1.37; out = rgba(fract(q.r * 40), fract(q.g * 40), fract(q.b * 40), 0.9)'),
    'soft light': tag('on layer over; reach = 30; blend soft', 'out = rgba(1, 0.4, 0.1, 0.2 + 0.8 * fract(x / 40 + t / 500))'),
    'fill': tag('on fill', 'q = noise(x / 30, y / 30, t / 500, 4); out = rgba(mix(out.r, 0.2, q), out.g * (0.5 + q), smoothstep(200, 300, y), out.a)'),
    'fill 3': tag('on fill 3', 'out = rgba(fract(bx / 50), fract(by / 40), out.b, 1)', tags=r'\an5\pos(480,270)\bord9\blur2'),
    'fill, turned': tag('on fill', 'out = rgba(step(0.5, fract(x / 11 + y / 17)), out.g, sin(x) * sin(y), out.a)', tags=r'\an5\pos(480,270)\frz13\fry30'),
    'fill, HDR': tag('on fill', 'out = rgba(1, fract(bx / 90), 0.3, 1) * (1 + 3 * step(0.5, fract(x / 60)))', tags=r'\an5\pos(480,270)\hdr800'),
    'shape': tag('on shape', 'out = body(x + 4 * sin(y / 14 + t / 200), y + 3 * noise(x / 20, y / 20, t / 400))'),
    'samples': tag('on layer over; reach = 40; samples 8', 'k = step(0, sin(length(x - 480, y - 270) / 3)); out = rgba(k, 1 - k, 0.3, k * 0.8 + 0.1)'),
    'fill samples': tag('on fill; samples 4', 'out = rgba(step(0.5, fract((x + y) / 7)), 0.4, 0.8, 1)'),
    'the video': tag('on layer over; reach = 30', 'v = video(x + 8 * sin(y / 9), y); out = rgba(1 - v.r, v.g, v.b, 0.9)'),
    'distance': tag('on layer behind; reach = 40', 'd = sdf(x, y); out = rgba(0.2, 0.7, 1, exp(-abs(d - 12) / 4))'),
    'karaoke': tag('on fill', 'f = kt < 0 ? 0 : exp(-kt / 200); out = rgba(mix(out.r, 1, f), mix(c1.g, c2.g, k), clamp((kx - x) / 40, 0, 1), out.a)', text=r'For{\k60}mu{\k90}la{\k70}s', more=r'\k80'),
    'clip': tag('on layer over; reach = 80', 'out = rgba(fract(x / 32), 0.6, 0.2, 0.7)', tags=r'\an5\pos(480,270)\clip(333,201,611,322)'),
    'clip from outside': tag('on layer over; reach = 80', 'out = rgba(fract(x / 32), 0.6, 0.2, 0.7)', tags=r'\an5\pos(480,270)\iclip(333,201,611,322)'),
    'drawn clip': tag('on layer over; reach = 80', 'out = rgba(fract(x / 32), 0.6, 0.2, 0.7)', tags=r'\an5\pos(480,270)\clip(m 200 200 l 700 180 600 400 250 380)'),
    'off the screen': tag('on layer behind; reach = 90; pass g 1/3', 'out = rgba(1, 0.5, g(x, y).r, 0.6)', tags=r'\an5\pos(60,30)'),
    'one place': tag('on layer over; reach = 20', 'out = rgba(body(480, 270), outline(posx + 40 * sin(t / 200), posy), x / width, 0.7)'),
    'dots': tag('on layer over; blend add; reach = 500' + SPARKS % '1 stateless', 'g = dot(x, y); out = rgba(1 - exp(-g.r), 1 - exp(-g.g), 1 - exp(-g.b), min(g.r, 1))'),
    'dots in steps': tag('on layer behind; reach = 500' + SPARKS % '1 every 33', 'g = dot(x, y); out = rgba(1, g.g, g.b * 3, min(g.r, 1))'),
    'wide dots': tag('on layer behind; reach = 500' + SPARKS % '1/4 stateless', 'g = dot(x + 3 * sin(y / 9), y); out = rgba(1, 0.6, fract(g.g * 9), min(g.r * 2, 1))'),
    'dots, one value': tag('on layer over; reach = 500' + SPARKS % '1 stateless', 'out = rgba(0.3, 0.7, 1, min(dot(x, y).g, 1))'),
    'dots and passes': tag('on layer behind; reach = 500' + SPARKS % '1 stateless' + '; pass soft 1/2', 'g = soft(x, y); out = rgba(g.r, g.g, dot(x + 1, y).r, min(g.r + g.g, 1))'),
    'dots at one place too': tag('on layer over; reach = 500' + SPARKS % '1 stateless', 'g = dot(x, y); out = rgba(1, 0.5 + dot(posx, posy - 60).r, g.g, min(g.r + 0.1, 1))'),
    'dots, samples': tag('on layer over; reach = 500; samples 4' + SPARKS % '1 stateless', 'out = rgba(1, 0.8, 0.3, step(0.4, dot(x, y).r))'),
    'dots, fill': tag('on fill' + SPARKS % '1 stateless', 'g = dot(x, y); out = rgba(g.r, g.g, 0.4, 1)'),
    'dots, shape': tag('on shape; reach = 300' + SPARKS % '1 stateless', 'out = max(body(x, y), dot(x, y).r * 2)'),
    'dots off the screen': tag('on layer over; reach = 500' + SPARKS % '1 stateless', 'g = dot(x, y); out = rgba(1, g.g, g.b, min(g.r, 1))', tags=r'\an5\pos(30,520)'),
    'waves': tag('on layer behind; reach = 60; sim s 1/2 every 25', 'out = rgba(0.3, 0.6, 1, abs(s(x, y).r) * 0.8)'),
    'waves, twice a step': tag('on layer behind; reach = 60; sim s 1/3 every 40 repeat 3; sim v 1/3 every 40', 'out = rgba(s(x, y).r, v(x, y).g, 1, abs(v(x, y).r))'),
}
MORE = {  # the formulas of the passes
    'dots and passes': ['soft: out = sum(i, -6, 6, dot(x + i, y - i)) / 6'],
    'passes': ['wide: ' + BLUR + '; out = rgba(gx, x / width, 0, 0)', 'soft: out = sum(i, -9, 9, wide(x, y + i * 2) * exp(-i * i / 30)) / 9.7'],
    'off the screen': ['g: out = sum(i, -9, 9, body(x + i, y + i)) / 10'],
    'waves': ['s: a = s(x, y); n = s(x - px, y).r + s(x + px, y).r + s(x, y - px).r + s(x, y + px).r; out = rgba((n / 2 - a.g) * 0.97 + outline(x, y) * 0.05, a.r, 0, 0)'],
    'waves, twice a step': ['s: out = (s(x - px, y) + s(x + px, y) + s(x, y - px) + s(x, y + px)) / 4 * 0.98 + rgba(body(x, y) * 0.03, 0, 0, 0)',
                            'v: q = v(x - s(x, y).r, y - 0.7); out = rgba(q.r * 0.96 + s(x, y).r * 0.05, fract(q.g + 0.01), 0, 0)'],
}


def body(name):
    tags, lines = SCENES[name]
    tags += ''.join('vmoe formula my~a %s\n' % f for f in MORE.get(name, ()))
    if 'particles' in tags: tags += CODE
    film = ''.join(line(FILM % (x, y, (x * 7919 + y * 104729) % 0xffffff), -1) for x in range(0, W, 160) for y in range(0, H, 90))
    return (head(W, H, tags) + film + lines).encode('utf-8-sig')


ONE = 'abs(%) sign(%) floor(%) fract(%) round(%) sqrt(%) exp(%) log(%) sin(%) cos(%) (-%) ease(%) easein(%) easeout(%) back(%) spring(%) bounce(%) rand(%)'.split()
TWO = '(%+%) (%-%) (%*%) (%/%) (%^%) (%<%) (%>=%) (%==%) atan2(%,%) min(%,%) max(%,%) step(%,%) length(%,%) steps(%,5) rand(floor(%),floor(%)) (%+%) (%-%) (%*%)'.split()
MANY = 'clamp(%,-1,%) mix(%,%,%) smoothstep(%,%,%) (%>0?%:%) noise(%,%,%) noise(%,%,t/900,3) length(%,%,%) cubicbezier(%,0.2,0.1,0.3,0.9) spline(%,0,1,%) bezier(%,0,%,1)'.split()
LEAF = 'x y bx by x/40 y/40 bx/100 by/50 (x-480)/99 (y-270)/70 t/1000 0.5 2 3.7 -1 body(x,y) body(x+9,y-4) outline(x,y) g(x,y).r g(x+7,y).g g(x/2+200,y).b sdf(x,y)/20 video(x,y).g px width/height'.split()


def made(r, deep):
    if deep <= 0 or r.random() < .12: return r.choice(LEAF)
    s = r.choice(r.choice((ONE, TWO, TWO, MANY)))
    return re.sub('%', lambda _: made(r, deep - 1), s)


def wild(seed):
    r = random.Random(seed)
    f = [made(r, 4) for _ in range(8)]
    on = r.choice(('layer behind', 'layer over', 'layer over', 'fill'))
    tags = 'vmoe tag my~a: on %s%s; pass g %s\n' % (on, '; reach = 70' if on != 'fill' else '', r.choice(('1', '1/2', '1/3')))
    if r.random() < .3: tags = tags.replace('; pass', '; samples %d; pass' % r.choice((4, 8)))
    tags += 'vmoe formula my~a g: out = rgba(%s, %s, %s, 0)\n' % tuple(re.sub(r'g\(([^()]*)\)\.[rgb]', r'outline(\1)', q) for q in f[:3])
    if r.random() < .5:  # colours, which share their factors
        tags += 'vmoe formula my~a: q = rgba(%s, x / 99, y / 77, 1); u = %s; v = %s; q = %s; out = rgba(fract(q.r), fract(q.g * 9), fract(q.b * 9), 1)\n' % (
            *f[3:6], r.choice(('q * u * v', 'q * u * v + q * 0.3 * u', 'mix(q, q * u, v) * 1.7', 'q * u * 0.7 * v / (1 + u * u)')))
    else: tags += 'vmoe formula my~a: q = %s; out = rgba(%s, fract(%s), q, clamp(abs(%s), 0.2, 1))\n' % tuple(f[3:7])
    return (head(W, H, tags) + line(r'{\an5\pos(480,270)\fs190\~my~a()}Wild')).encode('utf-8-sig')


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
    if part == 'scenes': todo = {k: body(k) for k in SCENES}
    elif part == 'samples': todo = {p.name: p.read_bytes() for p in sorted(SAMPLES.glob('*.ass')) if b'vmoe tag' in p.read_bytes()}
    else: todo = {'random %d' % i: wild(i) for i in range(int(part), int(part) + 12)}
    times = [1.3 + k * .21 for k in range(5)]; none = False
    for name, data in todo.items():
        # (known after the first one)
        if none and os.environ.get('VSFILTERMOD_GPU_STAGING'): break
        if none: times = [1.72, 2.14]
        os.environ['VSFILTERMOD_FORMULA_BACKEND'] = 'cpu'
        s = dll.open(data, w=W, h=H); want = [draw(s, t) for t in times]; s.close()
        # whether its tags draw anything: a formula with a mistake in it leaves the line as it is
        s = dll.open(re.sub(rb'\\~my~\w+', rb'\\nosuch', data), w=W, h=H); shown = any((a != draw(s, t)).any() for t, a in zip(times, want)); s.close()
        os.environ['VSFILTERMOD_FORMULA_BACKEND'] = 'vulkan'
        print('--- ' + name, file=sys.stderr, flush=True)
        s = dll.open(data, w=W, h=H); worst = pixels = 0; end = time.time() + 20; quiet = 0; was = -1
        # until all its programs are there and all it does has been compared
        while quiet < 3 and time.time() < end:
            for t, a in zip(times, want):
                d = np.abs(draw(s, t).astype(int) - a.astype(int)).max(axis=2); worst = max(worst, int(d.max())); pixels += int((d > 0).sum())
            words = said(); n = len(re.findall(r'prepared|verified|launch|ready', words)); quiet = quiet + 1 if n == was else 0; was = n
            if words.count('preparing') > words.count('prepared') or words.count('launch') > words.count('ready'): quiet = 0
            if 'launch' not in words or re.search('fallback|unavailable|mismatch', words): quiet += 1
            elif not quiet: time.sleep(.05)
            if none: break
        s.close(); words = said(); none = none or 'unavailable' in words
        print('%s: %s, worst %d, %d pixels, GPU %d (%s)' % (name, 'shown' if shown else 'NOTHING', worst, pixels, len(re.findall(r'formula render', words)), ' '.join(re.findall(r'fallback|mismatch|error|unavailable|refused', words))), flush=True)


def run(part, **more):
    env = {k: v for k, v in os.environ.items() if not k.startswith('VSFILTERMOD_') or k == 'VSFILTERMOD_DLL'}; env.update(VSFILTERMOD_FORMULA_TRACE='1', PYTHONIOENCODING='utf-8', **more)
    n, log = tempfile.mkstemp(prefix='vsfm_t_formula_gpu_', suffix='.txt')
    try:
        r = subprocess.run([sys.executable, '-X', 'utf8', os.path.abspath(__file__), part, log], env=env, stdout=subprocess.PIPE, stderr=n, encoding='utf-8', errors='replace', timeout=600)
        with open(log, encoding='utf-8', errors='replace') as f: words = f.read()
        return r.returncode, r.stdout, words
    finally:
        os.close(n); os.remove(log)


if __name__ == '__main__':
    if len(sys.argv) > 2:
        child(sys.argv[1], sys.argv[2]); sys.exit()
    wide = int(sys.argv[1]) if len(sys.argv) > 1 else 2
    bad = 0
    # the scenes once more with everything copied through a buffer of the driver
    jobs = [('scenes', {}), ('scenes', {'VSFILTERMOD_GPU_STAGING': '1'}), ('samples', {})] + [(str(k * 12), {}) for k in range(wide)]
    with ThreadPoolExecutor(3) as pool: results = list(pool.map(lambda a: run(a[0], **a[1]), jobs))
    has = any('formula ready' in words for _, _, words in results)
    device = re.search(r'formula device (.*)', ''.join(words for _, _, words in results))
    print('GPU: %s' % (device.group(1).strip() if device else 'none'))
    fine = ('',) if has else ('', 'unavailable')
    chance = nothing = 0
    for code, out, words in results:
        if code: bad += 1; print('WRONG: ended with %d' % code, words[-2000:])
        for q in out.splitlines():
            m = re.match(r'(.*): (\w+), worst (\d+), (\d+) pixels, GPU (\d+) \((.*)\)', q); name = m.group(1)
            # (a random formula may come to nothing or be too long, and curves.ass has no picture to work out)
            ok = m.group(3) == '0' and m.group(6) in fine and (name.startswith('random') or m.group(2) == 'shown') and (not has or int(m.group(5)) > 0 or name == 'curves.ass' or m.group(2) == 'NOTHING')
            bad += not ok; print('ok   ' if ok else 'WRONG', q)
            if name.startswith('random'): chance += 1; nothing += m.group(2) == 'NOTHING'
    ok = nothing * 5 <= chance; bad += not ok; print('ok   ' if ok else 'WRONG', 'of %d random formulas %d draw nothing' % (chance, nothing))
    sys.exit(bad > 0)
