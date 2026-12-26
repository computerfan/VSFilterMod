"""t_utf8.py: a script in UTF-8 without the mark at its start is drawn as the one with it, wherever in the file its first letter beyond
ASCII is, and in the other formats too. What is not UTF-8 through and through is read by the character sets of its styles."""
import os, tempfile
from csri import Dll
from head import head

W, H = 960, 270; dll = Dll(); bad = 0; MARK = b'\xef\xbb\xbf'
def ass(text, cs=1, pad=''):
    s = head(W, H, '').replace(',5,0,0,0,1\n', ',5,0,0,0,%d\n' % cs).replace('[Events]', pad + '[Events]')
    return s + 'Dialogue: 0,0:00:01.00,0:00:05.00,Bare,,0,0,0,,' + text + '\n'
def draw(data, kind=None):
    if kind:                       # the formats other than ASS are told from a file
        p = os.path.join(tempfile.gettempdir(), 'vsfm_t_utf8_%d.%s' % (os.getpid(), kind))
        with open(p, 'wb') as f: f.write(data)
        data = p
    try: s = dll.open(data, w=W, h=H); a = s.draw(2)[..., :3].copy(); s.close(); return a
    finally:
        if kind: os.remove(p)
def check(name, want, got, kind=None):
    global bad
    a, b = draw(want, kind), draw(got, kind); ink = int((a != (64, 48, 32)).any(-1).sum()); n = int((a != b).any(-1).sum()); ok = ink > 300 and not n; bad += not ok
    print('%s %s: %d pixels differ, of %d drawn' % ('ok ' if ok else 'BAD', name, n, ink))

for text in ('Привет, мир', 'αβγ Ωμέγα', 'Příliš žluťoučký kůň', r'{\bord5}Да{\fs40}нет\Nabc', 'é', 'plain ASCII', '\u20ac \u2020 \u2122', 'a\U0001d400b'):
    for cs in (1, 0, 134, 128):
        s = ass(text, cs).encode(); check('%s, character set %d' % (ascii(text), cs), MARK + s, s)
# the letter on every place around the end of the part that is read at once (64 KB), and far behind it
base = len(ass('Ж').encode().split(b'\xd0')[0])
for k in list(range(-5, 5)) + [300000, 1000003]:
    s = ass('Ж€ конец', pad=';' + '-' * (65536 + k - base - 2) + '\n').encode(); check('the first letter at byte %d' % s.index(b'\xd0'), MARK + s, s)

# not UTF-8: one wrong byte anywhere, a form longer than it needs to be, half a surrogate pair, beyond the last character
s = ass('%', 204); text = 'Дом '.encode('utf-8')
for name, wrong in (('a lone byte', b'\xff'), ('a lead byte without the rest', b'\xd0A'), ('a middle byte alone', b'\x9f'), ('a form that is too long', b'\xc0\xaf'), ('another', b'\xe0\x9f\xbf'),
                    ('half a surrogate pair', b'\xed\xa0\x80'), ('beyond U+10FFFF', b'\xf4\x90\x80\x80'), ('a byte no character has', b'\xf5\x80\x80\x80')):
    raw = s.encode().replace(b'%', text + wrong)
    check('in the style\'s character set for ' + name, MARK + raw.decode('cp1251', 'replace').replace('\ufffd', '\x98').encode(), raw)
# cut off in the middle of its last letter: still UTF-8
s = ass('Привет').encode() + 'Dialogue: 0,0:00:06.00,0:00:07.00,Bare,,0,0,0,,конец'.encode()[:-1]; check('a file that ends within a letter', MARK + s, s)

T = 'Привет, αβγ'
for kind, s in (('srt', '1\n00:00:01,000 --> 00:00:05,000\n%s\n\n2\n00:00:06,000 --> 00:00:07,000\nno\n' % T), ('sub', '{1}{1}25.000\n{25}{125}%s\n' % T),
                ('smi', '<SAMI>\n<BODY>\n<SYNC Start=1000>%s\n<SYNC Start=5000>no\n<SYNC Start=9000>\n</BODY>\n</SAMI>\n' % T), ('txt', '[10][50]%s\n' % T)):
    s = s.encode(); check('.' + kind, MARK + s, s, kind)
print('BAD: %d' % bad if bad else 'all ok')
