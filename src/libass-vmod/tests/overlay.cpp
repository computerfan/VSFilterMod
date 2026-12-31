#include "libass-vmod.h"
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <limits>
#include <memory>
#include <string>
#include <vector>

// Independent handles. The padded reference must always use the private
// frame. The aligned destination can complete an opaque batch in place.
static const char script[] = R"ass([Script Info]
ScriptType: v4.00+
VmoeASS: 1.1
PlayResX: 640
PlayResY: 360
ScaledBorderAndShadow: yes
[V4+ Styles]
Style: Default,Arial,40,&H00FFFFFF,&H000000FF,&H00000000,&H00000000,0,0,0,0,100,100,0,0,1,0,0,5,0,0,0,1
[Events]
Dialogue: 0,0:00:00.00,0:00:01.00,Default,,0,0,0,,{\an7\pos(0,0)\fs1\p1\1c&H27130B&}m 0 0 l 640 0 640 360 0 360
Dialogue: 0,0:00:01.00,0:00:02.00,Default,,0,0,0,,{\an7\pos(0,0)\fs1\p1\1c&H27130B&\1a&H80&}m 0 0 l 640 0 640 360 0 360
Dialogue: 0,0:00:02.00,0:00:03.00,Default,,0,0,0,,{\an7\pos(0,0)\fs1\p1\1c&H27130B&\clip(0,0,410,360)}m 0 0 l 640 0 640 360 0 360
Dialogue: 0,0:00:04.00,0:00:05.00,Default,,0,0,0,,{\an7\pos(0,0)\fs1\p1\1c&H27130B&}m 0 0 l 640 0 640 360 0 360
Dialogue: 1,0:00:00.00,0:00:05.00,Default,,0,0,0,,{\an7\pos(64,48)\fs1\p1\1c&H2A75EF&\1a&H53&}m 0 0 l 300 0 280 178 0 150
Dialogue: 2,0:00:00.00,0:00:05.00,Default,,0,0,0,,{\an7\pos(240,110)\fs1\p1\1c&HCF9A17&\1a&HAB&\clip(250,125,630,340)}m 0 0 l 470 0 440 330 0 206
Dialogue: 3,0:00:04.00,0:00:05.00,Default,,0,0,0,,{\an7\pos(96,80)\p1\1vc(&H0000FF&,&H00FF00&,&HFF0000&,&HFFFFFF&)}m 0 0 l 172 0 181 90 0 96
)ass";

#define CHECK(expr) do { if(!(expr)) { std::fprintf(stderr,"Failed at %d: %s\n",__LINE__,#expr); return 1; } } while(0)

// Twice the script's size. The cover of a solid drawing is only known
// to be whole from 256K pixels on, so a smaller frame would never take
// the direct path that this test is for.
static constexpr int W=1280, H=720;

struct Frame
{
    int width, height, pitch, start;
    std::vector<uint8_t> bytes;
    static constexpr uint8_t guard = 0xd5;

    Frame(int w,int h,int pad,int offset) : width(w), height(h), pitch(w*4+pad), start(64+offset),
        bytes(start+pitch*h+64,guard) {}
    uint8_t* row(int y) { return bytes.data()+start+pitch*y; }
    size_t size() const { return size_t(pitch)*height; }
    bool intact() const
    {
        auto clean = [](uint8_t c) { return c==guard; };
        if(!std::all_of(bytes.begin(),bytes.begin()+start,clean) ||
           !std::all_of(bytes.end()-64,bytes.end(),clean)) return false;
        for(int y=0; y<height; ++y)
        {
            const auto p=bytes.begin()+start+y*pitch;
            if(!std::all_of(p+4*width,p+pitch,clean)) return false;
        }
        return true;
    }
};

static bool equal(VmodRect a,VmodRect b)
{
    return a.left==b.left && a.top==b.top && a.right==b.right && a.bottom==b.bottom;
}

