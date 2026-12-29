"""madvr.py: madVR's place in a player, for tests. Windows' own filter graph, a renderer that has madVR's interface for drawing over its
picture (IMadVROsdServices), and a Direct3D 9 surface on which the filter draws as it does there. Nothing is registered."""
import ctypes as C, os
import numpy as np
from csri import NEW
from player import Com, Guid, MediaType, P, PIN, L, LL, VIDEO, ask, call, good, guid, no, put, video_type, yes

BASE, GRAPH2, CONTROL, SOURCE = (guid(s) for s in ('56a86895-0ad4-11ce-b03a-0020af0ba770', '56a868a9-0ad4-11ce-b03a-0020af0ba770', '56a868b1-0ad4-11ce-b03a-0020af0ba770',
                                                   '56a868a6-0ad4-11ce-b03a-0020af0ba770'))
DIRECTVOBSUB, OSD = guid('EBE1FB08-3957-47ca-AF13-5827E5442E56'), guid('3AE03A88-F613-4BBA-AD3E-EE236976BF9A')
FACTORY = guid('00000001-0000-0000-C000-000000000046')
IN_VIDEO, AUTO, BESIDE, LOADER = '93A22E7A-5091-45ef-BA61-6DA26156A5D0', '9852A670-F845-491b-9BE6-EBD841B8A613', '8FD9B1A4-921A-4376-A5A3-7864B39CDBE8', '9127D6CB-664B-4945-8B68-5D926A45E5D8'
MEDIA = {n: guid(s) for n, s in dict(video='73646976-0000-0010-8000-00AA00389B71', audio='73647561-0000-0010-8000-00AA00389B71', text='73747874-0000-0010-8000-00AA00389B71').items()}

def release(p): return call(p, 2)

class Renderer:
    """a renderer that is, or is not, madVR. draws: what the filter gave it to call for each frame. shown: it has the video already"""
    def __init__(s, madvr=True, shown=False):
        s.graph, s.draws, s.state, s.keep = None, None, 0, []
        def clsid(_, p): C.memmove(p, bytes(guid('11111111-2222-3333-4444-%012x' % id(s)).b), 16); return 0
        def state(n):
            def f(*_): s.state = n; return 0
            return f
        def kind(_, p): m = MediaType(VIDEO, Guid(), 1, 0, 1, Guid(), None, 0, None); C.memmove(p, C.byref(m), C.sizeof(m)); return 0
        def into(_, p): put(p, C.c_int, 0); return 0
        s.pin = Com((PIN, [no(P, P), no(P, P), yes(), no(P), ((P,), kind), no(P), ((P,), into), no(P), yes(P), no(P), no(P, P), yes(), yes(), yes(), yes(LL, LL, C.c_double)]))
        def pins(_, p):
            left = [1] if shown else []
            def more(_, n, out, got):
                k = len(left); left.clear(); put(out, P, s.pin.p if k else None)
                if got: put(got, C.c_ulong, k)
                return 0 if k and n == 1 else 1
            e = Com((guid('56a86892-0ad4-11ce-b03a-0020af0ba770'), [((C.c_ulong, P, P), more), ((C.c_ulong,), lambda *_: 1), yes(), no(P)])); s.keep.append(e); put(p, P, e.p); return 0
        def info(_, p):
            C.memmove(p, 'a renderer\0'.encode('utf-16-le'), 22); put(p + 256, P, s.graph)
            if s.graph: call(P(s.graph), 1)
            return 0
        def join(_, g, name): s.graph = g; return 0
        def callback(_, name, cb, x):
            if cb: call(P(cb), 1)
            if s.draws: release(s.draws)
            s.draws = P(cb) if cb else None; return 0
        faces = [(BASE, [((P,), clsid), ((), state(0)), ((), state(1)), ((LL,), state(2)), ((C.c_ulong, P), lambda _, ms, p: (put(p, C.c_int, s.state), 0)[1]), yes(P), no(P), ((P,), pins),
                         no(C.c_wchar_p, P), ((P,), info), ((P, C.c_wchar_p), join), no(P)])]
        if madvr: faces.append((OSD, [no(*[P] * 13), no(P, P), ((C.c_char_p, P, P), callback), yes()]))
        s.com = Com(*faces); s.p = s.com.p

