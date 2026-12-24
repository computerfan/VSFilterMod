"""ref.py: the formula language of made tags (docs/made-tags.md) once more, in Python: a reference interpreter that
the tests hold the filter's values against, pixel by pixel. Slow; it is there to say what is right, not to play.

ref.py <script.ass> <out.png> <ms> [ms ...]     draws the script's lines at these times, side by side
"""
import re, sys, os, json, subprocess, tempfile, numpy as np
try: from PIL import Image, ImageDraw, ImageFont   # only to draw a script with the reference alone
except ImportError: Image = None
HERE = os.path.dirname(os.path.abspath(__file__)); LUA = os.environ.get('LUAJIT', 'luajit')   # only for the logic lines of the proposal
class Bad(Exception): pass

# ---- the noise field of appendix A
_p = [151,160,137,91,90,15,131,13,201,95,96,53,194,233,7,225,140,36,103,30,69,142,8,99,37,240,21,10,23,190,6,148,247,120,234,75,0,26,197,62,94,252,219,203,117,35,11,32,57,177,33,88,237,149,56,87,174,20,125,136,171,168,68,175,74,165,71,134,139,48,27,166,77,146,158,231,83,111,229,122,60,211,133,230,220,105,92,41,55,46,245,40,244,102,143,54,65,25,63,161,1,216,80,73,209,76,132,187,208,89,18,169,200,196,135,130,116,188,159,86,164,100,109,198,173,186,3,64,52,217,226,250,124,123,5,202,38,147,118,126,255,82,85,212,207,206,59,227,47,16,58,17,182,189,28,42,223,183,170,213,119,248,152,2,44,154,163,70,221,153,101,155,167,43,172,9,129,22,39,253,19,98,108,110,79,113,224,232,178,185,112,104,218,246,97,228,251,34,242,193,238,210,144,12,191,179,162,241,81,51,145,235,249,14,239,107,49,192,214,31,181,199,106,157,184,84,204,176,115,121,50,45,127,4,150,254,138,236,205,93,222,114,67,29,24,72,243,141,128,195,78,66,215,61,156,180]
assert sorted(_p) == list(range(256)); PERM = np.array(_p * 2)
G = np.array([(1,1,0),(-1,1,0),(1,-1,0),(-1,-1,0),(1,0,1),(-1,0,1),(1,0,-1),(-1,0,-1),(0,1,1),(0,-1,1),(0,1,-1),(0,-1,-1),(1,1,0),(0,-1,1),(-1,1,0),(0,-1,-1)], float)
def perlin(x, y, z):
    x, y, z = np.broadcast_arrays(*[np.asarray(v, float) for v in (x, y, z)]); X, Y, Z = [np.floor(v).astype(np.int64) & 255 for v in (x, y, z)]; x, y, z = x - np.floor(x), y - np.floor(y), z - np.floor(z)
    f = lambda t: t * t * t * (t * (t * 6 - 15) + 10); u, v, w = f(x), f(y), f(z)
    def g(h, a, b, c): q = G[h & 15]; return q[..., 0] * a + q[..., 1] * b + q[..., 2] * c
    A = PERM[X] + Y; AA, AB = PERM[A] + Z, PERM[A + 1] + Z; B = PERM[X + 1] + Y; BA, BB = PERM[B] + Z, PERM[B + 1] + Z
    L = lambda t, a, b: a + t * (b - a)
    return L(w, L(v, L(u, g(PERM[AA], x, y, z), g(PERM[BA], x-1, y, z)), L(u, g(PERM[AB], x, y-1, z), g(PERM[BB], x-1, y-1, z))),
                L(v, L(u, g(PERM[AA+1], x, y, z-1), g(PERM[BA+1], x-1, y, z-1)), L(u, g(PERM[AB+1], x, y-1, z-1), g(PERM[BB+1], x-1, y-1, z-1))))
def noise(x, y, z, n):
    s = norm = 0; amp = 1.0
    for _ in range(int(n)): s = s + amp * perlin(x, y, z); norm += amp; x = 2.03*x + 17.1; y = 2.03*y + 3.7; z = 1.6*z + 5.3; amp /= 2
    return s / norm
