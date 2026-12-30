// Adapted from qwe7989199/VSFilterMod, PR #11 (608d2d9), GPL-2.0-or-later.
// Matches ParticleData.h. Offsets and counts are in uint32 words.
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
    uint rotated, maskRows;
    uint patches, packedPixels;
} cfg;
const uint WIDE=1, FULL=2, MOTION=4, FLAT=8;
ivec2 xy(uint pair) { return ivec2(int(pair << 16) >> 16, int(pair) >> 16); }
uint sample16(uint word, uint i) { return (word >> (16*(i&1))) & 65535u; }
uint sharp(uint src, uint i) { return sample16(atlas[src+8+(i>>1)],i); }

uvec4 read4(uint i)
{
    return uvec4(words[i],words[i+1],words[i+2],words[i+3]);
}

Job readJob(uint id)
{
    Job job;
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
