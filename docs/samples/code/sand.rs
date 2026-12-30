// sand.ass: letters that crumble into grains, which the wind carries off
#![allow(static_mut_refs)]
mod vmoe;
use vmoe::*;

const MOST: usize = 40000;
const FX: usize = 65;
const FY: usize = 38;
#[derive(Clone, Copy)]
struct Grain { x: f32, y: f32, vx: f32, vy: f32, start: f32, size: f32 }
struct All {
    told: Told,
    n: usize,
    grain: [Grain; MOST],
    particle: [Particle; MOST],
    flow: [[[f32; 2]; FX]; FY], // the wind's swirls on a coarse grid
}
static mut ALL: All = unsafe { core::mem::zeroed() };

#[no_mangle]
pub extern "C" fn vmoe_cells(cols: u32, rows: u32) -> *mut Told {
    unsafe { if cols as usize * rows as usize > CELLS { core::ptr::null_mut() } else { &mut ALL.told } }
}
#[no_mangle]
pub extern "C" fn vmoe_particles() -> *const Particle { unsafe { ALL.particle.as_ptr() } }

#[no_mangle]
pub extern "C" fn vmoe_step(n: u32) -> u32 {
    let a = unsafe { &mut ALL };
    let v = |k: usize| a.told.value[k][0];
    let (begin, sweep, wind, rise, swirl, life) = (v(0), v(1), v(2), v(3), v(4), v(5));
    let t = &a.told;
    let unit = t.height / 1080.0;
    if n == 0 {
        // a grain for each cell, or for every so many
        let (cols, rows) = (t.cols as usize, t.rows as usize);
        let many = t.letters[..cols * rows].iter().filter(|c| **c > 0.4).count();
        let keep = MOST as f32 / many.max(MOST) as f32;
        for k in 0..cols * rows {
            if t.letters[k] <= 0.4 || chance(k, 1) > keep || a.n == MOST { continue; }
            let x = t.x0 + ((k % cols) as f32 + chance(k, 2) - 0.5) * t.cell;
            let y = t.y0 + ((k / cols) as f32 + chance(k, 3) - 0.5) * t.cell;
            let c = chance(k, 4);
            a.grain[a.n] = Grain { x, y, vx: 0.0, vy: 0.0, start: begin + (x - t.box_x) / t.w * sweep + chance(k, 5) * 260.0,
                                   size: (0.75 + 0.75 * c * c) / keep.sqrt() * t.cell };
            a.n += 1;
        }
        return a.n as u32;
    }
    // the swirls: a flow that nothing gathers in
    let (dx, dy, s) = (t.width / (FX - 1) as f32, t.height / (FY - 1) as f32, t.t * 0.001);
    for j in 0..FY {
        for i in 0..FX {
            let (x, y) = (i as f32 * dx / unit, j as f32 * dy / unit);
            let (mut u, mut w) = (0.0, 0.0);
            for (f, m, q) in [(0.008f32, 60.0f32, 0.7f32), (0.019, 60.0, 1.3), (0.043, 45.0, 2.1)] {
                let (p, r) = (x * f + y * f * 0.6 + s * q, y * f - x * f * 0.5 - s * q * 0.8 + q);
                u += m * (p.sin() * r.cos() - 0.6 * p.cos() * r.sin());
                w += m * (-p.cos() * r.sin() - 0.5 * p.sin() * r.cos());
            }
            a.flow[j][i] = [u * swirl * 0.01 * unit, w * swirl * 0.01 * unit];
        }
    }
    let (ix, iy) = (1.0 / dx, 1.0 / dy);
    for i in 0..a.n {
        let g = &mut a.grain[i];
        let age = t.t - g.start;
        a.particle[i] = NONE;
        if age < 0.0 || age > life * 2.0 { continue; }
        if g.vx == 0.0 && g.vy == 0.0 { g.x += t.gone_x; g.y += t.gone_y; } // it leaves the word where that is now
        let (fx, fy) = ((g.x * ix).max(0.0).min((FX - 2) as f32), (g.y * iy).max(0.0).min((FY - 2) as f32));
        let (cx, cy) = (fx as usize, fy as usize);
        let (rx, ry) = ((fx - cx as f32).min(1.0), (fy - cy as f32).min(1.0));
        let at = |k: usize| {
            let (p, q) = (&a.flow[cy], &a.flow[cy + 1]);
            (p[cx][k] * (1.0 - rx) + p[cx + 1][k] * rx) * (1.0 - ry) + (q[cx][k] * (1.0 - rx) + q[cx + 1][k] * rx) * ry
        };
        // each has a way of its own too, so that they do not gather
        let own = 0.4 + 1.2 * chance(i, 12);
        let sway = |i: usize, k: u32| (chance(i, k) + chance(i, k + 10) - 1.0) * swirl * unit;
        // light grains follow the wind at once, heavy ones late
        let hold = 1.0 - (-t.dt * (2.0 + 5.0 * chance(i, 6))).exp();
        g.vx += (wind * (0.6 + 0.8 * chance(i, 7)) + at(0) * own + sway(i, 10) - g.vx) * hold;
        g.vy += (at(1) * own + sway(i, 11) - rise * (0.4 + 1.2 * chance(i, 8)) - g.vy) * hold;
        g.x += g.vx * t.dt;
        g.y += g.vy * t.dt;
        let left = 1.0 - age / (life * (0.5 + 1.5 * chance(i, 9)));
        if left <= 0.0 { continue; }
        a.particle[i] = Particle { x: g.x, y: g.y, radius: g.size * (left * 2.0).min(1.0), zero: 0.0, value: [1.6, 1.6 * chance(i, 13), 0.0, 0.0] };
    }
    a.n as u32
}
