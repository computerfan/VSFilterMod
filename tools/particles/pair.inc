// In readJob on both backends. See Client::PackPair. Four words
// describe two positions and mask addresses, four more both paints.
// Only the shutter parameters follow, shared by the entire pair.
    uint tag=(colors.w>>(body ? 26u : 22u))&15u;
    uint reach=tag&3u;
    uint data=body ? geo.w : geo.z;
    uint src=data&0x1fffffu;
    bool reuse=(colors.w&0x40000000u)!=0u;
    bool fill=(colors.w>>31)!=0u;
    job.paint.x=body ? geo.y : geo.x;
    job.paint.z=body ? colors.y : fill ? colors.x : 0u;
    job.paint.w=body ? colors.z : fill ? 0u : colors.x;
    job.src=src;
    job.maskRow=colors.w&0x3fffffu;
    job.center=0u;
    uint shape=(tag&4u)<<23;
    if(reach!=0u) {
        uint left=(data>>21)&127u;
        shape|=atlas[src-2u] | (reach<<20) | ((tag&8u)<<24) | (data&0xf0000000u);
        job.center=(data>>28)==1u ? left : atlas[src-1u];
        job.src|=(left<<24) | (body && reuse ? 0x80000000u : 0u);
        if(!body && !reuse) job.maskRow-=((shape>>8)&255u)+2u*(((shape>>16)&15u)+reach);
    } else {
        shape|=(1u+((data>>21)&31u)) | ((1u+((data>>26)&31u))<<8);
    }
    job.paint.y=shape;
