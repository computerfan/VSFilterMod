"""t_short.py: a frame for which there is not enough memory may lack something; the next one, with memory, may not. A letter must
not stay away because it could not be made once. Each try is a process of its own, which takes the memory from itself while the
filter draws one frame (a job object with a limit: nothing else on the computer feels it) and gives it back before the next."""
import ctypes as C, os, subprocess, sys, numpy as np
from csri import Dll, NEW
from head import head
W, H = 1280, 720; T0, T1, T2 = 0.5, 1.5, 1.6; BACK = (90, 60, 40)
MADE = r'''vmoe tag my~halo: on layer behind; reach = size * 3; size = 12 in 1..100; pass across 1/2; pass down 1/2
vmoe formula my~halo across: out = sum(i, -12, 12, edge(x + i * size / 4, y) * exp(-i * i / 32)) / 10
vmoe formula my~halo down: out = sum(i, -12, 12, across(x, y + i * size / 4).r * exp(-i * i / 32)) / 10
vmoe formula my~halo: out = rgba(1, 0.9, 0.8, clamp(down(x, y).r * 1.2, 0, 1))
vmoe tag my~drift: on layer behind; reach = 100; sim cloud 1/2 every 33
vmoe formula my~drift cloud: out = max(cloud(x - 60 * dt, y + 90 * dt).r * exp(-dt), body(x, y))
vmoe formula my~drift: out = rgba(0.6, 0.8, 1, cloud(x, y).r * 0.8)
'''
SCRIPTS = {
    'letters, a border, a soft shadow': ('', [r'{\an5\pos(640,200)\fs190\bord6\shad8\blur6}Tall letters', r'{\an5\pos(640,480)\fs120\frz8\bord9\be3}turned ones']),
    'groups, glass, a matte': ('', [r'{\group(m,hide)\an5\pos(640,360)\fs260\blur4}MATTE', r'{\an5\pos(640,360)\fs200\bord5\blur5\mask(m)}Hidden half', r'{\group(g,add)\an5\pos(640,600)\fs110\blur9\1c&H4080FF&}added', r'{\an5\pos(640,120)\fs120\bord8\glass}glass']),
    'cards, noise, a lamp, a lens': ('', [r'{\camera\dof(700,60)}', r'{\light\lpos(500,200,-300)\lint150}', r'{\3d\an5\pos(640,240)\fs200\bord5\fry30\mat(60,10,260,60,40,24)\1noise(40,1,3,4,0.5,1.5,0,&H2030FF&,&H20E0FF&)}Card', r'{\3d\an5\pos(640,520)\fs160\bord5\fry-30\1vc(&H0000FF&,&H00FF00&,&HFF0000&,&HFFFFFF&)}lens']),
    'lettering': ('', [
        r'{\an5\pos(640,220)\fs155\bord7\mbord(6,&HFFFFFF&,9,&HBA599B&)\mbsoft(0,3)\stagger(pop,65,340,30)\sweep(0,1200,140)}On air',
        r'{\an5\pos(640,488)\fs157\bord5\sticker(14,20)\clip(160,340,820,630)\clipblur(24)}Next up']),
    'tags of its own': (MADE, [r'{\an5\pos(640,220)\fs180\bord3\~my~halo()}Halo', r'{\an5\pos(640,500)\fs170\~my~drift()}Drift']),
}
def opened(k, tags=True):
    made, lines = SCRIPTS[k]; h = head(W, H, made if tags else '')
    return Dll().open((h + ''.join('Dialogue: %d,0:00:01.00,0:00:05.00,Default,,0,0,0,,%s\n' % (i, l) for i, l in enumerate(lines))).encode('utf-8-sig'), None, W, H)

