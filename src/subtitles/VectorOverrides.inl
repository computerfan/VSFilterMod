struct VectorCursor
{
    LPCWSTR p;
    bool Take(wchar_t c)
    {
        if(*p != c) return false;
        ++p;
        return true;
    }
    bool Take(LPCWSTR token)
    {
        LPCWSTR q = p;
        while(*token) if(*q++ != *token++) return false;
        p = q;
        return true;
    }
    bool Number(int& v)
    {
        bool neg = Take('-');
        if(*p < '0' || *p > '9') return false;
        v = 0;
        do
        {
            if(v > 999999) return false;
            v = v * 10 + *p++ - '0';
        } while(*p >= '0' && *p <= '9');
        if(neg) v = -v;
        return true;
    }
    bool List(int* a, int n)
    {
        for(int i = 0; i < n; ++i)
            if((i && !Take(',')) || !Number(a[i])) return false;
        return true;
    }
    bool Hex(int& v, int digits, bool bare = false)
    {
        const bool wrapped = Take(L"&H");
        if(!wrapped && !bare) return false;
        v = 0;
        while(digits--)
        {
            const int d = *p++;
            if(d >= '0' && d <= '9') v = v*16 + d-'0';
            else if(d >= 'A' && d <= 'F') v = v*16 + d-'A'+10;
            else return false;
        }
        return !wrapped || Take('&');
    }
};

// Placement stays local to each event even when several drawings
// share the same sequence of style changes.
struct VectorPlacement
{
    int align = 0;
    double move[4] = {}, origin[2] = {};
    int times[2] = {-1,-1}, fade[2] = {};
    int shutter = -1;
    bool anchored = false, fading = false, geometry = false;

    void SetMove(Effect& e, double sx, double sy) const
    {
        e.param[0] = 0;
        for(int i = 0; i < 4; ++i)
            e.param[i+1] = (int)((i%2 ? sy : sx)*move[i]*8);
        e.t[0] = times[0]; e.t[1] = times[1];
    }

    void SetFade(Effect& e) const
    {
        e.param[0] = e.param[2] = 255;
        e.param[1] = 0;
        e.t[0] = e.t[3] = -1;
        e.t[1] = fade[0]; e.t[2] = fade[1];
    }
};

// A single moving drawing with changing geometry cannot use the fixed
// particle atlas. Read literal overrides without polluting the shared block
// cache with thousands of unique sets of coordinates. Validate the whole
// prefix before changing any subtitle, parser or style state.
struct VectorOverrides : VectorCursor, VectorPlacement
{
    enum Kind { ScaleX, ScaleY, Scale, Blur, Border, Shadow, Colour, Alpha, Rotation, Begin, End };
    struct Op { Kind kind; int index; double value; };
    Op ops[32];
    int count = 0;
    bool moving = false, drawing = false;

    bool Real(double& v, bool integerPart = false)
    {
        LPCWSTR start = p;
        int n;
        if(!Number(n)) return false;
        v = n;
        if(Take('.'))
        {
            if(*p < '0' || *p > '9') return false;
            while(*p >= '0' && *p <= '9') ++p;
            if(!integerPart)
            {
                wchar_t* stop;
                v = wcstod(start,&stop);
                if(stop != p) return false;
            }
        }
        return true;
    }

