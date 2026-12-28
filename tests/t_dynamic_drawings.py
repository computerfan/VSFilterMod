"""Pixel parity for repeated vector transformations, body and shadow phases."""
from bench_particles import header
from csri import Dll
import numpy as np

box = 'm 0 0 l 1 0 1 1 0 1 0 0'
paths = [box,'m -1 0 l 4 1 2 6 -2 5','m 1 0 b 6 1 5 5 3 5 l 0 4']
style = next(s for s in header.splitlines() if s.startswith('Style: '))

def scene(ref,align,scaled):
    info = header.replace('1920','640').replace('1080','360').replace('Shadow: yes','Shadow: '+scaled)
    info = info.replace(style,style.replace(',7,0,0,0,1',',%d,0,0,0,1'%align))
    text = r'{\an5\pos(320,180)\fs31\shad2\bord2\blur1}Layers'
    rows = []
    def row(layer,body,start='00.00',end='02.00'):
        rows.append('Dialogue: %d,0:00:%s,0:00:%s,Default,,0,0,0,fx,%s'%(layer,start,end,body))
    row(0,text)
    for i in range(768):
        layer = 1 if i%8 else 0
        if i%113 == 0:
            row(layer,text.replace('320,180','282,178'))
        x,y = (i*19)%551+17,(i*53)%313+9
        if i%11 == 0: x = -2
        if i%13 == 0: y = -1
        x1,y1 = 645-x,360-y
        # Overlap events of different opacities in several layers and repeat
        # each shape at many offsets (including near the screen boundary).
        tags = r'\move(%d.125,%d,%d.75,%d,47.5,1623.95)'%(x,y,x1,y1)
        color = i*142823%16777216
        if i%4 == 0:
            # Also exercise the separate static batch between dynamic runs.
            tags = r'\move(%d,%d,%d,%d)\bord1\c&H%06X&\p1'%(x,y,x1,y1,color)
        else:
            tags += r'\1a&H%02X&\3a&H%02X&\4a&H%02X&\c&H%06X&\3c&H2413FF&\4c&H88DD11&'%(
                [0,38,255,190,254][i%5],i%256,(i*43)%256,color)
            tags += r'\t(47,413,\1c&HFEA921&\3c&H91BEFF&)\fad(133,190)'
            if i%3 == 0:
                tags += r'\org(636.5,330.25)\fsc103.645\bord0\shad0.01\t(170,970,\blur2.75\fsc255)'
            elif i%3 == 1:
                tags += r'\fscx152\fscy130\bord0.3\blur2\t(200,500,\fscx100\fscy100\shad2)'
            else:
                tags += r'\shad1.25\bord0.01\t(81,995,\bord2.5\blur0.8\shad0\1a&HFF&)'
            if i%19 == 0:
                tags += r'\clip(60,80,420,290)\frz23'
            tags += (r'}{\p1' if i%7 else r'\p1')
        # An explicit zero edge blur forces the ordinary layout, rasterizer and draw calls.
        s = '{'+(r'\be0' if ref else '')+tags+'}'+paths[i%3]
        row(layer,s,'00.17' if i%9==0 else '00.00','01.11' if i%5==0 else '02.00')
    return (info+'\n'.join(rows)+'\n').encode('utf-8-sig')

def check(dll,align,scaled,w,h):
    a,b = [dll.open(scene(ref,align,scaled),None,w,h) for ref in (True,False)]
    try:
        for ms in [0,47,84,170,200,270,412,500,650,862,1099,1110,1750,1910,1999,2000,
                   760,125,862,200,9,1700]:
            x,y = a.draw(ms/1000.),b.draw(ms/1000.)
            assert np.array_equal(x,y),(align,scaled,w,h,ms,np.sum(x!=y))
        print('ok mixed vector phases and seeks',align,scaled,w,h,flush=True)
    finally:
        a.close()
        b.close()

