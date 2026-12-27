// IMU provider: opens the IMU sources (core/gravity/imu.h) of lighthouse controllers and trackers and supplies their
// factory calibration.
#pragma once
#include <memory>
#include <string>

#include "core/gravity/imu.h"
#include "service/host.h"

namespace lhsync {

class ImuProvider {
 public:
  virtual ~ImuProvider() = default;
  // The key of the source that carries this device's samples; "" when this provider has none for the device.
  virtual std::string SourceFor(const HostDevice &device) = 0;
  // Opens the source of a key SourceFor returned. nullptr: it cannot be opened now; the service asks again after 5 s.
  virtual std::unique_ptr<ImuSource> Open(const std::string &key) = 0;
  // The calibration of the device with this serial. false: this provider has none.
  virtual bool Calibration(const std::string &serial, const std::string &key, ImuCalibration *out) = 0;
};

// Doorman dongles (USB 6767:0727), read through platform/hid.h (input reports only).
std::unique_ptr<ImuProvider> MakeDoormanProvider();

// Receivers with USB vendor id 28de, read through platform/hid.h (input reports only).
std::unique_ptr<ImuProvider> MakeValveReceiverProvider();

// Calibration from lighthouse/<serial>/config.json under config_dir (SteamVR's config folder; "" for
// platform::SteamVrConfigDir()).
std::unique_ptr<ImuProvider> MakeDeviceConfigProvider(const std::string &config_dir = "");

// Calibration from the files <serial>.json in dir (openhouse's preinit folder).
std::unique_ptr<ImuProvider> MakeDeviceFileProvider(const std::string &dir);

}  // namespace lhsync
