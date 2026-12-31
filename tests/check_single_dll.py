"""Exercise lazy loading, automatic selection and CSRI unload using an isolated x64 DLL.

Run from a normal Windows x64 Python with numpy. The --require-device switch is
for machines expected to use both Vulkan drawings and accelerated noise.
"""
import argparse
import ctypes as C
import _ctypes
import hashlib
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
import time

from bench_gpu_clip import Job
from check_noise_gpu import script
from check_particle_gpu import shutter
from csri import Dll
from t_glass_gpu import body


def setting():
    """General\\GPU: the value for players and Aegisub, which holds for CSRI and so for these tests"""
    import winreg
    try:
        with winreg.OpenKey(winreg.HKEY_CURRENT_USER, r'Software\Gabest\VSFilterMod\General') as k:
            return winreg.QueryValueEx(k, 'GPU')[0]
    except OSError:
        return 0


def check_resources(dll, cpu_only):
    """Verify the packaged bytes even on Windows CI machines without a GPU."""
    root = Path(__file__).resolve().parents[1] / 'tools'
    kernel = C.WinDLL('kernel32', use_last_error=True)
    ptr, u32 = C.c_void_p, C.c_uint32
    kernel.LoadLibraryExW.argtypes = [C.c_wchar_p, ptr, u32]
    kernel.LoadLibraryExW.restype = ptr
    kernel.FindResourceW.argtypes = [ptr, ptr, ptr]
    kernel.FindResourceW.restype = ptr
    kernel.SizeofResource.argtypes = [ptr, ptr]
    kernel.SizeofResource.restype = u32
    kernel.LoadResource.argtypes = [ptr, ptr]
    kernel.LoadResource.restype = ptr
    kernel.LockResource.argtypes = [ptr]
    kernel.LockResource.restype = ptr
    handle = kernel.LoadLibraryExW(str(dll.resolve()), None, 2)  # LOAD_LIBRARY_AS_DATAFILE
    if not handle:
        raise C.WinError(C.get_last_error())
    try:
        paths = [root / 'compute/spirv' / (name + '.spv') for name in (
            'expose', 'composite', 'exposeLarge', 'exposeRotated', 'exposeSmallRotated', 'exposeExtended', 'noise')]
        paths.append(root / 'noise/noise.comp')
        paths += [root / 'compute/spirv' / (name + '.spv') for name in ('glassBlur', 'glassSlope', 'glassDraw', 'glassLay', 'canvas', 'glowLight', 'glowHalf',
                                                                              'glowBlur', 'glowSum', 'raysLight', 'raysAlong', 'raysBack', 'paneBlur', 'paneSlope', 'paneDraw', 'panePut',
                                                                              'raysKeep', 'lensScale', 'lensRun', 'lensEven', 'lensFall')]
        for index, path in enumerate(paths, 31001):
            res = kernel.FindResourceW(handle, index, 10)  # RT_RCDATA
            if cpu_only:
                assert not res and C.get_last_error() in (1813, 1814), f'expected no {path.name} resource'
                continue
            if not res:
                raise AssertionError(f'missing {path.name}')
            size = kernel.SizeofResource(handle, res)
            data = kernel.LockResource(kernel.LoadResource(handle, res))
            assert data and size, path
            expected, actual = path.read_bytes(), C.string_at(data, size)
            if path.suffix == '.comp':
                expected, actual = (b.replace(b'\r\n', b'\n') for b in (expected, actual))
            assert actual == expected, f'stale resource for {path.name}'
    finally:
        _ctypes.FreeLibrary(handle)