    bool Read(LPCWSTR text, bool batch = false)
    {
        p = text;
        shutter = -1;
        count = align = 0;
        times[0] = times[1] = -1;
        moving = anchored = fading = drawing = geometry = false;
        bool nested = false;
        if(!Take('{')) return false;
        while(count < _countof(ops))
        {
            if(nested && Take(')'))
            {
                ops[count++] = {End,0,0};
                nested = false;
                continue;
            }
            if(!nested && Take('}'))
            {
                if(Take('{')) continue;
                return moving && (geometry || (batch && shutter>0)) && drawing && *p == 'm' && p[1] == ' ' &&
                       !wcspbrk(p,L"{<\\");
            }
            if(!Take('\\')) return false;
            if(!nested && !moving && Take(L"move("))
            {
                for(int i = 0; i < 4; ++i)
                    if((i && !Take(',')) || !Real(move[i])) return false;
                if(Take(','))
                {
                    // The ordinary parser reads move times with wcstol.
                    double a,b;
                    if(!Real(a,true) || !Take(',') || !Real(b,true)) return false;
                    times[0] = (int)a; times[1] = (int)b;
                }
                if(!Take(')')) return false;
                moving = true;
            }
            else if(VSFM_LINE_MOTION && batch && !nested && shutter < 0 && Take(L"motionblur("))
            {
                if(!Number(shutter) || shutter < 0 || shutter > 720 || !Take(')')) return false;
            }
            else if(batch && !nested && !moving && Take(L"pos("))
            {
                if(!Real(move[0]) || !Take(',') || !Real(move[1]) || !Take(')')) return false;
                move[2] = move[0]; move[3] = move[1];
                times[0] = times[1] = 0;
                moving = true;
            }
            else if(batch && !nested && !align && Take(L"an"))
            {
                if(*p < '1' || *p > '9') return false;
                align = *p++ - '0';
            }
            else if(!nested && !anchored && Take(L"org("))
            {
                if(!Real(origin[0]) || !Take(',') || !Real(origin[1]) || !Take(')')) return false;
                anchored = true;
            }
            else if(!nested && !fading && Take(L"fad("))
            {
                if(!List(fade,2) || !Take(')') || fade[0] < 0 || fade[1] < 0) return false;
                fading = true;
            }
            else if(!nested && !drawing && Take(L"p1")) drawing = true;
            else if(!nested && Take(L"t("))
            {
                if(batch && *p == '\\')
                {
                    ops[count++] = {Begin,0,0};
                    nested = true;
                    continue;
                }
                double a,b;
                if(!Real(a) || !Take(',') || !Real(b) || !Take(',') || *p != '\\' || a < 0 || (int)b <= (int)a)
                    return false;
                ops[count++] = {Begin,(int)a,b};
                nested = true;
            }
            else if(batch && Take(L"alpha"))
            {
                int v;
                if(!Hex(v,2,true)) return false;
                ops[count++] = {Alpha,-1,(double)v};
            }
            else if(*p == 'c' || (*p >= '1' && *p <= '4'))
            {
                int i = *p == 'c' ? 0 : *p++ - '1';
                bool alpha = Take('a');
                int v;
                if((!alpha && !Take('c')) || !Hex(v,alpha ? 2 : 6,batch)) return false;
                ops[count++] = {alpha ? Alpha : Colour,i,(double)v};
            }
            else
            {
                Kind k;
                if(Take(L"fscx")) k = ScaleX;
                else if(Take(L"fscy")) k = ScaleY;
                else if(Take(L"fsc")) k = Scale;
                else if(batch && !nested && Take(L"fs"))
                {
                    // A validated, positioned \p1 path takes its metrics
                    // from its points. Keep relative or animated sizes,
                    // extra text and unpositioned lines on the full parser.
                    double size;
                    if(!Real(size) || size <= 0) return false;
                    continue;
                }
                else if(Take(L"blur")) k = Blur;
                else if(Take(L"bord")) k = Border;
                else if(Take(L"shad")) k = Shadow;
                else if(batch && (Take(L"frz") || Take(L"fr"))) k = Rotation;
                else return false;
                double v;
                if(!Real(v) || (k != Rotation && v < 0)) return false;
                if(nested) geometry = true;
                ops[count++] = {k,0,v};
            }
        }
        return false;
    }

    void Effects(CSubtitle* sub) const
    {
        Effect* e = sub->m_effects[EF_MOVE] = DNew Effect;
        SetMove(*e,sub->m_scalex,sub->m_scaley);
        if(anchored)
        {
            e = sub->m_effects[EF_ORG] = DNew Effect;
            e->param[0] = e->param[2] = (int)(sub->m_scalex*origin[0]*8);
            e->param[1] = e->param[3] = (int)(sub->m_scaley*origin[1]*8);
            e->t[0] = e->t[1] = -1;
            sub->stableUntil = -1; // moving relative to a fixed pivot
        }
        if(fading)
        {
            e = sub->m_effects[EF_FADE] = DNew Effect;
            SetFade(*e);
        }
        sub->m_fAnimated = true;
    }

