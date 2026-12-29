#pragma once

#include "Parallel.h"
#ifdef VMOD_WEB_HELPERS
#include "../libass-vmod/platform/WebPool.h"
#endif

// Only dispatch independent geometry and pixel ranges here. In particular
// a helper must not read the subtitle cache or call a browser GPU API.
namespace vsfm
{
    template<class F> void DrawingJobs(int count, F f)
    {
#ifdef VMOD_WEB_HELPERS
        if(count > 1) WebWorkers().For(count,f);
        else if(count == 1) f(0);
#else
        ParallelFor(count,f);
#endif
    }

    template<class F> void DrawingRows(int n, int width, F f, int band, int minimum)
    {
#ifdef VMOD_WEB_HELPERS
        WebRows(n,width,f,band,minimum);
#else
        ParallelRows(n,width,f,band,minimum);
#endif
    }
}
