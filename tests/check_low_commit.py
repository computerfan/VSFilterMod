"""Repeat t_short.py under tight process limits. Run manually on Windows x64.

The normal sweep includes limits as low as 8 KiB, where even a thread's
stack may be refused. Here we stress the word and blur workers at larger
limits and report every child exit, including stack failures.
"""
import argparse
from concurrent.futures import ThreadPoolExecutor
import csv
import os
from pathlib import Path
import subprocess
import sys

HERE = Path(__file__).resolve().parent
# Exercise the lower end of the sweep, group buffers, and both sides of
# the cutoff for using the thread pool. Each task runs in a fresh process.
CASES = [(0, size) for size in (741455, 1 << 20, 1482910, 2 << 20)]
CASES += [(1, size) for size in (12 << 20, (16 << 20) - 4096, (16 << 20) + 4096)]


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('dll', type=Path)
    parser.add_argument('--rounds', type=int, default=10)
    parser.add_argument('--jobs', type=int, default=4)
    args = parser.parse_args()
    if args.rounds < 1 or not 1 <= args.jobs <= 16:
        parser.error('positive rounds and 1..16 jobs required')
    env = dict(os.environ, VSFILTERMOD_DLL=str(args.dll.resolve(strict=True)))

    def run(item):
        rep, scene, room = item
        cmd = [sys.executable, '-X', 'utf8', str(HERE/'t_short.py'), str(scene), str(room)]
        proc = subprocess.run(cmd, capture_output=True, env=env, timeout=60)
        if proc.returncode:
            if proc.stderr:
                print(proc.stderr.decode('utf-8', 'replace').strip(), file=sys.stderr)
            return rep, scene, room, hex(proc.returncode & 0xffffffff), None, None
        limited, recovered = map(int, proc.stdout.split())
        return rep, scene, room, '0x0', limited, recovered

    failed = shortened = 0
    out = csv.writer(sys.stdout, lineterminator='\n')
    out.writerow(['round', 'scene', 'extra_bytes', 'exit_code', 'limited_pixels_changed', 'recovered_pixels_changed'])
    jobs = ((rep, scene, size) for rep in range(1, args.rounds+1) for scene, size in CASES)
    with ThreadPoolExecutor(max_workers=args.jobs) as pool:
        for result in pool.map(run, jobs):
            out.writerow(result)
            failed += result[-1] != 0
            shortened += bool(result[-2])
    if failed or not shortened:
        raise SystemExit(f'{failed} failed attempts, {shortened} incomplete frames under the limit')


if __name__ == '__main__':
    main()
