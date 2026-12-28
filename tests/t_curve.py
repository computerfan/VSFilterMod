"""t_curve.py: curves for \\t. A tag "on curve" from the header, or \\~vmoe~curve(formula) in the line, says how far a
\\t has brought its values. Each case is drawn at several times and compared with a script that must look the same."""
import sys, numpy as np, ctypes as C
from csri import Dll, Frame
NEW = Dll(); W, H = 960, 270; bad = 0
HEAD = '''[Script Info]
ScriptType: v4.00+
VmoeASS: 1.1
PlayResX: 960
PlayResY: 270
ScaledBorderAndShadow: yes

[V4+ Styles]
Format: Name, Fontname, Fontsize, PrimaryColour, SecondaryColour, OutlineColour, BackColour, Bold, Italic, Underline, StrikeOut, ScaleX, ScaleY, Spacing, Angle, BorderStyle, Outline, Shadow, Alignment, MarginL, MarginR, MarginV, Encoding
Style: Default,Arial,96,&H00FFFFFF,&H000000FF,&H00302820,&H80000000,-1,0,0,0,100,100,0,0,1,3,0,5,10,10,10,1

[Events]
Format: Layer, Start, End, Style, Name, MarginL, MarginR, MarginV, Effect, Text
'''
PLAIN = HEAD.replace('VmoeASS: 1.1\n', '')
CURVES = '''vmoe tag my~lin: on curve
vmoe formula my~lin: out = p
vmoe tag my~pow: on curve; a = 2 in 0.1..10
vmoe formula my~pow: out = p ^ a
vmoe tag my~two: on curve; lo = 0; hi = 1
vmoe formula my~two: out = mix(lo, hi, p)
vmoe tag my~end: on curve
vmoe formula my~end: out = 1
vmoe tag my~pulse: on curve
vmoe formula my~pulse: out = sin(p * 180)
vmoe tag my~over: on curve
vmoe formula my~over: out = p * 3 - 1
vmoe tag my~far: on curve
vmoe formula my~far: out = 1e9 * (p - 0.5)
vmoe tag my~nan: on curve
vmoe formula my~nan: out = log(p - 2) / (p - p)
vmoe tag my~span: on curve
vmoe formula my~span: out = span / 1000
vmoe tag my~time: on curve
vmoe formula my~time: out = t / dur
vmoe tag my~place: on curve
vmoe formula my~place: out = p + x
vmoe tag my~body: on curve
vmoe formula my~body: out = body(0, 0)
vmoe tag my~noout: on curve
vmoe formula my~noout: q = p
vmoe tag my~setp: on curve
vmoe formula my~setp: p = 1; out = p
vmoe tag my~pass: on curve; pass a 1
vmoe formula my~pass a: out = 1
vmoe formula my~pass: out = p
vmoe tag my~named: on curve; p = 1
vmoe formula my~named: out = p
vmoe tag my~glim: on fill; amount = 1 in 0..4; tint = &HFF40A0&
vmoe formula my~glim: out = mix(out, tint, clamp(amount * (0.5 + 0.5 * sin(x * 3)), 0, 1))
vmoe tag my~drift: on layer behind; reach = 140; speed = 60 in 0..400; life = 1200 in 100..20000; dye = &HF0C8A0&; sim cloud 1/2 every 33
vmoe formula my~drift cloud: vx = noise(bx / 45, by / 45, t / 4000, 2) * speed * 2; vy = (noise(bx / 45 + 9, by / 45, t / 4000, 2) * 2 - 0.7) * speed
vmoe formula my~drift cloud: out = max(cloud(x - vx * dt, y - vy * dt).r * exp(-dt * 1000 / life), body(x, y))
vmoe formula my~drift: out = rgba(dye.r, dye.g, dye.b, cloud(x, y).r * 0.8)
vmoe tag my~halo: on layer behind; reach = size * 3; size = 12 in 1..100; tint = &HFF8040&
vmoe formula my~halo: out = rgba(tint.r, tint.g, tint.b, clamp(edge(x, y) + edge(x + size, y) + edge(x - size, y), 0, 1) * 0.7)
'''
WITH = HEAD.replace('VmoeASS: 1.1\n', 'VmoeASS: 1.1\n' + CURVES)
y, x = np.mgrid[0:H, 0:W]; BG = np.stack([(x * 7 + y * 3) % 256, (x * 2 + y * 5) % 256, (x + y * 2) % 200, 255 + 0 * x], -1).astype(np.uint8)
TIMES = [0.0, 0.3, 1.0, 1.9, 2.5, 4.9]
def script(lines, head):
    out = head
    for i, l in enumerate(lines): out += 'Dialogue: %d,0:00:00.00,0:00:05.00,Default,,0,0,0,,%s\n' % (i, l)
    return out.encode('utf-8-sig')
