"""Check the opt-in CPU/GPU split against a CPU instance, including the seam.
Use on a machine with at least one supported device and a matching worker.
"""
import argparse
import os
from pathlib import Path
import random
import subprocess
import sys
import time

import numpy as np

from csri import Dll
from head import head


def exercise(dll, count):
    width, height = 1405, 787
    lines = []
    rng = random.Random(41)
    for i in range(count):
        x = 7+i%11
        y = 13+i%7
        fill = (r'\1noise(%d,0.24,%d,%d,%.3f,1.35,%d,%d,%.3f,109,5,'
                r'&H682097&,&HEB642B&,&HFFD174&)' %
                (rng.choice([120,512,864]),rng.choice([1,2,3]),i-8,rng.choice([.4,.9]),i%2,
                 (i//2)%2,rng.uniform(-70,70)))
        draw = (r'{\an7\pos(0,0)\clip(%d,%d,%d,%d)\fad(230,250)%s\p1}m 0 0 l %d 0 %d %d 0 %d' %
                (x,y,width-(i%4),height-3,fill,width,width,height,height))
        lines.append('Dialogue: 0,0:00:%02d.00,0:00:%02d.00,Bare,,0,0,0,,%s\n' % (i,i+1,draw))
    data = (head(width,height,'') + ''.join(lines)).encode('utf-8-sig')
    mod = Dll(str(dll))
    os.environ['VSFILTERMOD_NOISE_BACKEND'] = 'cpu'
    ref = mod.open(data,w=width,h=height)
    try:
        first = ref.draw(.2)
        os.environ.update(VSFILTERMOD_NOISE_BACKEND='auto', VSFILTERMOD_NOISE_SPLIT='1', VSFILTERMOD_NOISE_TRACE='1')
        auto = mod.open(data,w=width,h=height)
        try:
            assert np.array_equal(auto.draw(.2),first)
            time.sleep(.7)
            times = [(i+t) for i in range(count) for t in (.02,.12,.33,.77,.91)]
            rng.shuffle(times)
            for t in times:
                a, b = ref.draw(t), auto.draw(t)
                if not np.array_equal(a,b):
                    raise AssertionError((t,np.argwhere(a!=b)[0]))
        finally:
            auto.close()
    finally:
        ref.close()
    print(1+len(times))


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument('dll',type=Path)
    p.add_argument('--cases',type=int,choices=range(8,55),default=20)
    p.add_argument('--child',action='store_true',help=argparse.SUPPRESS)
    a = p.parse_args()
    if a.child:
        return exercise(a.dll,a.cases)
    run = subprocess.run([sys.executable,'-X','utf8',__file__,a.dll,'--child','--cases',str(a.cases)],
                         capture_output=True,encoding='utf-8',errors='replace')
    sys.stderr.write(run.stderr)
    run.check_returncode()
    split = run.stderr.count('noise split ')
    if not split or any('noise '+s+' ' in run.stderr for s in ('mismatch','fallback','error')):
        raise AssertionError('no eligible split or device failure')
    print('cases,frames_equal,split_starts,solo_fallbacks')
    print(a.cases,int(run.stdout),split,run.stderr.count('noise solo '),sep=',')


if __name__ == '__main__':
    main()
