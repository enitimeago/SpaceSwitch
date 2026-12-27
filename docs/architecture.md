# Architecture

SpaceSwitch is moving to a **neutral host with alignment engines**, rather than SpaceSync hosting
QuestLHSync as a bolt-on. This is the target structure; "Not there yet" below lists where the code
still differs:

- **Host:** SteamVR driver provider (`DriverHost.{h,cpp}`), hooks, IPC (`Protocol.h`), headset
  identity, profiles (`ProfileStore.cpp`, on the registry through `Configuration.cpp`) and pose
  ownership arbitration (`AlignmentArbiter.{h,cpp}`, on the rules in `AlignmentOwnership.h`).
- **Engines:**
  - *Lighthouse calibration* derived from SpaceSync: vendored driver math under a SpaceSwitch-owned
    driver engine (`LighthouseEngine.{h,cpp}`), plus a SpaceSwitch-owned overlay calibration solver
    (`CalibrationSolver.{h,cpp}`) and pipeline. See `docs/upstream-porting.md`.
  - *Cameras*: embedded LHSync (`3rdparty/LHSync`) behind the adapter in `QuestLHSyncEmbedded.*`.
    `LHSyncCameras.{h,cpp}` is the `lhsync::Host` its service runs in, on the poses the adapter hands it.
    Its predecessor QuestLHSync (`3rdparty/QuestLHSync`) can still run in its place:
    `driver_spaceswitch.cameraEngine` picks one of the two when SteamVR starts (`CameraEngine`).
    See `docs/questlhsync-updates.md`.
- **Modes:** Automatic, Lighthouse calibration and Cameras. Internal types, protocol status and UI
  name modes by mechanism rather than upstream project names.

## Not there yet

Update this list as the restructure lands.

- The UI still shows cameras as a tab beside Calibration.
- There are two Camera tabs until QuestLHSync goes, once LHSync has proved itself. `UserInterface::RenderCamera`
  reads QuestLHSync's shared memory. `LHSyncTab` is a client of LHSync's control pipe (`BRAND_CAMERA_ENDPOINT`),
  is shown while LHSync answers there, and shares nothing with the other.

## Invariants

- **One pose owner at a time:** `alignment::Decide` selects at most one owner per pose. Only the
  active owner's transform, smoothing, gravity levelling or drift correction may affect output
  poses.
- **One decision, one status:** `alignment::Current` reads its inputs once and returns the owner together
  with the state and reason the overlay shows (`AlignmentStatus.h`), so the two can't disagree. The overlay
  doesn't work out who aligns; it words what it is told in one place (`AlignmentText.h`). Whether the cameras
  can run is reported separately, as it matters even while Lighthouse calibration is working.
- **Two engines, no shared interface:** The host calls the two engines directly, and their pose
  interfaces differ on purpose. Cameras process every eligible raw pose, whoever owns it, and write
  their result in the same pass, under their own lock and the DLL-load fence. Lighthouse calibration
  handles a pose only while it owns it. Otherwise it only notes where base stations are, as they can go
  minutes without reporting again. A common base class would hide that and save nothing. The host
  decides the owner, records changes of it and tells the Lighthouse engine about them, before it passes
  on a pose or any alignment the overlay sends.
- **Ownership queries never take the host's lock:** the camera engine's worker asks who owns the poses
  while it holds the engine's lock, and a pose takes the two locks in the other order.
- **Every pose is delivered exactly once:** routing can change a pose but not drop it. A hidden device is
  delivered as invalid.
- **Asymmetric control planes:** The seam covers only the driver pose path. QuestLHSync runs
  inside `vrserver` (UDP and shared memory), whereas Lighthouse calibration is driven from the
  overlay (profile scan, per-device transforms, refined mount and scale readback). Profile loading
  stays in the overlay rather than moving into `vrserver` for symmetry.
- **Shared BLE power, per-engine base-station pose locking:** Bluetooth power management
  (`Lighthouse.cpp`) is shared across modes. Base-station pose steadiness stays per-engine
  (`UniverseLock` for Lighthouse, `Relations` for QuestLHSync), gated by the active owner, and never
  moves into the shared host where the two would conflict.
- **Coexistence with standalone upstreams:** Users may have standalone SpaceSync, QuestLHSync or its
  successor LHSync installed (`StandaloneCameraDrivers.h` lists the last two). SpaceSwitch imports upstream profiles and lock files read-only, stands down at runtime
  when an upstream driver is active (`Brand.h` `UPSTREAM_*`), and enforces zero shared identifiers
  via `tests/brand_check.py`.
