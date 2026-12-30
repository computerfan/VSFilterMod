// Standalone x64 AVX2 test. All coverage, level and ink opacity values,
// then short, unaligned and clipped slices of both coverage planes.
#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <random>
#include <vector>
#include "../src/subtitles/MaskRamp.h"

static uint32_t mix(uint32_t d, uint32_t color, unsigned coverage, unsigned opacity)
{
    const unsigned a = (coverage * opacity + 127) / 255;
    color &= 0xffffff;
    uint32_t out = 0;
    for(unsigned shift = 0; shift != 32; shift += 8)
    {
        unsigned x = (d >> shift) & 255, y = (color >> shift) & 255;
        out |= ((x * (255-a) + y * a + 127) / 255) << shift;
    }
    return out;
}

int main()
{
    std::mt19937 random(0x5974128u);
    unsigned long long checked = 0;
    for(int shift : {0, 8, 16, 24})
    for(int op = 0; op < 256; ++op)
    {
        const uint32_t color = (random() & 0xffffff) | (uint32_t(op) << 24);
        int table[256];
        for(int k = 0; k < 256; ++k)
        {
            const double t = double(shift == 24 ? 255-k : k) / 255.0;
            table[k] = op * int(t * 256) >> 8;
        }
        if(!vsfm::IsMaskRamp(table,color,shift)) return 2;
        for(auto& entry : table)
        {
            entry ^= 1;
            if(vsfm::IsMaskRamp(table,color,shift)) return 3;
            entry ^= 1;
        }
        const int n = shift == 24 ? 65536 : int(random() % 615);
        const int offset = int(random() % 32);
        std::vector<uint32_t> initial(offset+n+17), matte(initial.size());
        std::vector<unsigned char> src(2 * initial.size());
        for(auto& u : initial) u = random();
        for(auto& u : matte) u = random();
        for(auto& u : src) u = (unsigned char)random();
        for(bool body : {true,false})
        {
            if(shift == 24)
                for(int i = 0; i < n; ++i)
                {
                    const int j = offset + i;
                    matte[j] = (matte[j] & 0xffffff) | (uint32_t(i >> 8) << 24);
                    src[2*j] = body ? (unsigned char)i : 0;
                    src[2*j+1] = body ? 0 : (unsigned char)i;
                }
            auto got = initial, expected = initial;
            auto* dst = (unsigned char*)(got.data()+offset);
            auto* cov = src.data()+2*offset;
            auto* alpha = (unsigned char*)(matte.data()+offset);
            const int done = body ? vsfm::MaskRampPixels<true>(dst,cov,alpha,n,color,shift)
                                  : vsfm::MaskRampPixels<false>(dst,cov,alpha,n,color,shift);
            if(done != (op ? n - n%16 : n)) return 4;
            for(int i = offset; i < offset+done; ++i)
            {
                int k = body ? src[2*i] : (std::max)(0,src[2*i+1]-src[2*i]);
                expected[i] = mix(expected[i],color,k,table[(matte[i] >> shift) & 255]);
            }
            if(got != expected)
            {
                auto i = std::mismatch(got.begin(),got.end(),expected.begin()).first - got.begin();
                std::printf("shift=%d opacity=%d body=%d first=%td\n",shift,op,body,i);
                return 5;
            }
            checked += done;
        }
    }
    std::printf("%llu mask pixels, 262144 negative tables and all guards matched\n",checked);
}
