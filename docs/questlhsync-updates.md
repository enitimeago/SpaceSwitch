# Updating the embedded QuestLHSync engine

Current upstream: `https://github.com/CreoleVR/QuestLHSync`, release 1.28,
commit `b0c251d6810a30ef6d47d71c51af66d62fbb55cd`. This is its last release: the
repository was archived on 2026-12-23 in favour of `https://github.com/LHSync/LHSync`,
a rewrite with an unrelated Git history and a different engine API. The steps below
cannot move the engine to LHSync; that would be a new port. Start from a clean tree
on a maintenance branch; do not run upstream's installer or build script
against a live SteamVR installation.

1. Fetch and inspect the desired release, including protocol, settings, state
   migration, dependencies and headset-module compatibility. Replace `<release>`
   with the verified release tag or full commit:

   ```sh
   git subtree pull --prefix=3rdparty/QuestLHSync https://github.com/CreoleVR/QuestLHSync <release> --squash
   ```

2. Resolve conflicts without changing upstream engine files: `sync.*`, `net.*`,
   `gravity.*`, `relations.*`, `json.h`, `mathx.h` and `src/common/qlhs_status.h`
   must match the new upstream byte for byte. Keep integration in SpaceSync's
   adapter and `QLHS_EMBEDDED` branches of `src/driver/driver_main.cpp`.
   Compare that file with the new upstream, then strip/evaluate embedded branches
   in standalone mode and confirm the result matches upstream (normalise line
   endings only). Review every embedded branch; a clean merge is insufficient.
3. The adapter (`src/driver/QuestLHSyncEmbedded.cpp`) runs the pose pass that upstream's `Detour` runs in
   standalone mode, calling upstream's `Apply` once per pose through `EngineApply`. If either changed, check
   the adapter's `EnginePose` against it, and the fake in `tests/CameraAdapterTest.cpp`.
   Check that embedded mode exports no `HmdDriverFactory`, installs no pose hooks
   or driver context, never manages MinHook lifetime and never launches the
   standalone dashboard. Trace init-before-shared-state exclusion, DLL-load fence,
   publication/command guards, owner-gated Gravity/Relations, pose delivery,
   cleanup and the headset restart latch against upstream's new worker behaviour.
   Reassess cached HMD/link discovery and the README's switching limits.
4. Check `QlhsStatus` layout/version, seqlock and command semantics against the
   Camera reader, confirmation and command-result tracking. Update defaults,
   the sources and libraries in `3rdparty/BUILD.bazel`, licences, NOTICE and the README's matched release and
   module instructions. Keep installer file selection explicit: only the merged
   driver and its resources, never upstream dashboards/installers, tests or tools.
   Check new dependencies for required runtime assets.
5. Run `build.bat`, which runs every test (the `qlhs_*_test`s included) and
   builds the installer. Inspect the compiled installer's file list. Engine/replay/network tests must use a
   scratch copy of `%LOCALAPPDATA%\QuestLHSync`, never live learned state.
   Repeat the SteamVR ownership, conflict, hand-off, command and
   headset-switching checks with the matching headset module.

## LHSync, its replacement

`3rdparty/LHSync` is LHSync 2.0.1, commit `d00533f502a9e355bc1a3d543a3b2600c6fd1eb3`, unmodified. The driver
includes it as a second camera engine, off by default (`docs/architecture.md`). To update it, from a clean tree:

```sh
git subtree pull --prefix=3rdparty/LHSync https://github.com/LHSync/LHSync <release> --squash
```

- Don't edit files in it. `3rdparty/BUILD.bazel` follows its `CMakeLists.txt` files: compare those for new sources,
  libraries, flags and tests. `bazel/lhsync_codegen.cpp` writes what its CMake build generates.
- `bazelisk test //3rdparty/...` runs its unit tests. For its simulated sessions, build `//3rdparty:lhsync_sim` and
  `//3rdparty:lhsync_replay`, and give them to `3rdparty/LHSync/tools/run_scenarios.py` with `--sim` and `--replay`.
  It takes about five minutes and must report 0 differences.
- `src/overlay/LHSyncTab.cpp` follows its `app/pages/{status,details,settings}_page.cpp`, and uses its control client,
  status model and texts. New texts need translating in `Localization.cpp`; `//:lhsync_tab_test` finds those of the
  status and details pages.
- `src/driver/LHSyncCameras.cpp` does what its `hosts/steamvr/steamvr_host.cpp` does in `OnPose`, and relies on
  `Host::Apply` getting `hide_unplaced` only while linked. Compare both. LHSync links to any headset that answers, so
  `LinkedToOtherHeadset` leaves the cameras of another model unused, as QuestLHSync does. It reads the linked model
  from the first entry of `headsets.json`, which `HeadsetLink` has to write before it reports the link. `//:lhsync_cameras_test` runs a simulated
  session through it.
