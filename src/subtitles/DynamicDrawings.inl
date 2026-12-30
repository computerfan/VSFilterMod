#include "DrawingHint.h"

// Animated line drawings. Work on the same sorted slots as ordinary text.
// Only paths that are identical AFTER the normal projection may share a
// scan conversion. Movement, fade, colour and compositing stay per event.
struct CRenderedTextSubtitle::DynamicDrawings
{
    enum { maxPoints = 32, maxSources = 8, maxShapes = 4096, maxStamps = 16384,
           maxBytes = 16 << 20, buckets = 8192, maxHints = 65536 };
    struct Stamp
    {
        BYTE* pixels = nullptr;
        int w, h, x, y;
        Rasterizer::MotionBox box;
        ParticleImage::Inset trim;

        // The blur buffer is wider than its nonzero integer coverage. Find
        // its occupied rectangle once, for every opacity and colour.
        int FindInk(const BYTE* src)
        {
            int left = w, right = 0, top = h, bottom = 0;
            const __m128i zero = _mm_setzero_si128();
            for(int row = 0; row < h; ++row)
            {
                const BYTE* p = src + 2*w*row;
                for(int col = 0; col < w; col += 8)
                {
                    // Rasterize reserves 32 extra bytes. Ignore all bytes
                    // after the end of this row, including the following row.
                    const __m128i v = _mm_loadu_si128((const __m128i*)(p+2*col));
                    const unsigned mask = (1u << (2*min(8,w-col))) - 1;
                    const unsigned ink = mask & ~_mm_movemask_epi8(_mm_cmpeq_epi8(v,zero));
                    if(!ink) continue;
                    unsigned long a,b;
                    _BitScanForward(&a,ink);
                    _BitScanReverse(&b,ink);
                    left = min(left,col+(int)a/2);
                    right = max(right,col+(int)b/2+1);
                    top = min(top,row); bottom = row+1;
                }
            }
            if(!right) left = top = 0;
            trim = {(BYTE)left,(BYTE)top,(BYTE)(w-right),(BYTE)(h-bottom)};
            return 2*(right-left)*(bottom-top);
        }

        void Save(const BYTE* src, int size)
        {
            memset(pixels+size,0,32);
            const int stride = 2*(w-trim.left-trim.right);
            for(int y = trim.top; y < h-trim.bottom; ++y)
                memcpy(pixels+(y-trim.top)*stride,src+2*(w*y+trim.left),stride);
        }
    };

    struct Path
    {
        POINT points[maxPoints];
        BYTE types[maxPoints];
        int n, bx, by;
        double blurX, blurY;
        bool outline, sharp;

        unsigned Hash() const
        {
            unsigned h = bx + 31*by;
            for(int i = 0; i < n; ++i)
                h = (h ^ (points[i].x*31337u + points[i].y)) * 16777619u;
            h ^= (unsigned)(blurX*65536) + (unsigned)(blurY*65536)*31;
            return (h ^ (h >> 16)) & (buckets-1);
        }

        bool Same(const Path& b) const
        {
            return n == b.n && bx == b.bx && by == b.by && outline == b.outline && sharp == b.sharp &&
                   blurX == b.blurX && blurY == b.blurY &&
                   !memcmp(types,b.types,n) && !memcmp(points,b.points,n*sizeof(POINT));
        }
    };

    struct Source
    {
        CString style;
        CStringW drawing;
        bool valid = false;
        int representative = -1;
        STSStyle base;
        double sx, sy, basX, basY, blurX, blurY;
        CPoint video;

        bool Init(CRenderedTextSubtitle& owner, int idx, LPCWSTR path)
        {
            style = owner.GetAt(idx).style;
            drawing = path;
            representative = idx;
            return Refresh(owner);
        }

        bool Refresh(CRenderedTextSubtitle& owner)
        {
            if(!owner.GetStyle(representative,base)) return false;
            owner.ApplyPAR(base);
            const auto& g = base.mod_grad;
            if(base.borderStyle || base.fBlur || base.mod_jitter.enabled ||
               base.mod_blendMode != BLEND_NORMAL || base.mod_distort.enabled ||
               base.mod_horizontalSpace || base.mod_verticalSpace || base.mod_z ||
               base.mod_rand.X || base.mod_rand.Y || base.mod_rand.Z ||
               base.fontAngleX || base.fontAngleY || base.fontAngleZ || base.fontShiftX || base.fontShiftY ||
               base.scrAlignment < 1 || base.scrAlignment > 9 ||
               g.dither || g.raysK || g.maskOn || g.made || g.wantsFace() ||
               g.mode[0] || g.mode[1] || g.mode[2] || g.mode[3]) return false;
            owner.DrawingScaleFor(base.relativeTo,sx,sy);
            if(!(sx > 0 && sx <= 16 && sy > 0 && sy <= 16)) return false;
            basX = owner.m_fScaledBAS ? sx : 1;
            basY = owner.m_fScaledBAS ? sy : 1;
            owner.BlurScale(blurX, blurY);
            video = base.relativeTo == 1 ? owner.m_vidrect.TopLeft() : CPoint(0,0);
            return true;
        }
    };

    struct Projection : Path
    {
        int group;
    };

    // The shape and its sharp coverage are shared. Velocity and origin
    // belong to the event, even for two otherwise identical drawings.
    struct Motion
    {
        float mo[2][6], half;

#if VSFM_LINE_MOTION
        static void Travel(const Effect& e, int shutter, int time, int delay, double frame,
                           double (&dx)[2], double (&dy)[2])
        {
            const double exposure = shutter/720.;
            int a = min(e.t[0],e.t[1]), z = max(e.t[0],e.t[1]);
            if(a <= 0 && z <= 0) a = 0, z = delay;
            if(z > a) LinearDisplacement(&e,a,z,time,frame,-exposure,exposure,dx,dy);
        }

