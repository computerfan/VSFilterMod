"""soft.py: the blurs worked out in Python, on a picture of 640 x 360"""
import math, numpy as np
W,H=640,360
def kernel(s):
    """the filter's weights: whole numbers of a Gaussian, as far as one and a half times its width"""
    n=lambda x: math.exp(-(x*x)/(2*s*s))/(s*math.sqrt(2*3.1415926535)); w=max(3,int(s*3+.5)|1); k=np.zeros(w); k[w//2]=int(n(0)*255)
    for x in range(1,w//2+1): k[w//2-x]=k[w//2+x]=int(n(x)*255+.5)
    return k/k.sum()
def soft(x0,y0,x1,y1,sx,sy):
    """the box's coverage blurred, 0 to 255"""
    def line(a,b,n,s): v=np.zeros(n+800); v[400+a:400+b]=1; v=np.convolve(v,kernel(s),'same') if s else v; return v[400:400+n]
    return 255*np.outer(line(y0,y1,H,sy),line(x0,x1,W,sx))
def be(a,n):
    """each pass: the mean of nine, less 7.5/16 of a 64th of full coverage where the nine are not the same; for a fraction one weaker pass more,
    across and down, that takes nothing"""
    a=a*255.0
    for _ in range(int(n)):
        h=a[:,:-2]+2*a[:,1:-1]+a[:,2:]; s=(h[:-2]+2*h[1:-1]+h[2:])/16; m=a[1:-1,1:-1]; f=np.abs(s-m)<1e-9; b=a.copy(); b[1:-1,1:-1]=np.where(f,m,np.maximum(0,s-7.5/16*255/64)); a=b
    q=int(256*(n%1)/(1+3*(n%1)))/256
    for axis in (1,0): a=np.apply_along_axis(np.convolve,axis,a,[q,1-2*q,q],'same')
    return a
