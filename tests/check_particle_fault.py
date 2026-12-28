"""Exercise CPU recovery with a disposable test worker. Requires an x64 VS shell."""
import argparse
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
import time

import numpy as np
from check_particle_gpu import shutter
from csri import Dll


def child(dll):
    os.environ.update(VSFILTERMOD_PARTICLE_BACKEND='cpu', VSFILTERMOD_PARTICLE_TRACE='1')
    module = Dll(str(dll))
    src = shutter(6331, 360)
    ref = module.open(src, w=1920, h=1080)
    try:
        frame = ref.draw(.8)
        assert np.ptp(frame[:, :, 1])
        frame.tofile('reference.bgra')
        os.environ['VSFILTERMOD_PARTICLE_BACKEND'] = 'vulkan'
        test = module.open(src, w=1920, h=1080)
        try:
            for i in range(13):
                t = .8 if i < 9 else [1.1, .38, 2.74, .401][i-9]
                target = frame if t == .8 else ref.draw(t)
                assert np.array_equal(target, test.draw(t)), (os.environ['VSFM_FAULT'], i)
                if not i:
                    time.sleep(.18)
        finally:
            test.close()
    finally:
        ref.close()
    print(13)


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument('dll', type=Path)
    p.add_argument('--child', action='store_true', help=argparse.SUPPRESS)
    args = p.parse_args()
    if args.child:
        return child(args.dll)
    if os.getenv('VSCMD_ARG_TGT_ARCH') != 'x64':
        p.error('run from an x64 VS developer shell')
    here = Path(__file__).resolve()
    with tempfile.TemporaryDirectory(prefix='vsfm-particle-fault-') as folder:
        dll = Path(folder)/'VSFilterMod.dll'
        shutil.copyfile(args.dll, dll)
        subprocess.run(['cl.exe', '/nologo', '/O2', '/MT', '/EHsc', here.with_name('particle_fault.cpp'),
                        '/FeTest.exe'], cwd=folder, stdout=subprocess.DEVNULL, check=True)
        print('fault,frames_equal,verified,rendered,recovered')
        for case in ['missing', 'startup', 'version', 'different', 'bad-id', 'exit', 'timeout', 'status',
                     'late-bad-id', 'late-exit', 'late-timeout', 'late-status']:
            if case == 'startup':
                (Path(folder)/'Test.exe').rename(Path(folder)/'VSFilterMod.Particles.exe')
            proc = subprocess.run([sys.executable, '-X', 'utf8', here, dll, '--child'], cwd=folder,
                                  env=dict(os.environ, VSFM_FAULT=case), capture_output=True, timeout=45,
                                  encoding='utf-8', errors='replace')
            expected = ('unavailable' if case in ('missing', 'version', 'startup') else
                        'mismatch' if case == 'different' else 'fallback')
            verified = proc.stderr.count('VSFM particles verified ')
            rendered = proc.stderr.count('VSFM particles render ')
            if (proc.returncode or f'VSFM particles {expected} ' not in proc.stderr or
                    case.startswith('late-') and (verified != 3 or rendered != 1)):
                raise AssertionError(case+'\n'+proc.stderr)
            print(case, int(proc.stdout), verified, rendered, True, sep=',', flush=True)
        time.sleep(.1)


if __name__ == '__main__':
    main()