        static float Limit(double v) { return (float)max(-4000.,min(4000.,v)); }
#endif

        bool Set(const Effect& e, const STSStyle& st, const VectorPlacement& v, const double* rate,
                 CPoint first, CPoint org, int time, int delay, double frame)
        {
#if VSFM_LINE_MOTION
            half = (float)(v.shutter/720.);
            double dx[2] = {}, dy[2] = {};
            Travel(e,v.shutter,time,delay,frame,dx,dy);
            memset(mo,0,sizeof(mo));
            const bool turning = rate[0] || rate[1] || rate[2];
            double speed = 0;
            for(int i = 0; i < 2; ++i)
            {
                double x = dx[i], y = dy[i];
                if(turning || (v.anchored && st.fontAngleZ))
                    ApplyMotionRates(st,rate,v.anchored,frame,i,x,y,mo[i]);
                mo[i][0] = Limit(x);
                mo[i][3] = Limit(y);
                speed = max(speed,max(fabs(mo[i][0]),fabs(mo[i][3])));
            }
            if(mo[1][1] || mo[1][2] || mo[1][4] || mo[1][5])
            {
                CenterMotion(mo,first,org);
                return true;
            }
            return speed*half >= .0625;
#else
            return false;
#endif
        }
    };

    struct Work
    {
        Projection* projected;
        int source, index, body, shadow, entry;
        bool ready, hasShadow;
    };

    // All fields read or changed by a literal override without a subtitle.
    // Always start from this frame's source values, even on backwards seeks.
    struct DrawingStyle
    {
        double fontScaleX, fontScaleY, outlineWidthX, outlineWidthY, shadowDepthX, shadowDepthY;
        double fGaussianBlurX, fGaussianBlurY, fontAngleZ;
        COLORREF colors[4];
        BYTE alpha[4];

        template<class To, class From>
        static void Copy(To& to, const From& from)
        {
            to.fontScaleX = from.fontScaleX; to.fontScaleY = from.fontScaleY;
            to.outlineWidthX = from.outlineWidthX; to.outlineWidthY = from.outlineWidthY;
            to.shadowDepthX = from.shadowDepthX; to.shadowDepthY = from.shadowDepthY;
            to.fGaussianBlurX = from.fGaussianBlurX; to.fGaussianBlurY = from.fGaussianBlurY;
            to.fontAngleZ = from.fontAngleZ;
            memcpy(to.alpha,from.alpha,sizeof(to.alpha));
            memcpy(to.colors,from.colors,sizeof(to.colors));
        }
    };

    struct DrawingProgram
    {
        int source, slot, start, delay;
        unsigned literal;
        DrawingStyle paint;
        double rate[3];
        bool uniform = true;
    };
    struct Placement : VectorPlacement
    {
        int program;
        COLORREF colors[4];
    };

    // One scratch polygon per path per worker block. It owns the parsed path
    // and a working copy, but no raster data or time-dependent layout.
    struct Projector : CPolygon
    {
        int width = 0, height = 0;
        bool valid = false;

        // Fast path within a worker: identical transform inputs on this
        // same source give identical points. Hashing only selects a slot.
        struct Pose
        {
            double scaleX, scaleY, angle;
            CPoint pivot;
            Projection* result = nullptr;
        } recent[128];

        explicit Projector(Source& s)
            : CPolygon(s.base,s.drawing,0,0,0,s.sx,s.sy,0)
        {
            if(m_pathPointsOrg.GetCount() < 2 || m_pathPointsOrg.GetCount() > maxPoints) return;
            CPoint lo = m_pathPointsOrg[0], hi = lo;
            for(size_t i = 0; i < m_pathPointsOrg.GetCount(); ++i)
            {
                CPoint p = m_pathPointsOrg[i];
                if(p.x < -65536 || p.y < -65536 || p.x > 65536 || p.y > 65536) return;
                lo.x = min(lo.x,p.x); lo.y = min(lo.y,p.y);
                hi.x = max(hi.x,p.x); hi.y = max(hi.y,p.y);
            }
            width = hi.x-lo.x;
            height = hi.y-lo.y;
            valid = true;
        }

        bool Project(const STSEntry& e, const Source& s, const VectorOverrides& v, int t, Projection*& next,
                     ParticleImage& shade, ParticleImage& body, Work& item, Motion& motion, double frame)
        {
            if(!valid) return false;
            const int time = t-e.start, delay = e.end-e.start;
            DrawingStyle::Copy(m_style,s.base);
            double rate[3] = {};
            v.Apply(m_style,time,delay,nullptr,v.shutter > 0 ? rate : nullptr);
            return Place(s,v,time,delay,rate,next,shade,body,item,motion,frame);
        }

        bool Project(const DrawingProgram& program, const Source& s, const Placement& v, int t, Projection*& next,
                     ParticleImage& shade, ParticleImage& body, Work& item, Motion& motion, double frame)
        {
            if(!valid) return false;
            DrawingStyle::Copy(m_style,program.paint);
            for(int i=0; i<4; ++i)
                if(program.literal & (1u<<i)) m_style.colors[i] = v.colors[i];
            return Place(s,v,t-program.start,program.delay,program.rate,next,shade,body,item,motion,frame);
        }

