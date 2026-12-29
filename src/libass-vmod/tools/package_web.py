"""Package an installed Web SDK, offline demo, licences and matching Git sources.

Run from a clean build of the current commit. Output is a directory and its
sibling .zip. The SIMDe argument is the checkout used when building Wasm.
"""
import argparse
import re
from pathlib import Path
import shutil
import subprocess
from zipfile import ZIP_DEFLATED, ZipFile

from offline import build
from package_common import ROOT, git, licences, publish, revision, sources


def check_build(path, simde, *, parallel):
    cache = (path / 'CMakeCache.txt').read_text(encoding='utf-8')
    options = dict(re.findall(r'^(\w+):\w+=(.*)$', cache, flags=re.M))
    source = (ROOT / 'src/libass-vmod').resolve()
    home = options.get('CMAKE_HOME_DIRECTORY')
    if not home or Path(home).resolve() != source:
        raise ValueError(f'{path}: use a Web build from this checkout')
    mode = options.get('VMOD_WEB_THREADS')
    if mode is None:
        raise ValueError(f'{path}: expected a CMake Wasm build')
    threaded = mode.upper() not in ('', '0', 'OFF', 'NO', 'FALSE', 'N', 'IGNORE', 'NOTFOUND')
    if threaded != parallel:
        raise ValueError(f'{path}: expected VMOD_WEB_THREADS={"ON" if parallel else "OFF"}')

    # find_path can remain NOTFOUND in the cache when FetchContent supplied
    # the headers. Each build can have its own copy of the same checkout.
    include = options.get('SIMDE_INCLUDE_DIR')
    if not include or include.endswith('-NOTFOUND'):
        base = Path(options.get('FETCHCONTENT_BASE_DIR') or path.resolve() / '_deps')
        include = options.get('FETCHCONTENT_SOURCE_DIR_SIMDE') or base / 'simde-src'
    used = (source / include / 'simde').resolve()
    packaged = (simde / 'simde').resolve()
    if not (used / 'x86/avx2.h').is_file():
        raise ValueError(f'{path}: missing SIMDe headers in {used}')
    if used != packaged:
        for header in used.rglob('*.h'):
            target = packaged / header.relative_to(used)
            if not target.is_file() or (header.read_bytes().replace(b'\r\n', b'\n') !=
                                        target.read_bytes().replace(b'\r\n', b'\n')):
                raise ValueError(f'{path}: {header} differs from the --simde checkout')


def package(args, dest):
    simde, em = args.simde.resolve(), args.emscripten.resolve()
    check_build(args.build, simde, parallel=False)
    if args.parallel_build:
        check_build(args.parallel_build, simde, parallel=True)
    version, headers = revision(ROOT), revision(simde)
    em_version = (em / 'emscripten-version.txt').read_text().strip()
    bundler = subprocess.check_output([args.esbuild, '--version'], text=True).strip()
    (dest / 'BUILD.txt').write_text(
        f'libass-vmod Web SDK\nGit {version}\nSIMDe {headers}\nEmscripten {em_version}\nesbuild {bundler}\n'
        f'Parallel Worker {"included" if args.parallel_build else "not included"}\n',
        encoding='utf-8')
    subprocess.run(['cmake', '--install', args.build, '--prefix', dest], check=True)
    build(dest / 'web', dest / 'libass-vmod.html', args.esbuild)
    if args.parallel_build:
        subprocess.run(['cmake', '--install', args.parallel_build, '--prefix', dest], check=True)
        for name in ('ass-vmod.mjs', 'ass-vmod.wasm', 'render-worker.mjs'):
            if not (dest / 'web/parallel' / name).is_file():
                raise FileNotFoundError('Missing parallel Worker file ' + name)
    shutil.copy(ROOT / 'docs/libass-vmod.zh-CN.md', dest / 'README.zh-CN.md')
    shutil.copy(ROOT / 'docs/libass-vmod-diagnostics.zh-CN.md', dest)
    guide = (ROOT / 'docs/libass-vmod.md').read_text(encoding='utf-8')
    def in_archive(match):
        label, path = match.groups()
        if path == 'libass-vmod.zh-CN.md':
            return f'[{label}](README.zh-CN.md)'
        if path == 'libass-vmod-diagnostics.zh-CN.md':
            return match.group()
        if path == '../LICENSE':
            return f'[{label}](LICENSE)'
        if path.startswith('../src/libass-vmod/web/'):
            return f'[{label}]({path.removeprefix("../src/libass-vmod/")})'
        name = path[3:] if path.startswith('../') else 'docs/' + path
        return f'{label} (source.zip / {name})'
    guide = re.sub(r'\[([^\]]+)\]\(((?!https?://)[^)]*)\)', in_archive, guide)
    (dest / 'libass-vmod.md').write_text(guide, encoding='utf-8')
    notices = licences(dest)
    # Keep the math coefficients' notice in both the source and binary SDK.
    lens = (ROOT / 'src/subtitles/WasmLens.h').read_text(encoding='utf-8')
    notice, end, _ = lens.partition('*/')
    if not end or 'Advanced Micro Devices' not in notice:
        raise ValueError('Missing AOCL-LibM notice')
    (notices / 'AOCL-LibM.txt').write_text(notice + end + '\n', encoding='utf-8')
    shutil.copy(simde / 'COPYING', notices / 'SIMDe.txt')
    shutil.copy(em / 'LICENSE', notices / 'Emscripten.txt')
    shutil.copy(em / 'AUTHORS', notices / 'Emscripten-authors.txt')
    libs = em / 'system/lib'
    shutil.copy(libs / 'libc/musl/COPYRIGHT', notices / 'musl.txt')
    for lib in ['compiler-rt', 'libcxx', 'libcxxabi', 'libunwind', 'llvm-libc']:
        shutil.copy(libs / lib / 'LICENSE.TXT', notices / (lib + '.txt'))

    source = sources(dest, version)
    with ZipFile(source, 'a', ZIP_DEFLATED) as archive:
        for name in git(simde, 'ls-files', '--', 'simde', 'COPYING').splitlines():
            archive.write(simde / name, 'third_party/simde/' + name)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('build', type=Path, help='CMake Wasm build tree')
    parser.add_argument('output', type=Path, help='SDK directory')
    parser.add_argument('--parallel-build', type=Path, help='optional CMake build with VMOD_WEB_THREADS=ON')
    parser.add_argument('--simde', type=Path, required=True)
    parser.add_argument('--emscripten', type=Path, required=True, help='directory containing emcc')
    parser.add_argument('--esbuild', default=shutil.which('esbuild'))
    args = parser.parse_args()
    if not args.esbuild:
        parser.error('Install esbuild or pass --esbuild PATH')
    publish(args, package)


if __name__ == '__main__':
    main()
