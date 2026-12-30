#include "../src/subtitles/LayerClear.h"
#include <cstdio>
#include <vector>
#include <cstdint>
#include <random>

int main()
{
    std::mt19937 rng(177013);
    int cases = 0;
    for(int w : {1, 7, 16, 17, 63, 64, 127, 128, 129, 212, 319, 640, 1536, 1919, 1920, 3840, 4097})
        for(int prefix = 0; prefix < 16; ++prefix)
            for(int gap : {0, 1, 4, 15, 19, 32, 127})
            {
                const int h = 7 + int(rng() % 22), stride = w + gap;
                std::vector<uint32_t> src(prefix + stride * h + 63, 0x5c555152u);
                auto ref = src;
                for(int y = 0; y < h; ++y)
                    std::fill_n(ref.begin() + prefix + stride * y, w, 0xff000000u);
                for(bool stream : {false, true})
                {
                    auto data = src;
                    const int split = int(rng() % (h+1));
                    auto* p = data.data() + prefix;
                    vsfm::ClearLayerRows(p + split * stride, stride, w, h - split, stream);
                    vsfm::ClearLayerRows(p, stride, w, split, stream);
                    if(data != ref)
                    {
                        std::fprintf(stderr, "w=%d prefix=%d gap=%d stream=%d\n", w, prefix, gap, int(stream));
                        return 1;
                    }
                    ++cases;
                }
            }
    std::printf("%d layer clear cases passed\n", cases);
    return 0;
}
