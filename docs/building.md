# Building

Windows: Visual Studio 2022 or 2026 (x64 C++), CMake 3.24 (4.2 for Visual Studio 2026), Python 3.
Linux: g++ 11, CMake 3.24, Ninja, Python 3, SDL2.

```
cmake --preset windows
cmake --build build/windows --config Release --parallel
ctest --test-dir build/windows -C Release --output-on-failure
```

Linux: `cmake --preset linux`, `cmake --build build/linux`.

Headset parts (Android NDK for Quest, Zig for the Steam Frame; an aarch64 Linux PC uses its own compiler):

```
python tools/build_headsets.py
```

Installer (Inno Setup 6):

```
python tools/package.py fetch-adb --out build/packaging/adb
python tools/package.py stage --build-dir build/windows --headset-parts build/headsets/out --adb build/packaging/adb --out build/packaging/stage
ISCC /DAppVersion=<VERSION> /DStageDir=<full path of build/packaging/stage> /DOutputDir=<folder> installer\LHSync.iss
```

Checks:

```
python tools/run_scenarios.py --sim <lhsync_sim>
python -m unittest discover -s tests/tools
```
