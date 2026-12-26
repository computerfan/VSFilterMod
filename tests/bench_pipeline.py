"""Wall-clock FFMS2 -> AviSynth+ TextSubMod -> x264 benchmark for Windows x64.

Requires ffmpeg with AviSynth+ support, ffprobe, FFMS2, AviSynth+ and x64 DLLs.
Example: python tests/bench_pipeline.py before.dll after.dll ffms2.dll --out run1
Source generation, indexing, raw pixel checks and ffprobe are outside the timer.
Every timed sample starts a new process, reopens the source and writes a full MP4.
"""
import argparse
import csv
import hashlib
import json
from pathlib import Path
import random
import statistics
import subprocess
import tempfile
from time import perf_counter

from bench import workload

FF = ['ffmpeg', '-nostdin', '-hide_banner', '-v', 'error', '-xerror']
PROBE = ['ffprobe', '-v', 'error', '-select_streams', 'v:0', '-of', 'json']
BUILTIN = ['dialogue', 'mixed', 'draw600_t', 'rays']


def check(cmd):
    return subprocess.run(list(map(str, cmd)), check=True, capture_output=True, timeout=900)


def sha(path):
    with path.open('rb') as file:
        return hashlib.file_digest(file, 'sha256').hexdigest()


def scene(key):
    if key == 'mixed':
        script = workload('dialogue').decode('utf-8-sig')
        parts = [r'{\an5\move(882,182,1040,210)\fs105\bord5\shad4\blur1.5\1c&H99FFFF&'
                 r'\clip(0,0,550,420)\t(0,3200,\clip(0,0,1750,420)\1c&H5588FF&)}ON AIR',
                 r'{\an5\pos(960,444)\fs92\bord4\shad2\frz-6\t(0,4000,\frz6)}LIVE']
        parts.extend(r'{\an5\pos(%d,745)\fs64\bord2\kf360\t(%d,%d,\1c&H30BBFF&)}%s'
                     % (350+i*69, 100*i, 100*i+700, c) for i, c in enumerate('KARAOKE TIME 2026'))
        rng = random.Random(960)
        for _ in range(120):
            x, y = rng.randint(60, 1720), rng.randint(170, 750)
            parts.append(r'{\move(%d,%d,%d,%d,0,4000)\1c&H50BBFF&\t(0,4000,\1c&HFF7090&)\p1}'
                         'm 0 0 l 6 0 6 6 0 6' % (x, y, x+96, y-110))
        script += ''.join('Dialogue: 1,0:00:01.00,0:00:09.00,Bare,,0,0,0,,'+p+'\n' for p in parts)
    else:
        script = workload(key).decode('utf-8-sig')
    return script.replace(',0:00:01.00,', ',0:00:00.00,').encode('utf-8-sig')


def inspect(path):
    meta = json.loads(check(PROBE + ['-count_frames', '-show_entries',
                                      'stream=codec_name,pix_fmt,width,height,nb_read_frames,avg_frame_rate', path]).stdout)
    return meta['streams'][0]


def render(a, root, height, depth, cases, emit, evidence):
    width = height*16//9
    base = f'{height}p{depth}'
    movie = root / (base+'.mp4')
    ff = FF + ['-f', 'avisynth', '-i']
    output = root / 'timed.mp4'
    pixel = 'yuv420p' if depth == 8 else 'yuv420p10le'
    n = a.frames
    check(FF + ['-f', 'lavfi', '-i', f'testsrc2=s={width}x{height}:r=25',
                '-frames:v', n, '-pix_fmt', pixel, '-c:v', 'libx264', '-preset', 'veryfast',
                '-crf', '18', '-threads', a.threads, '-y', movie])
    index = root / (base+'.ffindex')
    source = (f'LoadPlugin("{a.ffms}")\n'
              f'FFVideoSource("{movie}", cachefile="{index}", threads={a.decode_threads})\n')
    scripts = {}
    for label in ['clean', 'before', 'after']:
        for case in (['none'] if label == 'clean' else cases):
            avs = root / f'{base}-{label}-{case}.avs'
            script = source
            if a.rgb:
                script += 'ConvertToRGB32(matrix="Rec709")\n'
            if label != 'clean':
                dll = getattr(a, label)
                sub = root / (case+'.ass')
                sub.write_bytes(scene(case))
                script = f'LoadPlugin("{dll}")\n'+script
                accurate = str(bool(a.accurate)).lower()
                direct = str(a.rgb).lower()
                script += f'TextSubMod("{sub}", accurate={accurate}, utf8=true, blend_video={direct})\n'
            if a.rgb:
                script += 'ConvertToYUV420(matrix="Rec709")\n'
            avs.write_text(script, encoding='mbcs')
            scripts[label, case] = avs

    enc = ['-map', '0:v:0', '-an', '-pix_fmt', pixel, '-c:v', 'libx264', '-preset', a.preset,
           '-crf', str(a.crf), '-threads', a.threads, '-map_metadata', '-1', '-y', output]
    # Include the clean source in the checks so that no-op filters fail the run.
    details = evidence[base] = dict(source=inspect(movie), source_sha256=sha(movie), pixels={}, mp4={})
    if details['source']['pix_fmt'] != pixel:
        raise ValueError(details['source'])
    for (label, case), avs in scripts.items():
        digest = check(ff+[avs, '-map', '0:v', '-pix_fmt', pixel, '-c:v', 'rawvideo',
                            '-threads', 1, '-f', 'hash', '-hash', 'sha256', '-']).stdout.decode().strip()
        if label == 'after' and digest != details['pixels'][case]:
            raise ValueError(f'{base} {case} uncompressed frames differ')
        if case != 'none' and digest == details['pixels']['none']:
            raise ValueError(f'{case} did not render')
        details['pixels'][case] = digest
        print(base, label, case, digest[:19], flush=True)

    # Reverse both versions and scene order on successive rounds. Rotate
    # the clean control around the pairs so the same scene does not always
    # follow decoder warm-up. No simultaneous benchmark jobs.
    for rep in range(a.rounds):
        order = ('before', 'after') if rep % 2 == 0 else ('after', 'before')
        pairs = [[(k, c) for k in order] for c in cases]
        pairs.insert(rep % (len(pairs)+1), [('clean', 'none')])
        if rep % 2:
            pairs.reverse()
        for batch in pairs:
            for label, case in batch:
                command = ff + [scripts[label, case]] + enc
                start = perf_counter()
                check(command)
                elapsed = perf_counter()-start
                digest = sha(output)
                if case not in details['mp4']:
                    meta = inspect(output)
                    if (int(meta['nb_read_frames']), meta['width'], meta['height'], meta['pix_fmt'],
                        meta['avg_frame_rate'], meta['codec_name']) != (n, width, height, pixel, '25/1', 'h264'):
                        raise ValueError(meta)
                    details['mp4'][case] = dict(hash=digest, meta=meta, size=output.stat().st_size)
                if details['mp4'][case]['hash'] != digest:
                    raise ValueError(f'{base} {label} {case} MP4 differs')
                emit(dict(height=height, depth=depth, case=case, version=label, rep=rep+1,
                          frames=n, seconds=round(elapsed, 6), fps=round(n/elapsed, 4), sha256=digest))
                print(base, case, rep+1, label, round(elapsed, 3), round(n/elapsed, 2), flush=True)

