# Notice of modification

## SpaceSwitch

SpaceSwitch is a modified version of OpenVR-SpaceSync by Shinyflvres
(https://github.com/shinyflvre/OpenVR-SpaceSync), itself a modified version of OpenVR-SpaceOverride
by Nyabsi (see below). Modifications to OpenVR-SpaceSync were made beginning on 2026-11-29 by
enitimeago. The license is unchanged (AGPL-3.0-only). SpaceSwitch is not affiliated with or
endorsed by SpaceSync's author.

- Modified work: OpenVR-SpaceSync, Copyright (C) 2026 Shinyflvres
- Modified by: enitimeago
- First modified release: 2026-11-30
- License: AGPL-3.0-only, see LICENSE

Changes from OpenVR-SpaceSync:

- Rebrand to SpaceSwitch, so it never shares an identity with SpaceSync: exe, driver name, SteamVR
  app key, IPC pipe, registry keys, kernel object names, log/lock files and installer. All of them
  are in include/shared/Brand.h; tests/brand_check.py fails if an upstream one comes back.
- Per-headset calibration profiles, so each headset keeps its own calibration and alignment method.
- Merged QuestLHSync's PC camera engine into driver_spaceswitch, with driver-owned arbitration,
  per-headset Automatic/Cameras/SpaceSync methods and a localised Camera dashboard. The installer
  offers to unregister the standard standalone PC driver without deleting its files or learned state.
  The headset module is still installed separately from QuestLHSync's releases; this build matches 1.28.
- SpaceSync's calibration profiles and base station lock references are imported read-only until
  SpaceSwitch has saved its own.
- The driver leaves every pose alone while SpaceSync's driver is loaded in SteamVR, and reports why
  (alignment::Yield) so the UI says so. The installer offers to uninstall SpaceSync, keeping its
  calibration and its uninstaller if that fails, and never installs into SpaceSync's folder.
- Base station lock references live in %LOCALAPPDATA%\SpaceSwitch rather than a path relative to
  SteamVR's working directory, which differed between launch methods.
- No automatic base station power commands while SpaceSync's driver is loaded or its overlay runs,
  checked whenever such a command would be sent.
- SteamVR app registration: an entry is SpaceSwitch's only if it is this install's manifest or declares
  SpaceSwitch's app key, so SpaceSync's registration is never removed.

The notice for OpenVR-SpaceSync follows.

## OpenVR-SpaceSync

OpenVR-SpaceSync is a modified version of OpenVR-SpaceOverride by Nyabsi
(https://github.com/Nyabsi/OpenVR-SpaceOverride). Modifications to the original work were made
beginning on 2026-08-23 by Shinyflvres. The original project is licensed under the GNU Affero
General Public License v3.0 (AGPL-3.0-only), and so is this one. Nothing about the license changed.

- Original work: OpenVR-SpaceOverride, Copyright (C) 2026 Nyabsi
- Modified by: Shinyflvres (https://github.com/shinyflvre/OpenVR-SpaceSync)
- First modified release: 2026-08-23, work continues since then
- License: AGPL-3.0-only, see LICENSE

OpenVR-SpaceOverride itself is based on OpenVR-SpaceCalibrator by pushrax (MIT, see LICENSE.MIT).

### What was changed

Starting point was OpenVR-SpaceOverride commit `6604e42`. Since then:

- Driver: the head tracker only counts while it reports `TrackingResult_Running_OK`, the drift
  estimate only learns from clean frames and keeps its rotation and translation consistent,
  head motion is weighted down while measuring, a leftover latency between headset and tracker
  is learned on the fly, a couple of races and missing bounds checks got fixed, and the driver
  now logs tracker state changes and drift jumps.
- New "Follow SLAM HMD" mode: the headset keeps its own SLAM pose and the lighthouse devices
  (head tracker included) get re-aligned to it every frame.
- Overlay: one transform message per device instead of disable/enable, a new UI (Theme.cpp and
  UserInterface.cpp, with Manrope and JetBrains Mono embedded), a UI scale setting, a calibration
  wizard, descriptions under every setting, and cancel/result handling for the calibration.
- Rebrand to SpaceSync: exe, driver, IPC pipe, registry key (old OpenVR-SpaceOverride profiles are
  still picked up), installer (removes an old OpenVR-SpaceOverride install), build.bat, icon, README.

Every source file I touched or added has a "Modified by" or "Added by" line under its SPDX header.
The full history is in this repo's git log.

## Third-party components

QuestLHSync 1.28 by CreoleVR (https://github.com/CreoleVR/QuestLHSync), vendored at
commit b0c251d6810a30ef6d47d71c51af66d62fbb55cd, is included under the MIT license.
Its full copyright and license notice is included in resources/LICENSES (shipped as LICENSES).
Credit also goes to NotZoeyDev (https://github.com/NotZoeyDev) for Steam Frame support and
stearnsbq (https://github.com/stearnsbq) for Galaxy XR support and its headset module, as named
in QuestLHSync's README. The combined SpaceSwitch build remains AGPL-3.0-only; QuestLHSync's
code retains its MIT notice. The embedded patch is confined to QLHS_EMBEDDED branches in
its driver_main.cpp; engine sources and the shared status header are unchanged.
See README.md for methods, migration, driver_questlhsync settings (including the adapter's
enable switch) and headset-switching limits; docs/questlhsync-updates.md covers subtree updates.

LHSync 2.0.1 by CreoleVR (https://github.com/LHSync/LHSync), QuestLHSync's successor, vendored
unmodified at commit d00533f502a9e355bc1a3d543a3b2600c6fd1eb3, is included under the MIT license
as a second camera engine, off by default. It includes room_shm.h from OpenHouse by YusufOzmen01
(https://github.com/YusufOzmen01/openhouse), also under the MIT license. Both notices are in
resources/LICENSES.
