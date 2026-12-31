"""Run interop fixtures in a browser and a worker, then exercise the demo with local video.

Requires Playwright, FFmpeg and the native and Wasm builds.
Install the test browser using "python -m playwright install firefox" or
"python -m playwright install chromium --only-shell" or "python -m playwright install webkit".
"""
import argparse
import base64
import json
from functools import partial
from http.server import SimpleHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path
from shutil import copy, copytree
import subprocess
import sys
import tempfile
from threading import Thread
from playwright.sync_api import sync_playwright
from interop import HERE, fixtures, native


class Handler(SimpleHTTPRequestHandler):
    extensions_map = {**SimpleHTTPRequestHandler.extensions_map,
                      ".mjs": "text/javascript", ".wasm": "application/wasm"}

    isolated = False

    def end_headers(self):
        if self.isolated:
            self.send_header('Cross-Origin-Opener-Policy', 'same-origin')
            self.send_header('Cross-Origin-Embedder-Policy', 'require-corp')
        super().end_headers()

    def log_message(self, *args):
        pass


class Server(ThreadingHTTPServer):
    # A cold worker fetches its Wasm module and ES module tree in parallel.
    request_queue_size = 64


def test_local_fonts(page, root):
    # Use the generated test font even on browsers without Local Font Access.
    # The test never needs to request access to a user's font collection.
    font = base64.b64encode((root/"grid.ttf").read_bytes()).decode("ascii")
    page.add_init_script("""(() => {
        window.queries = 0;
        window.reads = 0;
        Object.defineProperty(window, 'queryLocalFonts', {configurable: true, value: async () => {
            if (++window.queries === 1) throw new DOMException('Denied', 'NotAllowedError');
            return [{family: 'Vmod Interop', style: 'Regular', fullName: 'Vmod Interop',
              postscriptName: 'VmodInterop', blob: async () => {
                ++window.reads;
                return new Blob([Uint8Array.from(atob('%s'), c => c.charCodeAt(0))]);
              }}];
        }});
    })()""" % font)
    page.reload()
    page.wait_for_function("!document.getElementById('systemFonts').disabled")
    page.locator("[name=output][value=overlay]").check()
    page.wait_for_function("!document.getElementById('open').disabled")
    page.locator("#files").set_input_files(root/"local.ass")
    page.locator("#notice button").wait_for()
    assert "Vmod Interop" in page.locator("#notice").text_content()
    assert page.evaluate("window.queries") == 0
    page.locator("#notice button").click()
    page.wait_for_function("document.getElementById('fontStatus').textContent.includes('未获得')")
    assert page.evaluate("window.reads") == 0
    page.locator("#seek").evaluate("s=>{s.value=1234; s.dispatchEvent(new Event('input'))}")
    page.locator("#notice button").click()
    page.wait_for_function("document.getElementById('summary').textContent === '1 条 · 320 × 180'")
    assert page.locator("#notice").is_hidden()
    assert page.locator("#systemFonts").get_attribute("aria-pressed") == "true"
    assert "系统Vmod Interop" in page.locator("#tracks").text_content()
    assert page.locator("#seek").input_value() == "1234"
    assert page.evaluate("[window.queries,window.reads]") == [2, 1]
    capture = "c=>c.toDataURL()"
    expected = page.locator("#screen").evaluate(capture)
    assert page.locator("#screen").evaluate("c=>c.getContext('2d').getImageData(0,0,c.width,c.height).data.some(Boolean)")
    if not page.evaluate("typeof OffscreenCanvas === 'function'"):
        for mode, thread in [('on', '主线程'), ('auto', 'Worker')]:
            page.locator(f"[name=gpu][value={mode}]").check()
            page.wait_for_function("t => document.getElementById('thread').textContent === t", arg=thread)
            assert page.locator("#seek").input_value() == "1234"
            assert page.locator("#notice").is_hidden()
            assert page.locator("#screen").evaluate(capture) == expected
            assert page.evaluate("[window.queries,window.reads]") == [2, 1]
    page.locator("#systemFonts").click()
    page.locator("#notice button").wait_for()
    assert "系统Vmod Interop" not in page.locator("#tracks").text_content()
    assert page.locator("#screen").evaluate(capture) != expected
    page.locator("#files").set_input_files(root/"grid.ttf")
    page.wait_for_function("document.getElementById('tracks').textContent.includes('grid.ttf')")
    page.wait_for_function("document.getElementById('bytes').title !== '0 B'")
    assert page.locator("#seek").input_value() == "1234"
    assert page.locator("#notice").is_hidden()
    assert page.locator("#screen").evaluate(capture) == expected
    assert page.evaluate("[window.queries,window.reads]") == [2, 1]
    # Firefox restores radio buttons on reload. Leave the next demo test in
    # full-frame mode, just as it was before this overlay check.
    page.locator("[name=output][value=video]").check()
    page.wait_for_function("document.getElementById('bytes').title === '2073600 B'")
    print("Local font opt-in, denial, redraw, disable and manual recovery passed", flush=True)


