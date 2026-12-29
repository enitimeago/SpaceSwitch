# SpaceSwitch

> **SpaceSwitch is an unofficial fork of [SpaceSync](https://github.com/shinyflvre/OpenVR-SpaceSync) by Shinyflvres.**
> Please don't report SpaceSwitch problems to SpaceSync. SpaceSync is itself a modified version of
> [OpenVR-SpaceOverride](https://github.com/Nyabsi/OpenVR-SpaceOverride) by Nyabsi (Copyright (C) 2026 Nyabsi,
> AGPL-3.0). See [NOTICE.md](NOTICE.md) for further details. The license stays AGPL-3.0, see [LICENSE](LICENSE).

SpaceSwitch is an **experimental** SteamVR driver for switching between headsets that use different sync methods. Each
headset keeps its own profile, with SpaceSync-style or QuestLHSync-style alignment supported for each profile.

> [!WARNING]
> **Alpha:** SpaceSwitch works on my setup (Quest Pro + Virtual Desktop + Tundra Tracker on the head / Steam Frame + Steam Link + LHSync, four body trackers, two base stations). Other setups should theoretically work too, but I cannot reasonably test them all.
>
> **AI use disclaimer:** SpaceSwitch development is heavily AI-assisted.

## Should I use this?

**For most people, no.** I maintain SpaceSwitch for my own setup and sharing it with friends. If your current alignment
setup already works well enough, I strongly recommend you stick with it.

If you switch between headsets and use different alignment methods, you're welcome to try this fork. I have limited
time for troubleshooting and PR review, so issues and pull requests may go unanswered.

Specifically, if you use:

- **Space Calibrator or SpaceOverride:** Consider trying [SpaceSync](https://github.com/shinyflvre/OpenVR-SpaceSync)
  first to see if its alignment method is an improvement for you.
- **SpaceSync:** SpaceSwitch will give you multi-device profiles, and support for QuestLHSync in one app instead of
  needing both installed. If you are curious about QuestLHSync, please try it first to see if it's right for you.
  QuestLHSync doesn't work well for all environments, and I likely don't have time to help debug whether an issue in
  SpaceSwitch is related to QuestLHSync's methods or a bug in SpaceSwitch.
- **QuestLHSync only:** I don't recommend SpaceSwitch unless the extra UI is somehow useful for you.

## Coming from SpaceSync

SpaceSwitch replaces SpaceSync; they can't run side by side. The SpaceSwitch installer offers to uninstall SpaceSync for
you, and won't install into SpaceSync's folder.

If you've already used SpaceSync, the calibration data (and Lock Base Station settings, if you've used it) is kept and
is imported by SpaceSwitch on first run.

SpaceSwitch does not modify SpaceSync's settings; you can go back to SpaceSync at any time by uninstalling SpaceSwitch
and reinstalling SpaceSync.

If SpaceSync's driver is loaded anyway (you kept it, or reinstalled it later), SpaceSwitch leaves all tracking alone
for that SteamVR session and says so on every tab. While SpaceSync's overlay is running, SpaceSwitch also sends no
automatic base station power commands (no waking on start, no standby on exit), so it can't switch off stations SpaceSync
is still using; the same applies while SpaceSync's driver is loaded. The buttons in the Basestations tab still work.

## Three alignment methods

Choose a method in each headset's profile. Older profiles default to **Automatic**; a Cameras profile needs no calibration.

| Method | Behaviour |
|---|---|
| Automatic | Uses cameras when the headset module answers; otherwise uses the saved Lighthouse calibration. Camera ownership continues through Pause and a lost network link while it holds an alignment. |
| Cameras | Uses only the camera engine. Without a module it waits and leaves devices where SteamVR puts them; it never falls back to Lighthouse calibration. If cameras can't run at all, the overlay says why. |
| Lighthouse calibration | Uses only SpaceSync's head-tracker or no-tracker calibration. Camera pose corrections, gravity levelling and station averaging give way immediately. |

The camera transform uses the camera engine's own maths. SpaceSync's smoothing, drift compensation and Stay Aligned do not process it. Only the current owner's base station steadiness mechanism runs.

Within the Lighthouse calibration method, a mounted head tracker can run in either of these modes:

**Tracker drives the headset** (this is what SpaceOverride does). After calibration the driver throws away the headset's own pose and builds it from the head tracker plus the calibrated offset. Headset and trackers then live in the same lighthouse space. Great when your streamer displays the frame exactly the way SteamVR rendered it.

**Follow SLAM HMD**. The headset keeps its own SLAM pose. The head tracker is only used to measure the offset between SLAM space and lighthouse space, and that offset is applied to every lighthouse device instead. Use this when your streamer reprojects with the headset's own tracking. A common symptom is that after a brief tracking hiccup the whole world stays rotated by a few degrees, you get black borders at the edge of the view, and your hands are no longer in front of you until you recalibrate. Follow mode prevents this. A relocalisation simply shows up as your trackers jumping once and settling again.

Both modes share the same calibration. Switching is one checkbox and does not require recalibration.

Without a head tracker, use the no-tracker calibration offered by SpaceSync; it saves an alignment without continuously measuring a rigid headset mount.

## Camera setup and migration

The embedded PC engine is **LHSync 2.0.1**, commit `d00533f502a9e355bc1a3d543a3b2600c6fd1eb3`.
[LHSync](https://github.com/LHSync/LHSync) is the successor of QuestLHSync, which is archived. SpaceSwitch still includes the QuestLHSync 1.28 engine as a [fallback](#going-back-to-the-questlhsync-engine). LHSync's headset parts replace QuestLHSync's modules. A Steam Frame on LHSync's 2.0.1 headset part is the only headset I have tested SpaceSwitch's cameras with.

Cameras need a **headset module**, which depends on the headset:

- **Steam Frame:** LHSync's headset part, 2.0.1 or later. Run its [install script](https://github.com/LHSync/LHSync#steam-frame-install-script) in the headset's terminal; it replaces QuestLHSync's. Avoid 2.0.0, which can leave out one of the two upper cameras. On SteamOS 20261201, QuestLHSync's 1.28 package gets the same image from both upper cameras while an Arcturus Vision camera is plugged in, and rarely aligns; 2.0.1 corrects this.
- **Quest Pro, 3 or 3S, rooted:** `LHSync-quest.zip` from [LHSync's releases](https://github.com/LHSync/LHSync/releases), installed in Magisk. Untested with SpaceSwitch.
- **Galaxy XR:** [stearnsbq's headset module](https://github.com/stearnsbq/questlhsync-galaxy-xr), as linked by QuestLHSync. It needs the QuestLHSync engine, as LHSync doesn't support Galaxy XR. Also untested with SpaceSwitch.

**Install only LHSync's headset part, not its PC app**, which stops SpaceSwitch from aligning (see below). Follow the module's headset installation instructions. The module runs on the headset and remains necessary; this installer supplies only the merged Windows side. Use the same local network and switch on a lighthouse tracker or controller so SteamVR exposes base stations.

Close SteamVR and run the SpaceSwitch installer. Accept its offer to unregister the standalone PC driver at `%LOCALAPPDATA%\QuestLHSync\questlhsync`. Declining keeps that driver registered: a registered valid standalone prevents the built-in camera engine from starting even if SteamVR does not load it; a loaded standalone owns alignment and both internal engines leave poses alone. The UI warns about this on every tab. Do not install the separate Windows QuestLHSync driver/dashboard alongside this build.

The same goes for **LHSync** on the PC: while its driver is registered the built-in cameras do not start, and once it loads SpaceSwitch leaves all poses alone. The SpaceSwitch installer does not unregister it. To use the built-in cameras, close SteamVR and uninstall LHSync from Windows Settings.

**LHSync's headset parts replace QuestLHSync's**, and uninstalling LHSync on the PC does not bring the old one back. To return to QuestLHSync's 1.28 module, remove LHSync's from the headset (Quest: the `lhsync` module in Magisk; Steam Frame: `sh ~/.local/share/lhsync/uninstall.sh`), then install QuestLHSync's again.

For a custom standalone driver location, close SteamVR and run the following with your actual SteamVR and driver paths:

```bat
"C:\Program Files (x86)\Steam\steamapps\common\SteamVR\bin\win64\vrpathreg.exe" removedriver "%LOCALAPPDATA%\QuestLHSync\questlhsync"
```

Repeat for any other registered copies. If you manually copied `questlhsync` into SteamVR's own `drivers` directory, move that driver directory out of the runtime too. Restart SteamVR after cleanup. **Keep `%LOCALAPPDATA%\QuestLHSync`** if you may go back to the QuestLHSync engine: it reuses `stations.json`, `relations.json`, per-headset `headsets\<model>-<id>\state.json`, connection memory, logs and recordings. The SpaceSwitch installer and uninstaller never delete those files. Avoid a standalone uninstaller that removes learned state.

LHSync doesn't use what QuestLHSync learned, so the first alignment starts from scratch: move around and look at each base station. It took about two minutes for me. After that it starts from its saved alignment. If the headset's tracking space has changed since, trackers can be in the wrong place until the cameras find the new alignment.

LHSync keeps its data and log (`lhsync.log`) in `%LOCALAPPDATA%\SpaceSwitch\LHSync`. The Camera tab shows its Status, Details and Settings pages. Realign discards the alignment it has learned for the headset.

### Camera settings

Keep these optional keys in `steamvr.vrsettings` under `"driver_questlhsync"`, even though the PC driver is now named `spaceswitch`. Restart SteamVR after editing them.

LHSync copies `host`, `record` and `gravity` when it first starts; after that, change them in the Camera tab. `headset` and `steadyStations` only apply to the QuestLHSync engine.

| Key | Default | Meaning in this build |
|---|---|---|
| `enable` | `true` | `false` prevents embedded camera initialisation, regardless of profile method: no camera shared memory, network or effects. Automatic can still use Lighthouse calibration; Cameras has no fallback. This does not disable the SpaceSwitch driver or unregister a standalone driver. |
| `host` | `""` | Comma-separated headset IP addresses for networks that drop broadcasts. |
| `headset` | `""` | Preferred headset serial when several modules answer. |
| `anyHmd` | `false` | Accept otherwise unrecognised streamed headset names; never enables a lighthouse-tracked headset. |
| `record` | `false` | Start each session recording camera data. |
| `gravity` | `true` | Allow levelling from lighthouse device accelerometers while cameras own alignment. |
| `steadyStations` | `true` | Allow averaging base station relationships while cameras own alignment. |

### Going back to the QuestLHSync engine

If LHSync doesn't work for you, close SteamVR and add this to `steamvr.vrsettings`, or add the key if the section is already there:

```json
"driver_spaceswitch": { "cameraEngine": "questlhsync" }
```

`lhsync`, or removing the key, returns to LHSync. `spaceswitch_driver.log` says which engine started. Each engine keeps its own learned alignment. LHSync's headset part should work with the QuestLHSync engine too: I have used 2.0.1 on a Steam Frame that way. The Camera tab then shows acquisition, stations, timing and recent logs, and offers Pause/resume, recording and Force recalibrate, which discards learned camera alignment.

### Switching headsets

Changing the same headset's method works live. Distinct SteamVR headset identities can switch saved calibrations live, including wired/streamed and A -> B -> A; an uncalibrated profile leaves devices alone. **Every physical camera-headset change requires a SteamVR restart**, including same-family or same-streamer changes, wired -> streamed, and returning to the first headset. After an observed identity change the camera engine stays off until restart; Automatic can use the new headset's calibration, while Cameras is unavailable. A physical swap hidden behind an identical SteamVR serial/model/tracking-system identity requires a restart even for Lighthouse calibration: the driver cannot detect it. Restarting SteamVR is the supported general headset-switching procedure.

## How it compares

The rest of the original SpaceSync README follows with minor modifications.

### Space Calibrator

Space Calibrator does a one time calibration between two tracking systems and pushes a fixed transform onto the devices that are not the headset. The two spaces slowly slide apart, so you need to recalibrate now and then. The continuous calibration forks (bd_, ArcticFox8515, hyblocker) fixed that by mounting a tracker on the headset and running the solver continuously with a rolling sample buffer in the background.

SpaceSync's follow mode, which SpaceSwitch retains, uses the same general idea, but handles it differently:

* The offset is measured in closed form every frame from the calibrated rigid mount. There is no rolling Kabsch solve and no need to move around so the solver gets enough variety.

* The offset measurement is weighted by head speed and paused during fast head movement. Your trackers and controllers are still tracked live the whole time. Only the measurement of the offset waits until your head is calm again. This keeps feet and hands from swaying when you turn your head quickly.

* The remaining time offset between the headset pose and tracker pose is estimated online and compensated. Streamers often predict their poses ahead of time, so this prevents head movement from leaking into the alignment.

* Lighthouse tracking state is respected. An IMU only dead reckoned tracker pose never drives anything and never updates the offset.

* A relocalisation is corrected within about a second once your head movement is calm.

At time of fork, SpaceSync was not benchmarked against hyblocker's fork, and neither has SpaceSwitch.

### SpaceOverride

SpaceSwitch's Lighthouse calibration keeps SpaceOverride's tracker drives headset mode untouched and adds the follow mode on top. Beyond that, this is what changed internally:

* The driver only trusts `TrackingResult_Running_OK` poses from the head tracker. Before, a tracker that lost its base stations kept driving the headset with a frozen position and gyro only rotation. That broken data was also learned into the drift estimate.

* The drift estimate (SLAM vs tracker) is only fed by clean frames and its rotation and translation pair is always consistent.

* Config handoff between overlay and driver had a race condition because the enable flag could be written before the tracker ID. This is fixed, together with additional bounds checks.

* The overlay sends one transform per device instead of disabling and enabling it again, which could previously let a single frame through without a transform.

* The driver logs tracker state changes, drift jumps, and the learned latency offset to `spaceswitch_driver.log`, so there is an answer to "why did my view just move?"

## Requirements

* A lighthouse setup

* For continuous Lighthouse calibration, one rigid tracker on the headset. Camera alignment instead needs a supported headset module; no-tracker calibration needs neither a mounted tracker nor cameras.

* A headset with its own positional tracking (SLAM)

Lighthouse calibration's compatibility inherited from SpaceOverride includes PICO Connect, Virtual Desktop, ALVR, Steam Link, DisplayPort SLAM headsets (Pimax, PSVR2, Reverb G2), and VIVE Hub.

## Calibration

These steps are for Lighthouse calibration with a mounted head tracker. For cameras, select Automatic or Cameras and use the Camera tab; look toward each base station to acquire alignment.

1. Mount the tracker on the headset. It has to stay in place. If it shifts, you need to recalibrate.

2. Open SpaceSwitch (desktop window or SteamVR dashboard) and click the big circle.

3. If you have more than one tracker, it first asks you to move your head so it can identify the tracker mounted on the headset.

4. Follow the wizard: look left, straight, right, straight, up, straight, down, straight. Use smooth movements and take your time. You do not necessarily need to follow the wizard exactly and can speed up the sequence if you want to. The wizard mainly helps new users through calibration.

5. Done. The profile saves itself and the driver keeps running in the background. SteamVR remembers it across restarts.

If the result feels off, choose a slower calibration speed in Settings and run it again. Slow is a good default.

## Troubleshooting

**View rotated / black borders / hands not in front of me after a tracking hiccup.** Turn on Follow SLAM HMD. If you want to see what happened, look at `spaceswitch_driver.log` in the SteamVR folder, usually `C:\Program Files (x86)\Steam\steamapps\common\SteamVR\`. Lines starting with `Head tracker:` show tracker state changes, `Drift (SLAM->tracker) changed` shows the relation between the two spaces jumping, and `latency offset` is the learned time offset. `Pose owner:` says when the alignment changed hands between Lighthouse calibration and the cameras, and why.

**Trackers sway when I turn my head fast (follow mode).** Hold still for a second and it should settle. The alignment is averaged over a few seconds of calm head movement, so a moment of standing still is all it needs.

**Controllers jump, then settle back.** This is expected when the headset relocalises. That is the alignment catching up. The driver runs a change detector on the alignment and applies a real jump in one go instead of sliding it in (`Drift jump compensated` in the log).

**The app says the head tracker seems to have moved.** The driver keeps refining the mount offset while you play and corrects small shifts on its own (the refined values are saved back into your profile). If that correction grows past a few degrees or centimetres, you get the yellow line under the circle. A fresh calibration is the clean fix.

**SpaceSwitch says the driver is unavailable.** SteamVR has to be running and the SpaceSwitch add on has to be enabled under SteamVR Settings > Startup / Shutdown > Manage Add ons. Overlay and driver must come from the same build. The installer takes care of that.

**My calibration feels odd.** Recalibrate with a slower speed, move smoothly, and make sure the tracker cannot wobble on the headset.

## Building

You need Bazelisk (`winget install Bazel.Bazelisk`), Visual Studio with the C++ workload, the Vulkan SDK, and NSIS. Then:

```
build.bat            build, run the tests, copy, make the installer

build.bat nopack     build, run the tests and copy only

build.bat notest     skip the tests
```

Builds carry the git commit they were made from, with `-dirty` added if tracked files had uncommitted changes. The overlay shows it in its title bar if there is room, and the driver writes it to `spaceswitch_driver.log` when it loads.

`bazelisk test //...` runs the tests alone. The installer lands in `dev-resources\SpaceSwitch_Installer.exe`. Git submodules are pulled automatically if they are missing.

To see what the overlay costs, run `SpaceSwitch.exe -uistats`. If the app is already open, that switches the statistics on or off in the running copy. Every 5 seconds, and whenever the window or dashboard changes state, a line with `uistats:` in it goes to `%LOCALAPPDATA%\SpaceSwitch\lighthouse.log`: frames drawn, shown and sent to SteamVR, CPU use, how long each step of the main loop takes (average and longest), the longest gap between calibration ticks, and why frames were drawn.

The camera engine is linked statically into the driver; no QuestLHSync.exe, standalone QuestLHSync installer, test or tool executable is shipped. See [Updating QuestLHSync](docs/questlhsync-updates.md) for subtree maintenance and embedded-patch checks.

## Credits and license

* [CreoleVR](https://github.com/CreoleVR) for QuestLHSync's camera alignment engine (MIT), [NotZoeyDev](https://github.com/NotZoeyDev) for its Steam Frame support, and [stearnsbq](https://github.com/stearnsbq) for Galaxy XR support and its headset module, as credited in QuestLHSync's README.

* shinyflvre for OpenVR SpaceSync, which SpaceSwitch forked from.

* Nyabsi for OpenVR SpaceOverride, the base SpaceSync stands on.

* pushrax (tach) for OpenVR SpaceCalibrator, the calibration math and the driver hook idea.

* bd_, ArcticFox8515 and hyblocker for showing that continuous calibration with a head tracker is the way to go.

* Fonts: Manrope and JetBrains Mono, both SIL Open Font License.

Licensed under AGPLv3, see [LICENSE](LICENSE). Commits up to and including `1cc0583` of the original project are MIT, see [LICENSE.MIT](LICENSE.MIT).
