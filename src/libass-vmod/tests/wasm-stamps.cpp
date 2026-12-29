#include "../../subtitles/WasmStampBlur.h"
#include "../../subtitles/WasmExposure.h"
#include <cmath>
#include <cstdio>
#include <cstdint>
#include <vector>

static int next(int limit)
{
    static uint32_t state = 18972;
    state = state * 1664525 + 1013904223;
    return int((state >> 8) % limit);
}

// Compare both passes with a dense scalar convolution. The other plane
// and the bytes outside the allocation are deliberately nonzero.
static bool blur(int r, int plane)
{
    const int w = 2*r+1+next(48), h = 2*r+1+next(48-2*r);
    const int left = next(w), top = next(h);
    const int right = left+1+next(w-left), bottom = top+1+next(h-top);
    const int divisorScale = 64;
    int k[6] = { 1+next(255) }, divisor = k[0];
    for(int i=1; i<=r; ++i) { k[i] = 1+next(k[i-1]); divisor += 2*k[i]; }
    const int start = 1+next(25);
    std::vector<unsigned char> data(start+2*w*h+32);
    for(auto& v : data) v = 1+next(255);
    for(int y=0; y<h; ++y)
        for(int x=0; x<w; ++x)
            if(x < left || x >= right || y < top || y >= bottom) data[start+2*(y*w+x)+plane] = 0;
    auto expected = data;
    const bool fits = (std::min)(w,right+r)-(std::max)(0,left-r) <= 32;
    if((r<=3 ? vsfm::WasmStampBlur<false> : vsfm::WasmStampBlur<true>)(
            data.data()+start,plane,w,h,k,r,divisor,divisorScale,left,right,top,bottom) != fits)
        return false;
    if(!fits) return data == expected;
    std::vector<int> mid(w*h);
    const float first = float(divisorScale)/divisor, last = 1.f/(float(divisorScale)*divisor);
    for(int y=0; y<h; ++y)
        for(int x=0; x<w; ++x)
        {
            int s = 0;
            for(int dx=-r; dx<=r; ++dx)
                if(x+dx >= 0 && x+dx < w) s += k[std::abs(dx)]*expected[start+2*(w*y+x+dx)+plane];
            mid[y*w+x] = int(std::nearbyint(s*first));
        }
    for(int y=0; y<h; ++y)
        for(int x=0; x<w; ++x)
        {
            int s = 0;
            for(int dy=-r; dy<=r; ++dy)
                if(y+dy >= 0 && y+dy < h) s += k[std::abs(dy)]*mid[(y+dy)*w+x];
            expected[start+2*(y*w+x)+plane] = (unsigned char)std::nearbyint(s*last);
        }
    return data == expected;
}

// Each shutter step adds a pair of horizontal contributions together,
// then adds their sum to the output. Keep that order in the scalar oracle.
static bool motion(int trial, int& hits)
{
    constexpr int w=22, h=18;
    const int plane = trial & 1, x = 1+next(9), y = 1+next(4);
    const int width = 1+next(7), height = 1+next(12);
    const int start = x+next(width);
    std::vector<unsigned char> data(w*h*2+32);
    for(auto& v : data) v = 1+next(255);
    for(int row=0; row<h; ++row)
        for(int col=0; col<w; ++col)
            if(row < y || row >= y+height || col < start || col >= x+width)
                data[2*(row*w+col)+plane] = 0;
    if(trial%17 == 0) data[2*(y*w+start)+plane] = 0;
    auto expected = data;
    const double cx = (next(81)-40)*.125, cy = (next(81)-40)*.125;
    const double t = (1+next(16))/32.;
    double times[2] = {-t,t};
    float m[2][6] = {};
    for(auto& f : m)
    {
        f[0] = float(next(257)-128)/64;
        f[3] = float(next(257)-128)/64;
        f[1] = float(next(33)-16)/512;
        f[5] = float(next(33)-16)/512;
        if(trial%11 == 0) f[4] = .125f;
    }
    if(!vsfm::TwoStepExposure(data.data(),w,h,plane,x,y,x+width,y+height,m,cx,cy,times))
        return data == expected;
    ++hits;
    float sum[h][w] = {};
    for(auto& f : m)
        for(int row=y; row<y+height; ++row)
        {
            int first = x;
            while(first < x+width && !expected[2*(row*w+first)+plane]) ++first;
            if(first == x+width) continue;
            const double slope = t*f[1];
            const float g = float(t*(f[3]+f[5]*(row+cy)));
            const int j = int(std::floor(g));
            const float fy = g-j;
            for(int k=0; k<2; ++k)
            {
                const float a = k ? fy : 1-fy;
                float prev = 0;
                for(int i=0; i<8; ++i)
                {
                    const int col = first+i;
                    const float v = col >= x+width ? 0 : .5f*expected[2*(row*w+col)+plane];
                    const float dx = float(t*(f[0]+f[1]*cx)+slope*first)+i*float(slope);
                    const int u = int(std::floor(dx));
                    const float fx = dx-u;
                    sum[row+j+k][col+u] += v*(1-fx)*a+prev;
                    prev = v*fx*a;
                }
            }
        }
    for(int row=0; row<h; ++row)
        for(int col=0; col<w; ++col)
            expected[2*(row*w+col)+plane] = std::min(255,int(sum[row][col]+.5f));
    return data == expected;
}