def test_demo(page, root, http_video=False, webgpu=False, offline=None, parallel=False):
    requests = []
    if offline:
        page.on("request", lambda request: requests.append(request.url)
                if request.url.startswith(("http:", "https:")) else None)
        page.context.set_offline(True)
    page.goto(offline.resolve().as_uri() if offline else "/demo/?parallel=1" if parallel else "/demo/")
    page.locator("#play").wait_for()
    page.wait_for_function("document.getElementById('thread').textContent !== '—' || "
                           "(!document.getElementById('notice').hidden && "
                           "!document.getElementById('notice').textContent.includes('…'))")
    has_canvas = page.evaluate("typeof OffscreenCanvas === 'function'")
    assert page.locator("#thread").text_content() == "Worker", page.locator("body").inner_text()[:500]
    helpers = page.locator("#thread").get_attribute("data-helpers")
    if parallel:
        assert helpers is not None and int(helpers) <= page.evaluate("navigator.hardwareConcurrency >> 1")
        print("Preview helpers", helpers, flush=True)
    else:
        assert helpers is None
    assert page.locator("#notice").is_hidden()
    assert page.locator("#systemFonts").is_enabled() == page.evaluate(
        "isSecureContext && typeof window.queryLocalFonts === 'function'")
    assert page.locator("#size").text_content() == "960 × 540"
    assert page.locator("#summary").text_content() == "5 条 · 960 × 540"
    assert page.locator("#bytes").get_attribute("title") == "2073600 B"
    sample = page.locator("#source").input_value()
    assert page.locator("[name=gpu][value=auto]").is_checked()
    assert page.locator("#passes").text_content() == "0"
    assert page.locator("#framePasses").text_content() == "0 次"
    assert page.locator("#pointSteps").text_content() == "—"
    if webgpu:
        assert page.locator("#engine").text_content() == "WebGPU"
    page.locator("[name=gpu][value=webgpu]").check()
    page.wait_for_function("(document.getElementById('engine').textContent === 'WebGPU' && "
                           "+document.getElementById('passes').textContent > 0) || "
                           "document.getElementById('warning').textContent.includes('WebGPU 不可用')")
    backend = page.locator("#engine").text_content()
    if webgpu:
        assert backend == "WebGPU", page.locator("#warning").text_content()
        assert int(page.locator("#passes").text_content()) > 0
        assert int(page.locator("#framePasses").text_content().split()[0]) > 0
        assert page.locator("#fallbacks").text_content() == "0"
    print("Preview requested WebGPU, selected", backend, flush=True)
    if not has_canvas:
        # WebGL needs a canvas, while the CPU Worker can return raw RGBA.
        # Switching threads must keep the applied track and pending edits.
        page.locator("#source").fill("unapplied draft")
        page.locator("[name=gpu][value=on]").check()
        page.wait_for_function("document.getElementById('thread').textContent === '主线程' && "
                               "!document.getElementById('play').disabled")
        assert page.locator("#engine").text_content() in ("WebGL 2", "CPU")
        page.locator("[name=gpu][value=auto]").check()
        page.wait_for_function("document.getElementById('thread').textContent === 'Worker'")
        assert page.locator("#source").input_value() == "unapplied draft"
        assert page.locator("#seek").input_value() == "2400"
        assert page.locator("#notice").is_hidden()
        page.locator("#source").fill(sample)
    if page.locator("#thread").text_content() == "Worker":
        # A slow worker must not make a no-video preview request larger
        # and larger jumps, or move the displayed clock ahead of the image.
        page.evaluate("""() => {
            const send = Worker.prototype.postMessage;
            window.times = [];
            window.restoreWorker = () => { Worker.prototype.postMessage = send; };
            Worker.prototype.postMessage = function (msg, ...args) {
                if (msg.action !== 'render') return send.call(this, msg, ...args);
                times.push(msg.args[0]);
                setTimeout(() => send.call(this, msg, ...args), 80);
            };
        }""")
    page.locator("#play").click()
    page.wait_for_function("+document.getElementById('seek').value > 2480 && "
                           "document.getElementById('fps').textContent.endsWith(' fps')")
    page.locator("#play").click()
    if page.locator("#thread").text_content() == "Worker":
        times = page.evaluate("() => times")
        # Let the outstanding job finish. Its completion callback must not
        # start a new job after pause, even if it missed the next deadline.
        page.wait_for_function("ms => +document.getElementById('seek').value >= ms", arg=times[-1])
        assert page.evaluate("""async () => {
            await new Promise(resolve => requestAnimationFrame(() => requestAnimationFrame(resolve)));
            restoreWorker();
            return times;
        }""") == times
        assert len(times) >= 3 and all(b-a in (33, 34) for a, b in zip(times, times[1:])), times
    page.locator("[name=gpu][value=off]").check()
    page.wait_for_function("document.getElementById('engine').textContent === 'CPU'")
    page.locator("[name=output][value=overlay]").check()
    page.wait_for_function("document.getElementById('warning').textContent.includes('视频合成')")
    assert 0 < int(page.locator("#bytes").get_attribute("title").split()[0]) < 960*540*4
    # An asynchronous render in flight must not paint over the final empty frame.
    page.locator("#seek").evaluate("""el => {
        for (const t of [400, 2800, 1600, 7200, 2000, 8000]) {
            el.value = t;
            el.dispatchEvent(new Event('input'));
        }
    }""")
    page.wait_for_function("document.getElementById('bytes').title === '0 B'")
    assert page.locator("#screen").evaluate(
        "c=>!c.getContext('2d').getImageData(0,0,c.width,c.height).data.some(Boolean)")
    page.locator("#source").fill("invalid script")
    page.locator("#apply").click()
    page.locator("#notice").wait_for()
    assert "解析失败" in page.locator("#notice").text_content()
    assert page.locator("#seek").get_attribute("max") == "8000"
    page.locator("#source").fill(sample.replace("0:00:08.00", "0:00:03.25"))
    page.locator("#apply").click()
    page.wait_for_function("document.getElementById('seek').max === '3250'")
    assert page.locator("#notice").is_hidden()
    page.locator("#reset").click()
    page.wait_for_function("document.getElementById('seek').max === '8000'")
    # Playwright WebKit on Windows uses Media Foundation. This build
    # accepts HTTP MP4 but can reject even a valid local Blob URL.
    name = "video.mp4" if http_video else "video.webm"
    if not offline:
        codec = (["-c:v", "libx264", "-profile:v", "baseline", "-movflags", "+faststart"] if http_video
                 else ["-c:v", "libvpx", "-deadline", "realtime"])
        subprocess.run(["ffmpeg", "-loglevel", "error", "-f", "lavfi", "-i", "testsrc2=size=320x180:rate=12",
                        "-t", "2", *codec, str(root/name)], check=True)
        frames = page.evaluate("async args=>(await import('/browser.mjs')).verifyVideo(...args)",
                               [name, not http_video])
        print("Worker attached to", "HTTP MP4" if http_video else "Blob WebM", frames, "frames", flush=True)
        print("Paused replacement, push and discard passed on the main thread and Worker", flush=True)
    page.locator("#files").set_input_files([root/"local.ass", root/name, root/"grid.ttf", root/"tiles.png"])
    page.wait_for_function("document.getElementById('size').textContent === '320 × 180' || "
                           "document.getElementById('notice').textContent.includes('无法解码')")
    if http_video and page.locator("#notice").is_visible():
        assert "无法解码" in page.locator("#notice").text_content()
        assert page.locator("#video").is_hidden()
        page.wait_for_function("document.getElementById('summary').textContent === '1 条 · 320 × 180'")
        assert "grid.ttf" in page.locator("#tracks").text_content()
        print("Local Blob video unsupported, verified recovery to the still preview", flush=True)
    else:
        page.wait_for_function("document.getElementById('size').textContent === '320 × 180'")
        assert page.locator("#notice").is_hidden()
        assert "grid.ttf" in page.locator("#tracks").text_content()
        seek = page.locator("#seek")
        page.locator("#play").click()
        page.wait_for_function("+document.getElementById('seek').value > 180")
        page.locator("#play").click()
        assert page.locator("#video").evaluate("v=>v.paused")
        for t in (1300, 250):
            seek.evaluate("(el,t)=>{el.value=t; el.dispatchEvent(new Event('input'))}", t)
            page.wait_for_function("t=>!document.getElementById('video').seeking && "
                                   "Math.abs(document.getElementById('video').currentTime*1000-t)<10", arg=t)
            assert abs(float(seek.input_value())-t) <= 90
        page.locator("[name=output][value=video]").check()
        assert page.locator("#notice").is_hidden()
        page.wait_for_function("document.getElementById('screen').getContext('2d')"
                               ".getImageData(0,0,1,1).data[3] === 255")
    page.locator("#reset").click()
    # A rejected Blob video has already restored the same background and
    # dimensions. Wait for the new sample and renderer before reloading,
    # or WebKit can cancel the still-pending Wasm request.
    page.wait_for_function("!document.getElementById('reset').disabled && "
                           "document.getElementById('video').hidden && "
                           "document.getElementById('summary').textContent === '5 条 · 960 × 540' && "
                           "document.getElementById('size').textContent === '960 × 540'")
    page.set_viewport_size(dict(width=390, height=844))
    assert page.evaluate("document.documentElement.scrollWidth") <= 390
    test_local_fonts(page, root)
    # CSP, older browsers and embedded players may disallow module workers.
    page.add_init_script("window.Worker = class { constructor() { throw new DOMException('blocked') } }")
    page.reload()
    page.wait_for_function("document.getElementById('thread').textContent === '主线程'")
    assert page.locator("#warning").is_visible() and page.locator("#notice").is_hidden()
    assert page.locator("#bytes").get_attribute("title") == "2073600 B"
    assert not requests, requests


