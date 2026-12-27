"""Compare changing vector drawings with the full override parser, including seeks."""
from bench_particles import header
from csri import Dll
import numpy as np

dll = Dll()
prefix = 'Dialogue: 1,0:00:00.00,0:00:02.00,Default,,0,0,0,fx,'
shape = 'm 0 0 l 9 0 7 8 0 6'
tags = [
    r'\org(320,130)\blur5\c&HACBEFF&\t(0,200,\blur1)\bord0'
    r'\move(123,83,316.70989761092,117.67576791809,305.11945392492,705.11945392492)'
    r'\p1\t(305.11945392492,705.11945392492,\fsc200\blur3)\fad(0,200)',
    r'\fscx150\fscy150\3c&HFFFFFF&\bord0\t(100,600,\1c&HFFA2AD&\3c&HFFA2AD&)'
    r'\1c&HFFFFFF&\blur2\fad(200,500)\move(210,112,290,220,0,0.099088386841062)'
    r'\t(200,500,\fscx100\fscy100\shad2)\4a&H99&\bord0.3\blur2\1a&HA4&}{\p1',
    r'\move(-12.875,200,565.125,42)\p1\bord2.3\t(10,850,\bord4.6\1a&H59&\3c&H123456&)'
    r'\t(351,1260,\fscx130.9\fscy170\shad1.5\4c&HCC8822&\4a&H4F&)',
    # Late unsupported tags must fall back without applying the prefix twice.
    r'\move(300,121,404,301)\p1\t(100,900,\blur2\bord3)\frz25\clip(290,99,370,221)',
    r'\move(330,100,400,150)\p1\t(120,930,1.5,\fsc160\blur2)',
]
def scene(ref, scaled):
    info = header.replace('1920','640').replace('1080','360').replace('Shadow: yes','Shadow: '+scaled)
    # An explicit zero rotation is outside the literal subset.
    lines = [prefix+'{'+(r'\frz0' if ref else '')+t+'}'+shape for t in tags]
    return (info+'\n'.join(lines)).encode('utf-8-sig')

for w,h,scaled in [(640,360,'yes'),(854,480,'yes'),(800,600,'no')]:
    a,b = [dll.open(scene(ref,scaled),None,w,h) for ref in (True,False)]
    try:
        for ms in (0,10,100,199,200,304,305,306,410,499,500,600,704,705,805,1260,1830,1990,611,299,8,1600):
            x,y = a.draw(ms/1000.),b.draw(ms/1000.)
            assert np.array_equal(x,y),(w,h,ms,np.sum(x!=y))
        print('ok changing vector geometry and fallback',w,h,scaled)
    finally:
        a.close()
        b.close()
