#include "../subtitles/stdafx.h"
#include "../subtitles/RTS.h"
#include "../subtitles/Refused.h"
#ifdef __EMSCRIPTEN__
#include "../subtitles/MadeTags.h"
#include "platform/WebTiles.h"
#include <wasm_simd128.h>
#include <emscripten.h>
// Presentation is an internal protocol. An older module or a borrowed
// region must never receive a packet it cannot interpret.
EM_JS(int, web_mask_caps, (), {
    const p=Module['vmodPresenter'];
    if(!p?.webgpu || p.maskStream!==1 || p.error) return 0;
    return Module['vmodGpu']?.webgpu && p.strokePipeline ? 3 : 1;
});
#endif
#include "libass-vmod.h"
#include "platform/FramePixels.h"
#if defined(__EMSCRIPTEN__) || defined(VMOD_FRAME_AVX2)
#define VMOD_FRAME_ROWS
#include "../subtitles/DrawingJobs.h"
#endif
#ifdef VMOD_FRAME_AVX2
#include "../subtitles/SeparableFilter.h"
#include <atomic>
#endif
#ifdef VMOD_CSRI
#include "CsriInternal.h"
#ifdef _M_X64
#include "../subtitles/OverlayMix.h"
#endif
#endif
#include "Utf8.h"
#include "Encoding.h"
#include <ft2build.h>
#include FT_FREETYPE_H

struct Vmod
{
    using Attachment = CSimpleTextSubtitle::Attachment;
    std::unique_ptr<CRenderedTextSubtitle> script;
    std::shared_ptr<vmod::Gpu> gpu;
#ifdef VMOD_NATIVE_REGION
    // Keep a returned mapping valid across track and device replacement.
    std::shared_ptr<vmod::Gpu> regionDevice;
#endif
    std::vector<Attachment> fonts, pictures;
    std::vector<uint32_t> frame;
#ifdef VMOD_FRAME_ROWS
    // For overlapping copies, a bounded output lets workers convert rows
    // straight into the packed image without a serial compaction step.
    std::unique_ptr<uint32_t[]> output;
    size_t outputCapacity = 0;
#endif
#ifdef __EMSCRIPTEN__
    bool packedOnly = false;
#endif
    bool separate = false; // no packed prefix in the working surface
    int packedWidth = 0;
    CRect packedBounds{0,0,0,0};
    // A JS view of the packed result is writable. Keep a private copy
    // for repeated literal subtitles so callers cannot poison later frames.
    std::vector<uint32_t> literal;
    int from = 0, until = 0, literalFormat = -1;
#ifdef __EMSCRIPTEN__
    // A private coverage packet can leave a literal on screen, but
    // never contains public RGBA pixels. Only the worker may repeat it.
    static constexpr int DisplayedLiteral = -2;
#endif
    std::string family, warning;  // empty means the application left fallback selection to the host
    double fps = 0;
    float hdr = 0;
    bool csri = false;

    double videoFps() const
    {
        return fps>0 ? fps : script->m_dVideoFPS>0 ? script->m_dVideoFPS : 25.0;
    }

    bool hasLiteral(int time, int format) const
    {
        return literalFormat==format && time>=from && time<until;
    }

    void rememberLiteral(int time, int format, const uint32_t* pixels)
    {
        const size_t n=size_t(packedBounds.Width())*packedBounds.Height();
        if(!n || n>1024*1024 || !script->m_fixedEvents || script->m_mode!=TIME ||
           script->m_read || hdr!=0) return;
        const auto* active=script->SearchSubs(time,videoFps());
        if(!active || !active->subs.GetCount()) return;
        try
        {
            for(size_t i=0; i<active->subs.GetCount(); ++i)
            {
                const int index=active->subs[i];
                const auto& line=script->GetAt(index);
                if(!line.fUnicode || !line.effect.IsEmpty() || line.str.Find(L'{')>=0 ||
                   line.str.Find(L'<')>=0) return;
                const auto* style=script->GetStyle(index);
                if(!style || style->mod_jitter.enabled || style->mod_rand.X || style->mod_rand.Y ||
                   style->mod_rand.Z || style->mod_blendMode!=BLEND_NORMAL) return;
                const auto& g=style->mod_grad;
                if(g.made || g.maskOn || g.raysK || g.mode[0] || g.mode[1] || g.mode[2] || g.mode[3]) return;
            }
            if(pixels) literal.assign(pixels,pixels+n);
            from=active->start;
            until=active->end;
            literalFormat=format;
        }
        catch(const std::bad_alloc&) {} // the uncached output is complete
    }
};

#ifdef VMOD_CSRI
bool vmod::configureCsri(Vmod* ctx, const char* scriptPath)
{
    auto& sub=*ctx->script;
    if(scriptPath)
    {
        std::wstring path;
        if(!vsfm::FromUtf8(scriptPath,strlen(scriptPath),path)) return false;
        sub.m_path=path.c_str();
    }
    ctx->csri=true;
    ctx->gpu=hostGpu();
    if(ctx->gpu) sub.SetGpu(ctx->gpu);
    const char* local=std::getenv("LIBASS_VMOD_LOCAL_IMAGES");
    sub.m_fileImages=!local || strcmp(local,"0");
    return true;
}
#endif