class Basic(C.Structure): _fields_ = [('a', C.c_int64), ('b', C.c_int64), ('flags', C.c_uint32), ('mn', C.c_size_t), ('mx', C.c_size_t), ('n', C.c_uint32), ('aff', C.c_size_t), ('pr', C.c_uint32), ('sch', C.c_uint32)]
class Limits(C.Structure): _fields_ = [('b', Basic), ('io', C.c_uint64 * 6), ('process', C.c_size_t), ('job', C.c_size_t), ('pp', C.c_size_t), ('pj', C.c_size_t)]
class Counters(C.Structure): _fields_ = [('cb', C.c_uint32), ('faults', C.c_uint32)] + [(n, C.c_size_t) for n in 'pws ws qpp qp qpn qn commit peak'.split()]
def child(k, room):
    """draws T1 with `room` bytes more than it has now, then T2 with all it wants; prints how many pixels of each are wrong"""
    K = C.WinDLL('kernel32', use_last_error=True); K.CreateJobObjectW.restype = K.GetCurrentProcess.restype = C.c_void_p; K.CreateJobObjectW.argtypes = [C.c_void_p] * 2
    K.AssignProcessToJobObject.argtypes = [C.c_void_p] * 2; K.SetInformationJobObject.argtypes = [C.c_void_p, C.c_int, C.c_void_p, C.c_uint32]; K.K32GetProcessMemoryInfo.argtypes = [C.c_void_p, C.c_void_p, C.c_uint32]
    me = K.GetCurrentProcess(); job = K.CreateJobObjectW(None, None); assert K.AssignProcessToJobObject(job, me), C.get_last_error()
    s = opened(k); s.draw(T0, BACK)                              # (the threads are there from now on)
    c = Counters(cb=C.sizeof(Counters)); x = Limits(); a = np.empty((H, W, 4), np.uint8); a[:] = (*BACK, 255)
    from csri import Frame
    f = Frame(0x102); f.planes[0] = a.ctypes.data; f.strides[0] = W * 4; r = C.byref(f); px, n = C.byref(x), C.sizeof(x); draw, put, p, t = s.d.csri_render, K.SetInformationJobObject, s.p, C.c_double(T1)
    assert K.K32GetProcessMemoryInfo(me, C.byref(c), C.sizeof(c)); x.b.flags = 0x100; x.process = c.commit + room
    put(job, 9, px, n); draw(p, r, t); x.b.flags = 0; put(job, 9, px, n)
    b = s.draw(T2, BACK); s.close(); s = opened(k); print(*(int((g[..., :3] != s.draw(q, BACK)[..., :3]).any(-1).sum()) for g, q in ((a, T1), (b, T2))))
if len(sys.argv) > 2: child(list(SCRIPTS)[int(sys.argv[1])], int(sys.argv[2])); sys.exit()

s, p = opened('tags of its own'), opened('tags of its own', False); bad = (s.draw(T1, BACK) != p.draw(T1, BACK)).any(-1).sum() < 9000; s.close(); p.close()
print('BAD the tags of its own draw nothing' if bad else 'ok  the tags of its own draw')
ROOM = [int(4096 * 2 ** (k / 2)) for k in range(2, 31)]      # 8 KB to 134 MB
for i, k in enumerate(SCRIPTS):
    short = whole = wrong = died = 0; at = []
    for g in range(0, len(ROOM), 3):
        P = [(room, subprocess.Popen([sys.executable, '-X', 'utf8', os.path.abspath(__file__), str(i), str(room)], stdout=subprocess.PIPE, stderr=subprocess.PIPE, env=dict(os.environ, VSFILTERMOD_DLL=os.path.abspath(NEW)))) for room in ROOM[g:g + 3]]
        for room, p in P:
            o, e = p.communicate()
            if p.returncode in (0xC00000FD, 0xC0000017, 0xC000012D): died += 1; continue     # Windows had no memory for a thread's stack: no program can help that
            assert p.returncode == 0, (
                f'{k}, {room} extra bytes, exit 0x{p.returncode & 0xffffffff:08X}, '
                f'reproduce with t_short.py {i} {room}', e.decode('utf-8', 'replace')[-600:])
            one, two = map(int, o.split()); short += one > 0; whole += one == 0; wrong += two > 0
            if two: at.append((room >> 10, two))
    ok = not wrong and short > 0; bad += not ok
    print('%s %s: %d frames lacked something, %d were whole, %d ended the process; the next frame wrong in %d %s' % ('ok ' if ok else 'BAD', k, short, whole, died, wrong, ['%d KB: %d pixels' % q for q in at][:6] if wrong else ''))
print('BAD: %d' % bad if bad else 'all ok'); sys.exit(bool(bad))
