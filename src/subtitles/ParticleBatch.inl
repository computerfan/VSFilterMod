// A dense segment of repeated, flat vector drawings. Compile the small
// literal subset once. Interleaved ordinary lines keep their original slots.
// No output is written until all entries and their masks have succeeded.

struct CRenderedTextSubtitle::ParticleBatch
{
    struct Change
    {
        int start, end, target;
        bool alpha, outline;
    };
    struct Item
    {
        int born, expires, start, end, x0, y0, x1, y1; // absolute ms, eighths of a pixel
        int rgb, alpha, border, angle, shape, changes;
        int align, blur, bord;
        bool noShadow;
        Change change[2];
        int fade[7];
        bool fading;
    };
    struct Cursor : VectorCursor
    {
        explicit Cursor(LPCWSTR text) { p = text; }
        bool Compile(const STSEntry& e, Item& b)
        {
            if(!Take('{') || e.start < 0 || e.end <= e.start || e.end > INT_MAX-10000000) return false;
            const int duration = e.end - e.start;
            b.born = e.start; b.expires = e.end;
            b.start = e.start;
            b.end = e.end;
            bool move = false, shutter = false, drawing = false;
            b.rgb = b.alpha = b.border = b.blur = b.bord = -1;
            while(Take('\\'))
            {
                if(!move && Take(L"move("))
                {
                    int a[4];
                    if(!List(a, 4)) return false;
                    b.x0 = a[0]; b.y0 = a[1]; b.x1 = a[2]; b.y1 = a[3];
                    if(Take(','))
                    {
                        int times[2];
                        if(!List(times, 2) || times[0] < 0 || times[1] <= times[0]) return false;
                        b.start = e.start + times[0];
                        b.end = e.start + times[1];
                    }
                    if(!Take(')')) return false;
                    move = true;
                }
                else if(VSFM_LINE_MOTION && !shutter && Take(L"motionblur("))
                {
                    if(!Number(b.angle) || b.angle < 0 || b.angle > 720 || !Take(')')) return false;
                    shutter = true;
                }
                else if(!b.changes && (Take(L"1c") || Take('c')))
                {
                    if(!Hex(b.rgb,6)) return false;
                }
                else if(!b.changes && Take(L"3c"))
                {
                    if(!Hex(b.border,6)) return false;
                }
                else if(!b.changes && Take(L"1a"))
                {
                    if(!Hex(b.alpha,2)) return false;
                }
                else if(b.changes < 2 && Take(L"t("))
                {
                    Change& c = b.change[b.changes++];
                    int a[2] = {0, duration};
                    if(*p != '\\' && (!List(a,2) || !Take(',') || a[0] < 0 || a[1] <= a[0])) return false;
                    c.start = e.start + a[0];
                    c.end = e.start + a[1];
                    c.alpha = Take(L"\\1a");
                    c.outline = !c.alpha && Take(L"\\3c");
                    if(!c.outline && !c.alpha && !Take(L"\\1c") && !Take(L"\\c")) return false;
                    if(!Hex(c.target, c.alpha ? 2 : 6) || !Take(')')) return false;
                }
                else if(!drawing && Take(L"p1")) drawing = true;
                else if(Take(L"shad0")) b.noShadow = true;
                else if(!b.align && Take(L"an"))
                {
                    if(*p < '1' || *p > '9') return false;
                    b.align = *p++ - '0';
                }
                else if(b.bord < 0 && Take(L"bord"))
                {
                    if(!Number(b.bord) || b.bord < 0 || b.bord > 8) return false;
                }
                else if(b.blur < 0 && Take(L"blur"))
                {
                    if(!Number(b.blur) || b.blur < 0 || b.blur > 8) return false;
                }
                else if(!b.fading && Take(L"fad("))
                {
                    int d[2];
                    if(!List(d,2) || !Take(')') || d[0] < 0 || d[1] < 0 || d[0]+d[1] > duration) return false;
                    b.fade[0] = b.fade[2] = 255;
                    b.fade[3] = e.start;
                    b.fade[4] = e.start+d[0];
                    b.fade[5] = e.end-d[1];
                    b.fade[6] = e.end;
                    b.fading = true;
                }
                else if(!b.fading && Take(L"fade("))
                {
                    if(!List(b.fade,7) || !Take(')')) return false;
                    for(int i = 0; i < 7; ++i)
                    {
                        if(b.fade[i] < 0 || (i < 3 && b.fade[i] > 255)) return false;
                        if(i >= 3) b.fade[i] += e.start;
                    }
                    b.fading = true;
                }
                else return false;
            }
            if(!move || !drawing || !Take('}')) return false;
            b.shape = (int)(p - (LPCWSTR)e.str);
            return *p == 'm' && p[1] == ' ';
        }
    };

