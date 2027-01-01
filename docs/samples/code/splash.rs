// splash.ass: letters that turn to water, fall and splash. The water is made of particles that keep their distance
// (double density relaxation, after Clavet, Beaudoin and Poulin, "Particle-based Viscoelastic Fluid Simulation", 2005)
#![allow(static_mut_refs)]
mod vmoe;
use vmoe::*;

const MOST: usize = 12000;
const GRID: usize = 1 << 16;
struct All {
    told: Told,
    n: usize, s: f32, h: f32, rho0: f32, floor: f32,
    x: [f32; MOST], y: [f32; MOST], vx: [f32; MOST], vy: [f32; MOST], px: [f32; MOST], py: [f32; MOST],
    ax: [f32; MOST], ay: [f32; MOST], near: [f32; MOST], dense: [f32; MOST], start: [f32; MOST], free: [bool; MOST],
    gx: f32, gy: f32, nx: usize, ny: usize,
    first: [u32; GRID + 1], fill: [u32; GRID + 1], who: [u32; MOST], cell: [u32; MOST],
    particle: [Particle; MOST],
}
static mut ALL: All = unsafe { core::mem::zeroed() };

#[no_mangle]
pub extern "C" fn vmoe_cells(cols: u32, rows: u32) -> *mut Told {
    unsafe { if cols as usize * rows as usize > CELLS { core::ptr::null_mut() } else { &mut ALL.told } }
}
#[no_mangle]
pub extern "C" fn vmoe_particles() -> *const Particle { unsafe { ALL.particle.as_ptr() } }