def rotated(ref):
    # Disjoint Bezier contours, changing angle, shadows, and overlapping
    # colour/opacity changes. No movement tags are needed on a fixed pivot.
    contour = ('m 5 0 b 0 0 0 9 5 9 b 11 9 11 0 5 0 '
               'm 5 16 b 2 16 2 21 5 21 b 8 21 8 16 5 16')
    lines = []
    for i in range(448):
        x,y = 64+(i*73)%535,34+(i*43)%280
        tag = (r'\pos(%d.375,%d.75)\an%d\fscx0\fscy0\frz%d'
               r'\t(0,270,\fscx93\fscy87)\t(270,1000,\fscx0\fscy0)'
               r'\t(\frz-45)\1c%06X\4c&H5533FF&\bord0\shad2.5\blur1.5'
               r'\t(205,620,\alpha&HAA&)\t(650,995,\alpha&HFF&)\p1') % (
                x,y,i%9+1,(i%17)*15,(i*93751)%16777216)
        if i%13 == 0:
            tag += r'\org(245,119.125)'
        if i%17 == 0:
            tag += r'\t(400,900,2,\fscx65)'
        lines.append('Dialogue: 0,0:00:00.00,0:00:01.00,Default,,0,0,0,,{'
                     +(r'\be0' if ref else '')+tag+'}'+contour)
    info = header.replace('1920','640').replace('1080','360')
    return (info+'\n'.join(lines)).encode('utf-8-sig')

def check_rotation(dll):
    a,b = [dll.open(rotated(ref),None,853,479) for ref in (True,False)]
    try:
        for ms in (0,1,59,168,269,270,301,453,617,800,995,999,700,270,148):
            x,y = a.draw(ms/1000.),b.draw(ms/1000.)
            assert np.array_equal(x,y),('rotation',ms,np.sum(x!=y))
        print('ok fixed positions, Bezier contours and rotation')
    finally:
        a.close()
        b.close()

def check_rounding(dll):
    # Use one unchanged on-screen event as the reference. Adding \be0 to
    # force the generic parser would also disable its stable-word cache.
    info = header.replace('1920','320').replace('1080','180')
    prefix = 'Dialogue: 0,0:00:00.00,0:00:02.00,Default,,0,0,0,fx,'
    path = 'm 0 0 l 7 0 7 1 0 1'
    offscreen = prefix+r'{\move(490,210,480,200)\t(0,300,\fsc120)\p1}'+path
    cases = [
        # The centre of an odd-height rectangle is truncated towards zero.
        r'\an5\move(130,-3,130,50,0,800)\frz45\fscy113\t(1000,1300,\fscx150)',
        # Interpolating a fixed pivot can put it just below an integer.
        r'\pos(230,158)\org(214.25,142)\frz90\t(\blur2.131)',
        r'\pos(230,158)\org(214,142)\frz90\t(\blur2.131)',
    ]
    for tags in cases:
        event = prefix+'{'+tags+r'\p1}'+path
        tracks = [dll.open((info+event+'\n'+(offscreen+'\n')*n).encode('utf-8-sig'),None,320,180)
                  for n in (0,127)]
        try:
            for ms in (0,250,300,20,120,830,1533,200,0,799):
                a,b = [s.draw(ms/1000.) for s in tracks]
                assert np.array_equal(a,b),('rounding',tags,ms,np.sum(a!=b))
                if ms==300: assert np.ptp(a[:,:,1])>0
        finally:
            for track in tracks:
                track.close()
    print('ok preserve first projection and stationary pivot rounding')

def check_masks(dll):
    # Exercise the small Gaussian kernels, the general one, masks too big
    # for the atlas and a change in the number of active drawings.
    info = header.replace('1920','320').replace('1080','180')
    lines = []
    for i in range(233):
        end = '01.00' if i >= 103 else '02.00'
        sigma = [0,0.01,0.18,0.85,1.45,2.5,3.5,4.5,5.6,6,11.8][i%11]
        tag = (r'\pos(%d.125,%d.375)\frz%d\shad0.5\bord%s\blur%s\1a&H72&'
               r'\fscx%d\t(50,650,\fscy145\blur%s)\p1') % (
                    i*37%310,i*47%174,0 if i%2 else 117,[0,0.125,1.5][i%3],
                    sigma,1250 if i%7==0 else 124,12-sigma)
        lines.append('Dialogue: 0,0:00:00.00,0:00:'+end+',Default,,0,0,0,,{'+tag+
                     '}m 0 0 l 7 0 7 5 0 5')
    src = info+'\n'.join(lines)
    a,b = [dll.open(text.encode('ascii'),None,320,180)
           for text in (src.replace(r'{\pos',r'{\be0\pos'),src)]
    try:
        for ms in (0,49,50,127,282,437,623,650,1000,1711,550,0):
            x,y = a.draw(ms/1000.),b.draw(ms/1000.)
            assert np.ptp(x[:,:,0])>0 and np.array_equal(x,y),('mask',ms,np.sum(x!=y))
        print('ok ASCII drawings, blur kernels, oversized masks and batch threshold')
    finally:
        a.close()
        b.close()

