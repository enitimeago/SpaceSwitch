// Fakes of the SteamVR host's runtime interfaces for the unit tests.
#pragma once
#include <atomic>
#include <cstdint>
#include <map>
#include <mutex>
#include <string>
#include <vector>

#include "hosts/steamvr/devices.h"
#include "hosts/steamvr/steamvr_host.h"
#include "hosts/steamvr/openvr_sdk.h"

namespace lhsync {
namespace test {

using PoseFn = void (*)(void *self, uint32_t device, const vr::DriverPose_t &pose, uint32_t size);

// Device properties by index.
struct FakeDevice {
  std::map<int, std::string> strings;  // vr::ETrackedDeviceProperty -> value
  std::map<int, int32_t> ints;
  std::map<int, float> floats;
  std::map<int, bool> bools;
  uint64_t container = 0;  // 0: Container() gives 1000 + index
};

class FakeProps : public DeviceProps {
 public:
  std::map<uint32_t, FakeDevice> devices;

  bool Exists(uint32_t index) override { return devices.count(index) != 0; }
  std::string String(uint32_t index, vr::ETrackedDeviceProperty prop) override {
    auto d = devices.find(index);
    if (d == devices.end()) return "";
    auto s = d->second.strings.find((int)prop);
    return s == d->second.strings.end() ? "" : s->second;
  }
  bool Int32(uint32_t index, vr::ETrackedDeviceProperty prop, int32_t *out) override {
    auto d = devices.find(index);
    if (d == devices.end()) return false;
    auto s = d->second.ints.find((int)prop);
    if (s == d->second.ints.end()) return false;
    *out = s->second;
    return true;
  }
  bool Float(uint32_t index, vr::ETrackedDeviceProperty prop, float *out) override {
    auto d = devices.find(index);
    if (d == devices.end()) return false;
    auto s = d->second.floats.find((int)prop);
    if (s == d->second.floats.end()) return false;
    *out = s->second;
    return true;
  }
  bool Bool(uint32_t index, vr::ETrackedDeviceProperty prop, bool *out) override {
    auto d = devices.find(index);
    if (d == devices.end()) return false;
    auto s = d->second.bools.find((int)prop);
    if (s == d->second.bools.end()) return false;
    *out = s->second;
    return true;
  }
  uint64_t Container(uint32_t index) override {
    auto d = devices.find(index);
    if (d == devices.end()) return 0;
    return d->second.container ? d->second.container : 1000 + index;
  }

  void Add(uint32_t index, const std::string &system, int32_t device_class, const std::string &serial,
           const std::string &model = "", const std::string &mode_label = "") {
    FakeDevice d;
    d.strings[vr::Prop_TrackingSystemName_String] = system;
    d.strings[vr::Prop_SerialNumber_String] = serial;
    d.strings[vr::Prop_ModelNumber_String] = model;
    if (!mode_label.empty()) d.strings[vr::Prop_ModeLabel_String] = mode_label;
    d.ints[vr::Prop_DeviceClass_Int32] = device_class;
    devices[index] = d;
  }
};

// An object whose vtable slot 1 is a test function: the layout of IVRServerDriverHost_006 for the tap.
struct FakeDriverHost {
  void **vtable;
};

class FakeRuntime : public SteamVrRuntime {
 public:
  double now = 1000;
  void *driver_host = nullptr;
  std::vector<vr::TrackedDevicePose_t> raw;  // empty: RawPoses false
  bool change_setting = false;
  bool space_calibrator = false;
  std::vector<void *> driver_inputs;  // empty: DriverInputs gives 0 with driver_inputs_error
  std::string driver_inputs_error = "no IVRDriverInput_005 or IVRDriverInput_004 interface";

  void *ServerDriverHost() override { return driver_host; }
  bool RawPoses(vr::TrackedDevicePose_t *out, uint32_t count) override {
    if (raw.empty()) return false;
    for (uint32_t i = 0; i < count; i++) out[i] = i < raw.size() ? raw[i] : vr::TrackedDevicePose_t{};
    return true;
  }
  double Now() override { return now; }
  bool EnableMultipleDrivers() override { return change_setting; }
  bool ModuleLoaded(const char *file_name) override {
    return space_calibrator && std::string(file_name) == SteamVrHost::kSpaceCalibratorModule;
  }
  int DriverInputs(void *out[InputTap::kMaxObjects], std::string *error) override {
    int n = 0;
    for (void *p : driver_inputs)
      if (n < InputTap::kMaxObjects) out[n++] = p;
    if (n == 0) *error = driver_inputs_error;
    return n;
  }
};

// An object whose vtable holds the first four methods of IVRDriverInput; the methods count their calls and give each
// component the handle (container << 32) + a running number. A path that starts with "/fail" is refused.
class FakeDriverInput {
 public:
  FakeDriverInput() {
    vtable_[0] = (void *)&CreateBooleanImpl;
    vtable_[1] = (void *)&UpdateBooleanImpl;
    vtable_[2] = (void *)&CreateScalarImpl;
    vtable_[3] = (void *)&UpdateScalarImpl;
    object_.vtable = vtable_;
  }
  void *object() { return &object_; }
  void **vtable() { return vtable_; }
  static void *Original(int slot) {
    void *const f[4] = {(void *)&CreateBooleanImpl, (void *)&UpdateBooleanImpl, (void *)&CreateScalarImpl,
                        (void *)&UpdateScalarImpl};
    return f[slot];
  }

