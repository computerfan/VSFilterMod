"""t_reload.py: the filter for players reads a script again when its file changes, and keeps the one it has while the file cannot be
read. The filter's object is made straight from the DLL, as a player makes it: none is needed, and nothing is registered."""
import ctypes as C, os, shutil, sys, tempfile, time, uuid
from csri import NEW

class Guid(C.Structure): _fields_ = [('b', C.c_ubyte * 16)]
def guid(s): return C.byref(Guid((C.c_ubyte * 16)(*uuid.UUID(s).bytes_le)))
def call(p, i, *a, types=()):
    v = C.cast(C.cast(p, C.POINTER(C.c_void_p))[0], C.POINTER(C.c_void_p))[i]
    return C.WINFUNCTYPE(C.c_long, C.c_void_p, *types)(v)(p, *a) & 0xffffffff
C.OleDLL('ole32').CoInitializeEx(None, 0)
dll = C.WinDLL(os.path.abspath(NEW)); factory = C.c_void_p(); P = C.c_void_p
assert not dll.DllGetClassObject(guid('9852A670-F845-491b-9BE6-EBD841B8A613'), guid('00000001-0000-0000-C000-000000000046'), C.byref(factory))   # VSFilterMod, IClassFactory
class Filter:
    def __init__(s): s.p = P(); assert not call(factory, 3, None, guid('EBE1FB08-3957-47ca-AF13-5827E5442E56'), C.byref(s.p), types=(P, P, P))   # IDirectVobSub
    def open(s, film): return call(s.p, 4, film, types=(C.c_wchar_p,))            # put_FileName: finds the scripts beside the film
    def scripts(s): n = C.c_int(-1); call(s.p, 5, C.byref(n), types=(P,)); return n.value   # get_LanguageCount
def srt(n): return ''.join('%d\n00:00:%02d,000 --> 00:00:%02d,500\nline\n\n' % (i + 1, i, i) for i in range(n))
HALF = 'half a file\n'
def write(p, s):
    with open(p, 'w') as f: f.write(s)
def rename(p, s): write(p + '.tmp', s); os.replace(p + '.tmp', p)

bad = 0; home = tempfile.mkdtemp(prefix='vsfm_t_reload_'); jobs = []
try:
    # every way of saving has a film and a filter of its own, so that they wait together
    for name, save in (('saved in place', write), ('saved under another name and renamed', rename)):
        for scripts in (1, 2):
            d = os.path.join(home, '%d%d' % (len(jobs), scripts)); os.mkdir(d); files = [os.path.join(d, n) for n in ('film.srt', 'film.en.srt')[:scripts]]
            for p in files: write(p, srt(3))
            f = Filter(); hr = f.open(os.path.join(d, 'film.mkv')); jobs.append((name, save, files, f)); n = f.scripts(); ok = not hr and n == scripts; bad += not ok
            print('%s opened: %d of %d scripts' % ('ok ' if ok else 'BAD', n, scripts))
    def step(what, text, want):
        """changes the first script of every film, and waits until the filters have looked"""
        global bad
        time.sleep(1.2)                                         # (the time of a file is compared in whole seconds)
        for _, save, files, _ in jobs: save(files[0], text)
        time.sleep(2.5)
        for name, _, files, f in jobs: n, w = f.scripts(), want(len(files)); ok = n == w; bad += not ok; print('%s %s, %s: %d scripts, %d expected' % ('ok ' if ok else 'BAD', what, name, n, w))
    step('a file that cannot be read', HALF, lambda n: n); step('again', HALF + HALF, lambda n: n); step('a good one after it', srt(4), lambda n: n); step('an empty one', '', lambda n: n)
    # the filter does read them: when the other script is gone and this one good, one is left
    for _, _, files, _ in jobs:
        for p in files[1:]: os.remove(p)
    step('a good one, and the other script is gone', srt(5), lambda n: 1)
finally:
    print('WRONG: %d' % bad); sys.stdout.flush(); shutil.rmtree(home, ignore_errors=True)
    os._exit(1 if bad or len(jobs) < 4 else 0)                  # (the filters' own threads still run)