namespace {

template<class F> int checked(Vmod* ctx, F call) noexcept
{
    if(!ctx) return VMOD_INVALID;
    try { return call(); }
    catch(const std::bad_alloc&) { return VMOD_NO_MEMORY; }
    catch(...) { return VMOD_BAD_SCRIPT; }
}

template<class F> int change(Vmod* ctx, F call) noexcept
{
    if(ctx) ctx->literalFormat=-1;
    return checked(ctx,call);
}

bool input(const void* data, size_t bytes)
{
    return data && bytes && bytes <= INT_MAX;
}

bool nameOk(const char* name)
{
    std::wstring s;
    return name && *name && strlen(name) <= 4096 && vsfm::FromUtf8(name,strlen(name),s);
}

Vmod::Attachment copyAttachment(const char* name, const void* data, size_t bytes)
{
    const auto p = static_cast<const BYTE*>(data);
    return {name, std::make_shared<std::vector<BYTE>>(p,p+bytes)};
}

bool addPicture(CRenderedTextSubtitle& sub, const Vmod::Attachment& picture)
{
    MOD_PNGIMAGE image;
    const CString name = CA2T(picture.first.c_str());
    if(!image.initImage(picture.second->data(),picture.second->size(),name,sub.PictureRoom())) return false;
    sub.KeepImage(image);
    return true;
}

bool fontOk(const void* data, size_t bytes)
{
    FT_Library ft;
    if(FT_Init_FreeType(&ft)) return false;
    FT_Face face;
    const bool ok = !FT_New_Memory_Face(ft,static_cast<const FT_Byte*>(data),(FT_Long)bytes,0,&face);
    if(ok) FT_Done_Face(face);
    FT_Done_FreeType(ft);
    return ok;
}

int fieldNumber(const CStringW& s)
{
    if(s.IsEmpty()) return 0;
    wchar_t* end;
    const long long n = wcstoll(s,&end,10);
    if(*end || n<INT_MIN || n>INT_MAX) throw std::invalid_argument("packet");
    return (int)n;
}

uint32_t swapRB(uint32_t x)
{
    return (x & 0xff00ff00u) | ((x & 0xffu)<<16) | ((x>>16)&0xffu);
}

#ifdef __EMSCRIPTEN__
v128_t swapChannels(v128_t v)
{
    return wasm_i8x16_shuffle(v, v, 2,1,0,3, 6,5,4,7, 10,9,8,11, 14,13,12,15);
}
#endif

void clearSurface(uint32_t* dst, int width, int height, int pitch)
{
    auto clear = [&](int first, int last) {
        if(width == pitch)
            std::fill_n(dst+size_t(first)*pitch,size_t(last-first)*width,0xff000000u);
        else
            for(int y=first; y<last; ++y) std::fill_n(dst+size_t(y)*pitch,width,0xff000000u);
    };
#ifdef VMOD_FRAME_ROWS
    vsfm::DrawingRows(height,width,clear,48,256*1024);
#else
    clear(0,height);
#endif
}

// The previous overlay render changed its subtitle rectangle and, unless
// it used a separate output, the packed prefix. Everything else is clear.
void clearPacked(std::vector<uint32_t>& frame, int width, const CRect& r, bool separate)
{
    if(r.IsRectEmpty()) return;
    if(separate)
        return clearSurface(frame.data()+size_t(r.top)*width+r.left,r.Width(),r.Height(),width);
    const size_t packed = size_t(r.Width())*r.Height();
    const uint32_t transparent = 0xff000000u;
    if(packed >= frame.size()/2)
        return clearSurface(frame.data(),width,int(frame.size()/width),width);
    std::fill_n(frame.data(),packed,transparent);
    for(int y=r.top; y<r.bottom; ++y)
    {
        const size_t row = size_t(y)*width;
        if(row+r.right > packed)
            std::fill(frame.data()+(std::max)(packed,row+r.left),frame.data()+row+r.right,transparent);
    }
}

#ifdef VMOD_FRAME_AVX2
#ifdef VMOD_CSRI
// Compositing onto video requires an initial alpha of 255 even when the
// caller supplied zero. Only use the in-place path if every byte qualifies.
bool opaqueFrame(const BYTE* src, int w, int h)
{
    if(!vsfm::HasAVX2() || src[3]!=255 || src[4*size_t(w)*h-1]!=255) return false;
    std::atomic<bool> opaque{true};
    vsfm::ParallelRows(h,w,[&](int first,int last) {
        if(opaque.load(std::memory_order_relaxed) &&
           !vmod::opaqueAVX2(src+size_t(first)*w*4,size_t(last-first)*w))
            opaque.store(false,std::memory_order_relaxed);
    },64,512*1024);
    return opaque.load(std::memory_order_relaxed);
}
#endif

void convertFrame(BYTE* dst, int outPitch, const BYTE* src, int inPitch, int w, int h,
                  bool rgba, bool video, bool straight, bool csri)
{
    // Packed regions can overlap their input and are passed one row at a
    // time. Other destinations are separate, so bands are independent.
    vsfm::ParallelRows(h,w,[&](int first,int last) {
        vmod::convertAVX2(dst+size_t(first)*outPitch,outPitch,src+size_t(first)*inPitch,inPitch,
                          w,last-first,rgba,video,straight,csri);
    },64,1024*1024);
}
#endif

void beginFrame(uint32_t* dst, const BYTE* src, int w, int h, int pitch, bool rgba, bool video, bool csri)
{
    if(!video)
    {
        clearSurface(dst,w,h,w);
        return;
    }
#ifdef VMOD_FRAME_AVX2
    if(vsfm::HasAVX2())
        return convertFrame(reinterpret_cast<BYTE*>(dst),4*w,src,pitch,w,h,rgba,true,false,csri);
#endif
    for(int y=0; y<h; ++y)
    {
        const BYTE* row = src + (size_t)pitch*y;
        int x=0;
#ifdef __EMSCRIPTEN__
        const v128_t alpha = wasm_i32x4_splat(csri ? 0 : 0xff000000u);
        for(; x+4<=w; x+=4, dst+=4)
        {
            const v128_t v = wasm_v128_load(row+4*x);
            wasm_v128_store(dst,wasm_v128_or(rgba ? swapChannels(v) : v,alpha));
        }
#endif
        for(; x<w; ++x)
        {
            uint32_t v;
            memcpy(&v,row+4*x,4);
            *dst++ = (rgba ? swapRB(v) : v) | (csri ? 0 : 0xff000000u);
        }
    }
}

void endFrame(BYTE* dst, const uint32_t* src, int w, int h, int pitch, bool rgba, bool video, bool straight, bool csri)
{
#ifdef VMOD_FRAME_AVX2
    if(vsfm::HasAVX2())
        return convertFrame(dst,pitch,reinterpret_cast<const BYTE*>(src),4*w,w,h,rgba,video,straight,csri);
#endif
    const auto pixel = [=](BYTE* to, uint32_t v) {
        // In the shared painter a high byte of 255 means transparent.
        const uint32_t a = csri ? v>>24 : video ? 255 : 255 - (v>>24);
        if(!csri && straight && a>0 && a<255)
        {
            const uint32_t scale = vmod::straightChannel.scale[a];
            auto channel = [scale,v](int shift) {
                return std::min(255u,((((v>>shift)&255u)*scale)+32768)>>16)<<shift;
            };
            v = channel(0) | channel(8) | channel(16);
        }
        v = (v & 0xffffffu) | (a<<24);
        if(rgba) v=swapRB(v);
        memcpy(to,&v,4);
    };
    for(int y=0; y<h; ++y)
    {
        BYTE* row = dst + (size_t)pitch*y;
        int x=0;
#ifdef __EMSCRIPTEN__
        const v128_t mask = wasm_i32x4_splat(0xff000000u);
        // Most of a transparent layer is clear or solid. Reserve the
        // integer unpremultiplication below for partial coverage only.
        for(; x+4<=w; x+=4, src+=4)
        {
            v128_t v = wasm_v128_load(src);
            if(!csri && !video && straight)
            {
                // Adding one wraps inverse alpha 255 to zero. Only
                // intermediate levels then have any of the top seven bits.
                const auto a = wasm_i32x4_add(v,wasm_i32x4_splat(0x01000000));
                if(wasm_v128_any_true(wasm_u32x4_shr(a,25))) v = vmod::StraightPixels(v,src);
            }
            if(!csri) v = video ? wasm_v128_or(v,mask) : wasm_v128_xor(v,mask);
            wasm_v128_store(row+4*x,rgba ? swapChannels(v) : v);
        }
#endif
        for(; x<w; ++x) pixel(row+4*x,*src++);
    }
}

#ifdef __EMSCRIPTEN__
// Groups, particles and video readers can require a real working
// surface. Compact its completed pixels only for private presentation.
// Check the exact bytes of every omitted tile, including alpha.
bool packWorkingTiles(uint32_t* frame, int w, int h)
{
    using namespace vmod::tiles;
    if(!supported(w,h) || h>MaxWidth) return false;
    const Layout layout(w,h);
    const int cols=w/W, rows=h/H, band=w*H;
    const uint32_t base=frame[0];
    // At most 128 tiles per band. No second pixel buffer is needed.
    uint8_t slots[MaxWidth/H][MaxWidth/W];
    int offsets[MaxWidth/H+1];
    vsfm::DrawingJobs(rows,[&](int i) {
        const auto* p=frame+i*band;
        const auto solid=wasm_i32x4_splat(base);
        int n=0;
        for(int j=0; j<cols; ++j)
            if(!unchanged(p+j*W,w,solid)) slots[i][n++]=uint8_t(j);
        offsets[i+1]=n*Size;
    });
    offsets[0]=layout.prefix;
    for(int i=0; i<rows; ++i) offsets[i+1]+=offsets[i];
    const int words=offsets[rows];
    if(words>layout.limit || words>3*w*h/4) return false;

    // Compact each band in place in original scan order. Its destination
    // can never be ahead of its next unread pixel. The index records
    // the new stride between successive rows within a tile.
    vsfm::DrawingJobs(rows,[&](int i) {
        auto* dst=frame+i*band;
        const int n=(offsets[i+1]-offsets[i])/Size;
        const auto alpha=wasm_i32x4_splat(0xff000000u);
        for(int y=0; y<H; ++y)
        {
            const auto* row=frame+i*band+y*w;
            for(int j=0; j<n; ++j)
            {
                const auto* src=row+slots[i][j]*W;
                for(int x=0; x<W; x+=4)
                {
                    auto v=wasm_v128_xor(wasm_v128_load(src+x),alpha);
                    wasm_v128_store(dst,swapChannels(v));
                    dst+=4;
                }
            }
        }
    });
    // A long dense prefix may need to move right to make room for
    // the index. The shift can only decrease as empty tiles accrue.
    // Move that prefix backwards, then move the remaining bands forward.
    auto place = [&](int i) {
        const int n=offsets[i+1]-offsets[i];
        if(n) std::memmove(frame+offsets[i],frame+i*band,n*sizeof(uint32_t));
    };
    int pivot=0;
    while(pivot<rows && offsets[pivot]>pivot*band) ++pivot;
    for(int i=pivot; i>0;) place(--i);
    for(int i=pivot; i<rows; ++i) place(i);
    std::fill(frame+4,frame+layout.end,0);
    for(int i=0; i<rows; ++i)
    {
        auto* index=frame+4+i*cols;
        const int n=(offsets[i+1]-offsets[i])/Size;
        for(int j=0; j<n; ++j)
            index[slots[i][j]]=(uint32_t(n)<<24) | (offsets[i]+j*W);
    }
    layout.finish(frame,words,swapRB(base^0xff000000u));
    return true;
}
#endif

// Outside the subtitle bounds the overlay is transparent black. Replace
// every output pixel, including on empty frames, without reading the empty
// parts of the working surface. Preserve padding and unaligned layouts.
void writeOverlay(BYTE* pixels, int stride, const uint32_t* frame, int width, int height,
                  const CRect& r, bool rgba, bool straight)
{
    auto output = [&](int first, int last) {
        const int top = (std::min)(last,(std::max)(first,int(r.top)));
        const int bottom = (std::max)(top,(std::min)(last,int(r.bottom)));
        auto row = [&](int y) { return pixels + size_t(y)*stride; };
        auto clear = [&](int a,int b) {
            if(a>=b) return;
            if(stride==4*width) memset(row(a),0,size_t(b-a)*stride);
            else for(int y=a; y<b; ++y) memset(row(y),0,4*width);
        };
        clear(first,top);
        clear(bottom,last);
        for(int y=top; y<bottom; ++y)
        {
            BYTE* dst = row(y);
            if(r.left) memset(dst,0,4*r.left);
            if(r.right<width) memset(dst+4*r.right,0,4*(width-r.right));
            endFrame(dst+4*r.left,frame+size_t(y)*width+r.left,r.Width(),1,stride,
                     rgba,false,straight,false);
        }
    };
#ifdef VMOD_FRAME_AVX2
    // Share the rows with actual glyph coverage between more helpers.
    vsfm::DrawingRows(height,width,output,32,512*1024);
#elif defined(VMOD_FRAME_ROWS)
    vsfm::DrawingRows(height,width,output,64,512*1024);
#else
    output(0,height);
#endif
}
}

