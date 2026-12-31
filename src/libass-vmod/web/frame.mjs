// Whole frames on the GPU: subtitles/CanvasClient.cpp writes the pieces of a frame and the list of passes, and here is what
// goes through them. The shaders are those of tools/canvas and tools/glass in WGSL, which has no doubles: glass and the modes
// colour and luminosity are worked out in floats. The finished picture goes back to the CPU, or stays here and becomes an
// ImageBitmap (take), which never leaves the GPU's memory on its way to a page.
import { send } from './light.mjs';
const shader = `
struct Push { v: array<vec4u, 5> };
@group(0) @binding(0) var<storage, read> data: array<u32>;
@group(0) @binding(1) var<storage, read_write> picture: array<u32>;
@group(0) @binding(2) var<storage, read> tables: array<u32>;
@group(0) @binding(3) var<storage, read_write> field: array<u32>;
@group(0) @binding(4) var<uniform> push: Push;

const SIDE = 32u;
const FILL = 0u; const OUTER = 1u; const SHARE = 4u; const COLOURS = 8u; const MASK = 16u; const KEEP = 32u; const ATOP = 64u;
const FINE = 128u; const DEEP = 4194304u; const PAINTED = 8388608u;

fn n(i: u32) -> u32 { return push.v[i >> 2u][i & 3u]; }
fn s(i: u32) -> i32 { return bitcast<i32>(n(i)); }
fn r(i: u32) -> f32 { return bitcast<f32>(n(i)); }
fn di(i: u32) -> i32 { return bitcast<i32>(data[i]); }
fn df(i: u32) -> f32 { return bitcast<f32>(data[i]); }

fn light(at: u32) -> vec3f { return vec3f(bitcast<f32>(field[at]), bitcast<f32>(field[at + 1u]), bitcast<f32>(field[at + 2u])); }
fn keep(at: u32, l: vec3f) { field[at] = bitcast<u32>(l.x); field[at + 1u] = bitcast<u32>(l.y); field[at + 2u] = bitcast<u32>(l.z); }
// a box of four values from the i-th on
fn box(i: u32) -> vec4i { return vec4i(s(i), s(i + 1u), s(i + 2u), s(i + 3u)); }
fn within(b: vec4i, x: i32, y: i32) -> bool { return x >= b.x && y >= b.y && x < b.z && y < b.w; }
fn outside(at: vec2i, size: vec2i) -> bool { return at.x < 0 || at.y < 0 || at.x >= size.x || at.y >= size.y; }

fn cellOf(at: u32, cells: vec2i, c0: vec2i) -> vec3f { let c = clamp(c0, vec2i(0), cells - 1); return light(at + 3u * u32(c.y * cells.x + c.x)); }
fn rayAt(at: u32, cells: vec2i, f: i32, c0: vec2i) -> vec3f {
  if (f == 1) { return cellOf(at, cells, c0); }
  let q = (vec2f(c0) + 0.5) / f32(f) - 0.5; let w = floor(q); let c = vec2i(w); let g = q - w;
  return mix(mix(cellOf(at, cells, c), cellOf(at, cells, c + vec2i(1, 0)), g.x), mix(cellOf(at, cells, c + vec2i(0, 1)), cellOf(at, cells, c + vec2i(1, 1)), g.x), g.y);
}

fn over255(x0: u32) -> u32 { let x = x0 + 128u; return (x + (x >> 8u)) >> 8u; }
fn over255v(x0: vec3u) -> vec3u { let x = x0 + 128u; return (x + (x >> vec3u(8u))) >> vec3u(8u); }
fn channels(c: u32) -> vec3u { return vec3u(c & 255u, (c >> 8u) & 255u, (c >> 16u) & 255u); }

// the two bytes of coverage, or the one number of a deep one
fn coverage(p: u32, c: vec2i) -> u32 {
  let cover = data[p + 4u] + u32(c.y) * data[p + 5u] + u32(c.x);
  return (data[cover >> 1u] >> ((cover & 1u) * 16u)) & 65535u;
}
fn covered(p: u32, c: vec2i) -> u32 {
  let two = coverage(p, c);
  let flags = data[p + 6u]; let kind = flags & 3u;
  if ((flags & DEEP) != 0u) { return two >> 8u; }
  let body = two & 255u; let whole = (two >> 8u) & 255u;
  var a = whole - min(whole, body);
  if (kind == FILL) { a = body; } else if (kind == OUTER) { a = whole; }
  if (a != 0u && (flags & MASK) != 0u) {
    let m = data[p + 11u] * 4u + u32(c.y) * data[p + 2u] + u32(c.x);
    a = over255(a * ((data[m >> 2u] >> ((m & 3u) * 8u)) & 255u));
  }
  return a;
}
// four numbers of 16 bits, 0 to 1
fn four(at: u32) -> vec4f { return vec4f(unpack2x16unorm(data[at]), unpack2x16unorm(data[at + 1u])); }
fn fineColour(p: u32, c: vec2i) -> vec4f {
  if ((data[p + 6u] & COLOURS) != 0u) { return four(data[p + 7u] + 2u * (u32(c.y) * data[p + 2u] + u32(c.x))); }
  return four(data[p + 7u] + select(2u, 0u, c.x < di(p + 10u)));
}
fn colourOf(p: u32, c: vec2i) -> u32 {
  if ((data[p + 6u] & FINE) != 0u) { return pack4x8unorm(fineColour(p, c)); }
  if ((data[p + 6u] & COLOURS) != 0u) { return data[data[p + 7u] + u32(c.y) * data[p + 2u] + u32(c.x)]; }
  if (c.x < di(p + 10u)) { return data[p + 8u]; }
  return data[p + 9u];
}

// ---- pieces onto the picture
const bayer = array<f32, 16>(0.5, 8.5, 2.5, 10.5, 12.5, 4.5, 14.5, 6.5, 3.5, 11.5, 1.5, 9.5, 15.5, 7.5, 13.5, 5.5);
fn div255(x0: vec3u) -> vec3u { let x = x0 + 1u; return (x + (x >> vec3u(8u))) >> vec3u(8u); }
fn lum(c: vec3f) -> f32 { return 0.3 * c.x + 0.59 * c.y + 0.11 * c.z; }
fn withLum(c: vec3f, l: f32) -> vec3f {
  var q = c + (l - lum(c));
  let L = lum(q); let lo = min(q.x, min(q.y, q.z)); let hi = max(q.x, max(q.y, q.z));
  if (lo < 0.0 && L - lo > 1e-6) { q = L + (q - L) * L / (L - lo); }
  if (hi > 1.0 && hi - L > 1e-6) { q = L + (q - L) * (1.0 - L) / (hi - L); }
  return q;
}
fn looked(table: u32, below: u32, colour: u32) -> u32 { let at = (table << 16u) | (below << 8u) | colour; return (tables[at >> 2u] >> ((at & 3u) * 8u)) & 255u; }
fn mixed(mode: u32, d: vec3u, c: vec3u) -> vec3u {
  switch (mode) {
    case 1u: { return select(255u - 2u * div255((255u - c) * (255u - d)), 2u * div255(c * d), d < vec3u(128u)); }
    case 2u: { return min(c + d, vec3u(255u)); }
    case 3u: { return d - min(c, d); }
    case 4u: { return div255(c * d); }
    case 5u: { return 255u - div255((255u - c) * (255u - d)); }
    case 6u: { return max(c, d) - min(c, d); }
    case 7u: { return c - min(c, d); }
    case 8u: { return c - min(c, 255u - d); }
    case 11u, 12u: {
      let a = vec3f(c.zyx) / 255.0; let b = vec3f(d.zyx) / 255.0;
      var q: vec3f;
      if (mode == 11u) { q = withLum(a, lum(b)); } else { q = withLum(b, lum(a)); }
      return vec3u(clamp(q, vec3f(0.0), vec3f(1.0)) * 255.0 + 0.5).zyx;
    }
    case 9u, 10u, 13u, 14u: {
      let t = select(mode - 11u, mode - 9u, mode < 11u);
      return vec3u(looked(t, d.x, c.x), looked(t, d.y, c.y), looked(t, d.z, c.z));
    }
    default: { return c; }
  }
}
fn shows(d: vec3u, b: vec3u) -> u32 {
  let lower = b * 255u / max(d, vec3u(1u));
  let upper = select((255u - b) * 255u / max(255u - d, vec3u(1u)), vec3u(255u), d == vec3u(255u));
  let part = select(lower, upper, b >= d);
  return (part.x + part.y + part.z) / 3u;
}
fn left(was: u32, d: vec3u, b: vec3u, a: u32) -> u32 { return was * (65025u - a * (255u - shows(d, b))) / 65025u; }
// where in an even pattern of 8 x 8 a pixel is, 0 to 1
fn threshold(x: u32, y: u32) -> f32 {
  let a = x ^ y;
  return (f32(((a & 1u) << 5u) | ((y & 1u) << 4u) | ((a & 2u) << 2u) | ((y & 2u) << 1u) | ((a & 4u) >> 1u) | ((y & 4u) >> 2u)) + 0.5) / 64.0;
}
fn holding(c: vec3u, alpha: u32) -> u32 { return max(255u - alpha, max(c.x, max(c.y, c.z))); }

@compute @workgroup_size(8, 8) fn lay(@builtin(local_invocation_id) id: vec3u, @builtin(workgroup_id) g: vec3u) {
  let at = id.xy + 8u * vec2u(g.y & 3u, g.y >> 2u);
  let square = n(0u) + g.x * 4u;
  let pixel = (data[square + 3u] * SIDE + at.y) * SIDE + at.x;
  let place = data[square]; let first = data[square + 1u]; let end = first + data[square + 2u];
  let q = vec2i(vec2u(place & 0xffffu, place >> 16u) * SIDE + at);
  let dither = bayer[(u32(q.y) & 3u) * 4u + (u32(q.x) & 3u)] / 16.0;
  let now = picture[pixel];
  var d = channels(now);
  var before = d;
  var alpha = now >> 24u;
  for (var i = first; i < end; i++) {
    let p = data[i];
    let c = q - vec2i(di(p), di(p + 1u));
    if (outside(c, vec2i(di(p + 2u), di(p + 3u)))) { continue; }
    let flags = data[p + 6u]; let mode = (flags >> 8u) & 255u;
    if (mode == 101u) {
      let l = df(p + 12u) * light(data[p + 4u] + 3u * (u32(c.y) * data[p + 5u] + u32(c.x)));
      if (l.x + l.y + l.z < 1.0 / 8192.0) { continue; }
      let lit = min(d + vec3u((1.0 - exp(-l)) * vec3f(255u - d) + dither), vec3u(255u));
      if ((flags & SHARE) != 0u && any(lit != d)) { alpha = left(alpha, d, lit, 255u); }
      d = lit;
      continue;
    }
    if (mode == 102u || mode == 103u) {
      let letters = data[p + 9u]; let was = data[p + 10u];
      let on = q - vec2i(di(letters), di(letters + 1u)); let size = vec2i(di(letters + 2u), di(letters + 3u));
      let over = !outside(on, size);
      if (over && was != 0u) { before = channels(field[was + u32(on.y * size.x + on.x)]); }
      let strength = df(p + 12u);
      var lit: vec3u;
      if (mode == 103u) {
        let l = max(light(data[p + 4u] + 3u * (u32(c.y) * data[p + 5u] + u32(c.x))), vec3f(0.0));
        if (l.x + l.y + l.z <= 0.0) { continue; }
        lit = min(d + vec3u(min(l * strength, vec3f(1.0)) * vec3f(255u - select(d, before, over)) + dither), vec3u(255u));
      } else {
        let l = rayAt(data[p + 4u], vec2i(di(p + 5u), i32(data[p + 8u] >> 8u)), i32(data[p + 8u] & 255u), c);
        if (l.x + l.y + l.z <= 0.0) { continue; }
        var hide = 1.0;
        if (over) { hide = 1.0 - f32(covered(letters, on)) / 255.0; }
        if (hide <= 0.0) { continue; }
        let away = length(vec2f(c) + 0.5 - vec2f(df(p + 7u), df(p + 11u)));
        let glow = 1.0 - exp(-l * (away * strength));
        lit = min(d + vec3u(hide * glow * vec3f(255u - select(d, before, hide < 1.0)) + dither), vec3u(255u));
        before = min(before + vec3u(glow * vec3f(255u - before) + dither), vec3u(255u));
      }
      if ((flags & SHARE) != 0u && any(lit != d)) { alpha = left(alpha, d, lit, 255u); }
      d = lit;
      continue;
    }
    if (mode == 104u) {
      let slot = data[data[p + 4u] + (place >> 16u) * data[p + 5u] + (place & 0xffffu)];
      let had = picture[(slot * SIDE + at.y) * SIDE + at.x];
      if (had == 0xff000000u) { continue; }
      let src = channels(had); let how = data[p + 7u]; var rest = had >> 24u;
      if (how == 0u) { d = min(d * rest / 255u + src, vec3u(255u)); }
      else {
        let a = holding(src, rest);
        if (a == 0u) { continue; }
        let b = mixed(how, d, min(src * 255u / a, vec3u(255u)));
        if ((flags & SHARE) != 0u) { rest = 255u - a * (255u - shows(d, b)) / 255u; } else { rest = 255u - a; }
        d = (d * (255u - a) + b * a) / 255u;
      }
      alpha = alpha * rest / 255u;
      continue;
    }
    if ((flags & KEEP) != 0u) { before = d; }
    var a: u32; var src: vec3u;
    if ((flags & (FINE | PAINTED)) != 0u) {
      var part: f32; var ink: vec3f; var up = dither; var down = dither;
      if ((flags & PAINTED) != 0u) {
        let own = four(data[p + 7u] + 2u * (u32(c.y) * data[p + 2u] + u32(c.x)));
        if (own.w <= 0.0) { continue; }
        ink = min(own.zyx / own.w, vec3f(1.0)) * 255.0; part = own.w * df(p + 12u);
      } else {
        if ((flags & DEEP) != 0u) { part = f32(coverage(p, c)) / 65280.0; } else { part = f32(covered(p, c)) / 255.0; }
        if (part <= 0.0) { continue; }
        let own = fineColour(p, c);
        ink = own.xyz * 255.0; part *= own.w;
        up = threshold(u32(q.x) + ((flags >> 16u) & 7u), u32(q.y) + ((flags >> 19u) & 7u)); down = 1.0 - up;
      }
      if (part <= 0.0) { continue; }
      let whole = mode == 0u || ((flags & ATOP) == 0u && (mode == 2u || mode == 5u || (flags & FINE) != 0u));
      if (whole) {
        let base = vec3f(d);
        if (mode == 2u) { ink = min(ink + base, vec3f(255.0)); }
        else if (mode == 5u) { ink = 255.0 - (255.0 - ink) * (255.0 - base) / 255.0; }
        else if (mode != 0u) { ink = vec3f(mixed(mode, d, vec3u(ink + 0.5))); }
        var rest = u32(f32(alpha) * (1.0 - part) + down);
        if ((flags & SHARE) != 0u) { rest = left(alpha, d, vec3u(ink + 0.5), u32(part * 255.0 + 0.5)); }
        d = min(vec3u(base + (ink - base) * part + up), vec3u(255u));
        alpha = rest;
        continue;
      }
      src = vec3u(ink + 0.5); a = u32(part * 255.0 + select(0.5, up, (flags & FINE) != 0u));
    } else {
      a = covered(p, c);
      if (a == 0u) { continue; }
      let colour = colourOf(p, c);
      a = over255(a * (colour >> 24u));
      src = channels(colour);
    }
    if ((flags & ATOP) != 0u) {
      let holds = holding(d, alpha);
      if (holds == 0u) { continue; }
      src = mixed(mode, min(d * 255u / holds, vec3u(255u)), src) * holds / 255u;
      d = select(d - (d - min(d, src)) * a / 255u, d + (src - min(d, src)) * a / 255u, src > d);
      continue;
    }
    if (mode != 0u) { src = mixed(mode, d, src); }
    var rest = over255(alpha * (255u - a));
    if ((flags & SHARE) != 0u) { rest = left(alpha, d, src, a); }
    d = over255v(d * (255u - a) + src * a);
    alpha = rest;
  }
  picture[pixel] = d.x | (d.y << 8u) | (d.z << 16u) | (alpha << 24u);
}

// ---- glows
@compute @workgroup_size(8, 8) fn glowLight(@builtin(local_invocation_id) id: vec3u, @builtin(workgroup_id) g: vec3u) {
  let at = vec2i(id.xy + 8u * vec2u(g.y & 3u, g.y >> 2u));
  let square = n(0u) + g.x * 4u; let place = data[square]; let first = data[square + 1u]; let end = first + 2u * data[square + 2u];
  let q = vec2i(vec2u(place & 0xffffu, place >> 16u) * SIDE) + at; let f = q - vec2i(s(3u), s(4u));
  if (!within(box(5u), f.x, f.y)) { return; }
  var sum = vec3f(0.0);
  for (var i = first; i < end; i += 2u) {
    let p = data[i]; let c = q - vec2i(di(p), di(p + 1u));
    if (outside(c, vec2i(di(p + 2u), di(p + 3u)))) { continue; }
    let a = covered(p, c);
    if (a == 0u) { continue; }
    let colour = colourOf(p, c);
    sum += f32(a) * f32(colour >> 24u) / 16581375.0 * vec3f(channels(colour)) * df(i + 1u);
  }
  keep(n(1u) + 3u * u32(f.y * s(2u) + f.x), sum);
}
fn finer(x: i32, y: i32) -> vec3f { if (!within(box(3u), x, y)) { return vec3f(0.0); } return light(n(0u) + 3u * u32(y * s(1u) + x)); }
@compute @workgroup_size(8, 8) fn glowHalf(@builtin(global_invocation_id) id: vec3u) {
  let w = box(9u); let q = vec2i(id.xy) + w.xy;
  if (q.x >= w.z || q.y >= w.w) { return; }
  let a = 2 * q; let b = min(a + 1, vec2i(s(1u), s(2u)) - 1);
  keep(n(7u) + 3u * u32(q.y * s(8u) + q.x), 0.25 * (finer(a.x, a.y) + finer(b.x, a.y) + finer(a.x, b.y) + finer(b.x, b.y)));
}
@compute @workgroup_size(8, 8) fn glowBlur(@builtin(global_invocation_id) id: vec3u) {
  let had = box(2u); let w = box(7u); let q = vec2i(id.xy) + w.xy; let radius = s(11u); let down = n(13u) != 0u; let width = s(1u);
  if (q.x >= w.z || q.y >= w.w) { return; }
  let at = select(q.x, q.y, down); let low = select(had.x, had.y, down); let high = select(had.z, had.w, down);
  let first = max(-radius, low - at); let last = min(radius, high - 1 - at); let pitch = select(1, width, down);
  var src0 = n(0u) + 3u * u32(q.y * width + q.x + first * pitch); var weight = n(12u) + u32(first + radius);
  var sum = vec3f(0.0);
  for (var k = first; k <= last; k++) { sum += light(src0) * df(weight); src0 += 3u * u32(pitch); weight++; }
  keep(n(6u) + 3u * u32(q.y * width + q.x), sum);
}
fn coarser(x: i32, y: i32) -> vec3f { if (!within(box(3u), x, y)) { return vec3f(0.0); } return light(n(0u) + 3u * u32(y * s(1u) + x)) * r(17u); }
@compute @workgroup_size(8, 8) fn glowSum(@builtin(global_invocation_id) id: vec3u) {
  let w = box(13u); let q = vec2i(id.xy) + w.xy;
  if (q.x >= w.z || q.y >= w.w) { return; }
  let size = vec2i(s(1u), s(2u)) - 1;
  let p = clamp((vec2f(q) + 0.5) * 0.5 - 0.5, vec2f(0.0), vec2f(size)); let a = vec2i(p); let b = min(a + 1, size); let f = p - vec2f(a);
  var sum = (coarser(a.x, a.y) * (1.0 - f.x) + coarser(b.x, a.y) * f.x) * (1.0 - f.y) + (coarser(a.x, b.y) * (1.0 - f.x) + coarser(b.x, b.y) * f.x) * f.y;
  let to = n(7u) + 3u * u32(q.y * s(8u) + q.x);
  if (within(box(9u), q.x, q.y)) { sum += light(to) * r(18u); }
  keep(to, sum);
}

// ---- rays
fn number(i: u32) -> f32 { return df(n(13u) + i); }
fn three(i: u32) -> vec3f { return vec3f(number(i), number(i + 1u), number(i + 2u)); }
fn fromLamp(c: vec2i) -> f32 {
  let a = number(0u) + f32(c.x) * number(2u); let b = number(1u) + f32(c.y) * number(2u); var away = number(4u);
  var ahead = three(8u); let across = three(11u) * a + three(14u) * b; var normal = three(17u); var eye = vec3f(0.0);
  let ortho = number(3u) != 0.0;
  if (ortho) { eye = across; away -= dot(eye, normal); } else { ahead += across; }
  let slant = dot(ahead, normal);
  if (abs(slant) < 1e-9) { return 0.0; }
  let on = eye + away / slant * ahead; let to = select(-on, -ahead, ortho);
  if (dot(normal, to) < 0.0) { normal = -normal; }
  let kind = i32(number(5u)); let fall = i32(number(6u));
  var way = -three(23u); var some = 1.0;
  if (kind != 2) {
    way = three(20u) - on;
    let far = length(way); var radius = number(29u); let rest = number(30u);
    if (far < 1e-6) { return 0.0; }
    way /= far;
    if (fall == 1 && far > radius) {
      if (rest <= 0.0 || far >= radius + rest) { return 0.0; }
      let t = (far - radius) / rest; some = 1.0 - t * t * (3.0 - 2.0 * t);
    } else if (fall == 2) { radius = max(radius, 1.0); if (far > radius) { some = radius * radius / (far * far); } }
    if (kind == 1) {
      let inner = number(7u); let outer = number(31u); let cone = -dot(way, three(23u));
      if (cone <= outer) { return 0.0; }
      if (cone < inner) { let t = (cone - outer) / (inner - outer); some *= t * t * (3.0 - 2.0 * t); }
    }
  }
  return max(-dot(normal, way), 0.0) * some;
}
@compute @workgroup_size(8, 8) fn raysLight(@builtin(global_invocation_id) id: vec3u) {
  let g = vec2i(id.xy); let p = n(0u); let cell = s(3u); let rim = s(4u); let src0 = box(8u);
  if (g.x >= s(5u) || g.y >= s(6u)) { return; }
  let size = vec2i(di(p + 2u), di(p + 3u));
  var sum = vec3f(0.0);
  for (var j = 0; j < cell; j++) { for (var i = 0; i < cell; i++) {
    let c = vec2i(s(1u), s(2u)) + g * cell + vec2i(i, j);
    if (!within(src0, c.x, c.y)) { continue; }
    let a = covered(p, c); var least = select(0u, a, rim > 0);
    for (var y = -rim; y <= rim && least > 0u; y++) { for (var x = -rim; x <= rim && least > 0u; x++) {
      let o = c + vec2i(x, y);
      if (outside(o, size)) { least = 0u; } else { least = min(least, covered(p, o)); }
    } }
    if (a <= least) { continue; }
    let part = f32(a - least) / 255.0 / f32(cell * cell);
    if (n(12u) != 0u) { sum += part * lampLight(c); }
    else { let colour = colourOf(p, c); sum += part * f32(colour >> 24u) / 65025.0 * vec3f(channels(colour)); }
  } }
  keep(n(7u) + 3u * u32(g.y * s(5u) + g.x), sum);
}
fn cell(c0: vec2i) -> vec3f { let c = c0 - vec2i(s(1u), s(2u)); if (outside(c, vec2i(s(3u), s(4u)))) { return vec3f(0.0); } return light(n(0u) + 3u * u32(c.y * s(3u) + c.x)); }
fn along(way: vec2f, k: i32) -> vec3f {
  if (k >= s(8u)) { return vec3f(0.0); }
  let q = vec2f(r(5u), r(6u)) + f32(s(7u) + k) * way - 0.5; let w = floor(q); let c = vec2i(w); let f = q - w;
  if (c.x < s(1u) - 1 || c.y < s(2u) - 1 || c.x >= s(1u) + s(3u) || c.y >= s(2u) + s(4u)) { return vec3f(0.0); }
  return mix(mix(cell(c), cell(c + vec2i(1, 0)), f.x), mix(cell(c + vec2i(0, 1)), cell(c + vec2i(1, 1)), f.x), f.y);
}
fn cosSin(t: f32) -> vec2f {
  let k = round(t * 0.636619772367581343);
  let x = ((t - k * 1.5703125) - k * 4.837512969970703125e-4) - k * 7.549789948768648e-8; let z = x * x;
  let sn = ((-1.9515295891e-4 * z + 8.3321608736e-3) * z - 1.6666654611e-1) * z * x + x;
  let cs = ((2.443315711809948e-5 * z - 1.388731625493765e-3) * z + 4.166664568298827e-2) * z * z - 0.5 * z + 1.0;
  let q = i32(k) & 3;
  if (q == 0) { return vec2f(cs, sn); } if (q == 1) { return vec2f(-sn, cs); } if (q == 2) { return vec2f(-cs, -sn); }
  return vec2f(sn, -cs);
}
fn weight(k: i32, i: u32) -> f32 { return df(n(12u) + 7u * u32(k) + i); }
@compute @workgroup_size(64) fn raysAlong(@builtin(global_invocation_id) id: vec3u) {
  let j = i32(id.x); let reach = s(8u);
  if (j >= s(9u)) { return; }
  let way = cosSin(r(10u) + f32(j) * r(11u)); let to = n(14u) + 3u * u32(j) * u32(reach);
  var a = along(way, 0); var sum = r(13u) * a;
  keep(to, sum);
  var i = di(n(12u) + 6u);
  var a0 = along(way, i); var a1 = along(way, i + 1); var a2 = along(way, i + 2);
  for (var k = 0; k + 1 < reach; k++) {
    if (di(n(12u) + 7u * u32(k) + 6u) > i) { i++; a0 = a1; a1 = a2; a2 = along(way, i + 2); }
    let next = along(way, k + 1);
    sum = (weight(k, 0u) * sum + weight(k, 1u) * a + weight(k, 2u) * next) - (weight(k, 3u) * a0 + weight(k, 4u) * a1 + weight(k, 5u) * a2);
    a = next;
    keep(to + 3u * u32(k + 1), sum);
  }
}
const PI = 3.14159265358979;
fn angle(v: vec2f) -> f32 {
  let a = abs(v); let most = max(a.x, a.y); let least = min(a.x, a.y);
  if (most == 0.0) { return 0.0; }
  let big = least > 0.414213562 * most;
  var t = least / most;
  if (big) { t = (least - most) / (least + most); }
  let z = t * t;
  var q = (((8.05374449538e-2 * z - 1.38776856032e-1) * z + 1.99777106478e-1) * z - 3.33329491539e-1) * z * t + t;
  if (big) { q += 0.785398163397448; }
  if (a.y > a.x) { q = 1.5707963267948966 - q; }
  if (v.x < 0.0) { q = PI - q; }
  return select(q, -q, v.y < 0.0);
}
@compute @workgroup_size(8, 8) fn raysBack(@builtin(global_invocation_id) id: vec3u) {
  let q = vec2i(id.xy); let reach = s(7u); let count = s(8u);
  if (q.x >= s(2u) || q.y >= s(3u)) { return; }
  let e = vec2f(q) + 0.5 - vec2f(r(4u), r(5u)); let far = length(e) - f32(s(6u));
  var sum = vec3f(0.0);
  if (far >= 0.0 && far <= f32(reach - 1)) {
    var d = angle(e) - r(9u); var ray: f32; var j: i32; var next: i32; var on = true;
    if (n(11u) != 0u) {
      if (d < 0.0) { d += 2.0 * PI; }
      ray = d / r(10u);
      if (ray >= f32(count)) { ray -= f32(count); }
      j = min(i32(ray), count - 1); next = select(0, j + 1, j + 1 < count);
    } else {
      for (var i = 0; i < 2; i++) { if (d >= PI) { d -= 2.0 * PI; } }
      for (var i = 0; i < 2; i++) { if (d < -PI) { d += 2.0 * PI; } }
      ray = d / r(10u);
      on = ray >= 0.0 && ray <= f32(count - 1);
      j = clamp(i32(ray), 0, count - 2); next = j + 1;
    }
    if (on) {
      let k = min(i32(far), reach - 2); let a = n(0u) + 3u * u32(j * reach + k); let b = n(0u) + 3u * u32(next * reach + k);
      let fk = far - f32(k);
      sum = max(mix(mix(light(a), light(a + 3u), fk), mix(light(b), light(b + 3u), fk), ray - f32(j)), vec3f(0.0));
    }
  }
  keep(n(1u) + 3u * u32(q.y * s(2u) + q.x), sum);
}
@compute @workgroup_size(8, 8) fn raysKeep(@builtin(global_invocation_id) id: vec3u) {
  let q = vec2i(id.xy); let p = n(11u); let whole = box(4u);
  if (q.x >= s(9u) || q.y >= s(10u)) { return; }
  let to = n(8u) + 3u * u32(q.y * s(9u) + q.x);
  var sum = vec3f(0.0);
  if (n(17u) == 0u) { sum = light(to); }
  if (within(whole, q.x, q.y)) {
    let l = rayAt(n(0u), vec2i(s(1u), s(2u)), s(3u), q - whole.xy); let on = q + vec2i(s(12u), s(13u));
    var hide = 1.0;
    if (!outside(on, vec2i(di(p + 2u), di(p + 3u)))) { hide = 1.0 - f32(covered(p, on)) / 255.0; }
    if (l.x + l.y + l.z > 0.0 && hide > 0.0) { sum += (hide - sum) * (1.0 - exp(-l * (length(vec2f(q) + 0.5 - vec2f(r(14u), r(15u))) * r(16u)))); }
  }
  keep(to, sum);
}

// ---- the lens
@compute @workgroup_size(8, 8) fn lensScale(@builtin(global_invocation_id) id: vec3u) {
  let q = vec2i(id.xy); let perColumn = s(6u); let perRow = s(7u);
  if (q.x >= s(4u) || q.y >= s(5u)) { return; }
  let c = n(8u) + u32(q.x * (perColumn + 1)); let w = n(9u) + u32(q.y * (perRow + 1)); let x0 = di(c); let y0 = di(w);
  var sum = vec3f(0.0);
  for (var j = 0; j < perRow; j++) {
    let v = df(w + 1u + u32(j));
    if (v == 0.0) { continue; }
    let row = n(0u) + 3u * u32(clamp(y0 + j, 0, s(2u) - 1) * s(1u));
    var line = vec3f(0.0);
    for (var i = 0; i < perColumn; i++) { line += df(c + 1u + u32(i)) * light(row + 3u * u32(clamp(x0 + i, 0, s(1u) - 1))); }
    sum += v * line;
  }
  let to = n(3u) + 3u * u32(q.y * s(4u) + q.x);
  if (n(10u) != 0u) { sum += light(to); }
  keep(to, sum);
}
@compute @workgroup_size(64) fn lensRun(@builtin(global_invocation_id) id: vec3u) {
  let y = i32(id.x); let width = s(1u);
  if (y >= s(2u)) { return; }
  let src0 = n(0u) + 3u * u32(y * width); let to = n(3u) + 3u * u32(y * (width + 1));
  var sum = vec3f(0.0);
  keep(to, sum);
  for (var x = 0; x < width; x++) { sum += light(src0 + 3u * u32(x)); keep(to + 3u * u32(x + 1), sum); }
}
fn spot(x: i32, y: i32) -> vec3f { if (x < 0 || x >= s(1u)) { return vec3f(0.0); } return light(n(0u) + 3u * u32(y * s(1u) + x)); }
@compute @workgroup_size(8, 8) fn lensEven(@builtin(global_invocation_id) id: vec3u) {
  let q = vec2i(id.xy); let width = s(1u); let reach = s(4u);
  if (q.x >= width || q.y >= s(2u)) { return; }
  var sum = vec3f(0.0);
  for (var j = max(-reach, -q.y); j <= min(reach, s(2u) - 1 - q.y); j++) {
    let y = q.y + j; let t = n(5u) + 4u * u32(j + reach); let a = di(t); let b = di(t + 1u);
    if (b < a) { continue; }
    sum += spot(q.x + a, y) * df(t + 2u);
    if (a == b) { continue; }
    let row = n(7u) + 3u * u32(y * (width + 1));
    sum += (light(row + 3u * u32(clamp(q.x + b, 0, width))) - light(row + 3u * u32(clamp(q.x + a + 1, 0, width)))) + spot(q.x + b, y) * df(t + 3u);
  }
  keep(n(3u) + 3u * u32(q.y * width + q.x), sum * r(6u));
}
@compute @workgroup_size(8, 8) fn lensFall(@builtin(global_invocation_id) id: vec3u) {
  let q = vec2i(id.xy); let width = s(1u); let reach = s(4u);
  if (q.x >= width || q.y >= s(2u)) { return; }
  var sum = vec3f(0.0);
  for (var j = max(-reach, -q.y); j <= min(reach, s(2u) - 1 - q.y); j++) {
    let t = n(5u) + u32((j + reach) * (2 * reach + 1)) + u32(reach);
    for (var i = max(-reach, -q.x); i <= min(reach, width - 1 - q.x); i++) {
      let w = df(u32(i32(t) + i));
      if (w != 0.0) { sum += spot(q.x + i, q.y + j) * w; }
    }
  }
  keep(n(3u) + 3u * u32(q.y * width + q.x), sum * r(6u));
}

// ---- glass
struct Pane { piece: u32, x: i32, y: i32, bw: i32, bh: i32, flags: u32, box: i32, lamps: i32, lens: i32, bend: f32, light: f32, body: f32, hdr: f32, rise: f32,
  planes: u32, drawn: u32, map: u32, across: u32, card: u32, lampAt: u32, ox: i32, oy: i32, w: i32, h: i32 };
var<private> P: Pane;
fn pane(q: vec2i) -> bool {
  let g = n(0u);
  P.piece = data[g]; P.x = di(g + 1u); P.y = di(g + 2u); P.bw = di(g + 3u); P.bh = di(g + 4u); P.flags = data[g + 5u]; P.box = di(g + 6u);
  P.lamps = di(g + 7u); P.lens = di(g + 8u); P.bend = df(g + 9u); P.light = df(g + 10u); P.body = df(g + 11u); P.hdr = df(g + 12u); P.rise = df(g + 13u);
  P.planes = data[g + 14u]; P.drawn = data[g + 15u]; P.map = data[g + 16u]; P.across = data[g + 17u]; P.card = data[g + 18u]; P.lampAt = data[g + 19u];
  P.ox = di(P.piece) - P.x; P.oy = di(P.piece + 1u) - P.y; P.w = di(P.piece + 2u); P.h = di(P.piece + 3u);
  return q.x < P.w && q.y < P.h;
}
fn size() -> u32 { return u32(P.w) * u32(P.h); }
fn own(q: vec2i) -> u32 { return P.planes + u32(q.y) * u32(P.w) + u32(q.x); }
fn inside(c: i32, w: i32) -> u32 { return own(vec2i(clamp(c, 0, P.w - 1), clamp(w, 0, P.h - 1))); }
fn plane(i: u32) -> f32 { return bitcast<f32>(field[i]); }
fn onPicture(x0: i32, y0: i32) -> u32 { let x = u32(x0 + P.x); let y = u32(y0 + P.y); return (data[P.map + (y >> 5u) * P.across + (x >> 5u)] * SIDE + (y & 31u)) * SIDE + (x & 31u); }
fn height(c: i32, w: i32) -> f32 { if (n(2u) == 3u) { return f32(covered(P.piece, vec2i(c, w))) / 255.0; } return plane(own(vec2i(c, w)) + n(2u) * size()); }
@compute @workgroup_size(8, 8) fn paneBlur(@builtin(global_invocation_id) id: vec3u) {
  let q = vec2i(id.xy);
  if (!pane(q) || (P.flags & 1u) == 0u) { return; }
  var sum = 0.0;
  if (n(1u) != 0u) { for (var i = max(0, q.x - P.box); i <= min(P.w - 1, q.x + P.box); i++) { sum += height(i, q.y); } }
  else { for (var i = max(0, q.y - P.box); i <= min(P.h - 1, q.y + P.box); i++) { sum += height(q.x, i); } }
  field[own(q) + n(3u) * size()] = bitcast<u32>(sum / f32(2 * P.box + 1));
}
fn coverIn(c: i32, w: i32) -> f32 { return f32(covered(P.piece, vec2i(clamp(c, 0, P.w - 1), clamp(w, 0, P.h - 1)))); }
@compute @workgroup_size(8, 8) fn paneSlope(@builtin(global_invocation_id) id: vec3u) {
  let q = vec2i(id.xy);
  if (!pane(q)) { return; }
  var g: vec2f;
  if ((P.flags & 1u) != 0u) { g = vec2f(plane(inside(q.x + 1, q.y)) - plane(inside(q.x - 1, q.y)), plane(inside(q.x, q.y + 1)) - plane(inside(q.x, q.y - 1))) * P.rise; }
  else { g = vec2f(coverIn(q.x + 1, q.y) - coverIn(q.x - 1, q.y), coverIn(q.x, q.y + 1) - coverIn(q.x, q.y - 1)) * 0.250980392156862745; }
  field[own(q) + size()] = bitcast<u32>(g.x);
  field[own(q) + 2u * size()] = bitcast<u32>(g.y);
}
fn slope(c: i32, w: i32) -> vec2f { let i = inside(c, w); return vec2f(plane(i + size()), plane(i + 2u * size())); }
fn part(v: u32, k: u32) -> f32 { return f32((v >> k) & 255u); }
fn parts(v: u32) -> vec3f { return vec3f(channels(v)); }
// a double as a float
fn wide(i: u32) -> f32 {
  let lo = data[i]; let hi = data[i + 1u]; let e = i32((hi >> 20u) & 2047u) - 896;
  if (e <= 0) { return 0.0; }
  if (e >= 255) { return select(3.4e38, -3.4e38, (hi >> 31u) != 0u); }
  return bitcast<f32>((hi & 0x80000000u) | (u32(e) << 23u) | ((hi & 0xfffffu) << 3u) | (lo >> 29u));
}
fn G(i: u32) -> f32 { return wide(P.card + 2u * i); }
fn G3(i: u32) -> vec3f { return vec3f(G(i), G(i + 1u), G(i + 2u)); }
fn L(i: i32, k: u32) -> f32 { return wide(P.lampAt + 2u * (u32(i) * 16u + k)); }
fn L3(i: i32, k: u32) -> vec3f { return vec3f(L(i, k), L(i, k + 1u), L(i, k + 2u)); }
var<private> V: vec3f; var<private> N0: vec3f; var<private> A: vec3f; var<private> B: vec3f; var<private> amb: vec3f;
var<private> la: f32; var<private> lb: f32; var<private> reach: i32;
var<private> way: array<vec3f, 16>; var<private> att: array<f32, 16>; var<private> back: array<f32, 16>; var<private> number_: array<i32, 16>;
fn onCard(u: f32, v: f32) -> vec3f {
  var o = G3(8u); var dir = G3(17u); let normal = G3(23u);
  if (P.lens == 4) { o += G3(11u) * ((u - G(4u)) / G(7u)) + G3(14u) * ((v - G(5u)) / G(7u)); }
  else { dir += G3(11u) * ((u - G(4u)) / G(6u)) + G3(14u) * ((v - G(5u)) / G(6u)); }
  let dn = dot(dir, normal);
  if (abs(dn) < 1e-9) { return G3(20u); }
  return o + dot(G3(20u) - o, normal) / dn * dir;
}
fn falloff(i: i32, dist: f32) -> f32 {
  let fall = i32(L(i, 1u)); let radius = L(i, 11u); let far = L(i, 12u);
  if (fall == 1) {
    if (dist <= radius) { return 1.0; }
    if (far <= 0.0 || dist >= radius + far) { return 0.0; }
    let t = (dist - radius) / far; return 1.0 - t * t * (3.0 - 2.0 * t);
  }
  if (fall == 2) { let q = max(radius, 1.0); return select(q * q / (dist * dist), 1.0, dist <= q); }
  return 1.0;
}
fn glassPoint(x: i32, y: i32) {
  let u = G(1u) + f32(x); let v = G(2u) - f32(y); let at = onCard(u, v);
  if (P.lens == 4) { V = -G3(17u); } else { V = G3(8u) - at; }
  let vl = length(V); if (vl >= 1e-9) { V /= vl; }
  N0 = G3(23u); if (dot(N0, V) < 0.0) { N0 = -N0; }
  A = onCard(u + 1.0, v) - at; B = onCard(u, v + 1.0) - at; la = length(A); lb = length(B);
  amb = vec3f(0.0); reach = 0;
  for (var i = 0; i < P.lamps; i++) {
    let kind = i32(L(i, 0u));
    if (kind == 3) { amb += L3(i, 8u); continue; }
    var a = 1.0; var d: vec3f;
    if (kind == 2) { d = -L3(i, 5u); }
    else {
      d = L3(i, 2u) - at; let dist = length(d);
      if (dist < 1e-6) { continue; }
      d /= dist; a = falloff(i, dist);
      if (kind == 1) {
        let cs = -dot(d, L3(i, 5u));
        if (cs <= L(i, 14u)) { continue; }
        if (cs < L(i, 13u)) { let t = (cs - L(i, 14u)) / (L(i, 13u) - L(i, 14u)); a *= t * t * (3.0 - 2.0 * t); }
      }
      if (!(a > 0.0)) { continue; }
    }
    way[reach] = d; att[reach] = a; number_[reach] = i; back[reach] = select(0.0, -dot(N0, d), G(30u) > 0.0); reach++;
  }
}
struct GlassLight { body: vec3f, spec: vec3f, rim: vec3f, through: vec3f };
fn glassLight(hu: f32, hv: f32, rim: f32) -> GlassLight {
  var N = cross(A + hu * la * N0, B + hv * lb * N0); let nn = length(N);
  if (nn > 1e-12) { N /= nn; } else { N = N0; }
  if (dot(N, V) < 0.0) { N = -N; }
  let tn = dot(N, N0); let tilt = sqrt(max(0.0, 1.0 - tn * tn)); let through = G(30u);
  var lean = vec3f(0.0); var leans = 0.0;
  if (through > 0.0) { lean = N - tn * N0; leans = length(lean); }
  var dif = vec3f(0.0); var spe = vec3f(0.0); var th = vec3f(0.0);
  for (var j = 0; j < reach; j++) {
    let d = way[j]; let nl = dot(N, d);
    if (nl <= 0.0 && !(back[j] > 0.0)) { continue; }
    let rgb = L3(number_[j], 8u);
    if (nl > 0.0) {
      dif += rgb * nl * att[j];
      if (G(28u) > 0.0) { let H = d + V; let hl = length(H); if (hl > 1e-9) { let nh = dot(N, H) / hl; if (nh > 0.0) { spe += rgb * (pow(nh, G(3u)) * att[j]); } } }
    }
    if (back[j] > 0.0) {
      let lt = d + back[j] * N0; let ltl = length(lt);
      var cf = 0.0; if (ltl > 1e-9 && leans > 1e-9) { cf = dot(lean, lt) / (ltl * leans); }
      th += rgb * (back[j] * (0.6 + 2.5 * tilt * (0.5 + 0.5 * cf)) * att[j] * through);
    }
  }
  return GlassLight(G(26u) * amb + 2.0 * G(27u) * dif, G(28u) * spe, rim * tilt * tilt * (amb + dif), th);
}
const spots = array<vec2f, 4>(vec2f(-0.375, -0.125), vec2f(0.125, -0.375), vec2f(0.375, 0.125), vec2f(-0.125, 0.375));
fn slopeAt(x: f32, y: f32) -> vec2f {
  let c = i32(floor(x)); let w = i32(floor(y)); let fx = x - floor(x); let fy = y - floor(y);
  return (slope(c, w) * (1.0 - fx) + slope(c + 1, w) * fx) * (1.0 - fy) + (slope(c, w + 1) * (1.0 - fx) + slope(c + 1, w + 1) * fx) * fy;
}
struct Seen { a: u32, b: u32, c: u32, d: u32, fx: f32, fy: f32 };
fn seen(x0: f32, y0: f32) -> Seen {
  let x = max(0.0, min(x0, f32(P.bw) - 1.001)); let y = max(0.0, min(y0, f32(P.bh) - 1.001));
  let ix = i32(x); let iy = i32(y); let jx = select(ix, ix + 1, ix + 1 < P.bw); let jy = select(iy, iy + 1, iy + 1 < P.bh);
  return Seen(picture[onPicture(ix, iy)], picture[onPicture(jx, iy)], picture[onPicture(ix, jy)], picture[onPicture(jx, jy)], x - f32(ix), y - f32(iy));
}
fn blend4(q: Seen, a: vec3f, b: vec3f, c: vec3f, d: vec3f) -> vec3f { return (a * (1.0 - q.fx) + b * q.fx) * (1.0 - q.fy) + (c * (1.0 - q.fx) + d * q.fx) * q.fy; }
fn whole(x: f32) -> u32 { return u32(clamp(i32(x + 0.5), 0, 255)); }
@compute @workgroup_size(8, 8) fn paneDraw(@builtin(global_invocation_id) id: vec3u) {
  let q = vec2i(id.xy);
  if (!pane(q)) { return; }
  let c = q.x; let w = q.y; let here = P.drawn + u32(w) * u32(P.w) + u32(c); let under = picture[onPicture(P.ox + c, P.oy + w)];
  field[here] = under;
  let a = i32(covered(P.piece, q));
  if (a == 0) { return; }
  let col = colourOf(P.piece, q); let op = i32(over255(u32(a) * (col >> 24u)));
  if (op <= 0) { return; }
  let lit = (P.flags & 2u) != 0u; let mine = (P.flags & 4u) != 0u; let g0 = slope(c, w);
  let most = max(max(abs(slope(c - 1, w) - g0), abs(slope(c + 1, w) - g0)), max(abs(slope(c, w - 1) - g0), abs(slope(c, w + 1) - g0)));
  let ns = select(1, 4, most.x > 0.75 || most.y > 0.75);
  var opaque = 0.0; var covers = 1.0; var edge = false;
  if (a < 255) {
    var lo = a; var hi = a;
    for (var k = 0; k < 9; k++) {
      let o = vec2i(c + k % 3 - 1, w + k / 3 - 1); var v = 0;
      if (!outside(o, vec2i(P.w, P.h))) { v = i32(covered(P.piece, o)); }
      lo = min(lo, v); hi = max(hi, v);
    }
    let swing = f32(hi - lo) / f32(hi); let hard = clamp((swing - 0.5) / 0.4, 0.0, 1.0);
    if (hard > 0.0 && hi > a) { let top = f32(a) + f32(hi - a) * hard; edge = true; opaque = top * f32(col >> 24u) / 65025.0; covers = f32(a) / top; }
  }
  if (lit) { glassPoint(c, P.h - 1 - w); }
  let dst = parts(under); let tint = parts(col); let b = tint / 255.0; let metal = G(29u);
  var acc = vec3f(0.0);
  for (var j = 0; j < ns; j++) {
    var d = vec2f(0.0); var g = g0;
    if (ns > 1) { d = spots[j]; g = slopeAt(f32(c) + d.x, f32(w) + d.y); }
    let v4 = seen(f32(P.ox + c) + d.x + P.bend * g.x * 0.015625, f32(P.oy + w) + d.y + P.bend * g.y * 0.015625);
    let v = blend4(v4, parts(v4.a), parts(v4.b), parts(v4.c), parts(v4.d));
    var high = P.hdr * P.light * max(0.0, g.x + g.y) * 0.015625 * 255.0;
    var t: vec3f; var gl: GlassLight;
    if (lit) { gl = glassLight(G(0u) * g.x / 64.0, G(0u) * g.y / 64.0, P.light); high = 0.0; }
    if (!mine) { t = v * tint / 255.0 + high; }
    else {
      var body = 255.0 * b;
      if (lit) { body *= gl.body.zyx; }
      t = (1.0 - P.body) * v * b + P.hdr * P.body * body + high;
      if (lit) { t += P.hdr * 255.0 * (gl.spec.zyx * ((1.0 - metal) + metal * b) + gl.rim.zyx + gl.through.zyx * (0.35 + 0.65 * b)); }
    }
    acc += clamp(select(dst + (t - dst) * f32(op) / 255.0, dst + (t - dst) * opaque, edge), vec3f(0.0), vec3f(255.0));
  }
  var m = select(acc, acc * 0.25, ns > 1);
  if (edge) { m = dst + (m - dst) * covers; }
  let o = whole(m.x) | (whole(m.y) << 8u) | (whole(m.z) << 16u);
  if ((P.flags & 8u) != 0u) {
    let v4 = seen(f32(P.ox + c) + P.bend * g0.x * 0.015625, f32(P.oy + w) + P.bend * g0.y * 0.015625);
    let high = select(P.hdr * P.light * max(0.0, g0.x + g0.y) * 0.015625 * 255.0, 0.0, lit);
    let va = blend4(v4, vec3f(f32(255u - (v4.a >> 24u))), vec3f(f32(255u - (v4.b >> 24u))), vec3f(f32(255u - (v4.c >> 24u))), vec3f(f32(255u - (v4.d >> 24u)))).x;
    let da = f32(255u - (under >> 24u)); let ta = min(255.0, select(va, (1.0 - P.body) * va + P.body * 255.0, mine) + high);
    field[here] = ((255u - whole(da + (ta - da) * f32(op) / 255.0)) << 24u) | o;
  } else if ((P.flags & 16u) != 0u) {
    let k = select(f32(op) / 255.0, covers * min(1.0, opaque), edge);
    field[here] = (u32(f32(under >> 24u) * (1.0 - k) + 0.5) << 24u) | o;
  } else { field[here] = (under & 0xff000000u) | o; }
}
@compute @workgroup_size(8, 8) fn panePut(@builtin(global_invocation_id) id: vec3u) {
  let q = vec2i(id.xy);
  if (!pane(q)) { return; }
  let to = onPicture(P.ox + q.x, P.oy + q.y); let here = P.drawn + u32(q.y) * u32(P.w) + u32(q.x); let was = picture[to];
  picture[to] = field[here]; field[here] = was;
}
`.replace('fn number(i: u32)', 'fn lampLight(c: vec2i) -> vec3f { return fromLamp(c) * three(26u); }\nfn number(i: u32)').replace('df(n(13u) + i)', 'df(n(12u) + i)');

