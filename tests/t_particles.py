r"""t_particles.py: tags whose own program moves particles (docs/made-tags.md). The samples sand and splash with the names of r5.3.1-vmod, points
and vmoe_points, against the same scripts with those of today, particles and vmoe_particles; and a tag that has both, which is a mistake."""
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
def draw(text, times):
    s = dll.open(text.encode('utf-8-sig'), w=SIZE[0], h=SIZE[1]); r = [s.draw(t, BACK)[..., :3].astype(int) for t in times]; s.close(); return r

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
print('%d wrong' % bad)
raise SystemExit(bad > 0)
