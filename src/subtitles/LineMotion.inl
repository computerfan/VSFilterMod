#define VSFM_LINE_MOTION 1

// Flat line motion in output pixels. Included by RTS.cpp after the subtitle types.
static void CenterMotion(float (&motion)[2][6], CPoint p, CPoint org)
{
    const double x = (p.x - org.x) / 8., y = (p.y - org.y) / 8.;
    for(auto& a : motion)
    {
        a[0] += (float)(a[1] * x + a[2] * y);
        a[3] += (float)(a[4] * x + a[5] * y);
    }
}

static void LinearDisplacement(const Effect* e, int a, int z, int time, double frame, double open, double close,
                               double* dx, double* dy)
{
    const double scale = frame / (8. * ((double)z - a));
    const double vx = (e->param[3] - (double)e->param[1]) * scale;
    const double vy = (e->param[4] - (double)e->param[2]) * scale;
    const double t = max((double)a, min((double)z, (double)time));
    for(int i = 0; i < 2; ++i)
    {
        const double dt = (i ? max(0., close) : min(0., open)) * frame;
        const double sample = time + dt;
        const double f = dt == 0 ? 0 : sample >= a && sample <= z && t == time ? (i ? 1. : -1.)
                       : (max((double)a, min((double)z, sample)) - t) / fabs(dt);
        dx[i] = vx * f; dy[i] = vy * f;
    }
}

static void ApplyMotionRates(const STSStyle& st, const double* rate, bool anchored, double frame,
                             int i, double& x, double& y, float* m)
{
    const double a = st.fontAngleZ * CAM_PI / 180, c = cos(a), sn = sin(a);
    if(anchored)
    {
        const double u = x * c + y * sn;
        y = y * c - x * sn;
        x = u;
    }
    // Rotate the local scale rates into screen space; positive
    // ASS rotation turns counterclockwise in a y-down frame.
    const double dt = i ? frame : -frame;
    const double sx = st.fontScaleX > 0 ? rate[1] * dt / st.fontScaleX : 0;
    const double sy = st.fontScaleY > 0 ? rate[2] * dt / st.fontScaleY : 0;
    const double spin = rate[0] * dt * CAM_PI / 180;
    auto coeff = [](double v) { return (float)max(-8., min(8., v)); };
    m[1] = coeff(c*c*sx + sn*sn*sy);
    m[2] = coeff(sn*c*(sy-sx) + spin);
    m[4] = coeff(sn*c*(sy-sx) - spin);
    m[5] = coeff(sn*sn*sx + c*c*sy);
}