class Graph:
    """Windows' filter graph with the film in it, as the player's source has it open"""
    def __init__(s, film):
        C.OleDLL('ole32').CoInitializeEx(None, 0); s.dll = C.WinDLL(os.path.abspath(NEW)); s.keep = []; s.p = P()
        make = C.OleDLL('ole32').CoCreateInstance
        make(C.byref(guid('e436ebb3-524f-11ce-9f53-0020af0ba770')), None, 1, C.byref(GRAPH2), C.byref(s.p))
        src = P(); make(C.byref(guid('e436ebb5-524f-11ce-9f53-0020af0ba770')), None, 1, C.byref(BASE), C.byref(src))
        good(call(ask(src, SOURCE), 3, film, None, types=(C.c_wchar_p, P)), 'the film'); s.add(src)
        s.control = ask(s.p, CONTROL)
    def ours(s, clsid):
        """a filter of the DLL's"""
        f, p = P(), P(); good(s.dll.DllGetClassObject(C.byref(guid(clsid)), C.byref(FACTORY), C.byref(f)), 'its maker')
        good(call(f, 3, None, C.byref(BASE), C.byref(p), types=(P, P, P)), 'the filter'); release(f); return p
    def try_add(s, p): return call(s.p, 3, p, 'x', types=(P, C.c_wchar_p))
    def add(s, p): good(s.try_add(p), 'AddFilter'); s.keep.append(p); return p
    def remove(s, p): good(call(s.p, 4, p, types=(P,)), 'RemoveFilter')
    def filters(s):
        e = P(); good(call(s.p, 5, C.byref(e), types=(P,)), 'EnumFilters'); r = {}
        while True:
            q = P()
            if call(e, 3, 1, C.byref(q), None, types=(C.c_ulong, P, P)): release(e); return r
            g = Guid(); call(q, 3, C.byref(g), types=(P,)); r[bytes(g.b)] = q
    def beside(s):
        """the filter for madVR, if it is in the graph"""
        return s.filters().get(bytes(guid(BESIDE).b))
    def offer(s, kind):
        """offers a pin of that kind to the loader, as a player does with each before it takes other filters: into the graph, asked, out again"""
        p = s.ours(LOADER)
        if s.try_add(p) < 0: release(p); return False
        e, pin = P(), P(); call(p, 10, C.byref(e), types=(P,)); call(e, 3, 1, C.byref(pin), None, types=(C.c_ulong, P, P))
        m = video_type('NV12', 640, 360) if kind == 'video' else MediaType(MEDIA[kind], Guid(), 1, 0, 1, Guid(), None, 0, None)
        took = call(pin, 11, C.byref(m), types=(P,)); s.remove(p); release(pin); release(e); release(p); return took == 0
    def pause(s): return call(s.control, 8)
    def stop(s): call(s.control, 9)
    def close(s):
        s.stop()
        for q in list(s.filters().values()): s.remove(q)

def is_directvobsub(p):
    if not p: return None
    q = P(); r = call(p, 0, C.byref(DIRECTVOBSUB), C.byref(q), types=(P, P)) >= 0
    if r: release(q)
    return r
def pins(p):
    if not p: return None
    e = P(); good(call(p, 10, C.byref(e), types=(P,)), 'EnumPins'); n = 0
    while True:
        q = P()
        if call(e, 3, 1, C.byref(q), None, types=(C.c_ulong, P, P)): release(e); return n
        release(q); n += 1

class Rect(C.Structure): _fields_ = [(n, L) for n in 'left top right bottom'.split()]
class Present(C.Structure):
    _fields_ = [(n, C.c_uint) for n in 'w h format buffers samples quality swap'.split()] + [('window', P)] + [(n, C.c_uint) for n in 'windowed depth depthFormat flags rate interval'.split()]
class Locked(C.Structure): _fields_ = [('pitch', C.c_int), ('bits', P)]

class Screen:
    """a Direct3D device with a picture of w x h that a filter draws over. None of it is shown"""
    def __init__(s, w, h):
        u = C.windll.user32; u.CreateWindowExW.restype = P; s.w, s.h = w, h
        window = u.CreateWindowExW(0, 'STATIC', 'vsfm test', 0, 0, 0, 64, 64, None, None, None, None)
        d3d = P(); hr = C.WinDLL('d3d9').Direct3DCreate9Ex(32, C.byref(d3d))
        if hr < 0: raise OSError('no Direct3D 9')
        pp = Present(64, 64, 0, 1, 0, 0, 1, window, 1, 0, 0, 0, 0, 0x80000000); s.dev = P()
        for flags in (0x46, 0x26):  # FPU_PRESERVE, MULTITHREADED, the card's or the processor's way with corners
            hr = call(d3d, 20, 0, 1, window, flags, C.byref(pp), None, C.byref(s.dev), types=(C.c_uint, C.c_uint, P, C.c_uint, P, P, P))
            if hr >= 0: break
        else: raise OSError('no Direct3D device: %08x' % (hr & 0xffffffff))
        s.target, s.read = P(), P()
        good(call(s.dev, 28, w, h, 22, 0, 0, 0, C.byref(s.target), None, types=(C.c_uint, C.c_uint, C.c_uint, C.c_uint, C.c_uint, C.c_int, P, P)), 'CreateRenderTarget')
        good(call(s.dev, 36, w, h, 22, 2, C.byref(s.read), None, types=(C.c_uint, C.c_uint, C.c_uint, C.c_uint, P, P)), 'CreateOffscreenPlainSurface')
        good(call(s.dev, 37, 0, s.target, types=(C.c_uint, P)), 'SetRenderTarget')
    def give(s, draws): good(call(draws, 3, s.dev, types=(P,)), 'SetDevice')
    def frame(s, draws, t, ground=0):
        """a picture of one colour, and on it what the filter draws at t seconds: rows from above, B G R"""
        good(call(s.dev, 35, s.target, None, 0xff000000 | ground, types=(P, P, C.c_uint)), 'ColorFill'); r = Rect(0, 0, s.w, s.h); call(s.dev, 41)
        good(call(draws, 5, b'x', int(round(t * 1e7)), C.byref(r), C.byref(r), types=(C.c_char_p, LL, P, P)), 'RenderOsd'); call(s.dev, 42)
        good(call(s.dev, 32, s.target, s.read, types=(P, P)), 'GetRenderTargetData'); k = Locked(); good(call(s.read, 13, C.byref(k), None, 16, types=(P, P, C.c_uint)), 'LockRect')
        a = np.frombuffer(C.string_at(k.bits, k.pitch * s.h), np.uint8).reshape(s.h, k.pitch // 4, 4)[:, :s.w, :3].copy(); call(s.read, 14); return a
