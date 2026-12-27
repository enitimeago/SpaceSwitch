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
#include "service/headset_registry.h"
#include <algorithm>
#include <cmath>
#include <utility>

namespace qlhs {
namespace {
using lhsync::DeviceKind;
using lhsync::Quat;
using lhsync::V3;
using lhsync::platform::MonotonicSeconds;
using lhsync::platform::WallSeconds;

constexpr double HideFor = 20;        // s, as LHSync and QuestLHSync: then shown where SteamVR puts them
constexpr double IdentifyFor = 1;     // s to find out which headset is linked, then it is used anyway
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

bool Same(const lhsync::Transform& a, const lhsync::Transform& b) {
  return a.active == b.active && a.q.w == b.q.w && a.q.x == b.q.x && a.q.y == b.q.y && a.q.z == b.q.z &&
    a.t.x == b.t.x && a.t.y == b.t.y && a.t.z == b.t.z;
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
std::string ModelOf(const HeadsetStrings& h) {
  std::string model;
  for (const auto* text : {&h.model, &h.renderModel, &h.serial, &h.manufacturer})
    if (model.empty()) model = lhsync::ModelForHmd(Modules(), *text);
  return model;
}
const std::string& Streamer(const HeadsetStrings& h) { return h.actualSystem.empty() ? h.system : h.actualSystem; }
// Virtual Desktop calls every headset newer than the Quest Pro a Quest 3, and ALVR names the one it emulates.
bool AnyModel(const HeadsetStrings& h, const std::string& model, bool anyHmd) {
  return anyHmd || (Streamer(h) == "oculus_virtualdesktop" && model != "Quest Pro") || Streamer(h) == "alvr_server";
}
}

HeadsetFit FitHeadset(const HeadsetStrings& h, bool anyHmd) {
  if (h.system == "lighthouse") return HeadsetFit::Wired;
  const std::string model = ModelOf(h);
  if (!model.empty() || AnyModel(h, model, anyHmd)) return HeadsetFit::Supported;
  for (const char* known : {"oculus", "oculus_virtualdesktop", "vrlink", "creolecast"})
    if (Streamer(h) == known) return HeadsetFit::Unsupported;
  return HeadsetFit::Wired;
}

std::string RequiredModel(const HeadsetStrings& h, bool anyHmd) {
  const std::string model = ModelOf(h);
  return AnyModel(h, model, anyHmd) ? "" : model;
}

LHSyncCameras::LHSyncCameras(lhsync::DeviceProps& props, std::function<bool()> blocked,
                             std::function<void(const std::string&)> log)
    : props_(props), blocked_(std::move(blocked)), log_(std::move(log)), devices_(props) {}

bool LHSyncCameras::Run(const lhsync::ServiceOptions& options, const LHSyncSettings& settings, std::string* error) {
  anyHmd_ = settings.anyHmd;
  otherHeadsetRetry_ = settings.otherHeadsetRetry;
  dataDir_ = options.data_dir;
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
    requiredModel_ = RequiredModel(h, anyHmd_);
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

// Base stations report minutes apart, so also keep the poses of devices not classified yet. Only stations are used.
void LHSyncCameras::StoreStation(uint32_t id, const vr::DriverPose_t& pose, V3 p, const Quat& q) {
  const auto kind = devices_.kind(id);
  if (kind != DeviceKind::Station && kind != DeviceKind::Unknown) return;
  if (pose.poseIsValid && pose.result == vr::TrackingResult_Running_OK && pose.deviceIsConnected && lhsync::PlausiblePose(p, q))
    stations_.Store(id, p, q);
}

void LHSyncCameras::ObserveStation(uint32_t id, const vr::DriverPose_t& pose) {
  if (Off() || id >= vr::k_unMaxTrackedDeviceCount) return;
  V3 p;
  Quat q;
  RawPose(pose, p, q);
  StoreStation(id, pose, p, q);
}

void LHSyncCameras::StoreRawPoses(const vr::TrackedDevicePose_t* poses, uint32_t count) {
  std::lock_guard<std::recursive_mutex> l(mutex_);
  stations_.StoreRaw(poses, count);
}

bool LHSyncCameras::AlignPose(uint32_t id, vr::DriverPose_t& pose) {
  if (Off() || id >= vr::k_unMaxTrackedDeviceCount) return false;
  const auto kind = devices_.kind(id);
  if (kind == DeviceKind::Other) return false;
  const bool tracking = pose.poseIsValid && pose.result == vr::TrackingResult_Running_OK;
  auto* const sink = usable_ ? sink_.load() : nullptr;
  const double now = MonotonicSeconds();
  V3 p;
  Quat q;
  RawPose(pose, p, q);
  const bool finite = std::isfinite(p.x + p.y + p.z);

  if (kind == DeviceKind::Hmd) {
    if (sink && finite && pose.poseIsValid) sink->OnHeadPose(now + pose.poseTimeOffset, q, p);
    return false;
  }
  StoreStation(id, pose, p, q);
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
  auto hmd = devices_.Hmd();
  // The same after another headset answered, for a while: the one in use may have cameras that answer by then. The rest
  // stays, as LHSync saves the headset chosen in the Camera tab for this streamer.
  if (otherHeadset_ && MonotonicSeconds() < searchAgainAt_) hmd.present = false;
  return hmd;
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

std::vector<std::string> LHSyncCameras::Warnings() {
  std::vector<std::string> warnings;
  // Goes on for the next search, in which the other headset usually answers again.
  if (otherHeadset_ && MonotonicSeconds() < searchAgainAt_ + 10) warnings.push_back("other_headset");
  // Not shown. Until SteamVR's headset is linked, Realign and Reset room would forget the other one's alignment.
  if (otherHeadset_ || identifying_) warnings.push_back("other_alignment");
  return warnings;
}

// LHSync prefers a headset of SteamVR's model but takes any that answers, such as a Steam Frame left awake next to a
// Quest Pro. A Host isn't told which one it is. LHSync puts it first in this file before it says it is linked.
LHSyncCameras::Linked LHSyncCameras::LinkedHeadset(int64_t since) {
  std::string required;
  {
    std::lock_guard<std::mutex> l(boundMutex_);
    required = requiredModel_;
  }
  if (required.empty()) return Linked::Ours;
  lhsync::HeadsetRegistry registry;
  registry.Load(lhsync::JoinPath(dataDir_, "headsets.json"), nullptr);
  // LHSync may be replacing the file, as it does again on the first camera frame. An older entry means it couldn't.
  if (registry.entries().empty() || registry.entries()[0].last_used < since) return Linked::Unknown;
  const std::string model = lhsync::ModelForHmd(Modules(), registry.entries()[0].model);
  if (model.empty() || model == required) return Linked::Ours;
  log_("the cameras that answered are a " + model + "'s, but SteamVR's headset is a " + required + ": not used");
  return Linked::Other;
}

// 20 times a second. hideUnplaced: linked to the headset module, as Run leaves that setting on.
void LHSyncCameras::Apply(const lhsync::Transform& x, bool hideUnplaced) {
  const auto previous = std::exchange(latest_, x);
  if (linked_ != hideUnplaced) {
    linked_ = hideUnplaced;
    if (!linked_ && identifying_ && LinkedHeadset(WallSeconds() - 10) != Linked::Ours) {
      otherHeadset_ = true;
      usable_ = false;
    }
    identifying_ = linked_;
    identifyUntil_ = MonotonicSeconds() + IdentifyFor;
    if (!linked_) unlinkedAt_ = WallSeconds();
    // LHSync reports a link just before it loads that headset's alignment, so x can still be another one's.
    if (linked_) return;
  }
  // A link can also come and go between two calls. LHSync notes the headset before it loads that one's alignment.
  if (!linked_ && usable_ && !Same(x, previous) && LinkedHeadset(unlinkedAt_) == Linked::Other) {
    otherHeadset_ = true;
    searchAgainAt_ = MonotonicSeconds() + otherHeadsetRetry_;
    usable_ = false;
  }
  if (identifying_) {
    const auto linked = LinkedHeadset(WallSeconds() - 10);
    if (linked == Linked::Unknown) {
      if (MonotonicSeconds() < identifyUntil_) return;  // all stays as it was before the link
      log_("can't tell which headset the cameras are on: used anyway");
    }
    identifying_ = false;
    otherHeadset_ = linked == Linked::Other;
    searchAgainAt_ = MonotonicSeconds() + otherHeadsetRetry_;
    usable_ = !otherHeadset_;
  }
  const bool connected = linked_ && usable_;
  // LHSync has an alignment for a headset it knows as soon as that is linked, and keeps it after the link ends.
  // It can load another headset's just before it reports that link, so without a link a new one waits for the next call.
  const auto alignment = !usable_ ? lhsync::Transform() : linked_ ? x : previous;
  // So that a pose, and whose it is, are decided on one state.
  std::lock_guard<std::recursive_mutex> l(mutex_);
  slot_.Write(alignment, connected);
  if (alignment.active) unplacedSince_ = -1;
  const bool wasConnected = connected_.exchange(connected), wasAligned = aligned_.exchange(alignment.active);
  if (wasConnected != connected) log_(connected ? "connected to the headset module" : "headset module disconnected");
  if (wasAligned != alignment.active) log_(alignment.active ? "aligned" : "alignment dropped");
}
}
