// USB HID devices: enumeration by vendor id and read-only input report reads.
#pragma once
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace lhsync {
namespace platform {

struct HidDeviceInfo {
  std::string path;    // OS device path, the argument of HidReader::Open
  uint16_t vendor_id = 0;
  uint16_t product_id = 0;
  std::string serial;  // USB serial number string, UTF-8; "" when the device gives none
};

bool HidSupported();

// HID interfaces present whose USB vendor id is vendor_id.
std::vector<HidDeviceInfo> HidEnumerate(uint16_t vendor_id);

// Linux only. Parses the text of a hidraw node's device/uevent file (HID_ID=<bus>:<vendor>:<product> in hex,
// HID_UNIQ=<serial>).
bool ParseHidUevent(const std::string &text, uint16_t *vendor_id, uint16_t *product_id, std::string *serial);

class HidReader {
 public:
  HidReader() = default;
  ~HidReader();  // Close()
  HidReader(const HidReader &) = delete;
  HidReader &operator=(const HidReader &) = delete;

  // Opens the device read-only. false: *error holds the reason.
  bool Open(const std::string &path, std::string *error = nullptr);
  // One input report, report id byte first, truncated to size: > 0 bytes, 0 timeout, -1 error or device gone.
  int Read(uint8_t *buf, size_t size, double timeout_s);
  void Close();
  bool is_open() const { return handle_ != nullptr; }

 private:
  void *handle_ = nullptr;  // Windows: device handle
  void *event_ = nullptr;   // Windows: overlapped read event
};

}  // namespace platform
}  // namespace lhsync
