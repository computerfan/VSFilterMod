#include "../platform/Compat.h"

#define CHECK(expr) do { if(!(expr)) { fprintf(stderr,"Failed: %s\n",#expr); return 1; } } while(0)

int main()
{
    const int w = 17, h = 9;
    std::vector<uint32_t> video(w*h+2), scratch;
    for(size_t i=0; i<video.size(); ++i) video[i] = (uint32_t)i * 0x8174aa23u;
    const auto initial = video;
    uint32_t* data = video.data()+1;
    for(int commit=0; commit<=1; ++commit)
    {
        {
            vmod::FrameBackup backup;
            backup.Begin(data,w,h,scratch);
            SubPicDesc surface;
            surface.backup = &backup;
            surface.bits = video.data();
            surface.Preserve(CRect(0,0,w,h)); // separate intermediate surface
            surface.bits = data;
            surface.Preserve(CRect(4,2,1,7));
            surface.Preserve(CRect(8,h,9,h+2));
            if(!commit) CHECK(scratch.empty());
            const CRect areas[] = { {6,2,9,5}, {1,0,3,5}, {13,4,16,7}, {2,2,14,6},
                                    {-5,-8,2,1}, {w-1,h-1,w+10,h+1}, {3,3,8,5}, {3,3,8,5} };
            for(const CRect& r : areas)
            {
                surface.Preserve(r);
                const CRect part = r & CRect(0,0,w,h);
                for(int y=part.top; y<part.bottom; ++y)
                    for(int x=part.left; x<part.right; ++x) data[y*w+x] += 0x40010002u;
            }
            CHECK(video != initial && scratch.size() == w*h);
            if(commit) backup.Commit();
        }
        CHECK((video != initial) == bool(commit));
        CHECK(video.front() == initial.front() && video.back() == initial.back());
        CHECK(data[7*w+8] == initial[7*w+9]);
    }
    return 0;
}
