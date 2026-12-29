"""t_reload_pictures.py: a script whose drawing is filled with a picture is saved again and again while a film plays through the filter for
players. Each time the picture that the script names now is shown, and the ones it named before are let go: the memory does not grow."""
import ctypes as C, os, shutil, sys, tempfile, time, traceback
import numpy as np
from head import head
from player import Player, Settings

W, H, SIZE, SAVES = 640, 360, 2000, 7
COLOURS = [(230, 40, 40), (40, 230, 40), (40, 40, 230)]


class Counters(C.Structure):
    _fields_ = [('cb', C.c_uint32), ('faults', C.c_uint32)] + [(n, C.c_size_t) for n in ('peak', 'set', 'pp', 'p', 'npp', 'np', 'file', 'peakfile', 'private')]


def megabytes():
    c = Counters()
    c.cb = C.sizeof(c)
    k = C.WinDLL('kernel32')
    k.GetCurrentProcess.restype = C.c_void_p
    C.WinDLL('psapi').GetProcessMemoryInfo(C.c_void_p(k.GetCurrentProcess()), C.byref(c), c.cb)
    return c.private / 2 ** 20


def png(colour):
    import struct, zlib
    part = lambda kind, data: struct.pack('>I', len(data)) + kind + data + struct.pack('>I', zlib.crc32(kind + data))
    rows = zlib.compress((b'\0' + bytes(colour) * SIZE) * SIZE, 1)
    return b'\x89PNG\r\n\x1a\n' + part(b'IHDR', struct.pack('>IIBBBBB', SIZE, SIZE, 8, 2, 0, 0, 0)) + part(b'IDAT', rows) + part(b'IEND', b'')


def script(i):
    return (head(W, H, '') + 'Dialogue: 0,0:00:00.00,0:10:00.00,Bare,,0,0,0,,{\\an5\\pos(320,180)\\p1\\1img(p%d.png)}m 0 0 l 400 0 400 200 0 200\n' % i).encode('utf-8-sig')


bad, home, settings, t = 0, tempfile.mkdtemp(prefix='vsfm_t_pictures_'), None, 0.0
try:
    for i, c in enumerate(COLOURS):
        with open(os.path.join(home, 'p%d.png' % i), 'wb') as f: f.write(png(c))
    path = os.path.join(home, 'film.ass')
    with open(path, 'wb') as f: f.write(script(0))
    settings = Settings({})
    p = Player('RGB32', W, H, os.path.join(home, 'film.mkv'))
    p.play()

    def shown():
        """the middle of the next frame. Drawn ahead, it comes from a thread of its own, a moment later"""
        global t
        t += 1 / 24
        p.frame(bytes(W * H * 4), t)
        late = time.time() + 5
        while p.out is None and time.time() < late: time.sleep(.002)
        out = p.out
        return out and tuple(int(v) for v in np.frombuffer(out, np.uint8).reshape(H, W, 4)[H // 2, W // 2, 2::-1])
    used = []
    for save in range(SAVES):
        i = save % 3
        if save:
            time.sleep(1.2)                                     # (the time of a file is compared in whole seconds)
            with open(path + '.tmp', 'wb') as f: f.write(script(i))
            for _ in range(200):
                try: os.replace(path + '.tmp', path); break
                except PermissionError: time.sleep(.01)         # (the filter is reading it)
        end, seen = time.time() + 20, None
        while seen != COLOURS[i] and time.time() < end:
            seen = shown() or seen
            time.sleep(.005)
        ok = seen == COLOURS[i]
        bad += not ok
        for _ in range(20): shown()
        used.append(megabytes())
        print('%s save %d: the drawing is %s, %s expected' % ('ok ' if ok else 'BAD', save, seen, COLOURS[i]))
    grown = min(used[-2:]) - max(used[1:3])
    ok = grown < SIZE * SIZE * 4 / 2 ** 20 * 2
    bad += not ok
    print('%s memory: %.0f MB more after %d saves than after 2' % ('ok ' if ok else 'BAD', grown, SAVES - 1))
except Exception:
    traceback.print_exc()
    bad += 1
finally:
    if settings: settings.remove()
    print('WRONG: %d' % bad); sys.stdout.flush(); shutil.rmtree(home, ignore_errors=True)
    os._exit(1 if bad else 0)                                   # (the filter's own threads still run)