impl All {
    // particles on a lattice of triangles within the letters, so wide that all find room
    fn fill_letters(&mut self) {
        let t = &self.told;
        let (cols, rows) = (t.cols as usize, t.rows as usize);
        let full: f32 = t.letters[..cols * rows].iter().sum::<f32>() * t.cell * t.cell;
        let mut s = 4.5 * t.height / 1080.0;
        s = s.max((full * 1.1 / (MOST as f32 * 0.866)).sqrt());
        self.s = s;
        self.floor = t.box_y + t.h + t.value[4][0];
        self.h = 2.0 * s;
        let row = s * 0.866;
        let (w, h) = (cols as f32 * t.cell, rows as f32 * t.cell);
        for j in 0..(h / row) as usize {
            for i in 0..(w / s) as usize {
                let x = (i as f32 + if j & 1 == 1 { 0.75 } else { 0.25 }) * s;
                let y = (j as f32 + 0.5) * row;
                let k = ((y / t.cell) as usize).min(rows - 1) * cols + ((x / t.cell) as usize).min(cols - 1);
                if t.letters[k] < 0.5 || self.n == MOST { continue; }
                let n = self.n;
                self.x[n] = t.x0 - t.cell * 0.5 + x;
                self.y[n] = t.y0 - t.cell * 0.5 + y;
                self.start[n] = t.value[0][0] + (self.x[n] - t.box_x) / t.w * t.value[1][0];
                self.n += 1;
            }
        }
        // the density at which the particles rest as they lie in the letters
        self.rho0 = 6.0 * 0.25 + 6.0 * (1.0 - 0.866f32) * (1.0 - 0.866) + 6.0 * 0.125 * 0.3125;
    }
    fn sort(&mut self) {
        let n = self.n;
        let (mut x0, mut x1, mut y0, mut y1) = (1e9f32, -1e9f32, 1e9f32, -1e9f32);
        for i in 0..n { x0 = x0.min(self.x[i]); x1 = x1.max(self.x[i]); y0 = y0.min(self.y[i]); y1 = y1.max(self.y[i]); }
        let mut c = self.h;
        while ((x1 - x0) / c + 4.0) * ((y1 - y0) / c + 4.0) > (GRID - 1) as f32 { c *= 2.0; }
        self.gx = x0 - c;
        self.gy = y0 - c;
        self.nx = ((x1 - self.gx) / c) as usize + 2;
        self.ny = ((y1 - self.gy) / c) as usize + 2;
        let m = self.nx * self.ny;
        self.first[..=m].fill(0);
        for i in 0..n {
            // (rounding can put the topmost one just outside row 1, and row 0 has none above it to look at)
            let row = (((self.y[i] - self.gy) / c) as usize).max(1);
            let k = row * self.nx + ((self.x[i] - self.gx) / c) as usize;
            self.cell[i] = k as u32;
            self.first[k + 1] += 1;
        }
        for k in 1..=m { self.first[k] += self.first[k - 1]; }
        self.fill[..m].copy_from_slice(&self.first[..m]);
        for i in 0..n {
            let k = self.cell[i] as usize;
            self.who[self.fill[k] as usize] = i as u32;
            self.fill[k] += 1;
        }
    }
    #[inline(always)]
    fn around<F: FnMut(&All, usize, f32, f32, f32)>(&self, i: usize, mut f: F) {
        let (xi, yi, h2) = (self.x[i], self.y[i], self.h * self.h);
        let k = self.cell[i] as usize;
        for row in [k - self.nx, k, k + self.nx] {
            let a = self.first[row - 1] as usize;
            let b = (self.first[row + 2] as usize).min(a + 160);
            for q in a..b {
                let j = self.who[q] as usize;
                let (dx, dy) = (self.x[j] - xi, self.y[j] - yi);
                let d2 = dx * dx + dy * dy;
                if d2 < h2 && j != i { f(self, j, dx, dy, d2); }
            }
        }
    }
    fn step(&mut self, dt: f32, t: f32) {
        let n = self.n;
        let (g, thick, floor) = (self.told.value[2][0], self.told.value[3][0] * 0.01, self.floor);
        let (ih, s) = (1.0 / self.h, self.s);
        let drag = 1.0 / (1.0 + 3.0 * thick * thick * dt);
        for i in 0..n {
            if !self.free[i] {
                if t < self.start[i] { continue; }
                self.free[i] = true;
                self.x[i] += self.told.gone_x;
                self.y[i] += self.told.gone_y;
            }
            self.vx[i] *= drag;
            self.vy[i] = (self.vy[i] + g * dt) * drag;
            self.px[i] = self.x[i];
            self.py[i] = self.y[i];
            self.x[i] += self.vx[i] * dt;
            self.y[i] += self.vy[i] * dt;
        }
        self.sort();
        {
            for i in 0..n {
                let (mut r, mut q) = (0.0f32, 0.0f32);
                self.around(i, |_, _, _, _, d2| { let u = 1.0 - d2.sqrt() * ih; r += u * u; q += u * u * u; });
                self.dense[i] = r;
                self.near[i] = q;
            }
            for i in 0..n {
                if !self.free[i] { continue; }
                let (mut ax, mut ay) = (0.0f32, 0.0f32);
                self.around(i, |a, j, dx, dy, d2| {
                    let d = d2.sqrt().max(1e-3);
                    let u = 1.0 - d * ih;
                    let push = 0.8 * ((a.dense[i] + a.dense[j]) * 0.5 - a.rho0) * u + 0.25 * (a.near[i] + a.near[j]) * u * u;
                    ax -= push * dx / d;
                    ay -= push * dy / d;
                });
                self.ax[i] = ax * s * 0.4;
                self.ay[i] = ay * s * 0.4;
            }
            for i in 0..n { if self.free[i] { self.x[i] += self.ax[i]; self.y[i] += self.ay[i]; } }
        }
        let fast = 0.5 * self.h / dt;
        for i in 0..n {
            if !self.free[i] { continue; }
            if self.y[i] > floor && self.py[i] <= floor + s {
                self.y[i] = floor - (self.y[i] - floor) * 0.2;
                self.x[i] = self.px[i] + (self.x[i] - self.px[i]) * 0.985;
            }
            let (mut u, mut w) = ((self.x[i] - self.px[i]) / dt, (self.y[i] - self.py[i]) / dt);
            let v = (u * u + w * w).sqrt();
            if v > fast { u *= fast / v; w *= fast / v; }
            self.vx[i] = u;
            self.vy[i] = w;
        }
        // neighbours pull each other along
        let x = 0.05 + thick * thick;
        for i in 0..n {
            if !self.free[i] { continue; }
            let (mut m, mut u, mut w) = (0.0f32, 0.0f32, 0.0f32);
            let (vx, vy) = (self.vx[i], self.vy[i]);
            self.around(i, |a, j, _, _, d2| { let q = 1.0 - d2.sqrt() * ih; m += q * q; u += q * q * (a.vx[j] - vx); w += q * q * (a.vy[j] - vy); });
            let k = if m > 0.0 { x / m } else { 0.0 };
            self.ax[i] = vx + u * k;
            self.ay[i] = vy + w * k;
        }
        for i in 0..n { if self.free[i] { self.vx[i] = self.ax[i]; self.vy[i] = self.ay[i]; } }
    }
}

#[no_mangle]
pub extern "C" fn vmoe_step(n: u32) -> u32 {
    let a = unsafe { &mut ALL };
    if n == 0 { a.fill_letters(); }
    else if a.n > 0 && a.told.t >= a.told.value[0][0] {
        const PARTS: usize = 4;
        let dt = a.told.dt / PARTS as f32;
        for k in 0..PARTS { a.step(dt, a.told.t - a.told.dt * 1000.0 * (PARTS - 1 - k) as f32 / PARTS as f32); }
    }
    // (the letters are drawn by the formula until they let go)
    for i in 0..a.n {
        a.particle[i] = if a.free[i] { Particle { x: a.x[i], y: a.y[i], radius: a.s * 1.6, zero: 0.0, value: [0.6, 0.0, 0.0, 0.0] } } else { NONE };
    }
    a.n as u32
}