#ifdef VMOD_NATIVE_REGION
void SubPicDesc::RegionPass::Clear(bool serial)
{
    if(!dirty) return;
    if(serial) std::fill_n(frame,size_t(width)*height,0xff000000u);
    else clearSurface(frame,width,height,width);
    dirty=false;
}

// A proven opaque first layer can be generated directly in output
// format wherever later layers never sample the working surface.
void SubPicDesc::RegionPass::Touch(const RECT& area)
{
    const CRect r=CRect(area)&CRect(0,0,width,height);
    if(r.IsRectEmpty()) return;
    const int x=r.left, end=r.right;
    auto fill=[&](int lo,int hi) {
        for(int y=lo+r.top; y<hi+r.top; ++y)
        {
            Interval& e=intervals[y];
            auto* row=frame+size_t(y)*width;
            if(e.left==e.right)
            {
                std::fill(row+x,row+end,underlay);
                e={x,end};
                continue;
            }
            if(x<e.left)
            {
                std::fill(row+x,row+e.left,underlay);
                e.left=x;
            }
            if(end>e.right)
            {
                std::fill(row+e.right,row+end,underlay);
                e.right=end;
            }
        }
    };
    if(size_t(r.Width())*r.Height()>=256*1024)
        vsfm::DrawingRows(r.Height(),r.Width(),fill,32,256*1024);
    else fill(0,r.Height());
}

