"""t_middle.py: what fills a word (\1noise and \mask with screen 0, \1img, bx by of a made tag) stays where it is on the word when
that lies between two pixels, and the pattern stays at the word's middle when it grows and turns. By how much the fill of
one picture lies beside that of another is worked out from the two pictures."""
import os, struct, tempfile, zlib, numpy as np
from csri import Dll
from head import head, T
d = Dll(); bad = 0; W, H = 400, 240; CX, CY = 200, 120
def say(name, v, most):
    global bad
    ok = v <= most; bad += not ok; print('%s %s: %.3f (at most %.3f)' % ('ok ' if ok else 'BAD', name, v, most))
WAVE = '0.5 + 0.35 * sin(bx * 11.25) * cos(by * 11.25)'
TAG = T('on fill', 'out = rgba(%s, %s, %s, 1)' % (WAVE, WAVE, WAVE))
png = os.path.join(tempfile.gettempdir(), 'vsfm_t_middle_%d.png' % os.getpid()).replace('\\', '/')
y, x = np.mgrid[0:64, 0:64]; g = (128 + 90 * np.sin(x * np.pi / 16) * np.cos(y * np.pi / 16)).astype(np.uint8)
def chunk(n, b): return struct.pack('>I', len(b)) + n + b + struct.pack('>I', zlib.crc32(n + b))
with open(png, 'wb') as f:
    f.write(b'\x89PNG\r\n\x1a\n' + chunk(b'IHDR', struct.pack('>IIBBBBB', 64, 64, 8, 2, 0, 0, 0))
            + chunk(b'IDAT', zlib.compress(b''.join(b'\0' + np.repeat(r, 3).tobytes() for r in g))) + chunk(b'IEND', b''))
def draw(tags, w=240, h=150):
    s = d.open((head(W, H, TAG) + 'Dialogue: 0,0:00:00.00,0:00:05.00,Default,,0,0,0,,{\\an5\\bord0\\shad0\\1c&HFFFFFF&%s\\p1}m 0 0 l %d 0 %d %d 0 %d\n' % (tags, w, w, h, h)).encode('utf-8-sig'), None, W, H)
    a = s.draw(1.0, (0, 0, 0))[..., 1].astype(float); s.close(); return a
Y, X = np.mgrid[CY - 28:CY + 28, CX - 45:CX + 45]
def beside(P, Q):
    """how far to the right and down Q's fill lies, seen from P's, pixels"""
    def at(x, y):
        i = np.floor(x).astype(int); j = np.floor(y).astype(int); a = x - i; b = y - j
        return (P[j, i] * (1 - a) + P[j, i + 1] * a) * (1 - b) + (P[j + 1, i] * (1 - a) + P[j + 1, i + 1] * a) * b
    off = lambda p: (at(X - p[0], Y - p[1]) - Q[Y, X]).ravel()
    p = np.zeros(2)
    for _ in range(20):
        J = np.stack([off(p + e) - off(p - e) for e in (np.array([.5, 0]), np.array([0, .5]))], 1)
        p = p - np.clip(np.linalg.lstsq(J, off(p), rcond=None)[0], -1, 1)
    return p
NOISE = '\\1noise(44,0,1,3,0,1,0)'; MASK = '\\mask(0,1,1,44,0,1,3,0,0,0,100,0,0,0)'
try:
    for name, fill in (('\\1noise', NOISE), ('\\mask', MASK), ('\\1img', '\\1img(%s)' % png), ('bx by of a made tag', '\\~my~a()')):
        P = draw('\\pos(200,120)' + fill); assert P[Y, X].std() > 15, 'the fill is flat: ' + name
        for way, dx, dy in (('down', 0, 1), ('to the right', 1, 0), ('both ways', 1, 1)):
            say('%s, moved %s by eighths of a pixel' % (name, way), max(np.abs(beside(P, draw('\\pos(%.3f,%.3f)%s' % (200 + dx * k / 8, 120 + dy * k / 8, fill))) - np.array([dx, dy]) * k / 8).max() for k in range(1, 9)), 0.05)
finally: os.remove(png)
for name, fill in (('\\1noise', NOISE), ('\\mask', MASK)):
    P = draw('\\pos(200,120)' + fill)
    for what, tags in (('grows', ['\\fscx%.1f\\fscy%.1f' % (70 + 2.3 * k, 70 + 1.7 * k) for k in range(16)]), ('turns', ['\\frz%.1f' % (3.1 * k) for k in range(16)]), ('grows and turns', ['\\fscx%.1f\\fscy%.1f\\frz%.1f' % (90 + 3 * k, 90 + 3 * k, 2.3 * k) for k in range(16)]),
                       ('gets a blur', ['\\blur%.1f' % (.7 * k) for k in range(8)]), ('gets a border', ['\\bord%.1f' % (.7 * k) for k in range(8)])):
        say('%s on a word that %s' % (name, what), max(np.abs(beside(P, draw('\\pos(200,120)' + t + fill))).max() for t in tags), 0.13)
print('WRONG: %d' % bad)
