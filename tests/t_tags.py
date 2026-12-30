r"""t_tags.py: every row of the table of tags (src/subtitles/TagTable.h). Each tag is put into a small scene that shows it, and
then written in every way its row allows and in those it does not: \bord2 and \bord(2), \~vmoe~z(9), \position(1,2). A tag that is
new in the table needs a line here, and its name in the docs."""
import re
from pathlib import Path
from head import head

ROOT = Path(__file__).resolve().parents[1]
W, H = 640, 270
FORE = r'{@\an5\pos(320,135)}Words'
LINE = r'{@\an5\pos(320,135)\bord4\shad6\3c&H804020&}Words'
CARD = r'{\3d\an5\pos(320,135)\fry40@}Words'
SUNG = r'{\an5\pos(320,135)\2c&H0000FF&@}Words{\k900}, {\k90}more'
CAMERA = r'{\camera@}|' + CARD.replace('@', '')
LIGHT = r'{\light\lpos(320,60,-200)@}|{\3d\an5\pos(320,135)\lit1}Words'
SHADOW = r'{\light\lpos(320,-200,-500)\lshadow(90)}|{\3d\an5\pos(320,60,-90)@}Words|{\3d\an5\pos(320,150)\fs160\1c&H909090&}WWWW'

# the tag: its value and the lines that show it, the tag at the @. None: it is read and no picture of these shows it (\hdr is seen in HDR pictures alone)
SHOWN = dict(
    b=('0', FORE), be=('6', LINE), blur=('5', LINE), xblur=('9', LINE), yblur=('9', LINE), dither=('1', LINE.replace('@', r'@\blur30')),
    bord=('9', FORE), xbord=('9', FORE), ybord=('9', FORE), mbord=('8,&H00FF00&', FORE), mbsoft=('6', FORE.replace('@', r'\mbord(12,&H00FF00&)@')),
    shad=('9', FORE.replace('@', r'\4c&H0000FF&@')), xshad=('9', FORE.replace('@', r'\4c&H0000FF&@')), yshad=('9', FORE.replace('@', r'\4c&H0000FF&@')),
    i=('1', FORE), s=('1', FORE), u=('1', FORE), fe=None, fn=('Times New Roman', FORE), fs=('40', FORE), fsc=('50', FORE), fscx=('50', FORE),
    fscy=('50', FORE), fsp=('12', FORE), fshp=('12', FORE), fsvp=('12', FORE), vert=None, embolden=('9', FORE), r=('Bare', r'{\an5\pos(320,135)\fs40@}Words'),
    p=('1', FORE.replace('Words', 'm 0 0 l 90 0 90 90')), pbo=('20', FORE.replace('@', r'\p1@').replace('Words', r'm 0 0 l 90 0 90 90{\p0}Words')),
    a=('5', FORE), an=('7', FORE), q=('2', r'{@\an5\pos(320,135)}' + 'Words ' * 9), pos=('200,90', FORE), org=('90,40', FORE.replace('@', r'\frz20@')),
    move=('90,90,500,200', FORE), mover=('300,90,340,200,0,90,10,60', FORE), moves3=('90,90,300,30,500,200', FORE),
    moves4=('90,90,300,30,400,260,500,200', FORE), movevc=('90,0', FORE.replace('@', r'\clip(m 0 0 l 250 0 250 270 0 270)@')),
    jitter=('30,30,30,30,40', FORE), stagger=('pop,900,900,25,100', FORE), fr=('20', FORE), frx=('40', FORE), fry=('40', FORE), frz=('20', FORE),
    frs=('20', FORE), fax=('0.4', FORE), fay=('0.4', FORE), z=('90', FORE.replace('@', r'\fry40@')), ortho=('1', FORE.replace('@', r'\fry50@')),
    distort=('1,0,1.2,1,-0.2,1', FORE), rnd=('9', FORE), rndx=('9', FORE), rndy=('9', FORE), rndz=('90', FORE.replace('@', r'\fry40@')),
    rnds=('77', FORE.replace('@', r'\rnd9@')), clip=('0,0,300,270', FORE), iclip=('0,0,300,270', FORE),
    clipblur=('20', FORE.replace('@', r'\clip(0,0,300,270)@')), t=(r'\fs20', FORE), curve=None, fad=('3000,0', FORE), fade=('255,0,0,0,3000,3500,4000', FORE),
    k=('300', SUNG), K=('300', SUNG), kf=('300', SUNG), ko=('300', SUNG.replace('@', r'\bord6@')), kt=('300', SUNG.replace('@', r'@\k90')),
    c=('&H0040FF&', FORE), alpha=('&H80&', LINE), hdr=None, glass=('60', FORE), bloom=('6,1.6,3', FORE),
    rays=('1.6', FORE), blend=('add', FORE.replace('@', r'\1c&H406080&@')), group=('g,add', FORE.replace('@', r'\1c&H406080&@')),
    mask=('30,0,4', FORE), **{'3d': ('', r'{\camera\cpos(200,0,-500)}|{@\an5\pos(320,135)}Words')}, **{'3dsbas': ('1', CARD.replace('@', r'\z400\bord20@'))},
    motionblur=('360', r'{\an5\move(-600,135,1400,135,0,5000)@}Words'), dblur=('30,32', FORE),
    camera=('', r'{@\cpos(200,0,-500)}|' + CARD.replace('@', '')), cpos=('200,0,-500', CAMERA), ctarget=('90,30,0', CAMERA), croll=('20', CAMERA),
    fov=('80', CAMERA), lens=('4', CAMERA.replace('@', r'\fov80@')), dof=('300,30', CAMERA), shutter=('360', CAMERA.replace('@', r'@\t(\croll300)')),
    light=('', r'{@\lpos(320,60,-200)}|' + CARD.replace('@', '')), ltype=('ambient', LIGHT.replace('@', r'\lint50@')), lpos=('90,60,-300', LIGHT.replace(r'\lpos(320,60,-200)', '')),
    ltarget=('90,60,0', LIGHT.replace('@', r'\ltype(spot)\lcone(40)@')), lint=('30', LIGHT), lcone=('40', LIGHT.replace('@', r'\ltype(spot)@')),
    lfall=('2,90', LIGHT), lshadow=('90', SHADOW.replace(r'\lshadow(90)', '@').replace(r'-90)@', r'-90)\cast1')), mat=('20,20,90', LIGHT.split('|')[0].replace('@', '') + '|' + CARD),
    lit=('0', LIGHT.split('|')[0].replace('@', '') + '|' + CARD), cast=('1', SHADOW), accept=('0', SHADOW.replace('@', r'\cast1').replace('909090&', '909090&@')),
    occl=('320,135,2000,8', r'{\3d\an5\pos(320,135,-90)\cast1\1c&H303030&}Words|{@\an5\pos(320,135)\bord0\blur30\blend(add)}O'),
    plate=('20,12,14,&H806020&', FORE), tail=('320,250,40', FORE.replace('@', r'\plate(20,12,14,&H806020&)@')), sticker=('12,10,&H00FF00&', FORE),
    extrude=('12,18,&H806020&', FORE), sweep=('0,3000', FORE.replace('@', r'\1c&H806040&@')), marker=('40', FORE))