        bool Place(const Source& s, const VectorPlacement& v, int time, int delay, const double* rate,
                   Projection*& next, ParticleImage& shade, ParticleImage& body, Work& item, Motion& motion, double frame)
        {
            Projection& path = *next;
            STSStyle& st = m_style;
            const double bx = st.outlineWidthX * (8*s.basX), by = st.outlineWidthY * (8*s.basY);
            const double dx = st.shadowDepthX * (8*s.basX), dy = st.shadowDepthY * (8*s.basY);
            path.blurX = st.fGaussianBlurX*s.blurX;
            path.blurY = st.fGaussianBlurY*s.blurY;
            if(!(bx >= 0 && by >= 0 && bx <= 64 && by <= 64 &&
                 dx >= -512 && dy >= -512 && dx <= 512 && dy <= 512 &&
                 path.blurX >= 0 && path.blurX <= 12 && path.blurY >= 0 && path.blurY <= 12 &&
                 st.fontScaleX > 0 && st.fontScaleX <= 2000 && st.fontScaleY > 0 && st.fontScaleY <= 2000))
                return false;
            path.bx = (int)(bx+0.5); path.by = (int)(by+0.5);
            path.outline = path.bx > 0 || path.by > 0; // (as CWord::HasBorder)
            // ParseStr, Compact and MakeLines for a single \p1 word with
            // zero baseline. The border contributes to width, not height.
            const int w = ScaledSize(st.fontScaleX,width);
            const int h = ScaledSize(st.fontScaleY,height);
            // Avoid a second scan conversion for drawings that already
            // exceed the stamp size with just their Gaussian padding.
            if(w > 768 || h > 768 ||
               (st.fontAngleZ == 0 && max(w,h) + 48*max(path.blurX,path.blurY) > 128*8)) return false;
            const int cx = w + path.bx;
            Effect effect;
            v.SetMove(effect,s.sx,s.sy);
            const int a = v.align ? v.align : st.scrAlignment, align = a%3;
            if(!v.anchored && !v.geometry && (h&1) && a >= 4 && a <= 6)
            {
                // Only a fixed shape can retain its first pivot across
                // y=0, where CenterPoint truncates odd heights towards zero.
                const int y0 = effect.param[2]+s.video.y, y1 = effect.param[4]+s.video.y;
                if(min(y0,y1) <= 1 && max(y0,y1) >= -1) return false;
            }
            CPoint p = MovePoint(effect,time,delay);
            if(p.x < -1000000 || p.x > 1000000 || p.y < -1000000 || p.y > 1000000) return false;
            int fade = 0;
            if(v.fading)
            {
                Effect fadeEffect;
                v.SetFade(fadeEffect);
                fade = FadeAt(fadeEffect,time,0,v.fade[0],delay-v.fade[1],delay);
            }
            const int left = align == 1 ? p.x : align == 0 ? p.x-cx : p.x-(cx+1)/2;
            const int top = a <= 3 ? p.y-h : a <= 6 ? p.y-(h+1)/2 : p.y;
            CRect r(CPoint(left,top),CSize(cx,h));
            r.OffsetRect(s.video);
            CPoint org(align == 1 ? r.left : align == 0 ? r.right : r.CenterPoint().x,
                       a <= 3 ? r.bottom : a <= 6 ? r.CenterPoint().y : r.top);
            CPoint at(org.x-(align == 1 ? 0 : align == 0 ? w : w/2),r.top);
            if(v.anchored)
            {
                org = CPoint((int)(s.sx*v.origin[0]*8),(int)(s.sy*v.origin[1]*8));
                if(org.x < -1000000 || org.x > 1000000 || org.y < -1000000 || org.y > 1000000) return false;
            }
            // Even an invisible shadow is the first Paint. The body uses
            // that projection again, possibly with another subpixel phase.
            const bool shadow = dx != 0 || dy != 0;
            CPoint first = at;
            if(shadow) first.Offset((int)(dx+0.5),(int)(dy+0.5));
            path.sharp = v.shutter > 0 && motion.Set(effect,st,v,rate,first,org,time,delay,frame);
            const CPoint pivot((org.x-first.x)*8,(org.y-first.y)*8);
            // Fractional scales tend to share the same integer part. Mix
            // in their low bits, still comparing every input on a hit.
            unsigned sx, sy;
            memcpy(&sx,&st.fontScaleX,sizeof sx);
            memcpy(&sy,&st.fontScaleY,sizeof sy);
            const unsigned hash = (unsigned)(st.fontScaleX*13 + st.fontScaleY*7)
                                + (unsigned)(int)st.fontAngleZ*17 + pivot.x*31u + pivot.y
                                + (sx>>16) + (sy>>12);
            Pose& pose = recent[hash & (_countof(recent)-1)];
            const Projection* prev = pose.result;
            if(!prev || pose.scaleX != st.fontScaleX || pose.scaleY != st.fontScaleY ||
               pose.angle != st.fontAngleZ || pose.pivot != pivot ||
               prev->sharp != path.sharp || prev->bx != path.bx || prev->by != path.by || prev->outline != path.outline ||
               prev->blurX != path.blurX || prev->blurY != path.blurY)
            {
                if(!CreatePath()) return false;
                m_tp = first;
                Transform(pivot);
                path.n = (int)mPathPoints;
                memcpy(path.types,mpPathTypes,path.n);
                memcpy(path.points,mpPathPoints,path.n*sizeof(POINT));
                path.group = 0;
                pose = {st.fontScaleX,st.fontScaleY,st.fontAngleZ,pivot,next++};
            }
            item.projected = pose.result;

            shade = {};
            item.hasShadow = shadow && (path.outline || st.alpha[0] < 255);
            if(item.hasShadow)
            {
                shade.x = first.x; shade.y = first.y;
                DWORD color = revcolor(st.colors[3]) | ((DWORD)MulDiv(255-st.alpha[3],255-fade,255)<<24);
                if(path.outline) shade.outline = color;
                else shade.color = color;
                shade.fillOutline = st.alpha[0] < 255;
            }
            body.x = at.x; body.y = at.y;
            body.color = BodyColor(st.colors[0],st.alpha[0],fade);
            body.outline = path.outline ? BodyColor(st.colors[2],st.alpha[2],fade) : 0;
            body.fillOutline = !st.alpha[0] && !st.alpha[1] && !fade;
            return true;
        }
    };

#include "DrawingPose.inl"
    struct Group
    {
        Path path;
        int next;
        unsigned newest = 0;
        int phase[64] = {}; // 1-based stamp indices, zero if never requested
        unsigned __int64 pending = 0;
    };
    struct Mask : Rasterizer
    {
        MotionBox Bounds() const { return CaptureMotionBox(); }

