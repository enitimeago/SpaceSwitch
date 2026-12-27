// PoseTap: the one interception point under SteamVR.
#pragma once
#include <cstdint>
#include <string>

#include "hosts/steamvr/openvr_sdk.h"

namespace lhsync {

class PoseTap {
 public:
  struct Sink {
    virtual ~Sink() = default;
    // Called on vrserver's pose threads. true: pose changed.
    virtual bool OnPose(uint32_t device, vr::DriverPose_t &pose) = 0;
  };

  PoseTap() = default;
  ~PoseTap();  // Remove()
  PoseTap(const PoseTap &) = delete;
  PoseTap &operator=(const PoseTap &) = delete;

  // host_interface: the IVRServerDriverHost_006 object (VRDriverContext()->GetGenericInterface).
  bool Install(void *host_interface, Sink *sink);
  // Restores the slot when it still holds the detour; otherwise the slot stays as another party set it and the detour
  // passes every call to the original unchanged.
  void Remove();
  bool installed() const;
  const std::string &reason() const { return reason_; }

  // Detour calls since the process started.
  uint64_t calls() const;
  // ns, mean duration of OnPose over 1 in 256 calls; 0 before the first measurement.
  double ns_per_call() const;

 private:
  bool owner_ = false;
  std::string reason_;
};

}  // namespace lhsync
