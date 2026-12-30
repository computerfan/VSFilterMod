"""Create a Windows x64 player SDK from a clean MSVC Release build."""
import argparse
from pathlib import Path
import re
import shutil
import struct
import subprocess

from package_common import ROOT, licences, page, publish, revision, sources


def package(args, dest):
    version = revision(ROOT)
    cache = (args.build / 'CMakeCache.txt').read_text(encoding='utf-8')
    options = dict(re.findall(r'^(\w+):\w+=(.*)$', cache, flags=re.M))
    if Path(options['CMAKE_HOME_DIRECTORY']).resolve() != ROOT / 'src/libass-vmod':
        raise ValueError('Use the CMake build tree from this checkout')
    if options.get('VMOD_CSRI') != 'ON':
        raise ValueError('Enable VMOD_CSRI for the player SDK')
    compiler = Path(options['CMAKE_C_COMPILER'])
    if compiler.name.lower() != 'cl.exe' or options.get('CMAKE_BUILD_TYPE') not in ('Release', '', None):
        raise ValueError('Use MSVC in Release mode')
    subprocess.run(['cmake', '--install', args.build, '--config', 'Release', '--prefix', dest], check=True)
    for name in ['lib/ass-vmod.lib', 'include/libass-vmod.h', 'include/csri.h', 'include/csri/stream.h']:
        if not (dest / name).is_file():
            raise FileNotFoundError(name)
    data = (dest / 'bin/libass-vmod.dll').read_bytes()
    offset, = struct.unpack_from('<I', data, 60)
    if data[:2] != b'MZ' or data[offset:offset+6] != b'PE\0\0\x64\x86':
        raise ValueError('Expected an x64 Windows DLL')

    meta = ['libass-vmod Windows x64 SDK', 'Git ' + version, 'Version ' + options['CMAKE_PROJECT_VERSION'],
            'Configuration Release', 'Compiler MSVC', 'CSRI on']
    notices = licences(dest)
    if options.get('VMOD_FAST_JIT') == 'ON':
        meta.append('WAMR Fast JIT with interpreter fallback')
        shutil.copy(ROOT / 'src/wamr/asmjit/LICENSE.md', notices / 'AsmJit.md')
    else:
        meta.append('WAMR fast interpreter')
    # The Vulkan code is compiled only when both headers and the shader compiler are present.
    have_vulkan = options.get('VMOD_VULKAN') == 'ON' and all(
        options.get(k) and not options[k].endswith('-NOTFOUND') for k in ('VMOD_VULKAN_HEADERS', 'VMOD_GLSLANG'))
    if have_vulkan:
        header = Path(options['VMOD_VULKAN_HEADERS']) / 'vulkan/vulkan_core.h'
        text = header.read_text(encoding='utf-8')
        header_version = re.search(r'#define VK_HEADER_VERSION\s+(\d+)', text)
        meta.append('Vulkan headers ' + header_version[1])
        meta.append(subprocess.check_output([options['VMOD_GLSLANG'], '--version'], text=True).splitlines()[0])
        copyright_notice = text[text.index('/*'):text.index('*/')+2]
        apache = (ROOT / 'src/wamr/LICENSE').read_text(encoding='utf-8').split('--- LLVM Exceptions', 1)[0]
        (notices / 'Vulkan-Headers.txt').write_text(
            copyright_notice + '\n\n' + apache.rstrip() + '\n', encoding='utf-8')
    else:
        meta.append('Vulkan off')
    (dest / 'BUILD.txt').write_text('\n'.join(meta) + '\n', encoding='utf-8')
    examples = dest / 'examples'
    examples.mkdir()
    for name in ['smoke.c', 'stream.c']:
        shutil.copy(ROOT / 'src/libass-vmod/tests' / name, examples)
    pages = {'libass-vmod-library.md': 'README.md', 'libass-vmod-library.zh-CN.md': 'README.zh-CN.md',
             'libass-vmod-diagnostics.zh-CN.md': 'libass-vmod-diagnostics.zh-CN.md'}
    for source, name in pages.items():
        page(source, dest / name, pages)
    sources(dest, version)


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('build', type=Path, help='CMake Windows x64 build tree')
    parser.add_argument('output', type=Path, help='SDK directory')
    publish(parser.parse_args(), package)
