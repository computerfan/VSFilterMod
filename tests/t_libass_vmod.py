r"""t_libass_vmod.py: the renderer libass-vmod, which has its letters from libass and everything else from this filter. Its tags have to be
the filter's own: each scene of t_tags.py, with a drawing in place of the words, is the same picture as the default renderer's,
and with the words the tag is seen. Words themselves may lie a little differently; they must be there, at the same place and as large.
A font that GDI does not have is replaced by the one that Windows takes in its place, as in the default renderer."""
import ctypes as C
import re
import numpy as np
from csri import Dll
from head import head
from t_tags import SHOWN, W, H, FORE

NAME = 'libass-vmod_textsub'
SHAPE = r'{\p1}m 0 0 l 150 0 150 30 90 30 90 90 b 60 90 30 60 0 90{\p0}'
LETTERS = ('b', 'i', 'fn')   # of the letters alone: a drawing knows nothing of them
dll, bad, shown = Dll(), 0, 0


def say(ok, name, what):
    global bad
    bad += not ok
    print('%s %s: %s' % ('ok ' if ok else 'BAD', name, what))


def picture(lines, tag, renderer):
    body = ''.join('Dialogue: 0,0:00:01.00,0:00:05.00,Bare,,0,0,0,,%s\n' % l for l in lines.replace('@', tag).split('|'))
    s = dll.open((head(W, H, '') + body).encode('utf-8-sig'), renderer, W, H)
    frame = s.draw(2.2)
    s.close()
    return frame


def box(frame):
    on = np.abs(frame[..., :3].astype(int) - (64, 48, 32)).max(-1) > 60
    x, y = np.flatnonzero(on.any(0)), np.flatnonzero(on.any(1))
    return (int(x[0]), int(y[0]), int(x[-1]), int(y[-1])) if len(x) else (0, 0, 0, 0)


names = [n[0] for n in dll.names()]
say(names[0].endswith('vsfiltermod_textsub'), 'CSRI', 'the default renderer is %s' % names[0])
say({'libass_textsub', NAME} <= set(names), 'CSRI', 'the others are %s' % ', '.join(names[1:]))
for name, scene in SHOWN.items():
    if scene is None:
        continue
    value, lines = scene
    tag = r'\%s(%s)' % (name, value.strip('&H') if re.fullmatch('&H[0-9A-Fa-f]+&', value) else value)
    changed = int((picture(lines, '', NAME) != picture(lines, tag, NAME)).any(-1).sum())
    say(changed > 0, '\\' + name, 'seen on words, %d pixels are its own' % changed)
    if name in LETTERS or r'\p1' in lines or name == 'p':
        shapes = lines if name not in LETTERS else None
    else:
        shapes = re.sub(r'\b(Words|WWWW|more)\b', lambda m: SHAPE, lines)
    if shapes:
        a, b = picture(shapes, tag, None), picture(shapes, tag, NAME)
        shown += bool((a[..., :3] != a[0, 0, :3]).any())
        say((a == b).all(), '\\' + name, 'on a drawing the picture of the default renderer, %d pixels of it other' % int((a != b).any(-1).sum()))
say(shown > 110, 'drawings', '%d scenes show something' % shown)
for text in ('Words', 'jumping fox', 'AVATAR 1234', 'Ünïcödé'):
    line = FORE.replace('Words', text)
    a, b = (box(picture(line, r'\bord3\shad4', r)) for r in (None, NAME))
    say(b[2] - b[0] > 60 and max(abs(p - q) for p, q in zip(a, b)) <= 3, text, 'the letters are at %s, those of the default renderer at %s' % (b, a))


# Fonts that GDI does not have by the name asked for: it takes another in their place, by the style's character set
class Guid(C.Structure):
    _fields_ = [('a', C.c_uint32), ('b', C.c_uint16), ('c', C.c_uint16), ('d', C.c_ubyte * 8)]


class LogFont(C.Structure):
    _fields_ = [(n, C.c_long) for n in ('height', 'width', 'turn', 'slope', 'weight')] + [(n, C.c_ubyte) for n in (
        'italic', 'underline', 'strike', 'charset', 'out', 'clip', 'quality', 'pitch')] + [('face', C.c_wchar * 32)]


