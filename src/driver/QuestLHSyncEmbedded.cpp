// SPDX-License-Identifier: AGPL-3.0-only
#include <windows.h>
#include <shlobj.h>
#include "QuestLHSyncEmbedded.h"
#include "Logging.h"
#include <atomic>
#include <filesystem>
#include <fstream>
#include <sstream>
#include "QuestLHSyncInstallation.h"

namespace qlhs {
namespace {
std::atomic<InitReason> reason{InitReason::Stopped};
std::atomic<bool> started{false};
bool enabled = true;
InitReason InspectDisk() {
  PWSTR local = nullptr;
  if (FAILED(SHGetKnownFolderPath(FOLDERID_LocalAppData, 0, nullptr, &local))) return InitReason::Unreadable;
  auto path = std::filesystem::path(local) / "openvr/openvrpaths.vrpath";
  CoTaskMemFree(local);
  try { return InspectRegistration(path); }
  catch (...) { return InitReason::Unreadable; }
}
}
InitReason Reason() { return reason.load(); }
bool ExternalLoaded() {
  if (GetModuleHandleW(L"driver_questlhsync.dll")) {
    auto previous = reason.exchange(InitReason::Loaded);
    if (previous != InitReason::Loaded)
      LOG("QuestLHSync embedded: standalone DLL loaded; internal alignment and status publication stopped");
    return true;
  }
  return reason.load() == InitReason::Loaded; // Session-latched backstop.
}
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
    case InitReason::Loaded: LOG("QuestLHSync embedded: not initialised: standalone DLL loaded"); return;
    case InitReason::Unreadable: LOG("QuestLHSync embedded: not initialised: driver registration could not be inspected"); return;
    default: break;
  }
  EngineInit(ctx);
  started = true;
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
PoseResult Pose(uint32_t id, vr::DriverPose_t& pose) {
  if (reason == InitReason::Stopped) return {alignment::Owner::Nobody, false, true};
  if (ExternalLoaded()) { if (started) EngineEnabled(false); return {alignment::Owner::External, false, true}; }
  if (started && reason == InitReason::Running) return EnginePose(id, pose);
  return {alignment::Decide({enabled}), false, true};
}
}
