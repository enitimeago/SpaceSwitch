// SPDX-License-Identifier: AGPL-3.0-only
#pragma once
#include "AlignmentOwnership.h"
#include <openvr_driver.h>
#include <mutex>
#include <string>
namespace qlhs {
enum class InitReason { Running, Disabled, Installed, Loaded, Unreadable, Failed, Stopped };
// What the cameras are doing, for the host to decide who owns the poses (AlignmentArbiter.h). Not running: not
// started, or bound to another headset; connecting, hiding and holding are false then. availability is only for the
// overlay: a headset the engine doesn't handle leaves it running, with nothing to claim the poses with.
struct CameraState {
  bool running = false, connecting = false, hiding = false, holding = false;
  alignment::CameraAvailability availability = alignment::CameraAvailability::NotStarted;
};
CameraState State();
// Stops the camera effects now, without waiting for a pose or the engine's worker.
void DisableEffects();
// Every observation of device 0. serial: "" when unreadable. changed: HeadsetIdentity saw another serial.
void HeadsetObserved(const std::string& serial, bool changed);
bool RestartRequired();
void Init(vr::IVRDriverContext*);
void Cleanup();
void RunFrame();
// Changes the pose only if cameras own it. Returns the pose's owner.
alignment::Owner Pose(uint32_t, vr::DriverPose_t&);
// Instead of Pose while the headset's profile is pending: lets the engine keep where a base station is, as it may not
// report again for minutes. Never changes the pose.
void ObserveStation(uint32_t, const vr::DriverPose_t&);
// Internal bridge implemented by the upstream glue's QLHS_EMBEDDED blocks.
void EngineInit(vr::IVRDriverContext*);
void EngineCleanup();
void EngineRunFrame();
CameraState EngineState();
// Held by the engine's worker for each of its passes, and by the adapter for each pose.
std::recursive_mutex& EngineMutex();
// QuestLHSync's own handling of a pose: feeds the raw sample to its solver, then aligns or hides the device. True if
// it changed the pose. Call it once per pose, holding EngineMutex.
bool EngineApply(uint32_t, vr::DriverPose_t&);
// off: wired headset or shutdown. steady, gravity: the user's settings. Caller holds EngineMutex.
struct EffectSettings { bool off, steady, gravity; };
EffectSettings EngineEffectSettings();
// Loader-safe: atomic stores only; caller holds externalFence.
void EngineSetEffects(bool gravity, bool relations) noexcept;
// Whether the engine has already classified SteamVR's headset (bound to it, found it wired, or rejected it), and
// the serial device 0 had then ("" if unreadable).
bool EngineBoundHeadset(std::string& serial);
// Loader-safe: atomic stores only; caller holds externalFence.
void EngineStopEffects() noexcept;
// Implemented by the adapter, and called by the engine's worker too: turns the camera effects on if asked to and
// cameras own the poses, off otherwise.
void EngineEnabled(bool);
// What the adapter needs of a camera engine, with the meaning of the function of that name above. QuestLHSync's is made
// of those functions. The other one is LHSync's, its successor's (LHSyncEngine.cpp). Which one runs is
// driver_spaceswitch.cameraEngine, read when SteamVR starts. EngineStopEffects isn't here, as it runs while a DLL is
// loading: it is always QuestLHSync's, which does nothing if that engine wasn't started, and LHSync has no effects.
struct CameraEngine {
  const char* name;
  bool (*Init)(vr::IVRDriverContext*);  // false: it couldn't start, and nothing else is called
  void (*Cleanup)();
  void (*RunFrame)();
  CameraState (*State)();
  std::recursive_mutex& (*Mutex)();
  bool (*Apply)(uint32_t, vr::DriverPose_t&);
  EffectSettings (*GetEffectSettings)();
  void (*SetEffects)(bool gravity, bool relations) noexcept;
  bool (*BoundHeadset)(std::string& serial);
  void (*ObserveStation)(uint32_t, const vr::DriverPose_t&);  // nullptr: it doesn't; called with the lock held
};
const CameraEngine& LHSyncEngine();
}
