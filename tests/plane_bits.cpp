// cl /O2 /EHsc /std:c++17 tests\plane_bits.cpp
#include "../src/vsfilter/PlaneBits.h"
#include <algorithm>
#include <cstdio>
#include <vector>

template<int Bits>
bool Check()
{
    const int mask=(1<<Bits)-1;
    std::vector<uint16_t> source(65584), restored(source.size());
    std::vector<uint8_t> hi(source.size()), lo(source.size());
    size_t samples=0;
    for(size_t i=0; i<source.size(); ++i) source[i]=(uint16_t)((i*17389u+7)&mask);
    for(int offset=0; offset<16; ++offset)
    {
        for(int len=0; len<=66; ++len)
        {
            const int n=len==66 ? 65536 : len;
            const int x=offset+1, y=16-offset, z=2*offset+1;
            std::fill(hi.begin(),hi.begin()+n+40,0x73);
            std::fill(lo.begin(),lo.begin()+n+40,0x42);
            std::fill(restored.begin(),restored.begin()+n+40,0x4519);
            vsfm::SplitBits<Bits>(n,source.data()+x,hi.data()+y,lo.data()+z);
            vsfm::MergeBits<Bits>(n,restored.data()+y,hi.data()+y,lo.data()+z);
            for(int i=0; i<n; ++i)
            {
                unsigned v=source[x+i]<<(16-Bits);
                if(hi[y+i]!=(v>>8) || lo[z+i]!=(v&255) || restored[y+i]!=source[x+i]) return false;
                // A filter may independently edit the two planes.
                hi[y+i]^=177;
                lo[z+i]^=153;
            }
            vsfm::MergeBits<Bits>(n,restored.data()+y,hi.data()+y,lo.data()+z);
            for(int i=0; i<n; ++i)
                if(restored[y+i]!=(((hi[y+i]<<8)|lo[z+i])>>(16-Bits))) return false;
            if(hi[y-1]!=0x73 || hi[y+n]!=0x73 || lo[z-1]!=0x42 || lo[z+n]!=0x42 ||
               restored[y-1]!=0x4519 || restored[y+n]!=0x4519) return false;
            samples+=n;
        }
    }
    std::printf("%dbit %zu samples ok\n",Bits,samples);
    return true;
}
int main()
{
    return Check<10>() && Check<12>() && Check<14>() && Check<16>() ? 0 : 1;
}
