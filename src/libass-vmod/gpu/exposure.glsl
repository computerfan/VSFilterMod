// Adapted from qwe7989199/VSFilterMod, PR #11 (608d2d9), GPL-2.0-or-later.
// One workgroup per stamp. The larger variant covers up to two AVX2
// groups per row, useful when a script is rendered at twice its resolution.
#if LARGE == 2
#define LANES 128
const int SIDE=32, INPUT=16, STEPS=8, GUARD=3;
#elif LARGE
#define LANES 128
const int SIDE=24, INPUT=12, STEPS=8, GUARD=3;
#else
#define LANES 64
#if ROTATED
// A turning eight-pixel row can need two more rows of height. It
// still has at most one AVX2 group across (enforced by Planner).
const int SIDE=16, INPUT=10, STEPS=4, GUARD=1;
#else
const int SIDE=16, INPUT=8, STEPS=4, GUARD=1;
#endif
#endif
const int MAX_SPAN=INPUT+2*GUARD;
// Both coverage planes share storage. A translating stamp stores
// rounded, weighted pairs. Other variants read the raw mask in x.
const int STRIDE=INPUT+1;
shared uvec2 source[STRIDE*STRIDE];
#if defined(VMOD_REUSE_MASK) && ROTATED && LARGE == 2 && LANES >= 128
#define HOLD_MASK 1
#else
#define HOLD_MASK 0
shared uint exposed[MAX_SPAN*MAX_SPAN];
#endif
#if ROTATED && LARGE == 2
// The affine table dies at the barrier before horizontal blur. Reuse
// those 1280 words for at most 32*22 horizontal filter accumulators.
shared uint horizontal[5*INPUT*2*STEPS], sourceRows[MAX_SPAN*STEPS];
#else
shared uint horizontal[SIDE*MAX_SPAN];
#endif
#if ROTATED && LARGE == 2
struct Row { float x, y, second, secondY; int first; };
#else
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
#endif
#if ROTATED
#if LARGE != 2
shared Row rows[INPUT*2*STEPS];
#endif
#else
shared Row rows[INPUT*STEPS];
shared int startX[2*INPUT];
#endif
shared float taps[STEPS*4];
shared int shiftX[STEPS], shiftY[STEPS];
shared uint filterTap[6];

uint planeAt(int x, int y, int plane)
{
    return (source[STRIDE*y+x].x>>(8*plane))&255;
}

