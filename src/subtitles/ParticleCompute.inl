// Included inside DynamicDrawings. The CPU keeps parsing, time evaluation,
// projection and scan conversion. Only a complete, contiguous run may be
// deferred, and its input images remain untouched until the sorted draw.
#if VSFM_NATIVE_SURFACE && VSFM_LINE_MOTION
    vsfm::particles::Client device;
    struct Record
    {
        unsigned src = ~0u, radius = 0;
    };
    std::vector<Record> records;
    int deviceFirst = 0, deviceEnd = 0, deviceOffset = 0, deviceMoving = 0;

    void UploadStamps()
    {
        using namespace vsfm::particles;
        const size_t known = records.size();
        if(known == stamps.size()) return;
        records.resize(stamps.size());
        for(const Group& group : groups)
        {
            if(group.newest<=known) continue;
            const Path& path = group.path;
            Filter filter = {};
            unsigned r = 0;
            filter.tap[0] = 1;
            filter.horizontal = 64.f;
            filter.vertical = 1.f/64;
            // BlurKernel trims zero outer taps before either CPU pass.
            // At sigma <= .25 both neighbours round to zero. Leave the
            // identity filter intact, including the original stamp padding.
            const double sigma = max(path.blurX,path.blurY);
            if(path.sharp && sigma>.25)
            {
                const GaussianKernel kernel(sigma);
                r = kernel.width/2;
                while(r && !kernel.kernel[kernel.width/2+r]) --r;
                if(r>5 || kernel.divisor<=0 || (r && (!path.blurX || !path.blurY))) continue;
                if(r)
                {
                    for(unsigned i=0; i<=r; ++i) filter.tap[i] = kernel.kernel[kernel.width/2+i];
                    filter.horizontal = 64.f/kernel.divisor;
                    filter.vertical = 1.f/(64.f*kernel.divisor);
                }
            }
            for(int slot : group.phase)
            {
                if(slot<=(int)known) continue;
                const Stamp& s = stamps[slot-1];
                if(!s.pixels) continue;
                const int w = s.w-s.trim.left-s.trim.right;
                const int h = s.h-s.trim.top-s.trim.bottom;
                if(w<=0 || h<=0 || w>MaxSide || h>MaxSide) continue;
                const unsigned words = 8+(w*h+1)/2;
                if(device.atlasWords+words>MaxAtlas) continue;
                unsigned* dst = device.hdr->atlas+device.atlasWords;
                memcpy(dst,&filter,sizeof filter);
                dst[words-1] = 0;
                memcpy(dst+8,s.pixels,2*w*h);
                records[slot-1] = { device.atlasWords,r };
                device.atlasWords += words;
            }
        }
    }

    struct Planner : Mask
    {
        unsigned side = vsfm::particles::Side;
        bool rotated = false;
        unsigned methods = 0;
        CRect extent;

        // For a symmetric, axis-aligned affine shutter each component
        // depends on just one coordinate. Its two endpoint maxima occur
        // together at a corner. The opposite shutter half is its negative.
        // Evaluate the same double products as MotionReach/MotionSamples.
        static double Peak(double shift, double slope, double a, double b)
        {
            return (std::max)(fabs(shift+slope*a),fabs(shift+slope*b));
        }

        bool AxisReach(const MotionBox& box, int* pad) const
        {
            const double x = Peak(mMo[1][0],mMo[1][1],(box.x-box.border)/8.,
                                  (box.x+box.width+box.border)/8.)*mSh1;
            const double y = Peak(mMo[1][3],mMo[1][5],(box.y-box.border)/8.,
                                  (box.y+box.height+box.border)/8.)*mSh1;
            pad[0] = pad[2] = x>0 ? (int)ceil(min(x,2000.))+1 : 0;
            pad[1] = pad[3] = y>0 ? (int)ceil(min(y,2000.))+1 : 0;
            return x>0 || y>0;
        }

        int AxisSamples() const
        {
            const double x = (4+mOffsetX)/8., y = (4+mOffsetY)/8.;
            const double ax = Peak(mMo[1][0],mMo[1][1],x,x+mOverlayWidth-1)*mSh1;
            const double ay = Peak(mMo[1][3],mMo[1][5],y,y+mOverlayHeight-1)*mSh1;
            const double way = 2*sqrt(ax*ax+ay*ay);
            return way<.25 ? 0 : max(2,min(64,(int)ceil(way)+1));
        }

        // A rare unsupported shutter (e.g. a long trail) must not
        // disqualify tens of thousands of other stamps. Materialize only
        // that mask on CPU and append it to this frame's temporary atlas.
        bool PackImage(DynamicDrawings& owner, int slot, const Path& path,
                       const ParticleImage& image, const Motion* motion,
                       vsfm::particles::Job& job, CRect& bounds, const CRect& screen)
        {
            using namespace vsfm::particles;
            const Stamp& s = owner.stamps[slot-1];
            if(!s.pixels) return false;
            if(Pack(s,owner.records[slot-1],image,motion,job,bounds,screen)) return true;
            auto& gpu = owner.device;
            if((unsigned)InterlockedIncrement(&gpu.exceptions)>gpu.config.count/24) return false;
            ParticleImage b = image;
            if(!motion) owner.Locate(slot,b);
            else if(!Expose(s,path,*motion,b,owner)) return false;
            CRect rect(b.x,b.y,b.x+b.w,b.y+b.h);
            rect &= screen;
            if(!rect.IsRectEmpty()) bounds |= rect;
            job = {};
            const int x = b.x+b.trim.left, y = b.y+b.trim.top;
            const int w = b.w-b.trim.left-b.trim.right, h = b.h-b.trim.top-b.trim.bottom;
            if(rect.IsRectEmpty() || w<=0 || h<=0) return true;
            if(w>MaxSide || h>MaxSide || abs(x)>32767 || abs(y)>32767) return false;
            const unsigned words = 8+(w*h+1)/2;
            const unsigned offset = InterlockedExchangeAdd(&gpu.pending,words);
            if(offset+words>MaxAtlas) return false;
            memset(gpu.hdr->atlas+offset,0,8*sizeof(unsigned));
            gpu.hdr->atlas[offset+words-1] = 0;
            memcpy(gpu.hdr->atlas+offset+8,b.src,2*w*h);
            job.xy = (unsigned short)x | ((unsigned)y<<16);
            job.shape = w | (h<<8) | (b.fillOutline ? vsfm::particles::Full<<24 : 0);
            job.src = offset;
            job.color = b.color; job.outline = b.outline;
            return true;
        }

        bool Pack(const Stamp& s, const Record& record, const ParticleImage& image,
                  const Motion* motion, vsfm::particles::Job& job, CRect& bounds, const CRect& screen)
        {
            using namespace vsfm::particles;
            if(record.src==~0u) return false;
            const int w = s.w-s.trim.left-s.trim.right;
            const int h = s.h-s.trim.top-s.trim.bottom;
            const int x = (image.x>>3)+s.x, y = (image.y>>3)+s.y;
            int pad[4] = {}, margin = 0, reach = 0;
            const int r = record.radius;
            unsigned flags = image.fillOutline ? vsfm::particles::Full : 0;
            job.src = record.src;
            if(motion)
            {
                const auto& m = motion->mo;
                if(w>16 || h>16 || w+2*r+2>MaxSide || h+2*r+2>MaxSide ||
                   m[0][1]!=-m[1][1] || m[0][2]!=-m[1][2] ||
                   m[0][4]!=-m[1][4] || m[0][5]!=-m[1][5]) return false;
                const bool spin = m[1][2] || m[1][4];
                const bool axisAligned = !spin && m[0][0]==-m[1][0] && m[0][3]==-m[1][3];
                RestoreMotionBox(s.box);
                mMotionOn = FlatMotion;
                memcpy(mMo,m,sizeof(mMo));
                mSh1 = motion->half; mSh0 = -mSh1;
                const bool active = axisAligned ? AxisReach(s.box,pad) : MotionReach(pad)>0;
                mOverlayWidth = s.w+pad[0]+pad[2];
                mOverlayHeight = s.h+pad[1]+pad[3];
                mOffsetX = (s.x-pad[0])*8-(image.x&7);
                mOffsetY = (s.y-pad[1])*8-(image.y&7);
                const int left = pad[0]+s.trim.left, top = pad[1]+s.trim.top;
                if(mOverlayWidth>128 || mOverlayHeight>128) return false;
                const int cx = left*8+mOffsetX+4, cy = top*8+mOffsetY+4;
                if(abs(cx)>32767 || abs(cy)>32767) return false;
                job.center = (unsigned short)cx | ((unsigned)cy<<16);
                job.src |= (unsigned)left<<24;
                job.half = mSh1;
                double speed = 0;
                for(int k=0; k<2; ++k)
                {
                    job.move[k][0] = m[k][0]; job.move[k][2] = m[k][3];
                    job.move[k][1] = m[1][k ? 1 : 2]; job.move[k][3] = m[1][k ? 5 : 4];
                    if(!k && axisAligned) continue;
                    // The maximum absolute affine displacement occurs at
                    // a corner of the sharp rectangle.
                    const double a = m[k][0]+m[k][1]*(cx/8.)+m[k][2]*(cy/8.);
                    const double b = m[k][3]+m[k][4]*(cx/8.)+m[k][5]*(cy/8.);
                    const double sx = m[k][1]*(double)(w-1), sy = m[k][5]*(double)(h-1);
                    speed = max(speed,max(max(fabs(a),fabs(a+sx)),max(fabs(b),fabs(b+sy))));
                    if(spin)
                    {
                        const double x = a+m[k][2]*(double)(h-1), y = b+m[k][4]*(double)(w-1);
                        speed = max(speed,max(max(fabs(x),fabs(x+sx)),max(fabs(y),fabs(y+sy))));
                    }
                }
                int steps = 0;
                if(active && axisAligned && !m[1][1] && !m[1][5])
                {
                    double dx = m[1][0]*(double)mSh1, dy = m[1][3]*(double)mSh1;
                    double length = hypot(dx+dx,dy+dy);
                    if(length>=.25)
                    {
                        if(!dx || !dy)
                        {
                            // AxisExposure integrates the two edges exactly.
                            // Store the binary64 scale, avoiding shader division.
                            steps = 1;
                            flags |= Flat;
                            job.center = !dx;
                            const double scale = 1./length;
                            memcpy(job.move[0],&scale,sizeof scale);
                        }
                        else if(mOverlayWidth*mOverlayHeight>1024) steps = MotionSamples();
                        else { steps = (int)ceil(length)+1; flags |= Flat; }
                    }
                }
                else if(active) steps = axisAligned ? AxisSamples() : MotionSamples();
                if(steps>8) return false;
                // The farthest midpoint is at (steps-1)/steps of either
                // shutter half. Leave slack for float conversion at integers.
                const double furthest = steps==1 ? speed*mSh1 : steps ? speed*mSh1*(steps-1)/steps : 0;
                if(!(furthest<2.9999)) return false;
                reach = furthest<.9999 ? 1 : furthest<1.9999 ? 2 : 3;
                margin = r+reach;
                const int span = max(w,h)+2*margin;
                const int mx = (!steps || (steps==1 && job.center)) ? r : margin;
                const int my = (!steps || (steps==1 && !job.center)) ? r : margin;
                if(left<mx || top<my || left+w+mx>mOverlayWidth ||
                   top+h+my>mOverlayHeight || span>MaxSide) return false;
                if(steps) methods |= steps==1 ? 2u : (flags&Flat) ? 4u : 8u;
                rotated |= spin;
                // The small rotating shader covers ten rows, still
                // bounded to one horizontal group of eight source pixels.
                if(w>12 || h>12 || span>LargeSide) side = MaxSide;
                else if(w>8 || h>(spin ? 10 : 8) || steps>4 || span>Side || reach>1)
                    side = max(side,LargeSide);
                flags |= vsfm::particles::Motion | (s.box.wide ? Wide : 0) | (steps<<4);
            }
            extent.SetRect(x-pad[0],y-pad[1],x+s.w+pad[2],y+s.h+pad[3]);
            CRect rect = extent & screen;
            if(!rect.IsRectEmpty()) bounds |= rect;
            const int ox = x+s.trim.left-margin, oy = y+s.trim.top-margin;
            if(abs(ox)>32767 || abs(oy)>32767) return false;
            job.xy = (unsigned short)ox | ((unsigned)oy<<16);
            job.shape = w | (h<<8) | (r<<16) | (reach<<20) | (flags<<24);
            job.color = image.color; job.outline = image.outline;
            return true;
        }

        // Same stamp and eighth-pixel phase, one motion transform.
        // Only the whole-pixel translation and paint differ. Translate
        // the *unclipped* bounds in case one of the pair is off screen.
        bool Body(const ParticleImage* pair, vsfm::particles::Job* body,
                  CRect& bounds, const CRect& screen) const
        {
            using namespace vsfm::particles;
            const Job& shade = body[-1];
            if(!(shade.shape & (vsfm::particles::Motion<<24))) return false;
            const int dx = (pair[1].x>>3)-(pair[0].x>>3), dy = (pair[1].y>>3)-(pair[0].y>>3);
            const int x = (short)shade.xy+dx, y = (short)(shade.xy>>16)+dy;
            if(abs(x)>32767 || abs(y)>32767) return false;
            CRect rect = extent;
            rect.OffsetRect(dx,dy);
            rect &= screen;
            if(!rect.IsRectEmpty()) bounds |= rect;
            memcpy(body,&shade,sizeof(Job));
            body->xy = (unsigned short)x | ((unsigned)y<<16);
            constexpr unsigned full = vsfm::particles::Full<<24;
            body->shape = (shade.shape & ~full) | (pair[1].fillOutline ? full : 0);
            body->color = pair[1].color;
            body->outline = pair[1].outline;
            body->src |= ReuseShadow;
            return true;
        }
    };

    bool Stage(const SubPicDesc& spd, int hits)
    {
        using namespace vsfm::particles;
        if(device.disabled || hits<4096) return false;
        // Other lines are barriers. Select one unbroken run, leaving
        // smaller runs to the existing CPU painter in their sorted slots.
        const int used = (int)work.size();
        int begin = 0, best = 0, motion = 0;
        bool shadows = false;
        for(int j=0; j<used;)
        {
            if(!work[j].ready) { ++j; continue; }
            const int base = j, first = work[j].index;
            bool shade = false;
            int sharp = 0;
            do
            {
                shade |= work[j].hasShadow;
                sharp += work[j].projected->sharp;
                ++j;
            }
            while(j<used && work[j].ready && work[j].index==first+j-base);
            const int count = j-base;
            if(count<4096 || count*(shade ? 2 : 1)>(int)MaxJobs) continue;
            if(sharp>motion || (sharp==motion && count>best))
            {
                best = count;
                begin = base;
                motion = sharp;
                shadows = shade;
            }
        }
        if(!best) return false;
        const int first = work[begin].index;
        hits = best;
        const int moving = motion;
        const int stride = shadows ? 2 : 1;
        if(!device.Begin(spd.w,spd.h,stride*hits,stride*moving)) return false;
        UploadStamps();
        device.pending = device.atlasWords;
        framePixels.bytes = 0;
        // Leave enough independent pieces for faster cores to pick up
        // the work left by slower ones. Only the final reduction is serial.
        constexpr int blocks = 64;
        CRect areas[blocks];
        bool supported[blocks] = {}, rotated[blocks] = {};
        unsigned sides[blocks] = {};
        unsigned methods[blocks] = {};
        const int parts = min(blocks,1+hits/512);
        const CRect screen(0,0,spd.w,spd.h);
        vsfm::ParallelFor(parts,[&](int k) {
            Planner planner;
            CRect bounds(0,0,0,0);
            for(int i=hits*k/parts; i<hits*(k+1)/parts; ++i)
            {
                const Work& a = work[begin+i];
                const ParticleImage* image = &images[2*a.index];
                const Motion* motion = a.projected->sharp ? &motions[begin+i] : nullptr;
                Job* dst = device.hdr->jobs+stride*i;
                if(shadows)
                {
                    if(!a.shadow) *dst = {};
                    else if(!planner.PackImage(*this,a.shadow,*a.projected,image[0],motion,*dst,bounds,screen)) return;
                    ++dst;
                }
                if(motion && a.shadow==a.body && planner.Body(image,dst,bounds,screen)) continue;
                if(!planner.PackImage(*this,a.body,*a.projected,image[1],motion,*dst,bounds,screen)) return;
            }
            areas[k] = bounds;
            supported[k] = true;
            sides[k] = planner.side;
            rotated[k] = planner.rotated;
            methods[k] = planner.methods;
        });
        device.bounds.SetRectEmpty();
        for(int i=0; i<parts; ++i)
        {
            if(!supported[i])
            {
                device.Log("unsupported");
                // Avoid rebuilding a known unsuitable batch on every frame.
                if(device.automatic) device.current->cooldown = 12;
                return false;
            }
            device.bounds |= areas[i];
            device.config.side = max(device.config.side,sides[i]);
            if(rotated[i]) device.config.rotated = 1;
            device.variants |= methods[i];
        }
        if(device.bounds.IsRectEmpty()) return false;
        if(!device.Bin(spd.w,spd.h))
        {
            device.Log("unsupported");
            if(device.automatic) device.current->cooldown = 12;
            return false;
        }
        deviceFirst = first;
        deviceEnd = first+hits;
        deviceMoving = moving;
        deviceOffset = begin;
        return true;
    }
