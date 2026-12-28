"""Build the opt-in x64 Vulkan particle worker in an x64 VS developer shell."""
import argparse
import os
from pathlib import Path
import struct
import subprocess
import tempfile


def shaders(work, sdk):
    """Build and validate exactly the same SPIR-V for either output."""
    here = Path(__file__).resolve().parent

    def run(*cmd):
        subprocess.run(cmd, check=True, cwd=work)

    with (work / 'particle_code.h').open('w', encoding='ascii') as f:
        for stage, large, rotated in [('expose', 0, 0), ('composite', 0, 0), ('exposeLarge', 1, 0),
                                      ('exposeRotated', 1, 1), ('exposeSmallRotated', 0, 1),
                                      ('exposeExtended', 2, 1)]:
            shader = here / ('composite.comp' if stage == 'composite' else 'expose.comp')
            run(sdk / 'Bin/glslc.exe', '--target-env=vulkan1.1', shader, f'-DLARGE={large}',
                f'-DROTATED={rotated}', '-O', '-o', 'compute.spv')
            run(sdk / 'Bin/spirv-val.exe', '--target-env', 'vulkan1.1', 'compute.spv')
            words = [f'0x{x:08x}' for x, in struct.iter_unpack('<I', (work / 'compute.spv').read_bytes())]
            f.write('const uint32_t ' + stage + '[] = {\n')
            f.write(',\n'.join(','.join(words[i:i+10]) for i in range(0, len(words), 10)) + '};\n')


def main():
    here = Path(__file__).resolve().parent
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--out', type=Path, default=here.parents[1] / 'bin/x64/VSFilter/Release (MOD)')
    args = parser.parse_args()
    if 'VULKAN_SDK' not in os.environ or os.getenv('VSCMD_ARG_TGT_ARCH') != 'x64':
        parser.error('use the x64 VS developer shell with VULKAN_SDK set')
    sdk = Path(os.environ['VULKAN_SDK'])
    out = args.out.resolve()
    out.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(prefix='vsfm-particles-') as folder:
        work = Path(folder)
        def run(*cmd):
            subprocess.run(cmd, check=True, cwd=work)
        shaders(work, sdk)
        run('cl.exe', '/nologo', '/std:c++17', '/EHsc', '/O2', '/W4', '/MT', '/I' + str(work),
            '/I' + str(sdk / 'Include'), here / 'worker.cpp', '/link', '/LIBPATH:' + str(sdk / 'Lib'),
            'vulkan-1.lib', 'delayimp.lib', '/DELAYLOAD:vulkan-1.dll',
            '/OUT:' + str(out / 'VSFilterMod.Particles.exe'))


if __name__ == '__main__':
    main()