// Same lane grouping as MotionRow_AVX2, including the empty lanes after
// the last source pixel. Whether a row crosses an integer displacement
// determines whether its two contributions are added before accumulation.
void prepareRow(Job job, int j, int steps, int y, int plane, int w, bool owner)
{
#if ROTATED
    int first=0;
    while(first<w && source[STRIDE*y+first][plane]==0u) ++first;
#if LARGE == 2
    // The first lane of each time slice owns the two slopes even if
    // its plane has no ink at y=0. Stroke-only slices use plane 1.
    if(first==w && !owner) return;
#else
    if(first==w) return;
#endif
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
#if LARGE == 2
    // Translation and rotating exposure are mutually exclusive within
    // a job. Reuse their step table, preserving the binary32 rounding.
    if(owner) {
        shiftX[j]=floatBitsToInt(float(dx));
        shiftY[j]=floatBitsToInt(float(dy));
    }
    if(first==w) return;
#endif
    precise double bx = t*(mx+sx*x+tx*py);
    precise double by = t*(my+ty*x+sy*py);
    precise double baseY = by+dy*double(start+first);
#if LARGE != 2
    rows[index].dy=float(dy);
#endif
#if LARGE
    precise double secondY = by+dy*double(start+first+8);
#if LARGE != 2
    rows[index].secondY=float(secondY);
#endif
#endif
#else
    int index=INPUT*j+y;
    precise double bx = t*(mx+sx*x);
    precise double baseY = t*(my+sy*py);
#endif
    precise double base = bx+dx*double(start+first);
#if !ROTATED || LARGE != 2
    rows[index].x=float(base);
    rows[index].dx=float(dx);
    rows[index].y=float(baseY);
    rows[index].first=first;
#endif
#if LARGE
    precise double second = bx+dx*double(start+first+8);
#if !ROTATED || LARGE != 2
    rows[index].second=float(second);
#endif
#endif
#if ROTATED
#if LARGE
    // The reference merges adjacent eight-pixel groups only when both
    // components have matching integer shifts on all eight lanes.
    precise float endX=float(base)+7.0f*float(dx);
    precise float endY=float(baseY)+7.0f*float(dy);
    int ix=int(floor(float(base))), iy=int(floor(float(baseY)));
    bool one=int(floor(endX))==ix && int(floor(endY))==iy;
    if(first+8<w) {
        precise float end2X=float(second)+7.0f*float(dx);
        precise float end2Y=float(secondY)+7.0f*float(dy);
        one=one && int(floor(float(second)))==ix && int(floor(end2X))==ix &&
            int(floor(float(secondY)))==iy && int(floor(end2Y))==iy;
    }
    int tag=first;
    if(one && uint(ix+8)<16u && uint(iy+8)<16u)
        tag|=32|((ix&15)<<6)|((iy&15)<<10);
#if LARGE == 2
    int p=5*index;
    horizontal[p]=floatBitsToUint(float(base));
    horizontal[p+1]=floatBitsToUint(float(baseY));
    horizontal[p+2]=floatBitsToUint(float(second));
    horizontal[p+3]=floatBitsToUint(float(secondY));
    horizontal[p+4]=uint(tag);
#else
    rows[index].first=tag;
#endif
#endif
    // The horizontal blur scratch is idle during exposure. For each
    // step and output row, record just the contributing source rows.
    // Monotone rounded displacements reach their extrema at endpoints.
    precise float y0=float(baseY);
    precise float y1=y0+float(min(7,w-1-first))*float(dy);
    precise float low=min(y0,y1), high=max(y0,y1);
#if LARGE
    if(first+8<w) {
        precise float y2=float(secondY);
        precise float y3=y2+float(w-9-first)*float(dy);
        low=min(low,min(y2,y3)); high=max(high,max(y2,y3));
    }
#endif
    int reach=int((job.paint.y>>20)&15u);
#if LARGE == 2
    // Each plane has at most 16 rows. Their masks share one uint.
    int offset=MAX_SPAN*j+y+GUARD;
#else
    int offset=MAX_SPAN*(2*j+plane)+y+GUARD;
#endif
    for(int dy0=max(-reach,int(floor(low))); dy0<=min(reach,int(floor(high))+1); ++dy0)
#if LARGE == 2
        atomicOr(sourceRows[offset+dy0],1u<<(plane*16+y));
#else
        atomicOr(horizontal[offset+dy0],1u<<y);
#endif
#else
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
uint affine(Job job, int steps, int plane, int x, int y, int w, int h, int reach)
{
    precise float sum=0;
    for(int j=0; j<steps; ++j) {
#if LARGE == 2
        precise float stepX=intBitsToFloat(shiftX[j]);
        precise float stepY=intBitsToFloat(shiftY[j]);
        uint mask=bitfieldExtract(sourceRows[MAX_SPAN*j+y+GUARD],plane*16,16);
#else
        uint mask=horizontal[MAX_SPAN*(2*j+plane)+y+GUARD];
#endif
        while(mask!=0u) {
            int sy=findLSB(mask);
            mask&=mask-1;
#if LARGE == 2
            int p=5*(INPUT*(2*j+plane)+sy);
            Row a=Row(uintBitsToFloat(horizontal[p]),uintBitsToFloat(horizontal[p+1]),
                uintBitsToFloat(horizontal[p+2]),uintBitsToFloat(horizontal[p+3]),int(horizontal[p+4]));
#else
            Row a=rows[INPUT*(2*j+plane)+sy];
            precise float stepX=a.dx, stepY=a.dy;
#endif
            precise float part=0;
#if LARGE
            // Across an integer-uniform row, the only possible taps
            // are at x-shift-1 and x-shift. Compute each against its
            // own original rounded vector base before combining them.
            if((a.first & 32)!=0) {
                int first=a.first&31;
                int ix=bitfieldExtract(a.first,6,4);
                int iy=bitfieldExtract(a.first,10,4);
                int row=y-sy-iy;
                if(uint(row)<2u) {
                    {
                        int sx=x-ix-1, col=sx-first;
                        precise float bx=col<8 ? a.x : a.second;
                        precise float by=col<8 ? a.y : a.secondY;
                        precise float fx=bx+float(col&7)*stepX-float(ix);
                        precise float fy=by+float(col&7)*stepY-float(iy);
                        int at=uint(col)<uint(w-first) ? sx : INPUT;
                        precise float v=uintBitsToFloat(source[STRIDE*sy+at][plane]);
                        part+=v*fx*(row==0 ? 1.0f-fy : fy);
                    }
                    {
                        int sx=x-ix, col=sx-first;
                        precise float bx=col<8 ? a.x : a.second;
                        precise float by=col<8 ? a.y : a.secondY;
                        precise float fx=bx+float(col&7)*stepX-float(ix);
                        precise float fy=by+float(col&7)*stepY-float(iy);
                        int at=uint(col)<uint(w-first) ? sx : INPUT;
                        precise float v=uintBitsToFloat(source[STRIDE*sy+at][plane]);
                        part+=v*(1.0f-fx)*(row==0 ? 1.0f-fy : fy);
                    }
                }
                sum+=part;
                continue;
            }
#endif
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
                precise float lastX=bx+7.0f*stepX, lastY=by+7.0f*stepY;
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
                            precise float fx=bx+float(l-first)*stepX-float(cx);
                            precise float fy=by+float(l-first)*stepY-float(cy);
                            precise float v=uintBitsToFloat(source[STRIDE*sy+l][plane]);
                            part+=v*fx*(row==0 ? 1.0f-fy : fy);
                        }
                        if(l+1>=first && l+1<hi) {
                            precise float fx=bx+float(l+1-first)*stepX-float(cx);
                            precise float fy=by+float(l+1-first)*stepY-float(cy);
                            precise float v=uintBitsToFloat(source[STRIDE*sy+l+1][plane]);
                            part+=v*(1.0f-fx)*(row==0 ? 1.0f-fy : fy);
                        }
                    }
                } else for(int sx=max(max(first,x-reach),x-max(cx,int(floor(lastX)))-1);
                    sx<=min(min(min(first+7,w-1),x+reach),x-min(cx,int(floor(lastX)))); ++sx) {
                    precise float u=bx+float(sx-first)*stepX, v=by+float(sx-first)*stepY;
                    int dx=x-sx-int(floor(u)), dy=y-sy-int(floor(v));
                    if(uint(dx)>=2u || uint(dy)>=2u) continue;
                    precise float fx=u-floor(u), fy=v-floor(v);
                    precise float value=uintBitsToFloat(source[STRIDE*sy+sx][plane]);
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
uint affine(Job job, int steps, int plane, int x, int y, int w, int h, int reach)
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

// AxisExposure uses the same two fractional edge weights everywhere.
// Prefixes for body and outline fit side by side (at most 16*255 each).
shared int edgeIndex[2];
shared dvec2 edgeWeights[2];

int axisAt(int pos, int other, bool vert)
{
    return vert ? STRIDE*pos+other : STRIDE*other+pos;
}

void prepareAxis(Job job, int lane, int w, int h)
{
    bool vert=job.center!=0;
    if(lane<2) {
        precise double extent=abs(double(vert ? job.after.z : job.after.x)*double(job.shutter));
        precise double offset=lane==0 ? extent : -extent;
        int k=int(floor(offset));
        precise double f=offset-double(k);
        precise double b=double(0.5f)*f*f, a=double(0.5f)+f-b;
        edgeIndex[lane]=k;
        edgeWeights[lane]=dvec2(a,b);
    }
    if(lane >= (vert ? w : h)) return;
    uint prefix=0;
    for(int j=0; j<(vert ? h : w); ++j) {
        int i=axisAt(j,lane,vert);
        uint v=source[i].x;
        prefix+=(v&255u)|((v&65280u)<<8);
        source[i].y=prefix;
    }
}

dvec2 edgePair(int pos, int n, int other, bool vert, int e)
{
    int i=pos+edgeIndex[e];
    uint prefix=i>0 ? source[axisAt(min(n,i)-1,other,vert)].y : 0u;
    uint left=uint(i)<uint(n) ? source[axisAt(i,other,vert)].x : 0u;
    uint right=uint(i+1)<uint(n) ? source[axisAt(i+1,other,vert)].x : 0u;
    dvec2 weights=edgeWeights[e];
    precise dvec2 v=dvec2(prefix&65535u,prefix>>16)+
        weights.x*dvec2(left&255u,left>>8)+weights.y*dvec2(right&255u,right>>8);
    return v;
}

uint axisPair(Job job, int x, int y, int w, int h, bool wide)
{
    bool vert=job.center!=0;
    int pos=vert ? y : x, n=vert ? h : w, other=vert ? x : y;
    if(uint(other)>=uint(vert ? w : h)) return 0;
    precise dvec2 v=(edgePair(pos,n,other,vert,0)-edgePair(pos,n,other,vert,1))*axisScale(job);
    uvec2 q=uvec2(v+double(0.5f));
    return q.x|(wide ? q.y<<8 : 0u);
}

// A straight small diagonal uses ParticleExposure's source-first order.
void prepareTap(Job job, int j, int steps)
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
// Sort the four contributions of each shutter sample once per stamp.
// The CPU walks source y, then source x, then sample number. Ordering
// by (source - destination) gives that same order for all output pixels.
shared ivec2 delta[4*STEPS];
shared float factor[4*STEPS];
void orderTap(int i, int steps, int reach)
{
    int j=i/4;
    int x=shiftX[j]+(i&1), y=shiftY[j]+((i>>1)&1);
    int rank=0;
    for(int k=0; k<steps; ++k) {
        int dx=shiftX[k]-x, dy=shiftY[k]-y;
        // Greater shifts mean earlier source pixels. Each sample is a
        // two-by-two square, and equal shifts retain the sample order.
        int left=dx>0 ? 2 : dx==0 ? 1 : 0;
        if((dx==0 || dx==-1) && k<j) ++left;
        rank += dy>0 ? 4 : dy==0 ? 2+left : dy==-1 ? left : 0;
    }
    delta[rank]=ivec2(x,y);
    factor[rank]=abs(x)<=reach && abs(y)<=reach ? taps[i] : 0.0f;
}
uint translatePair(int steps, int x, int y, bool wide)
{
    precise vec2 sum=vec2(0);
    for(int k=0; k<4*steps; ++k) {
        // Out-of-range coordinates map to the extra zero row or column.
        uvec2 p=min(uvec2(ivec2(x,y)-delta[k]),uvec2(INPUT));
        precise vec2 v=uintBitsToFloat(source[STRIDE*p.y+p.x])*factor[k];
        sum+=v;
    }
    uvec2 q=uvec2(sum+0.5f);
    return q.x|(wide ? q.y<<8 : 0u);
}

uint coverage(Job job, int steps, int plane, int x, int y, int w, int h, int reach)
{
    if(steps==0) return uint(x)<uint(w) && uint(y)<uint(h) ? planeAt(x,y,plane) : 0u;
    return affine(job,steps,plane,x,y,w,h,reach);
}

// Two columns share one mask word. Walk the source rows and fetch
// the taps once. Keep both integer accumulators independent.
uint vertical(int x, int y, int w, int h, int r, float scale, bool wide)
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

#if HOLD_MASK
#define EXPOSURE_OUT(i) pending[(i)/LANES]
#define EXPOSURE_AT(i) horizontal[SIDE*MAX_SPAN+(i)]
#else
#define EXPOSURE_OUT(i) exposed[i]
#define EXPOSURE_AT(i) exposed[i]
#endif

uint maskWord(uint base, int i, int x, int y)
{
#ifdef VSFM_ROW_MASKS
    if(cfg.stride!=0u) return (base+uint(y))*uint(SIDE/2)+uint(x/2);
#endif
    return base+uint(i);
}
void exposeJob(Job job, int lane, uint id)
{
    uint shape = job.paint.y, flags=shape>>24;
    if((flags&MOTION)==0 || (job.src>>31)!=0) return;
    bool wide = (flags&WIDE)!=0, linear=(flags&FLAT)!=0;
    int w=int(shape&255), h=int((shape>>8)&255), r=int((shape>>16)&15), steps=int(flags>>4);
#if ROTATED && LARGE
    // An opaque-shaped shadow with no fill can use just the outside
    // plane. The body only matters when it is subtracted from the rim,
    // it paints ink, or another stamp reuses this job's pair of masks.
    bool onlyStroke=false;
#ifdef VSFM_ROW_MASKS
    bool raw=cfg.stride==0u;
#else
    const bool raw=true;
#endif
    if(raw && wide && (flags&FULL)!=0u && (job.paint.z>>24)==0u && !linear && steps>1)
        onlyStroke=id+1u>=cfg.count || (words[16u*(id+1u)+4u]>>31)==0u;
#else
    const bool onlyStroke=false;
#endif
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
        uint b = sx<w && sy<h ? ((atlas[src+8+(index>>1)]>>((index&1u)*16u))&65535u) : 0u;
#if ROTATED
        if(steps>1) {
#else
        if(linear && steps>1) {
#endif
            precise vec2 v=vec2(b&255u,b>>8)*sampleWeight(steps);
            source[STRIDE*sy+sx]=floatBitsToUint(v);
        } else source[STRIDE*sy+sx]=uvec2(b,0);
    }
    if(linear && steps>1 && lane<STRIDE) {
        source[STRIDE*INPUT+lane]=uvec2(0);
        if(lane<INPUT) source[STRIDE*lane+INPUT]=uvec2(0);
    }
#if ROTATED
    if(!linear && steps>1) {
#if LARGE == 2
        for(int i=lane; i<steps*MAX_SPAN; i+=LANES) sourceRows[i]=0;
#else
        for(int i=lane; i<2*steps*MAX_SPAN; i+=LANES) horizontal[i]=0;
#endif
#if LARGE
        if(lane<INPUT) source[STRIDE*lane+INPUT]=uvec2(0);
#endif
    }
#endif
    barrier();
    if(steps==1) prepareAxis(job,lane,w,h);
    else if(linear) {
        if(steps>1 && lane<steps) prepareTap(job,lane,steps);
    } else {
#if ROTATED
        int planes=wide && !onlyStroke ? 2 : 1;
        for(int i=lane; i<planes*INPUT*steps; i+=LANES)
            if(i%INPUT<h) prepareRow(job,i/(planes*INPUT),steps,i%INPUT,onlyStroke ? 1 : (i/INPUT)%planes,w,i%(planes*INPUT)==0);
#else
        if(lane<2*INPUT) {
            int first=0;
            while(first<w && planeAt(first,lane%INPUT,lane/INPUT)==0) ++first;
            startX[lane]=first;
        }
        for(int i=lane; i<INPUT*steps; i+=LANES)
            if(i%INPUT<max(w,h)) prepareRow(job,i/INPUT,steps,i%INPUT,0,w,false);
#endif
    }
    barrier();
    if(linear && steps>1) {
        if(lane<4*steps) orderTap(lane,steps,reach);
        barrier();
    }
    int ew=w+2*reach, eh=h+2*reach;
#if HOLD_MASK
    // A lane computes at most four entries since 22*22 < 4*128.
    uvec4 pending=uvec4(0);
#endif
    for(int i=lane; i<ew*eh; i+=LANES) {
        int x=i%ew-reach, y=i/ew-reach;
        if(steps==1) EXPOSURE_OUT(i)=axisPair(job,x,y,w,h,wide);
        else if(linear && steps>1) EXPOSURE_OUT(i)=translatePair(steps,x,y,wide);
        else {
            uint k=0u;
            if(!onlyStroke) k=coverage(job,steps,0,x,y,w,h,reach);
            if(wide) k |= coverage(job,steps,1,x,y,w,h,reach)<<8;
            EXPOSURE_OUT(i)=k;
        }
    }
#if HOLD_MASK
    // All reads of the row records have completed. Horizontal blur
    // uses at most 704 words and the exposure consumes at most 484,
    // fitting together inside the 1280-word table.
    barrier();
    for(int i=lane; i<ew*eh; i+=LANES)
        horizontal[SIDE*MAX_SPAN+i]=pending[i/LANES];
#endif
    barrier();
    // Identity filter. Exposure has already rounded the two coverages
    // to bytes and the horizontal/vertical scales cancel exactly.
    if(r==0) {
        int pairs=(ew+1)>>1;
        for(int i=lane; i<pairs*eh; i+=LANES) {
            int y=i/pairs, x=2*(i-y*pairs);
            uint a=EXPOSURE_AT(y*ew+x);
            uint b=x+1<ew ? EXPOSURE_AT(y*ew+x+1) : 0;
            masks[maskWord(job.maskRow,i,x,y)]=a|(b<<16);
        }
        return;
    }
    int width=ew+2*r;
    for(int i=lane; i<SIDE*eh; i+=LANES) {
        int x=i%SIDE, y=i/SIDE;
        if(x>=width) { horizontal[i]=0; continue; }
        uint sum=0, body=0;
        for(int k=max(0,x-2*r); k<=min(ew-1,x); ++k) {
            uint b=EXPOSURE_AT(y*ew+k);
            if(k==x-r) body=b&255;
            sum += (wide ? b>>8 : b)*filterTap[abs(x-r-k)];
        }
        precise float v = float(sum)*uintBitsToFloat(atlas[src+6]);
        horizontal[i] = (body<<16)|uint(roundEven(v));
    }
    barrier();
    int pairs=(width+1)>>1;
    for(int i=lane; i<pairs*(eh+2*r); i+=LANES) {
        int y=i/pairs, x=2*(i-y*pairs);
        masks[maskWord(job.maskRow,i,x,y)]=vertical(x,y,width,eh,r,uintBitsToFloat(atlas[src+7]),wide);
    }
}
