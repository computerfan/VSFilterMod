"""csri.py: draws frames of a script through the filter's CSRI interface (what Aegisub uses).

The filter that is tried: the file VSFILTERMOD_DLL names, or else the 64-bit one where the solution builds it.
It has to be of the same kind as the Python that loads it (64-bit with a 64-bit Python)."""
import ctypes as C, os, numpy as np
NEW = os.environ.get('VSFILTERMOD_DLL') or os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', 'bin', 'x64', 'VSFilter', 'Release (MOD)', 'VSFilterMod.dll')
class Fmt(C.Structure): _fields_ = [('pixfmt', C.c_int), ('width', C.c_uint), ('height', C.c_uint)]
class Frame(C.Structure): _fields_ = [('pixfmt', C.c_int), ('planes', C.c_void_p * 4), ('strides', C.c_ssize_t * 4)]
class Info(C.Structure): _fields_ = [(n, C.c_char_p) for n in ('name', 'specific', 'longname', 'author', 'copyright')]
# the lines of a Matroska track, pushed one by one (the extension "csri.stream.ass")
class Stream(C.Structure): _fields_ = [('init', C.CFUNCTYPE(C.c_void_p, C.c_void_p, C.c_char_p, C.c_size_t, C.c_void_p)), ('push', C.CFUNCTYPE(None, C.c_void_p, C.c_char_p, C.c_size_t, C.c_double, C.c_double)), ('discard', C.CFUNCTYPE(None, C.c_void_p, C.c_int))]
class Dll:
    def __init__(s, path=NEW):
        d = s.d = C.CDLL(os.path.abspath(path))
        for n in ('csri_renderer_default', 'csri_renderer_next', 'csri_renderer_byname', 'csri_open_mem', 'csri_open_file'): getattr(d, n).restype = C.c_void_p
        d.csri_renderer_info.restype = C.POINTER(Info)
        d.csri_renderer_info.argtypes = d.csri_renderer_next.argtypes = [C.c_void_p]
        d.csri_renderer_byname.argtypes = [C.c_char_p, C.c_char_p]
        d.csri_open_mem.argtypes = [C.c_void_p, C.c_char_p, C.c_size_t, C.c_void_p]
        d.csri_open_file.argtypes = [C.c_void_p, C.c_char_p, C.c_void_p]
        d.csri_request_fmt.argtypes = [C.c_void_p, C.POINTER(Fmt)]
        d.csri_render.argtypes = [C.c_void_p, C.POINTER(Frame), C.c_double]
        d.csri_render.restype = None
        d.csri_close.argtypes = [C.c_void_p]; d.csri_close.restype = None
        d.csri_query_ext.argtypes = [C.c_void_p, C.c_char_p]; d.csri_query_ext.restype = C.POINTER(Stream)
    def names(s):
        r, p = [], s.d.csri_renderer_default()
        while p and len(r) < 9:
            i = s.d.csri_renderer_info(p).contents
            r.append((i.name.decode(), i.specific.decode(), i.longname.decode())); p = s.d.csri_renderer_next(p)
        return r
    def open(s, script, renderer=None, w=1280, h=720):
        return Script(s, script, renderer, w, h)
    def stream(s, header, renderer=None, w=1280, h=720):
        """a script of which only the header is given: its lines come with push()"""
        return Script(s, header, renderer, w, h, True)
def alike(a, b):
    """the same frame. Where the GPU draws (VSFILTERMOD_CANVAS_BACKEND=vulkan), two scripts that are open at once may be drawn by different sides, the GPU and the processor, whose glows and rays may be one level apart; everywhere else the frames are equal to the last bit"""
    if os.environ.get('VSFILTERMOD_CANVAS_BACKEND', '').lower() != 'vulkan': return np.array_equal(a, b)
    return a.shape == b.shape and int(np.abs(a.astype(np.int16) - b).max()) <= 1
class Script:
    def __init__(s, dll, script, renderer, w, h, stream=False):
        s.d = dll.d; s.w, s.h = w, h
        if renderer is None:
            renderer = os.environ.get('VSFILTERMOD_RENDERER')
        r = s.d.csri_renderer_byname(renderer.encode(), None) if renderer else s.d.csri_renderer_default()
        assert r, 'no renderer ' + str(renderer)
        if stream: s.x = s.d.csri_query_ext(r, b'csri.stream.ass').contents; s.p = s.x.init(r, script, len(script), None)
        else: s.p = s.d.csri_open_mem(r, script, len(script), None) if isinstance(script, bytes) else s.d.csri_open_file(r, script.encode(), None)
        assert s.p, 'cannot open'
        assert s.d.csri_request_fmt(s.p, Fmt(0x102, w, h)) == 0, 'format'
    def draw(s, t, back=(64, 48, 32)):
        a = np.empty((s.h, s.w, 4), np.uint8); a[:] = (*back, 255)
        f = Frame(0x102); f.planes[0] = a.ctypes.data; f.strides[0] = s.w * 4
        s.d.csri_render(s.p, C.byref(f), t)
        return a
    def push(s, packet, start, end):
        """one line as Matroska holds it, "ReadOrder,Layer,Style,Name,MarginL,MarginR,MarginV,Effect,Text", with its times in seconds"""
        s.x.push(s.p, packet, len(packet), start, end)
    def discard(s, all=True): s.x.discard(s.p, int(all))
    def close(s): s.d.csri_close(s.p)