def draw(dll, lines, head=WITH, times=TIMES):
    s = dll.open(script(lines, head), None, W, H); out = []
    for tt in times:
        a = BG.copy(); f = Frame(0x102); f.planes[0] = a.ctypes.data; f.strides[0] = W * 4; s.d.csri_render(s.p, C.byref(f), tt); out.append(a[..., :3].astype(int))
    s.close(); return np.stack(out)
def note(ok, name, what):
    global bad; bad += not ok; print('%-4s %-78s %s' % ('ok' if ok else 'BAD', name, what), flush=True)
def same(name, a, b, tol=0, few=None, da=None, db=None, ha=WITH, hb=WITH, times=TIMES, least=500, moves=True):
    """a drawn by da looks as b drawn by db; moves: the pictures are not all one (the \\t does something).
    With tol a few pixels may differ by more: a formula gives a number in single precision, and a point of an outline
    that lies between two eighths of a pixel can go to the other one (seen: up to 32 pixels in six pictures)"""
    few = few if few is not None else 60 if tol else 0
    A, Bq = draw(da or NEW, a, ha, times), draw(db or NEW, b, hb, times); d = np.abs(A - Bq).max(-1); n = int((d > tol).sum())
    drawn = int((A != BG[..., :3]).any(-1).sum()) // len(times); still = moves and len(times) > 1 and all((A[k] == A[0]).all() for k in range(1, len(times)))
    note(n <= few and drawn >= least and not still, name, 'differ %5d (largest %3d), drawn %6d%s' % (n, int(d.max()), drawn, ', BUT NOTHING MOVES' if still else '')); return A
def differ(name, a, b, times=TIMES, ha=WITH, hb=WITH):
    A, Bq = draw(NEW, a, ha, times), draw(NEW, b, hb, times); n = int((np.abs(A - Bq).max(-1) > 8).sum()); note(n > 500, name, 'differ %d' % n)

