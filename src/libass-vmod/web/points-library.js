// Emscripten creates one closure per renderer. Only Gate's checked, metered
// module reaches this bridge. No imports, start section, shared memory, or
// callbacks into the renderer. Failed compilation leaves WAMR available.
addToLibrary({
  vmod_points_compile: (key, ptr, length) => {
    try {
      const code = new WebAssembly.Module(HEAPU8.subarray(ptr, ptr + length));
      if (WebAssembly.Module.imports(code).length) return 0;
      (Module['vmodPointCode'] ??= new Map()).set(key, code);
      return 1;
    } catch { return 0; }
  },
  vmod_points_unload: key => { Module['vmodPointCode'].delete(key); },
  vmod_points_create: (id, key) => {
    const code = Module['vmodPointCode']?.get(key);
    if (!code) return 0;
    try {
      const guest = new WebAssembly.Instance(code).exports;
      const size = guest.m.buffer.byteLength;
      if (!size || size > 16 * 1024 * 1024 || typeof guest.w.value !== 'bigint') return 0;
      (Module['vmodPointRuns'] ??= new Map()).set(id, guest);
      return size;
    } catch { return 0; }
  },
  vmod_points_destroy: id => { Module['vmodPointRuns'].delete(id); },
  vmod_points_call: (id, op, args, budget) => {
    const guest = Module['vmodPointRuns'].get(id);
    const work = new DataView(HEAPU8.buffer, budget, 8);
    guest.w.value = work.getBigInt64(0, true);
    const i = args >>> 2;
    try {
      const result = op === 0 ? guest.c(HEAP32[i], HEAP32[i + 1]) :
                     op === 1 ? guest.s(HEAP32[i]) : guest.p();
      HEAP32[i] = result;
      if (op === 1) Module['vmodPointSteps'] = (Module['vmodPointSteps'] || 0) + 1;
      return 1;
    } catch {
      // A guest trap, including an exhausted instruction budget, ends the
      // step. Never retry it with a fresh budget in another runtime.
      return 0;
    } finally {
      work.setBigInt64(0, guest.w.value, true);
    }
  },
  vmod_points_interpreted: () => {
    Module['vmodInterpretedSteps'] = (Module['vmodInterpretedSteps'] || 0) + 1;
  },
  // Reacquire both memory views on each crossing. Even a guest grow(0)
  // can detach the previous buffer. C++ checks offsets against fixed size.
  vmod_points_read: (id, start, out, length) => {
    const memory = Module['vmodPointRuns'].get(id).m;
    HEAPU8.set(new Uint8Array(memory.buffer, start, length), out);
  },
  vmod_points_write: (id, start, src, length) => {
    const memory = Module['vmodPointRuns'].get(id).m;
    new Uint8Array(memory.buffer, start, length).set(HEAPU8.subarray(src, src + length));
  },
  vmod_points_snapshot: (id, ptr, globals, length, restore) => {
    const guest = Module['vmodPointRuns'].get(id);
    const bytes = new Uint8Array(guest.m.buffer);
    // The private dump/load helpers borrow at most 1000 * 8 bytes at the
    // front of linear memory. Restore those bytes before the next call.
    if (restore) {
      if (length) {
        bytes.set(HEAPU8.subarray(globals, globals + length));
        guest.l();
      }
      bytes.set(HEAPU8.subarray(ptr, ptr + bytes.length));
    } else {
      HEAPU8.set(bytes, ptr);
      if (length) {
        guest.d();
        HEAPU8.set(bytes.subarray(0, length), globals);
        bytes.set(HEAPU8.subarray(ptr, ptr + length));
      }
    }
  },
});
