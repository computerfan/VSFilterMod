r"""t_mask_order.py: \mask(name,front), behind and z together with every other tag. A line that is behind the matte everywhere has to look as
if it had been drawn before the matte, and one that is in front of it everywhere as if it had no \mask; with a hidden group, front and
behind do what \mask(name,a,1,0) and \mask(name) do. So does a matte with \mask(name,...,card) on a card that is seen straight on."""
import re, numpy as np
from concurrent.futures import ThreadPoolExecutor
from csri import Dll
from head import head, T
d = Dll(); bad = 0; W, H = 480, 200
TAGS = T('layer under', 'out = rgba(1, 0.4, 0.1, edge(x - 6, y + 4) * 0.8)', name='my~under') + T('layer over', 'out = rgba(0.2, 0.6, 1, body(x, y) * 0.6)', name='my~over') + T('on fill', 'out = rgba(fract(x / 40), 0.5, 1, 1)', name='my~fill') + \
       T('on layer over; blend add', 'out = rgba(0.6, 0.3, 0.1, edge(x, y))', name='my~add') + T('on layer over; reach = 20', 'c = video(x + 6, y); out = rgba(c.r * 0.5 + 0.4, c.g, c.b, edge(x, y))', name='my~film')
TAGS = TAGS.replace(': layer under', ': on layer behind; reach = 20').replace(': layer over', ': on layer over')
def draw(lines, t=1.0, k=1):
    s = d.open((head(W, H, 'VideoFPS: 25\n' + TAGS) + ''.join('Dialogue: %d,0:00:00.00,0:00:04.00,Bare,,0,0,0,,%s\n' % x for x in enumerate(lines))).encode('utf-8-sig'), None, W * k, H * k); r = s.draw(t, (64, 48, 32))[..., :3].astype(np.float32); s.close(); return r
CAMS = [('', r'{\camera}'), ('dof', r'{\camera\dof(600,26)}'), ('shutter', r'{\camera\shutter(360)\cpos(140,100,-668)\ctarget(140,100,0)\t(0,2000,\cpos(340,100,-668)\ctarget(340,100,0))}')]
# name, tags, how far off it may be at the edges (of 255). The colours of late and layered pieces are rounded more than once
LINE = [('plain', '', 2), ('border, shadow', r'\bord4\3c&H2020C0&\shad5\4c&H00A000&', 3), ('blur', r'\bord2\3c&H2020C0&\blur4', 3), ('be', r'\be3', 2), ('see-through', r'\1a&H70&\bord3\3a&H40&', 3), ('gradient', r'\1vc(&H2010F0&,&HE04020&,&H20D060&,&HF0E0A0&)', 3), ('gradient of alpha', r'\1va(&H00&,&HC0&,&H20&,&HFF&)', 2), ('noise', r'\1noise(26,0,2,3)', 3),
        ('kf', r'\2c&H0000FF&\bord2\kf150', 3), ('ko', r'\bord3\2c&H0000FF&\ko50', 3), ('dither', r'\dither1\blur3', 3), ('extra borders', r'\mbord(3,&H00FF00&,3,&HFF0000&)', 4), ('clip', r'\clip(150,40,330,130)', 2), ('iclip, drawn', r'\iclip(m 160 0 l 300 0 260 200 200 200)', 2), ('clip, drawn', r'\clip(m 160 0 l 300 0 260 200 200 200)', 2), ('soft clip', r'\clip(150,40,330,130)\clipblur8', 3),
        ('fade', r'\fad(2000,0)', 2), ('add', r'\blend(add)', 3), ('screen', r'\blend(scr)', 3), ('multiply', r'\blend(mult)', 3), ('under', r'\~my~under()', 3), ('over', r'\~my~over()', 3), ('fill', r'\~my~fill()', 2), ('added layer', r'\~my~add()', 3), ('layer of the film', r'\~my~film()', 40), ('turned', r'\frz14\fscx80', 2), ('plate', r'\plate(8,8,6,&H503020&)', 4), ('sticker', r'\sticker(4,&HFFFFFF&)', 4), ('extrude', r'\extrude(8,45,&H303060&)', 4), ('shine', r'\shine(100,30,30,&HFFFFFF&,80)', 4), ('light', r'\mat(100,60,40,30)', 3), ('rays', r'\rays(1,.5)', 60), ('glass', r'\glass', 60), ('bloom', r'\blend(bloom)\blur10', 60)]