// Exercise both planes, repeated 16-bit wraps, signed tap weights,
// unaligned starts and every tail length of the full overlay loop.
static bool wideBlur(int trial)
{
    struct Pair { const short *a, *b; };
    const int w = 512 + trial%32, pad = 63+32, plane = trial&1;
    const int a = next(24), b = w-next(24), r = 1+trial%63;
    const int x0 = (std::max)(0,a-r), x1 = (std::min)(w,b+r);
    std::vector<unsigned char> row(2*w);
    std::vector<int> ref(w+1);
    for(int x=0; x<w; ++x)
    {
        row[2*x+plane] = trial%3 ? next(256) : 255;
        row[2*x+1-plane] = next(256);
        ref[x+1] = ref[x]+(x>=a && x<b ? row[2*x+plane] : 0);
    }
    std::vector<short> storage(w+2*pad+2,1234);
    short* s = storage.data()+pad+1;
    vsfm::WasmBlurPrefix(row.data(),plane,a,b,s,x0-r,x1+r+32);
    if(storage.front()!=1234 || storage.back()!=1234) return false;
    for(int x=x0-r; x<x1+r+32; ++x)
        if(uint16_t(s[x])!=uint16_t(ref[(std::clamp)(x,0,w)])) return false;

    Pair pairs[8];
    int weights[4], rad[8], tap[8];
    for(int i=0; i<8; ++i)
    {
        rad[i] = i ? next(r+1) : r;
        tap[i] = next(25)-5;
        pairs[i] = {s+rad[i]+1,s-rad[i]};
        if(i&1) weights[i/2] = int(uint16_t(tap[i-1]) | (uint32_t(tap[i])<<16));
    }
    const int n = 2+2*(trial%4);
    const bool add = trial&2;
    std::vector<int> dst(w+32,173);
    vsfm::WasmBlurSums<true>(pairs,weights,n,add,dst.data(),x0,x1);
    if(dst.back()!=173) return false;
    for(int x=x0; x<x1; ++x)
    {
        int expected = add ? 173 : 0;
        for(int i=0; i<n; ++i)
        {
            const int lo = (std::max)(0,x-rad[i]), hi = (std::min)(w,x+rad[i]+1);
            expected += tap[i]*(ref[hi]-ref[lo]);
        }
        if(dst[x]!=expected) return false;
    }
    vsfm::WasmBlurSums<false>(pairs,weights,n,false,dst.data(),x0,x1);
    for(int x=x0; x<x1; ++x)
    {
        int expected = 0;
        for(int i=0; i<n; ++i) expected += tap[i]*int16_t(pairs[i].a[x]+pairs[i].b[x]);
        if(dst[x]!=expected) return false;
    }
    return true;
}

int main()
{
    // Every half-integer in the intermediate coverage range and one
    // representable scale on either side, including ties to odd and even.
    for(float k : { std::nextafter(.5f,0.f), .5f, std::nextafter(.5f,1.f) })
        for(int i=0; i<32768; i+=8)
        {
            int in[8];
            uint16_t out[8];
            for(int j=0; j<8; ++j) in[j]=2*(i+j)+1;
            wasm_v128_store(out,vsfm::ScaleBlur8(wasm_v128_load(in),wasm_v128_load(in+4),wasm_f32x4_splat(k)));
            for(int j=0; j<8; ++j)
                if(out[j] != std::nearbyint(in[j]*k)) return 2;
        }
    int hits = 0;
    for(int i=0; i<5120; ++i)
    {
        if(!blur(1+i%5,i%2))
        {
            std::fprintf(stderr,"stamp blur failed at trial %d\n",i);
            return 1;
        }
        if(!motion(i,hits))
        {
            std::fprintf(stderr,"two-step exposure failed at trial %d\n",i);
            return 1;
        }
    }
    for(int i=0; i<2048; ++i)
        if(!wideBlur(i))
        {
            std::fprintf(stderr,"wide blur failed at trial %d\n",i);
            return 3;
        }
    return hits < 2400 || hits > 4800;
}
