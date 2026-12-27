// SPDX-License-Identifier: AGPL-3.0-only
#pragma once
#include "QuestLHSyncEmbedded.h"
#include "hosts/steamvr/devices.h"
#include "hosts/steamvr/steamvr_stations.h"
#include "hosts/steamvr/transform_slot.h"
#include "service/service.h"
#include <atomic>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <vector>
namespace qlhs {
// Whether the cameras may be used with SteamVR's headset. The same rule as QuestLHSync's: LHSync itself would link to
// any headset module that answers, so also to a Frame lying awake next to a wired headset.
enum class HeadsetFit { Unread, Supported, Unsupported, Wired };
struct HeadsetStrings {
  std::string system, actualSystem, model, renderModel, serial, manufacturer;
};
HeadsetFit FitHeadset(const HeadsetStrings&, bool anyHmd);

// From SteamVR's settings. All but anyHmd are only used until LHSync has a settings file of its own.
struct LHSyncSettings {
  std::vector<std::string> hosts;
  bool gravity = true, record = false, anyHmd = false;
};

// LHSync's service, with SpaceSwitch as its host. LHSync's own SteamVR host hooks the poses itself; here the camera
// adapter hands them over, so that there is one hook and one owner.
//
// Threads: AlignPose comes from SteamVR's pose threads with Mutex() held, RunFrame from its main thread, and the Host
// functions from the service's worker, which never takes Mutex().
class LHSyncCameras : private lhsync::Host {
public:
  // blocked: another driver aligns, or the engine is bound to another headset. The link is dropped meanwhile.
  LHSyncCameras(lhsync::DeviceProps& props, std::function<bool()> blocked, std::function<void(const std::string&)> log);
  ~LHSyncCameras() override { Shutdown(); }
  // options.data_dir has to be set.
  bool Run(const lhsync::ServiceOptions& options, const LHSyncSettings& settings, std::string* error);
  void Shutdown();
  void RunFrame();
  // Feeds the raw pose to LHSync, then aligns or hides the device. True if it changed the pose.
  bool AlignPose(uint32_t id, vr::DriverPose_t& pose);
  CameraState State() const;
  bool Off() const { return stopped_ || fit_ == HeadsetFit::Wired; }
  // As EngineBoundHeadset. An unsupported headset isn't bound: Steam Link shows a placeholder before the real one.
  bool BoundHeadset(std::string& serial) const;
  std::recursive_mutex& Mutex() { return mutex_; }

private:
  const char* name() const override { return "spaceswitch"; }
  const char* title() const override { return "SpaceSwitch"; }
  lhsync::HmdInfo Hmd() override;
  std::vector<lhsync::HostDevice> Devices() override { return devices_.Tracked(); }
  bool Start(lhsync::HostPoseSink* sink, std::string* error) override;
  void Stop() override;
  bool Stations(lhsync::StationSnapshot& out) override { return stations_.Snapshot(devices_, out); }
  void Apply(const lhsync::Transform& x, bool hideUnplaced) override;
  std::vector<std::string> Warnings() override { return {}; }
  lhsync::HostStats Stats() override { return {}; }

  void ReadHeadset();

  lhsync::DeviceProps& props_;
  std::function<bool()> blocked_;
  std::function<void(const std::string&)> log_;
  bool anyHmd_ = false;
  unsigned frame_ = 0;
  std::recursive_mutex mutex_;
  lhsync::Devices devices_;
  lhsync::SteamVrStations stations_;
  lhsync::TransformSlot slot_;
  std::atomic<lhsync::HostPoseSink*> sink_{nullptr};
  std::atomic<HeadsetFit> fit_{HeadsetFit::Unread};
  std::atomic<bool> running_{false}, stopped_{false};
  std::atomic<bool> connected_{false}, aligned_{false};
  double unplacedSince_ = -1;  // the first pose hidden since the last alignment; under mutex_
  mutable std::mutex boundMutex_;
  std::string bound_;
  std::unique_ptr<lhsync::Service> service_;
};
}
