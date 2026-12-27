// device_config: IMU calibration from lighthouse/<serial>/config.json under SteamVR's config folder.
#include <cctype>

#include "core/util/files.h"
#include "platform/paths.h"
#include "service/imu/imu_provider.h"

namespace lhsync {

namespace {

// false for a serial that is empty, ".", ".." or holds a path separator.
bool UsableSerial(const std::string &s) {
  if (s.empty() || s == "." || s == "..") return false;
  for (char c : s)
    if (c == '/' || c == '\\' || c == ':' || c == '\0') return false;
  return true;
}

class DeviceConfigProvider : public ImuProvider {
 public:
  explicit DeviceConfigProvider(std::string dir, bool flat = false) : dir_(std::move(dir)), flat_(flat) {}

  std::string SourceFor(const HostDevice &) override { return ""; }
  std::unique_ptr<ImuSource> Open(const std::string &) override { return nullptr; }

  bool Calibration(const std::string &serial, const std::string &, ImuCalibration *out) override {
    if (!out || !UsableSerial(serial)) return false;
    std::string dir = dir_.empty() ? platform::SteamVrConfigDir() : dir_;
    if (dir.empty()) return false;
    std::string lower = serial;
    for (char &c : lower) c = (char)std::tolower((unsigned char)c);
#ifdef _WIN32
    const char sep = '\\';
#else
    const char sep = '/';
#endif
    if (dir.back() != '/' && dir.back() != '\\') dir += sep;
    std::string text;
    if (flat_ ? !ReadFile(dir + serial + ".json", text) && !ReadFile(dir + lower + ".json", text)
              : !ReadFile(dir + "lighthouse" + sep + lower + sep + "config.json", text))
      return false;
    ImuCalibration c;
    if (!ParseImuCalibration(text, &c)) return false;
    *out = c;
    return true;
  }

 private:
  std::string dir_;
  bool flat_;
};

}  // namespace

std::unique_ptr<ImuProvider> MakeDeviceConfigProvider(const std::string &config_dir) {
  return std::make_unique<DeviceConfigProvider>(config_dir);
}

std::unique_ptr<ImuProvider> MakeDeviceFileProvider(const std::string &dir) {
  return std::make_unique<DeviceConfigProvider>(dir, true);
}

}  // namespace lhsync
