// OpenXrSession: a headless OpenXR session with XR_MNDX_xdev_space: an instance with XR_MND_headless,
// XR_KHR_convert_timespec_time and XR_MNDX_xdev_space, a STAGE reference space, one xdev space per device that has one.
#pragma once
#include <cstdint>
#include <string>
#include <vector>

#include "hosts/monado/rigid.h"
#include "hosts/monado/xr_api.h"

namespace lhsync {
namespace monado {

struct XrDevice {
  XrXDevIdMNDX id = 0;
  std::string name, serial;
  XrSpace space = XR_NULL_HANDLE;
};

class OpenXrSession {
 public:
  explicit OpenXrSession(XrApi &api) : api_(api) {}
  ~OpenXrSession() { Close(); }
  OpenXrSession(const OpenXrSession &) = delete;
  OpenXrSession &operator=(const OpenXrSession &) = delete;

  // Instance, system (head-mounted display), session, STAGE space.
  XrResult Open(std::string *step = nullptr);
  // Destroys spaces, device list, session and instance.
  void Close();
  bool open() const { return session_ != XR_NULL_HANDLE; }
  // true between XR_SESSION_STATE_READY (xrBeginSession) and STOPPING.
  bool running() const { return running_; }
  // XrInstanceProperties::runtimeName.
  const std::string &runtime_name() const { return runtime_name_; }

  // Handles the queued events: READY begins the session, STOPPING ends it.
  bool Pump();

  // The device list.
  bool Devices(std::vector<XrDevice> *out, bool *changed);

  // Pose of space in STAGE at time t. false unless position and orientation are valid and tracked.
  bool Locate(XrSpace space, XrTime t, Rigid *out);

  // XrTime of a CLOCK_MONOTONIC time in s. 0 on failure.
  XrTime TimeAt(double monotonic_s);

 private:
  void DropDevices();

  XrApi &api_;
  XrInstance instance_ = XR_NULL_HANDLE;
  XrSystemId system_ = XR_NULL_SYSTEM_ID;
  XrSession session_ = XR_NULL_HANDLE;
  XrSpace stage_ = XR_NULL_HANDLE;
  XrXDevListMNDX list_ = XR_NULL_HANDLE;
  uint64_t generation_ = 0;
  bool running_ = false;
  std::string runtime_name_;
  std::vector<XrDevice> devices_;
};

}  // namespace monado
}  // namespace lhsync
