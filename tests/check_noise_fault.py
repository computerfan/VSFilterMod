"""Run in the x64 developer shell. No graphics drivers or SDK needed."""
import argparse
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
import time


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('dll', type=Path)
    args = parser.parse_args()
    if os.getenv('VSCMD_ARG_TGT_ARCH') != 'x64':
        parser.error('requires an x64 VS developer shell')
    here = Path(__file__).resolve().parent
    with tempfile.TemporaryDirectory(prefix='vsfm-fault-', ignore_cleanup_errors=False) as tmp:
        dll = Path(tmp) / 'VSFilterMod.dll'
        shutil.copyfile(args.dll, dll)
        subprocess.run(['cl.exe', '/nologo', '/O2', '/EHsc', '/MT', here / 'noise_fault.cpp',
                        '/FeVSFilterMod.Noise.exe'], cwd=tmp, check=True)
        print('fault,frames_equal,cpu_fallback')
        for kind in ('exit', 'timeout', 'bad-id', 'status', 'different'):
            cmd = [sys.executable, '-X', 'utf8', here / 'check_noise_gpu.py', dll,
                   '--cases', '4', '--mode', 'vulkan']
            p = subprocess.run(cmd, env=dict(os.environ, VSFM_FAULT=kind), capture_output=True,
                               encoding='utf-8', errors='replace', timeout=30)
            if p.returncode or 'VSFM noise fallback' not in p.stderr or (
                    kind == 'different' and 'VSFM noise mismatch' not in p.stderr):
                raise AssertionError(kind + '\n' + p.stderr)
            print(kind, int(p.stdout), True, sep=',')
        # The child exits asynchronously on the scene's stop event.
        time.sleep(.1)


if __name__ == '__main__':
    main()