    struct Stamp
    {
        int w, h, x, y;
        std::vector<BYTE> pixels;
    };
    struct Shape
    {
        CStringW path;
        CString style;
        CRect margins;
        int align, blur, bord;
        bool noShadow, outlined, fillOutline;
        int rgb, alpha, border, borderAlpha;
        double sx, sy;
        int centreCorrection = INT_MAX;
        int width = 0, height = 0;
        CPoint offset;
        Stamp stamps[64];

        // All geometry-affecting tags in Cursor belong to this key. The
        // primary/outline colours, opacity, fade and movement are per item.
        bool Matches(const STSEntry& e, const Item& b, LPCWSTR drawing) const
        {
            return b.align == align && b.blur == blur && b.bord == bord && b.noShadow == noShadow &&
                   style == e.style && margins == e.marginRect && path == drawing;
        }

        bool Prepare(const STSEntry& e, const Item& b, const STSStyle& base, CSubtitle* sub, CPoint origin)
        {
            if(!sub || sub->GetCount() != 1 || sub->GetHead()->GetCount() != 1 ||
               sub->m_pClipper || sub->m_layers || sub->m_fMade || sub->m_f3d) return false;
            CLine* line = sub->GetHead();
            CWord* w = line->GetHead();
            const STSStyle& st = w->m_style;
            if(st.borderStyle || st.shadowDepthX || st.shadowDepthY || st.fBlur || st.mod_grad.dither ||
               st.mod_grad.mode[2] || st.mod_grad.madeHoles() ||
               st.mod_grad.mode[0] || st.mod_grad.mode[1] || st.mod_grad.maskOn || st.mod_grad.raysK ||
               st.mod_blendMode != BLEND_NORMAL || st.mod_jitter.enabled || st.fontAngleX ||
               st.fontAngleY || st.fontAngleZ || w->mLit.on) return false;
            sx = sub->m_scalex; sy = sub->m_scaley;
            if(!(sx > 0 && sx <= 16 && sy > 0 && sy <= 16)) return false;
            style = e.style;
            margins = e.marginRect;
            align = b.align; blur = b.blur; bord = b.bord; noShadow = b.noShadow;
            rgb = base.colors[0]; alpha = base.alpha[0];
            border = base.colors[2]; borderAlpha = base.alpha[2];
            outlined = w->HasBorder();
            fillOutline = !st.alpha[1];
            offset = sub->m_relativeTo == 1 ? origin : CPoint(0,0);
            const int alignment = sub->m_scrAlignment;
            const CSize size = sub->m_rect.Size();
            if(alignment % 3 == 0) offset.x -= line->m_width;
            if(alignment % 3 == 2)
            {
                // CenterPoint truncates toward zero on either side of x=0.
                if(size.cx & 1) centreCorrection = -offset.x;
                offset.x -= line->m_width / 2;
            }
            if(alignment <= 3) offset.y -= size.cy;
            else if(alignment <= 6) offset.y -= (size.cy+1)/2;
            offset.x -= st.mod_horizontalSpace;
            offset.y += line->m_ascent - w->m_ascent - st.mod_verticalSpace;
            std::unique_ptr<CWord> word(w->Copy());
            if(!word || !word->PaintPath(true)) return false;
            word->PaintApart(CPoint(0,0), CPoint(0,0), true);
            for(int phase = 0; phase < 64; ++phase)
            {
                const int x = phase & 7, y = phase >> 3;
                if(phase && !word->Rasterize(x,y,0,0,st.fGaussianBlurX,st.fGaussianBlurY)) return false;
                Stamp& a = stamps[phase];
                const BYTE* pixels = word->Coverage(x,y,a.w,a.h,a.x,a.y);
                if(!pixels || a.w > 64 || a.h > 64) return false;
                width = max(width,a.w); height = max(height,a.h);
                a.pixels.resize(2*a.w*a.h + 32);
                memcpy(a.pixels.data(), pixels, 2*a.w*a.h);
            }
            return true;
        }
    };

