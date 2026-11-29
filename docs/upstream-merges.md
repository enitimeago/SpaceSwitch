# Merging upstream SpaceSync

SpaceSwitch keeps SpaceSync's code layout, CMake target names and internal names (`Method::SpaceSync`,
`SPACESYNC_PIPE_NAME`, ...) so upstream merges stay small. Only identity changed, and all of it is in
`include/shared/Brand.h`.

After merging `upstream/master`:

1. `python tests/brand_check.py`. It fails if upstream code added a SpaceSync identifier (a new registry
   value, log file, pipe, event name, exe or DLL name), or if a packaging file (manifests, vrsettings, CMake,
   build.bat, installer) no longer agrees with `Brand.h`. Take the name from `Brand.h` instead, adding a
   `BRAND_*` entry if needed.
2. Check whether upstream changed its own identity: driver name in `dev-resources/driver/driver.vrdrivermanifest`,
   DLL name, registry key (`Software\SpaceSync`) or install/uninstall key in `dev-resources/installer.nsi`.
   If so, update the `UPSTREAM_*` entries in `Brand.h` and `UPSTREAM_APP_NAME` in the installer, so the
   imports (profiles, lock file), the runtime stand-down, the overlay check and the uninstall offer still find it.
3. If upstream changed the profile format, check that `Configuration.cpp` still reads both ours and theirs.
   Unreadable imported data is dropped (the user recalibrates once); it is never written back.
4. If upstream bumped `protocol::Version`, make sure ours stays above both theirs and our previous one.
5. Build and run the tests (`qlhs_dll_watch_test` takes the two fixture DLLs in `out/build/<preset>/test-fixtures`).
