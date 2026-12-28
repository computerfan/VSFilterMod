"""player.py: plays pictures through the filter that players use, made straight from the DLL. This file is the decoder before it, the
renderer after it and the track of subtitles beside the video, all in one thread: a frame goes in, and the frame that comes out is
handed back. Nothing is registered, and the filter gets settings of its own instead of those of the user."""
import ctypes as C, os, uuid, winreg
from csri import NEW

P, L, LL, H = C.c_void_p, C.c_long, C.c_longlong, C.c_long
E_NOINTERFACE, E_NOTIMPL, NOT_ACCEPTED = -2147467262, -2147467263, -2147220950
class Guid(C.Structure): _fields_ = [('b', C.c_ubyte * 16)]
def guid(s): return Guid((C.c_ubyte * 16)(*uuid.UUID(s).bytes_le))
def fourcc(s): return guid('%08x-0000-0010-8000-00aa00389b71' % int.from_bytes(s.encode(), 'little'))
UNKNOWN, GRAPH, PIN, INPUT, SAMPLE = (guid(s) for s in ('00000000-0000-0000-C000-000000000046', '56a8689f-0ad4-11ce-b03a-0020af0ba770', '56a86891-0ad4-11ce-b03a-0020af0ba770',
                                                 '56a8689d-0ad4-11ce-b03a-0020af0ba770', '56a8689a-0ad4-11ce-b03a-0020af0ba770'))
VIDEO, VIDEOINFO = guid('73646976-0000-0010-8000-00AA00389B71'), guid('05589f80-c356-11ce-bf01-00aa0055595a')
class MediaType(C.Structure):
    _fields_ = [('major', Guid), ('sub', Guid), ('fixed', L), ('temporal', L), ('size', C.c_ulong), ('format', Guid), ('unk', P), ('n', C.c_ulong), ('p', P)]
class Header(C.Structure):  # VIDEOINFOHEADER
    _fields_ = [('source', L * 4), ('target', L * 4), ('rate', L), ('errors', L), ('perFrame', LL), ('biSize', C.c_ulong), ('w', L), ('h', L), ('planes', C.c_ushort),
                ('bits', C.c_ushort), ('compression', C.c_ulong), ('bytes', C.c_ulong), ('xppm', L), ('yppm', L), ('used', C.c_ulong), ('important', C.c_ulong)]
# name: subtype, bits a pixel in the header, fourcc
FORMATS = {n: (fourcc(n), b, int.from_bytes(n.encode(), 'little')) for n, b in (('YV12', 12), ('NV12', 12), ('P010', 24), ('YUY2', 16))}
FORMATS['RGB32'] = (guid('e436eb7e-524f-11ce-9f53-0020af0ba770'), 32, 0)
FORMATS['RGB24'] = (guid('e436eb7d-524f-11ce-9f53-0020af0ba770'), 24, 0)

def call(p, i, *a, types=()):
    """method i of the object at p"""
    v = C.cast(C.cast(p, C.POINTER(P))[0], C.POINTER(P))[i]
    return C.WINFUNCTYPE(H, P, *types)(v)(p, *a)
def good(hr, what):
    if hr < 0: raise RuntimeError('%s: %08x' % (what, hr & 0xffffffff))
def ask(p, iid):
    q = P(); good(call(p, 0, C.byref(iid), C.byref(q), types=(P, P)), 'QueryInterface'); return q

class Com:
    """an object made here. faces: (interface, [(argument types, function), ...]), ..., the methods behind those of IUnknown"""
    def __init__(s, *faces):
        s.at, s.keep = {}, []
        for iid, methods in faces:
            table = []
            for types, f in [((P, P), s.find), ((), lambda *_: 1), ((), lambda *_: 1)] + methods:
                table.append(C.WINFUNCTYPE(H, P, *types)(f))
            v = (P * len(table))(*(C.cast(f, P).value for f in table)); o = (P * 1)(C.addressof(v)); s.keep += [table, v, o]
            s.at[bytes(iid.b)] = C.addressof(o)
        s.p = P(next(iter(s.at.values()))); s.at.setdefault(bytes(UNKNOWN.b), s.p.value)
    def find(s, this, iid, out):
        r = s.at.get(C.string_at(iid, 16)); C.cast(out, C.POINTER(P))[0] = r; return 0 if r else E_NOINTERFACE