    static void Color(const Item& b, const Shape& s, int t, ParticleImage& out)
    {
        int rgb = b.rgb, alpha = b.alpha, border = b.border;
        for(int k = 0; k < b.changes; ++k)
        {
            const Change& c = b.change[k];
            if(t < c.start) continue;
            const double u = t >= c.end ? 1. : (double)(t - c.start) / (c.end - c.start);
            auto channel = [&](int base, int mask)
            {
                const int a = base & mask, z = c.target & mask;
                return a == z ? a : (int)((1-u)*a + u*z) & mask;
            };
            if(c.alpha) alpha = channel(alpha, 255);
            else
            {
                int& value = c.outline ? border : rgb;
                value = channel(value, 255) | channel(value, 0xff00) | channel(value, 0xff0000);
            }
        }
        int fade = 0;
        if(b.fading)
        {
            const int* f = b.fade;
            if(t < f[3]) fade = f[0];
            else if(t < f[4])
            {
                const double u = (double)(t-f[3]) / (f[4]-f[3]);
                fade = (int)(f[0]*(1-u) + f[1]*u);
            }
            else if(t < f[5]) fade = f[1];
            else if(t < f[6])
            {
                const double u = (double)(t-f[5]) / (f[6]-f[5]);
                fade = (int)(f[1]*(1-u) + f[2]*u);
            }
            else fade = f[2];
        }
        out.color = BodyColor(rgb,alpha,fade);
        out.outline = s.outlined ? BodyColor(border,s.borderAlpha,fade) : 0;
        out.fillOutline = !alpha && !fade && s.fillOutline;
    }

    // Synchronous moves share a division and the same two weights. Each
    // vector covers four particles. Keep both multiplies in double precision
    // before truncation, as Move::At does (no fused multiply-add).
    struct Moves
    {
        int x0[4], y0[4], x1[4], y1[4];
        void Set(int lane, const Item& b)
        {
            x0[lane] = b.x0; x1[lane] = b.x1;
            y0[lane] = b.y0; y1[lane] = b.y1;
        }
        void Eval(double fraction, int* xs, int* ys) const
        {
            const __m256d u = _mm256_set1_pd(fraction), v = _mm256_set1_pd(1-fraction);
            auto load = [](const int* p) { return _mm256_cvtepi32_pd(_mm_loadu_si128((const __m128i*)p)); };
            auto axis = [&](int* dst, const int* first, const int* last)
            {
                const __m256d lo = _mm256_mul_pd(v,load(first));
                const __m256d hi = _mm256_mul_pd(u,load(last));
                // Move::At discounts the last bit lost while interpolating an integer.
                const __m256d pos = _mm256_add_pd(lo,hi);
                const __m256d eps = _mm256_or_pd(_mm256_set1_pd(1e-6),_mm256_and_pd(pos,_mm256_set1_pd(-0.0)));
                _mm_storeu_si128((__m128i*)dst,_mm256_cvttpd_epi32(_mm256_add_pd(pos,eps)));
            };
            axis(xs,x0,x1);
            axis(ys,y0,y1);
        }
    };
    std::vector<Moves> moves;