def child(dll, mode, cycles):
    kernel = C.WinDLL('kernel32', use_last_error=True)
    kernel.GetModuleHandleW.argtypes = [C.c_wchar_p]
    kernel.GetModuleHandleW.restype = C.c_void_p
    here = Path.cwd().resolve()  # Match the resolved DLL path even when TEMP uses an 8.3 alias.
    # Keep only the standard OS search directories. Never change the user's
    # loader, graphics settings, cache or installed driver.
    system = Path(os.environ['SystemRoot'])
    os.environ['PATH'] = os.pathsep.join(map(str, [system / 'System32', system]))
    for name in list(os.environ):
        if name.startswith('VSFILTERMOD_') or name in ('VULKAN_SDK', 'VK_SDK_PATH'):
            del os.environ[name]
    os.environ.update(VSFILTERMOD_PARTICLE_TRACE='1', VSFILTERMOD_NOISE_TRACE='1', VSFILTERMOD_GLASS_TRACE='1', VSFILTERMOD_CANVAS_TRACE='1')
    # each part by itself, but for one case: glass goes with the frame when that is drawn whole
    if mode in ('auto', 'no-vulkan', 'staging', 'reuse', 'vulkan', 'opengl'):
        os.environ['VSFILTERMOD_CANVAS_BACKEND'] = 'cpu'
    if mode == 'cpu':
        os.environ['VSFILTERMOD_GPU_BACKEND'] = 'cpu'
    if mode in ('reuse', 'frames'):
        os.environ['VSFILTERMOD_GPU_BACKEND'] = 'vulkan'
    if mode in ('auto', 'no-vulkan', 'staging', 'close'):
        os.environ['VSFILTERMOD_GPU_BACKEND'] = 'auto'
    if mode in ('vulkan', 'opengl'):
        os.environ['VSFILTERMOD_GPU_BACKEND'] = mode
    if mode == 'no-vulkan':
        os.environ['VK_ICD_FILENAMES'] = os.environ['VK_DRIVER_FILES'] = str(here / 'absent.json')
    if mode == 'staging':
        os.environ['VSFILTERMOD_GPU_STAGING'] = '1'
    fault = os.environ.get('VSFM_TEST_FAULT')
    reopen = fault in ('hold', 'hold-init')
    job = Job()
    data = [(shutter(25000, 360), 1920, 1080),
            (script(1280, 720, 1).replace(b'360,.42,1,4,', b'360,.42,5,4,'), 1280, 720),
            (body('lit').replace(b'0:00:01.00', b'0:00:00.00'), 1280, 720)]
    count = 1 if mode == 'close' else 14
    results = []
    times = []
    initial = {n for n in ('opengl32.dll', 'vulkan-1.dll') if kernel.GetModuleHandleW(n)}
    for cycle in range(cycles):
        module = Dll(str(dll))
        for name in ('opengl32.dll', 'vulkan-1.dll'):
            if cycle == 0 and name not in initial and kernel.GetModuleHandleW(name):
                raise AssertionError('eager graphics initialization: ' + name)
        if cycle == 0:
            small = module.open(shutter(20, 0), w=640, h=360)
            try:
                small.draw(.33)
                for name in ('opengl32.dll', 'vulkan-1.dll'):
                    if name not in initial and kernel.GetModuleHandleW(name):
                        raise AssertionError('lightweight draw loaded ' + name)
            finally:
                small.close()
                del small
        def render(source, width, height, count, reverse=False):
            track = module.open(source, w=width, h=height)
            try:
                for i in range(count):
                    pixels = track.draw(.33 + (count-1-i if reverse else i) * .039)
                    results.append(hashlib.sha256(pixels).hexdigest())
                    if fault == 'hold-init' and count == 1:
                        time.sleep(.1)  # let the worker enter the simulated driver
                    if i == 0 and count > 1 and mode not in ('cpu', 'off'):
                        # until the driver is there, or else a fault has no turn. A start of OpenGL can take longer than 0.55 s
                        time.sleep(1.2 if fault else .55)
                    if i == 4 and mode in ('auto', 'staging') and (not fault or fault in (
                            'different', 'status', 'slow-vk', 'no-gl', 'probe-different', 'vulkan-runtime')):
                        time.sleep(.6)  # second backend starts in the background
            finally:
                track.close()
        for source, width, height in data:
            if not reopen:
                render(source, width, height, count)
                if mode == 'reuse':
                    # New client, same effect, opposite seek order. Recheck
                    # pixels and startup probes even when the device is warm.
                    time.sleep(.08)
                    render(source, width, height, count, reverse=True)
                continue
            if fault == 'hold-init':
                os.environ.update(VSFM_TEST_HOLD='1', VSFM_TEST_FAULT=fault)
                try:
                    for _ in range(4):
                        render(source, width, height, 1)
                finally:
                    os.environ.pop('VSFM_TEST_HOLD')
                    os.environ.pop('VSFM_TEST_FAULT')
                time.sleep(.25)
                render(source, width, height, count)
                continue
            os.environ.update(VSFM_TEST_HOLD='1', VSFM_TEST_FAULT='hold')
            try:
                render(source, width, height, count)
                # Reopen twice before releasing the slow driver. Both new
                # scenes must use CPU without scheduling another GPU thread.
                os.environ.pop('VSFM_TEST_FAULT')
                for _ in range(2):
                    render(source, width, height, 1)
            finally:
                os.environ.pop('VSFM_TEST_HOLD')
            time.sleep(.5)
            render(source, width, height, count)
        if mode in ('cpu', 'off'):
            for name in ('opengl32.dll', 'vulkan-1.dll'):
                if name not in initial and kernel.GetModuleHandleW(name):
                    raise AssertionError(mode + ' loaded ' + name)
        t = time.monotonic()
        _ctypes.FreeLibrary(module.d._handle)
        del module
        while kernel.GetModuleHandleW(str(dll)):
            if time.monotonic() - t > 12:
                raise AssertionError('DLL still referenced after shutdown')
            time.sleep(.01)
        times.append(round(1000*(time.monotonic()-t), 2))
    _, processes = job.sample()
    job.close()
    assert processes == 1, ('unexpected child process', processes)
    assert list(here.iterdir()) == [dll], 'unexpected file beside plugin'
    print(json.dumps(dict(mode=mode, frames=len(results), processes=processes,
                          unload_ms=times, hashes=results)))