for n in '1234':
    line = {'1': FORE, '2': SUNG, '3': FORE.replace('@', r'\bord9@'), '4': FORE.replace('@', r'\shad12@')}[n]
    SHOWN[n + 'c'] = ('&H0040FF&', line)
    SHOWN[n + 'a'] = ('&H80&', line)
    SHOWN[n + 'vc'] = ('&H0000FF&,&H00FF00&,&HFF0000&,&H00FFFF&', line)
    SHOWN[n + 'va'] = ('&H00&,&H80&,&H40&,&HF0&', line)
    SHOWN[n + 'noise'] = ('30,0,4', line)
    SHOWN[n + 'img'] = None  # needs a picture's file


def picture(lines, tag):
    body = ''.join('Dialogue: 0,0:00:01.00,0:00:05.00,Bare,,0,0,0,,%s\n' % l for l in lines.replace('@', tag).split('|'))
    s = dll.open((head(W, H, '') + body).encode('utf-8-sig'), w=W, h=H)
    frame = s.draw(2.2)
    s.close()
    return frame


def say(ok, name, what):
    global bad
    bad += not ok
    print('%s \\%s: %s' % ('ok ' if ok else 'BAD', name, what))


table = (ROOT / 'src/subtitles/TagTable.h').read_text(encoding='utf-8')
rows = re.findall(r'^    T\((\w+), +(\w+), +([^)]+)\) ?\\?$', table, re.M)

if __name__ == '__main__':
    from csri import Dll
    dll, bad = Dll(), 0
    docs = ''.join(p.read_text(encoding='utf-8') for p in (ROOT / 'docs').glob('*.md'))
    say(len(rows) > 120 and len({r[0] for r in rows}) == len(rows), '*', '%d rows, no name twice' % len(rows))
    for name, value, flags in rows:
        full, preset = 'Full' in flags, value == 'Whole' and 'Full' not in flags
        if value == 'Gone':
            say((picture(FORE, r'\%s(1)' % name) == picture(FORE, '')).all() and (picture(FORE, '\\%sy2' % name) == picture(FORE, '')).all(), name, 'passed over')
            continue
        if full or preset:
            own = [name, '$' + name[1:]] if name[0] in '1234' else [name]
            say(any(re.search(r'\\(~vmoe~)?%s(?![a-z0-9])' % re.escape(o), docs) for o in own), name, 'is in the docs')
        if name not in SHOWN:
            say(False, name, 'has no scene in this test')
            continue
        if SHOWN[name] is None:
            continue
        given, lines = SHOWN[name]
        given = given.strip('&H') if value == 'Hex' else given  # in brackets without them
        none, seen = picture(lines, ''), picture(lines, r'\%s(%s)' % (name, given))
        changed = int((none != seen).any(-1).sum())
        say(changed > 0, name, '%d pixels are its own' % changed)
        if value in ('Behind', 'Hex', 'Given'):
            say((picture(lines, '\\' + name + ('&H%s&' % given if value == 'Hex' else given)) == seen).all(), name, 'the same with its value right behind it')
        if value == 'Brackets':
            say((picture(lines, r'\%sq(%s)' % (name, given)) == none).all(), name, 'a longer name is no tag')
        long = picture(lines, r'\~vmoe~%s(%s)' % (name, given))
        say((long == (seen if full or preset else none)).all(), name, 'the full form is the same' if full or preset else 'has no full form')
    print('FAULTS' if bad else 'fine', bad)
