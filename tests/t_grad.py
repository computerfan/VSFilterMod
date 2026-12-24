r"""t_grad.py: a fill with a gradient (\Nvc), a picture or noise beside plain colours. Of a line's two fills, the letters
sung and those to come, one may be plain while the other is not; a plain colour may follow a gradient, or be reached by
\t. Each line is drawn as the plain line it should equal."""
import numpy as np; from csri import Dll
d = Dll(); W, H = 640, 360
HEAD = '[Script Info]\nScriptType: v4.00+\nPlayResX: 640\nPlayResY: 360\nScaledBorderAndShadow: yes\n\n[V4+ Styles]\nFormat: Name, Fontname, Fontsize, PrimaryColour, SecondaryColour, OutlineColour, BackColour, Bold, Italic, Underline, StrikeOut, ScaleX, ScaleY, Spacing, Angle, BorderStyle, Outline, Shadow, Alignment, MarginL, MarginR, MarginV, Encoding\nStyle: Default,Arial,72,&H00FFFFFF,&H000000FF,&H00402010,&H80000000,-1,0,0,0,100,100,0,0,1,3,2,5,10,10,10,1\n\n[Events]\nFormat: Layer, Start, End, Style, Name, MarginL, MarginR, MarginV, Effect, Text\n'
def draw(text, t=2.5):
    s = d.open((HEAD + 'Dialogue: 0,0:00:01.00,0:00:05.00,Default,,0,0,0,,' + text + '\n').encode('utf-8-sig'), None, W, H); a = s.draw(t)[..., :3].astype(int); s.close(); return a
ALL, SUNG, TOCOME = slice(None), slice(0, 300), slice(340, None)   # \kf300 is half way at 2.5 s: the wipe is at the middle
def same(name, got, want, part=ALL, tol=0, t=2.5):
    a, b = draw(got, t)[:, part], draw(want, t)[:, part]; e = np.abs(a - b).max(); seen = np.abs(b - draw('', t)[:, part]).max() > 0
    print('%-64s' % name, 'ok' if e <= tol and seen else 'WRONG', '| most %d%s' % (e, '' if seen else ', nothing drawn'), flush=True)
P = '{\\pos(320,180)%s}glimmer'
V = '(&H60C0FF&,&H2040FF&,&HFFFFFF&,&HFF8040&)'; G, Y, R = '&H00FF00&', '&H00FFFF&', '&H0000FF&'
WH = '(&HFFFFFF&,&HFFFFFF&,&HFFFFFF&,&HFFFFFF&)'; RD = '(%s,%s,%s,%s)' % ((R,) * 4)
# a plain colour after a gradient
same('\\1c after \\1vc is the plain colour', P % ('\\1vc%s\\1c%s' % (V, G)), P % ('\\1c' + G))
same('\\c after \\1vc', P % ('\\1vc%s\\c%s' % (V, G)), P % ('\\c' + G))
same('\\1c after \\1vc, half see-through', P % ('\\1vc%s\\1c%s\\1a&H80&' % (V, G)), P % ('\\1c%s\\1a&H80&' % G))
same('\\1c after \\1vc, under \\alpha', P % ('\\1vc%s\\1c%s\\alpha&H60&' % (V, G)), P % ('\\1c%s\\alpha&H60&' % G))
same('\\1c after \\1vc, half faded in', P % ('\\1vc%s\\1c%s\\fad(3000,0)' % (V, G)), P % ('\\1c%s\\fad(3000,0)' % G))
same('\\1c after \\1vc and \\1va', P % ('\\1vc%s\\1va(&H00&,&H80&,&H00&,&H80&)\\1c%s' % (V, G)), P % ('\\1va(&H00&,&H80&,&H00&,&H80&)\\1c%s' % G))
same('\\3c after \\3vc', P % ('\\3vc%s\\3c%s' % (V, G)), P % ('\\3c' + G))
same('\\1c after \\1vc, then \\1vc again', P % ('\\1vc%s\\1c%s\\1vc%s' % (V, G, V)), P % ('\\1vc' + V))
# one fill plain, the other not: karaoke, half sung
same('\\1vc with \\2c: the letters to come', P % ('\\1vc%s\\2c%s\\kf300' % (V, Y)), P % ('\\2c%s\\kf300' % Y), TOCOME)
same('\\1vc with \\2c: the letters sung', P % ('\\1vc%s\\2c%s\\kf300' % (V, Y)), P % ('\\1vc%s\\kf300' % V), SUNG)
same('\\1c after \\1vc: the letters sung', P % ('\\1vc%s\\1c%s\\kf300' % (V, G)), P % ('\\1c%s\\kf300' % G), SUNG)
same('\\1c after \\1vc: the letters to come', P % ('\\1vc%s\\1c%s\\kf300' % (V, G)), P % ('\\1c%s\\kf300' % G), TOCOME, tol=2)
same('\\2vc with \\1c: the letters sung', P % ('\\2vc%s\\1c%s\\kf300' % (V, G)), P % ('\\1c%s\\kf300' % G), SUNG)
same('\\2vc with \\1c: the letters to come', P % ('\\2vc%s\\1c%s\\kf300' % (V, G)), P % ('\\2vc%s\\kf300' % V), TOCOME)
same('\\1noise: the letters to come', P % '\\1noise(20,1)\\kf300', P % '\\kf300', TOCOME)
same('\\2noise: the letters sung', P % '\\2noise(20,1)\\kf300', P % '\\kf300', SUNG)
same('\\1vc with \\2c and \\2a: the letters to come', P % ('\\1vc%s\\2c%s\\2a&H80&\\kf300' % (V, Y)), P % ('\\2c%s\\2a&H80&\\kf300' % Y), TOCOME)
same('\\1vc with \\2c, half faded in: the letters to come', P % ('\\1vc%s\\2c%s\\fad(3000,0)\\kf300' % (V, Y)), P % ('\\2c%s\\fad(3000,0)\\kf300' % Y), TOCOME)
# a colour reached by \t on a gradient: the gradient's corners go to it, red as red (a gradient is drawn a level or two
# under the plain colour its corners share)
same('\\t(\\1c) on \\1vc, done', P % ('\\1vc%s\\t(0,100,\\1c%s)' % (WH, R)), P % ('\\1c' + R), tol=2)
same('\\t(\\c) on \\1vc, done', P % ('\\1vc%s\\t(0,100,\\c%s)' % (WH, R)), P % ('\\c' + R), tol=2)
same('\\t(\\3c) on \\3vc, done', P % ('\\3vc%s\\t(0,100,\\3c%s)' % (WH, R)), P % ('\\3c' + R), tol=2)
same('\\t(\\1c) on \\1vc, half way', P % ('\\1vc%s\\t(0,3000,\\1c%s)' % (WH, R)), P % '\\1c&H7F7FFF&', tol=2)
same('\\t(\\1c) on \\1vc of that colour changes nothing', P % ('\\1vc%s\\t(0,3000,\\1c%s)' % (RD, R)), P % ('\\1c' + R), tol=2)
# a gradient reached by \t from a plain colour
same('\\t(\\1vc) from \\c of that colour changes nothing', P % ('\\c%s\\t(0,3000,\\1vc%s)' % (R, RD)), P % ('\\1c' + R), tol=2)
same('\\t(\\1vc) from \\1c of that colour changes nothing', P % ('\\1c%s\\t(0,3000,\\1vc%s)' % (R, RD)), P % ('\\1c' + R), tol=2)
