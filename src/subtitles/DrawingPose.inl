    // For a fixed corner alignment with no explicit origin the pivot is
    // always relative to the drawing. Project once at (0,0) this frame.
    // Translation is exact integer addition in eighths of a pixel. The
    // non-moving and moving cases still have different raster cache keys.
    struct FramePose
    {
        Projection shape[2];
        ParticleImage shadow, ink;
        Motion bias;
        bool ready, hasShadow;

        bool Prepare(const DrawingProgram& p, Source& s, Placement v, int t, double frame)
        {
            const int align = v.align ? v.align : s.base.scrAlignment;
            // A centre alignment can truncate differently on opposite
            // sides of zero when the width or height is odd.
            if(align != 1 && align != 3 && align != 7 && align != 9) return false;
            for(auto& x : v.move) x = 0;
            Projector projector(s);
            Projection* next = shape;
            Work w = {};
            shadow = ink = {};
            bias = {};
            if(!projector.Project(p,s,v,t,next,shadow,ink,w,bias,frame)) return false;
            hasShadow = w.hasShadow;
            shape[1] = shape[0];
            shape[1].sharp = true;
            return true;
        }

        bool Place(const DrawingProgram& p, const Source& s, const Placement& v, int t,
                   ParticleImage& shade, ParticleImage& body, Work& item, Motion& motion, double frame)
        {
            Effect e;
            v.SetMove(e,s.sx,s.sy);
            const int time = t-p.start;
            const CPoint pos = MovePoint(e,time,p.delay);
            shade = shadow;
            body = ink;
            if(pos.x < -1000000 || pos.x > 1000000 || pos.y < -1000000 || pos.y > 1000000) return false;
            item.projected = shape;
            item.hasShadow = hasShadow;
            body.x += pos.x; body.y += pos.y;
            if(p.literal & 1) body.color = (ink.color & 0xff000000u) | revcolor(v.colors[0]);
            if((p.literal & 4) && shape->outline)
                body.outline = (ink.outline & 0xff000000u) | revcolor(v.colors[2]);
            if(hasShadow)
            {
                shade.x += pos.x; shade.y += pos.y;
                if(p.literal & 8)
                {
                    DWORD& color = shape->outline ? shade.outline : shade.color;
                    color = (color & 0xff000000u) | revcolor(v.colors[3]);
                }
            }
            if(v.shutter > 0)
            {
                motion = bias;
                double dx[2] = {}, dy[2] = {}, speed = 0;
                Motion::Travel(e,v.shutter,time,p.delay,frame,dx,dy);
                // Motion::Set clamps and rounds the translation before
                // adding the local pivot correction from CenterMotion.
                for(int i = 0; i < 2; ++i)
                {
                    const float x = Motion::Limit(dx[i]), y = Motion::Limit(dy[i]);
                    motion.mo[i][0] += x;
                    motion.mo[i][3] += y;
                    speed = max(speed,max(fabs(x),fabs(y)));
                }
                if(!shape->sharp && speed*motion.half >= .0625) item.projected = shape+1;
            }
            return true;
        }
    };
    std::vector<FramePose> poses;
