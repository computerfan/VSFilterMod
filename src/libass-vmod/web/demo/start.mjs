import { start } from './demo.mjs';

// Keep the single-file preview and ordinary HTTP deployments independent
// of shared memory. An isolated host can opt in with ?parallel=1.
const parallel = globalThis.crossOriginIsolated && typeof SharedArrayBuffer === 'function' &&
  new URL(location.href).searchParams.get('parallel') === '1';
await start({ parallelWorkerURL: parallel ? new URL('../parallel/render-worker.mjs', import.meta.url) : null });