MATTE = [('plain', '', 2), ('border, shadow', r'\bord4\3c&H2020C0&\shad6', 3), ('blur', r'\blur6', 3), ('see-through', r'\1a&H70&\bord3\3a&H40&', 3), ('gradient of alpha', r'\1va(&H00&,&HC0&,&H20&,&HFF&)', 3), ('layers', r'\~my~under()\~my~over()', 4), ('kf', r'\2a&HFF&\kf150', 3), ('clip', r'\clip(150,40,330,130)', 2), ('dither', r'\dither1\blur6', 3)]
LAMP = r'{\light\lpos(240,20,-300)\lint120\1c&HC0E0FF&}'
def m(z, tags, how=''): return r'{\group(m%s)\3d\an5\pos(270,110,%d)\fs%d\1c&H50A8FF&%s}MATTE' % (how, z, 110 + z // 5, tags)
def l(tags, mask='', three=r'\3d'): return r'{%s\an5\pos(240,95)\fs100\1c&HF4F0E8&%s%s}LINES' % (three, tags, mask)
def one(q):
    (cn, cam), (ln, lt, a), (mn, mt, b) = q; first = [cam] + ([LAMP] if ln == 'light' else []); tol = max(a, b); out = []; name = ' + '.join(x for x in (cn, ln, mn) if x)
    def same(what, p, r):
        off = np.abs(p - r).max(2); out.append((name + ': ' + what, off.max() <= tol if tol < 40 else (off > 12).mean() < .012 and off.mean() < .5, 'most %.0f, mean %.2f' % (off.max(), off.mean())))
    D = lambda *x: draw([*first, *x])
    near, far = m(-60, mt), m(60, mt); line = l(lt, r'\mask(m,front)')
    # (rays and a glow shine over the matte, where only the letters are cut, and a layer of the film sees the matte)
    if ln not in ('rays', 'bloom', 'layer of the film'): same('behind it, as drawn before it', D(near, line), D(l(lt), near))
    same('in front of it, as without the tag', D(far, line), D(far, l(lt)))
    near, far = m(-60, mt, ',hide'), m(60, mt, ',hide'); same('behind a hidden one', D(near, line), D(near, l(lt, r'\mask(m,a,1,0)'))); same('seen only behind it', D(near, l(lt, r'\mask(m,behind)')), D(near, l(lt, r'\mask(m)')))
    same('not behind it', D(far, l(lt, r'\mask(m,behind)')), D(far)); same('z', D(near, l(lt, r'\mask(m,z,10,20)')), D(near, l(lt, r'\mask(m)')))
    # a plate over the whole picture that is seen only on the matte: the matte in the colour of the plate, with nothing of its own at the edges
    if ln == 'border, shadow' and mn not in ('layers', 'border, shadow'):
        green = lambda s: re.sub(r'(\\[1234]c)&H\w+&', r'\1&H60C040&', s.replace(r'\1c', r'\3c&H0&\4c&H0&\1c', 1)); w = m(40, mt); flat, card = r'{\an7\pos(0,0)\1c&H60C040&%s\p1}m 0 0 l 480 0 480 200 0 200', r'{\3d\an5\pos(240,100,300)\1c&H60C040&\mask(m,behind)\p1}m 0 0 l 1200 0 1200 600 0 600'
        same('all of it covered by z', D(w, flat % r'\mask(m,z,10,20)'), D(green(w))); same('all of it covered by behind', D(w, card), D(green(w)))
        same('half of it covered by z', D(w, flat % r'\1a&H80&\mask(m,z,10,20)'), (D(w) * 128 + D(green(w)) * 127) / 255)
    return out
if __name__ == '__main__':
    JOBS = [(c, x, MATTE[0]) for c in CAMS for x in LINE] + [(c, LINE[1], x) for c in CAMS for x in MATTE[1:]]
    with ThreadPoolExecutor(4) as pool:
        for r in pool.map(one, JOBS):
            for n, ok, t in r: bad += not ok; print('%-86s %s %s' % (n, 'ok' if ok else 'WRONG', t), flush=True)
    print('FAULTS' if bad else 'fine', bad)