        bool Expose(const Stamp& sharp, const Path& path, const Motion& motion, ParticleImage& img,
                    DynamicDrawings& owner)
        {
#if VSFM_LINE_MOTION
            RestoreMotionBox(sharp.box);
            mMotionOn = FlatMotion;
            memcpy(mMo,motion.mo,sizeof(mMo));
            mSh1 = motion.half; mSh0 = -mSh1;
            int pad[4];
            const bool moving = MotionReach(pad) > 0;
            mOverlayWidth = sharp.w+pad[0]+pad[2];
            mOverlayHeight = sharp.h+pad[1]+pad[3];
            if(mOverlayWidth > 128 || mOverlayHeight > 128) return false;
            mOffsetX = (sharp.x-pad[0])*8-(img.x&7);
            mOffsetY = (sharp.y-pad[1])*8-(img.y&7);

            // Recreate the padded pre-shutter bitmap, including its original
            // offset. MotionPlan chooses the sample count from all corners.
            const int bytes = mOverlayWidth*mOverlayHeight*2;
            if(scratch.size() < bytes+32) scratch.resize(bytes+32);
            memset(scratch.data(),0,bytes+32);
            const auto& c = sharp.trim;
            const int stride = 2*(sharp.w-c.left-c.right);
            for(int y = c.top; y < sharp.h-c.bottom; ++y)
                memcpy(scratch.data()+2*((pad[1]+y)*mOverlayWidth+pad[0]+c.left),
                       sharp.pixels+(y-c.top)*stride,stride);
            mpOverlayBuffer = scratch.data();
            struct Detach { BYTE*& p; ~Detach() { p = nullptr; } } detach{mpOverlayBuffer};
            if(moving)
            {
                const RECT ink = {pad[0]+c.left,pad[1]+c.top,pad[0]+sharp.w-c.right,pad[1]+sharp.h-c.bottom};
                if(!FlatExposure(mpOverlayBuffer,mpFine,sharp.box.wide)) MotionStamp(sharp.box.wide,ink);
            }
            if(!BlurAfterMotion(sharp.box.wide,path.blurX,path.blurY)) return false;
            Stamp result;
            result.w = mOverlayWidth;
            result.h = mOverlayHeight;
            const int size = result.FindInk(mpOverlayBuffer);
            // Reserve small slices per worker block. Keep all image pointers
            // stable until the frame has finished compositing.
            if(left < size+32)
            {
                left = max(8192,size+32);
                cursor = owner.framePixels.Allocate(left);
                if(!cursor) { left = 0; return false; }
            }
            result.pixels = cursor;
            cursor += size+32;
            left -= size+32;
            result.Save(mpOverlayBuffer,size);
            img.x = (img.x >> 3)+sharp.x-pad[0];
            img.y = (img.y >> 3)+sharp.y-pad[1];
            img.w = result.w; img.h = result.h;
            img.src = result.pixels;
            img.trim = result.trim;
            return true;
#else
            return false;
#endif
        }
        std::vector<BYTE> scratch;
        BYTE* cursor = nullptr;
        int left = 0;

        bool Make(const Path& p)
        {
            mPathPoints = p.n;
            mpPathPoints = (POINT*)malloc(p.n*sizeof(POINT));
            mpPathTypes = (BYTE*)malloc(p.n);
            if(!mpPathPoints || !mpPathTypes) throw std::bad_alloc();
            memcpy(mpPathPoints,p.points,p.n*sizeof(POINT));
            memcpy(mpPathTypes,p.types,p.n);
            return ScanConvert() && (!p.outline || CreateWidenedRegion(p.bx,p.by));
        }
    };

    using Hint = DrawingHint<VectorOverrides>;
    std::vector<Hint> hints;
    int Drawing(int idx, const CStringW& text, int& writer) const
    {
        if(hints.empty()) return 0;
        const Hint& h = hints[idx & (hints.size()-1)];
        if(!h.Matches(text)) return 0;
        if(h.offset > 0 && h.script) writer = h.writer;
        return h.offset;
    }

