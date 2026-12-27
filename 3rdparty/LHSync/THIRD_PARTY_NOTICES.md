# Third-party notices

LHSync contains the third-party components below. Each component's license file is in its folder under `third_party/`, in the repository and in the installed files.

## OpenVR

- Source: https://github.com/ValveSoftware/openvr
- Version: SDK 2.15.6 (`k_nSteamVRVersionMajor/Minor/Build` in `openvr.h`)
- License: BSD 3-Clause, Copyright (c) 2015, Valve Corporation (`third_party/openvr/LICENSE`)
- Files (SHA-256):

| File | SHA-256 |
|---|---|
| `third_party/openvr/LICENSE` | `f56ff606104d4ef18e617921a75c73ad73b5a1a1d70c69590c29de16919e04ad` |
| `third_party/openvr/headers/openvr.h` | `1e6ed57199896cc1f7c5484e50fa18955e97be15be690beb28d998c877ead7fd` |
| `third_party/openvr/headers/openvr_driver.h` | `1036efe998d63e82d1d3db2b32a2f58df4a8eeaf5280f50aaf28220ff60a40ab` |
| `third_party/openvr/lib/win64/openvr_api.lib` | `a0bf57c5920f569e8d21ab3e5bc95bac4b73e2016217f8b5b93495a2a7197bbb` |
| `third_party/openvr/bin/win64/openvr_api.dll` | `bab8ac6ef64e68a9ca53315b0014d131088584b2efdfa6db511d67ec03cfcb4a` |

## doctest

- Source: https://github.com/doctest/doctest, tag `v2.4.12` (commit `1da23a3e8119ec5cce4f9388e91b065e20bf06f5`)
- Version: 2.4.12
- License: MIT, Copyright (c) 2016-2023 Viktor Kirilov (`third_party/doctest/LICENSE.txt`)
- Use: unit tests only; not part of a release file.
- Files (SHA-256):

| File | SHA-256 |
|---|---|
| `third_party/doctest/doctest.h` | `94029a7d32da24a56249658147dbd2b33ff0b9ed665295cbbaf19aafff5b0ced` |
| `third_party/doctest/LICENSE.txt` | `0fe0b331fa1513dcce8604ff1fa925f32d1cea17d8aeb1c2471fad40d291adc5` |

## OpenHouse

- Source: https://github.com/YusufOzmen01/openhouse, commit `57cf9c645bfb4d785d2319499a8effa08c99c949` (`include/lh/room_shm.h`, `LICENSE`)
- License: MIT, Copyright (c) 2026 YusufOzmen01 (`third_party/openhouse/LICENSE`)
- Use: the layout of the room mapping that `service/stations/openhouse_room.cpp` reads.
- Files (SHA-256):

| File | SHA-256 |
|---|---|
| `third_party/openhouse/room_shm.h` | `3c7ae9c2fdac70c1d3888747fc981b34596b6c5e246c9d48bc4c0a518ff40c1e` |
| `third_party/openhouse/LICENSE` | `e2c959b7307ffffdcb42a22395e73c007446be8c7bb1aabc1e5549af967cb30e` |

## OpenXR headers

- Source: https://github.com/KhronosGroup/OpenXR-SDK, tag `release-1.1.65`
- License: Apache-2.0 OR MIT, Copyright 2017-2026 The Khronos Group Inc. (`third_party/openxr/LICENSE`: the Apache License, Version 2.0)
- Use: types and function signatures of the Monado host (`hosts/monado/`). No OpenXR library is linked; the loader is opened at run time.
- Files (SHA-256):

| File | SHA-256 |
|---|---|
| `third_party/openxr/LICENSE` | `cfc7749b96f63bd31c3c42b5c471bf756814053e847c10f3eb003417bc523d30` |
| `third_party/openxr/include/openxr/openxr.h` | `183fce845edd297790082fd23b49f78f023be6438eb529ae59e2af5fbc6d8ee4` |
| `third_party/openxr/include/openxr/openxr_platform.h` | `f17e6d752e0065ede9f2a4c8932155acff96462306a2468a67a6ad77484641d8` |
| `third_party/openxr/include/openxr/openxr_platform_defines.h` | `a458ba5777415f2de518fdcdcc87fcf8651ba0468c9f69a101378672aad80946` |

## Monado headers

- Source: https://gitlab.freedesktop.org/monado/monado, tag `v25.1.0` (commit `3b450e37b624f5edea366492ee2d267d673a35aa`)
- License: BSL-1.0, Copyright 2019-2024, Collabora, Ltd. (`third_party/monado/LICENSE`) for `monado.h` and `XR_MNDX_xdev_space.h`; Apache-2.0, Copyright (c) 2017-2022, The Khronos Group Inc. (`third_party/openxr/LICENSE`) for `openxr_extension_helpers.h`
- Use: the libmonado interface and the `XR_MNDX_xdev_space` extension in the Monado host (`hosts/monado/`). libmonado is opened at run time.
- Files (SHA-256):

