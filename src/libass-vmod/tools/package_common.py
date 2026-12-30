"""Shared source, licensing and archive steps for libass-vmod SDKs."""
import hashlib
from pathlib import Path
import re
import shutil
import subprocess
import tempfile
from zipfile import ZIP_DEFLATED, ZipFile


ROOT = Path(__file__).resolve().parents[3]
LICENCES = {
    'libass': 'libass/libass/COPYING',
    'FreeType': 'libass/freetype/LICENSE.TXT',
    'FreeType-FTL': 'libass/freetype/docs/FTL.TXT',
    'FreeType-GPLv2': 'libass/freetype/docs/GPLv2.TXT',
    'FriBidi': 'libass/fribidi/COPYING',
    'HarfBuzz': 'libass/harfbuzz/COPYING',
    'WebAssembly-Micro-Runtime': 'wamr/LICENSE',
    'Unicode': 'subtitles/LICENSE-UNICODE',
    'libpng': 'libpng/LICENSE',
    'zlib': 'zlib/LICENSE',
    'Zstandard': 'zstd/LICENSE',
    'XZ-Embedded': 'xz/COPYING',
}


def git(folder, *args):
    return subprocess.check_output(['git', '-C', folder, *args]).decode('utf-8').strip()


def files(root):
    return sorted(path for path in root.rglob('*') if path.is_file())


def revision(folder):
    if git(folder, 'status', '--porcelain'):
        raise SystemExit(f'Commit the sources to package matching binaries and sources in {folder}')
    return git(folder, 'rev-parse', 'HEAD')


def page(source, dest, known):
    """Copy a page of docs/ into a package. `known` maps pages to their names in there; other links become the place in source.zip."""
    def link(match):
        label, target = match.groups()
        path, mark, anchor = target.partition('#')
        if not path or re.match(r'https?://', path):
            return match.group()
        if path in known:
            return f'[{label}]({known[path]}{mark}{anchor})'
        if path == '../LICENSE':
            return f'[{label}](LICENSE)'
        if path.startswith('../src/libass-vmod/web/') and 'libass-vmod-web.md' in known:
            return f'[{label}]({path.removeprefix("../src/libass-vmod/")})'
        return f'{label} (source.zip / {path[3:] if path.startswith("../") else "docs/" + path})'
    text = (ROOT / 'docs' / source).read_text(encoding='utf-8')
    dest.write_text(re.sub(r'\[([^\]]+)\]\(([^)\s]+)\)', link, text), encoding='utf-8')


def licences(dest):
    shutil.copy(ROOT / 'LICENSE', dest)
    notices = dest / 'licenses'
    notices.mkdir()
    for name, path in LICENCES.items():
        shutil.copy(ROOT / 'src' / path, notices / (name + '.txt'))
    return notices


def sources(dest, version):
    # No host executables, local fonts, build products or test browser profiles.
    source = dest / 'source.zip'
    subprocess.run(['git', '-C', ROOT, 'archive', '--format=zip', '-o', source, version,
                    'src', 'include', 'tests', 'tools', 'docs', 'LICENSE', 'README.md', 'CHANGELOG.md',
                    'VSFilterMod.sln', 'vapoursynth/sdk/include', 'vapoursynth/COPYING.LESSER'], check=True)
    return source


def checksums(dest):
    digests = ''.join(hashlib.sha256(path.read_bytes()).hexdigest() + '  ' +
                      path.relative_to(dest).as_posix() + '\n' for path in files(dest))
    (dest / 'SHA256SUMS').write_text(digests, encoding='utf-8', newline='\n')


def publish(args, package):
    output = args.output.resolve()
    output.parent.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(dir=output.parent) as work:
        dest = Path(work) / output.name
        dest.mkdir()
        package(args, dest)
        checksums(dest)
        bundle = output.with_name(output.name + '.zip')
        staged = Path(work) / bundle.name
        with ZipFile(staged, 'w', ZIP_DEFLATED) as archive:
            for path in files(dest):
                archive.write(path, path.relative_to(work))
        with ZipFile(staged) as archive:
            bad = archive.testzip()
            if bad:
                raise ValueError(f'Bad ZIP member: {bad}')
        shutil.copytree(dest, output, dirs_exist_ok=True)
        staged.replace(bundle)
        print(f'{bundle} ({bundle.stat().st_size:,} bytes)')