def rand(a, b=0, c=0):
    M = 0xFFFFFFFF; q = lambda v: np.floor(np.asarray(v, float)).astype(np.int64).astype(np.uint64) & np.uint64(M); m = lambda v, k: (v * np.uint64(k)) & np.uint64(M); sh = lambda v, k: v ^ (v >> np.uint64(k))
    h = (m(q(a), 0x9E3779B1) + m(q(b), 0x85EBCA77) + m(q(c), 0xC2B2AE3D)) & np.uint64(M)
    h = sh(m(sh(m(sh(h, 15), 0x2C1B3C6D), 12), 0x297A2D39), 15); return (h >> np.uint64(8)).astype(float) / 16777216.0

# ---- values: a number (H, W) or a colour (4, H, W)
class Col:
    __slots__ = ('c',)
    def __init__(s, c): s.c = c
def lift(f, *a):
    if any(isinstance(v, Col) for v in a): return Col([f(*[v.c[i] if isinstance(v, Col) else v for v in a]) for i in range(4)])
    return f(*a)
def safe(v): return np.clip(np.nan_to_num(v, nan=0.0, posinf=1e30, neginf=-1e30), -1e30, 1e30)
def div(a, b): b = np.asarray(b, float); z = b == 0; return np.where(z, 0, a / np.where(z, 1, b))
def power(a, b):
    a, b = np.broadcast_arrays(np.asarray(a, float), np.asarray(b, float)); m = np.exp(np.minimum(b * np.where(a != 0, np.log(np.where(a != 0, np.abs(a), 1)), 0), 69.0775)); w = np.floor(b) == b; odd = w & (np.floor(b / 2) != b / 2)
    return np.where(b == 0, 1.0, np.where(a == 0, 0.0, np.where(a > 0, m, np.where(w, np.where(odd, -m, m), 0.0))))
rad = np.pi / 180
F = {'abs':(1,1,np.abs),'sign':(1,1,np.sign),'floor':(1,1,np.floor),'fract':(1,1,lambda a:a-np.floor(a)),'round':(1,1,lambda a:np.floor(a+.5)),'sqrt':(1,1,lambda a:np.sqrt(np.maximum(a,0))),'exp':(1,1,lambda a:np.exp(np.minimum(a,69))),
     'log':(1,1,lambda a:np.where(np.asarray(a)>0,np.log(np.where(np.asarray(a)>0,a,1)),0)),'sin':(1,1,lambda a:np.sin(np.asarray(a)*rad)),'cos':(1,1,lambda a:np.cos(np.asarray(a)*rad)),'atan2':(2,2,lambda a,b:np.arctan2(a,b)/rad),
     'min':(2,9,lambda *a:__import__('functools').reduce(np.minimum,a)),'max':(2,9,lambda *a:__import__('functools').reduce(np.maximum,a)),'clamp':(3,3,lambda a,l,h:np.minimum(np.maximum(a,l),h)),'mix':(3,3,lambda a,b,t:a+(b-a)*t),'step':(2,2,lambda e,a:(np.asarray(a)>=e)*1.0),
     'smoothstep':(3,3,lambda l,h,a:(lambda t:t*t*(3-2*t))(np.clip(div(np.asarray(a,float)-l,np.asarray(h,float)-l),0,1))),'length':(2,3,lambda *a:np.sqrt(sum(np.square(v) for v in a))),'noise':(3,4,lambda x,y,z,n=1:noise(x,y,z,n)),'rand':(1,3,rand)}
COST = {'noise':25,'sin':3,'cos':3,'atan2':4,'exp':3,'log':3,'length':2,'smoothstep':4,'mix':2,'clamp':2,'rand':8}

# ---- the parser: statements to trees
TOK = re.compile(r'\s*(?:(\d+\.?\d*(?:[eE][+-]?\d+)?|\.\d+)|(&H[0-9A-Fa-f]{6}&)|([A-Za-z_]\w*)|(\|\||&&|==|!=|<=|>=|[-+*/%^<>!?:(),.=;]))')
BIN = [('||',),('&&',),('==','!='),('<','<=','>','>='),('+','-'),('*','/','%')]
def tokens(s):
    s = s.split('//')[0]; i = 0; r = []
    while s[i:].strip():
        m = TOK.match(s, i)
        if not m: raise Bad(f'cannot read "{s[i:].strip()[:12]}"')
        r.append(('n', float(m[1])) if m[1] else ('c', m[2]) if m[2] else ('w', m[3]) if m[3] else ('o', m[4])); i = m.end()
    return r
