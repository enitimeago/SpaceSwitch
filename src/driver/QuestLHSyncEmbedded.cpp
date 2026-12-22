// SPDX-License-Identifier: AGPL-3.0-only
#include <windows.h>
#include <shlobj.h>
#include "StandaloneDllWatch.h"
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
ExternalLoadFence externalFence;
namespace {
std::atomic<InitReason> reason{InitReason::Stopped};
std::atomic<bool> started{false};
bool enabled = true;
std::atomic<alignment::Method> method{alignment::Method::Automatic};
std::atomic<bool> restartRequired{false};
std::atomic<bool> profilePending{false};
std::atomic<bool> upstreamLoaded{false};
std::atomic<bool> upstreamLogged{false};
InitReason InspectDisk() {
  PWSTR local = nullptr;
  if (FAILED(SHGetKnownFolderPath(FOLDERID_LocalAppData, 0, nullptr, &local))) return InitReason::Unreadable;
  auto path = std::filesystem::path(local) / "openvr/openvrpaths.vrpath";
  CoTaskMemFree(local);
  try { return InspectRegistration(path); }
  catch (...) { return InitReason::Unreadable; }
}
}
void SetMethod(alignment::Method value) { method = value; }
void SetProfilePending(bool pending) {
 profilePending = pending;
 // Wait for any in-progress effect enable, then disable. EngineEnabled also
 // rechecks CurrentOwner under the engine lock, rejecting stale worker requests.
 if (pending && started) EngineEnabled(false);
}
alignment::Method SelectedMethod() { return restartRequired ? alignment::Method::SpaceSync : method.load(); }
void HeadsetObserved(const std::string& serial, bool changed) {
 // The latch protects a camera engine bound to one headset from another one's poses: the engine never
 // reclassifies device 0. Before it has classified the headset there is nothing to retarget: Steam Link
 // shows a placeholder device ("Disconnected VRLink Headset") at index 0 before the real one, and that is
 // discovery, not a swap. After, it is the serial the engine bound to that counts, not the last one seen:
 // a headset that drops out and comes back under the same serial gets its cameras back.
 if (!started || reason != InitReason::Running) return;
 std::string bound;
 bool looked = EngineBoundHeadset(bound);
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
alignment::Owner CurrentOwner() {
 if (ExternalLoaded()) return alignment::Owner::External;
 auto state = started && reason == InitReason::Running ? EngineState() : alignment::Inputs{enabled};
 state.method = method.load();
 if (restartRequired) state.enabled = false;
 return alignment::GateProfile(alignment::Decide(state), profilePending.load());
}
InitReason Reason() { return reason.load(); }
alignment::Yield CurrentYield() {
  // Checked first and latched, so a fence stopped for upstream never reads as standalone QuestLHSync.
  if (upstreamLoaded.load(std::memory_order_acquire) || GetModuleHandleW(UPSTREAM_DRIVER_DLL_W)) {
    externalFence.Stop([] { EngineStopEffects(); });
    upstreamLoaded.store(true, std::memory_order_release);
    if (!upstreamLogged.exchange(true))
      LOG("Upstream SpaceSync driver loaded: " BRAND_NAME " leaves every pose alone this session; uninstall SpaceSync and restart SteamVR");
    return alignment::Yield::UpstreamSpaceSync;
  }
  if (externalFence.Stopped() || GetModuleHandleW(L"driver_questlhsync.dll")) {
    externalFence.Stop([] { EngineStopEffects(); });
    auto previous = reason.exchange(InitReason::Loaded);
    if (previous != InitReason::Loaded)
      LOG("QuestLHSync embedded: standalone DLL loaded; internal alignment and status publication stopped");
    return alignment::Yield::StandaloneQuestLHSync;
  }
  // Session-latched backstop.
  return reason.load() == InitReason::Loaded ? alignment::Yield::StandaloneQuestLHSync : alignment::Yield::None;
}
bool ExternalLoaded() { return CurrentYield() != alignment::Yield::None; }
void Init(vr::IVRDriverContext* ctx) {
  vr::EVRSettingsError error;
  enabled = vr::VRSettings()->GetBool("driver_questlhsync", "enable", &error);
  if (error != vr::VRSettingsError_None) enabled = true;
  if (!enabled) reason = InitReason::Disabled;
  else if (ExternalLoaded()) reason = InitReason::Loaded;
  else reason = InspectDisk();
  switch (reason.load()) {
    case InitReason::Disabled: LOG("QuestLHSync embedded: not initialised: driver_questlhsync.enable=false"); return;
    case InitReason::Installed: LOG("QuestLHSync embedded: not initialised: standalone installed; unregister it to use built-in cameras"); return;
    case InitReason::Loaded:
      LOG("QuestLHSync embedded: not initialised: %s", CurrentYield() == alignment::Yield::UpstreamSpaceSync
        ? "upstream SpaceSync's driver is loaded" : "standalone DLL loaded");
      return;
    case InitReason::Unreadable: LOG("QuestLHSync embedded: not initialised: driver registration could not be inspected"); return;
    default: break;
  }
  static StandaloneWatchContext watch{&externalFence, &EngineStopEffects, nullptr, &upstreamLoaded};
  if (!WatchDllLoads(&watch)) {
    reason = InitReason::Unreadable;
    LOG("QuestLHSync embedded: not initialised: DLL-load notification unavailable");
    return;
  }
  if (ExternalLoaded()) return;
  EngineInit(ctx);
  started = true;
  if (ExternalLoaded()) return;
  LOG("QuestLHSync embedded: initialised");
}
void Cleanup() {
  reason = InitReason::Stopped;
  if (started) EngineCleanup();
}
void RunFrame() {
  if (ExternalLoaded()) { if (started) EngineEnabled(false); return; }
  if (started && reason == InitReason::Running) EngineRunFrame();
}
void EngineEnabled(bool on) {
  std::lock_guard<std::recursive_mutex> l(EngineMutex());
  const auto effects = EngineEffectSettings();
  const bool wanted = alignment::CameraEffectsEnabled(on, effects.off, CurrentOwner());
  externalFence.CommitIfRunning([&] {
    EngineSetEffects(alignment::GravityEnabled(effects.gravity, effects.off), wanted && effects.steady);
  });
}
// The whole camera pass for one pose, under the engine's lock, so its worker can't change the alignment halfway.
// The result is written inside the fence, so not once another driver has loaded.
static alignment::Owner EnginePose(uint32_t id, vr::DriverPose_t &p) {
  std::lock_guard<std::recursive_mutex> l(EngineMutex());
  if (ExternalLoaded()) { EngineEnabled(false); return alignment::Owner::External; }
  if (RestartRequired()) return CurrentOwner();
  // Feed raw samples even while searching; only the owner may publish a changed pose.
  auto candidate = p;
  bool changed = EngineApply(id, candidate);
  bool owns = CurrentOwner() == alignment::Owner::Camera;
  EngineEnabled(owns);
  if (!externalFence.CommitIfRunning([&] {
    if (owns && changed) p = candidate;
  })) return alignment::Owner::External;
  return CurrentOwner();
}
alignment::Owner Pose(uint32_t id, vr::DriverPose_t& pose) {
  if (reason == InitReason::Stopped) return alignment::Owner::Nobody;
  if (ExternalLoaded()) { if (started) EngineEnabled(false); return alignment::Owner::External; }
  if (started && reason == InitReason::Running) return EnginePose(id, pose);
  return CurrentOwner();
}
}