T = lambda tags, text='Curve': '{\\an5\\pos(480,135)%s}%s' % (tags, text)
SC = '\\fscx220\\frz25\\bord8'   # what the \t brings
print('--- a curve from the header')
same('out = p is the plain \\t', [T('\\t(0,2000,%s\\~my~lin())' % SC)], [T('\\t(0,2000,%s)' % SC)], tol=1)
same('out = p ^ a with its default is \\t with 2', [T('\\t(0,2000,%s\\~my~pow())' % SC)], [T('\\t(0,2000,2,%s)' % SC)], tol=1)
same('  with a value: 0.5', [T('\\t(0,2000,%s\\~my~pow(0.5))' % SC)], [T('\\t(0,2000,0.5,%s)' % SC)], tol=1)
same('  with a value beyond its range: kept in it', [T('\\t(0,2000,%s\\~my~pow(99))' % SC)], [T('\\t(0,2000,10,%s)' % SC)], tol=1)
same('the curve before the other tags', [T('\\t(0,2000,\\~my~pow(2)%s)' % SC)], [T('\\t(0,2000,2,%s)' % SC)], tol=1)
same('the curve between them', [T('\\t(0,2000,\\fscx220\\~my~pow(2)\\frz25\\bord8)')], [T('\\t(0,2000,2,%s)' % SC)], tol=1)
same('two curves: the last', [T('\\t(0,2000,\\~my~lin()%s\\~my~pow(2))' % SC)], [T('\\t(0,2000,2,%s)' % SC)], tol=1)
same('an acceleration beside the curve counts for nothing', [T('\\t(0,2000,7,%s\\~my~lin())' % SC)], [T('\\t(0,2000,%s)' % SC)], tol=1)
same('a \\t without times', [T('\\t(%s\\~my~pow(2))' % SC)], [T('\\t(2,%s)' % SC)], tol=1)
same('a \\t with an acceleration and no times', [T('\\t(3,%s\\~my~pow(2))' % SC)], [T('\\t(2,%s)' % SC)], tol=1)
same('a \\t that starts later', [T('\\t(800,2200,%s\\~my~pow(3))' % SC)], [T('\\t(800,2200,3,%s)' % SC)], tol=1)
same('two values, the first left empty', [T('\\t(0,2000,%s\\~my~two(,0.5))' % SC)], [T('\\t(0,4000,%s)' % SC)], tol=1, few=10, times=[0.0, 0.3, 1.0, 1.9])
same('  and after the end it stays where the curve ends', [T('\\t(0,2000,%s\\~my~two(,0.5))' % SC)], [T('\\fscx160\\frz12.5\\bord5.5')], tol=1, times=[2.5, 4.9], moves=False)
same('the next \\t goes its own way', [T('\\t(0,1000,\\fscx220\\~my~pow(2))\\t(1000,2000,\\frz25\\bord8)')], [T('\\t(0,1000,2,\\fscx220)\\t(1000,2000,\\frz25\\bord8)')], tol=1)
same('  and the one before', [T('\\t(0,1000,\\fscx220)\\t(1000,2000,\\frz25\\bord8\\~my~pow(2))')], [T('\\t(0,1000,\\fscx220)\\t(1000,2000,2,\\frz25\\bord8)')], tol=1)
same('a curve that is 1 all the time: the values at once, also before the \\t', [T('\\t(800,2200,%s\\~my~end())' % SC)], [T(SC)], moves=False)
same('a curve that comes back: the values in the middle', [T('\\t(0,2000,%s\\~my~pulse())' % SC)], [T(SC)], tol=1, times=[1.0], moves=False)
same('  and none at the end', [T('\\t(0,2000,%s\\~my~pulse())' % SC)], [T('')], tol=1, times=[2.0, 2.5, 4.9], moves=False)
same('span is the \\t\'s length: half the way', [T('\\t(1000,1500,%s\\~my~span())' % SC)], [T('\\fscx160\\frz12.5\\bord5.5')], tol=1, moves=False)
same('  and all of it', [T('\\t(1000,2000,%s\\~my~span())' % SC)], [T(SC)], moves=False)
same('t and dur are the line\'s', [T('\\t(1000,1500,%s\\~my~time())' % SC)], [T('\\t(0,5000,%s)' % SC)], tol=1)

print('--- beyond the ends')
same('twice the way at the end', [T('\\t(0,2000,\\frz30\\fscx150\\~my~over())')], [T('\\frz60\\fscx200')], tol=1, times=[2.0, 2.5], moves=False)
same('and the other way at the start', [T('\\t(1000,2000,\\frz30\\~my~over())')], [T('\\frz-30')], tol=1, times=[0.0, 0.5, 1.0], moves=False)
same('a colour stays a colour: past black', [T('\\t(0,2000,\\1c&H000080&\\~my~over())')], [T('\\1c&H000001&')], tol=1, times=[2.0, 2.5], moves=False)
same('  and past white', [T('\\1c&H808080&\\t(1000,2000,\\1c&HC0C0C0&\\~my~over())')], [T('\\1c&H404040&')], tol=1, times=[0.0, 0.5], moves=False)
same('  the border\'s colour and a gradient', [T('\\t(0,2000,\\3c&HFFFFFF&\\1vc(&H000000&,&H000000&,&H000000&,&H000000&)\\~my~over())')],
     [T('\\3c&HFFFFFF&\\1vc(&H000000&,&H000000&,&H000000&,&H000000&)')], tol=1, times=[2.0, 2.5], moves=False)
