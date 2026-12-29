#pragma once

class PlainBatch;
namespace vmod {
// For tightly packed BGRX or opaque BGRA frames. The caller owns the video, so
// even a late failure must not leave part of the subtitles in its buffer.
// Preserve one expanding interval per row before that row is painted.
// Overlapping shadows, bodies and layers must save the original pixels once.
class FrameBackup
{
    struct Row { int left, right; };
    std::vector<Row> rows;
    std::vector<uint32_t>* scratch = nullptr;
    uint32_t* video = nullptr;
    int width = 0, height = 0;

public:
#ifdef _M_X64
    PlainBatch* plain = nullptr;
#endif
    FrameBackup() = default;
    FrameBackup(const FrameBackup&) = delete;
    FrameBackup& operator=(const FrameBackup&) = delete;

    void Begin(void* pixels, int w, int h, std::vector<uint32_t>& frame)
    {
        width = w;
        height = h;
        scratch = &frame;
        video = static_cast<uint32_t*>(pixels);
    }

    // Allocate before starting any workers. Groups have their own surfaces.
    bool Prepare(void* dst)
    {
        if(!video || dst != video) return false;
        if(rows.empty())
        {
            scratch->resize(size_t(width)*height);
            rows.resize(height,Row{0,0});
        }
        return true;
    }

    // Only for disjoint rows already clipped to the video.
    void SaveRow(int y, int left, int right)
    {
        Row& r = rows[y];
        const size_t base = size_t(y)*width;
        auto save = [&](int a, int b) {
            memcpy(scratch->data()+base+a,video+base+a,size_t(b-a)*4);
        };
        if(!r.right)
        {
            save(left,right);
            r = {left,right};
        }
        else
        {
            if(left < r.left) { save(left,r.left); r.left = left; }
            if(right > r.right) { save(r.right,right); r.right = right; }
        }
    }

    void Save(void* dst, const RECT& area);

    void Commit() { video = nullptr; }
    ~FrameBackup()
    {
        if(!video) return;
        for(size_t y=0; y<rows.size(); ++y)
        {
            const Row& r = rows[y];
            if(!r.right) continue;
            const size_t at = y*width+r.left;
            memcpy(video+at,scratch->data()+at,size_t(r.right-r.left)*4);
        }
    }
};
}
