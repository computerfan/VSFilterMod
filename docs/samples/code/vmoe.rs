#![allow(dead_code)]
// What the filter and a program of particles say to each other. A program has three functions:
//   vmoe_cells(cols, rows)  where the filter may write TOLD: 96 numbers, then the letters. 0: too many cells
//   vmoe_step(n)            makes step n, from 0 at the line's start on, and gives how many particles there are. A program that
//                           is "stateless" gets step 0 for the line's start, and then step 1 for each frame, with that frame's t
//   vmoe_particles()        where the particles are
// It has no other way out: no files, no clock, no chance. The same letters and values always give the same particles.

pub const CELLS: usize = 1 << 17;
#[repr(C)]
pub struct Told {
    pub version: f32,
    pub cols: f32, pub rows: f32, pub cell: f32,      // the letters' cells, and their width in script pixels
    pub x0: f32, pub y0: f32,                         // the middle of the first cell where the line starts
    pub width: f32, pub height: f32,                  // PlayResX and PlayResY
    pub w: f32, pub h: f32,                           // the word's size
    pub dt: f32,                                      // seconds from step to step; 0 for a stateless one
    pub dur: f32,                                     // the line's length, ms
    pub left: f32, pub top: f32, pub right: f32, pub bottom: f32, // where particles are drawn
    pub t: f32, pub now: f32,                         // this step in the line and in the script, ms
    pub box_x: f32, pub box_y: f32,                   // the word's corner
    pub gone_x: f32, pub gone_y: f32,                 // how far \move has brought the word
    pub rest: [f32; 10],
    pub value: [[f32; 4]; 16],                        // the tag's values; the parts of a colour are 0 to 1
    pub letters: [f32; 2 * CELLS],                    // how much of each cell the letters cover, row by row; then with
}                                                     // their border

// a particle is drawn as a soft dot: its values, times (1 - d * d)^2, where d is 1 at the radius. Dots add up. A radius of 0
// is no particle. Between two steps the filter moves particle i of one to particle i of the other
#[repr(C)]
#[derive(Clone, Copy)]
pub struct Particle { pub x: f32, pub y: f32, pub radius: f32, pub zero: f32, pub value: [f32; 4] }
pub const NONE: Particle = Particle { x: 0.0, y: 0.0, radius: 0.0, zero: 0.0, value: [0.0; 4] };

// numbers from 0 to 1 that look like chance
pub fn chance(i: usize, k: u32) -> f32 {
    let mut h = (i as u32).wrapping_mul(0x9E3779B1) ^ k.wrapping_mul(0x85EBCA77);
    h = (h ^ (h >> 15)).wrapping_mul(0x2C1B3C6D);
    h = (h ^ (h >> 12)).wrapping_mul(0x297A2D39);
    ((h ^ (h >> 15)) >> 8) as f32 / 16777216.0
}
