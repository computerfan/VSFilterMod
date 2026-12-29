"""t_madvr.py: subtitles beside madVR. How the filter comes into a player's graph: with sound and without, with another renderer, beside the
filter in the video. And its drawing there, over a black and over a white picture, held against the one that Aegisub gets."""
import os, random, sys, tempfile, time
import numpy as np
from bench_particles import header, make
from csri import Dll
from madvr import AUTO, IN_VIDEO, Graph, Renderer, Screen, is_directvobsub, pins
from player import Settings

bad = done = 0
def check(ok, what):
    global bad, done
    done += 1; bad += not ok; print('ok ' if ok else 'BAD', what, flush=True)

LINE = 'Dialogue: %d,0:00:00.00,0:00:09.00,Default,,0,0,0,,%s\n'
def film(home, name, script=None):
    f = os.path.join(home, name + '.mkv'); open(f, 'wb').write(bytes(4096))
    if script is not None: open(f[:-3] + 'ass', 'wb').write(script)
    return f

def joins(home):
    words = film(home, 'words', (header + LINE % (0, 'words')).encode('utf-8-sig')); bare = film(home, 'bare')

    g = Graph(words); g.offer('video'); b = g.beside(); check(pins(b) == 0 and is_directvobsub(b) is False, 'before there is a renderer, the filter is there asleep: no pins, no DirectVobSub to others')
    dvs = g.ours(AUTO); check(g.try_add(dvs) >= 0, 'the filter in the video still comes in beside it'); g.remove(dvs)
    g.offer('video'); check(len(g.filters()) == 2, 'it is there once, however often the picture is offered')
    r = Renderer(); g.add(r.p); check(g.pause() >= 0 and r.draws and pins(b) and is_directvobsub(b), 'a film without sound: it wakes when the film starts, and madVR has its callback'); g.close()
    check(not r.draws, 'and it is taken back at the end')

    g = Graph(words); g.offer('video'); r = Renderer(); g.add(r.p); g.offer('audio'); b = g.beside(); check(b and pins(b) and is_directvobsub(b), 'a film with sound: it wakes when the sound is offered')
    g.pause(); check(r.draws, '... and madVR has its callback'); g.close()

    g = Graph(words); r = Renderer(); g.add(r.p); g.offer('audio'); b = g.beside(); check(b and pins(b), 'madVR was there first: it comes awake'); g.close()
    g = Graph(words); g.offer('audio'); check(not g.beside(), 'the sound is offered before the picture: nothing yet')
    g.offer('video'); r = Renderer(); g.add(r.p); g.pause(); check(r.draws, '... and madVR has its callback in the end'); g.close()

    g = Graph(words); g.offer('video'); g.add(Renderer(False).p); check(g.pause() >= 0 and pins(g.beside()) == 0 and is_directvobsub(g.beside()) is False, 'another renderer: it sleeps on'); g.close()
    g = Graph(words); g.offer('video'); o = Renderer(False, True); g.add(o.p); g.offer('audio'); check(not g.beside(), '... and goes when the sound is offered'); g.close()
    g = Graph(words); g.offer('video'); r = Renderer(); g.add(r.p); g.add(g.ours(IN_VIDEO)); g.pause(); check(not r.draws, 'the filter in the video draws already: it sleeps on, nothing is drawn twice'); g.close()
    g = Graph(bare); g.offer('video'); r = Renderer(); g.add(r.p); g.offer('audio'); g.pause(); check(not g.beside() and not r.draws, 'a film without subtitles: it stays out'); g.close()

def mixed(count):
    """drawings that move, and among them words, on layers of their own"""
    rng = random.Random(5); rows = []
    for i in range(count):
        x, y, a = rng.randrange(1800), rng.randrange(1000), rng.randrange(0, 255, 15)
        rows.append((rng.randrange(3), r'{\an7\bord%d\shad0\1c&H%06X&\3c&H%06X&\1a&H%02X&\3a&H%02X&\move(%d,%d,%d,%d)%s}%s' % (rng.randrange(2), rng.getrandbits(24), rng.getrandbits(24), a, a, x, y, x + 90, y + 40,
                     *((r'\fs%d' % rng.randrange(20, 90), 'word%d' % i) if i % 7 == 0 else (r'\blur%d\p1' % (i % 2), 'm 0 0 l %d 0 %d 9 0 9' % ((rng.randrange(4, 30),) * 2))))))
    return (header + ''.join(LINE % r for r in rows)).encode('utf-8-sig')

def draws(home):
    try: s = Screen(1920, 1080)
    except OSError as e: print('left out, no picture to draw on:', e); return
    for name, script in (('6,000 particles', make(6000)), ('6,000 smeared particles', make(6000).replace(rb'{\move', rb'{\motionblur(180)\move')), ('words among 900 drawings', mixed(900))):
        g = Graph(film(home, 'd%d' % done, script)); g.offer('video'); r = Renderer(); g.add(r.p); g.pause(); s.give(r.draws); x = Dll().open(script, w=1920, h=1080); T = [.4, .44, .48, 1.7]; off = [0, 0]; took = [0, 0]
        for k, ground in enumerate((0, 0xffffff)):
            for j, t in enumerate(T):
                a = time.perf_counter(); got = s.frame(r.draws, t, ground); b = time.perf_counter(); want = x.draw(t, (ground & 255,) * 3)[:, :, :3]; c = time.perf_counter()
                if j: took[0] += b - a; took[1] += c - b
                d = np.abs(got.astype(int) - want); off[k] = max(off[k], d.max()); empty = np.abs(want.astype(int) - (ground & 255)).max() < 90
        x.close(); g.close()
        check(not empty and off[0] <= 1 and off[1] <= 6, '%s beside madVR as in Aegisub: %d off over black, %d over white' % (name, *off))
        print('   %.0f ms a frame beside madVR, %.0f in Aegisub' % (took[0] / 6e-3, took[1] / 6e-3))
        if 'particles' in name: check(took[0] < 6 * took[1] + .3, '... and about as fast')

if __name__ == '__main__':
    settings = Settings({}); home = tempfile.mkdtemp()
    try: joins(home); draws(home)
    finally: settings.remove()
    print('WRONG: %d of %d' % (bad, done)); sys.stdout.flush(); os._exit(1 if bad else 0)