def check_motion(dll):
    # The sharp path can be shared, but the motion field varies by event.
    # Compare against an ordinary painter forced by a no-op edge blur.
    info = header.replace('1920','640').replace('1080','360')
    lines = []
    for i in range(336):
        x,y = i*31%623,i*59%351
        tag = (r'\move(%d.125,%d,%d.75,%d,25,968)\an%d\bord%s\blur%s\shad%s'
               r'\1a&H38&\4a&H90&\1c&H%06X&\fscx180\fscy155'
               r'\t(60,825,\fscx70\fscy95)\t(0,930,\3c&H9966FF&)') % (
               x,y,x+i*41%231-112,y+i*61%127-65,i%9+1,[0,0.5,1][i%3],
               [0,0.85,1.5,2,5,1.5,1.5][i%7],[0,0.5,1,2.125][i%4],i*73127%16777216)
        if i%5 == 0:
            tag += r'\org(224.125,185.25)\t(50,910,\frz50)'
        if i%7 == 0:
            tag += r'\t(240,920,\shad2.5\frz20)'
        # Mix untagged and phased fallback events with ordinary shutters.
        if i%17:
            tag += r'\motionblur(%s)' % ['180','360','0','72','720','180,-30'][i%6]
        lines.append('Dialogue: 0,0:00:00.00,0:00:01.00,Default,,0,0,0,fx,{'
                     +tag+r'\p1}m 0 0 l 2 0 2 2 0 2 0 0')
    src = info+'\n'.join(lines)
    tracks = [dll.open(t.encode('utf-8-sig'),None,640,360)
              for t in (src.replace(r'{\move',r'{\be0\move'),src)]
    try:
        for ms in (0,1,24,25,59,60,211,240,400,600,824,825,967,968,999,601,15,400):
            x,y = [s.draw(ms/1000.) for s in tracks]
            assert np.ptp(x[:,:,0])>0 and np.array_equal(x,y),('motion',ms,np.sum(x!=y))
        print('ok dynamic shutters, independent velocities, mixed shadows and seeks')
    finally:
        for track in tracks:
            track.close()

def check_plain_shutter(dll):
    # No geometry transform. Decimal movement and shadows prevent this
    # from entering the simpler ParticleBatch grammar.
    info = header.replace('1920','640').replace('1080','360')
    lines = []
    for i in range(337):
        x,y = i*31%647-3,i*59%357-5
        dx,dy = (i*73)%153-76,(i*47)%89-44
        if i%4==0: dy = 0
        if i%4==1: dx = 0
        tags = (r'\motionblur(%d)\move(%d.125,%d.25,%d.625,%d.75,11,961)'
                r'\an%d\bord0.5\blur1.2\shad1.125\1c&H%06X&\1a&H45&\4a&H75&\fad(65,125)') % (
                    [90,180,270,360,720][i%5],x,y,x+dx,y+dy,i%9+1,i*83283%16777216)
        if i%6==2:
            tags += r'\t(90,615,\1a&HF8&\3c&H8D3535&)'
        if i%11==2:
            tags += r'\frz45\org(224.125,185.25)'
        lines.append('Dialogue: 0,0:00:00.00,0:00:01.00,Default,,0,0,0,fx,{'
                     +tags+r'\p1}m 0 0 l 3 0 3 2 0 2 0 0')
    src = info+'\n'.join(lines)
    tracks = [dll.open(t.encode('utf-8-sig'),None,853,479)
              for t in (src.replace(r'{\motionblur',r'{\be0\motionblur'),src)]
    try:
        for ms in (0,1,10,11,12,65,105,609,815,950,961,981,999,380,65):
            x,y = [s.draw(ms/1000.) for s in tracks]
            assert np.array_equal(x,y),('plain shutter',ms,np.sum(x!=y))
            if ms==105: assert np.ptp(x[:,:,0])
        print('ok unscaled shutter drawings and colour-only transforms')
    finally:
        for track in tracks:
            track.close()


if __name__=='__main__':
    dll=Dll()
    for args in [(2,'yes',960,540),(5,'no',641,381),(7,'yes',640,360),(9,'yes',417,245)]:
        check(dll,*args)
    check_rotation(dll)
    check_rounding(dll)
    check_masks(dll)
    check_motion(dll)
    check_plain_shutter(dll)