class Parser:
    def __init__(s, t, names, pics): s.t = t; s.i = 0; s.names = set(names); s.pics = pics; s.cost = 0; s.mul = 1; s.used = set()
    def peek(s): return s.t[s.i] if s.i < len(s.t) else (None, None)
    def take(s, v=None):
        k = s.peek()
        if k[0] is None or (v and k != ('o', v)): raise Bad(f'"{v}" expected' if v else 'the line ends too soon')
        s.i += 1; return k
    def has(s, *v):
        k = s.peek()
        if k[0] == 'o' and k[1] in v: s.i += 1; return k[1]
    def pay(s, n): s.cost += n * s.mul
    def statement(s):
        k, n = s.take()
        if k != 'w' or n in F or n in s.pics or n in FIXED: raise Bad(f'"{n}" cannot be given a value')
        s.take('='); e = s.expr(); s.names.add(n); return n, e
    def expr(s):
        a = s.binary(0)
        if s.has('?'): b = s.expr(); s.take(':'); c = s.expr(); s.pay(1); return ('?', a, b, c)
        return a
    def binary(s, l):
        if l == len(BIN): return s.unary()
        a = s.binary(l + 1)
        while True:
            o = s.has(*BIN[l])
            if not o: return a
            a = (o, a, s.binary(l + 1)); s.pay(1)
    def unary(s):
        o = s.has('-', '!')
        if o: s.pay(1); return ('neg' if o == '-' else 'not', s.unary())
        a = s.atom()
        if s.has('^'): s.pay(4); return ('^', a, s.unary())
        return a
    def atom(s):
        k, v = s.take()
        if k == 'n': a = ('num', v)
        elif k == 'c': a = ('col', [int(v[6:8],16)/255, int(v[4:6],16)/255, int(v[2:4],16)/255, 1.0])
        elif (k, v) == ('o', '('): a = s.expr(); s.take(')')
        elif k == 'w' and s.has('('): a = s.call(v)
        elif k == 'w':
            if v not in s.names: raise Bad(f'"{v}" is not known')
            a = ('name', v)
        else: raise Bad(f'"{v}" is out of place')
        while s.has('.'):
            c = s.take()[1]
            if c not in ('r','g','b','a'): raise Bad(f'no channel "{c}"')
            a = ('ch', a, 'rgba'.index(c))
        return a
    def call(s, v):
        if v == 'sum':
            n = s.take()[1]; s.take(','); lo = s.expr(); s.take(','); hi = s.expr(); s.take(',')
            lo, hi = [('num', -q[1][1]) if q[0] == 'neg' and q[1][0] == 'num' else q for q in (lo, hi)]
            if lo[0] != 'num' or hi[0] != 'num' or not 0 <= hi[1] - lo[1] < 256: raise Bad('sum needs two fixed whole numbers, 256 turns at most')
            new = n not in s.names; s.names.add(n); m = s.mul; s.mul *= int(hi[1] - lo[1]) + 1; e = s.expr(); s.pay(1); s.mul = m; s.take(')')
            if new: s.names.discard(n)
            return ('sum', n, int(lo[1]), int(hi[1]), e)
        a = []
        if not s.has(')'):
            while True:
                a.append(s.expr())
                if s.has(')'): break
                s.take(',')
        if v == 'rgba': ok = len(a) == 4; s.pay(0)
        elif v in s.pics: ok = len(a) == 2; s.pay(8); s.used.add(v)
        elif v in F: ok = F[v][0] <= len(a) <= F[v][1]; s.pay(COST.get(v, 1) * (int(a[3][1]) if v == 'noise' and len(a) == 4 and a[3][0] == 'num' else 1))
        else: raise Bad(f'"{v}" is not known')
        if v == 'noise' and len(a) == 4 and not (a[3][0] == 'num' and 1 <= a[3][1] <= 8): raise Bad('noise takes 1 to 8 octaves, as a plain number')
        if not ok: raise Bad(f'"{v}" has the wrong number of values')
        return (v, *a)
