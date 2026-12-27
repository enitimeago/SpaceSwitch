// SPDX-License-Identifier: AGPL-3.0-only
#include "LHSyncCameras.h"
#include "core/engine/settings.h"
#include "core/rig/registry.h"
#include "core/util/files.h"
#include "core/util/modules.h"
#include "core/util/strings.h"
#include "core/util/version.h"
#include "platform/clock.h"
#include "platform/paths.h"
#include <algorithm>
#include <cmath>

namespace qlhs {
namespace {
using lhsync::DeviceKind;
using lhsync::Quat;
using lhsync::V3;
using lhsync::platform::MonotonicSeconds;

constexpr double HideFor = 20;        // s, as LHSync and QuestLHSync: then shown where SteamVR puts them
constexpr unsigned ReadEvery = 45;    // frames, as lhsync::Devices

Quat FromVr(const vr::HmdQuaternion_t& q) { return {q.w, q.x, q.y, q.z}; }
V3 FromVr(const double v[3]) { return {v[0], v[1], v[2]}; }
V3 Rotate(const Quat& q, V3 v) {
  const V3 u{q.x, q.y, q.z}, c = cross(u, v);
  return v + (c * q.w + cross(u, c)) * 2;
}

// The pose as OpenVR reports it: WorldFromDriver * pose * DriverFromHead.
void RawPose(const vr::DriverPose_t& pose, V3& p, Quat& q) {
  const Quat world = FromVr(pose.qWorldFromDriverRotation), device = FromVr(pose.qRotation);
  p = Rotate(world, FromVr(pose.vecPosition) + Rotate(device, FromVr(pose.vecDriverFromHeadTranslation))) +
      FromVr(pose.vecWorldFromDriverTranslation);
  q = world * device * FromVr(pose.qDriverFromHeadRotation);
}

void Move(const lhsync::Transform& x, vr::DriverPose_t& pose) {
  const V3 t = Rotate(x.q, FromVr(pose.vecWorldFromDriverTranslation)) + x.t;
  const Quat q = x.q * FromVr(pose.qWorldFromDriverRotation);
  pose.qWorldFromDriverRotation = {q.w, q.x, q.y, q.z};
  pose.vecWorldFromDriverTranslation[0] = t.x;
  pose.vecWorldFromDriverTranslation[1] = t.y;
  pose.vecWorldFromDriverTranslation[2] = t.z;
}

const std::vector<lhsync::Module>& Modules() {
  static const auto modules = [] {
    size_t count = 0;
    const auto* list = lhsync::HeadsetManifests(&count);
    return lhsync::BuiltinModules(list, count, LHSYNC_VERSION);
  }();
  return modules;
}
}

HeadsetFit FitHeadset(const HeadsetStrings& h, bool anyHmd) {
  if (h.system == "lighthouse") return HeadsetFit::Wired;
  std::string model;
  for (const auto* text : {&h.model, &h.renderModel, &h.serial, &h.manufacturer})
    if (model.empty()) model = lhsync::ModelForHmd(Modules(), *text);
  const std::string& streamer = h.actualSystem.empty() ? h.system : h.actualSystem;
  // Virtual Desktop calls every headset newer than the Quest Pro a Quest 3, and ALVR names the one it emulates.
  const bool any = anyHmd || (streamer == "oculus_virtualdesktop" && model != "Quest Pro") || streamer == "alvr_server";
  if (!model.empty() || any) return HeadsetFit::Supported;
  for (const char* known : {"oculus", "oculus_virtualdesktop", "vrlink", "creolecast"})
    if (streamer == known) return HeadsetFit::Unsupported;
  return HeadsetFit::Wired;
}

LHSyncCameras::LHSyncCameras(lhsync::DeviceProps& props, std::function<bool()> blocked,
                             std::function<void(const std::string&)> log)
    : props_(props), blocked_(std::move(blocked)), log_(std::move(log)), devices_(props) {}

bool LHSyncCameras::Run(const lhsync::ServiceOptions& options, const LHSyncSettings& settings, std::string* error) {
  anyHmd_ = settings.anyHmd;
  // LHSync keeps its settings in this file, and the Camera tab changes them. SteamVR's are only for a first start.
  lhsync::Settings file;
  if (!lhsync::FileExists(lhsync::JoinPath(options.data_dir, "settings.json")) ||
      !lhsync::LoadSettings(options.data_dir, file, nullptr)) {
    file.hosts = settings.hosts;
    file.level_with_imu = settings.gravity;
    file.record_sessions = settings.record;
  }
  // Whether the cameras run is SpaceSwitch's choice, Apply relies on hide_unplaced, and the rest is for LHSync's app.
  file.enabled = file.hide_unplaced = true;
  file.show_window_on_start = file.check_updates = file.controller_relay = false;
  if (!lhsync::platform::CreateDirs(options.data_dir) || !lhsync::SaveSettings(options.data_dir, file, nullptr)) {
    if (error) *error = "can't write to " + options.data_dir;
    return false;
  }
  service_ = std::make_unique<lhsync::Service>(static_cast<lhsync::Host&>(*this), options);
  if (!service_->Start(error)) { service_.reset(); return false; }
  running_ = true;
  return true;
}

void LHSyncCameras::Shutdown() {
  stopped_ = true;
  // Without mutex_: this waits for the worker.
  if (service_) service_->Stop();
  service_.reset();
  running_ = false;
}

void LHSyncCameras::ReadHeadset() {
  if (!props_.Exists(0)) return;
  int32_t deviceClass = 0;
  HeadsetStrings h;
  h.system = props_.String(0, vr::Prop_TrackingSystemName_String);
  h.serial = props_.String(0, vr::Prop_SerialNumber_String);
  h.model = props_.String(0, vr::Prop_ModelNumber_String);
  // The verdict on a wired headset is final, so wait until it has all its names.
  if (h.system.empty() || h.serial.empty() || h.model.empty() ||
      !props_.Int32(0, vr::Prop_DeviceClass_Int32, &deviceClass) || deviceClass != vr::TrackedDeviceClass_HMD) return;
  h.actualSystem = props_.String(0, vr::Prop_ActualTrackingSystemName_String);
  h.renderModel = props_.String(0, vr::Prop_RenderModelName_String);
  h.manufacturer = props_.String(0, vr::Prop_ManufacturerName_String);
  const auto fit = FitHeadset(h, anyHmd_);
  if (fit == fit_) return;
  const char* verdict = fit == HeadsetFit::Supported ? "cameras can be used"
    : fit == HeadsetFit::Wired ? "a wired headset, cameras are off" : "not a headset the cameras support";
  log_("headset " + h.model + " via " + (h.actualSystem.empty() ? h.system : h.actualSystem) + ": " + verdict);
  if (fit != HeadsetFit::Unsupported) {
    std::lock_guard<std::mutex> l(boundMutex_);
    bound_ = h.serial;
  }
  fit_ = fit;
}

void LHSyncCameras::RunFrame() {
  if (Off()) return;
  if (fit_ != HeadsetFit::Supported && frame_++ % ReadEvery == 0) ReadHeadset();
  // Not before: it classifies each device once, and would take a placeholder for the headset.
  if (fit_ == HeadsetFit::Supported) devices_.Frame();
}

bool LHSyncCameras::BoundHeadset(std::string& serial) const {
  std::lock_guard<std::mutex> l(boundMutex_);
  serial = bound_;
  return fit_ == HeadsetFit::Supported || fit_ == HeadsetFit::Wired;
}

CameraState LHSyncCameras::State() const {
  using alignment::CameraAvailability;
  if (!running_) return {};
  const bool connected = connected_, aligned = aligned_;
  const auto fit = fit_.load();
  return {true, connected, connected && !aligned, aligned && !Off(),
          fit == HeadsetFit::Wired ? CameraAvailability::WiredHeadset
          : fit == HeadsetFit::Unsupported ? CameraAvailability::UnsupportedHeadset : CameraAvailability::Available};
}

bool LHSyncCameras::AlignPose(uint32_t id, vr::DriverPose_t& pose) {
  if (Off() || id >= vr::k_unMaxTrackedDeviceCount) return false;
  const auto kind = devices_.kind(id);
  if (kind == DeviceKind::Other) return false;
  const bool tracking = pose.poseIsValid && pose.result == vr::TrackingResult_Running_OK;
  auto* const sink = sink_.load();
  const double now = MonotonicSeconds();
  V3 p;
  Quat q;
  RawPose(pose, p, q);
  const bool finite = std::isfinite(p.x + p.y + p.z);

  if (kind == DeviceKind::Hmd) {
    if (sink && finite && pose.poseIsValid) sink->OnHeadPose(now + pose.poseTimeOffset, q, p);
    return false;
  }
  // Base stations report minutes apart, so also keep the poses of devices not classified yet. Only stations are used.
  if (kind != DeviceKind::Tracked && tracking && pose.deviceIsConnected && lhsync::PlausiblePose(p, q))
    stations_.Store(id, p, q);
  if (kind == DeviceKind::Unknown) return false;
  if (kind == DeviceKind::Tracked && sink && finite && tracking)
    sink->OnDevicePose(static_cast<int>(id), now + pose.poseTimeOffset, p, q);

  const auto alignment = slot_.Read();
  if (alignment.x.active) {
    unplacedSince_ = -1;
    Move(alignment.x, pose);
    return true;
  }
  if (!alignment.hide || kind == DeviceKind::Station) return false;
  if (unplacedSince_ < 0) unplacedSince_ = now;
  if (now - unplacedSince_ > HideFor) return false;
  pose.poseIsValid = false;
  pose.result = vr::TrackingResult_Running_OutOfRange;
  return true;
}

lhsync::HmdInfo LHSyncCameras::Hmd() {
  // Without a headset LHSync searches for none, and drops the link it has.
  if (Off() || fit_ != HeadsetFit::Supported || blocked_()) return {};
  return devices_.Hmd();
}

bool LHSyncCameras::Start(lhsync::HostPoseSink* sink, std::string*) {
  sink_ = sink;
  return true;
}

void LHSyncCameras::Stop() {
  // Waits for a pose that is being handed over.
  std::lock_guard<std::recursive_mutex> l(mutex_);
  sink_ = nullptr;
}

// 20 times a second. hideUnplaced: linked to the headset module, as Run leaves that setting on.
void LHSyncCameras::Apply(const lhsync::Transform& x, bool hideUnplaced) {
  slot_.Write(x, hideUnplaced);
  if (connected_.exchange(hideUnplaced) != hideUnplaced)
    log_(hideUnplaced ? "connected to the headset module" : "headset module disconnected");
  if (aligned_.exchange(x.active) != x.active) log_(x.active ? "aligned" : "alignment dropped");
}
}
