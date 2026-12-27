// SPDX-License-Identifier: AGPL-3.0-only
// The one LHSync camera engine of the driver, for the camera adapter (QuestLHSyncEmbedded.cpp).
#include <windows.h>
#include <shlobj.h>
#include "AlignmentArbiter.h"
#include "Brand.h"
#include "LHSyncCameras.h"
#include "Logging.h"
#include <filesystem>
#include <sstream>
#include <vector>

namespace qlhs {
namespace {
const char* const Section = "driver_questlhsync";

LHSyncCameras& Cameras() {
  // Never destroyed: late pose callbacks may still use it while vrserver exits.
  static auto& cameras = *new LHSyncCameras(*new lhsync::OpenVrDeviceProps,
    [] { return alignment::ExternalLoaded() || RestartRequired(); },
    [](const std::string& text) { LOG("LHSync cameras: %s", text.c_str()); });
  return cameras;
}
bool Setting(const char* key, bool otherwise) {
  auto error = vr::VRSettingsError_None;
  const bool value = vr::VRSettings()->GetBool(Section, key, &error);
  return error == vr::VRSettingsError_None ? value : otherwise;
}
std::string TextSetting(const char* key) {
  char value[512] = "";
  auto error = vr::VRSettingsError_None;
  vr::VRSettings()->GetString(Section, key, value, sizeof value, &error);
  return error == vr::VRSettingsError_None ? value : "";
}
std::string DataDir() {
  PWSTR local = nullptr;
  std::filesystem::path dir;
  if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_LocalAppData, 0, nullptr, &local)))
    dir = std::filesystem::path(local) / BRAND_APPDATA_DIR / BRAND_CAMERA_DIR;
  CoTaskMemFree(local);
  const auto utf8 = dir.u8string();
  return {utf8.begin(), utf8.end()};
}
bool Init(vr::IVRDriverContext*) {
  LHSyncSettings settings;
  settings.gravity = Setting("gravity", true);
  settings.record = Setting("record", false);
  settings.anyHmd = Setting("anyHmd", false);
  std::string hosts = TextSetting("host");
  for (char& c : hosts) if (c == ',' || c == ';') c = ' ';
  std::istringstream list(hosts);
  for (std::string host; list >> host;) settings.hosts.push_back(host);

  lhsync::ServiceOptions options;
  options.data_dir = DataDir();
  options.endpoint_name = BRAND_CAMERA_ENDPOINT;
  std::string error = "no local app data folder";
  if (options.data_dir.empty() || !Cameras().Run(options, settings, &error)) {
    LOG("LHSync cameras: not started: %s", error.c_str());
    return false;
  }
  // Base stations that reported before the pose hooks were in. Nothing has been aligned yet: the pipe isn't open.
  std::vector<vr::TrackedDevicePose_t> raw(vr::k_unMaxTrackedDeviceCount);
  if (auto* host = vr::VRServerDriverHost()) {
    host->GetRawTrackedDevicePoses(0, raw.data(), vr::k_unMaxTrackedDeviceCount);
    Cameras().StoreRawPoses(raw.data(), vr::k_unMaxTrackedDeviceCount);
  }
  return true;
}
const CameraEngine engine{
  "LHSync",
  Init,
  [] { Cameras().Shutdown(); },
  [] { Cameras().RunFrame(); },
  [] { return Cameras().State(); },
  []() -> std::recursive_mutex& { return Cameras().Mutex(); },
  [](uint32_t id, vr::DriverPose_t& pose) { return Cameras().AlignPose(id, pose); },
  // Levelling is part of LHSync's alignment, so nothing has to be switched off when another engine owns the poses.
  [] { return EffectSettings{Cameras().Off(), false, false}; },
  [](bool, bool) noexcept {},
  [](std::string& serial) { return Cameras().BoundHeadset(serial); },
  [](uint32_t id, const vr::DriverPose_t& pose) { Cameras().ObserveStation(id, pose); },
};
}
const CameraEngine& LHSyncEngine() { return engine; }
}
