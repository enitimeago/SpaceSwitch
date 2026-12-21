@echo off
REM Bazel runs this at the start of every build (--workspace_status_command in .bazelrc) and gives
REM the line to rules that ask for it (build_stamp.bzl). It must not fail: that fails the build.
REM --exclude=* keeps tags out of the output; untracked files don't count as dirty.
setlocal
set "COMMIT="
for /f "delims=" %%i in ('git --no-optional-locks describe --always --dirty "--exclude=*" "--abbrev=12" 2^>nul') do set "COMMIT=%%i"
if not defined COMMIT set "COMMIT=unknown"
echo STABLE_GIT_COMMIT %COMMIT%
exit /b 0