def check_original(page, upstream, gpu, worker_gpu, webgpu, timeline, samples, mixed, worker_url):
    from parity import check_web, reference_fonts, web_reference
    checks = [(web_reference(upstream), check_web, reference_fonts())]
    if timeline:
        from timeline import check_timeline
        checks.append((timeline, check_timeline, reference_fonts()))
    if samples:
        from samples import check_samples, sample_fonts
        checks.append((samples, check_samples, sample_fonts()))
    if mixed:
        from mixed import check_mixed, mixed_fonts
        checks.append((mixed, check_mixed, mixed_fonts()))
    # Playwright supplies the local files directly, outside the HTTP root.
    page.evaluate("""() => {
        const input = document.createElement('input');
        input.type = 'file';
        input.multiple = true;
        input.id = 'reference-fonts';
        document.body.append(input);
    }""")
    selected = None
    for worker, mode, required in [(False, 'on' if gpu else 'off', gpu),
                                   (True, 'webgpu' if webgpu else 'on' if worker_gpu else 'off',
                                    webgpu or worker_gpu)]:
        for bundle, check, fonts in checks:
            if fonts != selected:
                page.locator('#reference-fonts').set_input_files(fonts)
                selected = fonts
            result = page.evaluate("async args => (await import('./parity.mjs')).compareBrowser(...args)",
                                   [bundle, mode, worker, worker_url])
            check(result, len(bundle['cases']))
            if required:
                assert result['passes'] and not result['fallbacks'], result
                if mode == 'webgpu':
                    assert result['gpu'] == 'WebGPU', result


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("library", type=Path)
    parser.add_argument("web", type=Path)
    parser.add_argument("--parallel", type=Path, help="exercise the optional shared-memory Worker build")
    parser.add_argument("--browser", choices=("firefox", "chromium", "webkit"), default="firefox",
                        help="use Playwright Firefox (default), Chromium Headless Shell or WebKit")
    parser.add_argument("--chrome", help=argparse.SUPPRESS)
    parser.add_argument("--upstream", type=Path,
                        help="also compare all tags on video with the original Windows DLL and fonts")
    parser.add_argument("--timeline", type=Path, help="replay a timeline.py report from the same DLLs and fonts")
    parser.add_argument("--samples", type=Path, help="replay a samples.py report from the same DLLs and fonts")
    parser.add_argument("--mixed", type=Path, help="replay a mixed.py report against Node/Wasm")
    parser.add_argument("--offline", type=Path, help="also exercise an offline HTML file with networking disabled")
    parser.add_argument("--all-tags", action="store_true", help="also exercise every active tag")
    gpu_args = parser.add_mutually_exclusive_group()
    gpu_args.add_argument("--gpu", action="store_true", help="require GPU jobs on the main thread and worker")
    gpu_args.add_argument("--gpu-main", action="store_true", help="require WebGL 2 on the main thread only")
    parser.add_argument("--webgpu", action="store_true", help="require WebGPU compute and JSPI on the worker")
    parser.add_argument("--benchmark", type=Path, help="save worker latency medians and pass counts as JSON")
    args = parser.parse_args()
    # Windows Chrome can check for a blank account password on each new
    # profile. Repeated launches can lock the local user out. Never start
    # the installed browser with an ephemeral profile in this test.
    if args.chrome is not None:
        parser.error("--chrome has been removed. Use Playwright Firefox or Chromium Headless Shell "
                     "via --browser. Repeated fresh Chrome profiles can lock a Windows account.")
    timeline = None
    if args.timeline:
        if not args.upstream:
            parser.error("--timeline also requires --upstream")
        from timeline import replay
        timeline = replay(json.loads(args.timeline.read_text(encoding='utf8')), args.library, args.upstream)
    samples = None
    if args.samples:
        if not args.upstream:
            parser.error("--samples also requires --upstream")
        from samples import replay as replay_samples
        samples = replay_samples(json.loads(args.samples.read_text(encoding='utf8')), args.library, args.upstream)
    mixed = None
    if args.mixed:
        if not args.upstream:
            parser.error("--mixed also requires --upstream")
        from mixed import replay as replay_mixed
        mixed = replay_mixed(json.loads(args.mixed.read_text(encoding='utf8')), args.library, args.upstream, args.web)
    http_video = args.browser == "webkit" and sys.platform == "win32"
    gpu = args.gpu or args.gpu_main
    with tempfile.TemporaryDirectory() as folder:
        root = Path(folder)
        worker_url = None
        Handler.isolated = bool(args.parallel)
        if args.parallel:
            (root / 'parallel').mkdir()
            worker_url = './parallel/render-worker.mjs'
        for name in ["ass-vmod.wasm", "ass-vmod.mjs", "gpu.mjs", "player.mjs", "libass-vmod.mjs",
                     "worker.mjs", "render-worker.mjs", "bitmap.mjs", "canvas-gpu.mjs", "webgpu.mjs", "grid.mjs", "light.mjs", "frame.mjs", "particles.mjs"]:
            copy(args.web/name, root)
            if args.parallel and name != 'worker.mjs':
                copy(args.parallel/name, root / 'parallel')
        copytree(args.web/"demo", root/"demo")
        copy(HERE/"browser.mjs", root)
        copy(HERE/"opaque-batch.mjs", root)
        if args.webgpu:
            from gpu_particles import shutter
            copy(HERE/"web-particles.mjs", root)
            copy(HERE/"web-frames.mjs", root)
            (root/"moving.ass").write_bytes(shutter(5500))
        copy(HERE/"benchmark.mjs", root)
        for name in ["smoke.ass", "sand.ass", "splash.ass"]:
            copy(HERE.parents[2]/"docs/samples"/name, root)
        if args.upstream:
            copy(HERE/"parity.mjs", root)
        bundle = fixtures(root, args.all_tags)
        native(args.library, root, bundle)
        (root/"local.ass").write_text(bundle["cases"][0]["script"], encoding="utf-8")
        server = Server(("127.0.0.1", 0), partial(Handler, directory=folder))
        Thread(target=server.serve_forever, daemon=True).start()
        try:
            with sync_playwright() as pw:
                if args.browser == "firefox":
                    browser = pw.firefox.launch(headless=True)
                elif args.browser == "webkit":
                    browser = pw.webkit.launch(headless=True)
                else:
                    flags = ["--enable-gpu"] if gpu or args.webgpu else []
                    if gpu and sys.platform == "win32":
                        flags.append("--use-angle=d3d11")
                    browser = pw.chromium.launch(headless=True, args=flags)
                print(args.browser, browser.version, flush=True)
                page = browser.new_page(base_url="http://127.0.0.1:%d/" % server.server_port)
                errors = []
                page.on("pageerror", lambda e: errors.append(str(e)))
                page.on("requestfailed", lambda r: print("Request failed", r.url[:120], r.failure))
                page.goto("/")
                result = page.evaluate("async options=>(await import('./browser.mjs')).verify(options)",
                                       {"gpu": gpu, "workerGPU": args.gpu, "webgpu": args.webgpu,
                                        "workerURL": worker_url})
                print(result, flush=True)
                if args.upstream:
                    check_original(page, args.upstream, gpu, args.gpu, args.webgpu, timeline, samples, mixed, worker_url)
                if args.benchmark:
                    results = page.evaluate("async webgpu=>(await import('./benchmark.mjs')).benchmark({webgpu})",
                                            args.webgpu)
                    args.benchmark.write_text(json.dumps(results, indent=2) + "\n", encoding="utf-8")
                    print("Worker timing results saved to", args.benchmark, flush=True)
                test_demo(page, root, http_video, args.webgpu, parallel=bool(args.parallel))
                if args.offline:
                    page.close()
                    page = browser.new_page()
                    page.on("pageerror", lambda e: errors.append(str(e)))
                    test_demo(page, root, http_video, args.webgpu, args.offline)
                    print("Offline preview passed with no HTTP requests", flush=True)
                assert not errors, errors
                print("Browser, worker, video, seek and demo passed", flush=True)
                browser.close()
        finally:
            server.shutdown()
            server.server_close()


if __name__ == "__main__":
    main()