// each square of the frame as a quad of its own. Colours are premultiplied. film: only what differs from the film counts
const present = `
struct Show { left: f32, top: f32, width: f32, height: f32, list: u32, film: u32, x: u32, y: u32 };
@group(0) @binding(0) var<storage, read> data: array<u32>;
@group(0) @binding(1) var<storage, read> picture: array<u32>;
@group(0) @binding(2) var<storage, read> before: array<u32>;
@group(0) @binding(3) var<uniform> show: Show;
struct V { @builtin(position) at: vec4f, @location(0) @interpolate(flat) place: u32 };
@vertex fn quad(@builtin(vertex_index) i: u32, @builtin(instance_index) k: u32) -> V {
  let at = data[show.list + 2u * k]; let corner = vec2f(f32((0x32u >> i) & 1u), f32((0x2cu >> i) & 1u));
  let p = (vec2f(f32(at & 0xffffu), f32(at >> 16u)) + corner) * 32.0 - vec2f(show.left, show.top);
  return V(vec4f(p.x / show.width * 2.0 - 1.0, 1.0 - p.y / show.height * 2.0, 0.0, 1.0), data[show.list + 2u * k + 1u]);
}
@fragment fn pixel(v: V) -> @location(0) vec4f {
  let q = vec2u(vec2f(v.at.xy) + vec2f(show.left, show.top)) & vec2u(31u); let i = (v.place * 32u + q.y) * 32u + q.x; let p = picture[i];
  if (show.film != 0u) {
    if (((p ^ before[i]) & 0xffffffu) == 0u) { return vec4f(0.0); }
    return vec4f(unpack4x8unorm(p).zyx, 1.0);
  }
  let a = 1.0 - f32(p >> 24u) / 255.0;
  return vec4f(min(unpack4x8unorm(p).zyx, vec3f(a)), a);
}
`;
const names = ['lay', 'glowLight', 'glowHalf', 'glowBlur', 'glowSum', 'raysLight', 'raysAlong', 'raysBack', 'paneBlur', 'paneSlope', 'paneDraw', 'panePut',
  'raysKeep', 'lensScale', 'lensRun', 'lensEven', 'lensFall'];
