// Optional native adapter for hosts which already speak CSRI.
// Keep these entry points independent of the Windows filter's COM lifetime.
#include "CsriInternal.h"
#include "../subtitles/Limits.h"
#include <algorithm>
#include <climits>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <memory>
#include <mutex>
#include <vector>

#define CSRIAPI VMOD_API
#define CSRI_OWN_HANDLES
struct csri_inst;
struct csri_rend {};
#include "../vsfilter/csri.h"
#include "../vsfilter/csri/stream.h"

struct csri_inst
{
    std::mutex lock;
    Vmod* ctx = vmod_create();
    csri_fmt fmt{};
    double seen = 0;
    std::vector<unsigned char> rows;
    ~csri_inst() { vmod_destroy(ctx); }
};

namespace {
csri_rend renderer;
csri_info info = {"libass_vmod", vmod_version(), "libass-vmod", "VSFilterMod contributors",
                  "VSFilterMod and libass contributors"};

bool timestamp(double seconds)
{
    return std::isfinite(seconds) && seconds*1000 >= INT_MIN && seconds*1000 <= INT_MAX;
}

csri_inst* openScript(csri_rend* r, const void* data, size_t length, const char* filename)
{
    if(r != &renderer || !data || !length || length>INT_MAX) return nullptr;
    try
    {
        auto s=std::make_unique<csri_inst>();
        if(!s->ctx || vmod_load_auto(s->ctx,data,length) || !vmod::configureCsri(s->ctx,filename)) return nullptr;
        return s.release();
    }
    catch(...) { return nullptr; }
}

csri_inst* openMemory(csri_rend* r, const void* data, size_t length, csri_openflag*)
{
    return openScript(r,data,length,nullptr);
}

void push(csri_inst* s, const void* data, size_t length, double from, double to)
{
    if(!s || !timestamp(from) || !timestamp(to)) return;
    try
    {
        std::lock_guard<std::mutex> hold(s->lock);
        vmod_push(s->ctx,data,length,(int)floor(from*1000+.5),(int)floor(to*1000+.5));
    }
    catch(...) {}
}

void discard(csri_inst* s, int all)
{
    if(!s) return;
    try
    {
        std::lock_guard<std::mutex> hold(s->lock);
        if(all)
        {
            vmod_discard(s->ctx,-1);
            s->seen=0;
        }
        else if(s->seen>0)
            vmod_discard(s->ctx,(int)ceil(s->seen*1000)-1);
    }
    catch(...) {}
}

csri_stream_ext stream = {openMemory, push, discard};
} // namespace

extern "C" {
csri_rend* csri_renderer_default() { return &renderer; }
csri_rend* csri_renderer_next(csri_rend*) { return nullptr; }
csri_info* csri_renderer_info(csri_rend* r) { return r==&renderer ? &info : nullptr; }

csri_rend* csri_renderer_byname(const char* name, const char* specific)
{
    if(!name || (specific && strcmp(specific,info.specific))) return nullptr;
    return !strcmp(name,info.name) || !strcmp(name,"libass-vmod") || !strcmp(name,"libass-vmod_textsub")
        ? &renderer : nullptr;
}

csri_rend* csri_renderer_byext(unsigned count, csri_ext_id* ext)
{
    for(unsigned i=0; i<count; ++i)
        if(!ext || !ext[i] || strcmp(ext[i],CSRI_EXT_STREAM_ASS)) return nullptr;
    return &renderer;
}

void* csri_query_ext(csri_rend* r, csri_ext_id name)
{
    return r==&renderer && name && !strcmp(name,CSRI_EXT_STREAM_ASS) ? &stream : nullptr;
}

csri_inst* csri_open_mem(csri_rend* r, const void* data, size_t length, csri_openflag* flags)
{
    return openMemory(r,data,length,flags);
}

csri_inst* csri_open_file(csri_rend* r, const char* name, csri_openflag*)
{
    if(r!=&renderer || !name) return nullptr;
    try
    {
        std::ifstream file(std::filesystem::u8path(name),std::ios::binary | std::ios::ate);
        const std::streamoff n=file.tellg();
        if(n<=0 || n>INT_MAX) return nullptr;
        std::vector<char> data(static_cast<size_t>(n));
        if(!file.seekg(0).read(data.data(),n)) return nullptr;
        return openScript(r,data.data(),data.size(),name);
    }
    catch(...) { return nullptr; }
}

void csri_close(csri_inst* s) { delete s; }

int csri_request_fmt(csri_inst* s, const csri_fmt* f)
{
    if(!s || !f || !f->width || !f->height || f->width>vsfm::kMostWide || f->height>vsfm::kMostHigh ||
       double(f->width)*f->height>vsfm::kMostPixels ||
       (f->pixfmt!=CSRI_F_BGR_ && f->pixfmt!=CSRI_F_RGB_ && f->pixfmt!=CSRI_F_BGRA)) return -1;
    try
    {
        std::lock_guard<std::mutex> hold(s->lock);
        s->fmt=*f;
        return 0;
    }
    catch(...) { return -1; }
}

void csri_render(csri_inst* s, csri_frame* frame, double time)
{
    if(!s || !frame || !frame->planes[0] || !timestamp(time)) return;
    try
    {
        std::lock_guard<std::mutex> hold(s->lock);
        const int w=s->fmt.width, h=s->fmt.height;
        const ptrdiff_t stride=frame->strides[0];
        if(!w || !h || frame->pixfmt!=s->fmt.pixfmt || stride>INT_MAX || stride< -INT_MAX ||
           std::abs(stride)<4*w || uint64_t(std::abs(stride))*(h-1)+4*w>PTRDIFF_MAX) return;
        s->seen=std::max(s->seen,time);
        const bool alpha=frame->pixfmt==CSRI_F_BGRA;
        const int format=alpha ? VMOD_BGRA_PREMULTIPLIED :
                         frame->pixfmt==CSRI_F_RGB_ ? VMOD_RGBA : VMOD_BGRA;
        unsigned char* p=frame->planes[0];
        int pitch=(int)stride;
        if(stride<0)
        {
            pitch=w*4;
            s->rows.resize(size_t(pitch)*h);
            if(!alpha) for(int y=0;y<h;++y)
                memcpy(s->rows.data()+size_t(pitch)*y,p+stride*y,pitch);
            p=s->rows.data();
        }
        // Match csriapi.cpp even when a decimal start time such as
        // 1.001 seconds is represented a fraction of a tick too early.
        const double ms=std::llround(time*10000000.0)/10000.0;
        if(vmod_render(s->ctx,ms,p,size_t(pitch)*(h-1)+w*4,w,h,pitch,format,
                       alpha ? VMOD_OVERLAY : VMOD_ON_VIDEO,nullptr)) return;
        // VSFilterMod CSRI subpictures use premultiplied BGR with inverse opacity.
        if(stride<0) for(int y=0;y<h;++y)
            memcpy(frame->planes[0]+stride*y,p+size_t(pitch)*y,4*w);
    }
    catch(...) {}
}
} // extern "C"
