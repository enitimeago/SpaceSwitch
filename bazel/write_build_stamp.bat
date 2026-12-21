@echo off
REM write_build_stamp.bat <stable-status.txt> <output.cpp>: see build_stamp.bzl.
setlocal
set "COMMIT=unknown"
for /f "usebackq tokens=1,2" %%a in ("%~1") do if "%%a"=="STABLE_GIT_COMMIT" set "COMMIT=%%b"
> "%~2" (
    echo #include "BuildStamp.h"
    echo const char* BuildCommit^(^) { return "%COMMIT%"; }
)
