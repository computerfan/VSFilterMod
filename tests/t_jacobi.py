"""Compare repeated pressure updates to the general pass evaluator.
Multiplication by .25 is exact and deliberately not the recognised division."""
import numpy as np
from csri import Dll
from head import head

d = Dll()
normal = 'pr(x-px,y).r + pr(x+px,y).r + pr(x,y-px).r + pr(x,y+px).r - push(x,y).r'


def open_case(w, h, step, turns, mask='', formula=normal, other=None, high=False, plain=False):
    cell = lambda n: '1' if n == 1 else '1/%d' % n
    declarations = ('vmoe tag bench~p: on layer over; reach = 15; sim push %s every 100; '
                    'sim pr %s every 100 repeat %d\n' % (cell(other or step), cell(step), turns))
    declarations += ('vmoe formula bench~p push: out = rgba((x / 260 - .6) * .01 + body(x,y) * .005, '
                     'step(17, (x + y) % 120), 0, 1)\n')
    declarations += 'vmoe formula bench~p pr: out = ((%s) %s) %s\n' % (
        formula, '* 0.25' if plain else '/ 4', mask)
    declarations += 'vmoe formula bench~p: out = rgba(.5 + pr(x,y).r, .25, .75, 1)\n'
    if high:
        declarations = declarations.replace('body(x,y) * .005', 'body(x,y) * 9e29')
        declarations = declarations.replace('.5 + pr(x,y).r', '.5 + pr(x,y).r / 1e30')
    pic = (r'{\an7\pos(38,24)\1a&HFF&\~bench~p()\p1}m 0 0 l %d 0 %d %d 0 %d' % (w, w, h, h))
    data = head(640, 360, declarations) + 'Dialogue: 0,0:00:01.00,0:00:08.00,Bare,,0,0,0,,' + pic + '\n'
    return d.open(data.encode('utf-8-sig'), w=640, h=360)


gated = '* step(0.5, push(x, y).g)'
cases = [(287, 171, 3, 3), (271, 82, 5, 4, gated), (18, 9, 2, 13), (501, 289, 1, 9),
         (511, 307, 1, 20, gated), (569, 311, 2, 16, gated), (9, 11, 7, 64, gated),
         (339, 105, 4, 2), (254, 83, 3, 9, '', normal, 4), (328, 148, 3, 6, '* .7'),
         (385, 279, 1, 11, '', normal, None, True), (345, 279, 1, 18, gated, normal, None, True)]
for f in ('pr(x - px * 2,y)', 'pr(x + px, y)', 'pr(x, y-px)', 'push(x-px,y)'):
    cases.append((145, 122, 1, 7, '', normal.replace('pr(x-px,y)', f)))
for i, args in enumerate(cases):
    fast, ref = open_case(*args), open_case(*args, plain=True)
    try:
        for t in (1.04, 1.2, 2.42, 1.137, 2.34):
            a, b = fast.draw(t, (0, 0, 0)), ref.draw(t, (0, 0, 0))
            assert a[..., 0].max() >= 190, (i, t, 'blank')
            assert np.array_equal(a, b), (i, t, np.count_nonzero(a != b))
            print('ok', i, t)
    finally:
        fast.close()
        ref.close()