def summary(rows, folder):
    groups = {}
    for row in rows:
        key = row['height'], row['depth']
        groups.setdefault(key, {}).setdefault((row['case'], row['version']), []).append(row['seconds'])
    with (folder/'summary.csv').open('w', newline='', encoding='utf8') as out:
        csvout = csv.writer(out)
        csvout.writerow('height depth case frames rounds clean_s before_s after_s clean_fps before_fps after_fps '
                        'saving_pct speedup faster_rounds'.split())
        for (h, depth), times in groups.items():
            for case, variant in times:
                if variant != 'before':
                    continue
                a, b = times[case, 'before'], times[case, 'after']
                clean = times['none', 'clean']
                n = rows[0]['frames']
                med = list(map(statistics.median, [clean, a, b]))
                csvout.writerow([h, depth, case, n, len(a), *[round(x, 5) for x in med],
                                 *[round(n/x, 2) for x in med], round(100*(1-med[2]/med[1]), 2),
                                 round(med[1]/med[2], 4), sum(y<x for x,y in zip(a,b))])


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for field in ('before', 'after', 'ffms'):
        parser.add_argument(field, type=lambda s: Path(s).resolve(strict=True))
    parser.add_argument('--out', type=Path, required=True, help='A new folder')
    parser.add_argument('--targets', nargs='+', default=['1080p8', '2160p10'],
                        choices=['1080p8', '1080p10', '2160p8', '2160p10'])
    parser.add_argument('--cases', nargs='+', default=BUILTIN, choices=BUILTIN+['video4'])
    parser.add_argument('--rgb', action='store_true', help='RGB32 blend_video, 8-bit targets only')
    parser.add_argument('--accurate', type=int, choices=(0, 1), default=1)
    parser.add_argument('--frames', type=int, default=100)
    parser.add_argument('--rounds', type=int, default=4)
    parser.add_argument('--threads', type=int, default=6)
    parser.add_argument('--decode-threads', type=int, default=3)
    parser.add_argument('--preset', default='veryfast')
    parser.add_argument('--crf', type=int, default=18)
    a = parser.parse_args()
    if not (1 <= a.frames <= 200 and a.rounds > 0 and a.threads > 0 and a.decode_threads > 0):
        parser.error('Provide 1..200 frames, positive thread counts and rounds')
    if a.rgb and any(s.endswith('10') for s in a.targets):
        parser.error('RGB32 conversion requires an 8-bit target')
    if 'video4' in a.cases and not a.rgb:
        parser.error('video() requires --rgb')
    if a.before.samefile(a.after):
        parser.error('Two distinct DLLs required')
    a.out.mkdir(parents=True)
    evidence = dict(args=vars(a), software={k: sha(getattr(a, k)) for k in ('before','after','ffms')},
                    ffmpeg=check(['ffmpeg', '-version']).stdout.decode(errors='replace').splitlines()[0])
    rows = []
    with tempfile.TemporaryDirectory(prefix='vsfm-encode-') as tmp, \
            (a.out/'runs.csv').open('w', newline='', encoding='utf8') as file:
        csvout = csv.DictWriter(file, fieldnames='height depth case version rep frames seconds fps sha256'.split())
        csvout.writeheader()

        def emit(row):
            csvout.writerow(row)
            file.flush()
            rows.append(row)

        for target in dict.fromkeys(a.targets):
            height, depth = map(int, target.split('p'))
            render(a, Path(tmp), height, depth, list(dict.fromkeys(a.cases)), emit, evidence)
            summary(rows, a.out)
            (a.out/'checks.json').write_text(json.dumps(evidence, indent=2, default=str)+'\n', encoding='utf8')
        for name in set(a.cases):
            (a.out/(name+'.ass')).write_bytes(scene(name))


if __name__ == '__main__':
    try:
        main()
    except subprocess.CalledProcessError as exc:
        raise SystemExit(exc.stderr.decode(errors='replace')) from exc
