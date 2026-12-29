"""Bundle a built web/ directory into a local, self-contained HTML file.

Requires the esbuild CLI at build time. No runtime server or npm dependencies.
"""
import argparse
from base64 import b64encode
import json
from pathlib import Path
import shutil
import subprocess


def encode(data):
    return b64encode(data).decode("ascii")


def substitute(text, marker, value):
    if text.count(marker) != 1:
        raise ValueError(f"Expected one {marker!r} in preview template")
    return text.replace(marker, value)


def build(web, output, esbuild):
    def bundle(module, *options):
        return subprocess.check_output([
            esbuild, str(web / module), "--bundle", *options, "--platform=browser",
            "--target=es2022", "--minify", "--external:node:*",
        ])

    demo = web / "demo"
    html = (demo / "index.html").read_text("utf-8")
    css = (demo / "style.css").read_text("utf-8")
    svg = encode((demo / "sky.svg").read_bytes())
    html = substitute(html, '<link rel="stylesheet" href="style.css">', f'<style>{css}</style>')
    html = substitute(html, 'src="sky.svg"', f'src="data:image/svg+xml;base64,{svg}"')
    example = json.dumps((demo / "sample.ass").read_text("utf-8")).replace("<", "\\u003c")
    main = encode(bundle("demo/demo.mjs", "--format=esm"))
    # Blink rejects module workers created from a file: document's opaque
    # origin. A standalone classic worker has no external imports. The
    # wasmBinary is passed as bytes, independent of the worker origin.
    worker = encode(bundle("render-worker.mjs", "--format=iife", "--define:import.meta.url=undefined"))
    wasm = encode((web / "ass-vmod.wasm").read_bytes())
    # file: module imports and fetches are restricted by browsers. Give the
    # embedded modules same-origin Blob URLs for the lifetime of this page.
    boot = """<script type="module">
function decode(base64) {
  const bytes = atob(base64), out = new Uint8Array(bytes.length);
  for (let i = 0; i < bytes.length; i++) out[i] = bytes.charCodeAt(i);
  return out;
}
function url(base64) {
  return URL.createObjectURL(new Blob([decode(base64)], { type: 'text/javascript' }));
}
try {
  const { start } = await import(url('%s'));
  await start({ example: %s, workerURL: url('%s'), workerType: 'classic', wasmBinary: decode('%s') });
} catch (error) {
  const notice = document.getElementById('notice');
  notice.hidden = false;
  notice.textContent = error.message || String(error);
}
</script>""" % (main, example, worker, wasm)
    html = substitute(html, '<script src="start.mjs" type="module"></script>', boot)
    output.parent.mkdir(parents=True, exist_ok=True)
    output.write_text(html, encoding="utf-8", newline="\n")
    print(f"{output} ({output.stat().st_size:,} bytes)")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("web", type=Path, help="installed web directory or Wasm build tree")
    parser.add_argument("output", type=Path)
    parser.add_argument("--esbuild", default=shutil.which("esbuild"))
    args = parser.parse_args()
    if not args.esbuild:
        parser.error("Install the esbuild CLI or pass --esbuild PATH")
    build(args.web.resolve(), args.output, args.esbuild)