| File | SHA-256 |
|---|---|
| `third_party/monado/LICENSE` | `42d8e141e9e254477b14594970f42989344619d18d67e676e07cf087ba5b8352` |
| `third_party/monado/monado.h` | `f413d499f24d8f8936d54cb2f6a8ce0eaf2d0d90d7b3a499ea6d31bb0c3fbffb` |
| `third_party/monado/include/openxr/XR_MNDX_xdev_space.h` | `6d6c4c04359f18e68909190471dda828607bc9d5844a4d7832b8170edff63355` |
| `third_party/monado/include/openxr/openxr_extension_helpers.h` | `2c31e9940eafd016c2ccc8eabc374504f4a4cc9d57eb96b1c15e6e78e30d5c93` |

## PlutoVG

- Source: https://github.com/sammycage/plutovg, tag `v1.3.3` (source archive SHA-256 `2b0d17a6e016f47b86f9c00e2cb82600041b1ea1f7d2a00c2d46ae542cbfed3c`)
- License: MIT, Copyright (c) 2020-2026 Samuel Ugochukwu (`third_party/plutovg/LICENSE`). Its rasteriser files (`plutovg-ft-*`) come from FreeType under the FreeType Project License (`third_party/plutovg/source/FTL.TXT`). Its `plutovg-stb-*.h` files are stb libraries, public domain or MIT (notice at the end of each file).
- Use: the page drawing on Linux (`ui/canvas_soft.cpp`); part of the app `lhsync`. The app `lhsync` is based in part on the work of the FreeType Team.
- Files: `third_party/plutovg/include/plutovg.h` and every file of `third_party/plutovg/source/`, unchanged from the archive.

## Components fetched at build time

The build downloads these files, checks each against the SHA-256 below and puts them into release files. They are not in the repository.

### Frida

- Source: https://github.com/frida/frida, release `17.10.0`, file `frida-inject-17.10.0-android-arm64.xz`
- License: wxWindows Library Licence, Version 3.1 (`headsets/quest/device/FRIDA-LICENSE.txt`)
- In: `LHSync-quest.zip` (`frida-inject`, `FRIDA-LICENSE.txt`)
- SHA-256 of the unpacked file: `b71f0d1a75e444605ae57cdf80f21256ed056082f559dcecdb72ab8838549fb8` (`headsets/quest/device/CMakeLists.txt`)

### Android SDK Platform-Tools

- Source: https://dl.google.com/android/repository/platform-tools_r37.0.4-win.zip
- Version: 37.0.4
- License: the notices in `NOTICE.txt` of the archive, installed as `adb\NOTICE.txt`
- In: `LHSync-Setup.exe` and `LHSync-windows.zip` (`adb\adb.exe`, `adb\AdbWinApi.dll`, `adb\AdbWinUsbApi.dll`, `adb\NOTICE.txt`)
- SHA-256 of the archive: `03970b47fa3fa4115287c1ed1a47226bbee4d7af467abf42b31ddcdbac02722a` (`installer/adb.json`)

### Inno Setup

- Source: https://github.com/jrsoftware/issrc, release `is-6_7_4`, file `innosetup-6.7.4.exe`
- License: Inno Setup License (https://jrsoftware.org/files/is/license.txt)
- In: `LHSync-Setup.exe` (the setup and uninstall programs)
- SHA-256 of the file: `a549929319f9120716677c685535ca4671e4b937b5fdc87e2585f32d8eb30e8c` (`.github/workflows/build.yml`)

### AppImage runtime

- Source: https://github.com/AppImage/type2-runtime, release `20251108`, file `runtime-x86_64`
- License: MIT
- In: `LHSync-x86_64.AppImage` (the first part of the file)
- SHA-256 of the file: `2fca8b443c92510f1483a883f60061ad09b46b978b2631c807cd873a47ec260d` (`installer/appimage/build.sh`)

### Liberation fonts

- Source: https://github.com/liberationfonts/liberation-fonts, release `2.1.5`, file `liberation-fonts-ttf-2.1.5.tar.gz`
- Version: 2.1.5
- License: SIL Open Font License 1.1, installed as `usr/share/lhsync/fonts/LICENSE`
- In: `LHSync-x86_64.AppImage` (`usr/share/lhsync/fonts/LiberationSans-Regular.ttf`, `LiberationSans-Bold.ttf`, `LICENSE`)
- SHA-256 of the archive: `7191c669bf38899f73a2094ed00f7b800553364f90e2637010a69c0e268f25d0`; SHA-256 of each file taken: `installer/fonts.json`

### SDL2

- Source: the `libSDL2-2.0.so.0` of the Linux build image (`registry.gitlab.steamos.cloud/steamrt/sniper/sdk`) that `lhsync` links against
- License: zlib License, installed as `SDL2-LICENSE.txt` beside the library (the license file of the image's SDL2)
- In: `LHSync-x86_64.AppImage` (`usr/share/lhsync/lhsync/bin/lib/`)

### SDL3

- Source: https://github.com/libsdl-org/SDL, release `release-3.4.22`, file `SDL3-3.4.22.tar.gz`, built by `installer/appimage/build-sdl3.sh`; the image's SDL2 is sdl2-compat, which runs on SDL3
- Version: 3.4.22
- License: zlib License, installed as `SDL3-LICENSE.txt` beside the library (`LICENSE.txt` of the archive)
- SHA-256 of the archive: `60311d7eb782ba4db8dcf29c01c25e04071973a464a31dd96016dcdbe3ec9427`
- In: `LHSync-x86_64.AppImage` (`usr/share/lhsync/lhsync/bin/lib/`)
