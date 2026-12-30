"""Compare the two worker players with a local font in Chromium Headless Shell.

Requires playwright, esbuild and a local npm install of jassub@2.5.40.
Use --profile for a separate instrumented run. Neither package is edited.
"""
import argparse
from functools import partial
from hashlib import sha256
from http.server import SimpleHTTPRequestHandler, ThreadingHTTPServer
import json
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
from threading import Thread

from playwright.sync_api import sync_playwright

HERE = Path(__file__).resolve().parent


class Handler(SimpleHTTPRequestHandler):
    extensions_map = {**SimpleHTTPRequestHandler.extensions_map, '.mjs': 'text/javascript',
                      '.js': 'text/javascript', '.wasm': 'application/wasm'}

    def end_headers(self):
        if self.isolated:
            self.send_header('Cross-Origin-Opener-Policy', 'same-origin')
            self.send_header('Cross-Origin-Embedder-Policy', 'require-corp')
        super().end_headers()

    def log_message(self, *args):
        pass


def instrument(file, original, replacement):
    text = file.read_text('utf8')
    if text.count(original) != 1:
        raise ValueError('Unrecognized worker version in ' + str(file))
    record = """
const timings = [];
self.addEventListener('message', e => {
  if (e.data?.getTimings !== true) return;
  e.stopImmediatePropagation();
  e.ports[0].postMessage(timings.splice(0));
}, true);
"""
    file.write_text(record + text.replace(original, replacement), encoding='utf8')