same('  a colour that does not reach the end of its range goes on', [T('\\t(0,2000,\\3c&H202020&\\~my~over())')], [T('\\3c&H101820&')], tol=1, times=[2.0, 2.5], moves=False)
same('an alpha stays an alpha: past clear', [T('\\t(0,2000,\\1a&H90&\\~my~over())')], [T('\\1a&HFF&')], tol=1, times=[2.0, 2.5], moves=False)
same('  and past opaque', [T('\\alpha&H40&\\t(1000,2000,\\alpha&H80&\\~my~over())')], [T('\\alpha&H00&')], tol=1, times=[0.0, 0.5], moves=False)
same('  a gradient\'s alpha', [T('\\t(0,2000,\\1va(&H90&,&H90&,&H90&,&H90&)\\~my~over())')], [T('\\1va(&HFF&,&HFF&,&HFF&,&HFF&)')], tol=1, times=[2.0, 2.5], moves=False)
same('a curve that gives a billion goes 100 times the way', [T('\\t(0,2000,\\frz1\\~my~far())')], [T('\\frz100')], tol=1, times=[2.0, 2.5], moves=False)
same('  and -100 times', [T('\\t(1000,2000,\\frz1\\~my~far())')], [T('\\frz-100')], tol=1, times=[0.0, 0.5], moves=False)
same('a curve that is no number: no way at all', [T('\\t(0,2000,%s\\~my~nan())' % SC)], [T('')], times=[0.5, 1.0, 2.5], moves=False)

print('--- curves with a mistake, and things that are no curves: the \\t goes as without')
same('x in a curve of a \\t is 0: out = p + x goes evenly', [T('\\t(0,2000,3,%s\\~my~place())' % SC)], [T('\\t(0,2000,%s)' % SC)], tol=1)
for n, why in (('body', 'the letters in a curve'), ('noout', 'no out'), ('setp', 'p given a value'), ('pass', 'a pass'),
               ('named', 'a value called p'), ('nosuch', 'a name that is not there'), ('glim', 'a tag on fill')):
    if n == 'glim': same(why + ' is no curve: the \\t goes by its acceleration, and the tag paints', [T('\\~my~glim(1)\\t(0,2000,3,%s\\~my~glim(1))' % SC)], [T('\\~my~glim(1)\\t(0,2000,3,%s)' % SC)], tol=2)
    else: same(why, [T('\\t(0,2000,3,%s\\~my~%s())' % (SC, n))], [T('\\t(0,2000,3,%s)' % SC)])
same('a curve outside a \\t does nothing', [T('\\~my~pow(2)' + SC)], [T(SC)], moves=False)
same('  nor between two of them', [T('\\t(0,1000,\\fscx220)\\~my~pow(2)\\t(1000,2000,\\frz25\\bord8)')], [T('\\t(0,1000,\\fscx220)\\t(1000,2000,\\frz25\\bord8)')])

