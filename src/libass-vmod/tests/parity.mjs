// Compare the public on-video API to visible pixels from the original DLL.
// The reference uses BGRX. The browser returns opaque RGBA. By default
// we compare hashes only. The host fonts stay on the test machine.
export async function compareWeb(renderer, { width, height, cases, pattern = false }, capture) {
  const background = new Uint8Array(width * height * 4);
  for (let i = 0; i < background.length; i += 4) {
    // Optional RGB gradient from tests/check_random.py, after BGRX conversion.
    const x = (i / 4) % width, y = Math.floor(i / (4 * width));
    background[i] = pattern ? Math.floor(x / 7) * 31 + Math.floor(y / 5) * 17 : 32;
    background[i + 1] = pattern ? 3 * y + x : 48;
    background[i + 2] = pattern ? 2 * x : 64;
    background[i + 3] = 255;
  }
  const subtle = globalThis.crypto?.subtle ?? (await import('node:crypto')).webcrypto.subtle;
  const failures = [];
  let loaded = false;
  for (const { name, script, expected, timeMs = 2200, warning = '', readsVideo } of cases) {
    let data, reads;
    try {
      // Repeated frames omit the script. Retain the open track across
      // advancing frames, repeated timestamps and backwards seeks.
      if (script != null) {
        loaded = false;
        await renderer.load(script);
        loaded = true;
      }
      if (!loaded) throw new Error('Missing timeline script');
      ({ data, readsVideo: reads } = await renderer.render(timeMs, width, height, { background }));
    } catch (error) {
      // Report every failed case without treating two failed renders as a match.
      failures.push({ name, expected, actual: null, error: { code: error.code, message: error.message } });
      continue;
    }
    // Web Crypto needs an unshared view. A direct call to the optional
    // threaded build returns a view of its shared heap until the next call.
    const plain = data.buffer instanceof ArrayBuffer ? data : data.slice();
    const digest = new Uint8Array(await subtle.digest('SHA-256', plain));
    const hex = Array.from(digest, v => v.toString(16).padStart(2, '0')).join('');
    if (hex !== expected || (renderer.info.warning || '') !== warning ||
        (readsVideo != null && reads !== readsVideo)) {
      const failure = { name, expected, actual: hex, warning: renderer.info.warning, readsVideo: reads };
      if (capture) failure.rgba = capture(data);
      failures.push(failure);
    }
  }
  const { gpu, passes, fallbacks } = renderer.info;
  return { gpu, passes, fallbacks, count: cases.length, failures };
}

export async function compareBrowser(bundle, gpu, worker, workerURL) {
  const fonts = {};
  for (const f of document.querySelector('#reference-fonts').files)
    fonts[f.name] = await f.arrayBuffer();
  const options = {
    fonts, defaultFont: 'Arial', gpu, workerURL,
    pictures: { 'tile.png': Uint8Array.from(atob(bundle.picture), c => c.charCodeAt(0)) }
  };
  const renderer = worker
    ? await (await import('./worker.mjs')).createWorkerRenderer(options)
    : await (await import('./libass-vmod.mjs')).createRenderer(options);
  try { return await compareWeb(renderer, bundle); }
  finally { renderer.destroy(); }
}

if (typeof process !== 'undefined' && process.versions?.node) {
  const { readFileSync } = await import('node:fs');
  const { resolve, basename } = await import('node:path');
  const { pathToFileURL } = await import('node:url');
  const [build, ...files] = process.argv.slice(2);
  const { createRenderer } = await import(pathToFileURL(resolve(build, 'libass-vmod.mjs')));
  const bundle = JSON.parse(readFileSync(0, 'utf8'));
  const fonts = Object.fromEntries(files.map(f => [basename(f), readFileSync(f)]));
  const renderer = await createRenderer({
    fonts, defaultFont: bundle.defaultFont ?? 'Arial', pictures: { 'tile.png': Buffer.from(bundle.picture, 'base64') }
  });
  // Only local diagnostics request pixel data for differences.
  const capture = bundle.capture ? data => Buffer.from(data).toString('base64') : undefined;
  try { console.log(JSON.stringify(await compareWeb(renderer, bundle, capture))); }
  finally { renderer.destroy(); }
}
