r"""t_libass_vmod.py: the renderer libass-vmod, which has its letters from libass and everything else from this filter. Its tags have to be
the filter's own: each scene of t_tags.py, with a drawing in place of the words, is the same picture as the default renderer's,
and with the words the tag is seen. Words themselves may lie a little differently; they must be there, at the same place and as large."""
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
print('WRONG: %d' % bad)
