"""Random scripts for check_random.py and check_vapoursynth.py: one to five lines with the tags of ASS and of this
filter, alone and mixed, on words, syllables and drawings. The same random numbers give the same script."""
from head import head, T

W, H = 384, 216  # of the script
END = 5          # no line lasts longer, in seconds

TAGS = (T('on layer behind', 'out = video(x + 9, y + 5)', name='my~back')
        + T('on fill', 'c = video(x, y); out = rgba(c.g, c.b, c.r, 1)', name='my~turn')
        + T('on layer over', 'c = video(x, y); out = rgba(1 - c.r, 1 - c.g, 1 - c.b, .7)', name='my~neg')
        + T('on fill', 'out = rgba(bx/bw, by/bh, .5 + .5*sin(t*3 + x*.1), .8)', name='my~word')
        + T('on layer over', 'out = rgba(1, .5, .2, a*.5)', name='my~coat'))
WORDS = ['Blur', 'Two Words', 'I', '薄荷', 'WAWA', r'{\k60}la{\kf90}la{\ko50}la', r'up\Ndown']
DRAWINGS = ['m 0 0 l 193 0 193 64 0 64', 'm 20 0 l 190 0 b 260 0 240 150 180 150 l 0 113 85 62',
            'm 0 0 l 90 0 90 90 0 90 m 20 20 l 20 60 60 60 60 20']