def run(e, env):
    k = e[0]; R = lambda q: run(q, env)
    if k == 'num': return e[1]
    if k == 'col': return Col(e[1])
    if k == 'name': return env[e[1]]
    if k == 'ch': v = R(e[1]); return v.c[e[2]] if isinstance(v, Col) else v
    if k == '?': return lift(lambda a, b, c: np.where(np.asarray(a) != 0, b, c), R(e[1]), R(e[2]), R(e[3]))
    if k == 'neg': return lift(lambda a: -a, R(e[1]))
    if k == 'not': return lift(lambda a: (np.asarray(a) == 0) * 1.0, R(e[1]))
    if k == 'sum':
        old = env.get(e[1]); t = 0
        for i in range(e[2], e[3] + 1): env[e[1]] = float(i); t = lift(lambda a, b: a + b, t, R(e[4]))
        env[e[1]] = old; return t
    red = lambda v: v.c[0] if isinstance(v, Col) else v # where a number is needed, a colour counts by its red
    if k == 'rgba': return Col([red(R(q)) for q in e[1:]])
    a = [R(q) for q in e[1:]]
    if k in env['pics']: return env['pics'][k](*[red(v) for v in a])
    f = {'+':lambda a,b:a+b,'-':lambda a,b:a-b,'*':lambda a,b:a*b,'/':div,'%':lambda a,b:a-b*np.floor(div(a,b)),'^':power,'<':lambda a,b:(a<b)*1.0,'<=':lambda a,b:(a<=b)*1.0,'>':lambda a,b:(a>b)*1.0,'>=':lambda a,b:(a>=b)*1.0,'==':lambda a,b:(a==b)*1.0,'!=':lambda a,b:(a!=b)*1.0,
         '&&':lambda a,b:((np.asarray(a)!=0)&(np.asarray(b)!=0))*1.0,'||':lambda a,b:((np.asarray(a)!=0)|(np.asarray(b)!=0))*1.0}.get(k) or F[k][2]
    return lift(lambda *v: safe(f(*v)), *a)

# ---- the script
FIXED = {'x','y','bx','by','w','h','px','t','now','dur','dt','width','height'}
LIMIT = 4000
class Tag:
    def __init__(s, name): s.name = name; s.on = None; s.par = []; s.passes = []; s.code = {}; s.logic = []; s.behind = False; s.reach = ('num', 0.0); s.blend = 'normal'; s.err = None
def ms(t): h, m, s = t.split(':'); return round((int(h)*3600 + int(m)*60 + float(s))*1000)
def value(v): return Col([int(v[6:8],16)/255, int(v[4:6],16)/255, int(v[2:4],16)/255, 1.0]) if v.startswith('&') else float(v)
def load(path):
    tags = {}; lines = []; res = [384, 288]
    for l in open(path, encoding='utf-8-sig'):
        l = l.rstrip('\r\n')
        if l.startswith('PlayRes'): res[l[7] == 'Y'] = int(l.split(':')[1])
        if l.startswith('vmoe '):
            k, v = l.split(':', 1); e = k.split(); T = tags.setdefault(e[2], Tag(e[2])); v = v.lstrip()
            if e[1] == 'tag': T.decl = v
            elif e[1] == 'formula': T.code.setdefault(e[3] if len(e) > 3 else '', []).append(v)
            elif e[1] == 'logic': T.logic.append(v)
            continue
        if not l.startswith(('Comment:', 'Dialogue:')): continue
        kind, f = l.split(':', 1); f = f.strip().split(',', 9)
        if kind == 'Dialogue': lines.append((int(f[0]), ms(f[1]), ms(f[2]), f[9])); continue
        e = f[8].split()
        if len(e) < 3 or e[0] != 'vmoe': continue
        T = tags.setdefault(e[2], Tag(e[2]))
        if e[1] == 'tag': T.decl = f[9]
        elif e[1] == 'formula': T.code.setdefault(e[3] if len(e) > 3 else '', []).append(f[9])
        elif e[1] == 'logic': T.logic.append(f[9])
    for T in tags.values():
        try: prepare(T)
        except Bad as b: T.err = str(b)
    return tags, lines, res
