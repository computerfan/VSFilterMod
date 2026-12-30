// Light that is worked out before it goes onto the frame: three floats for a pixel, blue, green, red
layout(std430, binding = 3) buffer Field { float field[]; };

struct Box { int x0, y0, x1, y1; };
bool within(Box b, int x, int y) { return x >= b.x0 && y >= b.y0 && x < b.x1 && y < b.y1; }
vec3 light(uint at) { return vec3(field[at], field[at + 1], field[at + 2]); }
// between the centres of cells, which lie at `from`
vec3 cellOf(uint from, ivec2 cells, ivec2 c) { c = clamp(c, ivec2(0), cells - 1); return light(from + 3 * uint(c.y * cells.x + c.x)); }
vec3 between(uint from, ivec2 cells, vec2 at)
{
    vec2 f = floor(at);
    ivec2 c = ivec2(f);
    f = at - f;
    return mix(mix(cellOf(from, cells, c), cellOf(from, cells, c + ivec2(1, 0)), f.x), mix(cellOf(from, cells, c + ivec2(0, 1)), cellOf(from, cells, c + ivec2(1, 1)), f.x), f.y);
}
// that of the rays at the pixel c, where a cell is f x f of them
vec3 rayAt(uint from, ivec2 cells, int f, ivec2 c) { return f == 1 ? cellOf(from, cells, c) : between(from, cells, (vec2(c) + 0.5) / float(f) - 0.5); }
void keep(uint at, vec3 l) { field[at] = l.x; field[at + 1] = l.y; field[at + 2] = l.z; }
