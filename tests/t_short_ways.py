"""t_short_ways.py: many drawings on the screen at once are drawn a shorter way. A drawing has to look the same there as
when it is alone, and the same whichever frame was drawn before."""
import numpy as np
from csri import Dll
W, H = 301, 171; DLL = Dll(); bad = 0
HEAD = ('[Script Info]\nScriptType: v4.00+\nPlayResX: 384\nPlayResY: 288\n\n[V4+ Styles]\nFormat: Name, Fontname, Fontsize, PrimaryColour, SecondaryColour, OutlineColour, BackColour, '
        'Bold, Italic, Underline, StrikeOut, ScaleX, ScaleY, Spacing, Angle, BorderStyle, Outline, Shadow, Alignment, MarginL, MarginR, MarginV, Encoding\n'
        'Style: Bare,Arial,20,&H00FFFFFF,&H000000FF,&H00000000,&H00000000,0,0,0,0,100,100,0,0,1,0,0,5,0,0,0,1\n\n'
        '[Events]\nFormat: Layer, Start, End, Style, Name, MarginL, MarginR, MarginV, Effect, Text\n')
def script(line, others=0):
    """the line, and others that lie outside the picture"""
    say = lambda t: 'Dialogue: 0,0:00:00.00,0:00:04.00,Bare,,0,0,0,,%s\n' % t
    return DLL.open((HEAD + say(line) + say(r'{\move(-900,-900,-901,-900)\t(\fscx90)\p1}m 0 0 l 3 0 3 3 0 3') * others).encode('utf-8-sig'), None, W, H)

# the size of a drawing: rounded alike at every scale
off = []
for scale in range(202, 302):
    line = r'{\move(92,150,129,140)\bord1\fscx%d\fscy%d\t(500,900,\fscx115)\p1}m 0 0 l 1 0 1 1 0 1' % (scale, scale); a, b = script(line), script(line, 260)
    x, y = a.draw(0), b.draw(0); a.close(); b.close()
    if (x != y).any(): off.append(scale)
    assert (x != x[0, 0]).any()
bad += bool(off); print('BAD' if off else 'ok ', 'a drawing alone and among 260 others, 100 scales; different at', off)

# a turned drawing in the middle rows that crosses the top edge: the same after a jump as in a script just opened
for tags in (r'\an5\move(261,45,262,-5)', r'\an5\move(150,-9,152,30)', r'\an4\move(20,24,40,-9)', r'\an6\move(193,20,234,-28.6)', r'\an8\move(150,-9,152,30)', r'\an2\move(-9,90,30,92)'):
    line = r'{%s\fscx131\fscy87\frz18\t(3900,4000,\1c&H71F923&)\p1}m 0 0 b 6 0 6 8 0 8 l 0 0' % tags; off = 0
    for first, then in ((0.2, 3.8), (3.8, 0.2), (0.2, 3.6), (3.7, 0.4), (0.3, 3.75), (0.1, 3.5)):
        a, b = script(line), script(line); a.draw(first); off += (a.draw(then) != b.draw(then)).any(); a.close(); b.close()
    bad += bool(off); print('BAD' if off else 'ok ', tags, 'after a jump; different in', off, 'of 6')
raise SystemExit(bad)