int main()
{
    using Handle = std::unique_ptr<Vmod,decltype(&vmod_destroy)>;
    Handle a(vmod_create(),vmod_destroy), b(vmod_create(),vmod_destroy);
    CHECK(a && b);
    Frame rejected(W,H,0,0);
    const auto initial=rejected.bytes;
    auto failure = [&](double time,size_t n,int fmt,int flags,int expected) {
        return vmod_render(a.get(),time,rejected.row(0),n,W,H,4*W,fmt,flags,nullptr)==expected &&
               rejected.bytes==initial;
    };
    CHECK(failure(0,rejected.size(),0,0,VMOD_NOT_LOADED));
    for(auto* ctx : {a.get(),b.get()})
    {
        CHECK(vmod_set_gpu(ctx,VMOD_GPU_OFF)==VMOD_OK);
        CHECK(vmod_load(ctx,script,sizeof(script)-1)==VMOD_OK);
    }

    size_t frames=0, pixels=0, different=0;
    auto compare = [&](int ms,int format,int w=W,int h=H,int flags=VMOD_OVERLAY,
                       int offset=0,bool region=false) -> int {
        Frame tight(w,h,0,offset), padded(w,h,13,1);
        CHECK((reinterpret_cast<uintptr_t>(tight.row(0))&3)==unsigned(offset));
        for(int y=0; y<h; ++y)
        {
            std::memset(tight.row(y),0x57,4*w);
            std::memset(padded.row(y),0xa3,4*w);
            if(flags==VMOD_ON_VIDEO)
                for(int x=0; x<w; ++x)
                {
                    uint8_t* p=tight.row(y)+4*x;
                    p[0]=uint8_t(x+y); p[1]=uint8_t(y); p[2]=uint8_t(x); p[3]=255;
                    std::memcpy(padded.row(y)+4*x,p,4);
                }
        }
        VmodRect ref{}, got{};
        CHECK(vmod_render(b.get(),ms,padded.row(0),padded.size(),w,h,padded.pitch,format,flags,&ref)==VMOD_OK);
        if(region)
        {
            const uint8_t* data=nullptr;
            CHECK(vmod_render_region(a.get(),ms,w,h,format,&got,&data)==VMOD_OK);
            CHECK(equal(got,ref));
            CHECK(got.left>=0 && got.top>=0 && got.left<=got.right && got.top<=got.bottom &&
                  got.right<=w && got.bottom<=h);
            const int pitch=(got.right-got.left)*4;
            CHECK(bool(data)==(pitch>0 && got.bottom>got.top));
            std::memset(tight.row(0),0,tight.size());
            if(data)
                for(int y=got.top; y<got.bottom; ++y)
                    std::memcpy(tight.row(y)+4*got.left,data+(y-got.top)*pitch,pitch);
        }
        else CHECK(vmod_render(a.get(),ms,tight.row(0),tight.size(),w,h,tight.pitch,format,flags,&got)==VMOD_OK);
        CHECK(equal(got,ref) && tight.intact() && padded.intact());
        CHECK(!vmod_reads_video(a.get()) && !vmod_reads_video(b.get()));
        size_t delta=0, opaque=0, partial=0, empty=0;
        for(int y=0; y<h; ++y)
        for(int x=0; x<w; ++x)
        {
            const auto* p=tight.row(y)+4*x;
            delta+=std::memcmp(p,padded.row(y)+4*x,4)!=0;
            opaque+=p[3]==255;
            partial+=p[3]!=0 && p[3]!=255;
            empty+=!(p[0]|p[1]|p[2]|p[3]);
        }
        ++frames;
        pixels+=size_t(w)*h;
        different+=delta;
        if(delta) std::fprintf(stderr,"%d ms %dx%d format %d flags %d region %d: %zu different pixels\n",
                              ms,w,h,format,flags,int(region),delta);
        if(flags==VMOD_OVERLAY && w==W && h==H)
        {
            if(ms<1000)
            {
                CHECK(opaque==size_t(w)*h && equal(got,VmodRect{0,0,w,h}));
                const auto* base=tight.row(32)+32*4;
                CHECK(base[0]!=base[2] && std::memcmp(base,tight.row(160)+200*4,3)!=0);
            }
            else if(ms<2000) CHECK(partial && !empty);
            else if(ms<4000) CHECK(partial && empty);
            else if(ms>=5000) CHECK(empty==size_t(w)*h);
        }
        return 0;
    };

    for(int fmt=VMOD_RGBA; fmt<=VMOD_BGRA_PREMULTIPLIED; ++fmt)
    {
        // Reuse a single scratch surface across full, partial and blank frames.
        for(int ms : {0,0,1500,0,2500,3500,0,5500,0,4500,0}) CHECK(!compare(ms,fmt));
        CHECK(!compare(0,fmt,W,H,VMOD_OVERLAY,1));
        CHECK(!compare(0,fmt,W,H,VMOD_OVERLAY,0,true));
        CHECK(!compare(0,fmt));
        CHECK(!compare(3500,fmt,W,H,VMOD_ON_VIDEO));
        CHECK(!compare(0,fmt));
        CHECK(!compare(3500,fmt,W,H,VMOD_OVERLAY,0,true));
        CHECK(!compare(0,fmt,1283,721));
        CHECK(!compare(0,fmt,641,361));
        CHECK(!compare(0,fmt,320,180));
        CHECK(!compare(0,fmt));
        CHECK(failure(0,rejected.size()-1,fmt,0,VMOD_INVALID));
        CHECK(failure(std::numeric_limits<double>::quiet_NaN(),rejected.size(),fmt,0,VMOD_INVALID));
        CHECK(failure(0,rejected.size(),4,0,VMOD_INVALID));
        CHECK(failure(0,rejected.size(),fmt,2,VMOD_INVALID));
        CHECK(!compare(5500,fmt));
        CHECK(!compare(0,fmt));
    }
    // Include the three active base lines when crossing the inline and
    // extended queue limits. Compare against the padded private surface.
    std::string dense=script;
    for(int n=3; n<=2050; ++n)
    {
        if(n==1535 || n==1536 || n==2049 || n==2050)
        {
            for(auto* ctx : {a.get(),b.get()})
                CHECK(vmod_load(ctx,dense.data(),dense.size())==VMOD_OK);
            CHECK(!compare(0,VMOD_RGBA));
            CHECK(!compare(5500,VMOD_RGBA));
        }
        dense+=R"(Dialogue: 4,0:00:00.00,0:00:01.00,Default,,0,0,0,,{\an7\fs1\p1\1a&H70&\pos()";
        dense+=std::to_string(12+n%80*7)+","+std::to_string(140+n/80*6)+")}m 0 0 l 9 0 9 7 0 7\n";
    }
    for(auto* ctx : {a.get(),b.get()})
        CHECK(!vmod_gpu_passes(ctx) && !vmod_gpu_fallbacks(ctx));
    std::printf("%zu frames, %zu pixels, %zu different\n",frames,pixels,different);
    return different ? 1 : 0;
}
