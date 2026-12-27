// Devices: SteamVR's tracked devices as the SteamVR host sees them, read from their properties in RunFrame every 45th
// frame.
#pragma once
#include <atomic>
#include <cstdint>
#include <mutex>
#include <string>
#include <vector>

#include "core/room/station.h"
#include "service/host.h"
#include "hosts/steamvr/openvr_sdk.h"

namespace lhsync {

// Property reads of one device index. The OpenVR implementation reads vr::VRProperties(); tests supply fakes.
class DeviceProps {
 public:
  virtual ~DeviceProps() = default;
  // true when the index has a property container.
  virtual bool Exists(uint32_t index) = 0;
  // "" when the property is absent.
  virtual std::string String(uint32_t index, vr::ETrackedDeviceProperty prop) = 0;
  // false when the property is absent.
  virtual bool Int32(uint32_t index, vr::ETrackedDeviceProperty prop, int32_t *out) = 0;
  virtual bool Float(uint32_t index, vr::ETrackedDeviceProperty prop, float *out) = 0;
  virtual bool Bool(uint32_t index, vr::ETrackedDeviceProperty prop, bool *out) = 0;
  // The property container of the index; 0 when it has none.
  virtual uint64_t Container(uint32_t index) = 0;
};

// DeviceProps over vr::VRProperties().
class OpenVrDeviceProps : public DeviceProps {
 public:
  bool Exists(uint32_t index) override;
  std::string String(uint32_t index, vr::ETrackedDeviceProperty prop) override;
  bool Int32(uint32_t index, vr::ETrackedDeviceProperty prop, int32_t *out) override;
  bool Float(uint32_t index, vr::ETrackedDeviceProperty prop, float *out) override;
  bool Bool(uint32_t index, vr::ETrackedDeviceProperty prop, bool *out) override;
  uint64_t Container(uint32_t index) override;
};

enum class DeviceKind : int {
  Unknown = 0,  // not read yet: no tracking system name
  Hmd,          // the HMD: the first device of class HMD
  Station,      // tracking system "lighthouse", class TrackingReference
  Tracked,      // tracking system "lighthouse", a controller or tracker
  Other,
};


// Strings of a device, written once.
struct DeviceInfo {
  std::string serial;           // Prop_SerialNumber_String
  std::string model;            // Prop_ModelNumber_String
  std::string manufacturer;     // Prop_ManufacturerName_String
  std::string tracking_system;  // Prop_TrackingSystemName_String
  std::string actual_system;    // Prop_ActualTrackingSystemName_String
  int32_t device_class = 0;     // Prop_DeviceClass_Int32
};

// Lh1 when the model number contains "V2-X"; else Lh2.
Generation StationGeneration(const std::string &model_number);
// Mode label "1".."16" as the channel; 0 for any other label.
int StationChannel(const std::string &mode_label);

class Devices {
 public:
  static constexpr uint32_t kMax = vr::k_unMaxTrackedDeviceCount;
  static constexpr unsigned kScanEvery = 45;  // frames

  explicit Devices(DeviceProps &props);

  // RunFrame: Scan every kScanEvery-th call.
  void Frame();
  // Reads the devices of unknown kind, the stations' generation and channel, the receivers and, after
  // ReadControllers(true), of the lighthouse controllers the hand, the property container and the battery. vrserver's
  // thread.
  void Scan();

  // Any thread.
  void ReadControllers(bool on) { read_controllers_.store(on, std::memory_order_relaxed); }
  DeviceKind kind(uint32_t index) const {
    return index < kMax ? (DeviceKind)kind_[index].load(std::memory_order_acquire) : DeviceKind::Unknown;
  }
  // Valid while kind(index) is not Unknown.
  const DeviceInfo &info(uint32_t index) const { return info_[index]; }
  Generation generation(uint32_t index) const { return (Generation)generation_[index].load(std::memory_order_relaxed); }
  int channel(uint32_t index) const { return channel_[index].load(std::memory_order_relaxed); }
  std::string receiver(uint32_t index) const;
  // The hand a lighthouse controller reports: 0 left, 1 right; -1 for none, for any other device and before it is read.
  int hand_of(uint32_t index) const;
  // Of a lighthouse controller: its property container (0 before it is read), battery level (0 .. 1; -1 unknown) and
  // charging state.
  uint64_t container(uint32_t index) const { return container_[index].load(std::memory_order_acquire); }
  float battery(uint32_t index) const { return battery_[index].load(std::memory_order_relaxed); }
  bool charging(uint32_t index) const { return charging_[index].load(std::memory_order_relaxed); }
  // Index of the HMD; -1 before it is read.
  int hmd_index() const { return hmd_.load(std::memory_order_acquire); }

  HmdInfo Hmd() const;
  // The lighthouse controllers and trackers.
  std::vector<HostDevice> Tracked() const;

 private:
  void Classify(uint32_t index);
  void ReadStation(uint32_t index);
  void ReadReceiver(uint32_t index);
  void ReadController(uint32_t index);

  DeviceProps &props_;
  unsigned frame_ = 0;
  std::atomic<int> kind_[kMax] = {};
  std::atomic<int> generation_[kMax] = {};
  std::atomic<int> channel_[kMax] = {};
  std::atomic<int> hmd_{-1};
  std::atomic<bool> read_controllers_{false};  // Scan reads the lighthouse controllers' hand, container and battery
  std::atomic<int> role_[kMax] = {};          // vr::ETrackedControllerRole of a lighthouse controller
  std::atomic<uint64_t> container_[kMax] = {};
  std::atomic<float> battery_[kMax];          // set to -1 by the constructor
  std::atomic<bool> charging_[kMax] = {};
  DeviceInfo info_[kMax];
  mutable std::mutex receiver_m_;
  std::string receiver_[kMax];
};

}  // namespace lhsync