    // Keep the serial selection and blit indices dense. Projected points
    // are touched only by the workers and the lookup pass.
    std::vector<Work> work;
    std::vector<int> sourceOf;
    std::vector<Projection> paths;
    std::vector<ParticleImage> images;
    std::vector<Group> groups;
    std::vector<Stamp> stamps;
    int head[buckets] = {};
    // Recycle pages instead of allocating thousands of small buffers on
    // every cache rollover. Each reservation stays inside a single page.
    template<int capacity> struct Pages
    {
        enum { pageSize = 256 << 10 };
        PVOID volatile pages[capacity/pageSize] = {};
        alignas(8) LONG64 bytes = 0;

        ~Pages()
        {
            for(auto p : pages) delete[] static_cast<BYTE*>(p);
        }

        BYTE* Allocate(int size)
        {
            for(;;)
            {
                const LONG64 start = InterlockedExchangeAdd64(&bytes,size);
                if(start > capacity-size) return nullptr;
                const int offset = (int)(start%pageSize);
                if(offset+size > pageSize) continue;
                auto& page = pages[start/pageSize];
                void* p = InterlockedCompareExchangePointer(&page,nullptr,nullptr);
                if(!p)
                {
                    std::unique_ptr<BYTE[]> fresh(new BYTE[pageSize]);
                    p = InterlockedCompareExchangePointer(&page,fresh.get(),nullptr);
                    if(!p) p = fresh.release();
                }
                return static_cast<BYTE*>(p)+offset;
            }
        }
    };
    Pages<maxBytes> cache;
    Pages<(128 << 20)> framePixels;
    std::unique_ptr<Motion[]> motions;
    size_t motionCapacity = 0;

    void Clear()
    {
        memset(head,0,sizeof(head));
        groups.clear();
        stamps.clear();
        cache.bytes = 0;
#if defined(VMOD_PARTICLES) && VSFM_LINE_MOTION
        records.clear();
        device.atlasWords = 0;
        device.data.owner.reset();
#elif VSFM_NATIVE_SURFACE && VSFM_LINE_MOTION
        records.clear();
        device.atlasWords = device.synced = 0;
#endif
    }

    Group* Find(const Path& p)
    {
        int& first = head[p.Hash()];
        for(int j = first; j; j = groups[j-1].next)
            if(groups[j-1].path.Same(p)) return &groups[j-1];
        if(groups.size() >= maxShapes) return nullptr;
        groups.emplace_back();
        Group& g = groups.back();
        g.path = p;
        g.next = first;
        first = (int)groups.size();
        return &g;
    }

    int Request(Group& g, const ParticleImage& img)
    {
        const int phase = (img.x&7) + 8*(img.y&7);
        int& slot = g.phase[phase];
        if(!slot && stamps.size() < maxStamps)
        {
            stamps.emplace_back();
            slot = (int)stamps.size();
            g.newest = slot;
            g.pending |= 1ull << phase;
        }
        return slot;
    }

    // Only the caller assigns slots. A worker owns an entire scan conversion,
    // including all of this frame's missing 1/8-pixel offsets for that path.
    void Raster(Group& group)
    {
        Mask mask;
        const Path& p = group.path;
        if(!mask.Make(p)) return;
        for(int i = 0; i < 64; ++i)
        {
            if(!(group.pending & (1ull << i))) continue;
            const int x = i&7, y = i>>3;
            if(!mask.Rasterize(x,y,0,0,p.blurX,p.blurY,false,128,p.sharp)) return;
            Stamp& stamp = stamps[group.phase[i]-1];
            if(p.sharp) stamp.box = mask.Bounds();
            const BYTE* src = mask.Coverage(x,y,stamp.w,stamp.h,stamp.x,stamp.y);
            if(!src || stamp.w > 128 || stamp.h > 128) return;
            const int size = stamp.FindInk(src);
            stamp.pixels = cache.Allocate(size+32);
            if(!stamp.pixels) return;
            stamp.Save(src,size);
            group.pending &= ~(1ull << i);
        }
    }

    void Locate(int slot, ParticleImage& img) const
    {
        const Stamp& s = stamps[slot-1];
        img.x = (img.x >> 3) + s.x; img.y = (img.y >> 3) + s.y;
        img.w = s.w; img.h = s.h;
        img.src = s.pixels;
        img.trim = s.trim;
    }

    // Reuse the partition of a complete run, as long as all writers match.
    // TakeLines already checked the immutable text and identified the
    // previous writer. Avoid another full string comparison for each line.
    std::vector<std::unique_ptr<Source>> sources;
    bool complete = false;
#ifdef VMOD_PORTABLE
    // Save a sorted order only after SameRun has validated every writer
    // against its text. Collect invalidates it before reusing any hint.
    std::vector<LSub> fixedOrder;
    int fixedSegment = -1;
    int candidateSegment = -1;

#endif
    // The caller rechecks every entry in sorted order, including the
    // lifetime of its text and the start and end used by a program.
    bool attempted = false;
    // On a repeated run, evaluate identical style changes just once
    // per frame. A colour with no animated writes can be supplied by each
    // event separately. Animated colours keep all their initial values.
    std::vector<DrawingProgram> programs;
    std::vector<Placement> placements;

    static bool SameProgram(const VectorOverrides& a, const VectorOverrides& b, unsigned literal)
    {
        if(a.count != b.count) return false;
        for(int i=0; i<a.count; ++i)
        {
            const auto& x = a.ops[i];
            const auto& y = b.ops[i];
            if(x.kind != y.kind || x.index != y.index) return false;
            if(x.kind == VectorOverrides::Colour && (literal & (1u<<x.index))) continue;
            if(memcmp(&x.value,&y.value,sizeof(x.value))) return false;
        }
        return true;
    }

