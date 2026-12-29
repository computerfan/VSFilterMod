"""Test one scene for every active row in the VSFilterMod tag table."""
from pathlib import Path
import re
import struct
import zlib

from head import head
from t_tags import FORE, SHOWN, SUNG, W, H, rows


def scenes(png):
    extra = {
        'curve': (r'{\an5\pos(320,135)\t(0,3000,\fs35@)}Words', r'\~vmoe~curve(1-(1-p)^2)'),
        'fe': (FORE, r'\fe1'),
        'vert': (r'{\an5\pos(320,135)\fs48@}ABCD', r'\vert2'),
        'hdr': (FORE, r'\hdr800'),
    }
    for n, line in zip('1234', [FORE, SUNG, FORE.replace('@', r'\bord12@'), FORE.replace('@', r'\shad16@')]):
        extra[n+'img'] = (line, '\\' + n + 'img(' + png.as_posix() + ')')
    for name, kind, _ in rows:
        if kind == 'Gone':
            continue
        if SHOWN[name] is None:
            lines, tag = extra[name]
        else:
            value, lines = SHOWN[name]
            if kind == 'Hex':
                value = value.strip('&H')
            tag = '\\' + name + '(' + value + ')'
        yield name, lines, tag


def picture():
    def chunk(name, payload):
        return (struct.pack(">I", len(payload)) + name + payload +
                struct.pack(">I", zlib.crc32(name + payload)))
    return (b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", 2, 2, 8, 2, 0, 0, 0)) +
            chunk(b"IDAT", zlib.compress(bytes([0, 9, 80, 211, 91, 121, 28, 0, 40, 128, 9, 230, 9, 70]))) +
            chunk(b"IEND", b""))


def script(lines, tag):
    body = ''.join('Dialogue: 0,0:00:01.00,0:00:05.00,Bare,,0,0,0,,%s\n' % line
                   for line in lines.replace('@', tag).split('|'))
    return head(W, H, '') + body


def tag_inputs(positive=True):
    for name, lines, tag in scenes(Path('tile.png')):
        if positive and name == 'lpos':
            lines = r'{\light\lint50@}|{\3d\an5\pos(320,135)\lit1\fry38}Words'
        if positive and name == 'fe':
            lines, tag = r'{\an5\pos(320,135)@}ABC Привет', r'\fe204'

        def encode(t):
            data = script(lines, t)
            if positive and name == 'fe':
                return data.replace(',0,0,0,1\n', ',0,0,0,0\n').encode('cp1251')
            return data.encode('utf-8-sig')
        yield name, encode(tag), encode(''), tag


EFFECTS = {
    'tween': r'\frz-9.3\fax0.08\t(213,3297,1.3,\fry42\frz21\fscx89.7\fscy118.1)',
    'edges': r'\xbord2.3\ybord5.8\xshad-4.4\yshad6.7\blur2.6\3a&H50&\4c&H7A1E28&',
    'sweep': r'\kf336\2c&H1845FF&\1vc(&H2040FF&,&HFAF45F&,&HBBC0DE&,&H147910&)\t(0,3700,\frz11)',
    'mask': r'\clip(40,106,550,253)\clipblur4\t(0,3400,\clip(230,27,563,168)\fry-35)\blur1.2',
    'light': r'\3d\fry26\lit1\cast1\z-41.3\extrude(6,4,&H145027&)\1c&H98AC50&',
    'rays': r'\1va(&H30&,&H18&,&H29&,&H90&)\blur1.6\bord3\bloom(5,0.4)\rays(279,180,12,0.3,8)',
    'glyph': r'\frs-22.5\frz13\fsp0.7\i1\t(0,3500,\fs92)',
    'east': r'\vert2\fsp0.4\bord1.1\t(0,3870,\fs49\frz-18.4)',
    'linked': r'\frs31.5\bord2.3\shad1.7\t(0,3500,\frz9\fry12\fs65)',
    'cjk': r'\frz-12.2\i1\bord1.4\shad2.1\1a&H40&\blur1.1',
    'small': r'\b1\fs25\bord1.5\shad1\t(450,4000,\fs32\fry-11)',
    'rules': r'\fs43\u1\s1\stagger(pop,0,3200,140,18)\frz-9\t(1,3650,\frz5)',
    'linkrules': r'\frs31.5\bord1\shad2\s1\u1\t(0,3600,\fry32\fs51)',
    'stroke': r'\fs26\b1\bord1.6\shad1.2\frz-18\t(0,3700,\fscx98\fscy124)',
}

