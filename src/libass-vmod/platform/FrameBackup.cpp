#include "Compat.h"
#include "../../subtitles/Parallel.h"

namespace vmod {
void FrameBackup::Save(void* dst, const RECT& area)
{
    const int left = std::max(0,(int)area.left), right = std::min(width,(int)area.right);
    const int top = std::max(0,(int)area.top), bottom = std::min(height,(int)area.bottom);
    if(left >= right || top >= bottom || !Prepare(dst)) return;
    // A large region can cover the whole video. Assign disjoint rows
    // only after both allocations, and join before the painter starts.
    vsfm::ParallelRows(bottom-top,right-left,[&](int first, int last) {
        for(int y=top+first; y<top+last; ++y) SaveRow(y,left,right);
    },32,128*1024);
}
}
