// Matches ParticleProtocol.h. Offsets and counts are in uint32 words.
struct Job {
    uvec4 paint;               // origin, shape, fill, border
    uint src, center;
    float shutter;
    uint maskRow;
    vec4 before, after;
};
layout(std430,binding=0) readonly buffer Jobs { uint words[]; };
layout(std430,binding=1) readonly buffer Atlas { uint atlas[]; };
layout(std430,binding=2) readonly buffer Bins { uint bins[]; };
layout(std430,binding=3) buffer Masks { uint masks[]; };
layout(std430,binding=4) buffer Pixels { uint pixels[]; };
layout(push_constant) uniform Config {
    uint count, width, height, pitch;
    uint left, top, atlasWords, binWords;
    uint solid, background, moving, side;
    uint cached, rotated, maskRows;
    uint paired, stride;
    float shutter;
    uint indices;
} cfg;
const uint WIDE=1, FULL=2, MOTION=4, FLAT=8;
ivec2 xy(uint pair) { return ivec2(int(pair << 16) >> 16, int(pair) >> 16); }
uint sample16(uint word, uint i) { return (word >> (16*(i&1))) & 65535u; }
uint sharp(uint src, uint i) { return sample16(atlas[src+8+(i>>1)],i); }

uint jobIndex(uint i)
{
    if(cfg.indices==0u) return bins[i];
    uint n=i-cfg.indices;
    uint base=cfg.indices+17u*(n/32u);
    return sample16(bins[base+1u+(n%32u)/2u],n) | (((bins[base]>>(n%32u))&1u)<<16u);
}

uvec4 read4(uint i)
{
    return uvec4(words[i],words[i+1],words[i+2],words[i+3]);
}

// Raw IPC jobs, or the private surface stream from Client::PackPair.
// A compact prefix contains shadow/body pairs, followed by individual
// non-motion paints. Both shaders use the same offsets and source rows.
Job readJob(uint id)
{
    Job job;
    if(cfg.stride==0u) {
        uint k=16u*id;
        job.paint=read4(k);
        job.src=words[k+4];
        job.center=words[k+5];
        job.shutter=uintBitsToFloat(words[k+6]);
        job.maskRow=words[k+7];
        job.before=uintBitsToFloat(read4(k+8));
        job.after=uintBitsToFloat(read4(k+12));
        return job;
    }
    uint prefix=cfg.paired;
    if(id>=prefix) {
        uint k=cfg.stride*(prefix/2u)+5u*(id-prefix);
        job.paint=read4(k);
        job.src=words[k+4];
        job.maskRow=0;
        return job;
    }
    uint k=cfg.stride*(id/2u);
    bool body=(id&1u)!=0;
    uvec4 geo=read4(k), colors=read4(k+4u);
#include "pair.inc"
    job.after=uintBitsToFloat(read4(k+8u));
    job.before=cfg.stride==16u ? uintBitsToFloat(read4(k+12u)) : vec4(-job.after.x,0,-job.after.z,0);
    job.shutter=cfg.shutter;
    return job;
}
