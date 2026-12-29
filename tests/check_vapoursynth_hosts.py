"""Compare one real VapourSynth instance per process.
Use an API 3-capable host for the baseline, then compare the same script with
the API 4 candidate, for example:
  python tests/check_vapoursynth_hosts.py old.dll --out ref.json
  python tests/check_vapoursynth_hosts.py new.dll --compare ref.json --out after.json --modern
Add --gallery example.ass to both sides to exercise all 60 example scenes.
"""
import argparse
import hashlib
import json
from pathlib import Path
import tempfile

import vapoursynth as vs
from bench import workload


def digest(frame):
    h = hashlib.sha256()
    for plane in frame:
        # Convert the buffer view, not its pitched allocation.
        h.update(bytes(plane))
    return h.hexdigest()


def sha(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument('dll', type=Path)
    p.add_argument('--out', required=True, type=Path)
    p.add_argument('--compare', type=Path)
    p.add_argument('--gallery', type=Path)
    p.add_argument('--modern', action='store_true', help='also check error returns in the new bridge')
    p.add_argument('--vmod', action='store_true', help='also exercise the libass-vmod renderer')
    a = p.parse_args()
    if not __debug__:
        p.error('remove -O, the tests use assertions')
    dll = a.dll.resolve(strict=True)
    core = vs.core
    core.num_threads = 3
    core.std.LoadPlugin(path=str(dll))
    assert callable(core.vsfm.TextSubMod) and callable(core.vsfm.VobSub)
    base = json.loads(a.compare.read_text(encoding='utf8')) if a.compare else None
    evidence = dict(engine=str(vs.__version__), dll=sha(dll), checks={}, errors=[])
    print(vs.__version__, dll, flush=True)

    def check(key, source, subtitle, indices, **options):
        result = core.vsfm.TextSubMod(source, file=str(subtitle), **options)
        assert (result.width, result.height, result.format.id, result.num_frames) == (
            source.width, source.height, source.format.id, source.num_frames)
        hashes = []
        # Request several frames at once, including backwards seeks.
        for start in range(0, len(indices), 3):
            batch = indices[start:start+3]
            requests = [result.get_frame_async(i) for i in batch]
            for i, request in zip(batch, requests):
                with request.result(timeout=60) as frame, source.get_frame(i) as original:
                    assert frame.props['probe'] == 73
                    for prop in ('_DurationNum', '_DurationDen', '_Matrix', '_Range'):
                        if prop in original.props:
                            assert frame.props[prop] == original.props[prop], (key, i, prop)
                    h = digest(frame)
                    hashes.append(h)
                    if key.startswith('planes/'):
                        assert (h == digest(original)) == (i < 25), (key, i, 'inactive frame check')
                    if base:
                        expected = base['checks'][key][len(hashes)-1]
                        if h != expected:
                            raise AssertionError((key, i, h, expected))
        if len(indices) >= 4 and indices[0] == indices[-1]:
            assert hashes[0] == hashes[-1], (key, 'repeated frame')
        evidence['checks'][key] = hashes
        return hashes

    def reject(name, clip, script, **opts):
        try:
            core.vsfm.TextSubMod(clip, file=str(script), **opts)
        except vs.Error as exc:
            assert 'TextSubMod' in str(exc), (name, exc)
            evidence['errors'].append(name)
        else:
            raise AssertionError('expected rejection for ' + name)

    with tempfile.TemporaryDirectory(prefix='vsfm-vs-') as td:
        work = Path(td)
        motion = work/'转动.ass'
        motion.write_bytes(workload('turn'))
        dialogue = work/'dialogue.ass'
        dialogue.write_bytes(workload('dialogue').replace(b'[Script Info]', b'[Script Info]\nYCbCr Matrix: None'))
        direct = work/'video.ass'
        direct.write_bytes(workload('video4'))

        def clip(fmt, full=False, width=646, height=362, frames=115):
            scale = 1 << (core.get_video_format(fmt).bits_per_sample-8)
            source = core.std.BlankClip(width=width, height=height, length=frames, format=fmt,
                                        color=[n*scale for n in [55, 101, 170]], fpsnum=25, fpsden=1)
            return core.std.SetFrameProps(source, probe=73, _Matrix=1, _Range=int(full))

        for chroma in ('420', '422', '444'):
            for depth in (8, 10, 16):
                name = f'YUV{chroma}P{depth}'
                fmt = getattr(vs, name)
                for w, h in [(646, 362), (1280, 720)]:
                    src = clip(fmt, width=w, height=h)
                    for acc in ([False] if depth == 8 else [False, True]):
                        key = f'planes/{name}/{w}/{int(acc)}'
                        check(key, src, motion, [0, 25, 26, 33, 42, 66, 87, 97, 21, 83, 41, 0], accurate=acc)
            print('verified', chroma, flush=True)
        src = clip(vs.YUV420P10)
        limited = check('range/limited', src, dialogue, [44, 25], accurate=True)
        full = check('range/full', clip(vs.YUV420P10, True), dialogue, [44, 25], accurate=True)
        assert limited != full, 'matrix range was ignored'
        rgb = clip(vs.RGB24, width=647, height=363)
        check('rgb/regular', rgb, motion, [0, 27, 65, 91, 0])
        check('rgb/direct', rgb, direct, [0, 28, 49, 86, 0], blend_video=True)
        check('rgb/libass', rgb, dialogue, [0, 30, 62, 0], renderer='libass')
        if a.vmod:
            for fmt in [vs.YUV420P10, vs.YUV422P16, vs.YUV444P8]:
                check('vmod/' + str(fmt), clip(fmt), motion, [0, 27, 87, 41, 0],
                      accurate=True, renderer='libass-vmod')
            check('vmod/text', rgb, dialogue, [30, 62, 0, 30], renderer='LIBASS-VMOD')
            check('vmod/direct', rgb, direct, [0, 28, 49, 86, 0], blend_video=True, renderer='libass-vmod')
        vfr = work/'timestamps.txt'
        vfr.write_text('# timecode format v2\n' + ''.join(f'{n*40}\n' for n in range(115)), encoding='ascii')
        idx = [0, 27, 36, 44, 56, 61, 42, 0]
        expected = check('timing/fps', src, motion, idx, fps=25)
        actual = check('timing/vfr', src, motion, idx, vfr=str(vfr))
        assert actual == expected
        if a.vmod:
            assert check('vmod/fps', src, motion, idx, fps=25, renderer='libass-vmod') == check(
                'vmod/vfr', src, motion, idx, vfr=str(vfr), renderer='libass-vmod')
        if a.gallery:
            gallery = a.gallery.resolve(strict=True)
            timeline = json.loads(gallery.with_name('example-timeline.json').read_text(encoding='utf8'))
            frames = [round((s['start'] + .48*s['d'])/4) for s in timeline]
            assert len(frames) == 60
            evidence['gallery'] = sha(gallery)
            check('example/RGB24', clip(vs.RGB24, width=960, height=540, frames=5542),
                  gallery, frames, blend_video=True)
        if a.modern:
            reject('invalid renderer', src, motion, renderer='not_a_renderer')
            reject('missing file', src, work/'not-found.ass')
            reject('unsupported depth', clip(vs.YUV444P12), motion)
            reject('unsupported subsampling', clip(vs.YUV440P8), motion)
            reject('incompatible direct mode', src, motion, blend_video=True)
            reject('out-of-range peak', rgb, motion, hdr=100.)
            reject('missing timecodes', src, motion, vfr=str(work/'not-found.txt'))
            vfr.write_text('# timecode format v2\n0\n', encoding='ascii')
            reject('truncated timecodes', src, motion, vfr=str(vfr))
    if base:
        assert base['checks'] == evidence['checks']
        assert base.get('gallery') == evidence.get('gallery')
        evidence['reference_dll'] = base['dll']
    evidence['frames'] = sum(map(len, evidence['checks'].values()))
    a.out.write_text(json.dumps(evidence, indent=2)+'\n', encoding='utf8')
    print('verified', evidence['frames'], 'frames and', len(evidence['errors']), 'errors')


if __name__ == '__main__':
    main()
