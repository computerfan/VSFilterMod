r"""t_particles.py: tags whose own program moves particles (docs/made-tags.md). The samples sand and splash with the names of r5.3.1-vmod, points
and vmoe_points, against the same scripts with those of today, particles and vmoe_particles; and a tag that has both, which is a mistake. Then programs
that need only the time (stateless): the sample sparks, and small ones that are put together here. And programs that stop partway: what came before is
drawn in any order."""
import base64, os, re
import numpy as np
from csri import Dll

dll = Dll(); bad = 0; SIZE = (480, 270); BACK = (90, 60, 40)
SAMPLES = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', 'docs', 'samples')
def say(ok, what):
    global bad
    bad += not ok; print(('ok  ' if ok else 'BAD ') + what)
def leb(v):
    out = b''
    while True:
        out += bytes([v & 127 | (128 if v > 127 else 0)]); v >>= 7
        if not v: return out
def unleb(b, i):
    v = s = 0
    while True:
        v |= (b[i] & 127) << s; s += 7; i += 1
        if b[i - 1] < 128: return v, i
def renamed(code, old, new):
    """the module with another name for one of its functions: the list of names (section 7) gets another length, the rest stays"""
    out, i, found = code[:8], 8, 0
    while i < len(code):
        n, start = unleb(code, i + 1); body = code[start:start + n]
        if code[i] == 7:
            a, b = (leb(len(x)) + x for x in (old, new)); found += body.count(a); body = body.replace(a, b)
        out += code[i:i + 1] + leb(len(body)) + body; i = start + n
    assert found == 1, found
    return out
def older(text):
    lines = re.findall(r'(?m)^(vmoe code [^:]+: )(\S+)', text); code = base64.b64decode(''.join(b for a, b in lines))
    text = re.sub(r'(?m)^vmoe code .*\r?\n', '', text)
    text, n = re.subn(r'\bparticles (?=\w+ 1)', 'points ', text); assert n == 1, n
    return text.replace('[V4+ Styles]', lines[0][0] + base64.b64encode(renamed(code, b'vmoe_particles', b'vmoe_points')).decode() + '\r\n\r\n[V4+ Styles]', 1)
def draw(text, times, size=SIZE):
    s = dll.open(text.encode('utf-8-sig'), w=size[0], h=size[1]); r = [s.draw(t, BACK)[..., :3].astype(int) for t in times]; s.close(); return r

for name in ('sand', 'splash'):
    with open(os.path.join(SAMPLES, name + '.ass'), encoding='utf-8-sig', newline='') as f: text = f.read()
    times = (1.2, 2, 2.7); new, old = draw(text, times), draw(older(text), times)
    tag = re.search(r'(?m)^vmoe tag ([^:]+):.*\bparticles ', text)[1] # (sand has a second tag, for the letters)
    off = draw(re.sub(r'(?m)^vmoe (code|tag|formula) %s[: ].*\r?\n' % tag, '', text), times)
    seen = [int((a != b).any(-1).sum()) for a, b in zip(new, off)]; other = [int((a != b).any(-1).sum()) for a, b in zip(new, old)]
    say(max(seen) > 300 and not any(other), '%s, points and particles: %s pixels differ, and %s from the picture without the tag' % (name, other, seen))
    both = re.sub(r'\b(particles \w+ 1(/2)? every \d+)', r'\1; points more 1 every 33', text)
    assert both != text
    other = [int((a != b).any(-1).sum()) for a, b in zip(draw(both, times), off)]
    say(not any(other), '%s, a tag with particles twice is off: %s pixels differ from the picture without it' % (name, other))

# ---- stateless
with open(os.path.join(SAMPLES, 'sparks.ass'), encoding='utf-8-sig', newline='') as f: text = f.read()
off = re.sub(r'(?m)^vmoe (code|tag|formula) .*\r?\n', '', text); times = [2 + k / 24 for k in range(12)] + [9.25, 11.4]
none, played = draw(off, times), draw(text, times); back = draw(text, times[::-1])[::-1]; alone = [draw(text, [t])[0] for t in times[-4:]]
say(min(int((a != b).any(-1).sum()) for a, b in zip(played, none)) > 1000, 'sparks: they are there in every frame')
say(all((a == b).all() for a, b in zip(played, back)) and all((a == b).all() for a, b in zip(played[-4:], alone)), 'sparks: a frame is the same, played, backwards and alone')
say(all((a != b).any() for a, b in zip(played, played[1:])), 'sparks: each frame is another one')
for wrong in ('particles spark 1 stateless every 33', 'particles spark 1 every 33 stateless', 'particles spark 1 stateless 2', 'particles spark 1', 'sim spark 1 stateless', 'pass spark 1 stateless'):
    other = text.replace('particles spark 1 stateless', wrong); assert other != text
    say(all((a == b).all() for a, b in zip(draw(other, times[:2]), none)), '"%s" is a mistake: the tag is off' % wrong)

def module(step):
    """vmoe_cells gives a place, vmoe_step does what it is given and returns 1, vmoe_particles gives the place 16. Memory: 32 pages"""
    part = lambda n, b: bytes([n]) + leb(len(b)) + b
    many = lambda *q: leb(len(q)) + b''.join(q)
    text = lambda s: leb(len(s)) + s
    code = lambda b: leb(len(b) + 2) + b'\0' + b + b'\x0b'
    return (b'\0asm\1\0\0\0' + part(1, many(b'\x60\2\x7f\x7f\1\x7f', b'\x60\1\x7f\1\x7f', b'\x60\0\1\x7f')) + part(3, many(b'\0', b'\1', b'\2')) + part(5, many(b'\0' + leb(32)))
            + part(7, many(text(b'memory') + b'\2\0', *(text(n) + b'\0' + bytes([k]) for k, n in enumerate((b'vmoe_cells', b'vmoe_step', b'vmoe_particles')))))
            + part(10, many(code(b'\x41\x80\x08'), code(step + b'\x41\1'), code(b'\x41\x10'))))
