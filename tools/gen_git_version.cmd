@echo off
rem Run before the filter is built: writes include\GitVersion.h, the revision that the About page and
rem the DLL's version show. %1 = the project's directory, with the backslash at its end.
rem From Masaiki's fork of VSFilterMod (Masaiki/VSFilterMod@64ea41f6).

setlocal
set "OUT=%~1..\..\include\GitVersion.h"
set "NEW=%OUT%.new"

rem A build made outside a clone names its revision itself, in VSFILTERMOD_REVISION.
set "REV=%VSFILTERMOD_REVISION%"
set "DIRTY="
if defined REV goto write

rem The tag, where the commit has one, or else the commit's short hash.
for /f "delims=" %%i in ('git describe --tags --exact-match 2^>nul') do set "REV=%%i"
if not defined REV for /f "delims=" %%i in ('git rev-parse --short^=8 HEAD 2^>nul') do set "REV=%%i"
if not defined REV set "REV=unknown"
if "%REV%"=="unknown" goto write

rem Files changed since that commit are told by -dirty. The index is brought up to date first,
rem or files that were only touched would count as changed.
git update-index -q --refresh >nul 2>&1
git diff-index --quiet HEAD -- 2>nul
if errorlevel 1 set "DIRTY=-dirty"

:write
rem The header is written again only when it would say something else, so that a build
rem with nothing new compiles nothing.
> "%NEW%" echo // Written by tools\gen_git_version.cmd when the filter is built. Not to be edited.
>>"%NEW%" echo #ifndef GIT_REVISION
>>"%NEW%" echo #define GIT_REVISION "%REV%%DIRTY%"
>>"%NEW%" echo #endif

fc /b "%NEW%" "%OUT%" >nul 2>&1
if errorlevel 1 (
    copy /y "%NEW%" "%OUT%" >nul
    echo GitVersion.h: %REV%%DIRTY%
)
del "%NEW%" >nul 2>&1

endlocal
exit /b 0
