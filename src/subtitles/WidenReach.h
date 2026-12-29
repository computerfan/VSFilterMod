#pragma once

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace vsfm {
// A span [a,b) is covered at distance d by [c,e) one row nearer when
// pen[d-1]-pen[d] >= max(c-a,b-e). Left of the first span's centre,
// b-e dominates and decreases as the neighbour moves right. To the
// right, c-a dominates and increases. Only the two adjacent centres
// matter. Merge both rows once to find the neighbours in both directions.
template<class Buffer>
void WidenReach(const Buffer& spans, const size_t* at, int rows, const int* pen, int ry,
                int* up, int* down, std::vector<int>& below)
{
    int most=0;
    for(int d=1; d<=ry; ++d) most=(std::max)(most,pen[d-1]-pen[d]);
    // distance[k] is the last step strictly smaller than k. Pad the
    // zero side for the common case of at most one pixel's displacement
    // (8 subpixels), so we can look up both signed differences directly.
    const int pad = (std::min)(most,8);
    below.assign(pad+most+2,0);
    int* distance = below.data()+pad;
    for(int d=1; d<=ry; ++d) distance[1+pen[d-1]-pen[d]] = d;
    for(int k=2; k<=most; ++k) distance[k] = (std::max)(distance[k],distance[k-1]);
    auto reach = [&](int64_t need) {
        return need <= 0 ? 0 : need > most ? ry : distance[need];
    };
    std::fill(up,up+at[1],ry);
    std::fill(down+at[rows-1],down+at[rows],ry);
    for(int r=1; r<rows; ++r)
    {
        size_t i=at[r-1], j=at[r];
        const size_t m=at[r], n=at[r+1];
        // Absent neighbours must not shorten the pen's reach. X is
        // stored in the low 32 bits. Widen before computing differences.
        int64_t lastA=-INT64_C(0x100000000), lastB=lastA;
        while(i<m && j<n)
        {
            const int64_t a=uint32_t(spans[i].first), b=uint32_t(spans[i].second);
            const int64_t c=uint32_t(spans[j].first), e=uint32_t(spans[j].second);
            // With a wide enough span and two small shifts, each centre
            // lies in the other span. All other neighbours are disjoint:
            // each needs at least b-c or e-a, both >= pad. This pair
            // needs at most pad and can leave both streams together.
            const int64_t x=c-a, y=b-e;
            if((b-a>=2*pad) & (uint64_t(x+pad)<=2u*pad) & (uint64_t(y+pad)<=2u*pad))
            {
                down[i++] = distance[(std::max)(int(x),int(y))];
                up[j++] = distance[-(std::min)(int(x),int(y))];
                lastA=b;
                lastB=e;
            }
            else if(a+b <= c+e)
            {
                down[i++] = reach((std::min)(c-a,b-lastB));
                lastA=b;
            }
            else
            {
                up[j++] = reach((std::min)(a-c,e-lastA));
                lastB=e;
            }
        }
        for(; i<m; ++i) down[i] = reach(int64_t(uint32_t(spans[i].second))-lastB);
        for(; j<n; ++j) up[j] = reach(int64_t(uint32_t(spans[j].second))-lastA);
    }
}
}