def number(at, v): return b'\x41' + leb(at) + b'\x43' + np.float32(v).tobytes() + b'\x38\2\0' # f32.store
# how often it was called stands at 0, and is the place of its particle: 60 script pixels for each call
count = b'\x41\0\x41\0\x28\2\0\x41\1\x6a\x36\2\0'
place = b'\x41\x10\x41\0\x28\2\0\xb2\x43' + np.float32(60).tobytes() + b'\x94\x38\2\0' + number(20, 100) + number(24, 40) + number(32, 1) + number(36, 1) + number(40, 1) + number(44, 1)
late = lambda ms: b'\x41\0\x2a\2' + leb(1024 + 16 * 4) + b'\x43' + np.float32(ms).tobytes() + b'\x5e\x04\x40\0\x0b' # after so many ms of the line it breaks down
HEAD = '[Script Info]\nScriptType: v4.00+\nPlayResX: 480\nPlayResY: 270\nvmoe tag my~a: on layer over; reach = 600; particles dot 1 %s\nvmoe code my~a: %s\nvmoe formula my~a: g = dot(x, y); out = rgba(1, 1, 1, g.r)\n\n[V4+ Styles]\nFormat: Name, Fontname, Fontsize, PrimaryColour, SecondaryColour, OutlineColour, BackColour, Bold, Italic, Underline, StrikeOut, ScaleX, ScaleY, Spacing, Angle, BorderStyle, Outline, Shadow, Alignment, MarginL, MarginR, MarginV, Encoding\nStyle: Default,Arial,40,&H00FFFFFF,&H000000FF,&H00000000,&H00000000,0,0,0,0,100,100,0,0,1,0,0,5,0,0,0,1\n\n[Events]\nFormat: Layer, Start, End, Style, Name, MarginL, MarginR, MarginV, Effect, Text\nDialogue: 0,0:00:01.00,0:01:09.00,Default,,0,0,0,,{\\pos(240,220)\\~my~a()}o\n'
def where(step, how, times):
    r = []
    for p in draw(HEAD % (how, base64.b64encode(module(step)).decode()), times):
        x = np.nonzero((p[60:140] != BACK).any((0, 2)))[0]; r.append(int(round((x.mean() + .5) / 5) * 5) if len(x) else None) # its middle, to 5 pixels
    return r
say(where(count + place, 'stateless', (1.5, 3, 2, 1, 65)) == [120] * 5, 'a program finds its memory as step 0 left it: %s' % where(count + place, 'stateless', (1.5, 3, 2, 1, 65)))
say(where(count + place, 'every 1000', (1.001, 3.001)) == [60, 180], 'with steps it goes on from the last one: %s' % where(count + place, 'every 1000', (1.001, 3.001)))
got = where(late(1500) + count + place, 'stateless', (2, 2.4, 3, 2))
say(got[:3] == [120, 120, None], 'a program that breaks down is off: %s' % got)

# one that stops partway, step by step: 12 pixels a call, a step every 100 ms. The frames before are drawn from any other, those after without it
slow = place.replace(b'\x43' + np.float32(60).tobytes(), b'\x43' + np.float32(12).tobytes(), 1).replace(number(24, 40), number(24, 8)); rng = np.random.default_rng(27)
for stop in (2, 5, 7, 8, 9, 10, 15, 30):
    after = [1 + stop / 10 + .05, 1 + stop / 10 + .3]; before = [1.001] + [1 + k / 10 + .05 for k in range(stop - 1)]
    order = [before[-1], after[0], before[0], after[1], before[-1]] + list(rng.permutation(before)[:6]) + [after[0], before[0]]
    text = HEAD % ('every 100', base64.b64encode(module(late(stop * 100 - 50) + count + slow)).decode())
    good = True
    for t, p in zip(order, draw(text, order)):
        x = np.nonzero((p[60:140] != BACK).any((0, 2)))[0]; want = 12 * (1 + (t - 1) * 10)
        good = good and (not len(x) if t in after else len(x) and abs(x[0] + x[-1] + 1 - 2 * want) <= 2) # (the dot is as wide to both sides)
    say(good, 'a program that stops at step %d: its dot in %d frames, back and forth' % (stop, len(order)))

# the water of splash on a word at other places: it falls to the end of the line, and the letters are not whole again
with open(os.path.join(SAMPLES, 'splash.ass'), encoding='utf-8-sig', newline='') as f: text = f.read()
text = text[:text.index('Dialogue:')] + 'Dialogue: 0,0:00:01.00,0:00:05.00,Splash,,0,0,0,,{\\an5\\pos(640,%d)%s}Word\r\n'
for y in (120, 160, 200):
    (late_, first), (whole, _) = (draw(text % (y, use), (4.9, 1.001)) for use in ('\\~my~splash(800,900,1800,20,200)', ''))
    say((late_ != whole).any(-1).sum() > 300 and (first == whole).all(), 'splash on a word at %d: %d pixels are not the letters at the end, and none at the start' % (y, (late_ != whole).any(-1).sum()))
print('%d wrong' % bad)
raise SystemExit(bad > 0)