    void Apply(STSStyle& st, int time, int delay, CSubtitle* sub, double* rates = nullptr) const
    {
        // Only linear transforms with positive durations are accepted.
        // CalcAnimation keeps the target when the two values differ by < 0.0001.
        MOD_GRADIENT& g = st.mod_grad;
        bool animate = false;
        int start = 0, end = 0;
        double u = 0;
        auto value = [&](double dst, double src)
        {
            if(!animate || fabs(dst-src) < 0.0001 || time >= end) return dst;
            if(time < start) return src;
            return vsfm::Bounded((1-u)*src + u*dst);
        };
        for(int j = 0; j < count; ++j)
        {
            const auto& op = ops[j];
            const int i = op.index;
            // Linear case of AnimationRate. Preserve the derivative of
            // earlier transforms until this one starts.
            auto track = [&](int axis, double x)
            {
                if(!rates) return;
                if(!animate || time >= end) rates[axis] = 0;
                else if(time >= start) rates[axis] = (1-u)*rates[axis] + (op.value-x)/(end-start);
            };
            auto apply = [&](double& x)
            {
                const double next = value(op.value,x);
                x = next < 0 ? 0 : next;
            };
            switch(op.kind)
            {
            case VectorOverrides::Begin:
                start = i; end = op.value ? (int)op.value : delay;
                if(sub) sub->NoteTransform(time,start,end);
                u = (double)(time-start)/(end-start);
                animate = true;
                break;
            case VectorOverrides::End: animate = false; break;
            case VectorOverrides::ScaleX: track(1,st.fontScaleX); apply(st.fontScaleX); break;
            case VectorOverrides::ScaleY: track(2,st.fontScaleY); apply(st.fontScaleY); break;
            case VectorOverrides::Scale:
                track(1,st.fontScaleX); track(2,st.fontScaleY);
                apply(st.fontScaleX); apply(st.fontScaleY); break;
            case VectorOverrides::Blur: apply(st.fGaussianBlurX); apply(st.fGaussianBlurY); break;
            case VectorOverrides::Border: apply(st.outlineWidthX); apply(st.outlineWidthY); break;
            case VectorOverrides::Shadow: apply(st.shadowDepthX); apply(st.shadowDepthY); break;
            case VectorOverrides::Rotation:
                track(0,st.fontAngleZ); st.fontAngleZ = value(op.value,st.fontAngleZ); break;
            case VectorOverrides::Colour:
            {
                auto channel = [&](int mask) {
                    return (int)value((int)op.value & mask, st.colors[i] & mask) & mask;
                };
                st.colors[i] = channel(255) | channel(0xff00) | channel(0xff0000);
                if(!sub) break; // batches have no gradient or bitmap state
                g.colors[i] = st.colors[i];
                if(!animate) for(int k = 0; k < 4; ++k)
                {
                    g.vhdr[i][k] = 0;
                    g.color[i][k] = revcolor(st.colors[i]);
                }
                break;
            }
            case VectorOverrides::Alpha:
                for(int k = i < 0 ? 0 : i; k < (i < 0 ? 4 : i+1); ++k)
                {
                    st.alpha[k] = (BYTE)value(op.value,st.alpha[k]);
                    if(!sub) continue;
                    g.alphas[k] = st.alpha[k];
                    if(!animate) for(int c = 0; c < 4; ++c) g.alpha[k][c] = st.alpha[k];
                }
                break;
            }
        }
    }
};

int CRenderedTextSubtitle::ReadMovingDrawing(CSubtitle* sub, const CStringW& str, STSStyle& st)
{
    if(str.GetLength() > 1024 || str.IsEmpty() || str[0] != L'{' || str.Find(L"\\p1") < 0 || str.Find(L"\\t(") < 0 ||
       sub->m_scalex > 16 || sub->m_scaley > 16) return 0;
    MOD_GRADIENT& g = st.mod_grad;
    for(int i = 0; i < 4; ++i) if(g.mode[i]) return 0;
    VectorOverrides v;
    if(!v.Read(str)) return 0;
    v.Effects(sub);
    m_nPolygon = 1;
    v.Apply(st,m_time,m_delay,sub);
    return (int)(v.p - (LPCWSTR)str);
}
