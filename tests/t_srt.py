"""t_srt.py: caption files (SRT, SAMI): every way that programs write them gives the picture of the plain one, and the colours of
<font> are those that the tags of ASS draw."""
import os, tempfile
from csri import Dll

W, H = 640, 360; dll = Dll(); bad = 0; BACK = (64, 48, 32)
def draw(text, times, kind='srt'):
    p = os.path.join(tempfile.gettempdir(), 'vsfm_t_srt_%d.%s' % (os.getpid(), kind))
    with open(p, 'wb') as f: f.write(text.encode('utf-8-sig'))
    try:
        try: s = dll.open(p, w=W, h=H)
        except AssertionError: return None
        r = [s.draw(t)[..., :3].copy() for t in times]; s.close(); return r
    finally: os.remove(p)
def ink(a): return int((a != BACK).any(-1).sum())
def check(name, want, got, times=(2, 5.5, 8.5), kind='srt', drawn=(1, 0, 1)):
    """drawn: at which of the times there has to be something"""
    global bad
    a, b = draw(want, times), draw(got, times, kind)
    if a is None or b is None: print('BAD %s: %s does not open' % (name, 'the plain one' if a is None else 'it')); bad += 1; return
    n = [int((x != y).any(-1).sum()) for x, y in zip(a, b)]; ok = not any(n) and all((ink(x) > 60) == bool(d) for x, d in zip(a, drawn)); bad += not ok
    print('%s %s: %s pixels differ, of %s drawn' % ('ok ' if ok else 'BAD', name, n, [ink(x) for x in a]))

T1, T2 = '00:00:01,000 --> 00:00:05,000', '00:00:08,000 --> 00:00:09,000'
def srt(first, second='two', n1='1\n', n2='2\n', t1=T1, t2=T2, gap='\n\n', end='\n'): return n1 + t1 + '\n' + first + gap + n2 + t2 + '\n' + second + end
plain = srt('one')
for name, got in (('no milliseconds', srt('one', t1='00:00:01 --> 00:00:05', t2='00:00:08 --> 00:00:09')),
                  ('milliseconds only at the start', srt('one', t1='00:00:01,000 --> 00:00:05')), ('only at the end', srt('one', t1='00:00:01 --> 00:00:05,000')),
                  ('points for commas', srt('one', t1=T1.replace(',', '.'), t2=T2.replace(',', '.'))), ('a place behind the time', srt('one', t1=T1 + '  X1:40 X2:600 Y1:20 Y2:50')),
                  ('no numbers', srt('one', n1='', n2='')), ('no numbers and no blank lines', srt('one', n1='', n2='', gap='\n')), ('no blank line before the number', srt('one', gap='\n')),
                  ('three blank lines', srt('one', gap='\n\n\n\n')), ('blank lines around the number', srt('one', n2='2\n\n')), ('the number twice', srt('one', n2='2\n2\n')),
                  ('no last line end', srt('one', end='')), ('blank lines at the start', '\n\n' + plain), ('blank lines at the end', plain + '\n\n'), ('CRLF', plain.replace('\n', '\r\n')),
                  ('the number of a caption that is not there', plain + '\n3\n')):
    check(name, plain, got)

# what is text, though it looks like the head of the next caption: against the same lines joined by ASS's \N
for name, text in (('a caption that is a number', '42'), ('a number as the first line', '42\nis it'), ('a number between lines', 'it is\n42\nyes'), ('a blank line inside', 'one\n\nmore'),
                   ('a blank line and a number inside', 'one\n\n42\nmore'), ('the same, and a blank line behind the number', 'one\n\n42\n\nmore'), ('a number and an arrow', 'one\n42 --> 43')):
    check(name, srt(text.replace('\n', '\\N')), srt(text))
a, b = draw(srt('one\n42', n2='2\n'), (2,)), draw(srt('one'), (2,)); ok = a is not None and ink(a[0]) > ink(b[0]); bad += not ok; print('%s a number as the last line stays when the next caption has its own' % ('ok ' if ok else 'BAD'))
for name, text in (('text before the first time', 'hello\n' + plain), ('only numbers', '1\n2\n3\n'), ('nothing', '\n')):
    r = draw(text, (2,)); ok = r is None; bad += not ok; print('%s %s is no SRT' % ('ok ' if ok else 'BAD', name))
for name, t in (('hours beyond what a time holds', '999999:00:00,000 --> 999999:00:05,000'), ('far more', '99999999999:00:00,000 --> 99999999999:00:05,000')):
    draw(srt('one', t2=t), (2,)); print('ok  %s: the filter goes on' % name)

# the colours: a caption against the same letters coloured by ASS's own tags, which SRT takes too
def c(rgb): return '{\\1c&H%s&}' % (rgb[4:] + rgb[2:4] + rgb[:2])
for name, attr, rgb in (('black', '#000000', '000000'), ('black without the #', '000000', '000000'), ('black by its name', 'black', '000000'), ('red', '#ff0000', 'ff0000'), ('red by its name', 'Red', 'ff0000'),
                        ('a blue', '#0044CC', '0044cc'), ('nearly black', '#000001', '000001'), ('what is no colour is white', 'zzz', 'ffffff')):
    check('<font> ' + name, srt(c(rgb) + 'one'), srt('<font color="%s">one</font>' % attr))
smi = '<SAMI>\n<BODY>\n<SYNC Start=1000><font color="%s">one</font>\n<SYNC Start=5000>&nbsp;\n<SYNC Start=8000>two\n<SYNC Start=9000>&nbsp;\n</BODY>\n</SAMI>\n'
for name, attr, rgb in (('black', '#000000', '000000'), ('black by its name', 'black', '000000'), ('red', '#ff0000', 'ff0000'), ('a blue', '#0044CC', '0044cc')):
    p, q = draw(smi % attr, (2, 8.5), 'smi'), draw(smi.replace('<font color="%s">one</font>', c(rgb) + 'one'), (2, 8.5), 'smi')
    ok = p is not None and q is not None and ink(p[0]) > 60 and all((x == y).all() for x, y in zip(p, q)); bad += not ok; print('%s SAMI, <font> %s' % ('ok ' if ok else 'BAD', name))
check('</font> gives back the <font> around it', srt(c('00ff00') + 'a' + c('ff0000') + 'b' + c('00ff00') + 'c{\\r}d'), srt('<font color="#00ff00">a<font color="#ff0000">b</font>c</font>d'))
check('three deep', srt(c('00ff00') + 'a' + c('ff0000') + 'b' + c('0000ff') + 'c' + c('ff0000') + 'd' + c('00ff00') + 'e{\\r}f'), srt('<font color="#00ff00">a<font color="#ff0000">b<font color="#0000ff">c</font>d</font>e</font>f'))
check('a size inside a colour', srt(c('00ff00') + 'a{\\fs30}b{\\fs18}c{\\r}d'), srt('<font color="#00ff00">a<font size="30">b</font>c</font>d'))
check('a face inside a size', srt('{\\fs30}a{\\fnCourier New}b{\\fnArial}c{\\r}d'), srt('<font size="30">a<font face="Courier New">b</font>c</font>d'))
check('<b> around and in it', srt('{\\b0}' + c('00ff00') + 'a{\\i1}b{\\i0}c'), srt('{\\b0}<font color="#00ff00">a<i>b</i>c</font>'))
check('a </font> too many', srt('one'), srt('one</font>'))
print('WRONG: %d' % bad)