const passWords = 24, stride = 256, tablesAt = 4096, tableBytes = 262144, dataAt = tablesAt + tableBytes, squareBytes = 4096;

let frames = 0;
const none = { left: 0, top: 0, right: 0, bottom: 0 };

export class WebFrame {
  constructor(device) {
    this.device = device;
    this.id = ++frames;
    this.use = false; // true: every frame is drawn here. 'auto': those for which it is likely faster
    this.direct = false; // the picture stays here when it is the whole frame
    this.kept = null;
    this.passes = this.frames = 0;
    device.lost.then(() => { this.lost = true; });
  }

  prepare() {
    return this.pending ??= (async () => {
      const { device } = this, C = GPUShaderStage.COMPUTE, S = C | GPUShaderStage.VERTEX | GPUShaderStage.FRAGMENT;
      const layout = device.createBindGroupLayout({ entries: ['read-only-storage', 'storage', 'read-only-storage', 'storage'].map((type, binding) =>
        ({ binding, visibility: C, buffer: { type } })).concat({ binding: 4, visibility: C, buffer: { type: 'uniform', hasDynamicOffset: true } }) });
      const module = device.createShaderModule({ code: shader }), whole = device.createPipelineLayout({ bindGroupLayouts: [layout] });
      const view = device.createShaderModule({ code: present });
      const seen = device.createBindGroupLayout({ entries: [0, 1, 2].map(binding => ({ binding, visibility: S & ~C, buffer: { type: 'read-only-storage' } }))
        .concat({ binding: 3, visibility: S & ~C, buffer: { type: 'uniform' } }) });
      [this.show, ...this.pipelines] = await Promise.all([
        device.createRenderPipelineAsync({ layout: device.createPipelineLayout({ bindGroupLayouts: [seen] }), vertex: { module: view, entryPoint: 'quad' },
          fragment: { module: view, entryPoint: 'pixel', targets: [{ format: 'rgba8unorm' }] }, primitive: { topology: 'triangle-list' } }),
        ...names.map(entryPoint => device.createComputePipelineAsync({ layout: whole, compute: { module, entryPoint } }))]);
      this.layout = layout;
      this.seen = seen;
      this.view = device.createBuffer({ size: 32, usage: GPUBufferUsage.UNIFORM | GPUBufferUsage.COPY_DST });
      this.ready = true;
    })().catch(e => { this.error = e.message || String(e); });
  }

