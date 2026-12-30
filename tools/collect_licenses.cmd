@echo off
rem Copies this filter's licence, and those of the libraries built into the DLL, to the folder given,
rem for whoever passes the DLLs on:   tools\collect_licenses.cmd dist
rem The idea of shipping them with every build is Masaiki's (Masaiki/xy-VSFilter@ad06679, @e0bf9ab).

setlocal
if "%~1"=="" (
    echo usage: tools\collect_licenses.cmd ^<folder^>
    exit /b 1
)
set "ROOT=%~dp0.."
set "TO=%~1"
if not exist "%TO%\licenses" mkdir "%TO%\licenses"
if not exist "%TO%\licenses" exit /b 1

copy /y "%ROOT%\LICENSE" "%TO%\LICENSE" >nul || exit /b 1

call :one src\libass\libass\COPYING           libass.txt                  || exit /b 1
call :one src\libass\freetype\LICENSE.TXT     FreeType.txt                || exit /b 1
call :one src\libass\freetype\docs\FTL.TXT    FreeType-FTL.txt            || exit /b 1
call :one src\libass\freetype\docs\GPLv2.TXT  FreeType-GPLv2.txt          || exit /b 1
call :one src\libass\fribidi\COPYING          FriBidi.txt                 || exit /b 1
call :one src\libass\harfbuzz\COPYING         HarfBuzz.txt                || exit /b 1
call :one vapoursynth\COPYING.LESSER          VapourSynth.txt             || exit /b 1
call :one tools\compute\headers\LICENSE       Vulkan-Headers.txt          || exit /b 1
call :one src\wamr\LICENSE                    WebAssembly-Micro-Runtime.txt || exit /b 1
call :one src\wamr\asmjit\LICENSE.md          AsmJit.txt                  || exit /b 1
call :one src\subtitles\LICENSE-UNICODE       Unicode.txt                 || exit /b 1
call :one src\libpng\LICENSE                  libpng.txt                  || exit /b 1
call :one src\zlib\LICENSE                    zlib.txt                    || exit /b 1
call :one src\zstd\LICENSE                    Zstandard.txt               || exit /b 1
call :one src\xz\COPYING                      XZ-Embedded.txt             || exit /b 1
call :one src\BaseClasses\LICENSE             DirectShow-BaseClasses.txt  || exit /b 1
call :one src\vsfilter\LICENSE-CSRI           CSRI.txt                    || exit /b 1
call :one src\vsfilter\LICENSE-MADVR          madVR-interfaces.txt        || exit /b 1
exit /b 0

:one
copy /y "%ROOT%\%~1" "%TO%\licenses\%~2" >nul
if errorlevel 1 (
    echo missing: %~1
    exit /b 1
)
exit /b 0