void SubPicDesc::RegionPass::Materialize()
{
    if(intervals.empty()) return;
    Touch(CRect(0,0,width,height));
    intervals.clear();
}

void SubPicDesc::RegionPass::FinishUnderlay()
{
    const uint32_t value=(rgba ? swapRB(underlay) : underlay)|0xff000000u;
    vsfm::DrawingRows(height,width,[&](int lo,int hi) {
        for(int y=lo; y<hi; ++y)
        {
            const Interval e=intervals[y];
            auto* row=frame+size_t(y)*width;
            std::fill(row,row+e.left,value);
            if(e.left<e.right)
                endFrame(reinterpret_cast<BYTE*>(row+e.left),row+e.left,e.right-e.left,1,width*4,rgba,false,straight,false);
            std::fill(row+e.right,row+width,value);
        }
    },32,256*1024);
    ready=true;
}

void SubPicDesc::RegionPass::Convert(int first, int last, int stride) const
{
    if(!stride) stride=width;
    auto* row=frame+size_t(first)*stride;
    endFrame(reinterpret_cast<BYTE*>(row),row,stride,last-first,stride*4,rgba,false,straight,false);
}

void SubPicDesc::RegionPass::PackReference()
{
    // On a probe, keep the CPU result for both a match and a rejected
    // shader. Convert in place before moving overlapping rows forwards.
    const int w=particles.Width(), h=particles.Height();
    const size_t start=size_t(particles.top)*width+particles.left;
    const bool compact=size_t(w)*h>start && (start || width!=w);
    auto pack=[&](int lo, int hi) {
        for(int y=lo; y<hi; ++y)
        {
            auto* row=frame+start+size_t(y)*width;
            auto* out=compact ? row : frame+size_t(y)*w;
            endFrame(reinterpret_cast<BYTE*>(out),row,w,1,w*4,rgba,false,straight,false);
        }
    };
#ifdef VMOD_FRAME_ROWS
    vsfm::DrawingRows(h,w,pack,32,128*1024);
#else
    pack(0,h);
#endif
    if(compact)
        for(int y=0; y<h; ++y)
            memmove(frame+size_t(y)*w,frame+start+size_t(y)*width,w*4);
    ready=true;
}
#endif

#ifdef __EMSCRIPTEN__
void SubPicDesc::Packed::Clear(bool serial)
{
    if(!dirty) return;
    auto* frame=static_cast<uint32_t*>(dirty->bits);
    if(serial) std::fill_n(frame,size_t(dirty->w)*dirty->h,0xff000000u);
    else clearSurface(frame,dirty->w,dirty->h,dirty->w);
    dirty=nullptr;
}
#endif

