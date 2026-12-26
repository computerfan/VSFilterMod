"""Build the optional x64 process in an x64 VS developer shell with the Vulkan SDK.
No change to the solution, global PATH, or graphics runtime installation."""
import argparse
import os
from pathlib import Path
import re
import struct
import subprocess
import tempfile


def main():
    root = Path(__file__).resolve().parents[2]
    here = root / 'tools' / 'noise'
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument('--out', type=Path, default=root / 'bin' / 'x64' / 'VSFilter' / 'Release (MOD)')
    args = p.parse_args()
    if 'VULKAN_SDK' not in os.environ or os.getenv('VSCMD_ARG_TGT_ARCH') != 'x64':
        p.error('use the x64 VS developer shell with VULKAN_SDK set')
    sdk = Path(os.environ['VULKAN_SDK'])
    binary = sdk / 'Bin'
    out = args.out.resolve()
    out.mkdir(parents=True, exist_ok=True)
    shared = (root / 'src' / 'subtitles' / 'NoiseShared.h').read_text(encoding='utf-8')
    perm = [int(n) for n in re.findall(r'\d+', shared.split('s_perm[512] = {')[1].split('};')[0])]
    if len(perm) != 512 or min(perm) < 0 or max(perm) > 255:
        raise ValueError('unexpected noise lattice')
    shader = here / 'noise.comp'
    with tempfile.TemporaryDirectory(prefix='vsfm-noise-') as folder:
        folder = Path(folder)
        run = lambda *cmd: subprocess.run(cmd, check=True, cwd=folder)
        run(binary / 'glslc.exe', shader, '-O', '-o', 'noise.spv')
        run(binary / 'spirv-val.exe', 'noise.spv')
        run(binary / 'glslangValidator.exe', '-G', shader, '-o', 'verify.gl.spv')
        words = [f'0x{x:08x}' for x, in struct.iter_unpack('<I', (folder / 'noise.spv').read_bytes())]
        data = ',\n'.join(','.join(words[i:i+10]) for i in range(0, len(words), 10))
        code = shader.read_text(encoding='ascii')
        (folder / 'noise_code.h').write_text(
            'const unsigned lattice[] = {' + ','.join(map(str, perm)) + '};\n'
            'const unsigned spirv[] = {\n' + data + '};\n'
            'const char glsl[] = R"vsfm(' + code + ')vsfm";\n', encoding='ascii')
        run('cl.exe', '/nologo', '/std:c++17', '/EHsc', '/O2', '/W4', '/MT', '/I' + str(folder),
            '/I' + str(sdk / 'Include'), here / 'worker.cpp', '/link', '/LIBPATH:' + str(sdk / 'Lib'),
            'user32.lib', 'gdi32.lib', 'opengl32.lib', 'vulkan-1.lib', 'delayimp.lib',
            '/DELAYLOAD:vulkan-1.dll', '/OUT:' + str(out / 'VSFilterMod.Noise.exe'))


if __name__ == '__main__':
    main()
