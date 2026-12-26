"""t_light.py: the light a colour names (&HBBGGRR&@n, \\hdr<n>) changes nothing in an SDR picture: every line is drawn as
the same line without it, pixel for pixel. (What it does in an HDR pass cannot be seen through CSRI.)"""
import numpy as np; from csri import Dll
d = Dll(); W, H = 640, 360
HEAD = '[Script Info]\nScriptType: v4.00+\nPlayResX: 640\nPlayResY: 360\nScaledBorderAndShadow: yes\n\n[V4+ Styles]\nFormat: Name, Fontname, Fontsize, PrimaryColour, SecondaryColour, OutlineColour, BackColour, Bold, Italic, Underline, StrikeOut, ScaleX, ScaleY, Spacing, Angle, BorderStyle, Outline, Shadow, Alignment, MarginL, MarginR, MarginV, Encoding\nStyle: Default,Arial,72,&H00FFFFFF,&H000000FF,&H00402010,&H80000000,-1,0,0,0,100,100,0,0,1,4,3,5,10,10,10,1\n\n[Events]\nFormat: Layer, Start, End, Style, Name, MarginL, MarginR, MarginV, Effect, Text\n'
def draw(text, t=2.5):
    s = d.open((HEAD + 'Dialogue: 0,0:00:01.00,0:00:05.00,Default,,0,0,0,,' + text + '\n').encode('utf-8-sig'), None, W, H); a = s.draw(t)[..., :3].astype(int); s.close(); return a
def same(name, lit, plain, t=2.5):
    a, b = draw(lit, t), draw(plain, t); e = np.abs(a - b).max(); seen = np.abs(b - draw('', t)).max() > 0
    print('%-64s' % name, 'ok' if e == 0 and seen else 'WRONG', '| most %d%s' % (e, '' if seen else ', nothing drawn'), flush=True)
P = '{\\pos(320,180)%s}glimmer'
C = '&H60C0FF&', '&H2040FF&', '&HFFFFFF&', '&HFF8040&'
same('\\1c with @', P % ('\\1c%s@800' % C[0]), P % ('\\1c' + C[0]))
same('\\c with @', P % ('\\c%s@800' % C[0]), P % ('\\c' + C[0]))
same('\\3c and \\4c with @', P % ('\\3c%s@1000\\4c%s@400' % C[:2]), P % ('\\3c%s\\4c%s' % C[:2]))
same('\\2c with @, half sung', P % ('\\2c%s@203\\1c%s@600\\kf300' % C[:2]), P % ('\\2c%s\\1c%s\\kf300' % C[:2]))
same('@ with a fraction and with spaces', P % ('\\1c%s@812.5\\3c%s@ 400 ' % C[:2]), P % ('\\1c%s\\3c%s' % C[:2]))
same('\\hdr800', P % '\\hdr800', P % '')
same('\\hdr(800)', P % '\\hdr(800)', P % '')
same('\\~vmoe~hdr(800)', P % '\\~vmoe~hdr(800)', P % '')
same('\\hdr with a fraction', P % '\\hdr812.5', P % '')
same('\\hdr800 and colours after it', P % ('\\hdr400\\1c%s\\3c%s@1000' % C[:2]), P % ('\\1c%s\\3c%s' % C[:2]))
same('the corners of \\1vc with @', P % ('\\1vc(%s@203,%s@203,%s@1200,%s@1200)' % C), P % ('\\1vc(%s,%s,%s,%s)' % C))
same('some corners of \\3vc with @', P % ('\\3vc(%s,%s@700,%s,%s@1200)' % C), P % ('\\3vc(%s,%s,%s,%s)' % C))
same('\\1vc with @, then \\hdr400', P % ('\\1vc(%s@203,%s@203,%s@1200,%s@1200)\\hdr400' % C), P % ('\\1vc(%s,%s,%s,%s)' % C))
same('\\t to a colour with @, half way', P % ('\\t(0,3000,\\1c%s@1000)' % C[1]), P % ('\\t(0,3000,\\1c%s)' % C[1]))
same('\\t to \\hdr1000, half way', P % '\\t(0,3000,\\hdr1000)', P % '')
same('\\t to corners with @, half way', P % ('\\1vc(%s,%s,%s,%s)\\t(0,3000,\\1vc(%s@900,%s@900,%s@300,%s@300))' % (C + C[::-1])), P % ('\\1vc(%s,%s,%s,%s)\\t(0,3000,\\1vc(%s,%s,%s,%s))' % (C + C[::-1])))
NEW = ('\\mbord(5,%s,4,%s)', C[:2]), ('\\plate(16,9,12,%s,3,%s)', C[:2]), ('\\sticker(8,10,%s,4,%s)', C[:2]), ('\\extrude(20,24,%s)', C[:1]), ('\\shine(0,3000,90,16,%s)', C[2:3]), ('\\marker(40,.8,18,%s)', C[1:2])
for t, c in NEW:
    n = t[1:t.index('(')]
    same(n + ', its colours with @', P % (t % tuple(x + '@800' for x in c)), P % (t % c))
    same(n + ', a \\t to a colour with @, half way', P % (t % c + '\\t(0,3000,%s)' % (t % tuple(C[3] + '@1000' for x in c))), P % (t % c + '\\t(0,3000,%s)' % (t % tuple(C[3] for x in c))))
    for wrong in '@x', '@', '@-5', '@1e99', '@400@400': same(n + ', no number behind the @ (%s): not a tag' % wrong, P % (t % c + t % tuple(x + wrong for x in c)), P % (t % c))
same('\\r after it', P % ('\\1c%s@800\\hdr900\\r\\3c%s' % C[:2]), P % ('\\3c' + C[1]))
same('\\1c alone after it', P % ('\\1c%s@800\\1c' % C[0]), P % '')
same('with \\blend(add)', P % ('\\blend(add)\\1c%s@800\\3c%s@400' % C[:2]), P % ('\\blend(add)\\1c%s\\3c%s' % C[:2]))
same('with \\bloom', P % ('\\bloom(3,1.5)\\1c%s@800\\3c%s@400' % C[:2]), P % ('\\bloom(3,1.5)\\1c%s\\3c%s' % C[:2]))
same('with \\blend(glass)', P % ('\\blend(glass)\\1c%s@800\\3c%s@400' % C[:2]), P % ('\\blend(glass)\\1c%s\\3c%s' % C[:2]))
same('with \\rays', P % ('\\rays(60,1)\\1c%s@800' % C[0]), P % ('\\rays(60,1)\\1c' + C[0]))
same('on a card', P % ('\\3d\\fry30\\1c%s@800\\3c%s@400' % C[:2]), P % ('\\3d\\fry30\\1c%s\\3c%s' % C[:2]))
same('in the second part of a line', '{\\pos(320,180)}glim{\\1c%s@800\\3c%s@1000}mer' % C[:2], '{\\pos(320,180)}glim{\\1c%s\\3c%s}mer' % C[:2])
