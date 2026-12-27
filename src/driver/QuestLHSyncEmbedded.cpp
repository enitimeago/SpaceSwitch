// SPDX-License-Identifier: AGPL-3.0-only
#include <windows.h>
#include <shlobj.h>
#include "AlignmentArbiter.h"
#include "ExternalLoadFence.h"
#include "QuestLHSyncEmbedded.h"
#include "HeadsetIdentity.h"
#include "Logging.h"
#include <atomic>
#include <filesystem>
#include <fstream>
#include <sstream>
#include "QuestLHSyncInstallation.h"

namespace qlhs {
using alignment::CurrentOwner;
using alignment::CurrentYield;
using alignment::ExternalLoaded;
namespace {
std::atomic<InitReason> reason{InitReason::Stopped};
std::atomic<bool> started{false};
std::atomic<bool> restartRequired{false};
const CameraEngine questLHSync{"QuestLHSync", [](vr::IVRDriverContext* ctx) { EngineInit(ctx); return true; }, EngineCleanup, EngineRunFrame, EngineState, EngineMutex,
  EngineApply, EngineEffectSettings, EngineSetEffects, EngineBoundHeadset, nullptr};
// Chosen once, before started is set.
std::atomic<const CameraEngine*> activeEngine{&questLHSync};
const CameraEngine& Engine() { return *activeEngine.load(); }
const CameraEngine& ChosenEngine() {
  char name[32] = "";
  auto error = vr::VRSettingsError_None;
  vr::VRSettings()->GetString("driver_spaceswitch", "cameraEngine", name, sizeof name, &error);
  if (error != vr::VRSettingsError_None || !name[0] || !_stricmp(name, "questlhsync")) return questLHSync;
  if (!_stricmp(name, "lhsync")) return LHSyncEngine();
  LOG("Cameras: unknown driver_spaceswitch.cameraEngine '%s', using QuestLHSync", name);
  return questLHSync;
}
InitReason InspectDisk() {
  PWSTR local = nullptr;
  if (FAILED(SHGetKnownFolderPath(FOLDERID_LocalAppData, 0, nullptr, &local))) return InitReason::Unreadable;
  auto path = std::filesystem::path(local) / "openvr/openvrpaths.vrpath";
  CoTaskMemFree(local);
  try { return InspectRegistration(path); }
  catch (...) { return InitReason::Unreadable; }
}
}
void HeadsetObserved(const std::string& serial, bool changed) {
 // The latch protects a camera engine bound to one headset from another one's poses: the engine never
 // reclassifies device 0. Before it has classified the headset there is nothing to retarget: Steam Link
 // shows a placeholder device ("Disconnected VRLink Headset") at index 0 before the real one, and that is
 // discovery, not a swap. After, it is the serial the engine bound to that counts, not the last one seen:
 // a headset that drops out and comes back under the same serial gets its cameras back.
 if (!started || ExternalLoaded() || reason != InitReason::Running) return;
 std::string bound;
 bool looked = Engine().BoundHeadset(bound);
 if (!looked && changed)
  LOG("QuestLHSync embedded: headset identity changed before the camera engine looked at it; cameras stay available");
 switch (alignment::RestartVerdict(looked, bound, serial, changed, restartRequired.load())) {
  case alignment::Restart::Latch:
   if (!restartRequired.exchange(true)) {
    LOG("QuestLHSync embedded: headset '%s' replaced '%s', which the camera engine bound to; the engine gets no poses "
        "(base stations included) until that headset is back or SteamVR restarts", serial.c_str(),
        bound.empty() ? "(unreadable serial)" : bound.c_str());
    EngineEnabled(false);
   }
   break;
  case alignment::Restart::Clear:
   if (restartRequired.exchange(false))
    LOG("QuestLHSync embedded: headset '%s' is back; the camera engine gets poses again", serial.c_str());
   break;
  case alignment::Restart::Keep: break;
 }
}
bool RestartRequired() { return restartRequired; }
static alignment::CameraAvailability NotRunning(InitReason why) {
 using enum alignment::CameraAvailability;
 switch (why) {
  case InitReason::Disabled: return Disabled;
  case InitReason::Installed: return StandaloneInstalled;
  case InitReason::Loaded: return OtherDriverLoaded;
  case InitReason::Unreadable: return CheckFailed;
  case InitReason::Failed: return StartFailed;
  case InitReason::Running: // not yet started
  case InitReason::Stopped: break;
 }
 return NotStarted;
}
CameraState State() {
 using alignment::CameraAvailability;
 const auto why = reason.load();
 CameraState state;
 if (!started || why != InitReason::Running) { state.availability = NotRunning(why); return state; }
 if (restartRequired) { state.availability = CameraAvailability::RestartRequired; return state; }
 return Engine().State();
}
void DisableEffects() { if (started) EngineEnabled(false); }
void Init(vr::IVRDriverContext* ctx) {
  vr::EVRSettingsError error;
  bool enabled = vr::VRSettings()->GetBool("driver_questlhsync", "enable", &error);
  if (error != vr::VRSettingsError_None) enabled = true;
  if (!enabled) reason = InitReason::Disabled;
  else if (ExternalLoaded()) reason = InitReason::Loaded;
  else reason = InspectDisk();
  switch (reason.load()) {
    case InitReason::Disabled: LOG("QuestLHSync embedded: not initialised: driver_questlhsync.enable=false"); return;
    case InitReason::Installed: LOG("QuestLHSync embedded: not initialised: standalone QuestLHSync or LHSync installed; unregister it to use built-in cameras"); return;
    case InitReason::Loaded:
      LOG("QuestLHSync embedded: not initialised: %s", CurrentYield() == alignment::Yield::UpstreamSpaceSync
        ? "upstream SpaceSync's driver is loaded" : "standalone QuestLHSync or LHSync DLL loaded");
      return;
    case InitReason::Unreadable: LOG("QuestLHSync embedded: not initialised: driver registration could not be inspected"); return;
    default: break;
  }
  if (!alignment::WatchForOtherDrivers()) {
    reason = InitReason::Unreadable;
    LOG("QuestLHSync embedded: not initialised: DLL-load notification unavailable");
    return;
  }
  if (ExternalLoaded()) return;
  activeEngine = &ChosenEngine();
  if (!Engine().Init(ctx)) {
    reason = InitReason::Failed;
    LOG("%s embedded: not initialised: it couldn't start", Engine().name);
    return;
  }
  started = true;
  if (ExternalLoaded()) return;
  LOG("%s embedded: initialised", Engine().name);
}
void Cleanup() {
  reason = InitReason::Stopped;
  if (started) Engine().Cleanup();
}
void RunFrame() {
  if (ExternalLoaded()) { DisableEffects(); return; }
  if (started && reason == InitReason::Running) Engine().RunFrame();
}
void EngineEnabled(bool on) {
  std::lock_guard<std::recursive_mutex> l(Engine().Mutex());
  const auto effects = Engine().GetEffectSettings();
  const bool wanted = alignment::CameraEffectsEnabled(on, effects.off, CurrentOwner());
  externalFence.CommitIfRunning([&] {
    Engine().SetEffects(alignment::GravityEnabled(effects.gravity, effects.off), wanted && effects.steady);
  });
}
// The whole camera pass for one pose, under the engine's lock, so its worker can't change the alignment halfway.
// The result is written inside the fence, so not once another driver has loaded.
static alignment::Owner EnginePose(uint32_t id, vr::DriverPose_t &p) {
  std::lock_guard<std::recursive_mutex> l(Engine().Mutex());
  if (ExternalLoaded()) { EngineEnabled(false); return alignment::Owner::External; }
  if (RestartRequired()) return CurrentOwner();
  // Feed raw samples even while searching; only the owner may publish a changed pose.
  auto candidate = p;
  bool changed = Engine().Apply(id, candidate);
  // Decided once: whoever owns this pose here still does once it is written, whatever loads after that.
  const auto owner = CurrentOwner();
  EngineEnabled(owner == alignment::Owner::Camera);
  if (!externalFence.CommitIfRunning([&] {
    if (owner == alignment::Owner::Camera && changed) p = candidate;
  })) return alignment::Owner::External;
  return owner;
}
alignment::Owner Pose(uint32_t id, vr::DriverPose_t& pose) {
  if (reason == InitReason::Stopped) return alignment::Owner::Nobody;
  if (ExternalLoaded()) { DisableEffects(); return alignment::Owner::External; }
  if (started && reason == InitReason::Running) return EnginePose(id, pose);
  return CurrentOwner();
}
void ObserveStation(uint32_t id, const vr::DriverPose_t& pose) {
  if (!started || reason != InitReason::Running || !Engine().ObserveStation || ExternalLoaded() || RestartRequired()) return;
  std::lock_guard<std::recursive_mutex> l(Engine().Mutex());
  Engine().ObserveStation(id, pose);
}
}
