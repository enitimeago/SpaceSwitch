// The status message of the control protocol from its parts.
#pragma once
#include <map>
#include <string>
#include <vector>

#include "core/engine/settings.h"
#include "core/engine/status.h"
#include "service/headset_link.h"
#include "service/host.h"

namespace lhsync {

struct StatusInput {
  double t = 0;              // s, service clock
  std::string state;         // the state of the page
  std::vector<std::string> warnings;
  HmdInfo hmd;
  LinkStatus link;
  std::string ships;         // version of the headset part the connected headset's module installs; "" without one
  int default_tcp_port = kLinkTcpPort;
  EngineStatus engine;
  std::string lighthouse_driver;                 // a station source's name, or the host's name
  std::map<std::string, std::string> serial_of;  // station device id -> serial number
  std::vector<std::string> uncalibrated;         // serial numbers of devices with an IMU source and no calibration
  HostStats host_stats;
  bool recording = false;
  std::string recording_path;  // as printed (platform::LogPath)
  bool relay_capture = false;  // the host captures the hand controllers' inputs
  std::string relay_error;     // reason the host captures nothing; "" when it captures or was not asked
  int relay_hands = 0;         // hands the headset part holds
  Settings settings;
};

// One JSON line, {"type":"status",...}.
std::string StatusJson(const StatusInput &in, bool for_file);

}  // namespace lhsync