    // Each entry owns a disjoint slice of the batch's storage. Only an
    // unclipped exposure with the exact same subpixel phase is reusable.
    struct Exposure
    {
        double delta, vx, vy;
        int offset, capacity, cached;
        float half;
        bool Init(const Item& b, const Shape& shape, double frame, int& bytes)
        {
            // The ordinary painter applies the lens after shutter exposure.
            if(b.angle && (shape.outlined || b.blur > 0)) return false;
            cached = -1;
            half = (float)(b.angle / 720.);
            delta = b.angle / 720. * frame;
            const double unit = frame / (8.*(b.end-b.start));
            vx = (b.x1 - (double)b.x0)*unit;
            vy = (b.y1 - (double)b.y0)*unit;
            if(!b.angle || (!vx && !vy)) return true;
            // Use the largest phase and both full shutter halves as an upper
            // bound. Near the ends of a move either half can be shorter.
            const int w = shape.width + 2*Extent((float)fabs(vx));
            const int h = shape.height + 2*Extent((float)fabs(vy));
            if(w*h > 16384) return false;
            offset = bytes;
            capacity = w*h;
            bytes += (2*capacity + 63) & ~31;
            return bytes <= (128 << 20);
        }
        int Extent(float speed) const
        {
            return speed > 0 ? (int)ceil(min(4000.f,speed)*(double)half)+1 : 0;
        }
    };

    struct Mask : Rasterizer
    {
        bool Paint(const Item& b, const Shape& shape, CPoint at, int t,
                   Exposure& plan, BYTE* arena, ParticleImage& out)
        {
            const int phase = ((at.y & 7) << 3) | (at.x & 7);
            const Stamp& stamp = shape.stamps[phase];
            Color(b,shape,t,out);
            out.x = (at.x >> 3) + stamp.x;
            out.y = (at.y >> 3) + stamp.y;
            out.w = stamp.w; out.h = stamp.h;
            out.src = stamp.pixels.data();
            if(!b.angle || (!plan.vx && !plan.vy)) return true;

#if VSFM_LINE_MOTION
            const double a = b.start-b.born, z = b.end-b.born, time = t-b.born;
            const double dt = plan.delta;
            if(time + dt <= a || time - dt >= z) return true;
            const bool full = time-dt >= a && time+dt <= z;
            const double center = max(a,min(z,time));
            mSh1 = plan.half;
            mSh0 = -mSh1;
            bool on = false;
            memset(mMo,0,sizeof(mMo));
            for(int i = 0; i < 2; ++i)
            {
                const double sample = time + (i ? dt : -dt);
                const double f = sample >= a && sample <= z && center == time ? (i ? 1. : -1.)
                    : (max(a,min(z,sample)) - center) / dt;
                mMo[i][0] = (float)max(-4000., min(4000., plan.vx*f));
                mMo[i][3] = (float)max(-4000., min(4000., plan.vy*f));
                if((double)mSh1*max(fabsf(mMo[i][0]),fabsf(mMo[i][3])) >= .0625) on = true;
            }
            if(!on) return true;
            mMotionOn = FlatMotion;

            const int left = plan.Extent(max(-mMo[0][0],-mMo[1][0]));
            const int right = plan.Extent(max(mMo[0][0],mMo[1][0]));
            const int top = plan.Extent(max(-mMo[0][3],-mMo[1][3]));
            const int bottom = plan.Extent(max(mMo[0][3],mMo[1][3]));
            out.x -= left; out.y -= top;
            mOverlayWidth = out.w += left+right;
            mOverlayHeight = out.h += top+bottom;
            const int n = out.w*out.h;
            if(n > plan.capacity) return false;
            BYTE* dst = arena+plan.offset;
            out.src = dst;
            if(full && plan.cached == phase) return true;
            plan.cached = -1;
            memset(dst,0,2*n+32);
            for(int y = 0; y < stamp.h; ++y)
                memcpy(dst+2*((top+y)*out.w+left), stamp.pixels.data()+2*y*stamp.w, 2*stamp.w);
            mpOverlayBuffer = dst;
            struct Detach { BYTE*& p; ~Detach() { p = nullptr; } } detach{mpOverlayBuffer};
            MotionBlur(mpOverlayBuffer,mpFine);
            if(full) plan.cached = phase;
            return true;
#else
            return false;
#endif
        }
    };

    int segment = -1, total = 0, visible = 0;
    bool ready = false, mixed = false;
    int ordinary = 0;
    std::vector<Item> items;
    std::vector<Shape> shapes;
    std::vector<ParticleImage> images;
    std::vector<Exposure> exposures;
    std::unique_ptr<BYTE[]> arena;
    double rate = 0;

