"""t_player.py: pictures played through the filter that players use. What its picture options make of the frame: a width that 32 divides, 16:9 and
4:3, twice the size; the video in its place, black around it, and the subtitles over all of the frame. And DVD subtitles,
from .idx and .sub files and from the video's own file, with "Only show forced subtitles" on and off, before and while they play."""
import os, shutil, struct, sys, tempfile
import numpy as np
from player import Player, Settings

bad = done = 0
def check(ok, what):
    global bad, done
    done += 1; bad += not ok; print('ok ' if ok else 'BAD', what)

# ---- the picture options
def planes(form, w, h):
    """each plane of a picture: its columns, its rows, the bytes of a column, the pixels a column is wide and a row high, and black"""
    if form == 'YV12': return [(w, h, 1, 1, 1, b'\x10')] + [(w // 2, h // 2, 1, 2, 2, b'\x80')] * 2
    if form == 'NV12': return [(w, h, 1, 1, 1, b'\x10'), (w // 2, h // 2, 2, 2, 2, b'\x80\x80')]
    if form == 'P010': return [(w, h, 2, 1, 1, b'\x00\x10'), (w // 2, h // 2, 4, 2, 2, b'\x00\x80\x00\x80')]
    if form == 'YUY2': return [(w // 2, h, 4, 2, 1, b'\x10\x80\x10\x80')]
    return [(w, h, int(form[3:]) // 8, 1, 1, bytes(int(form[3:]) // 8))]
def split(form, data, w, h):
    a = np.frombuffer(data, np.uint8); r = []; at = 0
    for pw, ph, size, *_ in planes(form, w, h): r.append(a[at:at + pw * ph * size].reshape(ph, pw, size)); at += pw * ph * size
    return r
def larger(form, data, w, h, W, H):
    """the picture as it has to be on a frame of W x H: in its middle, black around it, every plane in the same place; cut above and below if H is less than h"""
    left, top, cut = (W - w) // 2 // 2 * 2, max(H - h, 0) // 2 // 2 * 2, max(h - H, 0) // 2 // 2 * 2; r = []
    for old, (pw, ph, size, wide, high, black) in zip(split(form, data, w, h), planes(form, W, H)):
        new = np.empty((ph, pw, size), np.uint8); new[:] = np.frombuffer(black, np.uint8); x, y = left // wide, top // high; old = old[cut // high:cut // high + ph]; new[y:y + old.shape[0], x:x + old.shape[1]] = old; r.append(new)
    return r
FORMS = ('YV12', 'NV12', 'P010', 'YUY2', 'RGB32', 'RGB24')
def size_of(form, w, h): return w * h * dict(YV12=3, NV12=3, P010=6, YUY2=4, RGB32=8, RGB24=6)[form] // 2
def noise(form, w, h): return np.random.default_rng(w).integers(1, 256, size_of(form, w, h), dtype=np.uint8).tobytes()
def rows(p, form, planes): return [g[::-1] for g in planes] if form[:3] == 'RGB' and p.outH < 0 else planes  # (rows of RGB begin at the lower end, unless the height is below 0)

def borders():
    for form in FORMS:
        for name, option, sizes, frame in (('a width that 32 divides', dict(wide=1), [(640 - m, 360) for m in range(0, 32, 4 if form == 'RGB24' else 2)], lambda w, h: (640, 360)),   # (the rows of RGB24 are whole DWORDs only then)
                                           ('16:9', dict(high=1), [(640, 272), (640, 360), (640, 480)], lambda w, h: (w, max(h, 360))), ('4:3', dict(high=2), [(640, 356), (640, 480)], lambda w, h: (640, 480)),
                                           ('cut to 16:9', dict(high=0x81), [(640, 480), (640, 368), (640, 272)], lambda w, h: (640, 360))):
            wrong = []
            for w, h in sizes:
                p = Player(form, w, h, before=lambda q: q.extend(**option)); p.play(); data = noise(form, w, h); p.frame(data[::-1], 0); out = p.frame(data, 1); W, H = frame(w, h)
                if (p.outW, abs(p.outH)) != (W, H): wrong.append('%dx%d: on %dx%d' % (w, h, p.outW, p.outH)); continue
                if p.shown not in ((0, 0, 0, 0), (0, 0, W, H)): wrong.append('%dx%d: %s of the frame is to be seen' % (w, h, p.shown))
                n = sum(int((a != b).any(2).sum()) for a, b in zip(larger(form, data, w, h, W, H), rows(p, form, split(form, out, W, H))))
                if n: wrong.append('%dx%d: %d places' % (w, h, n))
            check(not wrong, '%s, %s: the picture is in its place, black around it%s' % (form, name, ''.join('; ' + s for s in wrong)))
        # twice the size: four quarters of one colour each stay that, but for their edges
        w, h = 320, 240; data = b''.join(np.repeat(np.repeat(np.random.default_rng(3).integers(40, 200, (2, 2, size), dtype=np.uint8)[..., [0, 1, 0, 3] if form == 'YUY2' else slice(None)], ph // 2, 0), pw // 2, 1).tobytes() for pw, ph, size, *_ in planes(form, w, h))
        p = Player(form, w, h, before=lambda q: q.extend(twice=1)); p.play(); out = p.frame(data, 1); off = 1
        if (p.outW, abs(p.outH)) == (2 * w, 2 * h): off = max((np.abs(a.repeat(2, 0).repeat(2, 1).astype(int) - b) > 1).mean() for a, b in zip(split(form, data, w, h), rows(p, form, split(form, out, 2 * w, 2 * h))))
        check(off < .03, '%s: a small picture, asked to be doubled: %dx%d, %.1f%% of it other than expected' % (form, p.outW, abs(p.outH), 100 * off))

SCRIPT = ('[Script Info]\nScriptType: v4.00+\nPlayResX: %d\nPlayResY: %d\n\n[V4+ Styles]\nFormat: Name, Fontname, Fontsize, PrimaryColour, SecondaryColour, OutlineColour, BackColour, Bold, Italic, Underline, StrikeOut, ScaleX, ScaleY, Spacing, Angle, BorderStyle, '
          'Outline, Shadow, Alignment, MarginL, MarginR, MarginV, Encoding\nStyle: A,Arial,20,&H00FFFFFF,&H00FFFFFF,&H00FFFFFF,&H00FFFFFF,0,0,0,0,100,100,0,0,1,0,0,7,0,0,0,1\n\n[Events]\nFormat: Layer, Start, End, Style, Name, MarginL, MarginR, MarginV, Effect, Text\n'
          'Dialogue: 0,0:00:00.00,0:00:09.00,A,,0,0,0,,{\\an7\\pos(%d,%d)\\p1}m 0 0 l 100 0 100 40 0 40\n')
def untouched():
    """as the filter is when nothing was ever set: a picture goes through as it is, a small one too"""
    for form in FORMS:
        r = []
        for w, h in ((320, 240), (384, 288), (640, 360)):
            p = Player(form, w, h, before=lambda q: None); p.play(); data = noise(form, w, h); out = p.frame(data, 1); r.append((p.outW, abs(p.outH)) == (w, h) and all((a == b).all() for a, b in zip(split(form, data, w, h), rows(p, form, split(form, out, w, h)))))
        check(all(r), '%s, nothing set: pictures of three sizes go through as they are' % form)
def placed(home):
    """a box at the script's lower right, under every option: a script is laid over all of the frame"""
    for form in ('YV12', 'RGB32'):
        for name, option, w, h, (W, H) in (('no option', {}, 400, 240, (400, 240)), ('no option, a small picture', {}, 320, 240, (320, 240)), ('a width that 32 divides', dict(wide=1), 398, 240, (416, 240)),
                                              ('16:9', dict(high=1), 640, 272, (640, 360)), ('4:3', dict(high=2), 640, 360, (640, 480)), ('twice the size', dict(twice=1), 400, 240, (800, 480))):
            with open(os.path.join(home, 'film.ass'), 'w') as f: f.write(SCRIPT % (w, h, w - 150, h - 60))
            p = Player(form, w, h, os.path.join(home, 'film.mkv'), before=lambda q: q.extend(**option)); p.play(); out = p.frame(bytes([60]) * size_of(form, w, h), 1)
            a = rows(p, form, split(form, out, p.outW, abs(p.outH)))[0][::-1 if form == 'RGB32' else 1, :, 0] > 150; x, y = np.nonzero(a.any(0))[0], np.nonzero(a.any(1))[0]
            got = (int(x[0]), int(y[0]), int(x[-1]) + 1, int(y[-1]) + 1) if len(x) else None; want = tuple(round(v) for v in ((w - 150) * W / w, (h - 60) * H / h, (w - 50) * W / w, (h - 20) * H / h))
            check((p.outW, abs(p.outH)) == (W, H) and got is not None and max(abs(a - b) for a, b in zip(got, want)) <= 1, '%s, %s: a box of the script at %s on %dx%d (expected %s)' % (form, name, got, p.outW, abs(p.outH), want))

# ---- subtitles from a DVD
def picture(x, y, w, h, colour, forced):
    """a packet of a DVD: one box of a colour of the palette, seen for 2 seconds"""
    line = struct.pack('>H', 1); data = line * h; box = [x >> 4, (x & 15) << 4 | (x + w - 1) >> 8, (x + w - 1) & 255, y >> 4, (y & 15) << 4 | (y + h - 1) >> 8, (y + h - 1) & 255]
    at = 4 + len(data); first = bytes([0, 0]) + b'%b' + bytes([0 if forced else 1, 3, 0, colour << 4, 4, 0, 0xf0, 5] + box + [6]) + struct.pack('>HH', 4, 4 + h // 2 * 2) + b'\xff'
    end = at + len(first); first = first.replace(b'%b', struct.pack('>H', end)); data += first + struct.pack('>HH', 2 * 90000 // 1024, end) + b'\x02\xff'
    data += bytes(2 + len(data) % 2); return struct.pack('>HH', 4 + len(data), at) + data
HEADER = 'size: 640x360\npalette: ' + ', '.join('%06x' % c for c in (0, 0xffffff, 0xff0000, 0x00ff00) + (0,) * 12) + '\n'
TRACK = [(1, 1, False), (4, 2, True), (7, 3, False), (10, 1, True)]        # seconds, colour, forced
def files(home, forced=None):
    """the same track as an .idx and a .sub"""
    sub, idx = b'', '# VobSub index file, v7 (do not modify this line!)\n' + HEADER + ('' if forced is None else 'forced subs: %s\n' % forced) + 'langidx: 0\nid: en, index: 0\n'
    for t, colour, f in TRACK:
        idx += 'timestamp: 00:00:%02d:000, filepos: %09x\n' % (t, len(sub)); packet = picture(100, 200, 200, 40, colour, f)
        sector = b'\x00\x00\x01\xba' + bytes(10) + b'\x00\x00\x01\xbd' + struct.pack('>H', 9 + len(packet)) + bytes([0x81, 0x80, 5, 0x21, 0, 1, 0, 1, 0x20]) + packet; sub += sector.ljust(2048, b'\0')
    for name, data in (('film.idx', idx.encode()), ('film.sub', sub)):
        with open(os.path.join(home, name), 'wb') as f: f.write(data)
    return os.path.join(home, 'film.mkv')

GREY = bytes([90, 90, 90, 0]) * (640 * 360)
def seen(p):
    """which pictures of the track are on the frames"""
    r = []
    for t, _, _ in TRACK:
        out = p.frame(GREY, t + .5); a = np.frombuffer(out, np.uint8).reshape(360, 640, 4)[..., :3]; n = int((a != 90).any(2).sum())
        assert n == 0 or 7500 < n < 8900, n; r.append(n > 0)
    return r
ALL, FORCED = [True] * 4, [f for _, _, f in TRACK]

def dvd(home):
    home = os.path.join(home, 'dvd'); os.mkdir(home)
    def start(kind, forced=None, on=False):
        if kind == 'with the video':
            p = Player('RGB32', 640, 360); p.forced(on); p.dvd(HEADER + ('' if forced is None else 'forced subs: %s\n' % forced)); p.play()
            for t, colour, f in TRACK: p.packet(picture(100, 200, 200, 40, colour, f), t, t + 2)
        else: p = Player('RGB32', 640, 360, files(home, forced), before=lambda q: (q.extend(), q.forced(on))); p.play()
        return p
    for kind in ('from files', 'with the video'):
        p = start(kind); check(seen(p) == ALL, 'DVD subtitles %s: all are shown' % kind)
        p.forced(True); check(seen(p) == FORCED, 'DVD subtitles %s: the forced ones alone, once that is chosen' % kind)
        p.forced(False); check(seen(p) == ALL, 'DVD subtitles %s: all, once it is taken back' % kind)
        check(seen(start(kind, on=True)) == FORCED, 'DVD subtitles %s: the forced ones alone, chosen before they are opened' % kind)
        check(seen(start(kind, 'ON')) == FORCED, 'DVD subtitles %s: the forced ones alone, as their own header says' % kind)
        check(seen(start(kind, 'OFF')) == ALL, 'DVD subtitles %s: all, as their own header says' % kind)

home = tempfile.mkdtemp(prefix='vsfm_t_player_')
own = Settings({('General', 'RenderAhead'): 0})
try: untouched(); borders(); placed(home); dvd(home)
finally:
    own.remove(); shutil.rmtree(home, ignore_errors=True)
    print('WRONG: %d' % bad); sys.stdout.flush()
    if sys.exc_info()[0]:
        import traceback; traceback.print_exc(); sys.stderr.flush(); bad += 1
    os._exit(1 if bad or not done else 0)                       # (the filters' own threads still run)
