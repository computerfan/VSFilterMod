"""Compare actual AviSynth+ GetFrame calls (Windows). First build avs_frames.cpp.
The two renderers run in separate short-lived processes. Pixel tests are
untimed, timing runs alternate which DLL starts first. No registration.
"""
from pathlib import Path
import argparse
import csv
import io
import itertools
import subprocess
import tempfile

import numpy as np
from head import head

def scenes():
    for key, t, text in [
        ('motion', '0:00:00.00', r'{\an5\move(70,90,240,100,0,1400)\fs48\bord3\shad1\1c&HF47C3A&\t(10,800,\1c&H15B3EC&)}Sample'),
        ('p1', '0:00:00.00', r'{\an5\pos(156,92)\fs42\bord2\mbord(3,&HBBFA85&)\mbsoft(1)\stagger(pop,30,100,22)\shine(0,500,36)\particles(hearts,0,900,80,5,3)}P1'),
        ('plain', '0:00:00.00', r'{\an5\pos(155,150)\fs17\bord1\shad1}Speech'),
        ('idle', '0:00:09.00', 'Later')]:
        data = head(320, 180, '') + 'Dialogue: 0,' + t + ',0:00:11.00,Bare,,0,0,0,,' + text + '\n'
        yield key, data.encode('utf-8-sig')


def run(a, dll, path, fmt, w, h, n, accurate, crop, mode='pixels'):
    cmd = [a.helper.resolve(), dll.resolve() if dll else '-', path.resolve(), fmt, w, h, n, accurate, crop, mode]
    p = subprocess.run([str(x) for x in cmd], stdout=subprocess.PIPE, stderr=subprocess.PIPE, timeout=120)
    if p.returncode:
        raise RuntimeError((fmt, path.name, p.returncode, p.stderr.decode(errors='replace')[:500]))
    if mode=='pixels':
        samples = w*h * {'420': 3, '422': 4, '444': 6}[fmt[3:6]]//2
        size = samples*(1 if fmt.endswith('P8') else 2)*n
        if len(p.stdout)!=size:
            raise ValueError((fmt,len(p.stdout),size))
        return p.stdout
    rows = list(csv.DictReader(io.StringIO(p.stdout.decode('ascii'))))
    if len(rows)!=n:
        raise ValueError((len(rows),n))
    return [float(x['milliseconds']) for x in rows[3:]]


def check(a, files, report):
    report.writerow(['case','format','width','height','accurate','crop','frames','different_bytes','active_bytes'])
    total=0
    for pix, ss in itertools.product(a.depths, (420,422,444)):
        fmt='YUV%dP%d'%(ss,pix)
        for name in a.cases:
            for accurate in ([0] if pix==8 else [0,1]):
                for w,h,crop in [(384,216,0),(386,218,2)]:
                    n=a.frames
                    path=files[name]
                    plain=run(a,None,path,fmt,w,h,n,accurate,crop)
                    ref=run(a,a.before,path,fmt,w,h,n,accurate,crop) if a.before else plain
                    got=run(a,a.after,path,fmt,w,h,n,accurate,crop)
                    diff=lambda x,y: int(np.count_nonzero(np.frombuffer(x,np.uint8)!=np.frombuffer(y,np.uint8)))
                    changed=diff(got,plain)
                    error=diff(got,ref) if a.before or name=='idle' else 0
                    report.writerow((name,fmt,w,h,accurate,crop,n,error if a.before or name=='idle' else '',changed))
                    if error or (changed==0)!=(name=='idle'):
                        raise ValueError((name,fmt,w,h,accurate,crop,error,changed))
                    if pix>8 and np.frombuffer(got,'<u2').max()>=(1<<pix):
                        raise ValueError(('sample overflow',fmt))
                    total+=n
        print(fmt, total, 'frames checked',flush=True)


def bench(a,files,report):
    report.writerow(['case','format','width','height','accurate','n','before_p50_ms','p50_ms','before_p95_ms','p95_ms','faster_rounds'])
    for pix,name,h in itertools.product(a.depths,a.cases,a.heights):
        fmt='YUV420P%d'%pix
        w=h*16//9
        times=[[],[]]
        wins=0
        for r in range(a.rounds):
            for k in ([0,1] if r%2==0 else [1,0]):
                src=[a.before,a.after][k]
                data=run(a,src,files[name],fmt,w,h,a.frames+3,a.accurate,0,'time')
                times[k].extend(data)
            wins+=int(np.median(times[0][-a.frames:])>np.median(times[1][-a.frames:]))
        stats=[round(float(np.percentile(values,q)),4) for q in (50,95) for values in times]
        report.writerow((name,fmt,w,h,a.accurate,len(times[0]),*stats,wins))
        print(name,fmt,h,stats,wins,flush=True)


def main():
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument('helper',type=Path)
    p.add_argument('after',type=Path)
    p.add_argument('--before',type=Path)
    p.add_argument('--out',type=Path,required=True)
    p.add_argument('--depths',nargs='+',type=int,default=[8,10,16],choices=[8,10,12,14,16])
    p.add_argument('--cases',nargs='+',default=['motion','idle'],choices=list(dict(scenes())))
    p.add_argument('--frames',type=int,default=6)
    p.add_argument('--bench',action='store_true')
    p.add_argument('--heights',type=int,nargs='+',default=[1080,2160])
    p.add_argument('--accurate',type=int,choices=[0,1],default=0)
    p.add_argument('--rounds',type=int,default=4)
    a=p.parse_args()
    if (a.bench and not a.before) or not 2<=a.frames<=200 or a.rounds<1:
        p.error('use 2..200 frames, positive rounds and --before for timings')
    with tempfile.TemporaryDirectory(prefix='vsfm-yuv-') as tmp, a.out.open('w',encoding='utf8',newline='') as out:
        files={}
        for key, data in scenes():
            files[key]=Path(tmp)/(key+'.ass')
            files[key].write_bytes(data)
        (bench if a.bench else check)(a,files,csv.writer(out))

if __name__=='__main__':
    main()
