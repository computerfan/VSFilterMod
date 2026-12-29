r"""Compare x64 CSRI renderers on the same BGRx frames using Python 3.10+ and NumPy.

For example, compare the CPU builds of computerfan/master and the standalone SDK:
  python src/libass-vmod/tests/compare_win64.py --set tags --mode off --mainline path/to/builds \
    --engines cpu sdk --check-effect --positive --out tags.jsonl

The first engine is the pixel reference. Start a new process for each GPU mode.
The auto engine explicitly opts in to GPU use for this process, even when
GPU rendering is disabled in the player. Use --trace in a separate run.
Each JSON line contains one round of one scene. 'ns' times csri_render only.
'active' contains the indices used for steady-state comparisons. 'diff' includes
warm-up and inactive frames too. Each mismatch records frame index, count of
different pixels, count with RGB differences, peak RGB and peak fourth-byte error.
The CSRI measurements use SDR. With --check-effect, hdrChecks records a separate
untimed test of the SDK's HDR path. It does not change any CSRI timings.
"""
import argparse
from contextlib import ExitStack
import ctypes as C
from hashlib import sha256
import json
import os
from pathlib import Path
import random
import re
import statistics
import sys
import tempfile
from time import perf_counter_ns as clock

import numpy as np

from parity import picture, reference_fonts
from tag_scenes import tag_inputs
from interop import bind, head
from csri import Dll, Frame

ROOT = Path(__file__).resolve().parents[3]
CLIPS = ('dialogue', 'light', 'mixed', 'gradient-move', 'motion', 'vector', 'particles-50000', 'noise')


def arguments():
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument('--latest', type=Path, help='Windows VSFilterMod reference DLL')
    p.add_argument('--prior-sdk', type=Path, help='older SDK for comparing renderer revisions')
    p.add_argument('--plugin', type=Path, default=ROOT / 'bin/x64/VSFilter/Release (MOD)/VSFilterMod.dll')
    p.add_argument('--sdk', type=Path, default=ROOT / 'bin/libass-vmod-win64/bin/libass-vmod.dll')
    p.add_argument('--mainline', '--pr', type=Path, help='computerfan/master folder containing cpu-x64 and x64 subdirectories')
    p.add_argument('--samples', type=Path, help='folder containing the eight CSRI clips')
    p.add_argument('--clip-family', help='replace Arial in clip styles for a separate font control')
    p.add_argument('--fingerprint-font', type=Path, action='append', default=[],
                   help='record the hash of another installed face without attaching it')
    p.add_argument('--mode', choices=['off', 'auto'], required=True, help='LIBASS_VMOD_GPU for the SDK')
    p.add_argument('--engines', nargs='+', required=True,
                   choices=['latest', 'cpu', 'auto', 'plugin', 'prior', 'sdk'],
                   help='cpu and auto select the two computerfan/master builds')
    p.add_argument('--out', type=Path, required=True)
    p.add_argument('--set', choices=['tags', 'clips', 'extras'], required=True)
    which = p.add_mutually_exclusive_group()
    which.add_argument('--names', nargs='+')
    which.add_argument('--exclude', nargs='+', default=[])
    p.add_argument('--rounds', type=int, default=3)
    p.add_argument('--warmup', type=int, help='override warm-up count for tags and clips')
    p.add_argument('--frames', type=int, help='limit the number of frames after warm-up')
    p.add_argument('--resolution', default='1920x1080')
    p.add_argument('--min-commit', type=int, default=1900, help='minimum available commit in MiB')
    p.add_argument('--check-effect', action='store_true', help='compare tags with removal controls')
    p.add_argument('--positive', action='store_true', help='use oblique light and legacy charset tests')
    p.add_argument('--combinations', action='store_true',
                   help='include each effect around each tag, with names such as linked/fscx')
    p.add_argument('--bloom-fades', action='store_true',
                   help='limit --combinations to 12 targeted bloom and fade cases')
    p.add_argument('--high-qos', action='store_true', help='request full execution speed for this process')
    p.add_argument('--trace', action='store_true', help='separate computerfan/master diagnostic run, logs to stderr')
    a = p.parse_args()
    if sys.platform != 'win32' or C.sizeof(C.c_void_p) != 8 or not __debug__:
        p.error('Use 64-bit Python on Windows without -O')
    if (a.rounds <= 0 or not re.fullmatch(r'[1-9]\d*x[1-9]\d*', a.resolution)
            or a.min_commit <= 0 or (a.frames is not None and a.frames < 1)
            or (a.warmup is not None and (a.warmup < 0 or a.set == 'extras'))):
        p.error('Invalid rounds, frame count, warm-up, memory limit or resolution')
    if a.set != 'tags' and (a.check_effect or a.positive):
        p.error('--positive and --check-effect require --set tags')
    if a.combinations and (a.set != 'tags' or not a.positive):
        p.error('--combinations requires --set tags --positive')
    if a.bloom_fades and not a.combinations:
        p.error('--bloom-fades requires --combinations')
    if a.set == 'clips' and not a.samples:
        p.error('--set clips requires --samples')
    if a.clip_family is not None and (a.set != 'clips' or not a.clip_family.strip()
                                      or any(c in a.clip_family for c in ',\r\n')):
        p.error('--clip-family requires --set clips and a valid ASS family name')
    if len(set(a.engines)) != len(a.engines):
        p.error('Duplicate engine')
    if a.names and len(set(a.names)) != len(a.names):
        p.error('Duplicate scene')
    return a