  reserve(name, bytes, usage) {
    if (this[name]?.size >= bytes) return false;
    this[name]?.destroy();
    this[name] = this.device.createBuffer({ size: Math.min(this.limit, Math.max(65536, Math.ceil(bytes * 1.25 / 65536) * 65536)), usage });
    return true;
  }

  // of buffers that stay for the next frames
  get bytes() { return ['data', 'picture', 'field', 'before', 'readback', 'uniform'].reduce((n, k) => n + (this[k]?.size || 0), 0); }

  // The picture so far is that of the whole frame: it may stay. 2: it did. 1: it is back. 0: not here. -1: failed. -2: the device is gone
  async run(heap, header, whole, film) {
    if (this.lost) return -2;
    if (this.error) return -1;
    if (!this.ready) await this.prepare();
    if (!this.ready) return -1;
    const { device } = this, { queue } = device;
    this.limit = Math.min(device.limits.maxStorageBufferBindingSize, device.limits.maxBufferSize);
    const h = new Uint32Array(heap.buffer, header, 16), [mostWords, , newTables, words, squares, passes, passesAt, field, shown, shownAt] = h.subarray(4);
    if (Math.max(words, field) * 4 > this.limit || squares * squareBytes > this.limit) return 0;
    const { STORAGE, COPY_DST, COPY_SRC, MAP_READ, UNIFORM } = GPUBufferUsage, stay = whole && this.direct;
    device.pushErrorScope('out-of-memory');
    device.pushErrorScope('validation');
    let scopes = true;
    try {
      let other = !this.group;
      if (!this.tables) this.tables = device.createBuffer({ size: tableBytes, usage: STORAGE | COPY_DST });
      for (const [name, bytes, usage] of [['data', 4 * words, STORAGE | COPY_DST], ['picture', squares * squareBytes, STORAGE | COPY_DST | COPY_SRC],
        ['field', 4 * field, STORAGE], ['uniform', passes * stride, UNIFORM | COPY_DST]]) other = this.reserve(name, bytes, usage) || other;
      if (other) this.group = device.createBindGroup({ layout: this.layout, entries: ['data', 'picture', 'tables', 'field'].map((name, binding) =>
        ({ binding, resource: { buffer: this[name] } })).concat({ binding: 4, resource: { buffer: this.uniform, size: 80 } }) });
      if (newTables) queue.writeBuffer(this.tables, 0, heap.buffer, header + tablesAt, tableBytes);
      const pictureAt = header + dataAt + 4 * mostWords;
      send(queue, this.data, 0, heap.buffer, header + dataAt, 4 * words);
      send(queue, this.picture, 0, heap.buffer, pictureAt, squares * squareBytes);
      const list = new Uint32Array(heap.buffer, header + dataAt + 4 * passesAt, passes * passWords), values = new Uint32Array(passes * stride / 4);
      for (let i = 0; i < passes; i++) values.set(list.subarray(i * passWords + 4, (i + 1) * passWords), i * stride / 4);
      queue.writeBuffer(this.uniform, 0, values);
      const encoder = device.createCommandEncoder();
      if (stay && film) {
        this.reserve('before', squares * squareBytes, STORAGE | COPY_DST);
        encoder.copyBufferToBuffer(this.picture, 0, this.before, 0, squares * squareBytes);
      }
      const pass = encoder.beginComputePass();
      let last = -1;
      for (let i = 0; i < passes; i++) {
        const k = i * passWords;
        if (list[k] !== last) pass.setPipeline(this.pipelines[last = list[k]]);
        pass.setBindGroup(0, this.group, [i * stride]);
        pass.dispatchWorkgroups(list[k + 2], list[k + 3]);
      }
      pass.end();
      if (!stay) {
        this.reserve('readback', squares * squareBytes, MAP_READ | COPY_DST);
        encoder.copyBufferToBuffer(this.picture, 0, this.readback, 0, squares * squareBytes);
      }
      queue.submit([encoder.finish()]);
      const validation = device.popErrorScope(), allocation = device.popErrorScope();
      scopes = false;
      // (also a picture that stays is waited for: its time is compared with the CPU's, and frames must not pile up)
      const waits = [validation, allocation, stay ? queue.onSubmittedWorkDone()
        : this.readback.mapAsync(GPUMapMode.READ, 0, squares * squareBytes)];
      const [invalid, oom] = await Promise.all(waits);
      if (invalid || oom) throw invalid || oom;
      if (this.lost) return -2;
      this.passes += passes;
      this.frames++;
      if (stay) { // where the pieces of the frame reach, by its squares
        const at = new Uint32Array(heap.buffer, header + dataAt + 4 * shownAt, 2 * shown), box = [65535, 65535, 0, 0];
        for (let i = 0; i < 2 * shown; i += 2) { const x = at[i] & 65535, y = at[i] >>> 16; box[0] = Math.min(box[0], x); box[1] = Math.min(box[1], y); box[2] = Math.max(box[2], x + 1); box[3] = Math.max(box[3], y + 1); }
        this.kept = { shown, list: shownAt, film, box: box.map(v => v * 32) };
      } else this.kept = null;
      if (stay) return 2;
      heap.set(new Uint8Array(this.readback.getMappedRange(0, squares * squareBytes)), pictureAt);
      return 1;
    } catch (error) {
      this.error = error.message || String(error);
      return this.lost ? -2 : -1;
    } finally {
      if (scopes) {
        device.popErrorScope().catch(() => {});
        device.popErrorScope().catch(() => {});
      } else if (this.readback?.mapState === 'mapped') this.readback.unmap();
    }
  }

