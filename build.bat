@echo off
REM SPDX-License-Identifier: AGPL-3.0-only
REM The staging and installer steps come from the build.bat Shinyflvres added on 2026-08-23. Part of SpaceSync, a modified version of OpenVR-SpaceOverride by Nyabsi (AGPL-3.0). See NOTICE.md
setlocal EnableDelayedExpansion
REM ---------------------------------------------------------------------------
REM SpaceSwitch: build with Bazel, stage the files where installer.nsi expects
REM them, then create the NSIS installer.
REM
REM   build.bat          build + test + copy + installer
REM   build.bat nopack   build + test + copy only, skip the installer
REM   build.bat notest   skip the tests
REM
REM Requirements: bazelisk, Visual Studio (C++ workload), Vulkan SDK, NSIS.
REM Output: dev-resources\SpaceSwitch_Installer.exe
REM ---------------------------------------------------------------------------

set "ROOT=%~dp0"
set "ROOT=%ROOT:~0,-1%"
set "DO_PACK=1"
set "DO_TEST=1"

for %%a in (%*) do (
    if /I "%%a"=="nopack" set "DO_PACK=0"
    if /I "%%a"=="notest" set "DO_TEST=0"
)

cd /d "%ROOT%"

where bazelisk >nul 2>nul || (
    echo [build] bazelisk not found on PATH. Install it: winget install Bazel.Bazelisk
    goto :fail
)

REM --- NSIS (checked first so a missing installer tool fails fast) ---------------
set "MAKENSIS="
if "%DO_PACK%"=="1" (
    where makensis >nul 2>nul && set "MAKENSIS=makensis"
    if not defined MAKENSIS if exist "%ProgramFiles(x86)%\NSIS\makensis.exe" set "MAKENSIS=%ProgramFiles(x86)%\NSIS\makensis.exe"
    if not defined MAKENSIS if exist "%ProgramFiles%\NSIS\makensis.exe" set "MAKENSIS=%ProgramFiles%\NSIS\makensis.exe"
    if not defined MAKENSIS (
        echo [build] makensis.exe not found. Install NSIS: winget install NSIS.NSIS
        goto :fail
    )
    echo [build] Using NSIS: !MAKENSIS!
)

REM --- Submodules -----------------------------------------------------------------
if not exist "%ROOT%\3rdparty\OpenVR\headers\openvr.h" (
    echo [build] Submodules missing, running: git submodule update --init --recursive
    git submodule update --init --recursive
    if errorlevel 1 goto :fail
)

REM --- Build (+ test) --------------------------------------------------------------
if "%DO_TEST%"=="1" (
    echo [build] Building and testing with Bazel ...
    call bazelisk test //...
) else (
    echo [build] Building with Bazel ...
    call bazelisk build //:SpaceSwitch //:driver_spaceswitch.dll
)
if errorlevel 1 goto :fail

set "OUT="
for /f "usebackq delims=" %%i in (`bazelisk info bazel-bin 2^>nul`) do set "OUT=%%i"
if not defined OUT (
    echo [build] Could not ask Bazel for its output directory.
    goto :fail
)
set "OUT=%OUT:/=\%"

REM --- Collect files where installer.nsi expects them ----------------------------
tasklist /FI "IMAGENAME eq SpaceSwitch.exe" 2>nul | findstr /I "SpaceSwitch.exe" >nul && (
    echo [build] Closing running SpaceSwitch so files can be replaced ...
    taskkill /IM SpaceSwitch.exe /F >nul 2>nul
    timeout /t 1 /nobreak >nul
)
echo [build] Copying overlay files to bin\ ...
if not exist "%ROOT%\bin" mkdir "%ROOT%\bin"
REM Bazel outputs are read-only; clear the flag on the copies so the next build
REM can overwrite them.
call :copyout "%OUT%\SpaceSwitch.exe" "%ROOT%\bin\SpaceSwitch.exe" || goto :fail
copy /Y "%ROOT%\resources\LICENSE"             "%ROOT%\bin\" >nul || goto :fail
copy /Y "%ROOT%\resources\LICENSE.txt"         "%ROOT%\bin\" >nul || goto :fail
copy /Y "%ROOT%\NOTICE.md"                    "%ROOT%\bin\" >nul || goto :fail
copy /Y "%ROOT%\resources\LICENSES"            "%ROOT%\bin\" >nul || goto :fail
copy /Y "%ROOT%\resources\manifest.vrmanifest" "%ROOT%\bin\" >nul || goto :fail
copy /Y "%ROOT%\resources\icon_v2.png"         "%ROOT%\bin\icon.png" >nul || goto :fail
if not exist "%ROOT%\bin\sound" mkdir "%ROOT%\bin\sound"
copy /Y "%ROOT%\src\sound\*.wav"               "%ROOT%\bin\sound\" >nul || goto :fail
if not exist "%ROOT%\bin\images" mkdir "%ROOT%\bin\images"
copy /Y "%ROOT%\resources\Basestation 2.0\*.png" "%ROOT%\bin\images\" >nul || goto :fail
if not exist "%ROOT%\bin\openvr_api.dll" (
    call :copyout "%OUT%\openvr_api.dll" "%ROOT%\bin\openvr_api.dll" || goto :fail
)

echo [build] Copying driver to dev-resources\driver\bin\win64\ ...
if not exist "%ROOT%\dev-resources\driver\bin\win64" mkdir "%ROOT%\dev-resources\driver\bin\win64"
call :copyout "%OUT%\driver_spaceswitch.dll" "%ROOT%\dev-resources\driver\bin\win64\driver_spaceswitch.dll" || goto :fail
for %%D in (driver_spaceoverride.dll driver_spacesync.dll) do if exist "%ROOT%\dev-resources\driver\bin\win64\%%D" del /Q "%ROOT%\dev-resources\driver\bin\win64\%%D"

if "%DO_PACK%"=="0" (
    echo [build] Done ^(no installer requested^).
    goto :eof
)

REM --- Installer --------------------------------------------------------------------
echo [build] Building installer ...
pushd "%ROOT%\dev-resources"
"%MAKENSIS%" installer.nsi
set "NSIS_RC=%ERRORLEVEL%"
popd
if not "%NSIS_RC%"=="0" goto :fail

echo.
echo [build] OK: %ROOT%\dev-resources\SpaceSwitch_Installer.exe
goto :eof

REM copyout <bazel output> <destination>: copy and clear the read-only flag.
:copyout
if exist "%~2" attrib -R "%~2" >nul
copy /Y "%~1" "%~2" >nul || exit /b 1
attrib -R "%~2" >nul
exit /b 0

:fail
echo.
echo [build] FAILED.
exit /b 1
