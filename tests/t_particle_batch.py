"""Compare the compact particle path with the ordinary line painter over seeks."""
import random
import numpy as np
from csri import Dll
from bench_particles import header

def scene(common, count, shutter):
    rng = random.Random(401)
    lines = []
    shapes = ['m 0 0 l 3 0 3 3 0 3', 'm -2 1 l 4 2 2 6 0 2',
              'm 2 0 l 4 4 1 3 0 4', 'm 0 0 b 6 0 6 8 0 8 l 0 0']
    for i in range(count):
        x, y = rng.randrange(-30,630), rng.randrange(-20,350)
        dx, dy = rng.randrange(-250,250), rng.randrange(-180,180)
        if common and not (dx or dy):
            dx = 14
        if not common and i % 7 == 0:
            dy = 0
        if not common and i % 5 == 0:
            dx = 0
        a = 300 if common else 300 + i%15
        z = 1500 if common else 1500 - i%17
        move = r'\move(%d,%d,%d,%d,%d,%d)' % (x,y,x+dx,y+dy,a,z)
        paint = r'\1c&H%06X&\1a&H%02X&' % (rng.randrange(1<<24),rng.randrange(256))
        anim = [r'\t(\1a&H75&)', r'\t(100,770,\1c&H003344&)\t(790,1160,\c&HFF77BB&)',
                r'\fade(240,30,255,200,530,1250,1890)', ''][i%4]
        motion = r'\motionblur(%d)' % [0,90,180,270,360,720][i%6] if shutter else ''
        start = '00.00' if common or i%9 else '00.10'
        end = '02.00' if i%10 else '01.23'
        prefix = 'Dialogue: %d,0:00:%s,0:00:%s,Default,,0,0,0,,' % (i%3,start,end)
        lines.append(prefix + '{' + motion + move + paint + anim + r'\p1}' + shapes[i%len(shapes)])
    return '\n'.join(lines)

def check(dll, common, width, height, fps, shutter=False):
    info = header.replace('1920','640').replace('1080','360').replace('VideoFPS: 25','VideoFPS: %d'%fps)
    data = info + scene(common,777,shutter)
    # An explicit zero rotation keeps the reference on the ordinary painter.
    ref = data.replace(r'\p1}',r'\frz0\p1}')
    a,b = [dll.open(s.encode('utf-8-sig'),None,width,height) for s in (ref,data)]
    try:
        times = [250,260,279,280,289,290,299,300,301,309,320,340,360,473,700,1229,1230,
                 1479,1480,1490,1499,1500,1510,1520,1700,990,990,309,201,12,101,1999,2000,700]
        for ms in times:
            left, right = a.draw(ms/1000.), b.draw(ms/1000.)
            assert np.array_equal(left,right), (common,width,fps,ms,np.sum(left!=right))
        print('ok', common, width, height, fps, shutter)
    finally:
        a.close()
        b.close()

if __name__ == '__main__':
    dll = Dll()
    for common in [True,False]:
        for w,h,fps in [(640,360,25), (854,480,60), (320,180,24)]:
            check(dll,common,w,h,fps)
            check(dll,common,w,h,fps,True)