# Keep the original sweep reproducible. Bloom selects a blend mode that
# suppresses the ray pass, so exercise projection independently as well.
DEFAULT_THEMES = tuple(EFFECTS)
EFFECTS['projection'] = r'\1va(&H30&,&H18&,&H29&,&H90&)\blur1.6\bord3\rays(279,180,12,0.3,8)'
TIMED_THEMES = tuple(EFFECTS)

# Targeted fade regressions. Include a one-unit colour difference and a
# transition to and from neutral. Also exercise a narrow, off-centre field.
FADE_COLOURS = {
    'red': r'\1c&H1743DE&\3c&H081239&',
    'gray': r'\1c&HF7F7F7&\3c&H383838&',
    'tint': r'\1c&HFEFFFF&\3c&H333333&',
    'gradient': r'\1vc(&H20AF2C&,&H814AE4&,&H516AFF&,&HCA10A6&)',
    'ramp': r'\1c&HFAFAFA&\t(1244,1976,\1c&H34ED29&)\t(1980,2200,\1c&HFAFAFA&)',
    'clip': r'\clip(285,60,347,232)\1c&H405F7E&\3c&H228818&\bloom(1.6,0.7,2,0.35)',
}
FADE_THEMES = tuple('glow-' + name for name in FADE_COLOURS)
for key, paint in FADE_COLOURS.items():
    glow = EFFECTS['rays'] if key != 'clip' else EFFECTS['rays'].replace(r'\bloom(5,0.4)', '')
    EFFECTS['glow-' + key] = paint + glow


def applicable(theme, tag):
    # The \fe control uses Windows-1251. Never splice UTF-8 into its text.
    return tag != 'fe' or theme not in ('east', 'linked', 'cjk')


def combinations(scenes, *, bloom_fades=False):
    items = list(scenes)
    if bloom_fades:
        items = [item for item in items if item[0] in ('fad', 'fade')]
    for theme in FADE_THEMES if bloom_fades else TIMED_THEMES:
        for tag, src, control, value in items:
            if applicable(theme, tag):
                yield theme + '/' + tag, combine(src, theme), combine(control, theme), value
                # At 1080p the long no-wrap line can leave the projected
                # or clipped viewport. Keep that comparison and exercise
                # wrapping with a visible line under the same effects.
                if tag == 'q' and theme in ('light', 'linkrules', 'mask', 'tween'):
                    short = [combine(re.sub(rb'(?:Words ){4,}', b'Words ' * 3, script), theme)
                             for script in (src, control)]
                    yield 'short-' + theme + '/' + tag, short[0], short[1], value


def combine(src, theme):
    # Preserve camera and light events without visible text. Insert the
    # extra tags first, so the original script can still override them.
    def change(match):
        tail = match[2]
        if not re.sub(rb'\{[^}]*\}', b'', tail).strip():
            return match[0]
        if theme in ('east', 'linked', 'cjk'):
            tail = tail.replace(b'Words', '薄荷'.encode()).replace(b'ABCD', '中AB文'.encode())
        elif theme == 'small':
            tail = tail.replace(b'Words', b'WAVX')
        elif theme == 'linkrules':
            # Latin kerning across a space, with a change of script at
            # each end. Leave the separate vertical ABCD control intact.
            tail = tail.replace(b'Words', '中A 文'.encode())
        elif theme == 'stroke':
            # The last character has a contour starting off the curve.
            tail = tail.replace(b'Words', '薄荷。'.encode())
        return match[1] + b'{' + EFFECTS[theme].encode() + b'}' + tail

    out = re.sub(rb'^(Dialogue: (?:[^,\n]*,){9})(.*)$', change, src, flags=re.M)
    if out == src:
        raise ValueError(f'No visible events for {theme}')
    if theme == 'light':
        light = (rb'Dialogue: 0,0:00:01.00,0:00:05.00,Bare,,0,0,0,,'
                 rb'{\light\lpos(190,47,-310)\lint67\lshadow(55)}')
        out = out.replace(b'Dialogue: ', light + b'\nDialogue: ', 1)
    return out