  // Calls through the vtable, as a driver does. A refused create gives 0.
  uint64_t CreateBoolean(uint64_t container, const char *path) {
    using Fn = vr::EVRInputError (*)(void *, vr::PropertyContainerHandle_t, const char *,
                                     vr::VRInputComponentHandle_t *);
    vr::VRInputComponentHandle_t h = 0;
    ((Fn) * (void *volatile *)&vtable_[0])(&object_, container, path, &h);
    return h;
  }
  uint64_t CreateScalar(uint64_t container, const char *path) {
    using Fn = vr::EVRInputError (*)(void *, vr::PropertyContainerHandle_t, const char *,
                                     vr::VRInputComponentHandle_t *, vr::EVRScalarType, vr::EVRScalarUnits);
    vr::VRInputComponentHandle_t h = 0;
    ((Fn) * (void *volatile *)&vtable_[2])(&object_, container, path, &h, vr::VRScalarType_Absolute,
                                           vr::VRScalarUnits_NormalizedOneSided);
    return h;
  }
  void UpdateBoolean(uint64_t handle, bool value) {
    using Fn = vr::EVRInputError (*)(void *, vr::VRInputComponentHandle_t, bool, double);
    ((Fn) * (void *volatile *)&vtable_[1])(&object_, handle, value, 0.0);
  }
  void UpdateScalar(uint64_t handle, float value) {
    using Fn = vr::EVRInputError (*)(void *, vr::VRInputComponentHandle_t, float, double);
    ((Fn) * (void *volatile *)&vtable_[3])(&object_, handle, value, 0.0);
  }

  static inline std::atomic<uint64_t> creates{0}, updates{0};  // calls that reached the methods
  static inline std::atomic<float> last_value{0};              // value of the last update
  static inline std::atomic<uint64_t> last_handle{0};          // handle of the last update

 private:
  static bool Refused(const char *path) { return path && path[0] == '/' && path[1] == 'f' && path[2] == 'a'; }
  static vr::EVRInputError CreateBooleanImpl(void *, vr::PropertyContainerHandle_t container, const char *path,
                                             vr::VRInputComponentHandle_t *handle) {
    creates.fetch_add(1);
    if (Refused(path)) return vr::VRInputError_InvalidParam;
    *handle = (container << 32) | next_.fetch_add(1);
    return vr::VRInputError_None;
  }
  static vr::EVRInputError UpdateBooleanImpl(void *, vr::VRInputComponentHandle_t handle, bool value, double) {
    updates.fetch_add(1);
    last_handle = handle;
    last_value = value ? 1.f : 0.f;
    return vr::VRInputError_None;
  }
  static vr::EVRInputError CreateScalarImpl(void *, vr::PropertyContainerHandle_t container, const char *path,
                                            vr::VRInputComponentHandle_t *handle, vr::EVRScalarType,
                                            vr::EVRScalarUnits) {
    creates.fetch_add(1);
    if (Refused(path)) return vr::VRInputError_InvalidParam;
    *handle = (container << 32) | next_.fetch_add(1);
    return vr::VRInputError_None;
  }
  static vr::EVRInputError UpdateScalarImpl(void *, vr::VRInputComponentHandle_t handle, float value, double) {
    updates.fetch_add(1);
    last_handle = handle;
    last_value = value;
    return vr::VRInputError_None;
  }

  struct Object {
    void **vtable;
  } object_;
  void *vtable_[4];
  static inline std::atomic<uint64_t> next_{1};
};

struct HeadCall {
  double t;
  Quat q;
  V3 p;
};
struct DeviceCall {
  int device;
  double t;
  V3 p;
  Quat q;
};

class FakePoseSink : public HostPoseSink {
 public:
  std::vector<HeadCall> head;
  std::vector<DeviceCall> device;
  void OnHeadPose(double t, const Quat &q, V3 p) override { head.push_back({t, q, p}); }
  void OnDevicePose(int d, double t, V3 p, const Quat &q) override { device.push_back({d, t, p, q}); }
};

class RecordingEvents : public EventSink {
 public:
  std::vector<std::string> lines;
  void OnEvent(const Event &e) override { lines.push_back(FormatEvent(e)); }
};

inline vr::DriverPose_t MakePose() {
  vr::DriverPose_t p{};
  p.poseIsValid = true;
  p.deviceIsConnected = true;
  p.result = vr::TrackingResult_Running_OK;
  p.qRotation = {1, 0, 0, 0};
  p.qWorldFromDriverRotation = {1, 0, 0, 0};
  p.qDriverFromHeadRotation = {1, 0, 0, 0};
  return p;
}

}  // namespace test
}  // namespace lhsync
