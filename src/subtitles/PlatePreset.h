#pragma once

// Rounded backgrounds follow the visible glyph boxes, not a font's nominal
// advance. Union the shapes first so adjacent rows and the pointer cannot
// darken each other at partial opacity.
namespace vsfm {
namespace made {
class PlatePreset final : public Preset
{
    enum { PadX=0, PadY=4, Radius=8, Fill=12, Width=16, Stroke=20, Dx=24, Dy=28, Lines=32,
           TipX=36, TipY=40, Base=44 };
    struct Rect
    {
        float x, y, w, h, radius;
        float Distance(float px, float py) const
        {
            const float a = fabsf(px-x)-w+radius, b = fabsf(py-y)-h+radius;
            if(radius == 0 || a <= 0 || b <= 0) return max(a,b)-radius;
            return sqrtf(a*a+b*b)-radius;
        }
    };
    struct Pointer
    {
        float x[3], y[3], il[3], left, top, right, bottom;
        bool set = false;
        void Make(const Rect& q, float tx, float ty, float base)
        {
            if(base <= 0 || (fabsf(tx-q.x) <= q.w && fabsf(ty-q.y) <= q.h)) return;
            const bool side = fabsf(tx-q.x)*q.h > fabsf(ty-q.y)*q.w;
            const float across = side ? q.h : q.w, depth = side ? q.w : q.h;
            const float inset = min(depth, .55f*q.radius+1);
            const float d = max(0.f, q.radius-inset);
            const float span = across-q.radius + sqrtf(max(0.f, q.radius*q.radius-d*d));
            const float half = min(.5f*base, span);
            if(half < .25f) return;
            const float offset = side ? ty-q.y : tx-q.x;
            const float centre = max(half-span, min(span-half, .55f*offset));
            for(int i=0; i<2; i++)
            {
                const float along = centre + (i ? half : -half);
                x[i] = q.x + (side ? (tx < q.x ? -1 : 1)*(depth-inset) : along);
                y[i] = q.y + (side ? along : (ty < q.y ? -1 : 1)*(depth-inset));
            }
            x[2] = tx;
            y[2] = ty;
            left = right = tx;
            top = bottom = ty;
            for(int i=0; i<3; i++)
            {
                const int j = (i+1)%3;
                const float dx=x[j]-x[i], dy=y[j]-y[i];
                il[i] = 1.f/(dx*dx+dy*dy);
                left = min(left,x[i]); right = max(right,x[i]);
                top = min(top,y[i]); bottom = max(bottom,y[i]);
            }
            set = true;
        }
        float Distance(float px, float py) const
        {
            float d = 1e30f;
            bool pos = false, neg = false;
            for(int i=0; i<3; i++)
            {
                const int j = (i+1)%3;
                const float u = x[j]-x[i], v = y[j]-y[i];
                const float a = px-x[i], b = py-y[i], cross = a*v-b*u;
                pos = pos || cross > 0;
                neg = neg || cross < 0;
                const float f = Unit((a*u+b*v)*il[i]), rx = a-u*f, ry = b-v*f;
                d = min(d,rx*rx+ry*ry);
            }
            return pos && neg ? sqrtf(d) : -sqrtf(d);
        }
    };
    // The tip is a point of the script. On a turned line: where that point is in the plane
    static bool Tip(const float* v, const Scene& s, const Word::Plane* plane, double& x, double& y)
    {
        x = v[TipX]*s.sx;
        y = v[TipY]*s.sy;
        if(!plane) return true;
        // On a steep plane the point may lie beyond its horizon, where the plane never comes: then as far towards it, on
        // the frame, as the plane goes. (The third row is 0 at the horizon and grows evenly to the middle of the text)
        const double *const m = plane->to, *const b = plane->from;
        const double u = (plane->box[0]+plane->box[2])*.5, v0 = (plane->box[1]+plane->box[3])*.5, w = b[6]*u+b[7]*v0+b[8];
        if(!(w > 1e-9)) return false;
        const double cx = (b[0]*u+b[1]*v0+b[2])/w, cy = (b[3]*u+b[4]*v0+b[5])/w;
        const double here = m[6]*cx+m[7]*cy+m[8], there = m[6]*x+m[7]*y+m[8], least = .03*here;
        if(!(here > 0)) return false;
        if(there < least)
        {
            const double t = (here-least)/(here-there);
            x = cx+(x-cx)*t;
            y = cy+(y-cy)*t;
        }
        Look p;
        if(!p.At(m,x,y) || !(fabs(p.u) < 1e6 && fabs(p.v) < 1e6)) return false;
        x = p.u;
        y = p.v;
        return true;
    }
    // The same plate in the plane of a turned line: each pixel asks for its place there, and the distances to the edges
    // are brought back to the frame's pixels, so that an edge is as sharp as an upright one wherever it lies
    static void PaintTurned(const float* v, const double m[9], const std::vector<Rect>& rects, const Pointer& tail,
                            float border, int x, int y, int w, int h, Rows& out)
    {
        ParallelRows(h,w,[&](int start,int end)
        {
            float rgba[4][kRun];
            const float* row[4] = {rgba[0],rgba[1],rgba[2],rgba[3]};
            const Rect* active[128];
            for(int j=start; j<end; j++)
                for(int a=x; a<x+w; a+=kRun)
                {
                    const int len = min(kRun,x+w-a);
                    const Stretch part(m,a+.5,y+j+.5,len);
                    size_t count = 0;
                    for(const Rect& q : rects)
                        if(part.Meets(q.x-q.w,q.y-q.h,q.x+q.w,q.y+q.h,border)) active[count++] = &q;
                    const bool arrow = tail.set && part.Meets(tail.left,tail.top,tail.right,tail.bottom,border);
                    if(!count && !arrow) continue;
                    const auto distance = [&](double px, double py)
                    {
                        float d = 1e30f;
                        for(size_t k=0; k<count; k++) d = min(d,active[k]->Distance((float)px,(float)py));
                        return arrow ? min(d,tail.Distance((float)px,(float)py)) : d;
                    };
                    bool any = false;
                    for(int i=0; i<len; i++)
                    {
                        Look p;
                        rgba[3][i] = 0;
                        if(!p.At(m,a+i+.5,y+j+.5)) continue;
                        const double most = p.Most();
                        float d = distance(p.u,p.v), edge = d-border;
                        if(edge >= most) continue;
                        if(d > -most)
                        {
                            const double e = .125, gx = distance(p.u+e,p.v)-distance(p.u-e,p.v), gy = distance(p.u,p.v+e)-distance(p.u,p.v-e);
                            const double n = sqrt(gx*gx+gy*gy);
                            d /= (float)(n > .01 ? p.Along(gx/n,gy/n,d) : most);
                            edge /= (float)(n > .01 ? p.Along(gx/n,gy/n,edge) : most);
                        }
                        else d = edge = -1;
                        const float inner = Unit(.5f-d);
                        const float fill = inner*v[Fill+3], line = (Unit(.5f-edge)-inner)*v[Stroke+3], sum = fill+line;
                        for(int c=0; c<3; c++) rgba[c][i] = sum>0 ? (v[Fill+c]*fill+v[Stroke+c]*line)/sum : 0;
                        rgba[3][i] = sum;
                        any = any || sum > 0;
                    }
                    if(any) out.Run(a,y+j,len,row);
                }
        },8,16384);
    }
public:
    PlatePreset() : Preset("plate", Tag::Behind)
    {
        static const wchar_t* const modes[] = { L"block", L"lines" };
        Number("padX", 16, -512, 1024);
        Number("padY", 9, -512, 1024);
        Number("radius", 12, 0, 2048);
        Colour("fill", .075f, .09f, .19f, .88f);
        Number("width", 0, 0, 256);
        Colour("stroke", 1, 1, 1);
        Number("dx", 0, -8192, 8192);
        Number("dy", 0, -8192, 8192);
        Choice("layout", modes);
        Number("tipX", 0, -65536, 65536);
        Number("tipY", 0, -65536, 65536);
        Number("base", 0, 0, 2048);
    }
    bool BoxesOnly() const override { return true; }
    void Area(const Use& u, const Scene& s, const Word& word, int box[4]) const override
    {
        const float* v = u.value;
        const Word::Plane* const plane = word.plane;
        if(plane && !plane->seen)
        {
            box[0] = box[1] = box[2] = box[3] = 0;
            return;
        }
        const double x = (plane ? plane->box[0] : word.left) + v[Dx]*s.sx, y = (plane ? plane->box[1] : word.top) + v[Dy]*s.sy;
        const double across = plane ? plane->box[2]-plane->box[0] : word.across, down = plane ? plane->box[3]-plane->box[1] : word.down;
        const double px = v[PadX]*s.sx, py = v[PadY]*s.sy;
        const double r = v[Width]*min(s.sx,s.sy)+1;
        double l = x-px, t = y-py, right = x+across+px, bottom = y+down+py;
        double tx, ty;
        if(v[Base] > 0 && Tip(v,s,plane,tx,ty))
        {
            l = min(l,tx); t = min(t,ty);
            right = max(right,tx); bottom = max(bottom,ty);
        }
        if(plane) Seen(box,*plane,s,l-r,t-r,right+r,bottom+r);
        else Bounds(box,l-r,t-r,right+r,bottom+r);
    }