def prepare(T):
    if not re.fullmatch(r'[a-z][a-z0-9_-]*~[a-z][a-z0-9_]*', T.name) or T.name.startswith('vmoe~'): raise Bad('the name is not allowed')
    if not hasattr(T, 'decl'): raise Bad('it is not declared')
    for q in [q.strip() for q in T.decl.split(';') if q.strip()]:
        w = q.split()
        if w[0] == 'on' and w[1] in ('fill','layer','shape'): T.on = w[1]; T.behind = 'behind' in w[2:]
        elif w[0] == 'blend': T.blend = w[1]
        elif w[0] in ('pass','sim'):
            n, sc = w[1], w[2]; assert sc in ['1']+['1/%d'%k for k in range(2,17)]; T.passes.append(dict(name=n, scale=1/int(sc.split('/')[-1]) if '/' in sc else 1.0, sim=w[0] == 'sim', every=int(w[w.index('every')+1]) if 'every' in w else 0, repeat=int(w[w.index('repeat')+1]) if 'repeat' in w else 1))
        elif re.match(r'reach\s*=', q): T.reach_src = q.split('=', 1)[1]
        else:
            m = re.fullmatch(r'(\w+)\s*=\s*(\S+)(?:\s+in\s+(\S+?)\.\.(\S+))?(\s+fixed)?', q)
            if not m: raise Bad(f'cannot read "{q}"')
            if m[1] in F or m[1] in FIXED or m[1] in ('out','sum','rgba','body','edge','video'): raise Bad(f'"{m[1]}" is taken')
            T.par.append((m[1], value(m[2]), float(m[3]) if m[3] else -1e30, float(m[4]) if m[4] else 1e30, bool(m[5])))
    if not T.on: raise Bad('it does not say what it is on')
    names = {p[0] for p in T.par} | FIXED; pics = {'body','edge','video'} | {p['name'] for p in T.passes}
    if hasattr(T, 'reach_src'): T.reach = Parser(tokens(T.reach_src), {p[0] for p in T.par}, set()).expr()
    T.prog = {}; T.cost = {}
    for n in [p['name'] for p in T.passes] + ['']:
        P = Parser([], names | ({'out'} if T.on == 'fill' and n == '' else set()), pics - ({'video'} if any(q['name'] == n and q['sim'] for q in T.passes) else set())); st = []
        for l in T.code.get(n, []):
            for q in split(tokens(l)): P.t, P.i = q, 0; st.append(P.statement()); 
            if P.i < len(P.t): raise Bad(f'"{P.t[P.i][1]}" is out of place')
        if not st or (T.on != 'shape' or n) and 'out' not in [a for a, _ in st]: raise Bad('out gets no value')
        if P.cost > LIMIT: raise Bad(f'{P.cost} steps a pixel, {LIMIT} at most')
        T.prog[n] = st; T.cost[n] = P.cost
def split(t):
    r = [[]]
    for k in t:
        if k == ('o', ';'): r.append([])
        else: r[-1].append(k)
    return [q for q in r if q]

# ---- drawing
def reader(pic, x0, y0, step, edge):
    """bilinear; pic is (channels, H, W), its first pixel's centre at (x0, y0), step apart; edge: what lies outside is the edge, else 0"""
    C, H, W = pic.shape
    def f(x, y):
        u = np.clip((np.asarray(x, float) - x0) / step, -1e6, 1e6); v = np.clip((np.asarray(y, float) - y0) / step, -1e6, 1e6); i = np.floor(u).astype(int); j = np.floor(v).astype(int); a = u - i; b = v - j; r = 0
        for dj, wj in ((0, 1-b), (1, b)):
            for di, wi in ((0, 1-a), (1, a)):
                I, J = i + di, j + dj; q = pic[:, np.clip(J, 0, H-1), np.clip(I, 0, W-1)]
                r = r + q * wi * wj * (1 if edge else ((I >= 0) & (I < W) & (J >= 0) & (J < H)))
        return Col(list(r)) if C == 4 else r[0]
    return f
class Word:
    def __init__(s, text, pos, res, size=84):
        f = ImageFont.truetype('C:/Windows/Fonts/arialbd.ttf', size); m = Image.new('L', tuple(res)); d = ImageDraw.Draw(m); d.text(pos, text, font=f, fill=255, anchor='mm'); s.cov = np.asarray(m, float) / 255
        o = Image.new('L', tuple(res)); ImageDraw.Draw(o).text(pos, text, font=f, fill=255, anchor='mm', stroke_width=3); s.edge = np.asarray(o, float) / 255
        j, i = np.where(s.edge > 0); s.box = (i.min(), j.min(), i.max() + 1, j.max() + 1)