def setup(a):
    # Avoid inheriting environment overrides from other benchmark runs.
    for key in list(os.environ):
        if key.startswith(('VSFILTERMOD_', 'LIBASS_VMOD_')):
            del os.environ[key]
    os.environ['LIBASS_VMOD_GPU'] = a.mode
    # The mainline GPU path is opt-in. Keep the choice local to this process.
    os.environ['VSFILTERMOD_GPU_BACKEND'] = 'auto' if 'auto' in a.engines or a.mode == 'auto' else 'cpu'
    if a.trace:
        os.environ.update(VSFILTERMOD_PARTICLE_TRACE='1', VSFILTERMOD_NOISE_TRACE='1')
    if a.high_qos:
        kernel = C.WinDLL('kernel32', use_last_error=True)
        kernel.GetCurrentProcess.restype = C.c_void_p
        # ProcessPowerThrottling, PROCESS_POWER_THROTTLING_EXECUTION_SPEED.
        ctl = (C.c_uint32 * 3)(1, 1, 0)
        handle = C.c_void_p(kernel.GetCurrentProcess())
        if not kernel.SetProcessInformation(handle, 4, C.byref(ctl), C.sizeof(ctl)):
            raise C.WinError(C.get_last_error())


class Memory(C.Structure):
    _fields_ = [('length', C.c_uint32), ('load', C.c_uint32)] + [
        (k, C.c_uint64) for k in ('totalPhys', 'availPhys', 'totalCommit', 'availCommit',
                                  'totalVirtual', 'availVirtual', 'availExt')]


def memory(minimum):
    m = Memory()
    m.length = C.sizeof(m)
    if not C.windll.kernel32.GlobalMemoryStatusEx(C.byref(m)):
        raise OSError('GlobalMemoryStatusEx failed')
    mib = m.availCommit // 1048576
    if mib < minimum:
        raise MemoryError(f'Only {mib} MiB commit available')
    return mib


def digest(buf):
    return sha256(buf).hexdigest()


def delta(a, b):
    rows = np.flatnonzero(a.view(np.uint32).ravel() != b.view(np.uint32).ravel())
    if not len(rows):
        return [0, 0, 0, 0]
    d = np.abs(a.reshape((-1, 4))[rows].astype(np.int16) - b.reshape((-1, 4))[rows])
    return [len(rows), int((d[:, :3].max(axis=1) > 0).sum()), int(d[:, :3].max()), int(d[:, 3].max())]


def gradient(w, h):
    bg = np.empty((h, w, 4), dtype=np.uint8)
    x = np.arange(w, dtype=np.int32)[None, :]
    y = np.arange(h, dtype=np.int32)[:, None]
    bg[:, :, 0] = 23 + x*141//w
    bg[:, :, 1] = 35 + y*147//h
    bg[:, :, 2] = 52 + (x+y)*126//(w+h)
    bg[:, :, 3] = 255
    return bg


