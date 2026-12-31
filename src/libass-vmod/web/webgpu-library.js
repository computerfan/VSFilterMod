// Keep JSPI optional. Browsers without stack switching instantiate the
// same module and reach the synchronous WebGL or CPU implementation.
// Only the worker wraps its two render exports with WebAssembly.promising.
addToLibrary({
  vmod_run_particles: `=typeof WebAssembly.Suspending === 'function'
    ? new WebAssembly.Suspending((cfg, jobs, atlas, bins, pixels, background) =>
        Module['vmodGpu'].particles.run(HEAPU8, cfg, jobs, atlas, bins, pixels, background))
    : () => 0`,
  vmod_run_frame: `=typeof WebAssembly.Suspending === 'function'
    ? new WebAssembly.Suspending((packet, whole, film) => Module['vmodGpu'].frame.run(HEAPU8, packet, whole, film))
    : () => 0`,
  vmod_run_light: `=typeof WebAssembly.Suspending === 'function'
    ? new WebAssembly.Suspending((job, background) => Module['vmodGpu'].light.run(HEAPU8, job, background))
    : () => 0`,
  vmod_run_grid: `=typeof WebAssembly.Suspending === 'function'
    ? new WebAssembly.Suspending((batch, background) => Module['vmodGpu'].grid.run(HEAPU8, batch, background))
    : () => 0`,
  vmod_run_webgpu: `=typeof WebAssembly.Suspending === 'function'
    ? new WebAssembly.Suspending((data, words, passes, count) =>
        Module['vmodGpu'].run(HEAPU8, data, words, passes, count))
    : () => 0`,
});
