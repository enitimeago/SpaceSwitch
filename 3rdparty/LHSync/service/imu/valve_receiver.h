// valve_receiver: IMU sources of receivers with USB vendor id 28de.
#pragma once
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "platform/hid.h"
#include "service/imu/imu_provider.h"

namespace lhsync {

constexpr uint16_t kValveVendorId = 0x28de;
// 10 s: time after a source's reads end before its key opens again.
constexpr double kReceiverRetryS = 10.0;
// 5 s: age of the device list SourceFor answers from.
constexpr double kReceiverListS = 5.0;
// 0.2 s: timeout of one read.
constexpr double kReceiverReadS = 0.2;
// 512 bytes: report buffer.
constexpr size_t kReceiverReportBytes = 512;

// One open HID interface.
class ReceiverPort {
 public:
  virtual ~ReceiverPort() = default;
  // As platform::HidReader::Read.
  virtual int Read(uint8_t *buf, size_t size, double timeout_s) = 0;
};

// The HID access of the provider: platform/hid.h, or a fake in tests.
class ReceiverHid {
 public:
  virtual ~ReceiverHid() = default;
  virtual std::vector<platform::HidDeviceInfo> Enumerate(uint16_t vendor_id) = 0;
  // nullptr when the interface cannot be opened.
  virtual std::unique_ptr<ReceiverPort> Open(const std::string &path) = 0;
};

// ReceiverHid on platform/hid.h.
std::shared_ptr<ReceiverHid> PlatformReceiverHid();

struct ValveReceiverOptions {
  std::shared_ptr<ReceiverHid> hid;  // null: platform/hid.h
  std::function<double()> clock;     // s; null: platform::MonotonicSeconds
#ifdef _WIN32
  bool all_interfaces = false;  // read every interface with the key's serial; false: the first one found
#else
  bool all_interfaces = true;
#endif
};

std::unique_ptr<ImuProvider> MakeValveReceiverProvider(ValveReceiverOptions options);

}  // namespace lhsync