    void Compile(CRenderedTextSubtitle& owner)
    {
        // Bound the space and construction cost. Fall back to the ordinary
        // per-event interpreter when the run has too many distinct programs.
#if !defined(VMOD_PORTABLE) && !defined(_WIN64)
        return;
#endif
        if(work.size() < 1024) return;
        std::vector<Placement> events(work.size());
        std::vector<DrawingProgram> shared;
        int index[512] = {};
        for(size_t j=0; j<work.size(); ++j)
        {
            const Work& item = work[j];
            const int slot = item.entry & (int)(hints.size()-1);
            const auto* v = hints[slot].script.get();
            if(!v || hints[slot].writer != (int)j) return;
            Placement& event = events[j];
            static_cast<VectorPlacement&>(event) = *v;
            const auto& e = owner.GetAt(item.entry);
            const int delay = e.end-e.start;
            unsigned hash = item.source*31u + e.start*131u + delay;
            unsigned colors = 0, animated = 0;
            bool inside = false;
            for(int i=0; i<v->count; ++i)
            {
                const auto& op = v->ops[i];
                hash = hash*16777619u ^ (op.kind*33u+op.index);
                if(op.kind == VectorOverrides::Begin) inside = true;
                if(op.kind == VectorOverrides::End) inside = false;
                if(op.kind == VectorOverrides::Colour)
                {
                    if(inside) animated |= 1u<<op.index;
                    else
                    {
                        colors |= 1u<<op.index;
                        event.colors[op.index] = (COLORREF)op.value;
                        continue;
                    }
                }
                uint32_t bits[2];
                memcpy(bits,&op.value,sizeof(bits));
                hash = (hash ^ bits[0] ^ bits[1])*16777619u;
            }
            const unsigned literal = colors & ~animated;
            unsigned bin = (hash ^ (hash>>16)) & (_countof(index)-1);
            for(int attempt=0; ; ++attempt, bin=(bin+1)&(_countof(index)-1))
            {
                if(attempt >= 12) return;
                if(!index[bin])
                {
                    if(shared.size() >= 128) return;
                    shared.push_back({item.source,slot,e.start,delay,literal});
                    index[bin] = (int)shared.size();
                    break;
                }
                const DrawingProgram& p = shared[index[bin]-1];
                if(p.source == item.source && p.start == e.start && p.delay == delay &&
                   p.literal == literal && SameProgram(*v,*hints[p.slot].script,literal)) break;
            }
            event.program = index[bin]-1;
            auto& p = shared[event.program];
            const auto& base = *hints[p.slot].script;
            if(v->anchored || v->align!=base.align || v->shutter!=base.shutter ||
               v->fading!=base.fading || v->fade[0]!=base.fade[0] || v->fade[1]!=base.fade[1])
                p.uniform = false;
        }
        placements.swap(events);
        programs.swap(shared);
    }

    void Evaluate(int t, double frame)
    {
        STSStyle style;
        poses.resize(programs.size());
        for(auto& p : programs)
        {
            DrawingStyle::Copy(style,sources[p.source]->base);
            memset(p.rate,0,sizeof(p.rate));
            hints[p.slot].script->Apply(style,t-p.start,p.delay,nullptr,p.rate);
            DrawingStyle::Copy(p.paint,style);
            auto& pose = poses[&p-programs.data()];
            pose.ready = p.uniform && pose.Prepare(p,*sources[p.source],placements[hints[p.slot].writer],t,frame);
        }
    }

    bool SameRun(CRenderedTextSubtitle& owner, const LSub* order, int n, int t, int segment)
    {
        const int used = (int)work.size();
#ifdef VMOD_NATIVE_REGION
        // Across immutable SDK segments only the gaps may change. A compiled
        // placement belongs to its writer, not to its absolute display slot.
        if(owner.m_fixedEvents && segment>=0 && segment!=fixedSegment && fixedSegment>=0 &&
           candidateSegment==fixedSegment && n<=maxHints && !placements.empty())
        {
            int j = 0;
            for(int i = 0; i < n; ++i)
            {
                if(!order[i].drawing) continue;
                if(j==used || order[i].drawingWriter!=j || order[i].idx!=work[j].entry) return false;
                ++j;
            }
            if(j!=used) return false;
            // A removed drawing slot may now hold an ordinary line. Drop
            // all old image pointers before publishing the new slot map.
            images.assign(2*n,ParticleImage{});
            fixedOrder.assign(order,order+n);
            for(int i = 0; i < n; ++i)
                if(order[i].drawing) work[order[i].drawingWriter].index = i;
            complete = used==n;
            candidateSegment = fixedSegment = segment;
        }
#endif
        if(images.size() != 2*size_t(n)) return false;
        if(complete && used!=n) return false;
#ifdef VMOD_NATIVE_REGION
        // A fixed SDK segment keeps ordinary lines in exactly the same
        // sorted slots. Validate each drawing writer by its original slot
        // before reusing the partition. Gaps still go to the word walk.
        if(!complete && !(owner.m_fixedEvents && candidateSegment>=0 && candidateSegment==segment && used>=128 && used<n)) return false;
#else
        if(!complete) return false;
#endif
#ifdef VMOD_PORTABLE
        if(owner.m_fixedEvents && fixedSegment == segment && fixedOrder.size() == (size_t)n)
        {
            for(auto& src : sources)
                if(!src->Refresh(owner)) return false;
            return true;
        }
#endif
        volatile LONG changed = 0;
        vsfm::ParallelRows(used,1,[&](int first,int last)
        {
            for(int i = first; i < last; ++i)
            {
                const Work& item = work[i];
                const LSub& line = order[item.index];
                const STSEntry& e = owner.GetAt(line.idx);
                const DrawingProgram* p = placements.empty() ? nullptr : &programs[placements[i].program];
                if(line.drawingWriter != i || item.entry != line.idx ||
                   !e.fUnicode || e.start < 0 || t < e.start || t >= e.end ||
                   (p && (p->start != e.start || p->delay != e.end - e.start)) ||
                   (!e.effect.IsEmpty() && e.effect != _T("fx")) || e.style != sources[item.source]->style)
                {
                    InterlockedOr(&changed,1);
                    break;
                }
            }
        },512,4096);
        if(changed) return false;
        for(auto& src : sources)
            if(!src->Refresh(owner)) return false;
        return true;
    }