#endif

    bool Ready(size_t i) const
    {
#if VSFM_NATIVE_SURFACE && VSFM_LINE_MOTION
        if(i<(size_t)deviceEnd && i>=(size_t)deviceFirst) return true;
#endif
        return images[2*i+1].src!=nullptr;
    }

    template<class Fallback>
    void Draw(SubPicDesc& spd, CRect& box, size_t first, size_t end, Fallback fallback)
    {
        auto paint = [&] { DrawParticles(spd,box,&images[2*first],2*(end-first),true); };
#if VSFM_NATIVE_SURFACE && VSFM_LINE_MOTION
        if(deviceEnd && first==(size_t)deviceFirst)
        {
            DrawGlows();
            device.Draw(spd,box,[&] {
                Link(deviceMoving,deviceOffset,deviceOffset+deviceEnd-deviceFirst);
                // Match the ordinary CPU path even under frame cache pressure.
                // A missing mask returns its entire event to DrawLine.
                size_t run = first;
                for(size_t i=first; i<end; ++i)
                {
                    if(images[2*i+1].src) continue;
                    if(run<i) DrawParticles(spd,box,&images[2*run],2*(i-run),true);
                    fallback(i);
                    run = i+1;
                }
                if(run<end) DrawParticles(spd,box,&images[2*run],2*(end-run),true);
            });
            return;
        }
#endif
        paint();
    }