def check_glass(fault, trace):
    """what the trace says of glass when a frame of it is spoilt, or takes too long, with the automatic choice"""
    if fault in ('runtime', 'entry', 'vulkan-runtime'):
        assert trace.count('VSFM glass unavailable ') == 1 and 'VSFM glass render ' not in trace, (fault, trace)
    elif fault in ('different', 'probe-different'):
        assert trace.count('VSFM glass mismatch ') == 1 and 'VSFM glass render ' not in trace, (fault, trace)
    elif fault in ('status', 'probe-timeout'):
        assert trace.count('VSFM glass fallback ') == 1 and 'VSFM glass render ' not in trace, (fault, trace)


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument('dll', type=Path)
    ap.add_argument('--reference', type=Path)
    ap.add_argument('--require-device', action='store_true')
    ap.add_argument('--cpu-only', action='store_true', help='check a /p:VSFMEnableGPU=false build')
    ap.add_argument('--cycles', type=int, default=4)
    ap.add_argument('--faults', action='store_true', help='use only with a VSFMGpuFaultTest build')
    ap.add_argument('--child', help=argparse.SUPPRESS)
    args = ap.parse_args()
    if args.child:
        return child(args.dll.resolve(), args.child, args.cycles)
    if args.cycles < 1:
        ap.error('use at least one unload cycle')
    if args.cpu_only and (args.require_device or args.faults):
        ap.error('--cpu-only is incompatible with --require-device and --faults')
    check_resources(args.dll, args.cpu_only)
    expected = None
    cases = [(m, '') for m in ['reference', 'cpu', 'off', 'auto', 'no-vulkan', 'staging', 'reuse', 'frames', 'close']]
    if args.faults:
        if b'VSFM_TEST_FAULT' not in args.dll.read_bytes():
            ap.error('build the test DLL with /p:VSFMGpuFaultTest=true')
        faults = ['startup', 'throw', 'status', 'different', 'timeout', 'late-throw', 'late-status', 'late-timeout']
        cases = [('reference', '')] + [(api, f) for api in ('vulkan', 'opengl') for f in faults]
        cases.extend([('auto', 'runtime'), ('auto', 'entry'), ('vulkan', 'hold'), ('vulkan', 'hold-init')])
        cases.extend(('auto', f) for f in ('different', 'status', 'slow-vk', 'no-gl',
                                                'probe-different', 'probe-timeout', 'vulkan-runtime'))
    else:
        assert b'VSFM_TEST_FAULT' not in args.dll.read_bytes(), 'test-only fault injection in release binary'
    for mode, fault in cases:
        cycles = args.cycles if mode == 'close' else 1
        with tempfile.TemporaryDirectory(prefix='VSFM 单 DLL ') as tmp:
            dll = Path(tmp) / 'VSFilterMod.dll'
            shutil.copyfile((args.reference or args.dll) if mode == 'reference' else args.dll, dll)
            cmd = [sys.executable, '-X', 'utf8', Path(__file__).resolve(), dll,
                   '--child', 'cpu' if mode == 'reference' else mode, '--cycles', str(cycles)]
            run = subprocess.run(cmd, cwd=tmp, env=dict(os.environ, VSFM_TEST_FAULT=fault),
                                 capture_output=True, timeout=90+cycles*15,
                                 encoding='utf-8', errors='replace')
            trace = run.stderr
            if run.returncode:
                raise RuntimeError((mode, run.returncode, trace[-1800:]))
            result = json.loads(run.stdout)
        hashes = result.pop('hashes')
        if mode == 'reference':
            expected = hashes
        each = len(expected)//3
        parts = [expected[k*each:(k+1)*each] for k in range(3)]
        target = [frames[0] for frames in parts] * cycles if mode == 'close' else expected
        if fault in ('hold', 'hold-init') or mode == 'reuse':
            target = []
            for frames in parts:
                if mode == 'reuse':
                    target.extend(frames + frames[::-1])
                elif fault == 'hold-init':
                    target.extend(frames[:1]*4 + frames)
                else:
                    target.extend(frames + frames[:1]*2 + frames)
        assert hashes == target, (mode, 'pixel mismatch')
        result['mode'] = mode
        result['particle_gpu'] = trace.count('VSFM particles render ')
        result['noise_split'] = trace.count('VSFM noise render-split ')
        result['noise_gpu'] = trace.count('VSFM noise render ') + result['noise_split']
        rendered_vk_noise = 'VSFM noise render backend=1' in trace or 'VSFM noise render-split backend=1' in trace
        result['glass_gpu'] = trace.count('VSFM glass render ')
        rendered = {'noise': result['noise_gpu'], 'particles': result['particle_gpu'], 'glass': result['glass_gpu']}
        result['whole_frames'] = trace.count('VSFM canvas render ')
        assert mode == 'frames' or not result['whole_frames'], (mode, trace)
        result['gl_checked'] = trace.count('VSFM noise verified backend=2')
        result['deferred_gl'] = trace.count('VSFM noise probe-gl ')
        if mode == 'reuse':
            for effect, probes in [('particles', 6), ('noise', 4), ('glass', 4)]:
                taken = result[effect+'_reused'] = trace.count(f'VSFM {effect} reuse ')
                if args.require_device:
                    assert taken == 1, trace
                    assert trace.count(f'VSFM {effect} verified ') >= probes, trace
                    assert rendered[effect] >= 2, trace
        if fault:
            result['fault'] = fault
            for effect in (['noise'] if mode == 'opengl' else ['particles', 'noise', 'glass']):
                if effect == 'glass' and (mode == 'auto' or fault.startswith('probe-')):
                    check_glass(fault, trace)
                    continue
                if fault == 'vulkan-runtime':
                    assert 'VSFM particles unavailable ' in trace and not result['particle_gpu'], trace
                    assert 'VSFM noise verified backend=1' not in trace and result['gl_checked'] >= 2, trace
                    continue
                if fault.startswith('probe-'):
                    assert f'VSFM {effect} isolate ' in trace, trace
                    tag = 'mismatch' if fault == 'probe-different' else 'fallback'
                    assert trace.count(f'VSFM {effect} {tag} ') == 1, (fault, trace)
                    assert not result['particle_gpu'] and not rendered_vk_noise, trace
                    if fault == 'probe-different':
                        assert result['deferred_gl'] == 1 and result['gl_checked'] >= 2, trace
                    continue
                if mode == 'auto' and fault in ('different', 'status', 'slow-vk', 'no-gl'):
                    if effect == 'noise':
                        assert result['deferred_gl'] == 1, (fault, trace)
                        if fault == 'no-gl':
                            assert 'VSFM noise gl-unavailable ' in trace and not result['gl_checked'], trace
                            assert 'VSFM noise selected backend=0' in trace, trace
                        else:
                            assert result['gl_checked'] >= 2 and 'VSFM noise gl-ready ' in trace, trace
                        if fault in ('different', 'status'):
                            event = 'mismatch' if fault == 'different' else 'error'
                            assert f'VSFM noise {event} backend=1' in trace, trace
                            assert not rendered_vk_noise, trace
                        continue
                    if fault in ('slow-vk', 'no-gl'):
                        continue
                if fault == 'hold-init':
                    assert trace.count(f'VSFM {effect} launch ') == 3, (mode, fault, trace)
                    # (the third and the fourth wait for the two that still close)
                    assert trace.count(f'VSFM {effect} busy ') == 2, (mode, fault, trace)
                    assert rendered[effect], (mode, fault, trace)
                    continue
                tag = 'mismatch' if fault == 'different' else (
                    'unavailable' if fault in ('startup', 'runtime', 'entry') and effect != 'noise' else 'fallback')
                assert trace.count(f'VSFM {effect} {tag} ') == 1, (mode, fault, trace)
                if fault == 'hold':
                    assert trace.count(f'VSFM {effect} launch ') == 2, (mode, fault, trace)
                    assert trace.count(f'VSFM {effect} unavailable ') == 2, (mode, fault, trace)
                if fault.startswith('late-') or fault == 'hold':
                    assert rendered[effect], (mode, fault, trace)
        else:
            assert ' mismatch ' not in trace, (mode, trace)
        # ('off' leaves the choice to the setting GPU, which is 0 unless the user of this PC has changed it)
        if mode == 'cpu' or args.cpu_only or mode == 'off' and not setting():
            assert not any('VSFM ' + e in trace for e in ('particles', 'noise', 'glass', 'canvas')), (mode, trace)
        if mode == 'no-vulkan':
            assert not result['particle_gpu'] and not result['glass_gpu'] and 'VSFM noise verified backend=1' not in trace
            if args.require_device:
                assert 'VSFM particles unavailable' in trace and 'VSFM glass unavailable' in trace
        if args.require_device and mode == 'frames':
            assert result['whole_frames'], trace
        if args.require_device and not fault and mode in ('auto', 'staging'):
            # (both were timed, and the processor may have won. The forced cases above and below need the card)
            assert result['particle_gpu'] or 'VSFM particles cpu ' in trace, (mode, trace)
            assert result['noise_gpu'] or 'VSFM noise selected backend=0' in trace, (mode, trace)
            assert result['glass_gpu'] or 'VSFM glass cpu ' in trace, (mode, trace)
            if mode == 'staging':
                assert 'ready-staged' in trace and 'VSFM noise direct' not in trace and 'VSFM glass ready-direct' not in trace
        print(json.dumps(result), flush=True)


if __name__ == '__main__':
    main()