    bool Compile(CRenderedTextSubtitle& owner, const STSSegment& active, int t, double fps)
    {
        const int n = (int)active.subs.GetCount();
        int candidates = 0;
        for(int i = 0; i < n; ++i)
        {
            const auto& e = owner.GetAt(active.subs[i]);
            // Reject unsupported geometry before sorting and allocating the batch.
            // Cursor accepts no \fs* commands, and valid shape text cannot contain a backslash.
            if(!wcsncmp(e.str,L"{\\fs",4) || !wcsncmp(e.str,L"{\\org",5) || !wcsncmp(e.str,L"{\\pos",5)) continue;
            candidates += e.str.GetLength() <= 1024 && !wcsstr(e.str,L"\\fs") &&
                          wcsstr(e.str,L"\\p1") && !wcsstr(e.str,L"\\org");
            if(candidates >= 128) break;
        }
        if(candidates < 128) return false;
        std::vector<LSub> order(n);
        bool ordered = true;
        for(int i = 0; i < n; ++i)
        {
            const int idx = active.subs[i];
            const STSEntry& e = owner.GetAt(idx);
            order[i] = {idx,e.layer,e.readorder,0,0};
            if(i && ordered && lscomp(&order[i-1],&order[i]) > 0) ordered = false;
        }
        if(!ordered) qsort(order.data(), n, sizeof(LSub), lscomp);
        items.resize(n);
        vsfm::ParallelRows(n,1,[&](int begin, int end)
        {
            for(int i = begin; i < end; ++i)
            {
                const STSEntry& e = owner.GetAt(order[i].idx);
                Item& b = items[i];
                Cursor cursor(e.str);
                if(!e.fUnicode || (!e.effect.IsEmpty() && e.effect != _T("fx")) ||
                   e.str.GetLength() > 1024 || !cursor.Compile(e,b)) b.shape = -1;
            }
        },128,1024);

        // Preserve the sorted index of each ordinary line. The normal two
        // walks handle those slots, with runs of particles between them.
        int parsed = 0;
        for(const Item& b : items) parsed += b.shape >= 0;
        if(parsed < 128) return false;
        for(int i = 0; i < n; ++i)
        {
            Item& b = items[i];
            const STSEntry& e = owner.GetAt(order[i].idx);
            if(b.shape < 0)
            {
                if(SceneTags(e.str)) return false;
                ++ordinary;
                continue;
            }
            const LPCWSTR path = (LPCWSTR)e.str + b.shape;
            int k = 0;
            while(k < (int)shapes.size() && !shapes[k].Matches(e,b,path)) ++k;
            if(k == (int)shapes.size())
            {
                if(k >= 32 || wcsspn(path, L"mlbsc0123456789- .") != e.str.GetLength()-b.shape) return false;
                owner.m_time = t - e.start;
                owner.m_absTime = t;
                owner.m_delay = e.end - e.start;
                STSStyle style;
                if(!owner.GetStyle(order[i].idx,style)) return false;
                CSubtitle* sub = owner.GetSubtitle(order[i].idx);
                shapes.emplace_back();
                shapes.back().path = path;
                if(!shapes.back().Prepare(e,b,style,sub,owner.m_vidrect.TopLeft())) return false;
            }
            b.shape = k;
            const Shape& s = shapes[k];
            if(b.rgb < 0) b.rgb = s.rgb;
            if(b.border < 0) b.border = s.border;
            if(b.alpha < 0) b.alpha = s.alpha;
            b.x0 = (int)(s.sx*b.x0*8); b.x1 = (int)(s.sx*b.x1*8);
            b.y0 = (int)(s.sy*b.y0*8); b.y1 = (int)(s.sy*b.y1*8);
        }
        mixed = ordinary != 0;
        visible = n-ordinary;
        images.resize(n);
        const double frame = fps >= 1 && fps <= 1000 ? 1000./fps : 40.;
        int bytes = 0;
        bool sync = !mixed;
        exposures.resize(n);
        for(int i = 0; i < n; ++i)
        {
            const Item& b = items[i];
            if(b.shape < 0) continue;
            if(!exposures[i].Init(b,shapes[b.shape],frame,bytes)) return false;
            if(b.start != items[0].start || b.end != items[0].end ||
               (b.x0 == b.x1 && b.y0 == b.y1)) sync = false;
        }
        if(bytes) arena.reset(new BYTE[bytes]);
        if(sync)
        {
            moves.resize((n+3)/4);
            for(int i = 0; i < (int)moves.size()*4; ++i) moves[i/4].Set(i%4,items[min(i,n-1)]);
        }
        return true;
    }

