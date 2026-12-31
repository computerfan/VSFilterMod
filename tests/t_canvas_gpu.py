"""t_canvas_gpu.py: words that the GPU puts onto the frame (CanvasClient.h) give the picture of the processor, bit for bit: every
blend mode over every other, clips, gradients, patterns, mattes, groups and cards, glass, and lines between them that the
processor still draws. Glows and rays are worked out in floats, and may be 1 level apart. And what the filter does when the frame grows, when the
session ends, and when the GPU cannot be had.

Without a GPU that can do it (as on GitHub) the processor draws all of this once more, at fewer moments."""
import os, re, subprocess, sys, tempfile, time
import ctypes as C
import numpy as np
from csri import Dll, Frame
from head import head

W, H = 1280, 720
TIMES = [1.3 + k * .41 for k in range(5)]
MODES = 'normal over add sub mult scr diff rsub isub soft hard color lum dodge burn'.split()


def line(tags, text='', layer=0, style='Default'):
    return 'Dialogue: %d,0:00:01.00,0:00:09.00,%s,,0,0,0,,{%s}%s\n' % (layer, style, tags, text)


def rows(tags, text='Canvas', y=150, step=140, n=4, layer=0):
    return ''.join(line(r'\an5\move(%d,%d,%d,%d)\fs%d' % (400 + 90 * k, y + step * k, 420 + 90 * k, y - 9 + step * k, 150 - 12 * k) + tags, text, layer) for k in range(n))