class Maker:
    """lens: a camera with \\dof or \\shutter, and most lines on cards. placed: every line says where it is, so that
    no line gives way to another. masks: cards in groups, and lines that read them by \\mask in all its forms.
    apertures: a lens with \\dof of every width and shape, even and soft."""
    def __init__(self, rng, lens=False, placed=False, masks=False, apertures=False):
        self.r, self.lens, self.placed, self.masks, self.apertures = rng, lens or apertures, placed, masks, apertures

    def number(self, low, high, digits=1):
        return '%.*f' % (digits, self.r.uniform(low, high))

    def time(self):
        return self.r.randrange(0, 4000)

    def colour(self):
        return '&H%06X&' % self.r.randrange(1 << 24)

    def lit(self):
        return self.colour() + self.r.choice(['', '', '', '@%d' % self.r.choice([100, 203, 400, 800])])

    def alpha(self):
        return '&H%02X&' % self.r.choice([0, 0, 0, 40, 128, 200, 255])

    def noise(self, i):
        r, n = self.r, self.number
        return r'\%dnoise(%d,%s,%d,%d,%s,%s,%d,%s)' % (
            i, r.choice([4, 18, 60]), n(0, 3), r.randrange(9), r.randrange(1, 6), n(0, 1.5), n(.5, 2.5), r.randrange(3),
            ','.join(self.colour() for _ in range(r.randrange(2, 5))))

    def paint(self):
        """a tag that changes no outline"""
        r = self.r
        i = r.randrange(1, 5)
        return r.choice([
            lambda: r'\%dc%s' % (i, self.lit()), lambda: r'\%dc' % i, lambda: r'\c' + self.lit(),
            lambda: r'\%da%s' % (i, self.alpha()), lambda: r'\alpha' + self.alpha(),
            lambda: r'\%dvc(%s)' % (i, ','.join(self.lit() for _ in range(4))),
            lambda: r'\%dva(%s)' % (i, ','.join(self.alpha() for _ in range(4))),
            lambda: self.noise(i),
            lambda: r'\clip(%d,%d,%d,%d)' % (r.randrange(150), r.randrange(90), r.randrange(200, W), r.randrange(110, H)),
        ])()

    def common(self):
        """a tag for the outline that most scripts use"""
        n = self.number
        return self.r.choice([
            lambda: r'\frz' + n(-40, 40), lambda: r'\fry' + n(-50, 50), lambda: r'\fscx' + n(60, 150),
            lambda: r'\fax' + n(-.4, .4, 2), lambda: r'\fs%d' % self.r.randrange(20, 110), lambda: r'\bord' + n(0, 14),
            lambda: r'\shad' + n(0, 8), lambda: r'\blur' + n(0, 6),
        ])()

    def rare(self):
        r, n = self.r, self.number
        return r.choice([
            lambda: r'\frx' + n(-60, 60), lambda: r'\fr' + n(-30, 30), lambda: r'\frs' + n(-40, 40), lambda: r'\fscy' + n(60, 150),
            lambda: r'\fsc' + n(60, 150), lambda: r'\fay' + n(-.3, .3, 2), lambda: r'\fsp' + n(-5, 20), lambda: r'\z' + n(-150, 150),
            lambda: r'\fsvp' + n(-20, 20), lambda: r'\fshp' + n(-20, 20), lambda: r'\be%d' % r.randrange(5),
            lambda: r'\%s%s' % (r.choice(['xbord', 'ybord', 'xblur', 'yblur']), n(0, 9)),
            lambda: r'\%s%s' % (r.choice(['xshad', 'yshad']), n(-9, 9)),
            lambda: r'\%s%s' % (r.choice(['rnd', 'rndx', 'rndy', 'rndz']), n(0, 8)), lambda: r'\rnds%d' % r.randrange(99),
            lambda: r'\distort(1,%s,%s,1,%s,1)' % (n(-.3, .3), n(.8, 1.3), n(-.2, .2)),
            lambda: r'\jitter(%d,%d,%d,%d,%d,%d)' % (*(r.randrange(9) for _ in range(4)), r.choice([0, 40, 100]), r.randrange(9)),
        ])()

    def shape(self):
        return (self.common if self.r.random() < .5 else self.rare)()

    def curve(self):
        """how a \\t, a move or a fade goes; often nothing"""
        return self.r.choice(['', '', r'\~vmoe~curve(%s)' % self.r.choice(['ease(p, 3)', 'back(p)', 'spring(p, 3)', 'steps(p, 5)', 'p*p'])])

    def transform(self):
        a, b = sorted((self.time(), self.time()))
        when = self.r.choice(['', '%d,%d,' % (a, b), '%d,%d,%s,' % (a, b, self.number(.4, 2.5)), self.number(.4, 2) + ','])
        return r'\t(%s%s%s)' % (when, ''.join((self.paint if self.r.random() < .75 else self.shape)()
                                              for _ in range(self.r.randrange(1, 4))), self.curve())

    def special(self):
        r, n = self.r, self.number
        return r.choice([
            lambda: r'\bloom(%s,%s)' % (n(2, 14), n(.3, 1.5)),
            lambda: r'\rays(%d,%s)' % (r.randrange(10, 70), n(.4, 1.4)),
            lambda: r'\glass(%s,.6,%d,%s,48)' % (n(4, 40), r.choice([0, 8, 30]), n(1, 14)),
            lambda: r'\blend(%s)' % r.choice(['add', 'screen', 'multiply', 'overlay']),
            lambda: r'\~my~%s()' % r.choice(['back', 'turn', 'neg', 'word', 'coat']),
            lambda: r'\~my~%s()' % r.choice(['back', 'turn', 'neg', 'word', 'coat']),
            lambda: r'\fad(%d,%d)' % (self.time() // 4, self.time() // 4) + self.curve(),
            lambda: r'\fade(%d,%d,%d,%s)' % (*(r.randrange(256) for _ in range(3)), self.times(4)),
            lambda: r'\org(%d,%d)' % (r.randrange(W), r.randrange(H)),
            lambda: r'\org(%d,%d,%d,%d,%s)' % (r.randrange(W), r.randrange(H), r.randrange(W), r.randrange(H), self.times(2)) + self.curve(),
            lambda: r'\movevc(%s,%s,%s,%s,%s)' % (*(n(-60, 60) for _ in range(4)), self.times(2)) + self.curve()
                    + r'\clip(m 60 20 l 300 40 330 190 90 170)',
            lambda: r'\3d\fry' + n(-50, 50),
            lambda: r'\3d\mat(60,10,260,60,%d,%d)' % (r.choice([0, 40]), r.choice([0, 24])),
            lambda: r'\group(g%d%s)' % (r.randrange(2), r.choice(['', '', ',hide'])),
            lambda: r'\mask(g%d)' % r.randrange(2),
            lambda: r'\clip(m 20 10 l 300 0 370 200 40 190)', lambda: r'\iclip(m 99 40 l 369 16 199 215)',
            lambda: r'\iclip(100,60,250,150)', lambda: r'\dither1', lambda: r'\hdr%d' % r.choice([400, 800]),
            lambda: r'\cast%d' % r.randrange(3), lambda: r'\accept0', lambda: r'\lit0', lambda: r'\3dsbas1', lambda: r'\ortho1',
            lambda: r'\occl(%d,%d,0)' % (r.randrange(W), r.randrange(H)), lambda: r'\vert%d' % r.randrange(3),
            lambda: r'\r', lambda: r'\q2', lambda: r'\b0', lambda: r'\i1', lambda: r'\u1', lambda: r'\s1',
        ])()

    def lettering(self):
        r, n = self.r, self.number
        what = lambda *names: r.choice(names)
        return r.choice([
            lambda: r'\mbord(%s)' % ','.join('%s,%s' % (n(1, 9), self.lit()) for _ in range(r.randrange(1, 5)))
                    + what('', r'\mbsoft(%s,%s)' % (n(0, 6), n(0, 6))),
            lambda: r'\mbord(%s,%s)\blend(%s)' % (n(1, 9), self.colour(), what('add', 'screen', 'multiply')),
            lambda: r'\clip(90,50,290,160)\clipblur' + n(.3, 20), lambda: r'\iclip(m 99 40 l 369 16 199 215)\clipblur' + n(.3, 20),
            lambda: r'\plate(%s,%s,%s,%s,%s,%s)' % (n(0, 30), n(0, 20), n(0, 30), self.colour(), n(0, 6), self.colour())
                    + what('', r'\tail(%d,%d,24)' % (r.randrange(W), r.randrange(H))),
            lambda: r'\sticker(%s,%s,%s,%s,%s,%s,%s)' % (n(1, 12), n(0, 20), self.colour(), n(0, 5), self.colour(), what('outline', 'body'),
                                                        n(0, 4)),
            lambda: r'\extrude(%s,%s,%s,%s,%s)' % (n(-20, 20), n(-20, 20), self.colour(), n(0, 2), what('outline', 'body')),
            lambda: r'\shine(%d,%d,%s,%s,&H45FFFFFF&,%s,%s,2,280,%s)' % (
                r.randrange(2000), r.randrange(300, 3000), n(20, 160), n(-30, 30), what('body', 'rim', 'outline'), n(0, 1), what('single', 'twin')),
            lambda: r'\marker(%s,%s,%s,%s,%s,%s,%s,0,%d,%s,%s)' % (n(8, 40), n(.2, .9, 2), n(0, 20), self.colour(), n(0, 9), n(0, 15), n(0, 4),
                                                                   r.choice([0, 1500]), what('right', 'left', 'center'), what('line', 'block')),
            lambda: r'\stagger(%s,%d,%d,%d,%d,%s,in)' % (what('pop', 'rise', 'drop', 'left', 'right', 'type', 'wave'), r.randrange(300),
                                                         r.randrange(100, 900), r.randrange(60), r.randrange(1500),
                                                         what('forward', 'reverse', 'center', 'edges')),
        ])()

    def times(self, count):
        return ','.join(str(t) for t in sorted(self.time() for _ in range(count)))

    def place(self):
        r, n = self.r, self.number
        go = r.choice(['pos', 'pos', 'pos', 'move', 'move', 'mover', 'moves3', 'moves4'] + ([] if self.placed else ['', '', '']))
        if not go:
            return ''
        at = [s for _ in range({'pos': 1, 'moves3': 3, 'moves4': 4}.get(go, 2)) for s in (n(60, 320), n(50, 170))]
        if go == 'mover':
            at += [n(-180, 180), n(-180, 180), n(0, 60), n(0, 60)]
        if go != 'pos' and r.random() < .5:
            at.append(self.times(2))
        return r'\%s(%s)' % (go, ','.join(at)) + ('' if go == 'pos' else self.curve())

    def mask(self):
        """a group for others to read, a mask of one, or both"""
        r, n = self.r, self.number
        name = 'g%d' % r.randrange(2)
        levels = lambda: r.choice(['', '', ',%s,%s' % (n(-200, 200), n(-200, 200)), ',0,%s,%s' % (n(1, 300), n(.2, 3))])
        form = lambda: r.choice([
            lambda: 'front' + levels(), lambda: 'front' + levels(), lambda: 'behind' + levels(),
            lambda: 'z,%s,%s' % (n(300, 1000), n(300, 1000)),
            lambda: r.choice(['a', 'l', 'r', 'g', 'b', 'rgb']) + r.choice(['', ',.2,.8', ',1,0', ',.6,.1,2']) + ',card',
            lambda: 'card'])()
        tags = r'\group(g%d%s)' % (r.randrange(2), r.choice(['', '', ',hide'])) if r.random() < .6 else ''
        if tags and r.random() < .5:
            return tags
        tags += r'\mask(%s,%s)' % (name, form())
        return tags + (r'\t(%s,\mask(%s,%s))' % (self.times(2), name, form()) if r.random() < .2 else '')

    def line(self):
        r = self.r
        tags = [self.place(), r'\an%d' % r.choice([2, 5, 5, 7]), r'\fs%d' % r.randrange(18, 120),
                r'\bord' + self.number(0, r.choice([.01, 4, 16])), r'\shad' + r.choice(['0', '0', '3.5'])]
        tags += [self.paint() for _ in range(r.randrange(4))]
        tags += [self.transform() for _ in range(r.randrange(3))]
        tags += [self.special() for _ in range(r.choice([0, 0, 1, 1, 2]))]
        if r.random() < .25:
            tags.append(self.lettering())
        if r.random() < .4:
            tags.append(self.shape())
        if self.lens and r.random() < .85:
            tags.append(r'\3d')
        if self.masks:
            tags += [self.mask()] + ([r'\3d\fry%s\frx%s\z%s' % (self.number(-80, 80), self.number(-80, 80), self.number(-200, 300))] if r.random() < .8 else [])
        if r.random() < .25:
            r.shuffle(tags)
        text = r.choice(WORDS + ['a{%s}bc' % (self.paint() + r.choice(['', self.transform()]))])
        if r.random() < .25:
            tags.append(r'\p1')
            text = r.choice(DRAWINGS)
        if r.random() < .1:
            tags.append(r'\kf%d' % r.randrange(20, 300))
        return self.event(''.join(tags), text, r.randrange(3), '0:00:0%d.%d0' % (r.choice([0, 0, 0, 1]), r.randrange(9)),
                          '0:00:0%d.00' % r.choice([3, END, END]))

    @staticmethod
    def event(tags, text='', layer=0, start='0:00:00.00', end='0:00:0%d.00' % END):
        return 'Dialogue: %d,%s,%s,Bare,,0,0,0,,{%s}%s\n' % (layer, start, end, tags, text)

    def script(self):
        r, s = self.r, head(W, H, TAGS)
        if self.lens or r.random() < (.8 if self.masks else .3):
            kinds = [r'\dof(700,20)', r'\dof(500,30)', r'\shutter(180)', r'\dof(650,12)\shutter(360)'] if self.lens else \
                    ['', r'\dof(700,20)', r'\shutter(180)', r'\ortho1']
            if self.apertures:
                dof = lambda: r'\dof(%d,%d,%d,%d,%g,%g)' % (r.choice([0, 400, 700, 1200]), r.choice([15, 40, 90, 250, 900]), r.choice([0, 0, 3, 6]),
                                                            r.randrange(90), r.choice([1, 1, .6, 3]), r.choice([0, .2, .5, 1, 1]))
                kinds = [dof() + r.choice(['', r'\shutter(180)', r'\t(0,2000,%s)' % dof()])]
            more = ['', '', r'\croll15', r'\fov60', r'\3dsbas1', r'\jitter(4,4,3,3,80)'] + [r'\lens(%d)' % k for k in (1, 2, 3)]
            s += self.event(r'\camera\cpos(%d,108,-700)\ctarget(192,108,0)%s%s' % (r.randrange(-300, 700), r.choice(kinds), r.choice(more)))
        for _ in range(r.choice([0, 0, 1, 2])):
            s += self.event(r'\light\lpos(%d,%d,-240)\lint%d\1c%s%s' % (
                r.randrange(W), r.randrange(H), r.randrange(40, 160), self.colour(),
                r.choice(['', '', r'\lshadow(70,%d)' % r.randrange(9), r'\ltype(parallel)', r'\ltype(ambient)', r'\lfall(2,300)',
                          r'\ltype(spot)\ltarget(192,108,0)\lcone(40,30)'])))
        return s + ''.join(self.line() for _ in range(r.choice([3, 4, 6] if self.masks else [1, 1, 2, 3, 5])))
