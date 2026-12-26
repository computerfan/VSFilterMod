r"""t_code_page.py: a script that is not Unicode is read by the character sets of its styles: every one has to give the picture of the same
script in UTF-8. The letters are Greek and Cyrillic, which Arial has and the old Chinese and Japanese sets hold as two bytes; in Shift-JIS
the second byte of four of them is a \, {, | or }. The names of fonts and styles are read too, whatever code page the computer has."""
import font
from csri import Dll
from head import head

W, H = 960, 270; dll = Dll(); bad = 0
HEAD = head(W, H, '').split('[V4+ Styles]')
def script(text, cs, more='', fontname='Arial', style='Mine', use=None):
    styles = HEAD[1].split('Style: ')[0]
    row = 'Style: %s,%s,60,&H00FFFFFF,&H000000FF,&H00000000,&H00000000,0,0,0,0,100,100,0,0,1,2,0,5,0,0,0,%d\n'
    return (HEAD[0] + '[V4+ Styles]' + styles + row % ('Default', 'Arial', cs) + row % (style, fontname, cs) + more
            + '\n[Events]\nFormat: Layer, Start, End, Style, Name, MarginL, MarginR, MarginV, Effect, Text\n'
            + 'Dialogue: 0,0:00:01.00,0:00:05.00,%s,,0,0,0,,%s\n' % (use or style, text))
def draw(data):
    s = dll.open(data, w=W, h=H); a = s.draw(2)[..., :3].copy(); s.close(); return a
def check(name, code, want, got):
    """want: the script in UTF-8; got: the bytes of the other one"""
    global bad
    a, b = draw(want.encode('utf-8-sig')), draw(got); ink = int((a != (64, 48, 32)).any(-1).sum()); n = int((a != b).any(-1).sum()); ok = ink > 800 and not n; bad += not ok
    print('%s %s in %s: %d pixels differ from the script in UTF-8, of %d drawn' % ('ok ' if ok else 'BAD', name, code, n, ink))

SETS = [(134, 'gbk', 'Привет αβγ'), (136, 'big5', 'αβγΔΩ abc'), (128, 'shift_jis', 'Ыкмл Привет αβγ'), (129, 'cp949', 'Привет αβγ'), (204, 'cp1251', 'Привет, мир'),
        (161, 'cp1253', 'αβγ Ωμέγα'), (162, 'cp1254', 'İstanbul ğış'), (238, 'cp1250', 'Příliš žluťoučký'), (177, 'cp1255', 'שלום'), (186, 'cp1257', 'Ąžuolas šį')]
for cs, code, text in SETS:
    for name, t in (('a line', text), ('with tags between', r'{\bord4}' + text[:3] + r'{\c&H40C0FF&\fs80}' + text[3:]), ('two rows', text + r'\N' + text[::-1])):
        s = script(t, cs); check(name + ', style in character set %d' % cs, code, s, s.encode(code))
s = script(r'abc {\fe204}Привет', 0); check(r'\fe204 in a line', 'cp1251', s, s.encode('cp1251'))

# the font's name is read by the character set of its style, and is the same font then
box = lambda c, *b: dict(code=ord(c), boxes=[b], adv=700)
for cs, code, name, pages in ((204, 'cp1251', 'Vsfm Ящик', 1 << 2), (134, 'gbk', 'Vsfm 盒子', 1 << 18), (128, 'shift_jis', 'Vsfm ソ能表', 1 << 17)):
    data = font.make(name, [dict(boxes=[(50, 0, 550, 700)], adv=600), box('A', 60, 0, 640, 300), box('B', 60, 200, 340, 800)], pages=pages)
    assert font.load(data), 'Windows does not take the font'
    s = script('ABBA', cs, fontname=name); check('the font %s of a style' % ascii(name), code, s, s.encode(code))
    s = script(r'{\fn%s}ABBA' % name, cs); check(r'\fn%s' % ascii(name), code, s, s.encode(code))
    plain = draw(script('ABBA', cs).encode('utf-8-sig')); same = not (plain != draw(s.encode('utf-8-sig'))).any(); bad += same
    print('BAD the font of the test is not used' if same else 'ok  the font of the test is another one than Arial')

# a style's name, in the line and behind \r of another style: names without a character set of their own are in the computer's code
# page, so only what it can write is tried behind \r
import ctypes
acp = 'cp%d' % ctypes.windll.kernel32.GetACP()
for cs, code, name in ((204, 'cp1251', 'Песня'), (134, 'gbk', '歌词'), (128, 'shift_jis', '表示')):
    s = script(r'ABC', cs, style=name); s = s.replace('Style: %s,Arial,60' % name, 'Style: %s,Arial,90' % name); check('a style called %s' % ascii(name), code, s, s.encode(code))
    if code == {'cp936': 'gbk', 'cp932': 'shift_jis'}.get(acp, acp):
        s = script(r'AB{\r%s}C' % name, cs, style=name, use='Default').replace('Style: %s,Arial,60' % name, 'Style: %s,Arial,90' % name); check(r'\r%s' % ascii(name), code, s, s.encode(code))
print('BAD: %d' % bad if bad else 'all ok')
