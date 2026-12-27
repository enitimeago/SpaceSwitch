// Host: the VR runtime LHSync runs under, as the service sees it.
#pragma once
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

#include "core/engine/transform.h"
#include "core/math/quat.h"
#include "core/math/vec.h"
#include "core/room/station_snapshot.h"

namespace lhsync {

struct HmdInfo {
  bool present = false;             // the runtime has an HMD
  bool lighthouse_tracked = false;  // the HMD is tracked by the lighthouse system
  std::string model;                // model and manufacturer strings of the HMD, joined by a space
  std::string serial;
  std::string streamer;             // streamer id: the HMD's tracking system name ("vrlink", "oculus", "wivrn", ...)
};

// A lighthouse controller or tracker.
struct HostDevice {
  int id = 0;            // the host's index of the device; stable for the session
  std::string serial;
  std::string receiver;  // serial of the receiver the device is connected through; "" when unknown or wired
};

// A hand controller of the controller relay: a lighthouse controller that reports its hand, and its inputs.
struct HostHand {
  int device = -1;       // HostDevice::id of the hand's controller; -1: no controller reports this hand
  bool inputs = false;   // the host captured the controller's inputs; false: the fields below are 0
  uint32_t buttons = 0;  // RelayButton bits (core/link/protocol.h)
  float trigger = 0, grip = 0;     // 0 .. 1
  float stick_x = 0, stick_y = 0;  // -1 .. 1
  float pad_x = 0, pad_y = 0;      // -1 .. 1
  float battery = -1;              // 0 .. 1; -1 unknown
};

// Counters a host adds to the status message as the object "<section>": {"<name>": value, ...}.
struct HostStats {
  std::string section;                                  // "tap" (SteamVR), "origin" (Monado); "" adds nothing
  std::vector<std::pair<std::string, bool>> flags;      // "installed"
  std::vector<std::pair<std::string, double>> numbers;  // "calls", "hmd_poses", "poses_per_s", ...
};

// Receives poses. Called on the host's pose threads.
class HostPoseSink {
 public:
  virtual ~HostPoseSink() = default;
  // The HMD's pose in headset space at time t.
  virtual void OnHeadPose(double t, const Quat &q, V3 p) = 0;
  // A lighthouse controller's or tracker's pose in raw lighthouse space at time t. device: HostDevice::id.
  virtual void OnDevicePose(int device, double t, V3 p, const Quat &q) = 0;
};

class Host {
 public:
  virtual ~Host() = default;
  virtual const char *name() const = 0;  // "steamvr", "monado"
  // Label of the host on the page and in events: "SteamVR", "Monado".
  virtual const char *title() const = 0;
  virtual HmdInfo Hmd() = 0;
  virtual std::vector<HostDevice> Devices() = 0;
  // Poses flow to the sink from here on.
  virtual bool Start(HostPoseSink *sink, std::string *error) = 0;
  // Ends the pose flow and removes what Start installed. No sink call is running or starts after it returns.
  virtual void Stop() = 0;
  // The runtime's own base stations: origin Runtime, held false, settled true, epoch 0, room "".
  virtual bool Stations(StationSnapshot &out) = 0;
  // Fills in station channels and generations that s lacks.
  virtual void Complete(StationSnapshot & /*s*/) {}
  // The transform for the lighthouse devices, each worker tick (20 Hz).
  virtual void Apply(const Transform &x, bool hide_unplaced) = 0;
  // Warning codes for the status message ("restart_steamvr", "space_calibrator_loaded", "origin_offset_changed").
  virtual std::vector<std::string> Warnings() = 0;
  virtual HostStats Stats() = 0;
  // Starts the app when the host starts it (SteamVR: the app next to the driver library, with --server <pid>).
  virtual void StartApp() {}
  // Controller relay. on: the host captures the inputs of the hand controllers from here on; controllers the runtime
  // started before it have no inputs (warning "relay_restart"). off: the capture ends. false: *error holds why the host
  // captures nothing.
  virtual bool SetInputCapture(bool on, std::string *error) {
    if (on && error) *error = "the host captures no controller inputs";
    return !on;
  }
  // The hand controllers (out[0] left, out[1] right), from any thread.
  virtual void Hands(HostHand out[2]) { out[0] = out[1] = HostHand(); }
};

}  // namespace lhsync