    void Collect(CRenderedTextSubtitle& owner, const LSub* order, int n, int t, const ParticleBatch* mixed)
    {
#ifdef VMOD_PORTABLE
        fixedOrder.clear();
#endif
        attempted = false;
        placements.clear();
        programs.clear();
        complete = false;
        sources.clear();
        // Keep a power-of-two table. Only its winner updates a slot, so
        // larger scenes do not evict every compiled program on every frame.
        size_t slots = 2048;
        while(slots < n && slots < maxHints) slots *= 2;
        // Rehashing would also have to rebase cursors into short strings.
        if(hints.size() < slots) std::vector<Hint>(slots).swap(hints);
        int used = 0;
        if(work.capacity() < n) work.reserve(min(131072, n + n/2));
        // Find repeated path/style pairs in independent blocks. Only the
        // caller creates sources, in sorted order, and accesses style maps.
        // A representative is an earlier line in this frame, never a hash.
        sourceOf.resize(n);
        vsfm::ParallelRows(n,1,[&](int first, int last) {
            int previous[maxSources], count = 0;
            for(int i=first; i<last; ++i)
            {
                sourceOf[i] = -1;
                if(!order[i].drawing || (mixed && mixed->images[i].src)) continue;
                const STSEntry& e = owner.GetAt(order[i].idx);
                if(e.start<0 || t<e.start || t>=e.end ||
                   (!e.effect.IsEmpty() && e.effect!=_T("fx"))) continue;
                const int length = e.str.GetLength()-order[i].drawing;
                int k = 0;
                for(; k<count; ++k)
                {
                    const LSub& rep = order[previous[k]];
                    const STSEntry& other = owner.GetAt(rep.idx);
                    if(length==other.str.GetLength()-rep.drawing && e.style==other.style &&
                       !wmemcmp((LPCWSTR)e.str+order[i].drawing,(LPCWSTR)other.str+rep.drawing,length)) break;
                }
                sourceOf[i] = k<count ? previous[k] : i;
                if(k==count && count<maxSources) previous[count++] = i;
            }
        },512,4096);
        for(int i = 0; i < n; ++i)
        {
            const int rep = sourceOf[i];
            if(rep<0) continue;
            const STSEntry& e = owner.GetAt(order[i].idx);
            if(rep==i)
            {
                LPCWSTR path = (LPCWSTR)e.str + order[i].drawing;
                int k = 0;
                for(; k<(int)sources.size(); ++k)
                    if(sources[k]->style==e.style && sources[k]->drawing.GetLength()==e.str.GetLength()-order[i].drawing &&
                       sources[k]->drawing==path) break;
                if(k==(int)sources.size())
                {
                    sourceOf[i] = -1;
                    if(k>=maxSources || wcsspn(path,L"mlbsc0123456789- .")!=e.str.GetLength()-order[i].drawing) continue;
                    std::unique_ptr<Source> src(new Source);
                    src->valid = src->Init(owner,order[i].idx,path);
                    sources.push_back(std::move(src));
                }
                sourceOf[i] = sources[k]->valid ? k : -1;
            }
            const int k = sourceOf[rep];
            if(k<0) continue;
            // Non-Unicode entries normally go through a code-page conversion.
            // The literal grammar and the validated path admit ASCII only.
            const int cs = sources[k]->base.charSet;
            if(!e.fUnicode && cs != ANSI_CHARSET && cs != DEFAULT_CHARSET) continue;
            hints[order[i].idx & (hints.size()-1)].writer = used;
            if(used == work.size()) work.emplace_back();
            work[used].index = i;
            work[used].entry = order[i].idx;
            work[used++].source = k;
        }
        work.resize(used);
        complete = !mixed && used == n && n <= maxHints;
    }

#ifdef VMOD_PORTABLE
#include "../libass-vmod/gpu/ParticleCompute.inl"
#else
#include "ParticleCompute.inl"
#endif

    void Tidy()
    {
#if VSFM_NATIVE_SURFACE && VSFM_LINE_MOTION
        device.Tidy();
#endif
    }