BARS = ''.join(line(r'\an7\pos(%d,0)\bord0\shad0\1c&H%06X&\1a&H%02X&\p1' % (k * 80, (k * 2654435 + 0x203040) & 0xffffff, k * 9), 'm 0 0 l 64 0 90 720 10 720', -1) for k in range(16))
CORNERS = r'\1vc(&HFFD0A0&,&H2010FF&,&H80A0FF&,&HC0FFC0&)\1va(&H00&,&H60&,&H20&,&H90&)\3vc(&H102030&,&HC02010&,&H20A0F0&,&H008040&)'
SCENES = {
    'plain': rows(r'\1c&H40C0FF&\bord6\shad8\3c&H602010&\4a&H60&'),
    'soft': rows(r'\blur4\1a&H40&\bord9\shad12\3a&H30&\fad(600,900)') + rows(r'\be2\1c&H20FF80&', 'edges', 90),
    'karaoke': rows(r'\2c&H20C0FF&\bord4\kf90', r'Ka{\kf120}ra{\k90}oke{\ko80}!'),
    'many': ''.join(rows(r'\fs30\bord2\shad2\1c&H%06X&' % (k * 77777 % 0xffffff), 'many small words %d' % k, 30 + 9 * k, 150) for k in range(60)),
    'large': ''.join(line(r'\an7\pos(%d,%d)\bord0\shad0\1a&HC0&\1c&H%06X&\p1' % (-40 + k * 3, k * 2, k * 654321 % 0xffffff), 'm 0 0 l 1300 0 1300 730 0 730') for k in range(24)),
    'edges of the frame': line(r'\an5\pos(0,0)\bord8\shad9', 'corner') + line(r'\an5\pos(1279,719)\bord8\shad9', 'corner') + line(r'\an5\pos(640,-20)', 'over') + line(r'\an5\pos(1290,360)\frz90', 'side'),
    'corners': rows(CORNERS + r'\bord7\shad5'),
    'noise': rows(r'\1noise(80,0.4,3,1,0,1.6,&H8040FF&,&HFFC060&,&HF8F0FF&)\bord5') + rows(r'\1a&H50&\1noise(12,0,2,3,0.8,1.4,0,1,&H301008&,&HF0A040&,&HFFFFFF&)', 'fine', 220),
    'clip': rows(r'\clip(200,100,900,500)\bord6\shad6') + rows(r'\iclip(m 200 200 l 900 230 700 420 220 400)\bord6\shad6\1c&H00FFFF&', 'vector', 200) + rows(r'\clip(m 100 300 b 500 100 900 100 1200 600 l 300 700)' + CORNERS, 'both', 260),
    'large borders without their fill': ''.join(line(r'\an7\move(%d,%d,%d,%d)\1a&HFF&\shad0\bord%d\p1' % (60 + 30 * k, 60 + 20 * k, 90 + 30 * k, 80 + 20 * k, 4 + 5 * k), p, k) for k, p in enumerate(('m 0 0 l 900 0 900 400 0 400', 'm 0 200 b 0 -60 900 -60 900 200 b 900 460 0 460 0 200'))),
    'soft clip': rows(r'\clip(200,100,900,500,40)\bord6\shad6'),
    'cards': line(r'\camera\cpos(640,360,-1100)\ctarget(640,360,0)') + rows(r'\3d\fry30\frx20\bord5\shad5' + CORNERS) + line(r'\light\lpos(300,60,-340)\lint130\1c&HA5E7FF&') + rows(r'\3d\mat(60,10,260,60,40,24)\fry18', 'lit', 220),
    'group': rows(r'\group(a)\bord5', 'group') + rows(r'\group(a)\1c&H00FFFF&\blend(add)', 'light', 200) + rows(r'\bord3', 'frame', 90),
    'matte': rows(r'\mask(a)\1c&HFF60FF&\bord6', 'matte', layer=1) + rows(r'\group(a,hide)', 'AAAAA') + rows(r'\mask(a,l)\1c&H60FF60&', 'matte', 210, layer=2) + rows(r'\mask(a,rgb,1,0)\bord5', 'colour', 230, layer=3),
    'between': ''.join(rows(r'\bord4\1c&H%06X&' % (k * 1234567 % 0xffffff), 'row %d' % k, 100 + 30 * k, layer=2 * k) + line(r'\an5\pos(%d,300)\bord0\blend(bloom)\bloom(14,60,3)\1c&HFF8040&' % (300 + 150 * k), 'glow', 2 * k + 1) for k in range(4)) +
               line(r'\an5\pos(640,500)\fs150\bord0\blend(glass)\glass(6,60,2,70)', 'Glass', 9) + rows(r'\dither1\bord0' + CORNERS, 'dither', layer=10) + rows(r'\bord0\shad0\rays(1.2,2)', 'ray', layer=11) + rows(r'\bord5', 'last', layer=12),
    'above white': rows(r'\1c&HFFFFFF&@400n\bord4\3c&H4080FF&@90n', 'light'),
}
GLOW = r'\bord0\blend(bloom)\bloom(%s)'
SCENES.update({
    'glow': rows(GLOW % '14,60,3' + r'\1c&HFF8040&') + rows(r'\bord5', 'over it', 90, layer=1),
    'glow, one level': rows(GLOW % '9,80,1' + r'\1c&H40A0FF&') + rows(GLOW % '0.6,90,1' + r'\1c&H60FF60&', 'narrow', 220),
    'glow, eight levels': rows(GLOW % '3,40,8,0.8' + r'\1c&HFFC080&'),
    'glow, wide': line(r'\an5\pos(640,360)\fs200' + GLOW % '60,70,4' + r'\1c&HF0A0FF&', 'Wide'),
    'glows that share': ''.join(line(r'\an5\move(%d,%d,%d,%d)\fs60' % (90 + 61 * k, 90 + 170 * (k % 4), 99 + 61 * k, 83 + 170 * (k % 4)) + GLOW % ('12,%d,4' % (30 + 9 * (k % 5))) + r'\1c&H%06X&\1a&H%02X&' % ((k * 3344551 + 0x4080FF) & 0xffffff, 12 * (k % 7)), 'Aa') for k in range(19)),
    'glows of all kinds': ''.join(line(r'\an5\pos(%d,%d)\fs70' % (110 + 150 * (k % 8), 120 + 160 * (k // 8)) + GLOW % ('%s,70,%d,%s' % ((4, 9.5, 21, 0.5, 33)[k % 5], k % 6 + 1, (0.4, 0.6, 1)[k % 3])) + r'\1c&H%06X&' % ((k * 5550123 + 0xFF6020) & 0xffffff), 'Bb') for k in range(32)),
    'glow at the edges': line(r'\an5\pos(0,0)' + GLOW % '20,90,5', 'corner') + line(r'\an5\pos(1279,719)' + GLOW % '20,90,5', 'corner') + line(r'\an5\pos(1300,360)\frz90' + GLOW % '8,90,3', 'side'),
    'glow in colours': rows(GLOW % '10,80,4' + CORNERS) + rows(GLOW % '6,80,3' + r'\2c&H20C0FF&\kf90', r'Ka{\kf120}ra{\k90}oke', 210),
    'glow of borders': rows(r'\bord7\shad6\blend(bloom)\bloom(11,60,4)\3c&HFF6020&\4c&H20FFA0&\1a&HFF&') + rows(r'\bord5\blend(bloom)\bloom(7,60,3)\3c&H3080FF&', 'both', 210),
    'glow in a clip': rows(GLOW % '16,80,4' + r'\clip(200,100,900,500)') + rows(GLOW % '9,80,4' + r'\iclip(m 200 200 l 900 230 700 420 220 400)', 'vector', 210) + rows(GLOW % '9,60,3' + r'\clip(150,90,1000,600,50)', 'soft', 250),
    'glow in a group': rows(r'\group(a)\bord3' , 'group') + rows(r'\group(a)' + GLOW % '13,80,4' + r'\1c&H00FFFF&', 'light', 200) + rows(r'\bord3', 'frame', 90),
    'glow as a matte': rows(r'\group(a,hide)' + GLOW % '13,90,4', 'AAAAA') + rows(r'\mask(a,l)\1c&H60FF60&\bord4', 'matte', layer=1) + rows(r'\mask(a)' + GLOW % '6,90,2', 'glows', 210, layer=2),
    'glows of words with a matte': rows(r'\group(a,hide)\bord20', 'AAAAA') + ''.join(rows(r'\mask(a)' + GLOW % '30,45,4' + r'\1c&H%06X&' % (k * 3456789 % 0xffffff), 'glow %d' % k, 130 + 25 * k, layer=1) for k in range(5)),
    'glow on cards': line(r'\camera\cpos(640,360,-1100)\ctarget(640,360,0)') + rows(r'\3d\fry30\frx20' + GLOW % '12,80,4' + CORNERS),
    'glows and pieces': ''.join(rows(r'\bord4\1c&H%06X&' % (k * 1234567 % 0xffffff), 'row %d' % k, 100 + 30 * k, layer=2 * k) + rows(GLOW % ('%d,60,%d' % (6 + 4 * k, 5 - k)) + r'\1c&HFF8040&', 'glow', 140 + 40 * k, layer=2 * k + 1) for k in range(4)),
    'glow of dots': ''.join(line(r'\an7\pos(%d,%d)\shad0' % (k * 173 % 1270, k * 97 % 710) + GLOW % '5,90,4' + r'\1c&H%06X&\p1' % ((k * 999331 + 0x80) & 0xffffff), 'm 0 0 l 5 0 5 5 0 5') for k in range(300)),
})
SCENES.update({
    'rays': rows(r'\bord0\shad0\rays(1.2,2)') + rows(r'\bord5\rays(0.5,3,3)\1c&H40C0FF&\3c&H802010&', 'bordered', 210),
    'rays from a point': rows(r'\bord0\rays(1,2.5,4,640,-120)\1c&H60E0FF&') + rows(r'\bord3\rays(0.4,2,2,1500,900)\1c&HFF9040&', 'far', 220) + line(r'\an5\pos(640,360)\fs170\rays(0.8,1.5,0,640,360)', 'whole'),
    'rays, long and short': line(r'\an5\pos(640,200)\fs160\rays(6,2,5)\1c&H80FFFF&', 'Long') + line(r'\an5\pos(640,520)\fs120\rays(0.08,4,1)', 'short'),
    'rays at the edges': line(r'\an5\pos(0,0)\rays(1.5,2,3)', 'corner') + line(r'\an5\pos(1279,719)\rays(1.5,2,3)', 'corner') + line(r'\an5\pos(1330,360)\rays(2,3,3,1500,360)', 'side') + line(r'\an5\pos(-200,360)\rays(1,2,3)', 'out'),
    'rays in colours': rows(r'\bord0\rays(0.9,2,3)' + CORNERS) + rows(r'\2c&H20C0FF&\rays(0.7,3,2)\kf90', r'Ka{\kf120}ra{\k90}oke', 210) + rows(r'\1a&H70&\rays(0.8,3,3,300,100)', 'faint', 270),
    'rays in a clip': rows(r'\clip(200,100,900,500)\rays(1.3,2,3)') + rows(r'\iclip(m 200 200 l 900 230 700 420 220 400)\rays(0.9,2.5,2,640,0)', 'vector', 210),
    'rays in a group': rows(r'\group(a)\bord3', 'group') + rows(r'\group(a)\rays(1,2,3)\1c&H00FFFF&', 'light', 200) + rows(r'\bord3', 'frame', 90),
    'rays of other modes': rows(r'\blend(add)\rays(0.7,2,3)\1c&H804020&') + rows(r'\blend(scr)\rays(0.7,2,3,640,800)\1c&H4080C0&', 'screen', 210),
    'rays, glows and pieces': ''.join(rows(r'\rays(%.1f,2,3)\1c&H%06X&' % (.5 + .4 * k, k * 1234567 % 0xffffff), 'row %d' % k, 100 + 30 * k, layer=3 * k) + rows(GLOW % ('%d,60,%d' % (6 + 4 * k, 5 - k)) + r'\1c&HFF8040&', 'glow', 140 + 40 * k, layer=3 * k + 1) + rows(r'\bord4', 'piece', 180 + 40 * k, layer=3 * k + 2) for k in range(3)),
})
GLASS = r'\bord0\shad0\blend(glass)\glass(%s)'
CARD = line(r'\camera\cpos(640,360,-1100)\ctarget(640,360,0)') + line(r'\light\lpos(300,60,-340)\lint130\1c&HA5E7FF&') + line(r'\light\lpos(1100,700,-200)\lint90\1c&HFFA060&')
SCENES.update({
    'glass': rows(r'\bord4\1c&H40A0FF&', 'under it', 170) + rows(GLASS % '6,60,2,70', 'Glass', layer=1) + rows(r'\bord2\1c&H60FF60&', 'over it', 210, layer=2),
    'glass, no bevel': rows(GLASS % '9,80') + rows(GLASS % '-14,30' + r'\1a&H50&\1c&H80E0FF&', 'inward', 210),
    'glass, wide bevels': rows(GLASS % '20,70,14,30' + r'\1c&HFFC080&') + rows(GLASS % '120,50,30' + r'\1c&HE0FFE0&', 'far', 215),
    'glass, letter by letter': ''.join(line(r'\an5\pos(%d,%d)\fs120' % (90 + 58 * k, 200 + 90 * (k % 5)) + GLASS % '8,60,3,20' + r'\1c&H%06X&' % ((k * 3344551 + 0x80C0FF) & 0xffffff), 'ABCDEFGHIJKLMNOPQRS'[k], k) for k in range(19)),
    'glass over glass': ''.join(rows(GLASS % ('%d,50,%d,%d' % (5 + 4 * k, 2 * k, 20 * k)) + r'\1c&H%06X&' % ((k * 2654435 + 0xC0D0E0) & 0xffffff), 'over glass', 120 + 25 * k, layer=2 * k) + rows(r'\bord2\fs40', 'between', 130 + 25 * k, layer=2 * k + 1) for k in range(5)),
    'glass at the edges': line(r'\an5\pos(0,0)' + GLASS % '30,60,6', 'corner') + line(r'\an5\pos(1279,719)' + GLASS % '30,60,6', 'corner') + line(r'\an5\pos(1300,360)\frz90' + GLASS % '200,60,3', 'side'),
    'glass in colours': rows(GLASS % '7,60,3,40' + CORNERS) + rows(GLASS % '6,60,2' + r'\2c&H20C0FF&\kf90', r'Ka{\kf120}ra{\k90}oke', 210) + rows(GLASS % '5,40,4,60' + r'\1noise(80,0.4,3,1,0,1.6,&H8040FF&,&HFFC060&,&HF8F0FF&)', 'noise', 270),
    'glass in a clip': rows(GLASS % '9,60,3' + r'\clip(200,100,900,500)') + rows(GLASS % '9,60,3,30' + r'\iclip(m 200 200 l 900 230 700 420 220 400)', 'vector', 210) + rows(GLASS % '9,60,3' + r'\clip(150,90,1000,600,50)', 'soft', 250),
    'glass, soft and faint': rows(GLASS % '9,60,3' + r'\blur4') + rows(GLASS % '9,60,3,50' + r'\fad(900,900)\1a&H60&', 'faint', 210),
    'glass borders': rows(r'\bord9\shad7\blend(glass)\glass(8,60,3,30)\3c&HFFC0A0&\1a&H40&'),
    'glass in a group': rows(r'\group(a)\bord3\1a&H40&', 'group') + rows(r'\group(a)' + GLASS % '9,60,3' + r'\1c&H80FFFF&', 'pane', 180, layer=1) + rows(r'\group(a)' + GLASS % '9,70,4,60', 'body', 240, layer=2) + rows(r'\bord3', 'frame', 90, layer=3),
    'glass on lit cards': CARD + rows(r'\3d\fry30\frx20\mat(60,10,260,60,40,24)' + GLASS % '8,60,5,40' + r'\1c&HFFE0C0&') + rows(r'\3d\frx-25\mat(30,60,90,80,20,40)' + GLASS % '12,80,8,70' + CORNERS, 'colours', 210, layer=1) + rows(r'\bord3', 'over it', 260, layer=2),
    'glass and all the rest': rows(r'\bord4\rays(1,2,3)', 'rays') + rows(GLOW % '12,60,4' + r'\1c&HFF8040&', 'glow', 180, layer=1) + rows(GLASS % '10,60,4,30', 'glass', 160, layer=2) + rows(r'\blend(add)\1c&H402010&', 'add', 220, layer=3) + rows(GLASS % '10,60,4', 'once more', 190, layer=4) + rows(r'\rays(0.5,2)\1c&HFFFF80&', 'rays', 250, layer=5) + rows(GLOW % '6,60,3', 'glow', 270, layer=6),
})
# rays from the lamps behind a card, from glass, and those that a lens takes with the letters
LIT, CAMERA = r'\3d\mat(60,10,260,60,40,24)', r'\camera\cpos(640,360,-1100)\ctarget(640,360,0)'
LAMPS = line(r'\light\lpos(500,250,300)\lint130\1c&HA5E7FF&') + line(r'\light\ltype1\lpos(900,600,420)\ltarget(640,360,0)\lcone70\lfall(1,300,900)\lint110\1c&HFFA060&') + line(r'\light\ltype3\lint30')
SCENES.update({
    'rays of a lamp': line(CAMERA) + line(r'\light\lpos(640,300,300)\lint130') + rows(LIT + r'\fry30\rays(0.9,2,3)', 'lit') + rows(r'\bord4', 'over them', 210, layer=1),
    'rays of several lamps': line(CAMERA) + LAMPS + rows(LIT + r'\fry30\frx15\bord3\rays(0.9,0.6,3)' + CORNERS, 'lamps') + rows(LIT + r'\fry-20\rays(0.5,1,2)', 'again', 220, layer=1),
    'rays of a lamp far away': line(CAMERA) + line(r'\light\ltype2\lpos(640,-400,2000)\ltarget(640,360,0)\lint120') + rows(LIT + r'\fry20\rays(0.9,0.5,3)', 'far'),
    'rays of lamps, seen flat': line(CAMERA + r'\ortho1') + LAMPS + rows(LIT + r'\fry30\rays(0.9,0.5,3)', 'flat'),
    'glass with rays': rows(r'\bord4\1c&H40A0FF&', 'under it', 170) + rows(GLASS % '6,60,2,70' + r'\rays(0.8,0.6,2)', 'Glass', layer=1) + rows(GLASS % '9,60,3,40' + r'\rays(0.6,2,2,640,-100)\1c&HFFE080&', 'pointed', 215, layer=2) + rows(r'\bord2', 'over it', 250, layer=3),
    'glass with rays of lamps': line(CAMERA) + LAMPS + rows(LIT + r'\fry20' + GLASS % '5,50,1.5,90,25' + r'\rays(0.5,0.22,2)\1c&HFFF0E8&\1a&H30&', 'Glass') + rows(LIT + r'\fry-14\frx9' + GLASS % '8,60,4,40' + r'\rays(0.9,0.5,3)', 'panes', 200, layer=1) + rows(r'\bord3', 'over it', 240, layer=2),
})


# a card a row, each at its own distance from what is in focus: from sharp to very soft
def deep(tags, text, y=150, layer=0):
    return ''.join(rows(LIT + r'\fry%d\z%d' % (12 - 8 * k, z) + tags, text, y + 140 * k, n=1, layer=layer) for k, z in enumerate((-160, 40, 260, 620)))


for name, dof in {'a soft lens': '1100,26,0,0,1.6,1', 'an even lens': '1100,40', 'a lens of six blades': '1100,70,6,20', 'a wide soft lens': '1100,220,5,0,1.2,.6', 'a very wide lens': '1100,420'}.items():
    SCENES['rays through ' + name] = line(CAMERA + r'\dof(%s)' % dof) + LAMPS + deep(r'\rays(0.9,0.4,2)\1c&HFFF0E8&', 'letters') + deep(GLASS % '5,50,1.5,90,25' + r'\rays(0.5,0.22,2)', 'glass', 215, 1)
# a soft lens is two irises. Up to some width the even one is worked out at full size, while the other is made smaller
for strength in (45, 60, 80, 105, 140, 180):
    SCENES['rays through a soft lens, %d' % strength] = line(CAMERA + r'\dof(1100,%d,0,0,1,1)' % strength) + deep(r'\rays(0.9,2,3)' + CORNERS, 'letters')
LENS = line(CAMERA + r'\dof(1100,90,0,0,0.8,.3)')
SCENES.update({
    'rays through a lens, no lamps': LENS + deep(r'\rays(0.9,2,3)' + CORNERS, 'colours') + deep(r'\bord4\rays(0.6,2,2,300,-60)\1c&H60C0FF&\3c&H802010&', 'pointed', 210, 1),
    'rays through a lens, in a clip': LENS + LAMPS + deep(r'\rays(0.9,0.5,3)\clip(200,100,900,500)', 'clip') + deep(r'\rays(0.9,0.5,3)\iclip(m 200 200 l 900 230 700 420 220 400)', 'vector', 215, 1),
    'rays through a lens, in a group': LENS + LAMPS + deep(r'\group(a)\rays(0.9,0.5,3)', 'group') + deep(r'\group(a)' + GLASS % '6,60,3' + r'\rays(0.6,0.4,2)', 'glass', 210, 1) + rows(r'\bord3', 'frame', 90, layer=2),
    'rays through a lens, at the edges': LENS + LAMPS + line(LIT + r'\an5\pos(0,0)\z300\rays(1,0.8,3)', 'corner') + line(LIT + r'\an5\pos(1279,719)\z300\rays(1,0.8,3)', 'corner') + line(LIT + r'\an5\pos(1400,360)\z-200\rays(2,1.5,3,1500,360)', 'side'),
    'rays that move': line(CAMERA + r'\dof(1100,40)\shutter180\t(\cpos(-2600,900,-1100))') + LAMPS + deep(r'\rays(0.9,0.5,3)', 'moves') + deep(r'\bord4' + CORNERS, 'colours', 215, 1),
    'lens and all the rest': LENS + LAMPS + deep(r'\bord4\rays(1,0.6,3)', 'rays') + deep(GLOW % '12,60,4' + r'\1c&HFF8040&', 'glow', 180, 1) + deep(GLASS % '10,60,4,30' + r'\rays(0.5,0.3,2)', 'glass', 160, 2) + rows(r'\blend(add)\1c&H402010&', 'add', 220, layer=3),
})
# What a group holds goes onto the frame in one piece, by the mode of the group
UNDER = rows(r'\bord5\1c&H60E0A0&\3c&H203080&', 'frame') + rows(GLOW % '8,60,3' + r'\1c&HFF8040&', 'glow', 240)
SCENES.update({'layer ' + m: rows(r'\bord5\1c&H60E0A0&\3c&H203080&', 'frame') + rows(r'\group(a,%s)\1c&H40C0FF&\1a&H30&\bord6\3c&H802010&\blur2' % m, 'layer', 190, layer=1) + rows(r'\group(a,%s)\blend(add)\1c&H402060&' % m, 'light', 210, layer=1) for m in MODES})
SCENES.update({
    'layers that take turns': ''.join(rows(r'%s\bord4\1c&H%06X&\1a&H20&' % (('', r'\group(a)', r'\group(b,scr)')[k % 3], k * 1234567 % 0xffffff), 'row %d' % k, 80 + 22 * k, layer=k) for k in range(9)),
    'glass in a layer and over it': UNDER + rows(r'\group(a)\bord4\1c&H40A0FF&', 'layer', 170, layer=1) + rows(r'\group(a)' + GLASS % '6,60,2,70', 'Glass', 200, layer=2) + rows(GLASS % '9,60,3,40', 'above', 230, layer=3) + rows(r'\bord2', 'last', 260, layer=4),
    'more layers than fit': ''.join(rows(r'\group(g%d%s)\bord3\1c&H%06X&' % (k, ('', ',mult', ',over')[k % 3], k * 2345671 % 0xffffff), 'layer %d' % k, 60 + 18 * k, layer=k) for k in range(11)),
    'a layer that is read once it lies there': rows(r'\group(a)\bord5', 'layer') + rows(r'\mask(a)\1c&H4040FF&\bord6', 'matte', 180, layer=1) + rows(r'\bord3', 'frame', 220, layer=2),
    'mattes of a hidden group': rows(r'\group(a,hide)\1c&H40C0FF&', 'AAAAA') + rows(r'\group(b,hide)\mask(a)\bord6', 'both', 170, layer=1) + ''.join(rows(r'\mask(%s)\1c&H%06X&\bord4' % ('a,l' if k % 2 else 'b', k * 3456789 % 0xffffff), 'matte %d' % k, 160 + 20 * k, layer=2 + k) for k in range(6)),
    'a layer of light': UNDER + rows(r'\group(a)' + GLOW % '13,80,4' + r'\1c&H00FFFF&', 'glow', 180, layer=1) + rows(r'\group(a)\rays(1,2,3)\1c&H00FFFF&', 'rays', 210, layer=1),
})
# in a group a mode changes what the group holds, and nothing beside it
for m in MODES:
    if m == 'normal': continue
    SCENES['in a group, blend ' + m] = (rows(r'\group(a)\bord4\1c&H40A0E0&', 'under') + rows(r'\group(a)\1a&H50&\bord0' + CORNERS, 'thin', 170) +
        rows(r'\group(a)\bord3\blend(%s)\1c&H50B0F0&\3c&HA04020&' % m, 'over it', 120, layer=1) + rows(r'\group(a)\1a&H60&\blend(%s)' % m + CORNERS, 'and more', 200, layer=2))
SCENES['in a group, modes with rays'] = rows(r'\group(a)\bord4\1c&H40A0E0&', 'under') + rows(r'\group(a)\blend(add)\rays(0.9,2,3)\1c&H804020&', 'light', 130, layer=1) + rows(r'\group(a)' + GLOW % '8,60,3', 'glow', 190, layer=2)
for m in MODES:
    SCENES['blend ' + m] = rows(r'\blend(%s)\1c&H3060F0&\3c&H80E020&\1a&H20&\bord7\shad9\4c&HC040A0&\4a&H30&' % m) + rows(r'\blend(%s)' % m + CORNERS, 'corners', 210)


# Two modes, glows and rays are worked out in floating point, and may round a tie the other way. The fourth channel, how much of
# the film still shows, is a quotient of two colours, so there it is the colours alone that are compared
def floats(name): return re.match('(in a group, )?(blend (color|lum)|modes)|layer (color|lum)|glass in a layer|a layer of light|glow|rays|between|glass and all|glass with rays|lens', name)
# Those of which the processor still draws a part
PART = 'more layers|once it lies|matte|between|above white|move'


def film(w=W, h=H):
    y, x = np.mgrid[0:h, 0:w]
    a = np.empty((h, w, 4), np.uint8)
    a[..., 0] = x * 255 // w; a[..., 1] = y * 255 // h; a[..., 2] = (x // 24 + y // 24) % 2 * 90 + 60; a[..., 3] = 255
    return a


def child(log):
    dll = Dll()

    def draw(s, t, back):
        a = back.copy(); f = Frame(0x102); f.planes[0] = a.ctypes.data; f.strides[0] = a.shape[1] * 4
        s.d.csri_render(s.p, C.byref(f), t)
        return a

    def said():
        sys.stderr.flush()
        with open(log, encoding='utf-8', errors='replace') as f: return f.read().rpartition('--- ')[2]
    # (a large frame after small ones, and small ones again: the room is made anew)
    todo = [(k, W, H) for k in SCENES] + [('many', 1920, 1088), ('plain', 640, 360), ('group', 1001, 531)]
    times, none = TIMES, False
    for name, w, h in todo:
        # (known after the first one)
        if none and os.environ.get('VSFILTERMOD_GPU_STAGING'): break
        if none: times = TIMES[2::2]
        data, back = (head(W, H, '') + BARS + SCENES[name]).encode('utf-8-sig'), film(w, h)
        os.environ['VSFILTERMOD_CANVAS_BACKEND'] = 'cpu'
        s = dll.open(data, w=w, h=h); want = [draw(s, t, back) for t in times]; s.close()
        os.environ['VSFILTERMOD_CANVAS_BACKEND'] = 'vulkan'
        print('--- ' + name, file=sys.stderr, flush=True)
        s = dll.open(data, w=w, h=h); worst = pixels = over = 0; end = time.time() + 6; k = 3 if floats(name) else 4

        def both():
            nonlocal worst, pixels, over
            for t, a in zip(times, want):
                d = np.abs(draw(s, t, back).astype(int) - a.astype(int))[..., :k].max(axis=2); worst = max(worst, int(d.max())); pixels += int((d > 0).sum()); over += int((d > 1).sum())
        both()
        while re.search('launch|busy', said()) and not re.search('ready|fallback|unavailable', said()) and time.time() < end: time.sleep(.02); draw(s, times[0], back)
        if not none: both(); both()
        s.close(); words = said(); none = none or 'unavailable' in words
        shown = any((a != back).any() for a in want)
        print('%s, %d x %d: %s, worst %d, %d pixels, %d by more than 1, GPU %d, left %d (%s)' % (name, w, h, 'shown' if shown else 'NOTHING', worst, pixels, over, len(re.findall('canvas (?:render|checked)', words)), len(re.findall('left to the processor', words)), ' '.join(re.findall('fallback|mismatch|error|unavailable', words))), flush=True)


def run(**more):
    env = {k: v for k, v in os.environ.items() if not k.startswith('VSFILTERMOD_') or k == 'VSFILTERMOD_DLL'}
    env.update(VSFILTERMOD_LIST='1', VSFILTERMOD_CANVAS_BACKEND='vulkan', VSFILTERMOD_CANVAS_TRACE='1', PYTHONIOENCODING='utf-8', **more)
    n, log = tempfile.mkstemp(prefix='vsfm_t_canvas_gpu_', suffix='.txt')
    try:
        r = subprocess.run([sys.executable, '-X', 'utf8', os.path.abspath(__file__), log], env=env, stdout=subprocess.PIPE, stderr=n, encoding='utf-8', errors='replace', timeout=300)
        with open(log, encoding='utf-8', errors='replace') as f: words = f.read()
        return r.returncode, r.stdout, words
    finally:
        os.close(n); os.remove(log)


if __name__ == '__main__':
    if len(sys.argv) > 1:
        child(sys.argv[1]); sys.exit()
    bad = 0
    # once more with the picture copied through a buffer of the driver
    for more in ({}, {'VSFILTERMOD_GPU_STAGING': '1'}):
        code, out, words = run(**more)
        has = 'canvas ready' in words
        device = re.search(r'canvas device (.*)', words)
        print('GPU: %s, %s' % (device.group(1).strip() if device else 'none', ' '.join(sorted(set(re.findall('ready-(\\w+)', words))))))
        if code: bad += 1; print('WRONG: ended with %d' % code, words[-2000:])
        if not re.search('canvas (launch|unavailable)', words): bad += 1; print('WRONG: the GPU was never asked for')
        for q in out.splitlines():
            m = re.match(r'(.*): (\w+), worst (\d+), (\d+) pixels, (\d+) by more than 1, GPU (\d+), left (\d+) \((.*)\)', q)
            ok = m.group(2) == 'shown' and m.group(8) in (('',) if has else ('', 'unavailable')) and (not has or int(m.group(6)) > 0) and (m.group(7) == '0' or bool(re.search(PART, q))) and \
                (int(m.group(3)) <= (1 if floats(q) else 0))
            bad += not ok; print('ok   ' if ok else 'WRONG', q)
    sys.exit(bad > 0)
