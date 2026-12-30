# Building VSFilterMod

Everything the build needs is in the repository, libraries included.

## What you need

Visual Studio 2019 or 2022 with *Desktop development with C++* and these parts from *Individual components*:

- MSVC **v142** C++ x64/x86 build tools (14.29)
- C++ **ATL** for the v142 build tools
- C++ **MFC** for the v142 build tools
- a Windows 10 or 11 SDK

The releases are built with Visual Studio 2022, toolset 14.29 and SDK 10.0.26100.

## Build

In a plain command prompt, in the repository's folder. The path is the one of your Visual Studio.

64-bit:

```bat
call "C:\Program Files\Microsoft Visual Studio\2022\Community\VC\Auxiliary\Build\vcvars64.bat" -vcvars_ver=14.29
msbuild VSFilterMod.sln /m /t:Rebuild "/p:Configuration=Release (MOD)" /p:Platform=x64
```

32-bit, in a new command prompt:

```bat
call "C:\Program Files\Microsoft Visual Studio\2022\Community\VC\Auxiliary\Build\vcvars32.bat" -vcvars_ver=14.29
msbuild VSFilterMod.sln /m /t:Rebuild "/p:Configuration=Release (MOD)" /p:Platform=Win32
```

The default x64 build needs no Vulkan SDK. To build a CPU-only x64 DLL, rebuild the solution with `/p:VSFMEnableGPU=false`.

```bat
msbuild VSFilterMod.sln /m /t:Rebuild "/p:Configuration=Release (MOD)" /p:Platform=x64 /p:VSFMEnableGPU=false
```

This leaves out what draws [on the GPU](graphics-card.md), with its shaders. The 32-bit filter never has it.