print('--- a formula in the line')
I = lambda f, acc='': [T('\\t(0,2000,%s%s\\~vmoe~curve(%s))' % (acc, SC, f))]
same('p', I('p'), [T('\\t(0,2000,%s)' % SC)], tol=1)
same('p ^ 2', I('p ^ 2'), [T('\\t(0,2000,2,%s)' % SC)], tol=1)
same('p*p, without spaces', I('p*p'), [T('\\t(0,2000,2,%s)' % SC)], tol=1)
same('brackets in it: 1-(1-p)*(1-p)', I('1-(1-p)*(1-p)'), I('2*p-p*p'), tol=1)
same('commas in it: clamp(p * 2, 0, 1)', I('clamp(p * 2, 0, 1)'), [T('\\t(0,1000,%s)' % SC)], tol=1)
same('  mix(0,1,p)', I('mix(0,1,p)'), [T('\\t(0,2000,%s)' % SC)], tol=1)
same('several formulas: s = p * p; out = s * s', I('s = p * p; out = s * s'), [T('\\t(0,2000,4,%s)' % SC)], tol=1)
same('  out==1 is a comparison, not a formula for out', I('p >= 0.5 ? 1 : 0'), I('q = p >= 0.5; out = q == 1 ? 1 : 0'))
same('before the other tags', [T('\\t(0,2000,\\~vmoe~curve(p ^ 2)%s)' % SC)], [T('\\t(0,2000,2,%s)' % SC)], tol=1)
same('an acceleration beside it counts for nothing', I('p', '7,'), [T('\\t(0,2000,%s)' % SC)], tol=1)
same('span, t and dur', [T('\\t(1000,1500,%s\\~vmoe~curve(span / 1000 + t / dur - t / dur))' % SC)], [T('\\fscx160\\frz12.5\\bord5.5')], tol=1, moves=False)
same('a script with no code in its header', I('p ^ 2'), [T('\\t(0,2000,2,%s)' % SC)], tol=1, ha=PLAIN, hb=PLAIN)
same('the same formula as the header\'s curve', I('p ^ 3'), [T('\\t(0,2000,%s\\~my~pow(3))' % SC)])
same('beyond the ends: a colour', [T('\\t(0,2000,\\1c&H000080&\\~vmoe~curve(p * 3 - 1))')], [T('\\1c&H000001&')], tol=1, times=[2.0, 2.5], moves=False)
same('x in a \\t is 0: its values do not come', I('x', '3,'), [T('')], moves=False)
for f, why in (('p +', 'half a formula'), ('', 'empty'), ('body(0,0)', 'the letters'), ('p = 1', 'p given a value'), ('q = p', 'no out'),
               ('nosuch(p)', 'a function that is not there'), ('p' + ' + p' * 1000, 'longer than 2000 characters'), ('p * 文', 'not ASCII'), ('p ? 1', 'half a choice')):
    same('with a mistake (%s): the \\t goes as without' % why, I(f, '3,'), [T('\\t(0,2000,3,%s)' % SC)])
same('what stands after its bracket is passed over', I('p)(p ^ 9', '3,'), [T('\\t(0,2000,%s)' % SC)], tol=1)
same('a number too large is the largest there is: 100 times the way', [T('\\t(0,2000,\\frz1\\~vmoe~curve(1e999999 * p))')], [T('\\frz100')], tol=1, times=[2.0, 2.5], moves=False)
same('outside a \\t it does nothing', [T('\\~vmoe~curve(p ^ 2)' + SC)], [T(SC)], moves=False)

print('--- tags of the script\'s own that a curve brings on their way')
same('a paint', [T('\\~my~glim(0)\\t(0,2000,\\~my~glim(3)\\~my~pow(2))')], [T('\\~my~glim(0)\\t(0,2000,2,\\~my~glim(3))')], tol=2)
same('a layer, and how far it reaches', [T('\\~my~halo(2)\\t(0,2000,\\~my~halo(30)\\~my~pow(2))')], [T('\\~my~halo(2)\\t(0,2000,2,\\~my~halo(30))')], tol=2)
same('  a layer that comes back is not cut off in the middle', [T('\\~my~halo(2)\\t(0,2000,\\~my~halo(30)\\~my~pulse())')], [T('\\~my~halo(30)')], tol=2, times=[1.0], moves=False)
same('a sim', [T('\\~my~drift(20)\\t(0,2000,\\~my~drift(300)\\~my~pow(2))', 'drift')], [T('\\~my~drift(20)\\t(0,2000,2,\\~my~drift(300))', 'drift')], tol=6, few=400, times=[0.3, 1.0, 1.9, 2.5])
same('  with a formula in the line', [T('\\~my~drift(20)\\t(0,2000,\\~my~drift(300)\\~vmoe~curve(p ^ 2))', 'drift')], [T('\\~my~drift(20)\\t(0,2000,2,\\~my~drift(300))', 'drift')], tol=6, few=400, times=[0.3, 1.0, 1.9, 2.5])
differ('  and the curve does change it', [T('\\~my~drift(20)\\t(0,2000,\\~my~drift(300)\\~my~pow(6))', 'drift')], [T('\\~my~drift(20)\\t(0,2000,\\~my~drift(300))', 'drift')], times=[1.0, 1.9])

print('failed:', bad)
sys.exit(bad != 0)