PTR, UINT, gdi = C.c_void_p, C.c_uint32, C.WinDLL('gdi32')
EACH = C.WINFUNCTYPE(C.c_int, PTR, PTR, UINT, C.c_ssize_t)
gdi.CreateCompatibleDC.restype = gdi.CreateFontIndirectW.restype = gdi.SelectObject.restype = PTR
gdi.SelectObject.argtypes, gdi.DeleteObject.argtypes = (PTR, PTR), (PTR,)
gdi.GetTextFaceW.argtypes, gdi.EnumFontFamiliesW.argtypes = (PTR, C.c_int, C.c_wchar_p), (PTR, C.c_wchar_p, EACH, C.c_ssize_t)
dc = gdi.CreateCompatibleDC(None)


def listed(name):
    """whether GDI has a font of this name"""
    seen = []
    gdi.EnumFontFamiliesW(dc, name, EACH(lambda *a: seen.append(1) or 0), 0)
    return bool(seen)


def stand_in(name, charset):
    """the font that GDI takes"""
    f = LogFont(height=64, weight=400, out=4, quality=4, charset=charset, face=name)
    font = gdi.CreateFontIndirectW(C.byref(f))
    was, text = gdi.SelectObject(dc, font), C.create_unicode_buffer(32)
    gdi.GetTextFaceW(dc, 32, text)
    gdi.SelectObject(dc, was)
    gdi.DeleteObject(font)
    return text.value


def families():
    """the names of all families, as DirectWrite has them"""
    def call(p, n, types, *a):
        return C.WINFUNCTYPE(C.c_long, PTR, *types)(C.cast(p, C.POINTER(C.POINTER(PTR)))[0][n])(p, *a)
    out, factory, fonts = [], PTR(), PTR()
    kind = Guid(0xb859ee5a, 0xd838, 0x4b5b, (C.c_ubyte * 8)(0xa2, 0xe8, 0x1a, 0xdc, 0x7d, 0x93, 0xdb, 0x48))
    if C.WinDLL('dwrite').DWriteCreateFactory(0, C.byref(kind), C.byref(factory)) or call(factory, 3, (PTR, C.c_int), C.byref(fonts), 0):
        return out
    for i in range(call(fonts, 3, ())):
        family, names, size = PTR(), PTR(), UINT()
        if call(fonts, 4, (UINT, PTR), i, C.byref(family)):
            continue
        call(family, 6, (PTR,), C.byref(names))
        for k in range(call(names, 3, ())):
            call(names, 7, (UINT, PTR), k, C.byref(size))
            text = C.create_unicode_buffer(size.value + 1)
            call(names, 8, (UINT, C.c_wchar_p, UINT), k, text, size.value + 1)
            out.append(text.value)
        call(names, 2, ())
        call(family, 2, ())
    return out


LINE = r'Dialogue: 0,0:00:01.00,0:00:05.00,S,,0,0,0,,{\an5\pos(320,180)}Quick 1234'
STYLE = 'Style: S,%s,60,&H00FFFFFF,&H00FFFFFF,&H00000000,&H00000000,0,0,0,0,100,100,0,0,1,0,0,5,0,0,0,%d\n'


def written(font, charset, renderer):
    top, events = head(W, H, '').split('[Events]')
    s = dll.open((top.rstrip('\n') + '\n' + STYLE % (font, charset) + '\n[Events]' + events + LINE + '\n').encode('utf-8-sig'), renderer, W, H)
    frame = s.draw(2.2)
    s.close()
    return frame


# (names that only DirectWrite has are a kind of their own: a few of them, where this PC has any)
alone = [n for n in families() if 0 < len(n) < 32 and ',' not in n and not listed(n)]
say(not listed('No Font of This Name'), 'fonts', 'GDI has no font of a made-up name; %d names are known to DirectWrite alone' % len(alone))
for name in ['No Font of This Name'] + alone[::max(1, len(alone) // 4)][:4]:
    for charset in (1, 128, 134):
        other = stand_in(name, charset)
        a, b, c = written(name, charset, NAME), written(other, charset, NAME), written(name, charset, None)
        say((a == b).all(), ascii(name), 'character set %d: written in %s, as Windows does' % (charset, ascii(other)))
        p, q = box(a), box(c)
        say(q[2] - q[0] > 60 and max(abs(m - n) for m, n in zip(p, q)) <= 3, ascii(name), 'character set %d: the letters are at %s, those of the default renderer at %s' % (charset, p, q))
print('WRONG: %d' % bad)
