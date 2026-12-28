// Shared Vulkan / CUDA stamp arithmetic. Keep the same AVX2 row
// grouping and rounding order. CUDA builds use --fmad=false. GLSL
// uses precise for every intermediate that feeds coverage.
// One workgroup per stamp. The larger variant covers up to two AVX2
// groups per row, useful when a script is rendered at twice its resolution.
#if LARGE == 2
#define LANES 128
VSFM_CONST int SIDE=32, INPUT=16, STEPS=8, GUARD=3;
#elif LARGE
#define LANES 128
VSFM_CONST int SIDE=24, INPUT=12, STEPS=8, GUARD=3;
#else
#define LANES 64
#if ROTATED
// A turning eight-pixel row can need two more rows of height. It
// still has at most one AVX2 group across (enforced by Planner).
VSFM_CONST int SIDE=16, INPUT=10, STEPS=4, GUARD=1;
#else
VSFM_CONST int SIDE=16, INPUT=8, STEPS=4, GUARD=1;
#endif
#endif
VSFM_CONST int MAX_SPAN=INPUT+2*GUARD;
VSFM_SHARED uint source[INPUT*INPUT], exposed[MAX_SPAN*MAX_SPAN], horizontal[SIDE*MAX_SPAN];
struct Row { float x, dx, y; int first;
#if LARGE
    float second;
#endif
#if ROTATED
    float dy;
#if LARGE
    float secondY;
#endif
#else
    int lo, hi;
#endif
};
#if ROTATED
VSFM_SHARED Row rows[INPUT*2*STEPS];
#else
VSFM_SHARED Row rows[INPUT*STEPS];
VSFM_SHARED int startX[2*INPUT];
#endif
VSFM_SHARED float taps[STEPS*4];
VSFM_SHARED int shiftX[STEPS], shiftY[STEPS];
VSFM_SHARED uint filterTap[6];

VSFM_FN uint planeAt(int x, int y, int plane)
{
    return (source[INPUT*y+x]>>(8*plane))&255;
}

// Same lane grouping as MotionRow_AVX2, including the empty lanes after
// the last source pixel. Whether a row crosses an integer displacement
// determines whether its two contributions are added before accumulation.
VSFM_FN void prepareRow(Job job, int j, int steps, int y, int plane, int w)
{
#if ROTATED
    int first=0;
    while(first<w && planeAt(first,y,plane)==0) ++first;
#else
    // With no cross terms the row displacement depends only on y, and
    // horizontal displacement only on the first active AVX2 lane. Build
    // both tables together, once for the fill and outline combined.
    int first=y;
#endif
    precise double tau = -double(job.shutter)+(double(2.0f)*job.shutter)*(double(j)+double(0.5f))*inverseSteps(steps);
    precise double t = abs(tau);
    double mx=tau<0 ? job.before.x : job.after.x;
    double my=tau<0 ? job.before.z : job.after.z;
    double sx=tau<0 ? -job.after.y : job.after.y;
    double sy=tau<0 ? -job.after.w : job.after.w;
    int start = int(job.src>>24);
    precise double dx = t*sx;
    precise double x = double(int(job.center<<16)>>16)*double(0.125f)-double(start);
    precise double py = double(int(job.center)>>16)*double(0.125f)+double(y);
#if ROTATED
    int index = INPUT*(2*j+plane)+y;
    double tx=tau<0 ? -job.before.y : job.before.y;
    double ty=tau<0 ? -job.before.w : job.before.w;
    precise double dy = t*ty;
    precise double bx = t*(mx+sx*x+tx*py);
    precise double by = t*(my+ty*x+sy*py);
    precise double baseY = by+dy*double(start+first);
    rows[index].dy=float(dy);
#if LARGE
    precise double secondY = by+dy*double(start+first+8);
    rows[index].secondY=float(secondY);
#endif
#else
    int index=INPUT*j+y;
    precise double bx = t*(mx+sx*x);
    precise double baseY = t*(my+sy*py);
#endif
    precise double base = bx+dx*double(start+first);
    rows[index].x=float(base);
    rows[index].dx=float(dx);
    rows[index].y=float(baseY);
    rows[index].first=first;
#if LARGE
    precise double second = bx+dx*double(start+first+8);
    rows[index].second=float(second);
#endif
#if !ROTATED
    precise float x0=float(base), x1=x0+7.0f*float(dx);
    precise float low=min(x0,x1), high=max(x0,x1);
#if LARGE
    if(first+8<w) {
        precise float x2=float(second), x3=x2+7.0f*float(dx);
        low=min(low,min(x2,x3)); high=max(high,max(x2,x3));
    }
#endif
    rows[index].lo=int(floor(low));
    rows[index].hi=int(floor(high));
#endif
}

