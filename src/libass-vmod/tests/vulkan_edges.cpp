// Exercise the actual staging buffer and shader. Include outer pixels,
// odd widths, both planes, unaligned pointers and fractional-only jobs.
#include "../gpu/Device.h"
#include "../libass-vmod.h"
#include <algorithm>
#include <cstdio>
#include <random>
#include <vector>

namespace vmod {
static std::shared_ptr<Gpu> selected;
Gpu* currentGpu() { return selected.get(); }
}

static bool check(int w, int h, int plane, bool fine, int edges, int side,
                  std::mt19937& rng, int pattern)
{
    const int n=w*h, guard=7, loss=471;
    std::vector<unsigned char> pixels(2*n+2*guard);
    std::vector<unsigned short> soft(n+2*guard);
    for(auto& v:pixels) v=static_cast<unsigned char>(rng());
    for(auto& v:soft) v=static_cast<unsigned short>(rng()%65281);
    if(pattern>=1)
    {
        // Test flat regions, the discontinuity between cells, and values
        // close enough to saturate a sum if the two lanes interfered.
        for(int i=0; i<n; ++i)
        {
            bool white=pattern==1 || (pattern==2 && (i%w)<(w+1)/2);
            if(pattern==3) white=((i%w+i/w)&1)!=0;
            pixels[guard+2*i+plane]=white ? 255 : 0;
            soft[guard+i]=white ? 65280 : 0;
        }
    }
    auto expected=pixels;
    auto exact=soft;
    std::vector<int> v(n), t(n);
    for(int i=0; i<n; ++i)
        v[i]=fine ? (soft[guard+i]+8)>>4 : int(pixels[guard+2*i+plane])*16;
    for(int step=0; step<edges; ++step)
    {
        t=v;
        for(int y=1; y+1<h; ++y)
            for(int x=1; x+1<w; ++x)
            {
                const int i=y*w+x;
                const int q=4*v[i]+2*(v[i-w]+v[i+w]+v[i-1]+v[i+1])
                          +v[i-w-1]+v[i-w+1]+v[i+w-1]+v[i+w+1];
                if(q!=16*v[i]) t[i]=std::max(0,q-loss)>>4;
            }
        t.swap(v);
    }
    if(side) for(int axis=0; axis<2; ++axis)
    {
        for(int i=0; i<n; ++i)
        {
            const int x=axis ? i/w : i%w, d=axis ? w : 1;
            const int a=x ? v[i-d] : 0;
            const int b=x+1<(axis ? h : w) ? v[i+d] : 0;
            t[i]=((a+b)*side+v[i]*(256-2*side)+128)>>8;
        }
        t.swap(v);
    }
    for(int i=0; i<n; ++i)
    {
        expected[guard+2*i+plane]=static_cast<unsigned char>((v[i]+8)>>4);
        if(fine) exact[guard+i]=static_cast<unsigned short>(v[i]<<4);
    }

    const vmod::Job job={pixels.data()+guard,fine ? soft.data()+guard : nullptr,plane,w,h,
                         nullptr,0,1,0,edges,loss,nullptr,nullptr,side};
    const auto start=vmod::gpuPasses(vmod::currentGpu());
    return vmod::accelerate(job) && pixels==expected && soft==exact
        && vmod::gpuPasses(vmod::currentGpu())-start==unsigned(job.passCount())
        && !vmod::gpuFallbacks(vmod::currentGpu());
}

int main()
{
    vmod::selected=vmod::openGpu(VMOD_GPU_PREFER);
    if(!vmod::selected) return 77;
    std::mt19937 rng(1229);
    int count=0;
    for(int w:{1,2,3,4,5,7,15,16,17,31,32,33,63,64,65,127,257,514})
        for(int h:{1,2,3,9,16,17,65})
            for(int plane:{0,1})
                for(int fine:{0,1})
                    for(int trial=0; trial<3; ++trial)
                    {
                        int edges=w<3 || h<3 || trial==0 ? 0 : trial==1 ? 1 : (w%3==0 ? 60 : 7);
                        int side=edges && trial==1 ? 0 : 1+int(rng()%63);
                        int pattern=trial==0 ? 0 : int(rng()%4);
                        if(!check(w,h,plane,fine!=0,edges,side,rng,pattern))
                        {
                            std::fprintf(stderr,"w=%d h=%d plane=%d fine=%d edges=%d side=%d pattern=%d\n",
                                         w,h,plane,fine,edges,side,pattern);
                            return 1;
                        }
                        ++count;
                    }
    std::printf("%s: %d exact jobs, %u passes\n",vmod::gpuName(vmod::currentGpu()),count,
                vmod::gpuPasses(vmod::currentGpu()));
    vmod::selected.reset();
    return 0;
}