    bool Prepare(const SubPicDesc& spd, CRenderedTextSubtitle& owner, const LSub* order,
                 int n, int t, double fps, const ParticleBatch* mixed, int segment)
    {
        // Bound storage across seeks. No stamp can be evicted while a frame
        // still holds pointers to it. A full cache can always fall back.
        if(groups.size() > maxShapes/2 || stamps.size() > maxStamps/2 || cache.bytes > maxBytes/2) Clear();
        const double frame = fps >= 1 && fps <= 1000 ? 1000./fps : 40.;
        const bool same = !mixed && SameRun(owner,order,n,t,segment);
        if(!same)
        {
            Collect(owner,order,n,t,mixed);
#ifdef VMOD_NATIVE_REGION
            candidateSegment=owner.m_fixedEvents && !mixed && n<=maxHints ? segment : -1;
#endif
        }
        else if(!attempted)
        {
            attempted = true;
#ifdef VMOD_PORTABLE
            if(owner.m_fixedEvents)
            {
                fixedOrder.assign(order,order+n);
                fixedSegment = segment;
            }
#endif
            Compile(owner);
        }
        const bool shared = !placements.empty();
        if(shared) Evaluate(t,frame);
        const int used = (int)work.size();
        if(used < 128) return false;
        if(paths.size() < work.size()) paths.resize(work.size());
        if(motionCapacity < work.size())
        {
            motions.reset(new Motion[work.size()]);
            motionCapacity = work.size();
        }
        if(!same) images.assign(2*n,ParticleImage{});
        vsfm::DrawingRows((int)work.size(),1,[&](int begin, int end)
        {
            std::unique_ptr<Projector> scratch[maxSources];
            Projection* next = &paths[begin];
            for(int j = begin; j < end; ++j)
            {
                Work& item = work[j];
                const int k = item.source, i = item.index;
                if(shared)
                {
                    const Placement& p = placements[j];
                    auto& pose = poses[p.program];
                    if(pose.ready)
                    {
                        item.ready = pose.Place(programs[p.program],*sources[k],p,t,
                                                images[2*i],images[2*i+1],item,motions[j],frame);
                        continue;
                    }
                    images[2*i] = images[2*i+1] = {};
                    if(!scratch[k]) scratch[k].reset(new Projector(*sources[k]));
                    item.ready = scratch[k]->Project(programs[p.program],*sources[k],p,t,next,
                                                      images[2*i],images[2*i+1],item,motions[j],frame);
                    continue;
                }
                if(same) images[2*i] = images[2*i+1] = {};
                const int idx = order[i].idx;
                const STSEntry& e = owner.GetAt(idx);
                VectorOverrides local;
                Hint& hint = hints[idx & (hints.size()-1)];
                const auto* v = same ? hint.script.get() : hint.Get(e.str,j,order[i].drawing,local);
                if(!v)
                {
                    item.ready = false;
                    continue;
                }
                if(!scratch[k]) scratch[k].reset(new Projector(*sources[k]));
                item.ready = scratch[k]->Project(e,*sources[k],*v,t,next,images[2*i],images[2*i+1],item,motions[j],frame);
            }
        },384,512);

        std::vector<int> missing;
        int hits = 0, moving = 0;
        for(Work& item : work)
        {
            if(!item.ready) continue;
            Projection& path = *item.projected;
            Group* g = path.group ? &groups[path.group-1] : Find(path);
            if(!g) { item.ready = false; continue; }
            path.group = (int)(g-groups.data()) + 1;
            ParticleImage* pair = &images[2*item.index];
            const bool wasReady = !g->pending;
            item.body = Request(*g,pair[1]);
            item.shadow = item.hasShadow ? Request(*g,pair[0]) : 0;
            if(wasReady && g->pending) missing.push_back((int)(g-groups.data()));
            if(!item.body || (item.hasShadow && !item.shadow)) item.ready = false;
            else { ++hits; moving += path.sharp; }
        }
        vsfm::ParallelFor((int)missing.size(),[&](int j){ Raster(groups[missing[j]]); });
        // A degenerate or oversized mask only disqualifies its own slots.
        // Empty stamps leave them to the normal painter.
        for(int j : missing) groups[j].pending = 0;
        if(!hits) return false;
#if defined(VMOD_PARTICLES) && VSFM_LINE_MOTION
        deviceEnd = 0;
        try { Stage(spd,hits,t); }
        catch(const std::bad_alloc&)
        {
            records.clear();
            device.atlasWords = 0;
            device.data.owner.reset();
            vmod::rejectParticles();
        }
#elif VSFM_NATIVE_SURFACE && VSFM_LINE_MOTION
        deviceEnd = 0;
        device.allowed = owner.m_gpu;
#ifdef VMOD_ACCEL
        // A libass-vmod host can also opt in through LIBASS_VMOD_GPU.
        if(vmod::currentGpu()) device.allowed = true;
#endif
        try { Stage(spd,hits); }
        catch(const std::bad_alloc&) { device.Fail("allocation"); }
#else
        (void)spd;
#endif
        framePixels.bytes = 0;
#if (defined(VMOD_PARTICLES) || VSFM_NATIVE_SURFACE) && VSFM_LINE_MOTION
        if(deviceEnd)
        {
            // Keep the CPU images on either side alive during verification
            // or recovery of the one uninterrupted GPU run.
            Link(moving,0,deviceOffset);
            Link(moving,deviceOffset+deviceEnd-deviceFirst,used);
            return true;
        }
#endif
        Link(moving,0,used);
        return true;
    }

    void Link(int moving, int first, int last)
    {
        if(last <= first) return;
        auto link = [&](int begin, int end)
        {
            Mask mask;
            for(int j = first+begin; j < first+end; ++j)
            {
                const Work& item = work[j];
                if(!item.ready) continue;
                ParticleImage* pair = &images[2*item.index];
                if(!stamps[item.body-1].pixels ||
                   (item.shadow && !stamps[item.shadow-1].pixels)) continue;
                if(moving && item.projected->sharp)
                {
                    // A whole-pixel shadow shift preserves the subpixel
                    // phase, the first paint's origin and the entire exposure.
                    if(item.shadow == item.body)
                    {
                        const int dx = (pair[0].x >> 3) - (pair[1].x >> 3);
                        const int dy = (pair[0].y >> 3) - (pair[1].y >> 3);
                        if(!mask.Expose(stamps[item.body-1],*item.projected,motions[j],pair[1],*this)) continue;
                        pair[0].x = pair[1].x + dx; pair[0].y = pair[1].y + dy;
                        pair[0].w = pair[1].w; pair[0].h = pair[1].h;
                        pair[0].src = pair[1].src;
                        pair[0].trim = pair[1].trim;
                    }
                    else
                    {
                        if(item.shadow && !mask.Expose(stamps[item.shadow-1],*item.projected,motions[j],pair[0],*this))
                            continue;
                        mask.Expose(stamps[item.body-1],*item.projected,motions[j],pair[1],*this);
                    }
                }
                else
                {
                    if(item.shadow) Locate(item.shadow,pair[0]);
                    Locate(item.body,pair[1]);
                }
            }
        };
        if(moving) vsfm::DrawingRows(last-first,1,link,64,128);
        else link(0,last-first);
    }
};
