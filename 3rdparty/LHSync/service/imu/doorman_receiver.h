// doorman_receiver: IMU sources of devices on Doorman dongles (USB 6767:0727).
#pragma once
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <string>

#include "service/imu/imu_provider.h"
#include "service/imu/valve_receiver.h"

namespace lhsync {

constexpr uint16_t kDoormanVendorId = 0x6767;
constexpr uint16_t kDoormanProductId = 0x0727;
// "OHDG-": prefix of a Doorman receiver name.
constexpr const char *kDoormanReceiverPrefix = "OHDG-";
// 10 s: time after a reader's read error before the dongle's keys open again.
constexpr double kDoormanRetryS = 10.0;
// 5 s: age of the device list SourceFor answers from.
constexpr double kDoormanListS = 5.0;
// 0.05 s: timeout of one read of an interface; each interface is read on its own thread.
constexpr double kDoormanReadS = 0.05;
// 512 bytes: report buffer.
constexpr size_t kDoormanReportBytes = 512;

struct DoormanOptions {
  std::shared_ptr<ReceiverHid> hid;  // null: platform/hid.h
  std::function<double()> clock;     // s; null: platform::MonotonicSeconds
#ifdef _WIN32
  bool report_id_byte = true;  // a read returns the report id byte 0x00 before the report
#else
  bool report_id_byte = false;
#endif
};

// Splits a Doorman receiver name.
bool ParseDoormanReceiver(const std::string &name, std::string *usb_serial, int *slot);

std::unique_ptr<ImuProvider> MakeDoormanProvider(DoormanOptions options);

}  // namespace lhsync
