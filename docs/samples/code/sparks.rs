// sparks.ass: sparks that fly off the letters in arcs, and cool down. A stateless program: the time alone says where they are
#![allow(static_mut_refs)]
mod vmoe;
use vmoe::*;

const SPARKS: usize = 2400;
const TAIL: usize = 6; // dots of a spark, one behind the other on its way
struct All { told: Told, rim: [[f32; 2]; 16384], n: usize, particle: [Particle; SPARKS * (TAIL + 1)] }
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
    let t = &a.told;
    let v = |k: usize| t.value[k][0];
    let (many, speed, gravity, life) = (v(0), v(1), v(2), v(3));
    let (cols, rows) = (t.cols as usize, t.rows as usize);
    if n == 0 {
        // the rim of the letters, which stays as it is: cells with a letter that have a neighbour without
        for k in 0..cols * rows {
            let (i, j) = (k % cols, k / cols);
            if t.letters[k] <= 0.5 || i == 0 || j == 0 || i + 1 == cols || j + 1 == rows || a.n == a.rim.len() { continue; }
            if [k - 1, k + 1, k - cols, k + cols].iter().all(|q| t.letters[*q] > 0.5) { continue; }
            a.rim[a.n] = [t.x0 + i as f32 * t.cell, t.y0 + j as f32 * t.cell];
            a.n += 1;
        }
        return 0;
    }
    if a.n == 0 { return 0; }
    let sparks = (SPARKS as f32 * many * 0.01).min(SPARKS as f32) as usize;
    for i in 0..sparks {
        let to = &mut a.particle[i * (TAIL + 1)..][..TAIL + 1];
        for p in to.iter_mut() { *p = NONE; }
        // one spark after another in the same place of the list, each with a chance of its own
        let long = life * (0.4 + 0.9 * chance(i, 1));
        let turn = t.t / long + chance(i, 2);
        let age = turn.fract() * long;
        if t.t < age { continue; } // it would have flown before the line began
        let one = i + SPARKS * (turn as usize + 1);
        let at = a.rim[(chance(one, 3) * a.n as f32) as usize % a.n];
        let (angle, quick) = ((chance(one, 4) + chance(one, 5) - 1.0) * 1.5, speed * (0.25 + 0.75 * chance(one, 6)));
        let (vx, vy) = (angle.sin() * quick, -angle.cos() * quick);
        // thrown, held back by the air and pulled down: where it is after so many seconds, with no step in between
        let drag = 1.6f32;
        let place = |s: f32| {
            let far = (1.0 - (-drag * s).exp()) / drag;
            (at[0] + t.gone_x + vx * far, at[1] + t.gone_y + vy * far + gravity * (s - far) / drag)
        };
        let heat = 1.0 - age / long;
        let light = heat * heat * (0.7 + 0.3 * (t.t * 0.05 + 40.0 * chance(one, 7)).sin());
        let colour = [1.0, 0.25 + 0.75 * heat, heat * heat * heat];
        for k in 0..TAIL {
            let s = age * 0.001 - k as f32 * 0.005;
            if s < 0.0 { break; }
            let ((x, y), dim) = (place(s), light * (1.0 - k as f32 / TAIL as f32));
            to[k] = Particle { x, y, radius: 2.6 - 0.2 * k as f32, zero: 0.0, value: [colour[0] * dim * 1.6, colour[1] * dim * 1.6, colour[2] * dim * 1.6, 0.0] };
        }
        let (x, y) = place(age * 0.001);
        let glow = light * 0.10;
        to[TAIL] = Particle { x, y, radius: 16.0, zero: 0.0, value: [glow, glow * 0.45 * colour[1], glow * 0.1, 0.0] };
    }
    (sparks * (TAIL + 1)) as u32
}
