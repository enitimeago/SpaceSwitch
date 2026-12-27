// FakeHost: a Host driven by a script, for the service tests.
#pragma once
#include <atomic>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "core/room/station_snapshot.h"
#include "service/host.h"

namespace lhsync {
namespace fake_host {

struct PoseKey {
  double t = 0;  // s after Start
  Quat q;
  V3 p;
};

struct PosePath {
  std::string path = "none";  // "none", "still", "circle", "list"
  V3 center;                  // still: the position; circle: the centre
  Quat q;                     // still: the orientation
  double radius_m = 0.3, period_s = 4, rate_hz = 90;
  std::vector<PoseKey> poses;  // list
};

struct DeviceScript {
  HostDevice device;
  PosePath pose;
};

struct StationStep {
  double t = 0;
  bool present = true;
  std::vector<StationPose> stations;
  bool level = false;
};

struct Script {
  std::string name = "fake", title = "Fake";
  HmdInfo hmd;
  std::vector<DeviceScript> devices;
  std::vector<StationStep> stations;
  PosePath head;
  std::vector<std::string> warnings;
  int start_failures = 0;
  std::string start_error = "start refused";
  HostStats stats;
};

// false: *error holds the reason.
bool ParseScript(const std::string &json, Script *out, std::string *error);

struct ApplyCall {
  double t = 0;  // s, service clock
  Transform x;
  bool hide = false;
};

class FakeHost : public Host {
 public:
  explicit FakeHost(Script script);
  ~FakeHost() override;
  FakeHost(const FakeHost &) = delete;
  FakeHost &operator=(const FakeHost &) = delete;

  const char *name() const override { return name_.c_str(); }
  const char *title() const override { return title_.c_str(); }
  HmdInfo Hmd() override;
  std::vector<HostDevice> Devices() override;
  bool Start(HostPoseSink *sink, std::string *error) override;
  void Stop() override;
  bool Stations(StationSnapshot &out) override;
  void Apply(const Transform &x, bool hide_unplaced) override;
  std::vector<std::string> Warnings() override;
  HostStats Stats() override;
  void StartApp() override;
  bool SetInputCapture(bool on, std::string *error) override;
  void Hands(HostHand out[2]) override;

  // Test controls.
  // The hand Hands() reports while the capture is on; without the capture its inputs are absent.
  void SetHand(int hand, const HostHand &h);
  // A text: SetInputCapture(true) fails with it. "": it succeeds.
  void SetCaptureError(const std::string &error);
  void SetHmd(const HmdInfo &hmd);
  // Replaces the script's station steps by one list from now on; present false: Stations() returns false.
  void SetStations(const std::vector<StationPose> &stations, bool present);
  // Passes a pose to the sink while started; false when not started.
  bool EmitHeadPose(double t, const Quat &q, V3 p);
  bool EmitDevicePose(int device, double t, V3 p, const Quat &q);

  // Records.
  int start_calls() const { return start_calls_; }  // every Start call
  int starts() const { return starts_; }            // Start calls that returned true
  int stops() const { return stops_; }
  int start_apps() const { return start_apps_; }
  bool started() const { return started_; }
  size_t apply_count() const;
  std::vector<ApplyCall> applies() const;  // the last 4096 calls
  double first_active_apply() const;       // s, service clock; < 0: none
  int stations_calls() const { return stations_calls_; }
  int capture_starts() const { return capture_starts_; }  // SetInputCapture(true) calls that returned true
  int capture_ends() const { return capture_ends_; }      // SetInputCapture(false) calls
  bool capture() const { return capture_; }

 private:
  std::string name_, title_;
  mutable std::mutex m_;
  Script script_;
  double t0_;
  bool stations_override_ = false;
  StationStep override_;
  std::atomic<int> start_calls_{0}, starts_{0}, stops_{0}, start_apps_{0}, stations_calls_{0};
  std::atomic<int> capture_starts_{0}, capture_ends_{0};
  std::atomic<bool> started_{false}, capture_{false};
  HostHand hands_[2];
  std::string capture_error_;
  std::atomic<HostPoseSink *> sink_{nullptr};
  std::mutex sink_m_;  // held while a sink call runs
  std::thread poses_;
  std::atomic<bool> run_{false};
  std::vector<ApplyCall> applies_;
  size_t apply_count_ = 0;
  double first_active_ = -1;

  void PoseLoop(double start);
};

}  // namespace fake_host
}  // namespace lhsync
