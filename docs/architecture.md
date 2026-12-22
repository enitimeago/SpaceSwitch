# Architecture

SpaceSwitch is moving to a **neutral host with alignment engines**, rather than SpaceSync hosting
QuestLHSync as a bolt-on. This is the target structure; "Not there yet" below lists where the code
still differs:

- **Host:** SteamVR driver provider, hooks, IPC (`Protocol.h`), headset identity, profiles
  (`ProfileStore.cpp`, on the registry through `Configuration.cpp`) and pose ownership
  arbitration (`AlignmentOwnership.h`).
- **Engines:**
  - *Lighthouse calibration* derived from SpaceSync: vendored driver math under a SpaceSwitch-owned
    driver engine (`LighthouseEngine.{h,cpp}`), plus a SpaceSwitch-owned overlay calibration solver
    (`CalibrationSolver.{h,cpp}`) and pipeline. See `docs/upstream-porting.md`.
  - *Cameras*: embedded QuestLHSync (`3rdparty/QuestLHSync`) behind `QuestLHSyncEmbedded.*`. See
    `docs/questlhsync-updates.md`.
- **Modes:** Automatic, Lighthouse calibration and Cameras. Internal types, protocol status and UI
  name modes by mechanism rather than upstream project names.

## Not there yet

Update this list as the restructure lands.

- The host (`ServerTrackedDeviceProvider`) calls `LighthouseEngine` and `qlhs::` directly. There is no
  shared engine interface yet.
- The host doesn't decide who owns the poses: that, the selected method and the check for other drivers
  are still in the camera adapter (`QuestLHSyncEmbedded.cpp`).
- Some names still refer to projects, such as `Owner::SpaceSync` in `AlignmentOwnership.h`.
- Status is still pieced together from `alignmentOwner`, `yieldReason` and `cameraInitReason`, and the
  UI still shows cameras as a tab beside Calibration.

## Invariants

- **One pose owner at a time:** `alignment::Decide` selects at most one owner per pose. Only the
  active owner's transform, smoothing, gravity levelling or drift correction may affect output
  poses.
- **Pose-only engine seam (asymmetric control planes):** The shared engine interface, once it exists,
  covers only the driver pose path. Control planes stay asymmetric on purpose: QuestLHSync runs
  inside `vrserver` (UDP and shared memory), whereas Lighthouse calibration is driven from the
  overlay (profile scan, per-device transforms, refined mount and scale readback). Profile loading
  stays in the overlay rather than moving into `vrserver` for symmetry.
- **Shared BLE power, per-engine base-station pose locking:** Bluetooth power management
  (`Lighthouse.cpp`) is shared across modes. Base-station pose steadiness stays per-engine
  (`UniverseLock` for Lighthouse, `Relations` for QuestLHSync), gated by the active owner, and never
  moves into the shared host where the two would conflict.
- **Coexistence with standalone upstreams:** Users may have standalone SpaceSync or QuestLHSync
  installed. SpaceSwitch imports upstream profiles and lock files read-only, stands down at runtime
  when an upstream driver is active (`Brand.h` `UPSTREAM_*`), and enforces zero shared identifiers
  via `tests/brand_check.py`.
