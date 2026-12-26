r"""t_moves.py: a curve behind a move or a fade, a curve that gives the place, the ready-made curves; and with them
\3dsbas on a card and \ortho and \jitter on a \camera line. Each case is drawn two ways that must give the same frame:
with the new tag, and written out without it; or its place is worked out here and the line put there."""
import sys, math, numpy as np, ctypes as C
from csri import Dll, Frame
D = Dll(); W, H = 960, 540; bad = 0
HEAD = '''[Script Info]
ScriptType: v4.00+
VmoeASS: 1.1
PlayResX: 960
PlayResY: 540
ScaledBorderAndShadow: yes
WrapStyle: 2
vmoe tag my~soft: on curve; power = 3 in 0..20
vmoe formula my~soft: out = 1 - (1 - p) ^ power
vmoe tag my~dots: on fill; size = 9 in 1..100
vmoe formula my~dots: out = body * (sin(x * 360 / size) * sin(y * 360 / size) > 0 ? 1 : 0.4)
vmoe tag my~hill: on curve; rise = 100 in -2000..2000
vmoe formula my~hill: y = y - rise * sin(p * 180)
vmoe tag my~pull: on curve; cx = 0 in -100000..100000; cy = 0 in -100000..100000
vmoe formula my~pull: k = 2 * p * (1 - p); x = x + k * (cx - (x1 + x2) / 2); y = y + k * (cy - (y1 + y2) / 2)
vmoe tag my~drift: on layer behind; reach = 140; speed = 60 in 0..400; life = 1200 in 100..20000; dye = &HF0C8A0&; sim cloud 1/2 every 33
vmoe formula my~drift cloud: vx = noise(bx / 45, by / 45, t / 4000, 2) * speed * 2; vy = (noise(bx / 45 + 9, by / 45, t / 4000, 2) * 2 - 0.7) * speed
vmoe formula my~drift cloud: out = max(cloud(x - vx * dt, y - vy * dt).r * exp(-dt * 1000 / life), body(x, y))
vmoe formula my~drift: out = rgba(dye.r, dye.g, dye.b, cloud(x, y).r * 0.8)
vmoe tag my~fa: on fill
vmoe formula my~fa: out = out * (0.3 + 0.7 * ease(bx / w, 3))
vmoe tag my~fb: on fill
vmoe formula my~fb: q = clamp(bx / w, 0, 1); out = out * (0.3 + 0.7 * (q < 0.5 ? 4 * q^3 : 1 - (2 - 2 * q)^3 / 2))

[V4+ Styles]
Format: Name, Fontname, Fontsize, PrimaryColour, SecondaryColour, OutlineColour, BackColour, Bold, Italic, Underline, StrikeOut, ScaleX, ScaleY, Spacing, Angle, BorderStyle, Outline, Shadow, Alignment
Style: Default,Arial,72,&H00F0F0F0,&H0000C0FF,&H00703010,&H80000000,-1,0,0,0,100,100,0,0,1,3,0,5,10,10,10,1
Style: Box,Arial,72,&H00F0F0F0,&H0000C0FF,&H00703010,&H80000000,-1,0,0,0,100,100,0,0,3,6,0,5,10,10,10,1

[Events]
Format: Layer, Start, End, Style, Name, MarginL, MarginR, MarginV, Effect, Text
'''
y, x = np.mgrid[0:H, 0:W]; BG = np.stack([(x * 7 + y * 3) % 256 // 3 + 40, (x * 2 + y * 5) % 256 // 3 + 40, (x + y * 2) % 200 // 3 + 40, 255 + 0 * x], -1).astype(np.uint8)
def script(lines):
    out = HEAD
    for i, l in enumerate(lines):
        style, text = l if isinstance(l, tuple) else ('Default', l)
        layer = 0 if '\\3d' in text or '\\camera' in text else i  # (cards are put in order by their depth within one layer)
        out += 'Dialogue: %d,0:00:00.00,0:00:04.00,%s,,0,0,0,,%s\n' % (layer, style, text)
    return out.encode('utf-8-sig')
def draw(lines, times):
    s = D.open(script(lines), None, W, H); out = []
    for tt in times:
        a = BG.copy(); f = Frame(0x102); f.planes[0] = a.ctypes.data; f.strides[0] = W * 4; s.d.csri_render(s.p, C.byref(f), tt); out.append(a[..., :3].astype(int))
    s.close(); return np.stack(out)
def cmp(name, one, two, times=(0.4, 1.1, 2.3, 3.6), tol=24, few=40, differs=0):
    """one and two draw alike, at each of the times. one and two: lines, or a function of the time that gives lines.
    differs: they must NOT draw alike (the tag does something)"""
    global bad
    n = drawn = 0
    for tt in times:
        A = draw(one(tt) if callable(one) else one, [tt])[0]; Bq = draw(two(tt) if callable(two) else two, [tt])[0]
        n = max(n, int((np.abs(A - Bq).max(-1) > tol).sum())); drawn = max(drawn, int((A != BG[..., :3]).any(-1).sum()))
    ok = (n > (2000 if differs is True else differs)) if differs else (n <= few and drawn > 300); bad += not ok
    print('%-4s %-86s differ %6d, drawn %6d%s' % ('ok' if ok else 'BAD', name, n, drawn, '  (meant to differ)' if differs else ''), flush=True)

T = 'Text'
# ====================================================================================================================
print('--- 1. a curve behind a move or a fade')
P0 = '{\\an5\\bord3}'
MOVES = (('\\move with times', '\\move(160,140,800,400,500,3000)'), ('\\move without times', '\\move(160,400,800,140)'),
         ('\\mover', '\\mover(300,270,600,270,0,300,40,120,400,3200)'), ('\\moves3', '\\moves3(120,420,480,60,840,420,300,3300)'),
         ('\\moves4', '\\moves4(120,420,300,60,660,480,840,120,300,3300)'))
for name, tag in MOVES:
    cmp('%s: the curve p is the even way' % name, ['{\\an5%s}%s' % (tag, T)], ['{\\an5%s\\~vmoe~curve(p)}%s' % (tag, T)])
    cmp('%s: a curve does something' % name, ['{\\an5%s}%s' % (tag, T)], ['{\\an5%s\\~vmoe~curve(p^4)}%s' % (tag, T)], differs=True)
cmp('\\org with two places: the curve p', ['{\\an5\\pos(480,270)\\frz30\\org(100,100,800,500,300,3300)}' + T], ['{\\an5\\pos(480,270)\\frz30\\org(100,100,800,500,300,3300)\\~vmoe~curve(p)}' + T])
cmp('\\org with two places: a curve does something', ['{\\an5\\pos(480,270)\\frz30\\org(100,100,800,500,300,3300)}' + T], ['{\\an5\\pos(480,270)\\frz30\\org(100,100,800,500,300,3300)\\~vmoe~curve(p^4)}' + T], differs=True, times=(1.2, 2.0))
CL = '\\clip(m 300 180 l 660 180 660 360 300 360)'
cmp('\\movevc: the curve p', ['{\\an5\\pos(480,270)\\fs160%s\\movevc(-200,0,200,0,300,3300)}Clipped' % CL], ['{\\an5\\pos(480,270)\\fs160%s\\movevc(-200,0,200,0,300,3300)\\~vmoe~curve(p)}Clipped' % CL])
cmp('\\movevc: a curve does something', ['{\\an5\\pos(480,270)\\fs160%s\\movevc(-200,0,200,0,300,3300)}Clipped' % CL], ['{\\an5\\pos(480,270)\\fs160%s\\movevc(-200,0,200,0,300,3300)\\~vmoe~curve(p^4)}Clipped' % CL], differs=True, times=(1.2, 2.0))
FT = (0.1, 0.3, 0.6, 2.0, 3.5, 3.8)
cmp('\\fad: the curve p', ['{\\an5\\pos(480,270)\\fad(700,900)}' + T], ['{\\an5\\pos(480,270)\\fad(700,900)\\~vmoe~curve(p)}' + T], times=FT, tol=3)
cmp('\\fade: the curve p', ['{\\an5\\pos(480,270)\\fade(255,32,224,200,900,3000,3900)}' + T], ['{\\an5\\pos(480,270)\\fade(255,32,224,200,900,3000,3900)\\~vmoe~curve(p)}' + T], times=FT, tol=3)

# where a bent move is: worked out here and written as \pos
def lerp(a, b, f): return a + (b - a) * f
def moved(f, t1, t2, A=(160, 140), Bp=(800, 400)):
    def lines(tt):
        p = min(max((tt * 1000 - t1) / (t2 - t1), 0), 1); o = f(p)
        return ['%s{\\pos(%.3f,%.3f)}%s' % (P0, lerp(A[0], Bp[0], o), lerp(A[1], Bp[1], o), T)]
    return lines
MV = '\\move(160,140,800,400,500,3000)'
for name, formula, f in (('p^2', 'p^2', lambda p: p * p), ('1-(1-p)^3', '1-(1-p)^3', lambda p: 1 - (1 - p) ** 3),
                         ('beyond the end, 1.3*p', '1.3*p', lambda p: 1.3 * p), ('before the start, 0.2+0.8*p', '0.2+0.8*p', lambda p: 0.2 + 0.8 * p),
                         ('there and back, sin(p*180)', 'sin(p*180)', lambda p: math.sin(p * math.pi)),
                         ('below the start, -0.3*sin(p*180)', '0-0.3*sin(p*180)', lambda p: -0.3 * math.sin(p * math.pi)),
                         ('steps, floor(p*4)/4', 'floor(p*4)/4', lambda p: math.floor(p * 4 + 1e-9) / 4)):
    cmp('\\move by %s is where the formula puts it' % name, moved(f, 500, 3000), ['%s{%s\\~vmoe~curve(%s)}%s' % (P0, MV, formula, T)], times=(0.2, 0.9, 1.75, 2.6, 3.4), few=120)
cmp('a curve with a name is the same curve written in the line', ['%s{%s\\~vmoe~curve(1-(1-p)^3)}%s' % (P0, MV, T)], ['%s{%s\\~my~soft(3)}%s' % (P0, MV, T)])
cmp('a curve with a name takes its value', ['%s{%s\\~vmoe~curve(1-(1-p)^5)}%s' % (P0, MV, T)], ['%s{%s\\~my~soft(5)}%s' % (P0, MV, T)])
cmp('span is the length of the move', moved(lambda p: p * 0.5, 500, 3000), ['%s{%s\\~vmoe~curve(p*span/5000)}%s' % (P0, MV, T)])
cmp('a second \\move does not count and takes its curve with it', ['%s{%s}%s' % (P0, MV, T)], ['%s{%s\\move(0,0,900,500)\\~vmoe~curve(p^4)}%s' % (P0, MV, T)])
cmp('a curve that is not the next tag does nothing', ['%s{%s\\1c&H80FFFF&}%s' % (P0, MV, T)], ['%s{%s\\1c&H80FFFF&\\~vmoe~curve(p^4)}%s' % (P0, MV, T)])
cmp('a curve in the next block does nothing', ['%s{%s}%s' % (P0, MV, T)], ['%s{%s}{\\~vmoe~curve(p^4)}%s' % (P0, MV, T)])
cmp('a curve behind \\pos does nothing', ['%s{\\pos(300,200)}%s' % (P0, T)], ['%s{\\pos(300,200)\\~vmoe~curve(p^4)}%s' % (P0, T)])
cmp('a curve with a mistake: the move goes evenly', ['%s{%s}%s' % (P0, MV, T)], ['%s{%s\\~vmoe~curve(p +)}%s' % (P0, MV, T)])
cmp('a curve that gives no number: the first place', ['%s{\\pos(160,140)}%s' % (P0, T)], ['%s{%s\\~vmoe~curve(sqrt(0-1-p))}%s' % (P0, MV, T)])
cmp('a move and a fade, each with its curve', lambda tt: ['%s{\\pos(%.3f,%.3f)\\fad(1000,1000)\\~vmoe~curve(p^2)}%s' % (P0, lerp(160, 800, min(tt / 4, 1) ** 3), lerp(140, 400, min(tt / 4, 1) ** 3), T)],
    ['%s{\\move(160,140,800,400)\\~vmoe~curve(p^3)\\fad(1000,1000)\\~vmoe~curve(p^2)}%s' % (P0, T)], times=(0.5, 2.0, 3.5), tol=6, few=120)
cmp('a move with its curve and a \\t with its own', lambda tt: ['%s{\\pos(%.3f,%.3f)\\t(\\frz90\\~vmoe~curve(p^2))}%s' % (P0, lerp(160, 800, min(tt / 4, 1) ** 3), lerp(140, 400, min(tt / 4, 1) ** 3), T)],
    ['%s{\\move(160,140,800,400)\\~vmoe~curve(p^3)\\t(\\frz90\\~vmoe~curve(p^2))}%s' % (P0, T)], times=(0.5, 2.0, 3.5), few=120)
# \mover, \moves3 by a curve: the same tag, evenly, at the time the curve has brought it to
def warped(tag, f, t1=0, t2=4000):
    def lines(tt):
        p = min(max((tt * 1000 - t1) / (t2 - t1), 0), 1)
        return ['{\\an5%s}%s' % (tag, T)], t1 / 1000 + (t2 - t1) / 1000 * f(p)
    return lines
for name, tag in (('\\mover', '\\mover(300,270,600,270,0,300,40,120)'), ('\\moves3', '\\moves3(120,420,480,60,840,420)'), ('\\moves4', '\\moves4(120,420,300,60,660,480,840,120)'),
                  ('\\move', '\\move(160,400,800,140)')):
    n = 0
    for tt in (0.8, 1.6, 2.4, 3.2):  # (where the squared time is a whole millisecond)
        ref, at = warped(tag, lambda p: p * p)(tt); A = draw(ref, [at])[0]; Bq = draw(['{\\an5%s\\~vmoe~curve(p^2)}%s' % (tag, T)], [tt])[0]
        n = max(n, int((np.abs(A - Bq).max(-1) > 24).sum()))
    ok = n <= 150; bad += not ok; print('%-4s %-86s differ %6d' % ('ok' if ok else 'BAD', '%s by p^2 is the even one at its time squared' % name, n), flush=True)
# fades: the alpha worked out here, written as a \fade that stands still
def still(a): return ['{\\an5\\pos(480,270)\\fade(%d,%d,%d,0,1,2,3)}%s' % (a, a, a, T)]
def fad(formula): return ['{\\an5\\pos(480,270)\\fad(1000,1000)\\~vmoe~curve(%s)}%s' % (formula, T)]
for name, formula, tt, a in (('in by p^2, half way', 'p^2', 0.5, 255 * 0.75), ('out by p^2, half way', 'p^2', 3.5, 255 * 0.25), ('between the parts', 'p^2', 2.0, 0),
                             ('in by the first part alone', 'part == 1 ? p^2 : p', 0.5, 255 * 0.75), ('out by the second part alone', 'part == 1 ? p^2 : p', 3.5, 127.5),
                             ('in that stops half way: held between', 'part == 1 ? 0.5*p : p', 2.0, 127.5), ('... and out from there', 'part == 1 ? 0.5*p : p', 3.5, 127.5 + 127.5 * 0.5),
                             ('beyond its range is held', '2*p', 0.75, 0), ('there and back: unseen again', 'part == 1 ? sin(p*180) : 0', 2.0, 255)):
    cmp('\\fad %s' % name, still(int(a)), fad(formula), times=(tt,), tol=4, few=40) if a < 250 else None
    if a >= 250:
        A = draw(fad(formula), [tt])[0]; n = int((A != BG[..., :3]).any(-1).sum()); ok = n == 0; bad += not ok
        print('%-4s %-86s drawn %6d' % ('ok' if ok else 'BAD', '\\fad %s' % name, n), flush=True)
cmp('\\fad(0,1000) with a curve is seen from its first frame', ['{\\an5\\pos(480,270)\\fad(0,1000)}' + T], ['{\\an5\\pos(480,270)\\fad(0,1000)\\~vmoe~curve(p)}' + T], times=(0.0, 0.02, 2.0, 3.5), tol=3)
# cards
cmp('a card: \\move by a curve is where the formula puts it', lambda tt: ['{\\3d\\an5\\pos(%.3f,%.3f)}%s' % (lerp(160, 800, min(tt / 4, 1) ** 2), lerp(140, 400, min(tt / 4, 1) ** 2), T)],
    ['{\\3d\\an5\\move(160,140,800,400)\\~vmoe~curve(p^2)}' + T], few=120)
cmp('a card: across and deeper by the same curve is a straight way', lambda tt: ['{\\3d\\an5\\pos(%.3f,%.3f,%.3f)}%s' % (lerp(160, 800, 1 - (1 - min(tt / 4, 1)) ** 3), lerp(140, 400, 1 - (1 - min(tt / 4, 1)) ** 3), 600 * (1 - (1 - min(tt / 4, 1)) ** 3), T)],
    ['{\\3d\\an5\\move(160,140,800,400)\\~vmoe~curve(1-(1-p)^3)\\t(\\z600\\~vmoe~curve(1-(1-p)^3))}' + T], few=120)
# a tag of the script's own on a line that moves by a curve
cmp('a fill of the script\'s own on a move by the curve p', ['%s{%s\\~my~dots(11)}%s' % (P0, MV, T)], ['%s{%s\\~vmoe~curve(p)\\~my~dots(11)}%s' % (P0, MV, T)])
# the same frame whatever was drawn before
L = ['%s{%s\\~vmoe~curve(1-exp(0-6*p)*cos(p*720))\\fad(600,600)\\~vmoe~curve(p^2)}%s' % (P0, MV, T)]
A = draw(L, [0.3, 1.0, 2.0, 3.7]); Bq = np.stack([draw(L, [tt])[0] for tt in (3.7, 2.0, 1.0, 0.3)])[::-1]; n = int((A != Bq).any(-1).sum()); bad += n != 0
print('%-4s %-86s differ %6d' % ('ok' if n == 0 else 'BAD', 'a frame is the same whatever was drawn before it', n), flush=True)

# ====================================================================================================================
print('--- 2. \\3dsbas')
DIST = 480 / math.tan(math.radians(39.6 / 2))  # the default camera stands this far before z 0
DRESS = (('\\bord', '\\bord8', '\\bord4'), ('\\xbord \\ybord', '\\xbord10\\ybord4', '\\xbord5\\ybord2'), ('\\shad', '\\bord0\\shad12', '\\bord0\\shad6'),
         ('\\xshad \\yshad', '\\bord2\\xshad-14\\yshad8', '\\bord1\\xshad-7\\yshad4'), ('\\blur', '\\bord6\\blur8', '\\bord3\\blur4'),
         ('\\xblur', '\\bord0\\xblur12', '\\bord0\\xblur6'), ('\\yblur', '\\bord0\\yblur12', '\\bord0\\yblur6'),
         ('\\bord \\shad \\blur', '\\bord8\\shad10\\blur6', '\\bord4\\shad5\\blur3'))
for name, full, half in DRESS:
    cmp('%s at z 0: \\3dsbas1 changes nothing' % name, ['{\\3d\\an5\\pos(480,270)%s}%s' % (full, T)], ['{\\3d\\3dsbas1\\an5\\pos(480,270)%s}%s' % (full, T)], times=(1.0,), few=0)
    cmp('%s twice as far: the flat line at half size with half of it' % name, ['{\\an5\\pos(%.3f,%.3f)\\fscx50\\fscy50%s}%s' % (480 + (300 - 480) / 2, 270 + (180 - 270) / 2, half, T)],
        ['{\\3d\\3dsbas1\\an5\\pos(300,180,%.3f)%s}%s' % (DIST, full, T)], times=(1.0,), few=150)
    cmp('%s twice as far: without \\3dsbas1 it keeps its measure' % name, ['{\\an5\\pos(%.3f,%.3f)\\fscx50\\fscy50%s}%s' % (480 + (300 - 480) / 2, 270 + (180 - 270) / 2, full, T)],
        ['{\\3d\\an5\\pos(300,180,%.3f)%s}%s' % (DIST, full, T)], times=(1.0,), few=150)
cmp('half as far: twice the border', ['{\\3d\\an5\\pos(480,270,%.3f)\\bord8\\shad6}%s' % (-DIST / 2, T)], ['{\\3d\\3dsbas1\\an5\\pos(480,270,%.3f)\\bord4\\shad3}%s' % (-DIST / 2, T)], times=(1.0,), tol=40, few=100)
cmp('twice as far, \\an7: the border at half, the letters where the flat line has them', ['{\\an7\\pos(%.3f,%.3f)\\fscx50\\fscy50\\bord6\\shad4}%s' % (480 + (300 - 480) / 2, 270 + (180 - 270) / 2, T)],
    ['{\\3d\\3dsbas1\\an7\\pos(300,180,%.3f)\\bord12\\shad8}%s' % (DIST, T)], times=(1.0,), few=150)
cmp('twice as far, two rows at \\an3', ['{\\an3\\pos(%.3f,%.3f)\\fscx50\\fscy50\\bord6\\shad4}Two\\Nrows' % (480 + (700 - 480) / 2, 270 + (400 - 270) / 2)],
    ['{\\3d\\3dsbas1\\an3\\pos(700,400,%.3f)\\bord12\\shad8}Two\\Nrows' % DIST], times=(1.0,), few=300)  # (267 without \3dsbas too, with \bord6 both ways: the rows)
cmp('the tag in full, \\~vmoe~3dsbas(1)', ['{\\3d\\3dsbas1\\an5\\pos(300,180,%.3f)\\bord8}%s' % (DIST, T)], ['{\\3d\\~vmoe~3dsbas(1)\\an5\\pos(300,180,%.3f)\\bord8}%s' % (DIST, T)], times=(1.0,), few=0)
cmp('on the \\camera line it counts for its cards', ['{\\camera}', '{\\3d\\3dsbas1\\an5\\pos(300,180,%.3f)\\bord8\\blur4}%s' % (DIST, T)], ['{\\camera\\3dsbas1}', '{\\3d\\an5\\pos(300,180,%.3f)\\bord8\\blur4}%s' % (DIST, T)], times=(1.0,), few=0)
cmp('... and a card\'s own \\3dsbas0 comes first', ['{\\camera}', '{\\3d\\an5\\pos(300,180,%.3f)\\bord8\\blur4}%s' % (DIST, T)], ['{\\camera\\3dsbas1}', '{\\3d\\3dsbas0\\an5\\pos(300,180,%.3f)\\bord8\\blur4}%s' % (DIST, T)], times=(1.0,), few=0)
cmp('... as a card\'s own \\3dsbas1 does under a camera without it', ['{\\camera\\3dsbas1}', '{\\3d\\an5\\pos(300,180,%.3f)\\bord8\\blur4}%s' % (DIST, T)], ['{\\camera}', '{\\3d\\3dsbas1\\an5\\pos(300,180,%.3f)\\bord8\\blur4}%s' % (DIST, T)], times=(1.0,), few=0)
cmp('a camera of another name does not count', ['{\\camera(b)\\3dsbas1}', '{\\3d\\an5\\pos(300,180,%.3f)\\bord8}%s' % (DIST, T)], ['{\\3d\\an5\\pos(300,180,%.3f)\\bord8}%s' % (DIST, T)], times=(1.0,), few=0)
cmp('\\3dsbas1 does something far away', ['{\\3d\\an5\\pos(300,180,%.3f)\\bord8}%s' % (DIST, T)], ['{\\3d\\3dsbas1\\an5\\pos(300,180,%.3f)\\bord8}%s' % (DIST, T)], times=(1.0,), differs=500)
cmp('\\be stays', ['{\\3d\\an5\\pos(300,180,%.3f)\\bord0\\be6}%s' % (DIST, T)], ['{\\3d\\3dsbas1\\an5\\pos(300,180,%.3f)\\bord0\\be6}%s' % (DIST, T)], times=(1.0,), few=0)
cmp('the box of border style 3 stays', [('Box', '{\\3d\\an5\\pos(300,180,%.3f)}%s' % (DIST, T))], [('Box', '{\\3d\\3dsbas1\\an5\\pos(300,180,%.3f)}%s' % (DIST, T))], times=(1.0,), few=0)
cmp('a parallel lens: no depth, no change', ['{\\camera\\lens(4)}', '{\\3d\\an5\\pos(300,180,%.3f)\\bord8\\blur4}%s' % (DIST, T)], ['{\\camera\\lens(4)}', '{\\3d\\3dsbas1\\an5\\pos(300,180,%.3f)\\bord8\\blur4}%s' % (DIST, T)], times=(1.0,), few=0)
cmp('a narrower \\fov from the same place: twice the size, twice the border', ['{\\camera\\fov%.4f}' % math.degrees(2 * math.atan(math.tan(math.radians(19.8)) / 2)), '{\\3d\\3dsbas1\\an5\\pos(480,270)\\bord4\\shad3}' + T],
    ['{\\an5\\pos(480,270)\\fscx200\\fscy200\\bord8\\shad6}' + T], times=(1.0,), few=300) if False else None
cmp('a camera twice as far: half the border', ['{\\an5\\pos(480,270)\\fscx50\\fscy50\\bord4\\shad3}' + T], ['{\\camera\\cpos(480,270,%.3f)}' % (-2 * DIST), '{\\3d\\3dsbas1\\an5\\pos(480,270)\\bord8\\shad6}' + T], times=(1.0,), few=150)
cmp('a turn about its own \\pos does not change it', ['{\\3d\\an5\\pos(300,180,%.3f)\\bord4\\fry50}%s' % (DIST, T)], ['{\\3d\\3dsbas1\\an5\\pos(300,180,%.3f)\\bord8\\fry50}%s' % (DIST, T)], times=(1.0,), few=150)
SX, SZ = 480 + 400 * math.cos(math.radians(60)), 400 * math.sin(math.radians(60))
cmp('a card swung away about a far \\org is as one that stands there', ['{\\3d\\3dsbas1\\an5\\pos(%.3f,270,%.3f)\\bord8\\fry60}%s' % (SX, SZ, T)], ['{\\3d\\3dsbas1\\an5\\pos(880,270)\\org(480,270)\\bord8\\fry60}' + T], times=(1.0,), few=150)
cmp('... with the border its distance there gives', ['{\\3d\\an5\\pos(880,270)\\org(480,270)\\bord%.4f\\fry60}%s' % (8 * DIST / (DIST + SZ), T)], ['{\\3d\\3dsbas1\\an5\\pos(880,270)\\org(480,270)\\bord8\\fry60}' + T], times=(1.0,), tol=40, few=100)
cmp('glass: bend and bevel at half', ['{\\an5\\pos(390,225)\\fscx50\\fscy50\\fs200\\bord0\\glass(20,0.6,4,12)}GL'], ['{\\3d\\3dsbas1\\an5\\pos(300,180,%.3f)\\fs200\\bord0\\glass(40,0.6,8,12)}GL' % DIST], times=(1.0,), few=400)
cmp('glow: the radius at half', ['{\\an5\\pos(390,225)\\fscx50\\fscy50\\fs200\\bord0\\bloom(3,1.5,4)}GL'], ['{\\3d\\3dsbas1\\an5\\pos(300,180,%.3f)\\fs200\\bord0\\bloom(6,1.5,4)}GL' % DIST], times=(1.0,), few=400)
cmp('a moving pattern: its scale at half', ['{\\an5\\pos(390,225)\\fscx50\\fscy50\\fs200\\bord0\\1noise(20,0,2,5)}GL'], ['{\\3d\\3dsbas1\\an5\\pos(300,180,%.3f)\\fs200\\bord0\\1noise(40,0,2,5)}GL' % DIST], times=(1.0,), few=400, tol=40)
# a camera that comes nearer: at each time the card is as under a camera that stands there, with the lengths worked out here
def near(tt):
    z = lerp(-DIST * 2, -DIST, min(tt / 4, 1)); m = DIST / -z
    return ['{\\camera\\cpos(480,270,%.4f)}' % z, '{\\3d\\an5\\pos(480,270)\\bord%.4f\\shad%.4f}%s' % (8 * m, 6 * m, T)]
cmp('a camera that comes nearer: the border grows with the letters', near, ['{\\camera\\cpos(480,270,%.3f)\\t(\\cpos(480,270,%.3f))}' % (-2 * DIST, -DIST), '{\\3d\\3dsbas1\\an5\\pos(480,270)\\bord8\\shad6}' + T], times=(0.3, 1.0, 2.0, 3.0, 3.9), tol=40, few=100)
L = ['{\\camera\\cpos(480,270,%.3f)\\t(\\cpos(700,200,%.3f))}' % (-2 * DIST, -DIST * 0.7), '{\\3d\\3dsbas1\\an5\\pos(480,270)\\bord8\\shad6\\blur3\\t(\\fry70)}' + T]
A = draw(L, [0.3, 1.0, 2.0, 3.7]); Bq = np.stack([draw(L, [tt])[0] for tt in (3.7, 2.0, 1.0, 0.3)])[::-1]; n = int((A != Bq).any(-1).sum()); bad += n != 0
print('%-4s %-86s differ %6d' % ('ok' if n == 0 else 'BAD', 'a frame is the same whatever was drawn before it', n), flush=True)

# ====================================================================================================================
print('--- 3. \\ortho and \\jitter on a \\camera line')
CARDS = ['{\\3d\\an5\\pos(250,150,300)\\fry40}far', '{\\3d\\an5\\pos(480,270)\\frx30}middle', '{\\3d\\an5\\pos(720,400,-200)\\fry-30}near']
for name, a, b in (('\\ortho1 is \\lens(4)', '{\\camera\\lens(4)}', '{\\camera\\ortho1}'), ('\\ortho1 counts whatever \\lens names', '{\\camera\\lens(4)}', '{\\camera\\ortho1\\lens(1)}'),
                   ('... also when \\lens stands first', '{\\camera\\lens(4)}', '{\\camera\\lens(2)\\ortho1}'), ('\\ortho0 leaves the lens', '{\\camera\\lens(1)}', '{\\camera\\lens(1)\\ortho0}'),
                   ('\\ortho1 keeps k1 and k2', '{\\camera\\lens(4,-0.2,0.05)}', '{\\camera\\ortho1\\lens(0,-0.2,0.05)}'),
                   ('\\ortho1 with a place and an angle of view', '{\\camera\\cpos(300,100,-900)\\ctarget(480,270,100)\\fov60\\lens(4)}', '{\\camera\\cpos(300,100,-900)\\ctarget(480,270,100)\\fov60\\ortho1}'),
                   ('the tag in full, \\~vmoe~ortho(1)', '{\\camera\\lens(4)}', '{\\camera\\~vmoe~ortho(1)}')):
    cmp(name, [a] + CARDS, [b] + CARDS, times=(1.0,), few=0)
cmp('\\ortho1 on the camera does something', ['{\\camera}'] + CARDS, ['{\\camera\\ortho1}'] + CARDS, times=(1.0,), differs=True)
JT = (0.05, 0.4, 0.93, 1.7, 2.55, 3.3)
J = '\\jitter(30,30,18,18,80,7)'
cmp('\\jitter on the camera does something', ['{\\camera}', '{\\3d\\an5\\pos(480,270)}' + T], ['{\\camera%s}' % J, '{\\3d\\an5\\pos(480,270)}' + T], times=JT, differs=True)
cmp('a card at z 0 moves as a flat line with that \\jitter', ['{\\an5\\pos(480,270)%s}%s' % (J, T)], ['{\\camera%s}' % J, '{\\3d\\an5\\pos(480,270)}' + T], times=JT, few=60)
cmp('... and as the card shaken itself under a still camera', ['{\\camera}', '{\\3d\\an5\\pos(480,270)%s}%s' % (J, T)], ['{\\camera%s}' % J, '{\\3d\\an5\\pos(480,270)}' + T], times=JT, few=60)
cmp('a deep card too', ['{\\camera}', '{\\3d\\an5\\pos(300,200,400)%s}%s' % (J, T)], ['{\\camera%s}' % J, '{\\3d\\an5\\pos(300,200,400)}' + T], times=JT, few=60)
# the offset itself, worked out here as the filter does (the C library's rand), and the camera written where it has gone
def offset(tt, left, right, up, down, period, seed):
    state = ((seed + int(round(tt * 1e7)) // (period * 10000)) * 100) & 0xffffffff; out = []
    for amp, low in ((left + right, left), (up + down, up)):
        state = (state * 214013 + 2531011) & 0xffffffff; out.append((((state >> 16) & 0x7fff) % (amp * 8) - low * 8) / 8)
    return out
def carried(tt):
    dx, dy = offset(tt, 30, 30, 18, 18, 80, 7)
    return ['{\\camera\\cpos(%.4f,%.4f,%.4f)\\ctarget(%.4f,%.4f,0)}' % (480 - dx, 270 - dy, -DIST, 480 - dx, 270 - dy)] + CARDS
cmp('turned cards at three depths: as under a camera carried the other way', carried, ['{\\camera%s}' % J] + CARDS, times=(0.05, 0.43, 0.93, 1.7, 2.55, 3.3), few=60)
def rolled(tt):
    dx, dy = offset(tt, 30, 30, 18, 18, 80, 7); c, sn = math.cos(math.radians(30)), math.sin(math.radians(30))
    # the picture goes by (dx, dy): the camera along its own right and down, which \croll has turned
    rx, ry = dx * c - dy * sn, dx * sn + dy * c
    return ['{\\camera\\croll30\\cpos(%.4f,%.4f,%.4f)\\ctarget(%.4f,%.4f,0)}' % (480 - rx, 270 - ry, -DIST, 480 - rx, 270 - ry)] + CARDS
cmp('a rolled camera is carried across its own view', rolled, ['{\\camera\\croll30%s}' % J] + CARDS, times=(0.05, 0.43, 0.93, 1.7, 2.55, 3.3), few=60)
cmp('a near card too', ['{\\camera}', '{\\3d\\an5\\pos(600,300,-300)%s}%s' % (J, T)], ['{\\camera%s}' % J, '{\\3d\\an5\\pos(600,300,-300)}' + T], times=JT, few=60)
cmp('without a seed and a period', ['{\\an5\\pos(480,270)\\jitter(20,10,5,25)}' + T], ['{\\camera\\jitter(20,10,5,25)}', '{\\3d\\an5\\pos(480,270)}' + T], times=JT, few=60)
cmp('a camera with a place of its own: the card under it, shaken', ['{\\camera\\cpos(480,270,-900)\\ctarget(480,270,0)\\fov70}', '{\\3d\\an5\\pos(300,200,200)%s}%s' % (J, T)],
    ['{\\camera\\cpos(480,270,-900)\\ctarget(480,270,0)\\fov70%s}' % J, '{\\3d\\an5\\pos(300,200,200)}' + T], times=JT, few=60)
cmp('a shake that dies away in a \\t is over at its end', ['{\\camera}', '{\\3d\\an5\\pos(480,270)}' + T], ['{\\camera%s\\t(0,1000,\\jitter(0,0,0,0,80))}' % J, '{\\3d\\an5\\pos(480,270)}' + T], times=(1.0, 1.5, 3.0), few=0)
cmp('... and shakes before it', ['{\\camera}', '{\\3d\\an5\\pos(480,270)}' + T], ['{\\camera%s\\t(0,1000,\\jitter(0,0,0,0,80))}' % J, '{\\3d\\an5\\pos(480,270)}' + T], times=(0.05, 0.2, 0.4), differs=True)
cmp('the tag in full', ['{\\camera%s}' % J, '{\\3d\\an5\\pos(480,270)}' + T], ['{\\camera\\~vmoe~jitter(30,30,18,18,80,7)}', '{\\3d\\an5\\pos(480,270)}' + T], times=JT, few=0)
cmp('a camera of another name shakes other cards', ['{\\camera}', '{\\3d\\an5\\pos(480,270)}' + T], ['{\\camera}', '{\\camera(b)%s}' % J, '{\\3d\\an5\\pos(480,270)}' + T], times=JT, few=0)
cmp('the other old tags still do nothing on the line', ['{\\camera}'] + CARDS, ['{\\camera\\frz30\\fscx200\\bord9\\distort(1.2,0.1,0.9,1.1,0.1,1.2)\\rnd4\\fsp20\\move(0,0,400,400)\\fad(900,900)\\blur6}'] + CARDS, times=(1.0, 2.0), few=0)
L = ['{\\camera%s\\shutter(180)}' % J, '{\\3d\\an5\\pos(300,200,300)\\fry30}far', '{\\3d\\an5\\pos(600,330,-100)}near']
A = draw(L, [0.3, 1.0, 2.0, 3.7]); Bq = np.stack([draw(L, [tt])[0] for tt in (3.7, 2.0, 1.0, 0.3)])[::-1]; n = int((A != Bq).any(-1).sum()); bad += n != 0
print('%-4s %-86s differ %6d' % ('ok' if n == 0 else 'BAD', 'a shaken camera with a shutter: the same frame whatever was drawn before it', n), flush=True)

# ====================================================================================================================
print('--- 4. a curve that gives the place')
def same(name, n, few=0):
    global bad
    ok = n <= few; bad += not ok; print('%-4s %-86s differ %6d' % ('ok' if ok else 'BAD', name, n), flush=True)
def placed(f, t1=500, t2=3000, tags=''):
    """the line at the place f(p) gives, written as \\pos"""
    def lines(tt):
        p = min(max((tt * 1000 - t1) / (t2 - t1), 0), 1); x, y = f(p)
        return ['%s{\\pos(%.3f,%.3f)%s}%s' % (P0, x, y, tags, T)]
    return lines
for name, tag in MOVES:
    cmp('%s: a curve that leaves the place alone' % name, ['{\\an5%s}%s' % (tag, T)], ['{\\an5%s\\~vmoe~curve(x = x; y = y)}%s' % (tag, T)])
cmp('y alone: over a hill, across evenly', placed(lambda p: (lerp(160, 800, p), lerp(140, 400, p) - 120 * math.sin(p * math.pi))), ['%s{%s\\~vmoe~curve(y = y - 120 * sin(p * 180))}%s' % (P0, MV, T)], few=120)
cmp('x alone, by the ends of the move', placed(lambda p: (lerp(160, 800, p * p), lerp(140, 400, p))), ['%s{%s\\~vmoe~curve(x = mix(x1, x2, p^2))}%s' % (P0, MV, T)], few=120)
cmp('both by the ends is the move', ['%s{%s}%s' % (P0, MV, T)], ['%s{%s\\~vmoe~curve(x = x1 + (x2 - x1) * p; y = y1 + (y2 - y1) * p)}%s' % (P0, MV, T)], few=120)
cmp('a move from a place to the same place: round an ellipse', placed(lambda p: (480 + 200 * math.cos(p * 2 * math.pi), 270 + 80 * math.sin(p * 2 * math.pi)), 0, 4000),
    ['%s{\\move(480,270,480,270)\\~vmoe~curve(x = x + 200 * cos(p * 360); y = y + 80 * sin(p * 360))}%s' % (P0, T)], few=120)
cmp('a name of the formula\'s own for a slower time', placed(lambda p: (lerp(160, 800, 1 - (1 - p) ** 2), 400 - 260 * abs(math.cos((1 - (1 - p) ** 2) * 2.5 * math.pi)) * (1 - p) ** 2)),
    ['%s{%s\\~vmoe~curve(e = 1 - (1 - p)^2; x = mix(x1, x2, e); y = y2 - (y2 - y1) * abs(cos(e * 450)) * (1 - e))}%s' % (P0, MV, T)], few=120)
cmp('before t1 and after t2 the line is where the formula has it', placed(lambda p: (lerp(160, 800, p) + 100, lerp(140, 400, p) - 60), 1000, 3000),
    ['%s{\\move(160,140,800,400,1000,3000)\\~vmoe~curve(x = x + 100; y = y - 60)}%s' % (P0, T)], times=(0.3, 1.0, 2.0, 3.0, 3.7), few=120)
M3 = '\\moves3(100,420,480,-60,860,420)'
cmp('\\moves3 is \\move with a pull towards its middle point', ['%s{%s}%s' % (P0, M3, T)],
    ['%s{\\move(100,420,860,420)\\~vmoe~curve(k = 2 * p * (1 - p); x = x + k * (480 - (x1 + x2) / 2); y = y + k * (-60 - (y1 + y2) / 2))}%s' % (P0, T)], few=150)
cmp('... and \\move with bezier() of three', ['%s{%s}%s' % (P0, M3, T)], ['%s{\\move(100,420,860,420)\\~vmoe~curve(x = bezier(p, x1, 480, x2); y = bezier(p, y1, -60, y2))}%s' % (P0, T)], few=150)
cmp('... and \\move with a curve of the script\'s own', ['%s{%s}%s' % (P0, M3, T)], ['%s{\\move(100,420,860,420)\\~my~pull(480,-60)}%s' % (P0, T)], few=150)
cmp('\\moves4 is \\move with bezier() of four', ['%s{\\moves4(120,420,300,60,660,480,840,120)}%s' % (P0, T)],
    ['%s{\\move(120,420,840,120)\\~vmoe~curve(x = bezier(p, 120, 300, 660, 840); y = bezier(p, 420, 60, 480, 120))}%s' % (P0, T)], few=150)
cmp('\\mover is \\move with sines', ['%s{\\mover(300,270,600,270,0,300,40,120)}%s' % (P0, T)],
    ['%s{\\move(300,270,600,270)\\~vmoe~curve(a = 300 * p; r = mix(40, 120, p); x = x + r * cos(a); y = y - r * sin(a))}%s' % (P0, T)])
cmp('a curve with a name and a value', ['%s{%s\\~vmoe~curve(y = y - 150 * sin(p * 180))}%s' % (P0, MV, T)], ['%s{%s\\~my~hill(150)}%s' % (P0, MV, T)])
cmp('on the spline of \\moves3: x and y start on it', ['%s{%s}%s' % (P0, M3, T)], ['%s{%s\\~vmoe~curve(y = y + 0 * sin(p * 1800))}%s' % (P0, M3, T)])
cmp('... and a wave does something there', ['%s{%s}%s' % (P0, M3, T)], ['%s{%s\\~vmoe~curve(y = y + 40 * sin(p * 1800))}%s' % (P0, M3, T)], differs=500, times=(0.2, 0.6, 1.0))
cmp('behind \\org the place is the origin\'s', ['{\\an5\\pos(480,270)\\frz30\\org(100,150,100,550,300,3300)}' + T], ['{\\an5\\pos(480,270)\\frz30\\org(100,100,800,500,300,3300)\\~vmoe~curve(x = x1; y = y + 50)}' + T])
cmp('behind \\movevc the place is the clip\'s', ['{\\an5\\pos(480,270)\\fs160%s\\movevc(200,0,-200,0,300,3300)}Clipped' % CL], ['{\\an5\\pos(480,270)\\fs160%s\\movevc(-200,0,200,0,300,3300)\\~vmoe~curve(x = 0 - x)}Clipped' % CL])
cmp('in a \\t nothing has a place: without out it goes evenly', ['{\\an5\\pos(480,270)\\t(\\frz90)}' + T], ['{\\an5\\pos(480,270)\\t(\\frz90\\~vmoe~curve(x = 5))}' + T])
cmp('... and with out, out counts', ['{\\an5\\pos(480,270)\\t(\\frz90\\~vmoe~curve(p^2))}' + T], ['{\\an5\\pos(480,270)\\t(\\frz90\\~vmoe~curve(x = 5; out = p^2))}' + T])
cmp('behind a fade nothing has a place', ['{\\an5\\pos(480,270)\\fad(700,900)}' + T], ['{\\an5\\pos(480,270)\\fad(700,900)\\~vmoe~curve(y = 3)}' + T], times=FT, tol=3)
cmp('a place and out: the place counts', ['%s{%s\\~vmoe~curve(y = y - 120 * sin(p * 180))}%s' % (P0, MV, T)], ['%s{%s\\~vmoe~curve(out = p^3; y = y - 120 * sin(p * 180))}%s' % (P0, MV, T)])
cmp('z on a flat line does nothing', ['%s{%s}%s' % (P0, MV, T)], ['%s{%s\\~vmoe~curve(z = 500)}%s' % (P0, MV, T)])
cmp('a curve tag cannot call a value x1: the move goes evenly', ['%s{%s}%s' % (P0, MV, T)], ['%s{%s\\~vmoe~curve(x1 = 5; x = x1)}%s' % (P0, MV, T)])
# cards
def card(f, tags='', t1=0, t2=4000):
    def lines(tt):
        p = min(max((tt * 1000 - t1) / (t2 - t1), 0), 1); x, y, z = f(p)
        return ['{\\3d\\an5\\pos(%.3f,%.3f,%.3f)%s}%s' % (x, y, z, tags, T)]
    return lines
cmp('a card: z takes it deeper', card(lambda p: (lerp(300, 600, p), lerp(200, 300, p), 400 * p)), ['{\\3d\\an5\\move(300,200,600,300)\\~vmoe~curve(z = 400 * p)}' + T], few=120)
cmp('a card: z starts as the depth it has', card(lambda p: (lerp(300, 600, p), lerp(200, 300, p), 100 + 300 * math.sin(p * math.pi))), ['{\\3d\\an5\\move(300,200,600,300)\\z100\\~vmoe~curve(z = z + 300 * sin(p * 180))}' + T]) if False else None
cmp('a card: z starts as the depth it has', card(lambda p: (lerp(300, 600, p), lerp(200, 300, p), 100 + 300 * math.sin(p * math.pi))), ['{\\3d\\an5\\z100\\move(300,200,600,300)\\~vmoe~curve(z = z + 300 * sin(p * 180))}' + T], few=120)
cmp('a card: round a circle that lies flat', card(lambda p: (480 + 260 * math.cos(p * 2 * math.pi), 270, 260 * math.sin(p * 2 * math.pi))),
    ['{\\3d\\an5\\move(480,270,480,270)\\~vmoe~curve(x = x + 260 * cos(p * 360); z = 260 * sin(p * 360))}' + T], times=(0.4, 1.1, 2.3, 3.0, 3.6), few=150)
cmp('a card: turned, and deeper by the curve', card(lambda p: (lerp(300, 600, p), 270, 500 * p), '\\fry40\\frx20\\bord4'), ['{\\3d\\an5\\move(300,270,600,270)\\~vmoe~curve(z = 500 * p)\\fry40\\frx20\\bord4}' + T], few=150)
cmp('a card: \\3dsbas1 follows the curve\'s depth', ['{\\an5\\pos(%.3f,%.3f)\\fscx50\\fscy50\\bord4\\shad3}%s' % (480 + (300 - 480) / 2, 270 + (180 - 270) / 2, T)],
    ['{\\3d\\3dsbas1\\an5\\move(300,180,300,180)\\~vmoe~curve(z = %.3f)\\bord8\\shad6}%s' % (DIST, T)], times=(1.0,), few=150)
cmp('a card: two words, each with a depth of its own, both go deeper', lambda tt: ['{\\3d\\an5\\pos(480,270,%.3f)}one {\\z%.3f}two' % (300 * tt / 4, 200 + 300 * tt / 4)],
    ['{\\3d\\an5\\move(480,270,480,270)\\~vmoe~curve(z = z + 300 * p)}one {\\z200}two'], few=150)
RED, BLUE = '\\1c&H2020F0&\\bord0', '\\1c&HF04020&\\bord0'
cmp('the order of two cards goes by the curve\'s depth', lambda tt: ['{\\3d\\an5\\pos(480,270,300)%s\\fs120}MMMM' % RED, '{\\3d\\an5\\pos(500,280,%.3f)%s\\fs120}MMMM' % (600 * tt / 4, BLUE)],
    ['{\\3d\\an5\\pos(480,270,300)%s\\fs120}MMMM' % RED, '{\\3d\\an5\\move(500,280,500,280)\\~vmoe~curve(z = 600 * p)%s\\fs120}MMMM' % BLUE], times=(0.5, 1.5, 2.5, 3.5), few=150)
cmp('... and by its place under a lens that bends', lambda tt: ['{\\camera\\lens(1)\\fov100}', '{\\3d\\an5\\pos(480,270,0)%s\\fs120}MMMM' % RED, '{\\3d\\an5\\pos(%.3f,280,0)%s\\fs120}MMMM' % (lerp(100, 900, (tt / 4) ** 3), BLUE)],
    ['{\\camera\\lens(1)\\fov100}', '{\\3d\\an5\\pos(480,270,0)%s\\fs120}MMMM' % RED, '{\\3d\\an5\\move(100,280,900,280)\\~vmoe~curve(p^3)%s\\fs120}MMMM' % BLUE], times=(0.5, 1.5, 2.5, 3.2, 3.8), few=150)
# whatever moves a card, where it is now says which one is in front
SIDE = '{\\camera\\cpos(-900,270,-700)\\ctarget(480,270,0)}'; PASS = lambda p: (lerp(200, 760, p), 270)
for name, way, at in (('\\move', '\\move(200,270,760,270)', PASS), ('\\moves3', '\\moves3(200,270,480,270,760,270)', PASS),
                      ('\\moves4', '\\moves4(200,270,386.6667,270,573.3333,270,760,270)', PASS), ('\\mover, straight', '\\mover(200,270,760,270,0,0,0,0)', PASS),
                      ('\\mover, round', '\\mover(480,270,480,270,0,360,280,60)', lambda p: (480 + lerp(280, 60, p) * math.cos(p * 2 * math.pi), 270 - lerp(280, 60, p) * math.sin(p * 2 * math.pi)))):
    for tag, how in (('', lambda p: p), ('\\~vmoe~curve(p^2)', lambda p: p * p)):
        cmp('%s%s takes a card past another, seen from the side' % (name, ' with a curve' if tag else ''),
            lambda tt: [SIDE, '{\\3d\\an5\\pos(480,270)%s\\fs120}MMMM' % RED, '{\\3d\\an5\\pos(%.3f,%.3f)%s\\fs120}MMMM' % (at(how(tt / 4)) + (BLUE,))],
            [SIDE, '{\\3d\\an5\\pos(480,270)%s\\fs120}MMMM' % RED, '{\\3d\\an5%s%s%s\\fs120}MMMM' % (way, tag, BLUE)], times=(0.4, 1.2, 2.4, 3.2, 3.8), few=150)
# a place is cut to eighths of a pixel once, and what stands still does not twitch: 13.9999999 eighths are 14
MS = range(1, 4000, 40)
def frames(line): return draw([line], [(ms + 0.5) / 1000 for ms in MS])
BOX = '\\an7\\bord0\\shad0%s\\p1}m 0 0 l 100 0 100 100 0 100'
A = frames('{' + BOX % '\\move(100,173,700,173)')
same('\\move straight across: its height never changes', sum((a[150:350, int(100 + 600 * ms / 4000) + 50] == 240).all(-1).sum() != 100 for a, ms in zip(A, MS)))
A = frames('{' + BOX % '\\moves4(100,173,300,173,500,173,700,173)')
same('\\moves4 straight across: the same', sum((a[150:350, int(100 + 600 * ms / 4000) + 50] == 240).all(-1).sum() != 100 for a, ms in zip(A, MS)))
A = frames('{\\an5\\pos(480,270)\\frz170\\org(400,301)}' + T)
same('a line turned about a fixed \\org stands still', sum((a != A[0]).any() for a in A))
A = draw(['{\\an5\\mover(480,270,480,270,0,360,120,120,1000,3000)}' + T], [0.5, 3.5])
same('\\mover once round ends where it began', int((A[0] != A[1]).any(-1).sum()))
def eighth(v): return math.floor(v * 8 + 1e-6) / 8 + 0.04  # (the 0.04 is cut off by \\pos)
def bezier(f, *v): return v[0] if len(v) == 1 else (1 - f) * bezier(f, *v[:-1]) + f * bezier(f, *v[1:])
def circle(f): a = math.radians(lerp(20, 740, f)); r = lerp(200, 40, f); return lerp(300, 600, f) + r * math.cos(a), 270 - r * math.sin(a)
for name, tag, at in (('\\move', '\\move(160,140,800,411)', lambda f: (lerp(160, 800, f), lerp(140, 411, f))), ('\\mover', '\\mover(300,270,600,270,20,740,200,40)', circle),
                      ('\\moves3', '\\moves3(120,420,480,60,840,420)', lambda f: (bezier(f, 120, 480, 840), bezier(f, 420, 60, 420))),
                      ('\\moves4', '\\moves4(120,420,300,60,660,480,840,120)', lambda f: (bezier(f, 120, 300, 660, 840), bezier(f, 420, 60, 480, 120)))):
    A = frames('{%s%s' % (tag, BOX % ''))
    same('%s: every frame is where the sums have it' % name, sum((a != draw(['{' + BOX % ('\\pos(%.3f,%.3f)' % tuple(eighth(v) for v in at(ms / 4000)))], [1])[0]).any() for a, ms in zip(A, MS)))
# a sim follows the place
L1 = ['{\\an5\\move(200,200,760,340)\\~my~drift()}drift']; L2 = ['{\\an5\\move(200,200,760,340)\\~vmoe~curve(x = x; y = y)\\~my~drift()}drift']
TS = [k / 10 for k in range(1, 30, 2)]
same('a sim on a move whose curve leaves the place alone', int((np.abs(draw(L1, TS) - draw(L2, TS)).max(-1) > 24).sum()), 300)
L = ['{\\an5\\move(200,300,760,300)\\~vmoe~curve(y = y - 150 * sin(p * 180))\\~my~drift()}drift']
A = draw(L, TS)
same('a sim on a move over a hill: drawn again, the same frames', int((A != draw(L, TS)).any(-1).sum()))
hill = draw(['{\\an5\\move(200,300,760,300)\\~vmoe~curve(y = y - 150 * sin(p * 180))}drift'], [1.9])[0]; ys = np.nonzero((hill != BG[..., :3]).any(-1))[0]
dye = np.nonzero((np.abs(A[9] - BG[..., :3]).max(-1) > 12))[0]
ok = len(ys) and len(dye) and dye.min() < ys.max() and abs(np.median(ys) - 170) < 40; bad += not ok
print('%-4s %-86s letters at y %d..%d, dye from y %d' % ('ok' if ok else 'BAD', 'the dye is where the hill has the letters', ys.min() if len(ys) else -1, ys.max() if len(ys) else -1, dye.min() if len(dye) else -1), flush=True)
L = ['{\\camera\\cpos(480,270,%.3f)\\t(\\cpos(600,200,%.3f))}' % (-1.5 * DIST, -DIST), '{\\3d\\3dsbas1\\an5\\move(300,200,600,300)\\~vmoe~curve(x = spline(p, x1, 700, 200, x2); z = 300 * sin(p * 360))\\bord6\\shad5\\t(\\fry50)}' + T]
A = draw(L, [0.3, 1.0, 2.0, 3.7]); Bq = np.stack([draw(L, [tt])[0] for tt in (3.7, 2.0, 1.0, 0.3)])[::-1]
same('a frame is the same whatever was drawn before it', int((A != Bq).any(-1).sum()))

# ====================================================================================================================
print('--- 5. ready-made curves')
def R_ease(p, k=2): return 0.5 * (2 * p) ** k if p < 0.5 else 1 - 0.5 * (2 - 2 * p) ** k
def R_back(p, s=1.70158): u = p - 1; return 1 + (s + 1) * u ** 3 + s * u * u
def R_spring(p, n=2, d=5): return 1 - math.exp(-d * p) * math.cos(2 * math.pi * n * p) * (1 - p)
def R_bounce(p, n=3):
    u = p * (3 - 2 ** (1 - n))
    if u < 1: return u * u
    j = min(max(math.floor(2 - math.log2(3 - u) + 1e-9), 1), max(n, 1)); c = 3 - 1.5 * 2 ** (1 - j)
    return 1 - 4 ** -j + (u - c) ** 2
def R_cubic(p, x1, y1, x2, y2):
    lo, hi = 0.0, 1.0
    for _ in range(60):
        m = (lo + hi) / 2
        if 3 * (1 - m) ** 2 * m * x1 + 3 * (1 - m) * m * m * x2 + m ** 3 < p: lo = m
        else: hi = m
    m = (lo + hi) / 2
    return 3 * (1 - m) ** 2 * m * y1 + 3 * (1 - m) * m * m * y2 + m ** 3
def R_spline(p, v):
    n = len(v) - 1; u = p * n; k = min(max(math.floor(u), 0), n - 1); t = u - k
    p0, p1, p2, p3 = v[max(k - 1, 0)], v[k], v[k + 1], v[min(k + 2, n)]
    return 0.5 * (2 * p1 + (p2 - p0) * t + (2 * p0 - 5 * p1 + 4 * p2 - p3) * t * t + (3 * (p1 - p2) + p3 - p0) * t ** 3)
READY = (('ease(p)', R_ease), ('ease(p, 3)', lambda p: R_ease(p, 3)), ('ease(p, 1)', lambda p: p), ('easein(p)', lambda p: p * p), ('easein(p, 2.5)', lambda p: p ** 2.5),
         ('easeout(p)', lambda p: 1 - (1 - p) ** 2), ('easeout(p, 4)', lambda p: 1 - (1 - p) ** 4), ('back(p)', R_back), ('back(p, 3)', lambda p: R_back(p, 3)), ('back(p, 0)', lambda p: 1 + (p - 1) ** 3),
         ('spring(p)', R_spring), ('spring(p, 3)', lambda p: R_spring(p, 3)), ('spring(p, 3, 9)', lambda p: R_spring(p, 3, 9)), ('1 - spring(1 - p)', lambda p: 1 - R_spring(1 - p)),
         ('bounce(p)', R_bounce), ('bounce(p, 1)', lambda p: R_bounce(p, 1)), ('bounce(p, 5)', lambda p: R_bounce(p, 5)), ('bounce(p, 0)', lambda p: p * p), ('bounce(p, 2.9)', lambda p: R_bounce(p, 2)),
         ('steps(p, 4)', lambda p: math.floor(p * 4 + 1e-9) / 4), ('steps(p, 1)', lambda p: 1.0 if p >= 1 else 0.0), ('steps(p, 0)', lambda p: 1.0 if p >= 1 else 0.0),
         ('cubicbezier(p, 0.4, 0, 0.2, 1)', lambda p: R_cubic(p, 0.4, 0, 0.2, 1)), ('cubicbezier(p, 0.25, 0.1, 0.25, 1)', lambda p: R_cubic(p, 0.25, 0.1, 0.25, 1)),
         ('cubicbezier(p, 0, 0, 1, 1)', lambda p: R_cubic(p, 0, 0, 1, 1)), ('cubicbezier(p, 0.3, -0.6, 0.7, 1.6)', lambda p: R_cubic(p, 0.3, -0.6, 0.7, 1.6)),
         ('cubicbezier(p, 1, 0, 0, 1)', lambda p: R_cubic(p, 1, 0, 0, 1)), ('cubicbezier(p, 0, 1, 1, 0)', lambda p: R_cubic(p, 0, 1, 1, 0)), ('cubicbezier(p, 5, 0, -3, 1)', lambda p: R_cubic(p, 1, 0, 0, 1)),
         ('bezier(p, 0, 1)', lambda p: p), ('bezier(p, 0, 2, -1, 1)', lambda p: 3 * (1 - p) ** 2 * p * 2 - 3 * (1 - p) * p * p + p ** 3),
         ('bezier(p, 0, 1, 0, 1, 0, 1, 0, 1)', lambda p: sum(math.comb(7, k) * (1 - p) ** (7 - k) * p ** k * (k % 2) for k in range(8))),
         ('spline(p, 0, 1)', lambda p: R_spline(p, [0, 1])), ('spline(p, 0, 0.8, 0.3, 1)', lambda p: R_spline(p, [0, 0.8, 0.3, 1])), ('spline(p, 0, 1, 0, 1, 0, 1, 0, 1)', lambda p: R_spline(p, [0, 1, 0, 1, 0, 1, 0, 1])),
         ('spline(2 * p - 0.5, 0.2, 0.6, 0.4)', lambda p: R_spline(2 * p - 0.5, [0.2, 0.6, 0.4])), ('ease(2 * p - 0.5)', lambda p: R_ease(min(max(2 * p - 0.5, 0), 1))))
RT = (0.2, 0.62, 0.9, 1.26, 1.75, 2.21, 2.6, 2.93, 3.4)
for text, f in READY:
    # (with the handles (1,0) and (0,1) the curve stands upright at p = 0.5, and a single-precision number cannot say where on it)
    cmp('%s is where the same sum puts it' % text, moved(f, 500, 3000), ['%s{%s\\~vmoe~curve(%s)}%s' % (P0, MV, text, T)], times=[q for q in RT if q != 1.75 or text not in ('cubicbezier(p, 1, 0, 0, 1)', 'cubicbezier(p, 5, 0, -3, 1)')], few=120)
cmp('cubicbezier(p, 0, 0, 1, 1) is the even way', ['%s{%s}%s' % (P0, MV, T)], ['%s{%s\\~vmoe~curve(cubicbezier(p, 0, 0, 1, 1))}%s' % (P0, MV, T)], times=RT, few=150)
cmp('a ready-made curve in a \\t', ['{\\an5\\pos(480,270)\\t(\\frz90\\fscx180\\~vmoe~curve(p < 0.5 ? 2 * p^2 : 1 - 2 * (1 - p)^2))}' + T], ['{\\an5\\pos(480,270)\\t(\\frz90\\fscx180\\~vmoe~curve(ease(p)))}' + T])
cmp('... behind a fade', ['{\\an5\\pos(480,270)\\fad(900,900)\\~vmoe~curve(p^2)}' + T], ['{\\an5\\pos(480,270)\\fad(900,900)\\~vmoe~curve(easein(p))}' + T], times=FT, tol=3)
cmp('... in a fill of the script\'s own', ['{\\an5\\pos(480,270)\\fs120\\~my~fb()}Filled'], ['{\\an5\\pos(480,270)\\fs120\\~my~fa()}Filled'], times=(1.0,), tol=3)
cmp('... through places: spline() is where the same sum puts it', placed(lambda p: (R_spline(p, [100, 300, 560, 860]), R_spline(p, [420, 160, 400, 200])), 0, 4000),
    ['%s{\\move(100,420,860,200)\\~vmoe~curve(x = spline(p, 100, 300, 560, 860); y = spline(p, 420, 160, 400, 200))}%s' % (P0, T)], times=(0.0, 0.4, 1.332, 2.0, 2.668, 3.3, 3.99), few=120)
cmp('... a way and a time: over the hill, slow at both ends', placed(lambda p: (lerp(160, 800, R_ease(p, 3)), 140 - 120 * math.sin(R_ease(p, 3) * math.pi))),
    ['%s{\\move(160,140,800,140,500,3000)\\~vmoe~curve(e = ease(p, 3); x = mix(x1, x2, e); y = y1 - 120 * sin(e * 180))}%s' % (P0, T)], few=120)
cmp('a ready-made curve of a colour', ['{\\an5\\pos(480,270)\\1c&H0000FF&\\t(\\1c&HFF0000&\\~vmoe~curve(1 - (1 - p)^2))}' + T], ['{\\an5\\pos(480,270)\\1c&H0000FF&\\t(\\1c&HFF0000&\\~vmoe~curve(easeout(p)))}' + T], tol=3)
for text in ('ease = 3; out = p', 'ease()', 'steps(p)', 'cubicbezier(p, 0.4, 0, 0.2)', 'bezier(p, 1)', 'spline(p, 0, 1, 2, 3, 4, 5, 6, 7, 8)', 'back(p, 1, 2)'):
    cmp('a mistake, %s: the move goes evenly' % text, ['%s{%s}%s' % (P0, MV, T)], ['%s{%s\\~vmoe~curve(%s)}%s' % (P0, MV, text, T)], times=(0.9, 1.75, 2.6))
print('failed', bad)
sys.exit(bad != 0)
