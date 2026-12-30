// The pieces of words, as CanvasProtocol.h lays them out in data[]
layout(std430, binding = 0) readonly buffer Data { uint data[]; };

const uint SIDE = 32, SQUARE = 4, PIECE = 13;
const uint FILL = 0, OUTER = 1, RIM = 2, SHARE = 4, COLOURS = 8, MASK = 16, KEEP = 32, ATOP = 64;

uint over255(uint x) { x += 128; return (x + (x >> 8)) >> 8; } // Of255
uvec3 over255(uvec3 x) { x += 128; return (x + (x >> 8)) >> 8; }

// blue, green, red
uvec3 channels(uint c) { return uvec3(c & 255, c >> 8 & 255, c >> 16 & 255); }

bool outside(ivec2 at, ivec2 size) { return any(lessThan(at, ivec2(0))) || any(greaterThanEqual(at, size)); }

// How much of its pixel c the piece at p covers, with its clip: that of the body, that of the body and the border in one, or
// what the border has more
uint covered(uint p, ivec2 c)
{
    uint cover = data[p + 4] + uint(c.y) * data[p + 5] + uint(c.x);
    uint two = data[cover >> 1] >> (cover & 1) * 16;
    uint flags = data[p + 6], kind = flags & 3;
    uint body = two & 255, all = two >> 8 & 255;
    uint a = kind == FILL ? body : kind == OUTER ? all : all - min(all, body);
    if(a != 0 && (flags & MASK) != 0)
    {
        uint m = data[p + 11] * 4 + uint(c.y) * data[p + 2] + uint(c.x);
        a = over255(a * (data[m >> 2] >> (m & 3) * 8 & 255));
    }
    return a;
}

// and its colour there, with its opacity
uint colourOf(uint p, ivec2 c)
{
    return (data[p + 6] & COLOURS) != 0 ? data[data[p + 7] + uint(c.y) * data[p + 2] + uint(c.x)] : c.x < int(data[p + 10]) ? data[p + 8] : data[p + 9];
}