With the Vulkan SDK installed, `/p:VmodVulkan=true` lets the GPU do the blurs of the renderer [libass-vmod](libass-vmod.md#the-gpu) in the 64-bit filter. The releases are built without it. That renderer's [library for other programs](libass-vmod-library.md#building) and its [player for web pages](libass-vmod-web.md#building) have builds of their own.

The results:

- `bin\x64\VSFilter\Release (MOD)\VSFilterMod.dll`
- `bin\Win32\VSFilter\Release (MOD)\VSFilterMod.dll`

A full build takes about half a minute on 12 cores. The DLL links its C++ libraries statically, so it runs without the Visual C++ runtime installed.

`publish.bat` does both builds in one go, with the newest Visual Studio it finds, and packs the two DLLs with the [licences of the libraries](#libraries) as `VSFilterMod_bin.7z`.

**After changing a header, always use `/t:Rebuild`.** With `/t:Build`, some files keep the old layout of a structure, and the filter crashes later in places that have nothing to do with your change. After changing only `.cpp` files, `/t:Build` is enough.

If a player uses the DLL in `bin`, close it before you build.

The filter's About page and the DLL's product version name the revision a build was made from: the tag, or the commit's short hash, with `-dirty` after it when files were changed since. `tools\gen_git_version.cmd` asks git for it before each build. Where the source is no clone, the revision is `unknown`, unless `VSFILTERMOD_REVISION` is set to the name to show.

## Builds on GitHub

The workflow `.github/workflows/c-cpp.yml` builds every push and pull request that changes more than the docs, and can be started by hand under *Actions*. A run keeps both DLLs, with the licences of the filter and of the libraries built into it, as the artifact `VSFilterMod_bin`, which you download from the run's page.

These builds use toolset **v143**, because GitHub's Visual Studio 2022 image lists ATL and MFC for that one only. To build with it yourself, leave out `-vcvars_ver=14.29` and add `/p:PlatformToolset=v143` to the `msbuild` line. The releases stay with 14.29.

## Tests

The folder `tests` holds tests that draw frames with a built filter and hold them against what they must be: a tag made by the script against the same formulas worked out in Python, a curve against the same script written without it. They need a 64-bit Python with numpy, and the font Arial.

```cmd
python tests\run.py
python tests\run.py "bin\x64\VSFilter\Release (MOD)\VSFilterMod.dll" curve
```

The first line tries the 64-bit filter where the solution builds it. The second names the filter, and runs only the files with `curve` in their name. A run that passes says little; `set TESTS_SHOW=1` shows every check. [tests/README.md](../tests/README.md) lists what each file tries, and how to add one.

On GitHub the same run follows every build, on the 64-bit DLL of the artifact, as the job `test`.

## Tools

`tools\vmoepack.py` packs the lines of a large script and unpacks them again: see [Packed lines](packed-lines.md). It needs Python alone; to pack with `zstd`, Python 3.14 or the module `zstandard`.

## Where things are

| Folder | What it holds |
|---|---|
| `tests` | [tests](../tests/README.md) that draw frames with a built filter, run with Python |
| `src/vsfilter` | the ways in: DirectShow, AviSynth, VapourSynth, VirtualDub, CSRI (Aegisub), and the filter beside madVR |
| `src/subtitles` | reading scripts and drawing them. `TagTable.h` lists the tags, `RTS.cpp` reads and draws them, `STS.cpp` the files |
| `src/subpic` | pictures and colour conversion |
| `src/basevideofilter` | the DirectShow filter's video side |
| `src/libass` | libass and the libraries it needs |
| `src/libass-vmod` | the renderer [libass-vmod](libass-vmod.md): what shapes its letters, its C and CSRI library, and the player for web pages |
| `src/wamr` | WebAssembly Micro Runtime, which runs the programs of [particles](made-tags.md#particles-tags-with-a-program) |
| `src/zlib`, `src/zstd`, `src/xz` | the three decoders that open [packed lines](packed-lines.md); zlib reads PNG pictures as well |
| `src/subtitles/gpu`, `tools/compute`, `tools/noise`, `tools/particles`, `tools/glass`, `tools/canvas`, `tools/formulas` | drawing [on the GPU](graphics-card.md): the calls to the driver, and the shaders |
| `vapoursynth/sdk` | the headers of VapourSynth's API 3 and API 4 |
| `docs` | these pages |

## Libraries

`tools\collect_licenses.cmd <folder>` copies the filter's licence, those of the libraries below and that of Microsoft's DirectShow base classes into a folder, to go with the DLLs you pass on.

| Library | Version | Licence | Folder |
|---|---|---|---|
| libass | 0.17.5 | ISC | `src/libass/libass` |
| FreeType | 2.15.0 | FreeType License or GPLv2 | `src/libass/freetype` |
| FriBidi | 1.0.18 | LGPL 2.1 or later | `src/libass/fribidi` |
| HarfBuzz | 15.2.0 | MIT | `src/libass/harfbuzz` |
| WebAssembly Micro Runtime | 2.4.6 | Apache 2.0 with LLVM exception | `src/wamr/core` |
| AsmJit | 1.10.0 | zlib | `src/wamr/asmjit` |
| libpng | 1.6.59 | libpng | `src/libpng` |
| zlib | 1.4 | zlib | `src/zlib` |
| Zstandard | 1.6.0 | BSD, or GPLv2 | `src/zstd` |
| XZ Embedded | 2026-11-20 (`52f2742`) | 0BSD | `src/xz` |
| Vulkan headers | 350 | Apache 2.0 | `tools/compute/headers` |
| VapourSynth headers | R82 | LGPL 2.1 or later | `vapoursynth` |
| CSRI headers | 2007-06-20 | BSD | `src/vsfilter/csri.h`, `src/vsfilter/csri` |
| madVR's interfaces | 1.0.10 | BSD | `src/vsfilter/MadVRSub.h` |

The list of the characters that stand in vertical text, `src/subtitles/VerticalTable.h`, is made from Unicode 15.1 (Unicode License v3, `src/subtitles/LICENSE-UNICODE`).

libass and its three libraries are the files the build needs from the official releases. In FreeType and HarfBuzz a few places are added for [libass-vmod](libass-vmod.md), which gives letters the outlines that Windows gives them. They are marked `VMOD`, and the renderer `libass` makes no use of them; the rest is unchanged. The settings for this build are in `src/libass/msvc`. libass finds fonts through DirectWrite and is built without its assembly.

zlib is the C files of its release, unchanged. `ZLIB.RC` and `ZLIB.DEF` are `zlib1.rc` and `zlib.def` of its `win32` folder.

Zstandard and XZ Embedded are their decoders alone, unchanged: of Zstandard the folders `lib/common` and `lib/decompress` of the release, built without the formats from before 1.0; of XZ Embedded the files for LZMA2 with CRC32 and CRC64, built to open a whole stream in one call. The switches are in `zstd.vcxproj` and `xz.vcxproj`.

WebAssembly Micro Runtime is cut down to what running a module needs: no threads, no files, no sockets, no WASI. The 64-bit filter uses its Fast JIT with AsmJit, the 32-bit one its fast interpreter. Its Fast JIT is made for Linux; the changes that make it work on Windows, and those that keep its machine code from being writable while it runs, are marked `VSFilterMod` or `_WIN32` in the code. `src/wamr/vsfm` holds the few functions the filter calls. What a module may contain is decided before that, in `src/subtitles/MadeCode.cpp`.

## Compute resources

The normal x64 build embeds the precompiled Vulkan shaders and one OpenGL source in `VSFilterMod.dll`. The Windows SDK supplies OpenGL declarations. `tools/compute/headers` contains the Khronos Vulkan 1.0 and 1.1 declarations and the host-memory extension, extracted from header version 350 under Apache 2.0. The filter resolves entry points at runtime. Win32 stays CPU-only.

Run `python tools/compute/bake.py --check` to check the GLSL and SPIR-V hashes without any GPU SDK. To change a shader, set `VULKAN_SDK` to the Vulkan SDK directory containing glslc, spirv-val and glslangValidator and run `python tools/compute/bake.py`. For the shaders of glass, of the canvas or of formulas alone, `--glass`, `--canvas` and `--formula` need only glslc and spirv-val, which the Android NDK has too: then `VULKAN_SDK` is its folder `shader-tools/windows-x86_64`. A change to `tools/glass/glass.comp` needs both. Commit the shader sources, binaries and updated hashes together. The `--verify` option recompiles into a temporary directory and compares the resulting bytes. Different compiler versions may produce different bytes. Use `--headers` only when updating the bundled Vulkan declarations, then review the header diff and licence.