def no(*types): return types, lambda *_: E_NOTIMPL
def yes(*types): return types, lambda *_: 0
def put(p, kind, v): C.cast(p, C.POINTER(kind))[0] = v

def pin(direction, takes=None, *more):
    def way(_, p): put(p, C.c_int, direction); return 0
    connect = (P, P), lambda _, other, mt: takes(mt) if takes else E_NOTIMPL
    return Com((PIN, [no(P, P), connect, yes(), no(P), no(P), no(P), ((P,), way), no(P), yes(P), no(P), no(P, P), yes(), yes(), yes(), yes(LL, LL, C.c_double)]), *more)

def sample(data, start, stop):
    """a frame or a packet, from start to stop (100 ns)"""
    buf = (C.c_ubyte * len(data)).from_buffer_copy(bytes(data))
    def where(_, p): put(p, P, C.addressof(buf)); return 0
    def times(_, a, b): put(a, LL, start); put(b, LL, stop); return 0
    def kind(_, p): put(p, P, None); return 1
    n = (), lambda *_: len(data)
    c = Com((SAMPLE, [((P,), where), n, ((P, P), times), no(P, P), yes(), yes(L), ((), lambda *_: 1), yes(L), n, yes(L), ((P,), kind), no(P), ((), lambda *_: 1), yes(L), no(P, P), no(P, P)]))
    c.keep.append(buf); return c

def video_type(form, w, h):
    sub, bits, cc = FORMATS[form]; f = Header(); f.perFrame = 417083; f.biSize, f.w, f.h, f.planes, f.bits, f.compression, f.bytes = 40, w, h, 1, bits, cc, w * h * bits // 8
    m = MediaType(VIDEO, sub, 1, 0, f.bytes, VIDEOINFO, None, C.sizeof(f), C.addressof(f)); m.keep = f; return m

def no_icons():
    """in this process alone, Windows takes no icon beside the clock: each filter would put one there"""
    k = C.WinDLL('kernel32'); f = C.cast(C.WinDLL('shell32').Shell_NotifyIconW, P).value; was = C.c_ulong()
    k.VirtualProtect.argtypes = [P, C.c_size_t, C.c_ulong, P]
    if C.sizeof(P) == 8 and k.VirtualProtect(f, 8, 0x40, C.byref(was)): C.memmove(f, b'\xb8\x01\0\0\0\xc3', 6); k.VirtualProtect(f, 8, was, C.byref(was))   # returns 1

class Settings:
    """a key of its own that stands in for HKEY_CURRENT_USER in this process, gone with the PC's next start at the latest"""
    def __init__(s, values):
        no_icons(); s.path = r'Software\vsfm-test-%d' % os.getpid(); s.api = C.windll.advapi32
        s.api.RegCreateKeyExW.argtypes = [P, C.c_wchar_p, C.c_ulong, P, C.c_ulong, C.c_ulong, P, P, P]; s.api.RegOverridePredefKey.argtypes = [P, P]
        def make(path):
            k = P(); r = s.api.RegCreateKeyExW(P(0x80000001 - (1 << 32)), path, 0, None, 1, 0xf003f, None, C.byref(k), None); assert not r, r; return k   # (1: volatile)
        s.key = make(s.path)
        for app in ('VSFilterMod', 'VSFilter'):
            for (group, name), v in {('DefTextPathes', 'Path0'): '.', **values}.items():
                k = make(r'%s\Software\Gabest\%s\%s' % (s.path, app, group)); winreg.SetValueEx(k.value, name, 0, winreg.REG_DWORD if isinstance(v, int) else winreg.REG_SZ, v); s.api.RegCloseKey(k)
        assert not s.api.RegOverridePredefKey(P(0x80000001 - (1 << 32)), s.key)
    def remove(s):
        s.api.RegOverridePredefKey(P(0x80000001 - (1 << 32)), None); s.api.RegCloseKey(s.key)
        C.windll.shlwapi.SHDeleteKeyW(P(0x80000001 - (1 << 32)), C.c_wchar_p(s.path))