    bool Render(int t, SubPicDesc& spd, CRect& bbox)
    {
        auto fraction = [t](const Item& b)
        {
            return t <= b.start ? 0. : t >= b.end ? 1. : (double)(t-b.start)/(b.end-b.start);
        };
        const double common = moves.empty() ? 0. : fraction(items.front());
        const int n = (int)items.size();
        // Always operate on a fixed-size block, even on a serial worker.
        enum { block = 64 };
        vsfm::ParallelFor((n+block-1)/block,[&](int group)
        {
            const int begin = group*block, end = min(n,begin+block);
            Mask mask;
            int xs[block], ys[block];
            if(!moves.empty())
            {
                for(int i = begin; i < end; i += 4)
                    moves[i/4].Eval(common,xs+(i-begin),ys+(i-begin));
                _mm256_zeroupper();
            }
            for(int i = begin; i < end; ++i)
            {
                const Item& b = items[i];
                if(b.shape < 0 || (visible != n && (t < b.born || t >= b.expires))) { images[i].src = nullptr; continue; }
                CPoint at;
                if(!moves.empty()) at = CPoint(xs[i-begin],ys[i-begin]);
                else if(b.x0 == b.x1 && b.y0 == b.y1) at = CPoint(b.x0,b.y0);
                else
                {
                    const double u = fraction(b);
                    at = CPoint(ParticleAxis(b.x0,b.x1,u),ParticleAxis(b.y0,b.y1,u));
                }
                const Shape& s = shapes[b.shape];
                if(at.x > s.centreCorrection) --at.x;
                if(!mask.Paint(b,s,at+s.offset,t,exposures[i],arena.get(),images[i])) images[i].src = nullptr;
            }
        });
        int drawn = 0;
        for(const auto& image : images) drawn += image.src != nullptr;
        if(drawn != visible) return false;
        if(!mixed)
        {
#if defined(VMOD_NATIVE_REGION) && !defined(VSFM_DISABLE_MATTE_CLEAR)
            // Failed and mixed batches still go through the ordered walk.
            if(spd.regionPass) spd.regionPass->Clear();
#endif
            DrawParticles(spd,bbox,images.data(),n);
        }
        return true;
    }
};

bool CRenderedTextSubtitle::TryParticles(const STSSegment& active, int segment, int t, double fps,
                                         SubPicDesc& spd, CRect& bbox)
{
    // Many consecutive segments differ only because particles have expired.
    // A subset of the original sorted list still has exactly the same order.
    const int count = (int)active.subs.GetCount();
    if(m_particles && (m_particles->total != (int)GetCount() || m_particles->rate != fps)) m_particles.reset();
    if(m_particles && m_particles->ready && !m_particles->mixed && m_particles->segment != segment &&
       m_particles->items.size() <= 2u*count)
    {
        int live = 0;
        for(const auto& b : m_particles->items) live += b.born <= t && t < b.expires;
        if(live == count)
        {
            m_particles->segment = segment;
            m_particles->visible = count;
        }
    }
    if(!m_particles || m_particles->segment != segment)
    {
        auto batch = std::make_shared<ParticleBatch>();
        if(m_particles && m_particles->shapes.size() < 24) batch->shapes.swap(m_particles->shapes);
        m_particles.reset();
        if(batch->Compile(*this,active,t,fps)) batch->ready = true;
        else batch = std::make_shared<ParticleBatch>();
        batch->total = (int)GetCount();
        batch->rate = fps;
        batch->segment = segment;
        m_particles = std::move(batch);
    }
    if(!m_particles->ready) return false;
    if(!m_particles->Render(t,spd,bbox))
    {
        m_particles.reset();
        return false;
    }
    return !m_particles->mixed;
}
