"""Windows x64 VapourSynth integration and end-to-end test using FFMS2 and FFmpeg.
Run in this repository. --legacy and --current point to Python import directories
containing VapourSynth 79 and 82, respectively, installed with pip --target.
The older two plugins require API 3. The candidate is loaded by both hosts.
"""
import argparse
import csv
import hashlib
import json
import os
from pathlib import Path
import statistics
import subprocess
import sys
import tempfile
from time import perf_counter


def sha(p):
    with p.open('rb') as stream:
        return hashlib.file_digest(stream, 'sha256').hexdigest()


def worker():
    import vapoursynth as vs
    _, _, ffms, dll, sub, source, index, output, what, expected = sys.argv
    if str(vs.__version__) != expected:
        raise ValueError((vs.__version__, expected))
    core = vs.core
    core.num_threads = 3
    core.std.LoadPlugin(path=ffms)
    clip = core.ffms2.Source(source=source, cachefile=index, threads=3)
    if dll != '-':
        core.std.LoadPlugin(path=dll)
        clip = core.vsfm.TextSubMod(clip, file=sub, accurate=True)
    if len(clip) != 100 or clip.fps_num != 25 or clip.fps_den != 1:
        raise ValueError('unexpected source')
    if what == 'hash':
        # Read every active byte of each plane. Ignore per-row allocation padding.
        digest = hashlib.sha256()
        for frame in clip.frames(prefetch=3):
            for plane in frame:
                digest.update(bytes(plane))
        print(digest.hexdigest())
        return
    pixel = {vs.YUV420P8: 'yuv420p', vs.YUV420P10: 'yuv420p10le'}[clip.format.id]
    cmd = ['ffmpeg', '-nostdin', '-hide_banner', '-v', 'error', '-xerror', '-f', 'rawvideo',
           '-pix_fmt', pixel, '-s', f'{clip.width}x{clip.height}', '-framerate', '25', '-i', 'pipe:0',
           '-map', '0:v', '-an', '-pix_fmt', pixel, '-c:v', 'libx264', '-preset', 'veryfast',
           '-crf', '18', '-threads', '6', '-map_metadata', '-1', '-y', output]
    with subprocess.Popen(cmd, stdin=subprocess.PIPE) as enc:
        try:
            clip.output(enc.stdin, prefetch=3)
        finally:
            enc.stdin.close()
        if enc.wait() != 0:
            raise RuntimeError('encoding failed')


def main():
    from bench_pipeline import FF, check, inspect, scene
    p = argparse.ArgumentParser(description=__doc__)
    for field in ['legacy','current','reference','merged','candidate','ffms']:
        p.add_argument('--'+field, required=True, type=lambda s: Path(s).resolve(strict=True))
    p.add_argument('--out', required=True, type=Path)
    p.add_argument('--rounds', default=4, type=int)
    p.add_argument('--targets', nargs='+', choices=['1080p8','2160p10'], default=['1080p8','2160p10'])
    a = p.parse_args()
    if a.rounds < 1 or not __debug__:
        p.error('positive rounds required, do not use -O')
    a.out.mkdir(parents=True)
    catalog = {
        'clean79': (a.legacy, '-', 'R79'),
        'ref79': (a.legacy, a.reference, 'R79'),
        'merged79': (a.legacy, a.merged, 'R79'),
        'candidate79': (a.legacy, a.candidate, 'R79'),
        'clean82': (a.current, '-', 'R82'),
        'candidate82': (a.current, a.candidate, 'R82')
    }
    evidence = dict(dll={k:sha(getattr(a,k)) for k in ('reference','merged','candidate','ffms')},
                    python=sys.version, ffmpeg=check(['ffmpeg','-version']).stdout.decode().splitlines()[0],
                    engines={k:sha(getattr(a,k)/'vapoursynth/libvapoursynth.dll') for k in ['legacy','current']})
    subtitle = (a.out/'mixed.ass').resolve()
    subtitle.write_bytes(scene('mixed'))
    evidence['sub_sha256'] = sha(subtitle)
    summary = []
    with tempfile.TemporaryDirectory(prefix='vsfm-host-') as temp, \
            (a.out/'runs.csv').open('w',newline='',encoding='utf8') as file:
        w = csv.writer(file)
        w.writerow(['target','round','version','frames','seconds','fps','sha256'])
        work = Path(temp)
        for target in dict.fromkeys(a.targets):
            height,depth = map(int,target.split('p'))
            width = height*16//9
            pixel = 'yuv420p' if depth==8 else 'yuv420p10le'
            movie = work/(target+'.mp4')
            output = work/'out.mp4'
            check(FF + ['-f','lavfi','-i',f'testsrc2=s={width}x{height}:r=25','-frames:v',100,
                        '-pix_fmt',pixel,'-c:v','libx264','-preset','veryfast','-crf',18,'-threads',6,'-y',movie])
            detail = evidence[target] = dict(source_sha256=sha(movie), pixels={}, outputs={})
            times = {k:[] for k in catalog}

            def run(version, what):
                folder,dll,expected = catalog[version]
                env = dict(os.environ, PYTHONPATH=str(folder), PYTHONIOENCODING='utf-8', VSFILTERMOD_NOISE_BACKEND='cpu')
                command = [sys.executable,'-B','-X','utf8',__file__,'--worker',a.ffms,dll,subtitle,
                           movie,work/(target+'-'+expected+'.ffindex'),output,what,expected]
                return subprocess.run(command, env=env, stdout=subprocess.PIPE, timeout=900, check=True)

            for version in catalog:
                raw = run(version,'hash').stdout.decode().strip()
                assert len(raw)==64
                detail['pixels'][version] = raw
                print(target,version,'pixels',raw[:14],flush=True)
            pixels = detail['pixels']
            assert pixels['clean79']==pixels['clean82'] and pixels['clean79']!=pixels['ref79']
            assert len({v for k,v in pixels.items() if not k.startswith('clean')})==1
            for i in range(a.rounds):
                # Reverse the list on alternate rounds, with the same API3 comparison pair kept adjacent.
                for version in list(catalog)[::1-2*(i%2)]:
                    t = perf_counter()
                    run(version,'encode')
                    elapsed = perf_counter()-t
                    times[version].append(elapsed)
                    key = 'clean' if version.startswith('clean') else 'subtitle'
                    digest = sha(output)
                    if key not in detail['outputs']:
                        meta = inspect(output)
                        assert (int(meta['nb_read_frames']), meta['width'], meta['height'], meta['pix_fmt'],
                                meta['avg_frame_rate'], meta['codec_name'])==(100,width,height,pixel,'25/1','h264')
                        detail['outputs'][key] = dict(meta=meta,sha256=digest)
                    assert digest==detail['outputs'][key]['sha256']
                    w.writerow([target,i+1,version,100,round(elapsed,6),round(100/elapsed,3),digest])
                    file.flush()
                    print(target,i+1,version,round(elapsed,4),flush=True)
            for k,v in times.items():
                med = statistics.median(v)
                summary.append([target,k,len(v),round(med,6),round(100/med,3)])
            (a.out/'checks.json').write_text(json.dumps(evidence,indent=2)+'\n',encoding='utf8')
    with (a.out/'summary.csv').open('w',newline='',encoding='utf8') as file:
        w = csv.writer(file)
        w.writerow(['target','version','rounds','seconds','fps'])
        w.writerows(summary)


if __name__ == '__main__':
    if sys.argv[1:2] == ['--worker']:
        worker()
    else:
        main()