  // The kept picture, as { bounds, bitmap }: an ImageBitmap in the GPU's memory, and where on the frame it belongs. That is the part
  // within the bounds, or all of a frame of this size. bitmap: null where there is nothing
  take(bounds, size = null) {
    const { device } = this, { shown, list, film, box } = this.kept;
    const [left, top] = size ? [0, 0] : [Math.max(bounds.left, box[0]), Math.max(bounds.top, box[1])];
    const width = size ? size.width : Math.min(bounds.right, box[2]) - left, height = size ? size.height : Math.min(bounds.bottom, box[3]) - top;
    this.kept = null;
    if (!shown || width <= 0 || height <= 0) return { bounds: none, bitmap: null };
    if (!this.canvas) { this.canvas = new OffscreenCanvas(width, height); this.target = this.canvas.getContext('webgpu'); }
    if (this.canvas.width !== width) this.canvas.width = width;
    if (this.canvas.height !== height) this.canvas.height = height;
    if (!this.configured) { this.target.configure({ device, format: 'rgba8unorm', alphaMode: 'premultiplied' }); this.configured = true; }
    const info = new Float32Array(8); info.set([left, top, width, height]); new Uint32Array(info.buffer).set([list, film ? 1 : 0], 4);
    device.queue.writeBuffer(this.view, 0, info);
    const group = device.createBindGroup({ layout: this.seen, entries: [this.data, this.picture, film ? this.before : this.data].map((buffer, binding) =>
      ({ binding, resource: { buffer } })).concat({ binding: 3, resource: { buffer: this.view } }) });
    const encoder = device.createCommandEncoder(), pass = encoder.beginRenderPass({ colorAttachments: [{ view: this.target.getCurrentTexture().createView(),
      loadOp: 'clear', storeOp: 'store', clearValue: [0, 0, 0, 0] }] });
    pass.setPipeline(this.show);
    pass.setBindGroup(0, group);
    pass.draw(6, shown);
    pass.end();
    device.queue.submit([encoder.finish()]);
    return { bounds: { left, top, right: left + width, bottom: top + height }, bitmap: this.canvas.transferToImageBitmap() };
  }

  // Gives the memory back; the next frame takes what it needs
  rest() {
    for (const k of ['data', 'picture', 'tables', 'field', 'before', 'readback', 'uniform']) { this[k]?.destroy(); this[k] = null; }
    this.group = this.kept = null;
  }

  destroy() { this.rest(); this.view?.destroy(); }
}