def paint(e, st, env):
    for n, q in st: env[n] = run(q, env)
    return env.get('out')
def full(v, shape): v = v if isinstance(v, Col) else Col([v] * 4); return np.array([np.broadcast_to(safe(np.asarray(c, float)), shape) for c in v.c])
STAT = {}
def tagvalues(T, args, tm):
    r = {}
    for i, (n, d, lo, hi, fx) in enumerate(T.par):
        v = args[i].strip() if i < len(args) else ''; v = value(v) if v else d; r[n] = v if isinstance(v, Col) else min(max(v, lo), hi)
    return r
def logic(T, vals, tm, box):
    num = lambda v: repr(float(v)); L = 'line' ; par = ','.join(f'{k}={num(v) if not isinstance(v, Col) else "{r=%r,g=%r,b=%r}" % tuple(v.c[:3])}' for k, v in vals.items())
    pre = '''local bit=bit; local function mul(a,b) local ah,al=math.floor(a/65536),a%65536; return ((ah*b%65536)*65536+al*b)%4294967296 end
local function xs(v,k) return bit.bxor(v,bit.rshift(v,k))%4294967296 end
function rand(a,b,c) local h=(mul(math.floor(a)%4294967296,0x9E3779B1)+mul(math.floor(b or 0)%4294967296,0x85EBCA77)+mul(math.floor(c or 0)%4294967296,0xC2B2AE3D))%4294967296; h=xs(mul(xs(mul(xs(h,15),0x2C1B3C6D),12),0x297A2D39),15); return h/4294967296 end
io_w=io.write; local keep={math=math,table=table,rand=rand,pairs=pairs,ipairs=ipairs,tostring=tostring,type=type}; math.random=nil; math.randomseed=nil
'''
    code = pre + 'local f=assert(loadstring([==[' + '\n'.join(T.logic) + '\n]==])); setfenv(f,keep); f()\nlocal r=keep.draw({t=%s,now=%s,dur=%s,x=%s,y=%s,w=%s,h=%s},{%s}); if r==nil then r={} end; if #r==0 and next(r) then r={r} end; for _,q in ipairs(r) do for k,v in pairs(q) do io_w(k,"=",string.format("%%.9g",v)," ") end io_w("\\n") end' % (tm['t'], tm['now'], tm['dur'], box[0], box[1], box[2]-box[0], box[3]-box[1], par)
    f = tempfile.mktemp('.lua', dir=HERE); open(f, 'w', encoding='utf-8').write(code); r = subprocess.run([LUA, f], capture_output=True, text=True); os.remove(f)
    if r.returncode: raise Bad('logic: ' + r.stderr.strip()[-200:])
    return [{k: float(v) for k, v in (q.split('=') for q in l.split())} for l in r.stdout.splitlines()]