def inputs(a):
    if a.set == 'tags':
        yield from tag_inputs(a.positive)
    elif a.set == 'clips':
        for name in CLIPS:
            if (a.names and name not in a.names) or name in a.exclude:
                continue
            data = (a.samples / (name + '.ass')).read_bytes()
            if a.clip_family:
                source, replacements = re.subn(r'(?m)^(Style:\s*[^,]+,)Arial,',
                                               lambda m: m[1]+a.clip_family+',',
                                               data.decode('utf-8-sig'))
                if not replacements:
                    raise ValueError('No Arial style in ' + name)
                data = source.encode('utf-8-sig')
            yield name, data, None, None
    else:
        for name in ('curves', 'sand', 'splash', 'smoke'):
            if (a.names and name not in a.names) or name in a.exclude:
                continue
            yield name, (ROOT / 'docs/samples' / (name + '.ass')).read_bytes(), None, None
        line = r'{\an5\pos(960,540)\bord0\be60\t(0,5000,\frz24)\p1}m 0 0 l 1360 40 1280 520 120 510 0 180'
        src = head(1920, 1080, '') + 'Dialogue: 0,0:00:00.00,0:00:05.00,Default,,0,0,0,,' + line + '\n'
        yield 'be60', src.encode('utf-8-sig'), None, None


def stamp(s):
    h, m, sec = s.split(':')
    return int(h)*3600000 + int(m)*60000 + round(float(sec)*1000)


def playback(a, src):
    # ASCII event times are independent of the script's character set.
    events = {(stamp(u), stamp(v)) for u, v in re.findall(
        r'(?m)^Dialogue: [^,]*,([^,]*),([^,]*),', src.decode('latin1'))}
    if not events:
        raise ValueError('No events')
    if a.set == 'tags':
        n = 6 if a.warmup is None else a.warmup
        warm = [2200 + round(1000*i/30) for i in range(-n, 0)]
        main = [2200 + round(1000*i/30) for i in range(36)]
    elif a.set == 'clips':
        n = 18 if a.warmup is None else a.warmup
        warm = [i*40 for i in range(n)]
        main = [i*40 for i in range(75)]
    else:
        warm = []
        main = [round(i*1000/30) for i in range(1, round(max(e for _, e in events)*30/1000) + 1)]
    times = warm + main[:a.frames]
    active = [i for i, t in enumerate(times) if i >= len(warm) and any(s <= t < e for s, e in events)]
    if not active:
        raise ValueError('No active frames')
    return times, len(warm), active