#if ROTATED
// A rotating or skewed scale can move neighbouring samples to different
// destination rows. Keep both components of the AVX2 lane displacement.
VSFM_FN uint affine(Job job, int steps, int plane, int x, int y, int w, int h, int reach)
{
    precise float sum=0;
    for(int j=0; j<steps; ++j) {
        for(int sy=max(0,y-reach); sy<=min(y+reach,h-1); ++sy) {
            Row a=rows[INPUT*(2*j+plane)+sy];
            precise float part=0;
#if LARGE
            int priorX=0, priorY=0;
            for(int first=a.first; first<w; first+=8) {
                precise float bx=first==a.first ? a.x : a.second;
                precise float by=first==a.first ? a.y : a.secondY;
#else
            {
                int first=a.first;
                precise float bx=a.x, by=a.y;
#endif
                precise float lastX=bx+7.0f*a.dx, lastY=by+7.0f*a.dy;
                int cx=int(floor(bx)), cy=int(floor(by));
                bool together=cx==int(floor(lastX)) && cy==int(floor(lastY));
#if LARGE
                if(!together || cx!=priorX || cy!=priorY) {
                    sum+=part;
                    part=0;
                }
                priorX=cx;
                priorY=cy;
#endif
                // Equal integer displacements across a vector leave at
                // most the two adjacent horizontal taps on either row.
                // Keep CPU product order, including the varying y weight.
                if(together) {
                    int row=y-sy-cy;
                    if(uint(row)<2u) {
                        int l=x-cx-1, hi=min(w,first+8);
                        if(l>=first && l<hi) {
                            precise float fx=bx+float(l-first)*a.dx-float(cx);
                            precise float fy=by+float(l-first)*a.dy-float(cy);
                            precise float v=float(planeAt(l,sy,plane))*sampleWeight(steps);
                            part+=v*fx*(row==0 ? 1.0f-fy : fy);
                        }
                        if(l+1>=first && l+1<hi) {
                            precise float fx=bx+float(l+1-first)*a.dx-float(cx);
                            precise float fy=by+float(l+1-first)*a.dy-float(cy);
                            precise float v=float(planeAt(l+1,sy,plane))*sampleWeight(steps);
                            part+=v*(1.0f-fx)*(row==0 ? 1.0f-fy : fy);
                        }
                    }
                } else for(int sx=max(first,x-reach); sx<=min(min(first+7,w-1),x+reach); ++sx) {
                    precise float u=bx+float(sx-first)*a.dx, v=by+float(sx-first)*a.dy;
                    int dx=x-sx-int(floor(u)), dy=y-sy-int(floor(v));
                    if(uint(dx)>=2u || uint(dy)>=2u) continue;
                    precise float fx=u-floor(u), fy=v-floor(v);
                    precise float value=float(planeAt(sx,sy,plane))*sampleWeight(steps);
                    precise float q=value*(dx==0 ? 1.0f-fx : fx)*(dy==0 ? 1.0f-fy : fy);
                    sum+=q;
                }
            }
            sum+=part;
        }
    }
    return min(255u,uint(sum+0.5f));
}
#else
VSFM_FN uint affine(Job job, int steps, int plane, int x, int y, int w, int h, int reach)
{
    precise float sum = 0;
    for(int j=0; j<steps; ++j) {
        // Displacement is affine. Its extrema in each axis occur at
        // the endpoints. Include the second tap left of the interval.
        int offset=INPUT*j;
        int lo=int(floor(rows[offset].y)), hi=int(floor(rows[offset+h-1].y));
        for(int sy=max(0,y-max(lo,hi)-1); sy<=min(y-min(lo,hi),h-1); ++sy) {
            int first=startX[INPUT*plane+sy];
            float z=rows[offset+sy].y;
            int row=y-sy-int(floor(z));
            if(uint(row)>1u || first>=w) continue;
            Row a=rows[offset+first];
            precise float fy=z-floor(z);
            precise float vy = row==0 ? 1.0f-fy : fy;
            // An entire row with one integer shift needs at most two
            // source pixels. Preserve both rounded products before adding.
            if(a.hi==a.lo) {
                int l=x-a.lo-1, r=l+1;
                precise float pair=0;
                if(l>=first && l<w) {
                    int lane=l-first;
                    precise float base=a.x;
#if LARGE
                    if(lane>=8) { base=a.second; lane-=8; }
#endif
                    precise float fx=(base+float(lane)*a.dx)-float(a.lo);
                    precise float v=float(planeAt(l,sy,plane))*sampleWeight(steps);
                    pair=v*fx*vy;
                }
                if(r>=first && r<w) {
                    int lane=r-first;
                    precise float base=a.x;
#if LARGE
                    if(lane>=8) { base=a.second; lane-=8; }
#endif
                    precise float fx=(base+float(lane)*a.dx)-float(a.lo);
                    precise float v=float(planeAt(r,sy,plane))*sampleWeight(steps);
                    pair+=v*(1.0f-fx)*vy;
                }
                sum+=pair;
                continue;
            }
            precise float last = a.x+7.0f*a.dx;
            bool together = floor(a.x)==floor(last);
            precise float part = 0;
            for(int sx=max(a.first,x-a.hi-1); sx<=min(x-a.lo,w-1); ++sx) {
                int lane = sx-a.first;
                precise float base = a.x;
#if LARGE
                if(lane>=8) {
                    precise float end = a.second+7.0f*a.dx;
                    bool group = floor(a.second)==floor(end);
                    // Only neighbouring vector groups with matching integer
                    // shifts combine the pending right tap before accumulation.
                    if(lane==8 && !(together && group && floor(a.x)==floor(a.second))) {
                        sum += part;
                        part = 0;
                    }
                    together = group;
                    base = a.second;
                    lane -= 8;
                }
#endif
                precise float u = base+float(lane)*a.dx;
                int col = x-sx-int(floor(u));
                if(uint(col)>1u) continue;
                precise float fx = u-floor(u);
                precise float value = float(planeAt(sx,sy,plane))*sampleWeight(steps);
                precise float q = value*(col==0 ? 1.0f-fx : fx)*vy;
                if(together) part += q;
                else sum += q;
            }
            if(together) sum += part;
        }
    }
    return min(255u,uint(sum+0.5f));
}

#endif

// Analytic integration for a purely horizontal or vertical translation.
// The source array is at most 12 pixels long. Reconstruct the two integer
// prefix sums without ever fetching a sample outside the sharp rectangle.
VSFM_FN double edge(int pos, int n, int other, bool vert, int plane, double offset)
{
    int k=int(floor(offset)), i=pos+k;
    precise double f=offset-double(k);
    precise double b=double(0.5f)*f*f, a=double(0.5f)+f-b;
    uint prefix=0, left=0, right=0;
    for(int j=0; j<n && j<=i+1; ++j) {
        uint v=vert ? planeAt(other,j,plane) : planeAt(j,other,plane);
        if(j<i) prefix+=v;
        else if(j==i) left=v;
        else right=v;
    }
    precise double result=double(prefix)+a*double(left)+b*double(right);
    return result;
}

VSFM_FN uint axis(Job job, int plane, int x, int y, int w, int h)
{
    bool vert=job.center!=0;
    int pos=vert ? y : x, n=vert ? h : w, other=vert ? x : y;
    if(uint(other)>=uint(vert ? w : h)) return 0;
    precise double extent=abs(double(vert ? job.after.z : job.after.x)*double(job.shutter));
    precise double scale=axisScale(job);
    precise double v=(edge(pos,n,other,vert,plane,extent)-edge(pos,n,other,vert,plane,-extent))*scale;
    return uint(v+double(0.5f));
}

// A straight small diagonal uses ParticleExposure's source-first order.
VSFM_FN void prepareTap(Job job, int j, int steps)
{
    precise double t = (double(j)+double(0.5f))*inverseSteps(steps);
    precise double ax=double(job.before.x)*double(job.shutter);
    precise double ay=double(job.before.z)*double(job.shutter);
    precise double bx=double(job.after.x)*double(job.shutter);
    precise double by=double(job.after.z)*double(job.shutter);
    precise double px=ax+(bx-ax)*t, py=ay+(by-ay)*t;
    shiftX[j]=int(floor(px));
    shiftY[j]=int(floor(py));
    precise float fx=float(px-floor(px)), fy=float(py-floor(py));
    precise float a=(1.0f-fx)*(1.0f-fy), b=fx*(1.0f-fy), c=(1.0f-fx)*fy, d=fx*fy;
    taps[4*j]=a; taps[4*j+1]=b; taps[4*j+2]=c; taps[4*j+3]=d;
}
VSFM_FN uint translate(Job job, int steps, int plane, int x, int y, int w, int h, int reach)
{
    precise float sum = 0;
    for(int sy=max(0,y-reach); sy<=min(y+reach,h-1); ++sy)
        for(int sx=max(0,x-reach); sx<=min(x+reach,w-1); ++sx) {
            precise float v = float(planeAt(sx,sy,plane))*sampleWeight(steps);
            for(int j=0; j<steps; ++j) {
                int dx=x-sx-shiftX[j], dy=y-sy-shiftY[j];
                if(uint(dx)<2u && uint(dy)<2u) sum += v*taps[4*j+2*dy+dx];
            }
        }
    return uint(sum+0.5f);
}

VSFM_FN uint coverage(Job job, int steps, int plane, int x, int y, int w, int h, int reach, bool linear)
{
    if(steps==0) return uint(x)<uint(w) && uint(y)<uint(h) ? planeAt(x,y,plane) : 0u;
    if(steps==1) return axis(job,plane,x,y,w,h);
    if(linear) return translate(job,steps,plane,x,y,w,h,reach);
    return affine(job,steps,plane,x,y,w,h,reach);
}

// Two columns share one mask word. Walk the source rows and fetch
// the taps once. Keep both integer accumulators independent.
VSFM_FN uint vertical(int x, int y, int w, int h, int r, float scale, bool wide)
{
    if(x>=w) return 0u;
    uint lo=0, hi=0, a=0, b=0;
    for(int k=max(0,y-2*r); k<=min(h-1,y); ++k) {
        uint u=horizontal[SIDE*k+x], v=horizontal[SIDE*k+x+1];
        uint tap=filterTap[abs(y-r-k)];
        lo+=(u&65535u)*tap;
        hi+=(v&65535u)*tap;
        if(k==y-r) { a=u>>16; b=v>>16; }
    }
    precise float f=float(lo)*scale, g=float(hi)*scale;
    lo=min(255u,uint(roundEven(f)));
    hi=min(255u,uint(roundEven(g)));
    if(wide) { lo=a|(lo<<8); hi=b|(hi<<8); }
    return lo|(hi<<16);
}

VSFM_FN void exposeJob(Job job, int lane
#ifdef __CUDACC__
               ,const uint* atlas, uint* masks
#endif
               )
{
    uint shape = job.paint.y, flags=shape>>24;
    if((flags&MOTION)==0 || (job.src>>31)!=0) return;
    bool wide = (flags&WIDE)!=0, linear=(flags&FLAT)!=0;
    int w=int(shape&255), h=int((shape>>8)&255), r=int((shape>>16)&15), steps=int(flags>>4);
#if LARGE
    int reach=int((shape>>20)&15);
#else
    const int reach=1;
#endif
    uint src=job.src&0xffffffu;
    if(lane<6) filterTap[lane]=atlas[src+lane];
    for(int i=lane; i<INPUT*INPUT; i+=LANES) {
        int sx=i%INPUT, sy=i/INPUT;
        uint index=uint(sy*w+sx);
        source[i] = sx<w && sy<h ? ((atlas[src+8+(index>>1)]>>((index&1u)*16u))&65535u) : 0u;
    }
    barrier();
    if(linear) {
        if(steps>1 && lane<steps) prepareTap(job,lane,steps);
    } else {
#if ROTATED
        int planes=wide ? 2 : 1;
        for(int i=lane; i<planes*INPUT*steps; i+=LANES)
            if(i%INPUT<h) prepareRow(job,i/(planes*INPUT),steps,i%INPUT,(i/INPUT)%planes,w);
#else
        if(lane<2*INPUT) {
            int first=0;
            while(first<w && planeAt(first,lane%INPUT,lane/INPUT)==0) ++first;
            startX[lane]=first;
        }
        for(int i=lane; i<INPUT*steps; i+=LANES)
            if(i%INPUT<max(w,h)) prepareRow(job,i/INPUT,steps,i%INPUT,0,w);
#endif
    }
    barrier();
    int ew=w+2*reach, eh=h+2*reach;
    for(int i=lane; i<ew*eh; i+=LANES) {
        int x=i%ew-reach, y=i/ew-reach;
        uint k = coverage(job,steps,0,x,y,w,h,reach,linear);
        if(wide) k |= coverage(job,steps,1,x,y,w,h,reach,linear)<<8;
        exposed[i]=k;
    }
    barrier();
    // Identity filter. Exposure has already rounded the two coverages
    // to bytes and the horizontal/vertical scales cancel exactly.
    if(r==0) {
        for(int i=lane; i<(SIDE/2)*eh; i+=LANES) {
            int x=2*(i%(SIDE/2)), y=i/(SIDE/2);
            uint a=x<ew ? exposed[y*ew+x] : 0;
            uint b=x+1<ew ? exposed[y*ew+x+1] : 0;
            masks[job.maskRow*(SIDE/2)+i]=a|(b<<16);
        }
        return;
    }
    int width=ew+2*r;
    for(int i=lane; i<SIDE*eh; i+=LANES) {
        int x=i%SIDE, y=i/SIDE;
        if(x>=width) { horizontal[i]=0; continue; }
        uint sum=0, body=0;
        for(int k=max(0,x-2*r); k<=min(ew-1,x); ++k) {
            uint b=exposed[y*ew+k];
            if(k==x-r) body=b&255;
            sum += (wide ? b>>8 : b)*filterTap[abs(x-r-k)];
        }
        precise float v = float(sum)*uintBitsToFloat(atlas[src+6]);
        horizontal[i] = (body<<16)|uint(roundEven(v));
    }
    barrier();
    for(int i=lane; i<(SIDE/2)*(eh+2*r); i+=LANES) {
        int x=2*(i%(SIDE/2)), y=i/(SIDE/2);
        masks[job.maskRow*(SIDE/2)+i]=vertical(x,y,width,eh,r,uintBitsToFloat(atlas[src+7]),wide);
    }
}
