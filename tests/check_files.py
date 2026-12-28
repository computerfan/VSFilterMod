"""Check what TextSubMod does with the files it is given, in VapourSynth: the script is read again when it is saved, in place or under
another name that is then renamed; a file that cannot be read changes nothing; timecode files give every frame its time, and one that
cannot be used stops with an error; without one, a line is there with the frame it starts on, at every usual frame rate.

    python tests/check_files.py new.dll --python C:/VapourSynth/python.exe

The Python has to be the one that VapourSynth belongs to, of the same kind (64-bit) as the build. The exit code is 1 when anything is wrong."""
import argparse
from concurrent.futures import ThreadPoolExecutor
import os
from pathlib import Path
import subprocess
import sys
import tempfile

HEAD = ('[Script Info]\nScriptType: v4.00+\nPlayResX: 320\nPlayResY: 180\n%s\n[V4+ Styles]\nFormat: Name, Fontname, Fontsize, PrimaryColour, SecondaryColour, OutlineColour, BackColour, Bold, Italic, '
        'Underline, StrikeOut, ScaleX, ScaleY, Spacing, Angle, BorderStyle, Outline, Shadow, Alignment, MarginL, MarginR, MarginV, Encoding\nStyle: A,Arial,60,&H00FFFFFF,&H000000FF,&H00000000,&H00000000,'
        '0,0,0,0,100,100,0,0,1,0,0,5,0,0,0,1\n\n[Events]\nFormat: Layer, Start, End, Style, Name, MarginL, MarginR, MarginV, Effect, Text\n')


def bar(x, start='0:00:00.00', head=''):
    """a script that draws a white bar, 40 pixels wide"""
    return HEAD % head + 'Dialogue: 0,%s,1:00:00.00,A,,0,0,0,,{\\an7\\pos(0,0)\\p1}m %d 0 l %d 0 %d 180 %d 180\n' % (start, x, x + 40, x + 40, x)


def v2(times, head='# timecode format v2'):
    return head + '\n' + ''.join('%s\n' % t for t in times)


# a bar that begins at 1.10 s: the frame it is first seen in, for a clip of 20 frames a second, or 'no' for an error
even = [50 * i for i in range(60)]
TIMES = [
    ('no timecodes', None, 22), ('v2', v2(even), 22), ('v2 at half the speed', v2([100 * i for i in range(60)]), 11), ('its newer name', v2([100 * i for i in range(60)], '# timestamp format v2'), 11),
    ('capitals', v2([100 * i for i in range(60)], '# Timecode Format V2'), 11), ('a remark in the first line', v2(even, '# timecode format v2 (made by hand)'), 22),
    ('a byte order mark', v2(even, '\ufeff# timecode format v2'), 22), ('remarks and blank lines', '# timecode format v2\n# from a program\n\n' + ''.join('%d # frame\n\n' % t for t in even), 22),
    ('CRLF', v2(even).replace('\n', '\r\n'), 22), ('no last line end', v2(even)[:-1], 22), ('fractions of a millisecond', v2(['%.6f' % t for t in even]), 22),
    ('thirds of a millisecond', v2(['%.6f' % (1000 * i / 24) for i in range(60)]), 27), ('fewer times than frames', v2(even[:5]), 22), ('one late frame', v2(even[:21] + [t + 60 for t in even[21:]]), 21),
    ('v1', '# timecode format v1\nAssume 20.000000\n', 22), ('v1, its newer name', '# timestamp format v1\nassume 10\n', 11), ('v1 with sections', '# timecode format v1\nAssume 20\n# slower\n0,9,10\n20,29,40\n', 12),
    ('v1, a section from the middle', '# timecode format v1\nAssume 20\n10,19,10\n', 16), ('v1, a section of one frame', '# timecode format v1\nAssume 20\n5,5,2\n', 13),
    ('a file that is not there', False, 'no'), ('an empty file', '', 'no'), ('only the first line', v2([]), 'no'), ('one time', v2([0]), 'no'), ('v3', v2(even, '# timecode format v3'), 'no'), ('no first line', v2(even, ''), 'no'),
    ('a word for a time', v2(even[:9] + ['soon'] + even[9:]), 'no'), ('v1 without its rate', '# timecode format v1\n0,10,20\n', 'no'), ('v1 with a rate of 0', '# timecode format v1\nAssume 0\n', 'no'),
    ('v1, a section backwards', '# timecode format v1\nAssume 20\n9,0,10\n', 'no'), ('v1, sections that overlap', '# timecode format v1\nAssume 20\n0,9,10\n5,19,10\n', 'no'), ('v1, half a section', '# timecode format v1\nAssume 20\n0,9\n', 'no'),
]

