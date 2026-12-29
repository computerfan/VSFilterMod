"""Time a full offline preview in Playwright Chromium Headless Shell.

Supply the same font and image files as in a manual preview. No access to
the system font catalog is requested. Record canvas submissions separately
from Worker round trips. Neither number measures hardware scanout.
"""
import argparse
import json
from pathlib import Path
import statistics
import sys

from playwright.sync_api import sync_playwright


PROBE = """(() => {
  const rows = window.framesDrawn = [];
  const send = Worker.prototype.postMessage;
  const put = CanvasRenderingContext2D.prototype.putImageData;
  Worker.prototype.postMessage = function (msg, ...args) {
    if (msg.action === 'render') {
      const row = { time: msg.args[0], start: performance.now() };
      rows.push(row);
      const done = ({data}) => {
        if (data.id !== msg.id) return;
        this.removeEventListener('message', done, true);
        row.workerMs = performance.now() - row.start;
        Object.assign(row, data.frame?.activity);
      };
      this.addEventListener('message', done, true);
    }
    return send.call(this, msg, ...args);
  };
  CanvasRenderingContext2D.prototype.putImageData = function (...args) {
    const result = put.apply(this, args);
    if (this.canvas.id === 'screen' && rows.length) rows.at(-1).shown = performance.now();
    return result;
  };
})()"""


def measure(page, html, files, mode):
    page.add_init_script(PROBE)
    page.goto(html.resolve().as_uri())
    page.wait_for_function("framesDrawn.at(-1)?.shown")
    button = page.locator(f'[name=gpu][value={mode}]')
    if not button.is_checked():
        before = page.evaluate("framesDrawn.length")
        button.check()
        page.wait_for_function("n => framesDrawn[n]?.shown", arg=before)
    page.evaluate("framesDrawn.length = 0")
    page.locator("#files").set_input_files(files)
    page.wait_for_function("framesDrawn.at(-1)?.shown || !document.getElementById('notice').hidden && "
                           "!document.getElementById('play').disabled")
    assert page.locator("#notice").is_hidden(), page.locator("#notice").inner_text()
    assert page.locator("#thread").text_content() == 'Worker'
    assert page.locator("#filename").text_content() == files[0].name
    assert page.locator('#seek').input_value() == '0'
    duration = int(page.locator('#seek').get_attribute('max'))
    page.evaluate("framesDrawn.length = 0")
    page.locator("#play").click()
    page.wait_for_function("!document.getElementById('play').classList.contains('playing')",
                           timeout=max(60000, duration * 12))
    rows = page.evaluate("framesDrawn")
    expected = []
    while not expected or expected[-1] < duration:
        expected.append(min(duration, round((len(expected) + 1) * 1000 / 30)))
    assert [r["time"] for r in rows] == expected, "Missing or duplicate frame"
    assert len(rows) > 1 and all("shown" in r and "workerMs" in r for r in rows)
    summary = dict(mode=mode, backend=page.locator("#engine").text_content(),
                   size=page.locator("#size").text_content(), frames=len(rows),
                   fps=round((len(rows)-1)*1000/(rows[-1]["shown"]-rows[0]["shown"]), 2),
                   workerMedianMs=round(statistics.median(r["workerMs"] for r in rows), 2),
                   fallbacks=int(page.locator("#fallbacks").text_content()))
    for key in ("gpuPasses", "compiledSteps", "interpretedSteps"):
        summary[key] = sum(r[key] for r in rows)
    print(json.dumps(summary, ensure_ascii=False), flush=True)
    return dict(summary=summary, frames=rows)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("html", type=Path)
    parser.add_argument("subtitle", type=Path)
    parser.add_argument("assets", type=Path, nargs="*")
    parser.add_argument("--modes", choices=["auto", "webgpu", "on", "off"], nargs="+", default=["auto"])
    parser.add_argument("--report", type=Path)
    args = parser.parse_args()
    flags = ["--enable-gpu"] + (["--use-angle=d3d11"] if sys.platform == "win32" else [])
    runs = []
    with sync_playwright() as pw:
        browser = pw.chromium.launch(headless=True, args=flags)
        for mode in args.modes:
            page = browser.new_page(offline=True)
            try:
                runs.append(measure(page, args.html, [args.subtitle, *args.assets], mode))
            finally:
                page.close()
        version = browser.version
        browser.close()
    if args.report:
        args.report.write_text(json.dumps(dict(browser=version, subtitle=args.subtitle.name, runs=runs),
                                          indent=2, ensure_ascii=False) + "\n", encoding="utf-8")


if __name__ == "__main__":
    main()
