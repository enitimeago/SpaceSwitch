// SPDX-License-Identifier: AGPL-3.0-only
#pragma once

// The identifiers the driver and overlay code use to tell SpaceSwitch apart from upstream SpaceSync:
// names, keys, the pipe, files and kernel objects. C++ that needs one takes it from here.
// They are macros rather than constexpr values because they are spliced into literals
// (BRAND_NAME " driver", TEXT(BRAND_PIPE_NAME)).
//
// Packaging files spell the same names in their own formats: the manifests, default.vrsettings,
// BUILD.bazel, build.bat and installer.nsi. tests/brand_check.py checks that they all agree
// with this file, and that no upstream identifier came back with a merge.

#define BRAND_NAME "SpaceSwitch"
#define BRAND_APP_KEY "enitimeago.SpaceSwitch"
#define BRAND_NOTIFY_KEY "enitimeago.SpaceSwitchNotifier"

// HKCU\Software\Classes\Local Settings\Software\<this>: calibration profiles.
#define BRAND_SETTINGS_KEY "Software\\SpaceSwitch"
// HKCU\Software\<this>: overlay flags such as AutoLaunchInitialized.
#define BRAND_USER_KEY "Software\\SpaceSwitch"
// %LOCALAPPDATA%\<this>: overlay logs.
#define BRAND_APPDATA_DIR "SpaceSwitch"

#define BRAND_PIPE_NAME "\\\\.\\pipe\\SpaceSwitchCom"
// Prefix of the overlay's named mutex and events.
#define BRAND_OBJECT_PREFIX "SpaceSwitch"

// Driver files. The logs are relative to vrserver's working directory; the lock file lives in
// %LOCALAPPDATA%\<BRAND_APPDATA_DIR> (see include/driver/LockFileLocation.h).
#define BRAND_DRIVER_LOG "spaceswitch_driver.log"
#define BRAND_LOCK_FILE "spaceswitch_lock.txt"
#define BRAND_UNIVERSE_LOG "spaceswitch_universe.log"
// The LHSync camera engine's folder in BRAND_APPDATA_DIR, and its control pipe. A standalone LHSync has its own.
#define BRAND_CAMERA_DIR "LHSync"
#define BRAND_CAMERA_ENDPOINT "SpaceSwitchCameras"

// Upstream SpaceSync, which SpaceSwitch reads from but never writes to.
// Profiles are imported once from these keys, newest first, while ours does not exist yet.
#define UPSTREAM_SETTINGS_KEY "Software\\SpaceSync"
#define LEGACY_SETTINGS_KEY "Software\\OpenVR-SpaceOverride"
// While this DLL is loaded in vrserver, SpaceSwitch leaves every pose alone.
#define UPSTREAM_DRIVER_DLL "driver_spacesync.dll"
#define BRAND_WIDEN_(s) L##s
#define BRAND_WIDEN(s) BRAND_WIDEN_(s)
#define UPSTREAM_DRIVER_DLL_W BRAND_WIDEN(UPSTREAM_DRIVER_DLL)
// Base station lock references, imported once like the profiles.
#define UPSTREAM_LOCK_FILE "spacesync_lock.txt"
#define UPSTREAM_LOCK_HEADER "SpaceSyncLock"
// While SpaceSync's overlay runs it may be managing the base stations: no automatic power commands.
#define UPSTREAM_OVERLAY_EXE "SpaceSync.exe"