extern "C" {

const char* vmod_version(void) { return "0.1.0"; }

const char* vmod_status(int code)
{
    switch(code)
    {
    case VMOD_OK: return "OK";
    case VMOD_INVALID: return "Invalid argument or UTF-8";
    case VMOD_BAD_SCRIPT: return "Invalid subtitle script or packet";
    case VMOD_NO_MEMORY: return "Insufficient memory";
    case VMOD_NO_FONT: return "Could not shape text. Supply a matching font and fallback family";
    case VMOD_BAD_ATTACHMENT: return "Invalid or oversized font or PNG";
    case VMOD_GPU_UNAVAILABLE: return "GPU unavailable. Using CPU";
    case VMOD_NOT_LOADED: return "Load a script or track header first";
    default: return "Rendering failed";
    }
}

Vmod* vmod_create(void)
{
    try { return new Vmod; }
    catch(...) { return nullptr; }
}

void vmod_destroy(Vmod* ctx)
{
    delete ctx;
#ifdef __EMSCRIPTEN__
    // A JS renderer owns one Emscripten instance. Release its cached guest
    // memories even if the application retains the destroyed JS object.
    if(ctx) vsfm::made::Forget();
#endif
}

int vmod_set_gpu(Vmod* ctx, int mode)
{
    return change(ctx,[&]() -> int {
        if(mode<VMOD_GPU_OFF || mode>VMOD_GPU_PREFER) return VMOD_INVALID;
        ctx->gpu=vmod::openGpu(mode);
        if(ctx->script) ctx->script->SetGpu(ctx->gpu);
        return mode && !ctx->gpu ? VMOD_GPU_UNAVAILABLE : VMOD_OK;
    });
}

const char* vmod_gpu_name(const Vmod* ctx) { return vmod::gpuName(ctx ? ctx->gpu.get() : nullptr); }
uint32_t vmod_gpu_features(const Vmod* ctx) { return vmod::gpuFeatures(ctx ? ctx->gpu.get() : nullptr); }
uint32_t vmod_gpu_passes(const Vmod* ctx) { return vmod::gpuPasses(ctx ? ctx->gpu.get() : nullptr); }
uint32_t vmod_gpu_fallbacks(const Vmod* ctx) { return vmod::gpuFallbacks(ctx ? ctx->gpu.get() : nullptr); }

static int load(Vmod* ctx, const void* data, size_t bytes, bool detect)
{
    return change(ctx,[&]() -> int {
        std::wstring text;
        bool unicode;
        if(!input(data,bytes) || !vsfm::DecodeFile(data,bytes,detect,text,unicode)) return VMOD_INVALID;
        CTextFile file(text,unicode);
        auto sub=std::make_unique<CRenderedTextSubtitle>();
        std::string warning;
        sub->m_warning_callback=[&](const CString& msg) { warning=vsfm::Utf8String(msg,msg.GetLength()); };
        if(!sub->Open(&file,DEFAULT_CHARSET,L"")) return VMOD_BAD_SCRIPT;
        sub->m_warning_callback=[ctx](const CString& msg) { ctx->warning=vsfm::Utf8String(msg,msg.GetLength()); };
        sub->SetGpu(ctx->gpu);
        sub->m_assFamily=ctx->family;
        sub->m_assFonts.insert(sub->m_assFonts.end(),ctx->fonts.begin(),ctx->fonts.end());
        for(const auto& p : ctx->pictures)
            if(!addPicture(*sub,p)) return VMOD_BAD_ATTACHMENT;
        sub->m_fixedEvents=true;
        ctx->warning=std::move(warning);
        ctx->script=std::move(sub);
        return VMOD_OK;
    });
}

int vmod_load(Vmod* ctx, const void* data, size_t bytes) { return load(ctx,data,bytes,false); }
int vmod_load_auto(Vmod* ctx, const void* data, size_t bytes) { return load(ctx,data,bytes,true); }

int vmod_track_info(const Vmod* ctx, VmodTrackInfo* info)
{
    if(!ctx || !info) return VMOD_INVALID;
    if(!ctx->script) return VMOD_NOT_LOADED;
    auto& sub=*ctx->script;
    *info={int32_t(sub.m_dstScreenSize.cx), int32_t(sub.m_dstScreenSize.cy),
           sub.TimelineEnd(ctx->videoFps()), int32_t(sub.GetCount())};
    return VMOD_OK;
}

const char* vmod_warning(const Vmod* ctx) { return ctx ? ctx->warning.c_str() : ""; }

int vmod_add_font(Vmod* ctx, const char* name, const void* data, size_t bytes)
{
    return change(ctx,[&]() -> int {
        if(!nameOk(name) || !input(data,bytes)) return VMOD_INVALID;
        if(!fontOk(data,bytes)) return VMOD_BAD_ATTACHMENT;
        auto font=copyAttachment(name,data,bytes);
        ctx->fonts.reserve(ctx->fonts.size()+1);
        if(ctx->script)
        {
            ctx->script->m_assFonts.push_back(font);
            ctx->script->FontsChanged();
        }
        ctx->fonts.push_back(std::move(font));
        return VMOD_OK;
    });
}

int vmod_set_default_font(Vmod* ctx, const char* family)
{
    return change(ctx,[&]() -> int {
        if(!nameOk(family)) return VMOD_INVALID;
        ctx->family=family;
        if(ctx->script)
        {
            ctx->script->m_assFamily=ctx->family;
            ctx->script->FontsChanged();
        }
        return VMOD_OK;
    });
}

int vmod_add_png(Vmod* ctx, const char* name, const void* data, size_t bytes)
{
    return change(ctx,[&]() -> int {
        if(!nameOk(name) || !input(data,bytes)) return VMOD_INVALID;
        for(const auto& p : ctx->pictures) if(p.first==name) return VMOD_INVALID;
        auto picture=copyAttachment(name,data,bytes);
        ctx->pictures.reserve(ctx->pictures.size()+1);
        if(ctx->script)
        {
            if(!addPicture(*ctx->script,picture)) return VMOD_BAD_ATTACHMENT;
            ctx->script->Deinit();
        }
        else
        {
            MOD_PNGIMAGE image;
            if(!image.initImage(picture.second->data(),bytes,CA2T(name),vsfm::kMostPictures))
                return VMOD_BAD_ATTACHMENT;
            image.freeImage();
        }
        ctx->pictures.push_back(std::move(picture));
        return VMOD_OK;
    });
}

int vmod_push(Vmod* ctx, const void* packet, size_t bytes, int32_t start, int32_t end)
{
    return change(ctx,[&]() -> int {
        if(!ctx->script) return VMOD_NOT_LOADED;
        std::wstring text;
        if(end<=start || !input(packet,bytes) || !vsfm::FromUtf8((const char*)packet,bytes,text)) return VMOD_INVALID;
        auto& sub=*ctx->script;
        CStringW fields[10];
        const int last=sub.m_sver>=6 ? 9 : 8;
        size_t offset=0;
        for(int i=0; i<last; ++i)
        {
            const size_t next=text.find(L',',offset);
            if(next==std::wstring::npos) return VMOD_BAD_SCRIPT;
            fields[i]=CStringW(text.data()+offset,(int)(next-offset)).Trim();
            offset=next+1;
        }
        if(offset==text.size()) return VMOD_BAD_SCRIPT;
        const int vertical=fieldNumber(fields[6]);
        CRect margin(fieldNumber(fields[4]),vertical,fieldNumber(fields[5]),last==9?fieldNumber(fields[7]):vertical);
        sub.m_fixedEvents=false;
        sub.Add(CStringW(text.data()+offset),true,start,end,fields[2],fields[3],fields[last-1],
                margin,fieldNumber(fields[1]),fieldNumber(fields[0]));
        return VMOD_OK;
    });
}

int vmod_discard(Vmod* ctx, int32_t cutoff)
{
    return change(ctx,[&]() -> int {
        if(!ctx->script) return VMOD_NOT_LOADED;
        auto& sub=*ctx->script;
        sub.m_fixedEvents=false;
        if(cutoff<0) sub.RemoveAll();
        else
        {
            size_t keep=0;
            for(size_t i=0; i<sub.GetCount(); ++i)
                if(sub[i].end>cutoff)
                {
                    if(keep!=i) sub[keep]=std::move(sub[i]);
                    ++keep;
                }
            if(keep==sub.GetCount()) return VMOD_OK;
            sub.RetainEvents(keep);
        }
        sub.CreateSegments();
        return VMOD_OK;
    });
}

int vmod_set_video(Vmod* ctx, double fps, float hdr)
{
    if(!ctx || !std::isfinite(fps) || fps<0 || fps>1000 || !std::isfinite(hdr) || hdr>10000)
        return VMOD_INVALID;
    if(ctx->fps!=fps || ctx->hdr!=hdr) ctx->literalFormat=-1;
    ctx->fps=fps;
    ctx->hdr=hdr;
    return VMOD_OK;
}

static int renderFrame(Vmod* ctx, double time_ms, void* pixels, size_t bytes, int width, int height,
                       int stride, int format, int flags, VmodRect* rect, const uint8_t** region,
                       const uint32_t* still=nullptr, uint32_t* layers=nullptr, bool atlas=false)
{
    return checked(ctx,[&]() -> int {
        if(!ctx->script) return VMOD_NOT_LOADED;
        if(width<=0 || height<=0 || width>vsfm::kMostWide || height>vsfm::kMostHigh ||
           (double)width*height>vsfm::kMostPixels ||
           (!region && (!pixels || stride<width*4 || uint64_t(stride)*(height-1)+width*4u>bytes)) ||
           format<0 || format>3 ||
           (flags & ~VMOD_ON_VIDEO) || !std::isfinite(time_ms) || time_ms<INT_MIN || time_ms>INT_MAX)
            return VMOD_INVALID;
        auto& sub=*ctx->script;
#ifdef VMOD_NATIVE_REGION
        ctx->regionDevice.reset();
#endif
        const bool video=flags & VMOD_ON_VIDEO, rgba=!(format&1);
        const size_t area=size_t(width)*height;
        const bool overlay=!video && !ctx->csri;
        const bool reuse=overlay && ctx->packedWidth==width && ctx->frame.size()==area;
        const REFERENCE_TIME ticks=(REFERENCE_TIME)std::llround(time_ms*10000.0);
        const int time=int(ticks/10000);
        if(region && reuse && ctx->hasLiteral(time,format))
        {
            auto* result=ctx->frame.data();
#ifdef VMOD_FRAME_ROWS
            if(ctx->separate) result=ctx->output.get();
#endif
            memcpy(result,ctx->literal.data(),ctx->literal.size()*4);
            const auto& r=ctx->packedBounds;
            *rect={r.left,r.top,r.right,r.bottom};
            *region=reinterpret_cast<const uint8_t*>(result);
            return VMOD_OK;
        }
        ctx->literalFormat=-1;
        // Only a successful overlay render below may restore this. A failed
        // frame, format change to video or resize needs a fresh surface.
        ctx->packedWidth=0;
        SubPicDesc pic;
#if defined(VMOD_NATIVE_REGION) && defined(VMOD_FRAME_ROWS)
        SubPicDesc::RegionPass pass{nullptr,width,height,rgba,!(format&2)};
        if(region && overlay && area>=128*1024) pic.regionPass=&pass;
#endif
#ifdef __EMSCRIPTEN__
        SubPicDesc::Packed packed{ctx->output,ctx->outputCapacity,layers,!(format&2),atlas,atlas ? unsigned(web_mask_caps()) : 0u};
        if(region && rgba) pic.packed=&packed;
#endif
#ifdef VMOD_CSRI
        vmod::FrameBackup backup;
#ifdef _M_X64
        // Keep ordinary masks borrowed until validation. A partial draw
        // or any intervening mask change uses the usual rollback log.
        PlainBatch plain;
        backup.plain = &plain;
#endif
        // CSRI preserves the caller's fourth byte. An opaque BGRA frame
        // can use the same rollback log, then reset touched alpha to 255.
        if(video && !region && stride==width*4 && !(reinterpret_cast<uintptr_t>(pixels)&3) &&
           ((ctx->csri && format==VMOD_BGRA)
#ifdef VMOD_FRAME_AVX2
            || (!ctx->csri && !rgba && !still && opaqueFrame(static_cast<const BYTE*>(pixels),width,height))
#endif
            ))
        {
            backup.Begin(pixels,width,height,ctx->frame);
            pic.backup=&backup;
            pic.bits=pixels;
        }
        else
#endif
        if(reuse)
        {
#ifdef __EMSCRIPTEN__
            if(!ctx->packedOnly && pic.packed && area>=128*1024 &&
               ctx->packedBounds==CRect(0,0,width,height))
                packed.dirty=&pic;
            else if(!ctx->packedOnly)
#endif
#if defined(VMOD_NATIVE_REGION) && defined(VMOD_FRAME_ROWS)
            if(pic.regionPass && ctx->packedBounds==CRect(0,0,width,height))
                pass.dirty=true;
            else
#endif
                clearPacked(ctx->frame,width,ctx->packedBounds,ctx->separate);
        }
        else
        {
            ctx->frame.resize(area);
            if(still)
                memcpy(ctx->frame.data(),still,area*sizeof(uint32_t));
            else
            {
#ifdef VMOD_WEB_HELPERS
                if(video)
                {
                    vsfm::WebRows(height,width,[&](int first, int last) {
                        beginFrame(ctx->frame.data()+size_t(first)*width,(const BYTE*)pixels+size_t(first)*stride,
                                   width,last-first,stride,rgba,true,ctx->csri);
                    },64,256*1024);
                }
                else
#endif
                    beginFrame(ctx->frame.data(),(const BYTE*)pixels,width,height,stride,rgba,video,ctx->csri);
            }
        }
        pic.w=width;
        pic.h=height;
        pic.pitch=width*4;
        if(!pic.bits) pic.bits=ctx->frame.data();
#if defined(VMOD_NATIVE_REGION) && defined(VMOD_FRAME_ROWS)
        pass.frame=ctx->frame.data();
        if(overlay && !region && !still && !ctx->gpu && !ctx->hdr && area>=128*1024 &&
           stride==width*4 && !(reinterpret_cast<uintptr_t>(pixels)&3))
        {
            // Only lend the queue when the output is independent of
            // both the working surface and any previous borrowed region.
            const auto out=reinterpret_cast<uintptr_t>(pixels);
            auto overlaps=[&](const uint32_t* buffer, size_t count) {
                const auto ptr=reinterpret_cast<uintptr_t>(buffer);
                return count && (out<=ptr ? ptr-out<area*4 : out-ptr<count*4);
            };
            if(!overlaps(pass.frame,area) && !overlaps(ctx->output.get(),ctx->outputCapacity))
                pic.overlayBatch=&plain;
        }
#endif
        pic.vidrect=CRect(0,0,width,height);
#ifdef __EMSCRIPTEN__
        const SubPicDesc::Still source{still,pic.bits,width,height};
        if(still) pic.still=&source;
        ctx->packedOnly=false;
#endif
        sub.m_hdrPass=ctx->hdr;
        sub.m_share=!video && !ctx->csri;
        // Our clients can supply the current video once the overlay reports
        // a read. madVR's delayed-frame approximation can mistake a channel
        // permutation for transparency and learn different results on replay.
        sub.m_late=false;
        const double fps=ctx->videoFps();
        RECT box{};
        const long before=vsfm::Refused();
        const HRESULT hr=sub.Render(pic,ticks,fps,box);
        if(vsfm::Refused()!=before) return VMOD_NO_MEMORY;
        if(hr<0) return VMOD_RENDER_ERROR;
        if(sub.MissingFont())
        {
            sub.FontsChanged();
            return VMOD_NO_FONT;
        }
        const CRect r=CRect(box)&CRect(pic.vidrect);
#if defined(__EMSCRIPTEN__) && !defined(VMOD_WEB_HELPERS)
        if(ctx->gpu && vmod::webFrameKept())
        {
            // The picture has stayed on the GPU, and nothing was drawn here
            if(overlay)
            {
                ctx->packedBounds.SetRectEmpty();
                ctx->packedWidth=width;
                ctx->separate=true;
            }
            if(region) *region=nullptr;
            if(rect) *rect={r.left,r.top,r.right,r.bottom};
            return VMOD_OK;
        }
#endif
#if defined(VMOD_NATIVE_REGION) && defined(VMOD_FRAME_ROWS)
        if(pic.overlayBatch && PlainBatch::Current()==&plain)
        {
            if(r==CRect(0,0,width,height) && plain.CommitOpaque(pic,pass,pixels))
            {
                // No piece touched the already-cleared private surface.
                // Reuse it as an empty overlay, including on a later seek.
                ctx->packedBounds.SetRectEmpty();
                ctx->packedWidth=width;
                ctx->separate=true;
                if(rect) *rect={0,0,width,height};
                return VMOD_OK;
            }
            plain.Finish();
        }
#endif
        if(region)
        {
            // Pack the visible rows towards the start of the scratch surface.
            // The destination of each pixel is at or before its source, so
            // the conversion never overwrites an unread source pixel.
            BYTE* dst=reinterpret_cast<BYTE*>(ctx->frame.data());
            const int pitch=r.Width()*4;
            ctx->separate=false;
#ifdef VMOD_FRAME_ROWS
            const size_t n=size_t(r.Width())*r.Height();
#ifdef VMOD_NATIVE_REGION
            // Also handle a blank frame or an early return before Draw.
            pass.Clear();
            if(!pass.intervals.empty()) pass.FinishUnderlay();
            if(pass.ready)
            {
                const auto& supplied=pass.packed.IsRectEmpty() ? pass.particles : pass.packed;
                if(r!=(supplied.IsRectEmpty() ? CRect(0,0,width,height) : supplied)) return VMOD_RENDER_ERROR;
                if(pass.result)
                {
                    ctx->regionDevice=ctx->gpu;
                    dst=reinterpret_cast<BYTE*>(pass.result);
                }
            }
            else
#endif
#ifdef __EMSCRIPTEN__
            // A blank frame or a separate result can leave the previous
            // full region untouched. Restore it before reusing the surface.
            packed.Clear();
            if(packed.result!=SubPicDesc::Packed::Pending)
            {
                ctx->separate=ctx->packedOnly=packed.result==SubPicDesc::Packed::Separate;
                if(ctx->separate) dst=reinterpret_cast<BYTE*>(ctx->output.get());
            }
            else if(layers && r.Width()==width && r.Height()==height &&
                    packWorkingTiles(ctx->frame.data(),width,height))
                *layers=UINT32_MAX;
            else
#endif
            if(!r.IsRectEmpty() && n>=128*1024)
            {
                const size_t start=size_t(r.top)*width+r.left;
                const bool overlap = n>start && (start || r.Width()!=width);
                if(overlap && n<=4*1024*1024)
                {
                    if(ctx->outputCapacity<n)
                    {
                        const size_t cap=(n+65535)&~size_t(65535);
                        if(auto* next=new(std::nothrow) uint32_t[cap])
                        {
                            ctx->output.reset(next);
                            ctx->outputCapacity=cap;
                        }
                    }
                    if(ctx->outputCapacity>=n)
                    {
                        ctx->separate=true;
                        dst=reinterpret_cast<BYTE*>(ctx->output.get());
                    }
                }
                const bool compact=overlap && !ctx->separate;
                vsfm::DrawingRows(r.Height(),r.Width(),[&](int first, int last) {
                    for(int y=r.top+first; y<r.top+last; ++y)
                    {
                        auto* row = ctx->frame.data()+size_t(y)*width+r.left;
                        auto* out = compact ? reinterpret_cast<BYTE*>(row) : dst+size_t(y-r.top)*pitch;
                        endFrame(out,row,r.Width(),1,pitch,rgba,false,!(format&2),false);
                    }
                },32,128*1024);
                if(compact)
                    for(int y=r.top; y<r.bottom; ++y)
                        memmove(dst+size_t(y-r.top)*pitch,ctx->frame.data()+size_t(y)*width+r.left,pitch);
            }
            else
#endif
                for(int y=r.top; y<r.bottom; ++y)
                    endFrame(dst+size_t(y-r.top)*pitch,ctx->frame.data()+size_t(y)*width+r.left,
                             r.Width(),1,pitch,rgba,false,!(format&2),false);
            *region=r.IsRectEmpty() ? nullptr : dst;
            ctx->packedWidth=width;
#if defined(VMOD_NATIVE_REGION) && defined(VMOD_FRAME_ROWS)
            // A mapped result did not touch the CPU working surface.
            // Its old contents still require a clear before any CPU read.
            // Directly packed rows also leave an unused tail. The next
            // frame may replace it without a separate full clear.
            if(pass.result || !pass.packed.IsRectEmpty()) ctx->packedBounds=CRect(0,0,width,height);
            else
#endif
            {
                ctx->packedBounds=r;
#ifdef __EMSCRIPTEN__
                // Coverage packets never enter the literal cache. Their
                // unreferenced tail can still hold an older, larger frame.
                // Mark the entire surface dirty, deferring its clear until
                // a subsequent renderer actually needs the backing pixels.
                if(layers && *layers==UINT32_MAX-1)
                    ctx->packedBounds=CRect(0,0,width,height);
                if(layers && (*layers==UINT32_MAX-2 || *layers==UINT32_MAX-3))
                    ctx->rememberLiteral(time,Vmod::DisplayedLiteral,nullptr);
#endif
                if(!layers || !*layers)
                    ctx->rememberLiteral(time,format,reinterpret_cast<uint32_t*>(dst));
            }
        }
#ifdef VMOD_CSRI
        else if(pic.backup)
        {
#ifdef _M_X64
            // All fallible rendering and font checks have completed.
            // These disjoint rows only blend already computed colours.
            plain.Commit();
#endif
#ifdef VMOD_FRAME_AVX2
            if(!ctx->csri && !r.IsRectEmpty())
            {
                auto* p = (BYTE*)pixels+size_t(r.top)*stride+4*r.left;
                convertFrame(p,stride,p,stride,r.Width(),r.Height(),false,true,false,false);
            }
#endif
            backup.Commit();
        }
#endif
        else if(overlay && size_t(r.Width())*r.Height()<area)
        {
            writeOverlay((BYTE*)pixels,stride,ctx->frame.data(),width,height,r,rgba,!(format&2));
            ctx->packedBounds=r;
            ctx->packedWidth=width;
            ctx->separate=true;
        }
#ifdef VMOD_WEB_HELPERS
        else vsfm::WebRows(height,width,[&](int first, int last) {
            endFrame((BYTE*)pixels+size_t(first)*stride,ctx->frame.data()+size_t(first)*width,
                     width,last-first,stride,rgba,video,!(format&2),ctx->csri);
        },64,256*1024);
#else
        else endFrame((BYTE*)pixels,ctx->frame.data(),width,height,stride,rgba,video,!(format&2),ctx->csri);
#endif
        if(rect) *rect={r.left,r.top,r.right,r.bottom};
        return VMOD_OK;
    });
}

int vmod_render(Vmod* ctx, double time_ms, void* pixels, size_t bytes, int width, int height,
                int stride, int format, int flags, VmodRect* rect)
{
    return renderFrame(ctx,time_ms,pixels,bytes,width,height,stride,format,flags,rect,nullptr);
}

#ifdef __EMSCRIPTEN__
// Internal offscreen presentation only. The ordinary C region API
// always returns a complete, tightly packed RGBA image.
VMOD_API int vmod_render_present(Vmod* ctx, double time_ms, int width, int height, int format,
                                VmodRect* rect, const uint8_t** pixels, uint32_t* layers)
{
    // The private WebGPU presenter also accepts ordered coverage packets.
    const bool atlas=format==(VMOD_RGBA_PREMULTIPLIED|4);
    if(atlas) format=VMOD_RGBA_PREMULTIPLIED;
    if(!rect || !pixels || !layers || format!=VMOD_RGBA_PREMULTIPLIED) return VMOD_INVALID;
    *layers=0;
    return renderFrame(ctx,time_ms,nullptr,0,width,height,0,format,VMOD_OVERLAY,rect,pixels,nullptr,layers,atlas);
}

// A dedicated worker may still show the preceding region on its canvas.
// Use the renderer's own cache interval and CSRI tick rounding. Other
// callers always get a fresh copy, even after modifying a borrowed view.
VMOD_API int vmod_can_repeat_region(const Vmod* ctx, double time_ms)
{
    if(!ctx || !std::isfinite(time_ms) || time_ms<INT_MIN || time_ms>INT_MAX) return 0;
    const int time = int(std::llround(time_ms*10000.0)/10000);
    return ctx->hasLiteral(time,VMOD_RGBA) || ctx->hasLiteral(time,VMOD_RGBA_PREMULTIPLIED) ||
           ctx->hasLiteral(time,Vmod::DisplayedLiteral);
}

// The JS renderer owns both allocations. Keep its immutable still in the
// internal pixel format and keep the writable output separate, even for
// borrowed views. Never assume a decoder's live buffer is unchanged.
VMOD_API void vmod_pack_still(uint32_t* rgba, int width, int height)
{
    beginFrame(rgba,(const BYTE*)rgba,width,height,width*4,true,true,false);
}

VMOD_API int vmod_render_still(Vmod* ctx, double time_ms, void* pixels, size_t bytes,
                              int width, int height, const uint32_t* still, VmodRect* rect)
{
    return renderFrame(ctx,time_ms,pixels,bytes,width,height,4*width,VMOD_RGBA,VMOD_ON_VIDEO,rect,nullptr,still);
}
#endif

int vmod_render_region(Vmod* ctx, double time_ms, int width, int height, int format,
                       VmodRect* rect, const uint8_t** pixels)
{
    if(!rect || !pixels) return VMOD_INVALID;
    return renderFrame(ctx,time_ms,nullptr,0,width,height,0,format,VMOD_OVERLAY,rect,pixels);
}

int vmod_reads_video(const Vmod* ctx) { return ctx && ctx->script && ctx->script->m_read; }

} // extern "C"
