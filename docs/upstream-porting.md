# Porting from upstream SpaceSync

SpaceSwitch no longer merges upstream SpaceSync. Each upstream commit is reviewed, then ported,
rewritten or skipped, and the decision goes in the log below. Deferring a port is fine. Leaving a
commit unrecorded is not: the log answers "what arrived upstream that we haven't taken?" at any
time. QuestLHSync has its own procedure in `docs/questlhsync-updates.md`.

Upstream is `https://github.com/shinyflvre/OpenVR-SpaceSync`, branch `master`. Add it once with
`git remote add upstream https://github.com/shinyflvre/OpenVR-SpaceSync`.

## How code comes over

- **Vendored byte for byte.** These files are upstream's, unchanged, and SpaceSwitch never edits
  them:

  `include/driver/AlignmentEstimator.h`, `include/driver/StayAligned.h`,
  `include/driver/LatencyPredictor.h`, `include/driver/PoseMath.h`,
  `include/driver/OneEuroFilter.h`, `include/driver/KalmanFilter.h`, `src/driver/KalmanFilter.cpp`

  To take upstream's changes, copy the files from the upstream commit. If SpaceSwitch needs to
  change one, move it out of this list (and record that in the log) instead of carrying a patch.
- **Everything else is SpaceSwitch's own.** Port by hand into SpaceSwitch's structure (including
  `CalibrationSolver.{h,cpp}`, `Calibration.cpp`, `UniverseLock.h` and `UniverseProbe.h`). Upstream's
  `ServerTrackedDeviceProvider` is split here: its pose handling is in `LighthouseEngine.{h,cpp}`, with
  the same function names in the same order, and the rest is `DriverHost.{h,cpp}`. Where it
  costs nothing, copy upstream function bodies verbatim; that keeps later upstream changes to them
  easy to follow.

## Reviewing upstream

1. `git fetch upstream`, then `git log --reverse <reviewed>..upstream/master`, where `<reviewed>` is
   the latest "Reviewed through" in the log.
2. For each commit, decide: **port**, **rewrite** (same intent, SpaceSwitch's shape), **skip** (and
   why), or **defer**. Add log rows; one row can cover a run of commits with the same decision.
3. For vendored files, take upstream's version with `git checkout <upstream commit> -- <files>`.
   Then check that all vendored files still match upstream exactly:
   `git diff --exit-code <vendored at> HEAD -- <files>` must print nothing, where `<vendored at>` is
   the commit in the log's "Vendored at" column. Then run `driver_math_test`, which pins what these
   files do on synthetic motion. A failure there means upstream changed behaviour: check that the
   change is intended before updating the expected values, and say so in the log row.
4. For ported code, the checks that used to follow a merge still apply:
   - `python tests/brand_check.py`. It fails if ported code brings a SpaceSync identifier (a
     registry value, log file, pipe, event name, exe or DLL name), or if a packaging file
     (manifests, vrsettings, build files, installer) no longer agrees with `Brand.h`. Take the name
     from `Brand.h` instead, adding a `BRAND_*` entry if needed.
   - If upstream changed its own identity (driver name in its `driver.vrdrivermanifest`, DLL name,
     registry key `Software\SpaceSync`, install or uninstall key in its installer), update the
     `UPSTREAM_*` entries in `Brand.h` and `UPSTREAM_APP_NAME` in `dev-resources/installer.nsi`.
     Users may still have upstream installed: the imports (profiles, lock file), the runtime
     stand-down, the overlay check and the uninstall offer all find it through those names.
   - If upstream changed its profile format, check that `ProfileStore.cpp` still reads both
     SpaceSwitch's and upstream's. Unreadable imported data is dropped (the user recalibrates once);
     it is never written back. Add a file for the new format to `tests/profiles` (see its README)
     and cover it in `profile_import_test`.
   - Upstream's `protocol::Version` no longer matters, because SpaceSwitch's overlay and driver only
     talk to each other. Bump SpaceSwitch's own `Version` whenever its protocol changes, and keep
     the handshake layout `static_assert` in `Protocol.h`.
   - Ported driver code that touches poses must respect the ownership invariant (`docs/architecture.md`):
     the host selects one owner per pose, and only that owner's alignment affects the output.
5. Build and run the tests (`bazelisk test //...`). Changes to
   the pose path also need a check in SteamVR.

## Log

| Date | Reviewed through | Vendored at | Commits | Decision | Notes |
|------|------------------|-------------|---------|----------|-------|
| 2026-12-01 | `ea8fdb1` | `ea8fdb1` | everything up to `ea8fdb1` | merged | Baseline: all of upstream up to `ea8fdb1` came in by merge, the last one being `fe8e36e`, before switching to porting. All vendored files verified identical to `ea8fdb1`. |
