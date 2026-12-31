"""Refresh or verify the compute resources. Normal VS solution builds use the checked-in files."""
import argparse
import hashlib
import json
import os
from pathlib import Path
import subprocess
import tempfile

HERE = Path(__file__).resolve().parent
PARTICLES = HERE.parent / 'particles'
NOISE = HERE.parent / 'noise/noise.comp'
GLASS = HERE.parent / 'glass/glass.comp'
CANVAS = HERE.parent / 'canvas'
FORMULA = HERE.parent / 'formulas/formula.comp'
DOTS = HERE.parent / 'formulas/dots.comp'
OUT = HERE / 'spirv'
VARIANTS = [('expose', 0, 0), ('composite', 0, 0), ('exposeLarge', 1, 0),
            ('exposeRotated', 1, 1), ('exposeSmallRotated', 0, 1), ('exposeExtended', 2, 1)]
PASSES = ['glassBlur', 'glassSlope', 'glassDraw', 'glassLay']
LIGHTS = {'glow.comp': ['glowLight', 'glowHalf', 'glowBlur', 'glowSum'], 'rays.comp': ['raysLight', 'raysAlong', 'raysBack', 'raysKeep'],
          'lens.comp': ['lensScale', 'lensRun', 'lensEven', 'lensFall']}
PANES = ['paneBlur', 'paneSlope', 'paneDraw', 'panePut']
CANVASES = ['canvas'] + sum(LIGHTS.values(), []) + PANES
FORMULAS = ['formula', 'dots']


def sources():
    shared = HERE.parents[1] / 'src/libass-vmod/gpu/exposure.glsl'
    return [NOISE, GLASS, FORMULA, DOTS, shared, *sorted(p for p in CANVAS.iterdir() if p.suffix in ('.glsl', '.comp')), *sorted(p for p in PARTICLES.iterdir() if p.suffix in ('.glsl', '.comp', '.inc'))]


def digest(folder):
    def sha(data):
        return hashlib.sha256(data).hexdigest()
    return {'glsl': {p.name: sha(p.read_bytes().replace(b'\r\n', b'\n')) for p in sources()},
            'spirv': {name: sha((folder / (name + '.spv')).read_bytes())
                      for name in ['noise'] + FORMULAS + CANVASES + PASSES + [v[0] for v in VARIANTS]}}


def runner(folder, sdk):
    tools = sdk / 'Bin' if (sdk / 'Bin').is_dir() else sdk
    def run(name, *args):
        subprocess.run([tools / (name + '.exe'), *args], check=True, cwd=folder)
    return run


def bake_glass(folder, sdk):
    run = runner(folder, sdk)
    for n, name in enumerate(PASSES):
        run('glslc', '--target-env=vulkan1.1', GLASS, f'-DPASS={n}', '-O', '-o', name + '.spv')
        run('spirv-val', '--target-env', 'vulkan1.1', name + '.spv')


def bake_canvas(folder, sdk):
    run = runner(folder, sdk)
    run('glslc', '--target-env=vulkan1.1', CANVAS / 'canvas.comp', '-O', '-o', 'canvas.spv')
    for source, names in LIGHTS.items():
        for n, name in enumerate(names):
            run('glslc', '--target-env=vulkan1.1', CANVAS / source, f'-DPASS={n}', '-O', '-o', name + '.spv')
    for n, name in enumerate(PANES):
        run('glslc', '--target-env=vulkan1.1', GLASS, f'-DPASS={n}', '-DCANVAS', '-O', '-o', name + '.spv')
    for name in CANVASES:
        run('spirv-val', '--target-env', 'vulkan1.1', name + '.spv')


def bake_formula(folder, sdk):
    # With its names and nothing taken out: src/subtitles/gpu/FormulaCode.h looks for its functions by name
    run = runner(folder, sdk)
    run('glslc', '--target-env=vulkan1.1', '-O0', '-fshader-stage=compute', FORMULA, '-o', 'formula.spv')
    run('glslc', '--target-env=vulkan1.1', DOTS, '-O', '-o', 'dots.spv')
    for name in FORMULAS:
        run('spirv-val', '--target-env', 'vulkan1.1', name + '.spv')


