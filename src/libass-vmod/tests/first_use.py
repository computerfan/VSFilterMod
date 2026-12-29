"""Check first use and backwards seeks with the Win64 CSRI adapter.

Run in a fresh process. An auto-mode drawing should not load either DirectWrite
or Vulkan. A later text event and a sufficiently large edge blur should continue
to work on the very same track. --vulkan requires a Vulkan build and loader.
"""
import argparse
import ctypes as C
from hashlib import sha256
import os
import subprocess
import sys
from pathlib import Path
import threading

import numpy as np

from parity import Dll
from head import head


def source():
    def line(i, body):
        return f'Dialogue: 0,0:00:0{i}.00,0:00:0{i+1}.00,Bare,,0,0,0,,{body}\n'

    at = r'\an5\pos(320,135)'
    box = r'\p1}m 0 0 l 496 0 496 162 0 162'
    script = (head(640, 270, '') +
              line(1, '{' + at + box) +
              line(2, '{' + at + r'\fs28\bord2}DirectWrite 始') +
              line(3, '{' + at + r'\be32' + box))
    return script.encode('utf-8-sig')


def run(path, use_vulkan, mode):
    d = Dll(path.resolve())
    module = C.WinDLL('kernel32').GetModuleHandleW
    module.argtypes = [C.c_wchar_p]
    module.restype = C.c_void_p

    def loaded():
        return bool(module('dwrite.dll')), bool(module('vulkan-1.dll'))

    baseline = loaded()
    outputs = {}
    track = d.open(source(), 'libass-vmod', 1920, 1080)
    try:
        if mode == 'auto':
            assert loaded() == baseline, ('open', baseline, loaded())
        for t in (0.5, 1.1, 2.3, 1.2, 3.3, 2.1, 1.9, 3.8, 0.1):
            frame = track.draw(t)
            key = int(t)
            if mode == 'auto' and t == 1.1:
                assert loaded() == baseline, ('drawing', baseline, loaded())
            if mode == 'auto' and t == 2.3:
                assert loaded() == (True, baseline[1]), ('text', loaded())
            if t == 3.3:
                if mode == 'auto' and use_vulkan:
                    assert loaded()[1], ('edge blur', loaded())
                if mode == 'off':
                    assert loaded()[1] == baseline[1], ('CPU-only mode', loaded())
            if key in outputs:
                assert np.array_equal(outputs[key], frame), (mode, t)
            else:
                outputs[key] = frame
    finally:
        track.close()
    for i in range(4):
        for j in range(i):
            assert not np.array_equal(outputs[i], outputs[j]), ('missing effect', i, j)
    print(*(sha256(outputs[i]).hexdigest() for i in range(4)))


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument('library', type=Path)
    p.add_argument('--vulkan', action='store_true')
    p.add_argument('--stack-kib', type=int, help='run the adapter on a host thread with this stack reservation')
    p.add_argument('--worker', choices=['auto', 'off'], help=argparse.SUPPRESS)
    args = p.parse_args()
    if not args.worker:
        # The DLL can have its own C runtime. Select the mode before the
        # loader initializes that runtime's environment.
        def probe(mode):
            env = dict(os.environ, LIBASS_VMOD_GPU=mode)
            return subprocess.check_output([sys.executable, '-B', __file__,
                                            *sys.argv[1:], '--worker', mode], env=env)
        a, b = probe('off'), probe('auto')
        assert len(a.split()) == 4 and a == b
        print('Empty, drawing, font and large blur events match on repeated seeks in both modes')
        return
    if not args.stack_kib:
        run(args.library, args.vulkan, args.worker)
        return
    from concurrent.futures import ThreadPoolExecutor
    threading.stack_size(args.stack_kib * 1024)
    with ThreadPoolExecutor(max_workers=1) as pool:
        pool.submit(run, args.library, args.vulkan, args.worker).result()


if __name__ == '__main__':
    main()