# frames a second as VapourSynth has them, and as a user may name them: lines that start on the very time of a frame
RATES = [(24000, 1001, 0), (24, 1, 0), (25, 1, 0), (30000, 1001, 0), (30, 1, 0), (48000, 1001, 0), (50, 1, 0), (60000, 1001, 0), (60, 1, 0), (120, 1, 0), (24000, 1001, 24000 / 1001), (25, 1, 25), (30, 1, 24)]


def starts(num, den):
    """frames, the first after 400 and none beside another, whose times are whole hundredths of a second, and those times"""
    r = []
    for n in range(400, 2000000):
        if n * den * 100 % num == 0 and (not r or n * den * 100 // num > r[-1][1] + 5): r.append((n, n * den * 100 // num))
        if len(r) == 250: break
    return r


# run by VapourSynth's own Python, once for each job
JOB = r'''
import os, sys, time
import vapoursynth as vs
dll, kind, home, name = sys.argv[1:5]
os.chdir(home)
core = vs.core; core.std.LoadPlugin(dll)
def row(f): return bytes(f.get_read_array(0)[90]) if hasattr(f, 'get_read_array') else bytes(memoryview(f[0])[90:91])
def clip(n, **k): return core.vsfm.TextSubMod(core.std.BlankClip(width=320, height=180, format=vs.RGB24, length=n, fpsnum=20, color=[0, 0, 0]), **k)
try:
    if kind == 'times':
        c = clip(60, file=name + '.ass', **({'vfr': name + '.txt'} if len(sys.argv) > 5 else {}))
        print('RESULT', next((n for n in range(60) if row(c.get_frame(n))[9] > 128), 'none'))
    elif kind == 'starts':
        num, den, named, frames = int(sys.argv[5]), int(sys.argv[6]), float(sys.argv[7]), [int(x) for x in open(name + '.txt').read().split()]
        c = core.vsfm.TextSubMod(core.std.BlankClip(width=320, height=180, format=vs.RGB24, length=frames[-1] + 2, fpsnum=num, fpsden=den, color=[0, 0, 0]), file=name + '.ass', **({'fps': named} if named else {}))
        print('RESULT', sum(row(c.get_frame(n))[9] < 128 for n in frames), 'and', sum(row(c.get_frame(n - 1))[9] > 128 for n in frames))
    else:
        c = clip(100000, file=name); n = 0
        os.chdir('..')                                          # the name stays the one it was, wherever the program goes
        def where():
            global n
            n += 7; r = [x for x, v in enumerate(row(c.get_frame(n))) if v > 128]; return r[0] if r else -1
        print(where(), flush=True)
        for line in sys.stdin:
            print(where(), flush=True)
except vs.Error as e: print('RESULT no', str(e).replace('\n', ' '))
sys.stdout.flush(); os._exit(0)
'''


def main():
    a = argparse.ArgumentParser(description=__doc__.split('\n')[0]); a.add_argument('dll'); a.add_argument('--python', required=True); a = a.parse_args()
    dll = os.path.abspath(a.dll); wrong = 0

    def say(ok, text):
        nonlocal wrong
        wrong += not ok; print('ok ' if ok else 'BAD', text, flush=True)

    with tempfile.TemporaryDirectory(prefix='vsfm_files_', ignore_cleanup_errors=True) as home:
        home = Path(home); job = home / 'job.py'; job.write_text(JOB, encoding='utf-8')

        def times(i):
            name, text, want = TIMES[i]; (home / ('t%d.ass' % i)).write_text(bar(0, '0:00:01.10'))
            if text: (home / ('t%d.txt' % i)).write_bytes(text.encode('utf-8'))
            elif text == '': (home / ('t%d.txt' % i)).write_bytes(b'')
            r = subprocess.run([a.python, str(job), dll, 'times', str(home), 't%d' % i] + ['vfr'] * (text is not None), capture_output=True)
            out = r.stdout.decode('utf-8', 'replace').strip(); got = out.split('RESULT ')[-1] if 'RESULT ' in out else 'ended with code %d %s' % (r.returncode, r.stderr.decode('utf-8', 'replace')[-200:])
            return (got.startswith('no ') and 'timecodes' in got if want == 'no' else got == str(want)), '%s: %s (expected %s)' % (name, got, want)
        with ThreadPoolExecutor(3) as pool:
            for r in pool.map(times, range(len(TIMES))): say(*r)

        def rate(i):
            num, den, named = RATES[i]; at = starts(int(named) if named and den == 1 else num, den); (home / ('r%d.txt' % i)).write_text(' '.join(str(n) for n, _ in at))
            clock = lambda c: '%d:%02d:%02d.%02d' % (c // 360000, c // 6000 % 60, c // 100 % 60, c % 100)
            (home / ('r%d.ass' % i)).write_text(HEAD % '' + ''.join('Dialogue: 0,%s,%s,A,,0,0,0,,{\\an7\\pos(0,0)\\p1}m 0 0 l 40 0 40 180 0 180\n' % (clock(c), clock(c + 1)) for _, c in at))
            r = subprocess.run([a.python, str(job), dll, 'starts', str(home), 'r%d' % i, str(num), str(den), repr(named)], capture_output=True)
            out = r.stdout.decode('utf-8', 'replace').strip(); got = out.split('RESULT ')[-1] if 'RESULT ' in out else 'ended with code %d %s' % (r.returncode, r.stderr.decode('utf-8', 'replace')[-200:])
            return got == '0 and 0', '%d lines on frames of %d/%d a second%s: %s late and early' % (len(at), num, den, ', fps=%g' % named if named else '', got)
        with ThreadPoolExecutor(3) as pool:
            for r in pool.map(rate, range(len(RATES))): say(*r)

        def reload(kind):
            d = home / kind; d.mkdir(); s = d / 'a.ass'; s.write_text(bar(0)); r = []
            p = subprocess.Popen([a.python, str(job), dll, 'reload', str(d), 'a.ass'], stdin=subprocess.PIPE, stdout=subprocess.PIPE, text=True)

            def ask(what, want):
                got = p.stdout.readline().strip(); r.append((got == str(want), '%s, %s: the bar is at %s (expected %s)' % (kind, what, got, want)))

            def save(text, old=False):
                if kind == 'in place': s.write_text(text)
                else:
                    q = d / 'a.tmp'; q.write_text(text)
                    if old: os.utime(q, (1e9, 1e9))             # a copy of an older script keeps its time
                    os.replace(q, s)

            import time
            ask('opened', 0)
            for what, change, want in (('saved', lambda: save(bar(40)), 40), ('saved again', lambda: save(bar(80), True), 80), ('emptied', lambda: save(''), 80), ('half a file', lambda: save('half a file\n'), 80),
                                       ('saved well', lambda: save(bar(120)), 120), ('gone', lambda: os.remove(s), 120), ('there again', lambda: save(bar(160)), 160)):
                change(); time.sleep(2); p.stdin.write('\n'); p.stdin.flush(); ask(what, want)
            p.stdin.close(); p.wait(30); return r
        with ThreadPoolExecutor(2) as pool:
            for r in pool.map(reload, ('in place', 'by renaming')):
                for x in r: say(*x)
    print('\n%d wrong' % wrong)
    return 1 if wrong else 0


if __name__ == '__main__':
    sys.exit(main())