def bake(folder, sdk):
    run = runner(folder, sdk)
    for name, large, rotated in VARIANTS:
        shader = PARTICLES / ('composite.comp' if name == 'composite' else 'expose.comp')
        run('glslc', '--target-env=vulkan1.1', shader, f'-DLARGE={large}', f'-DROTATED={rotated}',
            '-O', '-o', name + '.spv')
        run('spirv-val', '--target-env', 'vulkan1.1', name + '.spv')
    run('glslc', NOISE, '-O', '-o', 'noise.spv')
    run('spirv-val', 'noise.spv')
    run('glslangValidator', '-G', NOISE, '-o', 'verify.gl.spv')
    bake_glass(folder, sdk)
    bake_canvas(folder, sdk)
    bake_formula(folder, sdk)


def headers(sdk):
    # Keep the Khronos definitions and ABI intact. Skip Vulkan 1.2+, unrelated
    # extensions and their video codec headers. No loader library is vendored.
    src = sdk / 'Include/vulkan'
    dest = HERE / 'headers'
    core = (src / 'vulkan_core.h').read_text(encoding='utf-8')
    base = core[:core.index('// VK_VERSION_1_2 is')]
    begin = core.index('// VK_EXT_external_memory_host is')
    end = core.index('\n// VK_', begin)
    core = (base + '// Trimmed to 1.0, 1.1 and VK_EXT_external_memory_host by tools/compute/bake.py.\n' +
            core[begin:end] + '\n#ifdef __cplusplus\n}\n#endif\n#endif\n')
    (dest / 'vulkan_core.h').write_bytes(core.encode())
    (dest / 'vk_platform.h').write_bytes((src / 'vk_platform.h').read_text(encoding='utf-8').encode())


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument('--check', action='store_true', help='check source and binary hashes without the SDK')
    ap.add_argument('--verify', action='store_true', help='recompile in a temporary directory and compare')
    ap.add_argument('--headers', action='store_true', help='also refresh the bundled Vulkan declarations')
    ap.add_argument('--glass', action='store_true', help='only the shaders of glass: glslc and spirv-val are enough')
    ap.add_argument('--canvas', action='store_true', help='only the shaders of the canvas, likewise')
    ap.add_argument('--formula', action='store_true', help='only the shaders for the formulas of a script, likewise')
    args = ap.parse_args()
    manifest = OUT / 'sha256.json'
    if args.check or args.verify:
        if digest(OUT) != json.loads(manifest.read_text(encoding='ascii')):
            raise SystemExit('Compute inputs or binaries changed. Regenerate with tools/compute/bake.py.')
        if not args.verify:
            return
    if 'VULKAN_SDK' not in os.environ:
        ap.error('set VULKAN_SDK to rebuild the compute resources')
    sdk = Path(os.environ['VULKAN_SDK'])
    with tempfile.TemporaryDirectory(prefix='vsfm-shaders-') as tmp:
        folder = Path(tmp)
        if args.glass or args.canvas or args.formula:
            rest = ['noise'] + [v[0] for v in VARIANTS] + (PASSES if not args.glass else []) + (CANVASES if not args.canvas else []) + (FORMULAS if not args.formula else [])
            for name in rest:
                (folder / (name + '.spv')).write_bytes((OUT / (name + '.spv')).read_bytes())
            if args.glass:
                bake_glass(folder, sdk)
            if args.canvas:
                bake_canvas(folder, sdk)
            if args.formula:
                bake_formula(folder, sdk)
        else:
            bake(folder, sdk)
        result = digest(folder)
        if args.verify:
            if result != digest(OUT):
                raise SystemExit('Shader binaries differ. Check glslc and optimizer versions.')
            return
        for name in result['spirv']:
            dst = OUT / (name + '.spv')
            dst.write_bytes((folder / dst.name).read_bytes())
        manifest.write_bytes((json.dumps(result, indent=2) + '\n').encode())
        if args.headers:
            headers(sdk)


if __name__ == '__main__':
    main()