class Comparison:
    def __init__(self, a):
        self.args = a
        paths = dict(latest=a.latest, prior=a.prior_sdk, plugin=a.plugin, sdk=a.sdk)
        if a.mainline:
            paths.update(cpu=a.mainline / 'cpu-x64/VSFilterMod.dll', auto=a.mainline / 'x64/VSFilterMod.dll')
        for k in a.engines:
            if not paths.get(k) or not paths[k].is_file():
                raise FileNotFoundError(f'Pass a valid DLL or build folder for {k}: {paths.get(k)}')
        self.lib = {k: Dll(paths[k]) for k in a.engines}
        if len({d.d._handle for d in self.lib.values()}) != len(self.lib):
            raise ValueError('Several engines resolved to the same DLL')
        self.w, self.h = map(int, a.resolution.split('x'))
        self.bg = gradient(self.w, self.h)
        self.memcmp = C.CDLL('msvcrt').memcmp
        self.memcmp.restype = C.c_int
        self.memcmp.argtypes = [C.c_void_p, C.c_void_p, C.c_size_t]
        renderer = dict(plugin='libass-vmod', prior='libass_vmod', sdk='libass_vmod')
        self.meta = dict(mode=a.mode, mainlineGpu=os.environ['VSFILTERMOD_GPU_BACKEND'],
                         sha256={k: digest(paths[k].read_bytes()) for k in a.engines},
                         fonts={f.name: digest(f.read_bytes()) for f in [*reference_fonts(), *a.fingerprint_font]},
                         clipFamily=a.clip_family,
                         selected={k: renderer.get(k, 'vsfiltermod_textsub') for k in a.engines},
                         width=self.w, height=self.h, highQos=a.high_qos, trace=a.trace, kind=a.set,
                         engines=a.engines, positive=a.positive, backgroundSha256=digest(self.bg))

    def open_track(self, key, src, stack):
        memory(self.args.min_commit)
        start = clock()
        tr = self.lib[key].open(src, self.meta['selected'][key], self.w, self.h)
        setup_ms = (clock() - start) / 1e6
        stack.callback(tr.close)
        dst = np.empty_like(self.bg)
        frame = Frame(0x102)  # CSRI_F_BGR_
        frame.planes[0] = dst.ctypes.data
        frame.strides[0] = 4*self.w
        return (tr.d.csri_render, tr.p, C.pointer(frame), dst, dst.ctypes.data), setup_ms

    def effect(self, key, src, control, times, probes, expected):
        # Replay the same timeline. A fresh seek alone can change cached effects.
        # Keep this outside both timing and the lifetime of the measured tracks.
        result = []
        with ExitStack() as stack:
            tagged, _ = self.open_track(key, src, stack)
            plain, _ = self.open_track(key, control, stack)
            for i, ms in enumerate(times):
                memory(self.args.min_commit)
                for call, obj, frame, dst, _ in (tagged, plain):
                    np.copyto(dst, self.bg)
                    call(obj, frame, ms/1000)
                if i in probes:
                    pixels, other = tagged[3], plain[3]
                    actual = digest(pixels)
                    result.append(dict(ms=ms, tagged=actual, control=digest(other),
                                       repeat=actual == expected[i], diff=delta(pixels, other)))
        return result

    def hdr(self, path, src, control):
        api = bind(path)
        api.vmod_set_video.argtypes = [C.c_void_p, C.c_double, C.c_float]
        api.vmod_set_video.restype = C.c_int
        w, h = self.w, self.h
        result = []
        for ratio in (0, 4, -1):
            buffers = []
            for data in (src, control):
                memory(self.args.min_commit)
                ctx = api.vmod_create()
                assert ctx
                try:
                    assert not api.vmod_load(ctx, data, len(data))
                    assert not api.vmod_set_video(ctx, 25, ratio)
                    frame = np.zeros_like(self.bg)
                    assert not api.vmod_render(ctx, 2200, frame.ctypes.data, frame.nbytes,
                                               w, h, 4*w, 0, 0, None)
                    buffers.append(frame)
                finally:
                    api.vmod_destroy(ctx)
            result.append(dict(ms=2200, ratio=ratio, tagged=digest(buffers[0]),
                               control=digest(buffers[1]), diff=delta(*buffers)))
        return result

    def measure(self, name, src, control, tag, rep, idx, tile, *, combined=False):
        a = self.args
        eng = a.engines
        ref = eng[0]
        times, warm, active = playback(a, src)
        row = dict(name=name, rep=rep, **self.meta, srcSha256=digest(src), tag=tag, times=times,
                   warm=warm, active=active, openMs={}, ns={k: [] for k in eng},
                   blank=[], diff={k: [] for k in eng[1:]}, probes={}, minCommitMiB=memory(a.min_commit))
        if tag and 'tile.png' in tag:
            row['tileSha256'] = digest(picture())
            src = src.replace(b'tile.png', tile.as_posix().encode())
        rng = random.Random(8192 + idx*104729 + rep)
        probes = {active[0], active[len(active)//2], active[-1]}
        if a.set == 'tags':
            probes.update(i for i in active if times[i] in (2200, 2700, 3300))
        signatures = {k: {} for k in eng}
        planned = []
        count = len(eng)
        with ExitStack() as stack:
            handles = {}
            offset = (idx + rep) % count
            for k in eng[offset:] + eng[:offset]:
                handles[k], row['openMs'][k] = self.open_track(k, src, stack)
            size, source = self.bg.nbytes, self.bg.ctypes.data
            for i, ms in enumerate(times):
                row['minCommitMiB'] = min(row['minCommitMiB'], memory(a.min_commit))
                if i == warm:
                    planned.clear()
                if not planned:
                    # Balance the positions of all engines over each complete block.
                    seq = eng.copy()
                    rng.shuffle(seq)
                    planned = [seq[j:] + seq[:j] for j in range(count)]
                    rng.shuffle(planned)
                seconds = ms / 1000
                if a.trace:
                    print('@@', name, rep, i, ms, 'timed' if i >= warm else 'warm',
                          file=sys.stderr, flush=True)
                for key in planned.pop():
                    call, obj, frame, dst, _ = handles[key]
                    np.copyto(dst, self.bg)
                    before = clock()
                    call(obj, frame, seconds)
                    elapsed = clock() - before
                    row['ns'][key].append(elapsed)
                rp = handles[ref][4]
                if not self.memcmp(rp, source, size):
                    row['blank'].append(i)
                for k in eng[1:]:
                    if self.memcmp(rp, handles[k][4], size):
                        row['diff'][k].append([i] + delta(handles[ref][3], handles[k][3]))
                if i in probes:
                    fingerprint = digest(handles[ref][3])
                    row['probes'][ms] = fingerprint
                    for k in eng:
                        mismatch = k != ref and row['diff'][k] and row['diff'][k][-1][0] == i
                        signatures[k][i] = digest(handles[k][3]) if mismatch else fingerprint
        visible = bool(set(active) - set(row['blank']))
        if combined:
            # A clip or a second effect can mask the whole line. Keep
            # those comparisons for parity and flag them in timing data.
            row['theme'], row['target'] = name.split('/', 1)
            row['invisible'] = not visible
        elif not visible:
            raise ValueError('No visible reference for ' + name)
        if a.check_effect and rep == 0 and control:
            row['controlSha256'] = digest(control)
            row['effectChecks'] = {k: self.effect(k, src, control, times, probes, signatures[k])
                                   for k in eng}
            if row.get('target', name) == 'hdr':
                row['hdrChecks'] = {k: self.hdr(path, src, control)
                                    for k, path in [('prior', a.prior_sdk), ('sdk', a.sdk)] if k in eng}
        return row


def main():
    a = arguments()
    setup(a)
    cases = inputs(a)
    if a.combinations:
        from tag_scenes import combinations
        cases = combinations(cases, bloom_fades=a.bloom_fades)
    items = {k: (src, ctrl, tag, i) for i, (k, src, ctrl, tag) in enumerate(cases)
             if (not a.names or k in a.names) and k not in a.exclude}
    if not items or (a.names and set(a.names) != set(items)):
        raise ValueError(f'Unknown or empty selection: {a.names}')
    if 'smoke' in items and len(a.engines) > 3:
        raise ValueError('Select at most three engines for smoke, or use --exclude smoke')
    print(a.engines, a.resolution, 'available commit MiB', memory(a.min_commit), flush=True)
    bench = Comparison(a)
    with tempfile.TemporaryDirectory() as temp, a.out.open('x', encoding='utf8') as file:
        tile = Path(temp) / 'tile.png'
        tile.write_bytes(picture())
        for rep in range(a.rounds):
            keys = list(items)
            random.Random(436 + rep).shuffle(keys)
            for j, name in enumerate(keys):
                src, ctrl, tag, idx = items[name]
                row = bench.measure(name, src, ctrl, tag, rep, idx, tile, combined=a.combinations)
                file.write(json.dumps(row, ensure_ascii=False, separators=(',', ':')) + '\n')
                file.flush()
                if row.get('invisible'):
                    print(f'{rep+1}.{j+1}/{len(keys)}', name, 'blank reference, parity only', flush=True)
                elif a.set != 'tags' or j % 16 == 0 or j == len(keys)-1:
                    avg = {k: statistics.mean(ns[i] for i in row['active']) / 1e6
                           for k, ns in row['ns'].items()}
                    print(f'{rep+1}.{j+1}/{len(keys)}', name,
                          ' '.join(f'{k} {v:.3f}' for k, v in avg.items()),
                          'diff', *[len(x) for x in row['diff'].values()],
                          'mem', row['minCommitMiB'], flush=True)


if __name__ == '__main__':
    main()