class Player:
    """the filter, its video going in as form, w x h; before: what is set before anything is connected or opened"""
    def __init__(s, form, w, h, film=None, before=lambda player: player.extend()):
        C.OleDLL('ole32').CoInitializeEx(None, 0); s.dll = C.WinDLL(os.path.abspath(NEW)); factory = P(); s.p = P(); s.out = None; s.keep = []
        s.form, s.w, s.h = form, w, h
        good(s.dll.DllGetClassObject(C.byref(guid('93A22E7A-5091-45ef-BA61-6DA26156A5D0')), C.byref(guid('00000001-0000-0000-C000-000000000046')), C.byref(factory)), 'the filter')
        good(call(factory, 3, None, C.byref(guid('56a86895-0ad4-11ce-b03a-0020af0ba770')), C.byref(s.p), types=(P, P, P)), 'IBaseFilter')
        s.settings = ask(s.p, guid('EBE1FB08-3957-47ca-AF13-5827E5442E56'))
        s.graph = Com((GRAPH, [no(P, C.c_wchar_p), no(P), no(P), no(C.c_wchar_p, P), no(P, P, P), no(P), no(P), no()]))
        good(call(s.p, 13, s.graph.p, 'filter', types=(P, C.c_wchar_p)), 'JoinFilterGraph')
        before(s)
        if film: good(call(s.settings, 4, film, types=(C.c_wchar_p,)), 'put_FileName')
        s.video, s.output, s.track = s.pins()[:3]
        s.type = video_type(form, w, h); s.source = pin(1); good(call(s.video, 4, s.source.p, C.byref(s.type), types=(P, P)), 'the video')
        def takes(mt):
            m = C.cast(mt, C.POINTER(MediaType))[0]
            if bytes(m.sub.b) != bytes(s.type.sub.b) or bytes(m.format.b) != bytes(VIDEOINFO.b): return NOT_ACCEPTED
            f = C.cast(m.p, C.POINTER(Header))[0]; s.outW, s.outH, s.shown = f.w, f.h, tuple(f.source); return 0
        def receive(_, q):
            d = P(); call(q, 3, C.byref(d), types=(P,)); s.out = C.string_at(d, call(q, 11)); return 0
        s.sink = pin(0, takes, (INPUT, [no(P), yes(P, L), no(P), ((P,), receive), no(P, L, P), ((), lambda *_: 1)]))
        good(call(s.output, 3, s.sink.p, None, types=(P, P)), 'the renderer')
    def pins(s):
        e = P(); good(call(s.p, 10, C.byref(e), types=(P,)), 'EnumPins'); r = []
        while True:
            q = P()
            if call(e, 3, 1, C.byref(q), None, types=(C.c_ulong, P, P)): return r
            r.append(q)
    def play(s): good(call(s.p, 5), 'Pause'); s.into = ask(s.video, INPUT)
    def frame(s, data, t):
        """gives a frame at t seconds and returns what comes out"""
        s.out = None; a = int(t * 1e7); q = sample(data, a, a + 417083); good(call(s.into, 6, q.p, types=(P,)), 'a frame'); return s.out
    def extend(s, wide=0, high=0, twice=0):
        """a frame whose width 32 divides; one at least 16:9 (1) or 4:3 (2) high; one twice the size"""
        good(call(s.settings, 41, wide, high, twice, 384, 288, types=(C.c_int,) * 5), 'put_ExtendPicture')
    def forced(s, on): good(call(s.settings, 16, True, bool(on), False, types=(C.c_bool,) * 3), 'put_VobSubSettings')
    def dvd(s, header):
        """a track of DVD subtitles beside the video, as a splitter gives it from an MKV"""
        s.head = (520).to_bytes(4, 'little') + b'eng\0' + bytes(512) + header.encode(); b = C.create_string_buffer(s.head, len(s.head))
        m = MediaType(guid('e487eb08-6b26-4be9-9dd3-993434d313fd'), guid('f7239e31-9599-4e43-8dd5-fbaf75cf37f1'), 0, 1, 1, guid('a33d2f7d-96bc-4337-b23b-a8b9fbc295e9'), None, len(s.head), C.addressof(b))
        s.words = pin(1); s.keep += [b, m]; good(call(s.track, 4, s.words.p, C.byref(m), types=(P, P)), 'the DVD subtitles')
    def packet(s, data, start, stop):
        q = sample(data, int(start * 1e7), int(stop * 1e7)); good(call(ask(s.track, INPUT), 6, q.p, types=(P,)), 'a packet')
