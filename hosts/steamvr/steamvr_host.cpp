#include "hosts/steamvr/steamvr_host.h"

#ifdef _WIN32
#include <windows.h>
#else
#include <link.h>

#include <cstring>
#include <string>
#endif

#include <algorithm>
#include <cmath>

#include "core/link/protocol.h"
#include "platform/clock.h"

namespace lhsync {

namespace {

// q * v * conj(q) for a unit q: v + 2w(u x v) + 2 u x (u x v), u = (q.x, q.y, q.z).
V3 Rotate(const Quat &q, V3 v) {
  V3 u{q.x, q.y, q.z};
  V3 c = cross(u, v);
  V3 d = cross(u, c);
  return V3{v.x + 2 * (q.w * c.x + d.x), v.y + 2 * (q.w * c.y + d.y), v.z + 2 * (q.w * c.z + d.z)};
}

Quat FromVr(const vr::HmdQuaternion_t &q) { return Quat{q.w, q.x, q.y, q.z}; }
V3 FromVr(const double v[3]) { return V3{v[0], v[1], v[2]}; }
bool Finite(V3 v) { return std::isfinite(v.x + v.y + v.z); }

}  // namespace

// ---------------------------------------------------------------------------------------------------- OpenVrRuntime

void *OpenVrRuntime::ServerDriverHost() {
  auto *ctx = vr::VRDriverContext();
  if (!ctx) return nullptr;
  vr::EVRInitError err = vr::VRInitError_None;
  void *h = ctx->GetGenericInterface(vr::IVRServerDriverHost_Version, &err);
  return err == vr::VRInitError_None ? h : nullptr;
}

bool OpenVrRuntime::RawPoses(vr::TrackedDevicePose_t *out, uint32_t count) {
  auto *h = (vr::IVRServerDriverHost *)ServerDriverHost();
  if (!h) return false;
  h->GetRawTrackedDevicePoses(0, out, count);
  return true;
}

double OpenVrRuntime::Now() { return platform::MonotonicSeconds(); }

bool OpenVrRuntime::EnableMultipleDrivers() {
  auto *s = vr::VRSettings();
  if (!s) return false;
  vr::EVRSettingsError e = vr::VRSettingsError_None;
  bool on = s->GetBool(vr::k_pch_SteamVR_Section, vr::k_pch_SteamVR_ActivateMultipleDrivers_Bool, &e);
  if (e == vr::VRSettingsError_None && on) return false;
  s->SetBool(vr::k_pch_SteamVR_Section, vr::k_pch_SteamVR_ActivateMultipleDrivers_Bool, true, &e);
  return e == vr::VRSettingsError_None;
}

int OpenVrRuntime::DriverInputs(void *out[InputTap::kMaxObjects], std::string *error) {
  auto *ctx = vr::VRDriverContext();
  if (!ctx) {
    *error = "no driver context";
    return 0;
  }
  auto get = [ctx](const char *version) -> void * {
    vr::EVRInitError err = vr::VRInitError_None;
    void *p = ctx->GetGenericInterface(version, &err);
    return err == vr::VRInitError_None ? p : nullptr;
  };
  if (get("IVRDriverInput_006")) {
    *error = "SteamVR has IVRDriverInput_006; the input tap reads IVRDriverInput_005 and IVRDriverInput_004";
    return 0;
  }
  int n = 0;
  for (const char *version : {"IVRDriverInput_005", "IVRDriverInput_004"})
    if (void *p = get(version)) out[n++] = p;
  if (n == 0) *error = "no IVRDriverInput_005 or IVRDriverInput_004 interface";
  return n;
}

#ifdef _WIN32
bool OpenVrRuntime::ModuleLoaded(const char *file_name) { return GetModuleHandleA(file_name) != nullptr; }
#else
namespace {
struct ModuleQuery {
  std::string name;
  bool found = false;
};

int MatchModule(dl_phdr_info *info, size_t, void *data) {
  auto *q = static_cast<ModuleQuery *>(data);
  const char *path = info->dlpi_name;
  if (!path || !*path) return 0;
  const char *base = std::strrchr(path, '/');
  base = base ? base + 1 : path;
  if (q->name == base) {
    q->found = true;
    return 1;
  }
  return 0;
}
}  // namespace

// file_name with the suffix ".dll" matches the file of the same stem with the suffix ".so".
bool OpenVrRuntime::ModuleLoaded(const char *file_name) {
  if (!file_name || !*file_name) return false;
  ModuleQuery q;
  q.name = file_name;
  if (q.name.size() > 4 && q.name.compare(q.name.size() - 4, 4, ".dll") == 0)
    q.name = q.name.substr(0, q.name.size() - 4) + ".so";
  dl_iterate_phdr(&MatchModule, &q);
  return q.found;
}
#endif

// ---------------------------------------------------------------------------------------------------- pose arithmetic

void RawPose(const vr::DriverPose_t &pose, V3 *p, Quat *q) {
  V3 head = Rotate(FromVr(pose.qRotation), FromVr(pose.vecDriverFromHeadTranslation));
  V3 local = FromVr(pose.vecPosition) + head;
  *p = Rotate(FromVr(pose.qWorldFromDriverRotation), local) + FromVr(pose.vecWorldFromDriverTranslation);
  *q = FromVr(pose.qWorldFromDriverRotation) * FromVr(pose.qRotation) * FromVr(pose.qDriverFromHeadRotation);
}

void PrependTransform(const Transform &x, vr::DriverPose_t &pose) {
  V3 t = Rotate(x.q, FromVr(pose.vecWorldFromDriverTranslation)) + x.t;
  Quat q = x.q * FromVr(pose.qWorldFromDriverRotation);
  pose.qWorldFromDriverRotation = vr::HmdQuaternion_t{q.w, q.x, q.y, q.z};
  pose.vecWorldFromDriverTranslation[0] = t.x;
  pose.vecWorldFromDriverTranslation[1] = t.y;
  pose.vecWorldFromDriverTranslation[2] = t.z;
}

// ---------------------------------------------------------------------------------------------------- SteamVrHost

SteamVrHost::SteamVrHost(lhsync::Devices &devices, SteamVrRuntime &runtime, EventSink *events)
    : devices_(devices), runtime_(runtime), events_(events) {
  for (auto &t : pose_at_) t.store(-1e18, std::memory_order_relaxed);
  for (auto &d : hand_device_) d.store(-1, std::memory_order_relaxed);
}

SteamVrHost::~SteamVrHost() { Stop(); }

void SteamVrHost::Init() {
  if (runtime_.EnableMultipleDrivers()) {
    Emit("steamvr.setting_changed", {FStr("key", "steamvr.activateMultipleDrivers"), FStr("value", "true")});
    AddWarning("restart_steamvr");
  }
  CheckSpaceCalibrator();
}

void SteamVrHost::CheckSpaceCalibrator() {
  if (runtime_.ModuleLoaded(kSpaceCalibratorModule)) AddWarning("space_calibrator_loaded");
}

HmdInfo SteamVrHost::Hmd() { return devices_.Hmd(); }

std::vector<HostDevice> SteamVrHost::Devices() { return devices_.Tracked(); }

bool SteamVrHost::Start(HostPoseSink *sink, std::string *error) {
  if (tap_.installed()) return true;
  CheckSpaceCalibrator();
  void *host = runtime_.ServerDriverHost();
  if (!host) {
    if (error) *error = "no IVRServerDriverHost_006 interface";
    Emit("steamvr.tap_failed", {FStr("reason", "no IVRServerDriverHost_006 interface")});
    return false;
  }
  sink_.store(sink, std::memory_order_release);
  if (!tap_.Install(host, this)) {
    sink_.store(nullptr, std::memory_order_release);
    if (error) *error = tap_.reason();
    Emit("steamvr.tap_failed", {FStr("reason", tap_.reason())});
    return false;
  }
  std::vector<vr::TrackedDevicePose_t> raw(vr::k_unMaxTrackedDeviceCount);
  int stored = 0;
  if (runtime_.RawPoses(raw.data(), vr::k_unMaxTrackedDeviceCount)) {
    stations_.StoreRaw(raw.data(), vr::k_unMaxTrackedDeviceCount);
    for (uint32_t i = 0; i < vr::k_unMaxTrackedDeviceCount; i++)
      if (raw[i].bPoseIsValid && devices_.kind(i) == DeviceKind::Station) stored++;
  }
  Emit("steamvr.tap_installed", {FInt("raw_station_poses", stored)});
  return true;
}

void SteamVrHost::Stop() {
  if (!tap_.installed()) return;
  tap_.Remove();
  sink_.store(nullptr, std::memory_order_release);
  if (tap_.reason().empty()) Emit("steamvr.tap_removed");
  else Emit("steamvr.tap_left", {FStr("reason", tap_.reason())});
}

bool SteamVrHost::Stations(StationSnapshot &out) { return stations_.Snapshot(devices_, out); }

void SteamVrHost::Apply(const Transform &x, bool hide_unplaced) {
  slot_.Write(x, hide_unplaced);
  if (x.active) first_unplaced_.store(-1, std::memory_order_relaxed);
}

std::vector<std::string> SteamVrHost::Warnings() {
  std::vector<std::string> w;
  {
    std::lock_guard<std::mutex> g(m_);
    w = warnings_;
  }
  if (capture_.load(std::memory_order_acquire)) {
    bool unread = false;
    for (int h = 0; h < 2; h++) {
      int i = HandDevice(h);
      unread = unread || (i >= 0 && !InputTap::Read(devices_.container((uint32_t)i), nullptr));
    }
    if (unread) w.push_back("relay_restart");
  }
  return w;
}

int SteamVrHost::HandDevice(int hand) {
  int kept = hand_device_[hand].load(std::memory_order_relaxed);
  if (kept >= 0 && devices_.hand_of((uint32_t)kept) == hand &&
      runtime_.Now() - pose_at_[kept].load(std::memory_order_relaxed) < kHandKeepS)
    return kept;
  int best = -1;
  double best_t = 0;
  for (uint32_t i = 0; i < lhsync::Devices::kMax; i++) {
    if (devices_.hand_of(i) != hand) continue;
    double t = pose_at_[i].load(std::memory_order_relaxed);
    if (best >= 0 && t <= best_t) continue;
    best = (int)i;
    best_t = t;
  }
  hand_device_[hand].store(best, std::memory_order_relaxed);
  return best;
}

bool SteamVrHost::SetInputCapture(bool on, std::string *error) {
  std::lock_guard<std::mutex> g(input_m_);
  if (!on) {
    if (!input_.installed()) return true;
    input_.Remove();
    capture_.store(false, std::memory_order_release);
    devices_.ReadControllers(false);
    // components and updates: what the tap read since the process started.
    std::vector<Field> read = {FInt("components", InputTap::components()),
                               FInt("updates", (int64_t)InputTap::updates())};
    if (input_.reason().empty()) {
      Emit("steamvr.input_tap_removed", read);
    } else {
      read.insert(read.begin(), FStr("reason", input_.reason()));
      Emit("steamvr.input_tap_left", read);
    }
    return true;
  }
  if (input_.installed()) return true;
  void *objects[InputTap::kMaxObjects] = {};
  std::string reason;
  int n = runtime_.DriverInputs(objects, &reason);
  if (n > 0 && !input_.Install(objects, n)) {
    reason = input_.reason();
    n = 0;
  }
  if (n <= 0) {
    if (error) *error = reason;
    return false;
  }
  devices_.ReadControllers(true);
  capture_.store(true, std::memory_order_release);
  Emit("steamvr.input_tap_installed", {FInt("interfaces", n), FInt("components", InputTap::components())});
  return true;
}

void SteamVrHost::Hands(HostHand out[2]) {
  out[0] = out[1] = HostHand();
  if (!capture_.load(std::memory_order_acquire)) return;
  std::lock_guard<std::mutex> g(input_m_);
  double now = runtime_.Now();
  for (int h = 0; h < 2; h++) {
    int i = HandDevice(h);
    if (i < 0) continue;
    HostHand &o = out[h];
    o.device = i;
    InputTap::Values v;
    if (!InputTap::Read(devices_.container((uint32_t)i), &v)) continue;
    o.inputs = true;
    auto on = [&v](InputTap::Field f) { return v.v[f] >= 0.5f; };
    float force = v.v[InputTap::kTrackpadForce];
    if (!pad_down_[h]) {
      if (force >= kPadDown) {
        pad_down_[h] = true;
        pad_since_[h] = now;
      }
    } else if (force <= kPadUp && now - pad_since_[h] > kPadHoldS) {
      pad_down_[h] = false;
    }
    if (on(InputTap::kSystemClick)) o.buttons |= kRelaySystem;
    if (on(InputTap::kAClick)) o.buttons |= kRelayA;
    if (on(InputTap::kBClick)) o.buttons |= kRelayB;
    if (on(InputTap::kThumbstickClick)) o.buttons |= kRelayThumbstick;
    if (pad_down_[h] || on(InputTap::kTrackpadClick)) o.buttons |= kRelayTrackpad;
    if (on(InputTap::kTriggerClick)) o.buttons |= kRelayTrigger;
    if (on(InputTap::kTrackpadTouch)) o.buttons |= kRelayTrackpadTouch;
    if (devices_.charging((uint32_t)i)) o.buttons |= kRelayCharging;
    o.trigger = v.v[InputTap::kTriggerValue];
    o.grip = v.Has(InputTap::kGripValue) ? v.v[InputTap::kGripValue] : v.v[InputTap::kGripForce];
    o.stick_x = v.v[InputTap::kThumbstickX];
    o.stick_y = v.v[InputTap::kThumbstickY];
    o.pad_x = v.v[InputTap::kTrackpadX];
    o.pad_y = v.v[InputTap::kTrackpadY];
    o.battery = devices_.battery((uint32_t)i);
  }
}

HostStats SteamVrHost::Stats() {
  HostStats s;
  s.section = "tap";
  s.flags.push_back({"installed", tap_.installed()});
  s.numbers.push_back({"calls", (double)tap_.calls()});
  s.numbers.push_back({"hmd_poses", (double)hmd_poses_.load(std::memory_order_relaxed)});
  s.numbers.push_back({"lighthouse_poses", (double)lighthouse_poses_.load(std::memory_order_relaxed)});
  s.numbers.push_back({"moved", (double)moved_.load(std::memory_order_relaxed)});
  s.numbers.push_back({"hidden", (double)hidden_.load(std::memory_order_relaxed)});
  s.numbers.push_back({"ns_per_call", tap_.ns_per_call()});
  if (capture_.load(std::memory_order_acquire)) {
    s.flags.push_back({"input", true});
    s.numbers.push_back({"input_components", (double)InputTap::components()});
    s.numbers.push_back({"input_updates", (double)InputTap::updates()});
  }
  return s;
}

void SteamVrHost::StartApp() {
  std::string detail;
  AppLauncher::Result r = app_.Start(&detail);
  if (r == AppLauncher::Result::Done) return;
  std::vector<Field> f = {FStr("result", AppLauncher::ResultName(r))};
  if (!detail.empty()) f.push_back(FStr(r == AppLauncher::Result::Missing ? "path" : "error", detail));
  Emit("steamvr.app_start", f);
}

bool SteamVrHost::OnPose(uint32_t device, vr::DriverPose_t &pose) {
  DeviceKind kind = devices_.kind(device);
  HostPoseSink *sink = sink_.load(std::memory_order_acquire);

  // 1. HMD
  if (kind == DeviceKind::Hmd) {
    hmd_poses_.fetch_add(1, std::memory_order_relaxed);
    if (pose.poseIsValid && sink) {
      V3 p;
      Quat q;
      RawPose(pose, &p, &q);
      if (Finite(p)) sink->OnHeadPose(runtime_.Now() + pose.poseTimeOffset, q, p);
    }
    return false;
  }
  if (kind != DeviceKind::Station && kind != DeviceKind::Tracked) return false;
  lighthouse_poses_.fetch_add(1, std::memory_order_relaxed);

  // 2. Base station
  if (kind == DeviceKind::Station) {
    if (pose.poseIsValid && pose.deviceIsConnected && pose.result == vr::TrackingResult_Running_OK) {
      V3 p;
      Quat q;
      RawPose(pose, &p, &q);
      if (PlausiblePose(p, q)) stations_.Store(device, p, q);
    }
  }

  // 3. Controller or tracker
  if (kind == DeviceKind::Tracked && pose.poseIsValid && pose.result == vr::TrackingResult_Running_OK && sink) {
    V3 p;
    Quat q;
    RawPose(pose, &p, &q);
    double now = runtime_.Now();
    if (capture_.load(std::memory_order_relaxed)) pose_at_[device].store(now, std::memory_order_relaxed);
    if (Finite(p)) sink->OnDevicePose((int)device, now + pose.poseTimeOffset, p, q);
  }

  // 4. Transform or hide
  TransformSlot::Value v = slot_.Read();
  if (v.x.active) {
    PrependTransform(v.x, pose);
    moved_.fetch_add(1, std::memory_order_relaxed);
    return true;
  }
  if (!v.hide || kind == DeviceKind::Station) return false;
  double now = runtime_.Now();
  double since = first_unplaced_.load(std::memory_order_relaxed);
  if (since < 0) {
    first_unplaced_.compare_exchange_strong(since, now, std::memory_order_relaxed);
    since = first_unplaced_.load(std::memory_order_relaxed);
  }
  if (now - since > kHideFor) return false;
  pose.poseIsValid = false;
  pose.result = vr::TrackingResult_Running_OutOfRange;
  hidden_.fetch_add(1, std::memory_order_relaxed);
  return true;
}

void SteamVrHost::AddWarning(const std::string &code) {
  std::lock_guard<std::mutex> g(m_);
  if (std::find(warnings_.begin(), warnings_.end(), code) == warnings_.end()) warnings_.push_back(code);
}

void SteamVrHost::Emit(const char *code, std::vector<Field> fields) {
  if (!events_) return;
  Event e{runtime_.Now(), code, std::move(fields)};
  events_->OnEvent(e);
}

}  // namespace lhsync