def draw(T, vals, W, frame, tm, own=None):
    H0, W0 = frame.shape[1:]; x0, y0, x1, y1 = W.box; base = dict(W=W0); rc = 0 if own or T.on != 'layer' else int(np.ceil(np.clip(run(T.reach, dict(vals, pics={})), 0, 1000)))
    if own: x0, y0, x1, y1 = own
    bw, bh = x1 - x0, y1 - y0; X0, Y0, X1, Y1 = [int(np.floor(v)) for v in (max(x0-rc, 0), max(y0-rc, 0))] + [int(np.ceil(v)) for v in (min(x1+rc, W0), min(y1+rc, H0))]
    if X1 <= X0 or Y1 <= Y0: return frame
    pics = {'body': reader(W.cov[None], .5, .5, 1, False), 'edge': reader(W.edge[None], .5, .5, 1, False), 'video': reader(np.concatenate([frame, np.ones((1, H0, W0))]), .5, .5, 1, True)}
    grid = {}; store = {}
    for p in T.passes:
        st = 1 / p['scale']; gx = np.arange(X0 + st/2, X1, st); gy = np.arange(Y0 + st/2, Y1, st); grid[p['name']] = (*np.meshgrid(gx, gy), st); store[p['name']] = np.zeros((4, len(gy), len(gx))); pics[p['name']] = reader(store[p['name']], X0 + st/2, Y0 + st/2, st, False)
    def env(x, y, tt, dt): return dict(vals, x=x, y=y, bx=x-x0, by=y-y0, w=float(bw), h=float(bh), px=1.0, t=tt, now=tm['now'] - tm['t'] + tt, dur=tm['dur'], dt=dt, width=float(W0), height=float(H0), pics=pics)
    def go(p, tt, dt):
        gx, gy, st = grid[p['name']]
        for _ in range(p['repeat']):
            store[p['name']] = full(paint(None, T.prog[p['name']], env(gx, gy, tt, dt)), gx.shape); pics[p['name']] = reader(store[p['name']], X0 + st/2, Y0 + st/2, st, False)
    sims = [p for p in T.passes if p['sim']]; steps = 0
    if sims:
        ev = sims[0]['every']; n = min(int(tm['t'] // ev), 1800); first = 0
        for i in range(first + 1, n + 1):
            for p in sims: go(p, i * ev, ev / 1000)
            steps += 1
    for p in T.passes:
        if not p['sim']: go(p, tm['t'], 0.0)
    gx, gy = np.meshgrid(np.arange(X0, X1) + .5, np.arange(Y0, Y1) + .5); e = env(gx, gy, tm['t'], 0.0)
    if T.on == 'fill': e['out'] = Col([1.0, 1.0, 1.0, 1.0])
    o = np.clip(full(paint(None, T.prog[''], e), gx.shape), 0, 1); a = o[3] * (W.cov[Y0:Y1, X0:X1] if T.on == 'fill' else 1); b = frame[:, Y0:Y1, X0:X1]; B = {'normal': lambda b, s: s, 'add': lambda b, s: np.minimum(1, b + s), 'scr': lambda b, s: 1 - (1-b)*(1-s)}[T.blend](b, o[:3])
    frame = frame.copy(); frame[:, Y0:Y1, X0:X1] = b * (1 - a) + B * a; STAT[T.name] = dict(cost={k or 'last': v for k, v in T.cost.items()}, steps=steps); return frame
def back(res):
    x, y = np.meshgrid(np.arange(res[0]) / res[0], np.arange(res[1]) / res[1]); return np.array([.10 + .12*x, .14 + .10*y, .26 + .16*(1-x)*y])
def render(path, now):
    tags, lines, res = load(path); fr = back(res); msg = []
    for layer, a, b, text in sorted(lines, key=lambda l: l[0]):
        if not a <= now < b: continue
        m = re.search(r'\\pos\(([\d.]+),([\d.]+)\)', text); pos = (float(m[1]), float(m[2])) if m else (res[0]/2, res[1]/2); W = Word(re.sub(r'\{[^}]*\}', '', text), pos, res); tm = dict(t=float(now - a), now=float(now), dur=float(b - a)); use = []
        for n, q in re.findall(r'\\~([\w-]+~\w+)\(([^()]*)\)', text):
            if n.startswith('vmoe~') or n not in tags: continue
            if tags[n].err: msg.append(f'{n}: {tags[n].err}'); continue
            use.append((tags[n], tagvalues(tags[n], q.split(','), tm)))
        def layers(behind, fr):
            for T, v in use:
                if T.on != 'layer' or T.behind != behind: continue
                try: sets = logic(T, v, tm, W.box) if T.logic else [{}]
                except Bad as e: msg.append(f'{T.name}: {e}'); continue
                for s in sets[:64]: fr = draw(T, dict(v, **{k: q for k, q in s.items() if k in v}), W, fr, tm, (s['x'], s['y'], s['x'] + s['w'], s['y'] + s['h']) if 'w' in s else None)
            return fr
        fr = layers(True, fr); fills = [u for u in use if u[0].on == 'fill']
        if fills: 
            for T, v in fills: fr = draw(T, v, W, fr, tm)
        else: fr = fr * (1 - W.cov) + W.cov
        fr = layers(False, fr)
    return fr, sorted(set(msg))
if __name__ == '__main__':
    P = []
    for q in sys.argv[3:]:
        f, m = render(sys.argv[1], int(q)); P.append((np.clip(f, 0, 1).transpose(1, 2, 0) * 255 + .5).astype(np.uint8)); print(q, 'ms', m or '')
    Image.fromarray(np.concatenate(P, 1)).save(sys.argv[2]); print(json.dumps(STAT))
