#include "../platform/Compat.h"
#include "../../subtitles/Blur.h"
#include "../../subtitles/StampMix.h"
#include <random>

static bool checkComposite(std::mt19937& rng)
{
    auto over = [](unsigned char* dst, unsigned color, unsigned cover)
    {
        const unsigned a = (cover*(color>>24) + 127)/255;
        for(int ch = 0; ch < 4; ++ch)
        {
            const unsigned value = ch == 3 ? 0 : (color >> (8*ch))&255;
            dst[ch] = (unsigned char)((dst[ch]*(255-a) + value*a + 127)/255);
        }
    };
    // The caller completes partial vectors using the original kernel.
    // Include both halves of the coverage pair, odd offsets into the
    // source, fully covered spans and colours with zero opacity.
    for(int w=1; w<=256; ++w)
    for(int trial=0; trial<64; ++trial)
    {
        const bool body = (trial & 1)!=0;
        const int padding = 4*(1+rng()%8);
        std::vector<unsigned char> src(2*w+1), dst(padding+4*w+13);
        for(auto& v : src) v = (unsigned char)rng();
        for(auto& v : dst) v = (unsigned char)rng();
        auto expected = dst;
        unsigned color = rng();
        if(trial & 2) color |= 0xff000000u;
        if(trial % 13 == 0) color &= 0xffffffu;
        unsigned char* row = src.data() + (trial>>2 & 1);
        const int active = rng()%w, end = active+rng()%(w-active+1);
        for(int x=0; x<w; ++x)
        {
            unsigned char* c = row+2*x;
            if(trial & 8) { c[0] = body ? 255 : 0; c[1] = 255; }
            if(trial & 16) c[0] = c[1] = 0;
            if((trial & 32) && (x<active || x>=end))
            {
                if(body) c[0] = 0;
                else c[1] = (std::min)(c[0],c[1]);
            }
            if(x < (w & ~15))
                over(expected.data()+padding+4*x,color,body ? c[0] : (std::max)(0,c[1]-c[0]));
        }
        int left = rng()%w, right = left+rng()%(w-left+1);
        const int first=left, last=right;
        vsfm::TrimSolidRow(row,left,right,body);
        if(left<first || right>last || left>right) return false;
        for(int x=first; x<last; ++x)
            if((x<left || x>=right) && (body ? row[2*x]>0 : row[2*x+1]>row[2*x])) return false;
        const int used = vsfm::SolidPixels(dst.data()+padding,row,w,color,body);
        if(used != (color>>24 ? w & ~15 : w) || dst != expected) return false;
    }
    for(int w = 1; w <= 128; ++w)
    for(int trial = 0; trial < 64; ++trial)
    {
        const int stride = 2*(w+rng()%11), pitch = 4*(w+rng()%9), h = 1+rng()%8;
        const int padding = 4*(1+rng()%8);
        std::vector<unsigned char> src(h*stride+32), dst(padding+h*pitch+32);
        for(auto& v : src) v = (unsigned char)rng();
        for(auto& v : dst) v = (unsigned char)rng();
        auto expected = dst;
        const unsigned color = trial%4 ? rng() : 0;
        const unsigned outline = trial%5 ? rng() : 0;
        const bool full = (trial&1) != 0;
        for(int y = 0; y < h; ++y)
        for(int x = 0; x < w; ++x)
        {
            unsigned char* p = expected.data()+padding+pitch*y+4*x;
            const int k = y*stride+2*x;
            if(trial%7 == 0) src[k] = src[k+1] = 255;
            if(trial%11 == 0) src[k] = src[k+1] = 0;
            over(p, outline, full ? src[k+1] : (std::max)(0, src[k+1]-src[k]));
            over(p, color, src[k]);
        }
        vsfm::StampPixels(dst.data()+padding,pitch,src.data(),stride,w,h,color,outline,full);
        if(dst != expected) return false;
    }
    return true;
}

// The reference uses the ordinary separable kernel. Check every byte,
// including the other plane and the padding after the last short row.
int main()
{
    if(!vsfm::HasAVX2()) return 77;
    std::mt19937 rng(1689);
    int tested = 0, skipped = 0;
    for(double sigma : {0.8, 1.5, 2.0, 2.7, 3.5, 4.2})
    {
        const GaussianKernel filter(sigma);
        for(int w=filter.width; w<=52; ++w)
        for(int h : {filter.width, 15, 24, 47, 48, 49})
        for(int plane=0; plane<=1; ++plane)
        for(int pattern=0; pattern<5; ++pattern)
        {
            const int width = pattern ? 1 + rng()%w : w;
            const int left = pattern == 1 ? w-width : rng()%(w-width+1), right = left+width;
            const int top = pattern ? rng()%h : 0, bottom = pattern ? top+1+rng()%(h-top) : h;
            std::vector<int> from(h,w), to(h,0);
            std::vector<unsigned char> buf(2*w*h+64);
            for(auto& value : buf) value = (unsigned char)rng();
            unsigned char* first = buf.data()+19;
            for(int y=0; y<h; ++y)
            {
                if(y>=top && y<bottom) { from[y] = left; to[y] = right; }
                for(int x=0; x<w; ++x)
                {
                    auto& v = first[2*(y*w+x)+plane];
                    if(x < from[y] || x >= to[y]) v = 0;
                    else if(pattern == 3) v = 255;
                    else if(pattern == 4) v = 0;
                }
            }
            auto expected = buf;
            const int r = filter.width/2;
            const int span = (std::min)(w,right+r) - (std::max)(0,left-r);
            const bool eligible = h<=48 && r<=5 && filter.kernel[0] &&
                                  (span<=16 || (w>=24 && span<=32));
            const bool done = vsfm::BlurNarrowStamp(first,plane,w,h,filter,left,right,top,bottom);
            if(done != eligible) return 1;
            if(done)
            {
                ++tested;
                if(!vsfm::BlurStamp(expected.data()+19,plane,w,h,filter,from,to)) return 1;
            }
            else ++skipped;
            if(buf != expected)
            {
                fprintf(stderr,"Mismatch at %dx%d, plane %d, sigma %.1f, pattern %d\n",
                        w,h,plane,sigma,pattern);
                return 1;
            }
        }
    }
    printf("Exact stamp blurs: %d, unchanged fallback buffers: %d\n",tested,skipped);
    if(!checkComposite(rng)) return 1;
    printf("Exact solid rows: 16384\n");
    printf("Exact two-layer composites: 8192\n");
    return 0;
}