    bool Paint(const Use& u, const Scene& s, const Word& word, int x, int y, int w, int h, Rows& out) const override
    {
        if(!(s.sx > 0 && s.sy > 0) || (double)w*h > kMostGlyphs) return false;
        const float* v = u.value;
        const float scale = (float)min(s.sx,s.sy), border = v[Width]*scale;
        const Word::Plane* const plane = word.plane;
        if(plane && !plane->seen) return true;
        double tipX, tipY;
        const bool points = Tip(v,s,plane,tipX,tipY);
        const float tx = (float)tipX, ty = (float)tipY;
        const double whole[4] = {plane ? plane->box[0] : word.left, plane ? plane->box[1] : word.top,
                                 plane ? plane->box[2]-plane->box[0] : word.across, plane ? plane->box[3]-plane->box[1] : word.down};
        const bool byLine = v[Lines] && word.lines && word.nlines && word.nlines <= 128;
        std::vector<Rect> rects;
        const size_t n = byLine ? word.nlines : 1;
        rects.reserve(n);
        size_t nearest = 0;
        float distance = 1e30f;
        for(size_t i=0; i<n; i++)
        {
            const double* b = byLine ? word.lines[i].bounds : NULL;
            const double left = b ? b[0] : whole[0], top = b ? b[1] : whole[1];
            const double width = b ? b[2]-left : whole[2], height = b ? b[3]-top : whole[3];
            Rect r;
            r.x = (float)(left + width*.5 + v[Dx]*s.sx);
            r.y = (float)(top + height*.5 + v[Dy]*s.sy);
            r.w = (float)(width*.5 + v[PadX]*s.sx);
            r.h = (float)(height*.5 + v[PadY]*s.sy);
            if(r.w <= 0 || r.h <= 0) continue;
            r.radius = min(min(r.w,r.h),v[Radius]*scale);
            const float d = r.Distance(tx,ty);
            if(d < distance)
            {
                distance = d;
                nearest = rects.size();
            }
            rects.push_back(r);
        }
        if(rects.empty()) return true;
        Pointer tail;
        if(points) tail.Make(rects[nearest],tx,ty,v[Base]*scale);
        if(plane)
        {
            PaintTurned(v,plane->to,rects,tail,border,x,y,w,h,out);
            return true;
        }
        const float extent = border+1;
        // Precompute exactly what the edge formula gives for inner == 1.
        // Keep both float operations, even for a translucent solid colour.
        const float alpha = v[Fill+3];
        float solid[4][kRun];
        const float* flat[4] = {solid[0],solid[1],solid[2],solid[3]};
        for(int c=0; c<4; ++c)
        {
            const float value = c == 3 ? alpha : alpha > 0 ? v[Fill+c]*alpha/alpha : 0;
            std::fill(solid[c],solid[c]+kRun,value);
        }
        ParallelRows(h,w,[&](int start,int end)
        {
            float rgba[4][kRun];
            const float* row[4] = {rgba[0],rgba[1],rgba[2],rgba[3]};
            const Rect* active[128];
            for(int j=start; j<end; j++)
            {
                const float py = y+j+.5f;
                const bool arrow = tail.set && py >= tail.top-extent && py <= tail.bottom+extent;
                size_t count = 0;
                float l=1e30f, r=-1e30f;
                for(const Rect& q : rects)
                {
                    if(fabsf(py-q.y) > q.h+extent) continue;
                    active[count++] = &q;
                    l = min(l,q.x-q.w);
                    r = max(r,q.x+q.w);
                }
                if(arrow)
                {
                    l = min(l,tail.left);
                    r = max(r,tail.right);
                }
                if(!arrow && !count) continue;
                const int first = max(x,vsfm::ToInt(floor(l-extent)));
                const int last = min(x+w,vsfm::ToInt(ceil(r+extent)));
                for(int a=first; a<last; a+=kRun)
                {
                    const int len = min(kRun,last-a);
                    // A rounded rectangle's inner half-pixel inset is convex.
                    // Both ends inside the same inset imply a constant run,
                    // even when another line or the tail also overlaps it.
                    bool inside = false;
                    for(size_t k=0; k<count; ++k)
                        if(active[k]->Distance(a+.5f,py) <= -.5f &&
                           active[k]->Distance(a+len-.5f,py) <= -.5f)
                        {
                            inside = true;
                            break;
                        }
                    if(inside)
                    {
                        if(alpha > 0) out.Run(a,y+j,len,flat);
                        continue;
                    }
                    for(int i=0; i<len; i++)
                    {
                        const float px = a+i+.5f;
                        float d = extent;
                        for(size_t k=0; k<count && d>-.5f; k++)
                        {
                            const float t = active[k]->Distance(px,py);
                            d = min(d,t);
                        }
                        if(arrow && d>-.5f && px>=tail.left-extent && px<=tail.right+extent)
                        {
                            const float t = tail.Distance(px,py);
                            d = min(d,t);
                        }
                        const float inner = Unit(.5f-d);
                        const float fill = inner*v[Fill+3], line = (Unit(.5f+border-d)-inner)*v[Stroke+3];
                        const float sum = fill+line;
                        for(int c=0; c<3; c++) rgba[c][i] = sum>0 ? (v[Fill+c]*fill+v[Stroke+c]*line)/sum : 0;
                        rgba[3][i] = sum;
                    }
                    out.Run(a,y+j,len,row);
                }
            }
        },8,65536);
        return true;
    }
};
}
}