def prepare(args, dest):
    pkg = args.jassub.resolve()
    version = json.loads((pkg / 'package.json').read_text('utf8'))['version']
    dist = pkg / 'dist'
    shutil.copytree(dist / 'wasm', dest / 'wasm')
    # Resolve the worker's bare imports using the installed node_modules.
    # The original Wasm, pthread entry and renderer selection are unchanged.
    for name in ('jassub.js', 'worker/worker.js'):
        path = dist / name
        content = path.read_text('utf8')
        if args.profile and name.endswith('worker.js'):
            source = dest / 'jassub-profile.js'
            source.write_text(content, encoding='utf8')
            instrument(source, """const view = this._wasm.rawRender(time, Number(repaint));
            if (!view)
                return;
            this._gpurender.render(readImages(view), self.HEAPU8RAW);""",
                       """const start = performance.now();
            const view = this._wasm.rawRender(time, Number(repaint));
            const rendered = performance.now();
            if (view) this._gpurender.render(readImages(view), self.HEAPU8RAW);
            timings.push([rendered-start, performance.now()-rendered, !!view,
                          this._gpurender.constructor.name]);""")
            content = source.read_text('utf8')
        subprocess.run([args.esbuild, '--bundle', '--format=esm', '--platform=browser',
                        '--log-level=warning', '--outfile=' + str(dest / name)],
                       cwd=path.parent, input=content.encode(), check=True)
    web = dest / 'web'
    web.mkdir()
    for pattern in ('*.mjs', 'ass-vmod.wasm'):
        for file in args.web.glob(pattern):
            shutil.copy(file, web / file.name)
    if args.profile:
        # Instrument the actual draw, including any GPU pass accounting.
        worker = web / 'render-worker.mjs'
        source = worker.read_text('utf8')
        begin = source.index('frame = repeat ?')
        end = source.index('const { data, ...summary } = frame;', begin)
        original = source[begin:end]
        marker = 'if (display) {'
        if original.count(marker) != 1:
            raise ValueError('Unrecognized display path in ' + str(worker))
        measured = original.replace(marker, """const rendered = performance.now();
        const record = () => timings.push([rendered-start, performance.now()-rendered,
          !repeat, renderer.info.gpu, bitmap?.packet, frame.data?.byteLength, frame.bounds]);
        if (!display) record();
        if (display) {""")
        instrument(worker, original, 'const start = performance.now(); ' + measured + 'record();\n          ')
    shutil.copy(args.font, dest / 'face.ttf')
    shutil.copy(HERE / 'compare_web.mjs', dest)
    (dest / 'index.html').write_text('<!doctype html><meta charset="utf-8"><body style="margin:0">', 'utf8')
    return version


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument('web', type=Path)
    p.add_argument('--jassub', type=Path, required=True, help='node_modules/jassub')
    p.add_argument('--font', type=Path, required=True, help='regular font file shared by both engines')
    p.add_argument('--language', choices=('en', 'zh'), default='en')
    p.add_argument('--family', help='font family in the ASS style, defaults to Arial or SimHei')
    p.add_argument('--esbuild', type=Path, default=shutil.which('esbuild'))
    p.add_argument('--report', type=Path, required=True)
    p.add_argument('--frames', type=int, default=75)
    p.add_argument('--rounds', type=int, default=3)
    p.add_argument('--width', type=int, default=1920)
    p.add_argument('--names', nargs='+')
    p.add_argument('--profile', action='store_true')
    p.add_argument('--offscreen', action='store_true', help='present directly on a transferred vmod canvas')
    display = p.add_mutually_exclusive_group()
    display.add_argument('--accelerated', action='store_true', help='alias for --presentation webgl2')
    display.add_argument('--presentation', choices=('2d', 'webgl2', 'webgpu'),
                         help='require this backend on a transferred worker canvas')
    p.add_argument('--isolated', action='store_true', help='enable COOP/COEP and the JASSUB pthread pool')
    p.add_argument('--gpu', choices=('auto', 'off', 'webgpu'), default='auto')
    args = p.parse_args()
    family = args.family or ('SimHei' if args.language == 'zh' else 'Arial')
    if not family.strip() or any(c in family for c in ',\r\n'):
        p.error('Choose a valid ASS font family')
    if not args.esbuild or not 1 <= args.frames <= 85 or args.rounds < 1 or args.width % 16 or args.width <= 0:
        p.error('Provide esbuild, 1 to 85 frames, positive rounds and a width divisible by 16')
    args.esbuild = args.esbuild.resolve()
    if args.report.exists():
        p.error('Choose a new report filename')
    flags = ['--enable-gpu'] + (['--use-angle=d3d11'] if sys.platform == 'win32' else [])
    with tempfile.TemporaryDirectory() as tmp, sync_playwright() as pw:
        dest = Path(tmp)
        Handler.isolated = args.isolated
        version = prepare(args, dest)
        server = ThreadingHTTPServer(('127.0.0.1', 0), partial(Handler, directory=tmp))
        Thread(target=server.serve_forever, daemon=True).start()
        root = f'http://127.0.0.1:{server.server_port}/'
        browser = pw.chromium.launch(headless=True, args=flags)
        try:
            page = browser.new_page(viewport=dict(width=args.width, height=args.width*9//16))
            log, errors = [], []
            binaries = {}
            def record_wasm(response):
                if not response.url.startswith(root + 'wasm/') or not response.url.endswith('.wasm'):
                    return
                filename = response.url.rsplit('/', 1)[-1]
                if filename not in binaries:
                    binaries[filename] = sha256((dest / 'wasm' / filename).read_bytes()).hexdigest()

            page.on('response', record_wasm)
            page.on('console', lambda msg: errors.append(msg.text) if msg.type == 'error'
                    else log.append(msg.text) if 'fontselect' in msg.text else None)
            page.on('pageerror', lambda e: errors.append(str(e)))
            page.goto(root)
            accelerated = 'webgpu' if args.presentation == 'webgpu' else (
                args.accelerated or args.presentation == 'webgl2')
            config = dict(width=args.width, frames=args.frames, gpu=args.gpu, profile=args.profile,
                          language=args.language, family=family,
                          offscreen=args.offscreen or bool(args.presentation) or args.accelerated,
                          accelerated=accelerated)
            info = page.evaluate("""async () => {
              window.bench = await import('./compare_web.mjs');
              return { isolated: crossOriginIsolated, cores: navigator.hardwareConcurrency,
                       scenes: Object.keys(bench.scenes) };
            }""")
            assert info['isolated'] == args.isolated
            data = dict(browser=browser.version, jassub=version, jassubWasm=binaries, config=config, **info,
                        font=sha256(args.font.read_bytes()).hexdigest(),
                        wasm=sha256((args.web / 'ass-vmod.wasm').read_bytes()).hexdigest(),
                        fontLog=log, errors=errors, results=[])
            print(browser.version, version, info, flush=True)
            for rep in range(args.rounds):
                for name in args.names or info['scenes']:
                    row = page.evaluate('args => bench.measure(args)', dict(**config, name=name, rep=rep))
                    if args.presentation and row['presentation'] != args.presentation:
                        raise RuntimeError('Unexpected canvas backend ' + str(row['presentation']))
                    data['results'].append(row)
                    print(rep+1, name, json.dumps(row['summary']), flush=True)
                    args.report.write_text(json.dumps(data, ensure_ascii=False, indent=2), 'utf8')
                    if errors:
                        raise RuntimeError(errors[:3])
        finally:
            browser.close()
            server.shutdown()
            server.server_close()


if __name__ == '__main__':
    main()
