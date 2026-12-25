@echo off
rem Builds the 32-bit and the 64-bit filter as docs\building.md says, and packs the two DLLs with the licences of the
rem filter and of the libraries in it as VSFilterMod_bin.7z: the files of the artifact that the builds on GitHub keep.
rem
rem   publish.bat                    with the newest Visual Studio on this computer
rem   set VSDIR=<its folder>         before it, for another one
rem
rem Needs what docs\building.md lists: the v142 build tools (14.29) with ATL and MFC, and a Windows SDK.

setlocal
cd /d "%~dp0"

set "VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
if not defined VSDIR if exist "%VSWHERE%" for /f "usebackq delims=" %%i in (`"%VSWHERE%" -latest -products * -property installationPath`) do set "VSDIR=%%i"
set "VCVARS=%VSDIR%\VC\Auxiliary\Build"
if not exist "%VCVARS%\vcvars64.bat" goto novs

rem each in a command prompt of its own: one prompt takes the settings of one platform only
cmd /c ""%VCVARS%\vcvars32.bat" -vcvars_ver=14.29 >nul && msbuild VSFilterMod.sln /m /nologo /v:minimal /t:Rebuild "/p:Configuration=Release (MOD)" /p:Platform=Win32"
if errorlevel 1 goto failed
cmd /c ""%VCVARS%\vcvars64.bat" -vcvars_ver=14.29 >nul && msbuild VSFilterMod.sln /m /nologo /v:minimal /t:Rebuild "/p:Configuration=Release (MOD)" /p:Platform=x64"
if errorlevel 1 goto failed

if exist tmp rd /s /q tmp
mkdir tmp\x86
mkdir tmp\x64
copy /y "bin\Win32\VSFilter\Release (MOD)\VSFilterMod.dll" tmp\x86\VSFilterMod.dll >nul
if errorlevel 1 goto failed
copy /y "bin\x64\VSFilter\Release (MOD)\VSFilterMod.dll" tmp\x64\VSFilterMod.dll >nul
if errorlevel 1 goto failed
call tools\collect_licenses.cmd tmp
if errorlevel 1 goto failed

if exist VSFilterMod_bin.7z del VSFilterMod_bin.7z
pushd tmp
..\7zr.exe a -r -mx=9 -myx=9 ..\VSFilterMod_bin.7z . >nul
popd
if errorlevel 1 goto failed
rd /s /q tmp
echo VSFilterMod_bin.7z is ready
exit /b 0

:novs
echo No Visual Studio found. Set VSDIR to its folder, as in
echo   set "VSDIR=C:\Program Files\Microsoft Visual Studio\2022\Community"
exit /b 1

:failed
echo publish.bat stopped: see the lines above
exit /b 1
