// The Steam Frame driver's relay (headsets/frame/device/driver/relay.h) on a fake driver context: the lines the PC
// formats (core/link/protocol.h) become controllers with poses in the headset's space.
#include <sys/socket.h>
#include <unistd.h>

#include <chrono>
#include <cmath>
#include <cstring>
#include <functional>
#include <map>
#include <mutex>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#include "core/link/protocol.h"
#include "headsets/frame/device/driver/relay.h"
#include "third_party/doctest/doctest.h"

using namespace lhsync;

namespace {

class FakeLog : public vr::IVRDriverLog {
 public:
  void Log(const char *message) override {
    std::lock_guard<std::mutex> g(m_);
    lines_.push_back(message);
  }
  bool Has(const std::string &part) {
    std::lock_guard<std::mutex> g(m_);
    for (const std::string &l : lines_)
      if (l.find(part) != std::string::npos) return true;
    return false;
  }
  void Clear() {
    std::lock_guard<std::mutex> g(m_);
    lines_.clear();
  }

 private:
  std::mutex m_;
  std::vector<std::string> lines_;
};

class FakeProperties : public vr::IVRProperties {
 public:
  using Key = std::pair<uint64_t, int>;  // container, property
  std::map<Key, std::string> strings;
  std::map<Key, int32_t> ints;
  std::map<Key, float> floats;
  std::map<Key, bool> bools;

  vr::ETrackedPropertyError ReadPropertyBatch(vr::PropertyContainerHandle_t, vr::PropertyRead_t *, uint32_t) override {
    return vr::TrackedProp_UnknownProperty;
  }
  vr::ETrackedPropertyError WritePropertyBatch(vr::PropertyContainerHandle_t container, vr::PropertyWrite_t *batch,
                                               uint32_t count) override {
    for (uint32_t i = 0; i < count; i++) {
      vr::PropertyWrite_t &w = batch[i];
      Key k{container, (int)w.prop};
      w.eError = vr::TrackedProp_Success;
      if (w.writeType != vr::PropertyWrite_Set) continue;
      if (w.unTag == vr::k_unStringPropertyTag) strings[k] = (const char *)w.pvBuffer;
      else if (w.unTag == vr::k_unInt32PropertyTag) ints[k] = *(const int32_t *)w.pvBuffer;
      else if (w.unTag == vr::k_unFloatPropertyTag) floats[k] = *(const float *)w.pvBuffer;
      else if (w.unTag == vr::k_unBoolPropertyTag) bools[k] = *(const bool *)w.pvBuffer;
    }
    return vr::TrackedProp_Success;
  }
  const char *GetPropErrorNameFromEnum(vr::ETrackedPropertyError) override { return ""; }
  vr::PropertyContainerHandle_t TrackedDeviceToPropertyContainer(vr::TrackedDeviceIndex_t device) override {
    return 1000 + device;
  }
};

class FakeInput : public vr::IVRDriverInput {
 public:
  struct Component {
    uint64_t container = 0;
    std::string path;
    float value = 0;
    int updates = 0;
  };
  std::vector<Component> components;  // a handle is the index + 1

  vr::EVRInputError CreateBooleanComponent(vr::PropertyContainerHandle_t c, const char *name,
                                           vr::VRInputComponentHandle_t *h) override {
    return Create(c, name, h);
  }
  vr::EVRInputError UpdateBooleanComponent(vr::VRInputComponentHandle_t h, bool v, double) override {
    return Update(h, v ? 1.f : 0.f);
  }
  vr::EVRInputError CreateScalarComponent(vr::PropertyContainerHandle_t c, const char *name,
                                          vr::VRInputComponentHandle_t *h, vr::EVRScalarType,
                                          vr::EVRScalarUnits) override {
    return Create(c, name, h);
  }
  vr::EVRInputError UpdateScalarComponent(vr::VRInputComponentHandle_t h, float v, double) override {
    return Update(h, v);
  }
  vr::EVRInputError CreateHapticComponent(vr::PropertyContainerHandle_t c, const char *name,
                                          vr::VRInputComponentHandle_t *h) override {
    return Create(c, name, h);
  }
  vr::EVRInputError CreateSkeletonComponent(vr::PropertyContainerHandle_t c, const char *name, const char *,
                                            const char *, vr::EVRSkeletalTrackingLevel, const vr::VRBoneTransform_t *,
                                            uint32_t, vr::VRInputComponentHandle_t *h) override {
    return Create(c, name, h);
  }
  vr::EVRInputError UpdateSkeletonComponent(vr::VRInputComponentHandle_t, vr::EVRSkeletalMotionRange,
                                            const vr::VRBoneTransform_t *, uint32_t) override {
    return vr::VRInputError_None;
  }
  vr::EVRInputError CreatePoseComponent(vr::PropertyContainerHandle_t c, const char *name,
                                        vr::VRInputComponentHandle_t *h) override {
    return Create(c, name, h);
  }
  vr::EVRInputError UpdatePoseComponent(vr::VRInputComponentHandle_t h, const vr::HmdMatrix34_t *, double) override {
    return Update(h, 1.f);
  }
  vr::EVRInputError CreateEyeTrackingComponent(vr::PropertyContainerHandle_t c, const char *name,
                                               vr::VRInputComponentHandle_t *h) override {
    return Create(c, name, h);
  }
  vr::EVRInputError UpdateEyeTrackingComponent(vr::VRInputComponentHandle_t, const vr::VREyeTrackingData_t *,
                                               double) override {
    return vr::VRInputError_None;
  }

  // The component of a container and path; nullptr when there is none.
  Component *Find(uint64_t container, const char *path) {
    for (Component &c : components)
      if (c.container == container && c.path == path) return &c;
    return nullptr;
  }
  // Its value; -100 when there is none.
  float Value(uint64_t container, const char *path) {
    Component *c = Find(container, path);
    return c ? c->value : -100.f;
  }

 private:
  vr::EVRInputError Create(uint64_t container, const char *name, vr::VRInputComponentHandle_t *h) {
    Component c;
    c.container = container;
    c.path = name;
    components.push_back(c);
    *h = components.size();
    return vr::VRInputError_None;
  }
  vr::EVRInputError Update(vr::VRInputComponentHandle_t h, float v) {
    if (h == 0 || h > components.size()) return vr::VRInputError_InvalidHandle;
    components[h - 1].value = v;
    components[h - 1].updates++;
    return vr::VRInputError_None;
  }
};

class FakeServerHost : public vr::IVRServerDriverHost {
 public:
  struct Device {
    std::string serial;
    vr::ETrackedDeviceClass device_class;
    std::vector<vr::DriverPose_t> poses;
  };
  std::vector<Device> devices;  // device index: 1 + the position here; 0 is the HMD
  vr::TrackedDevicePose_t hmd{};
  bool refuse = false;
  int add_calls = 0;

  bool TrackedDeviceAdded(const char *serial, vr::ETrackedDeviceClass device_class,
                          vr::ITrackedDeviceServerDriver *driver) override {
    add_calls++;
    if (refuse) return false;
    devices.push_back({serial, device_class, {}});
    return driver->Activate((uint32_t)devices.size()) == vr::VRInitError_None;
  }
  void TrackedDevicePoseUpdated(uint32_t device, const vr::DriverPose_t &pose, uint32_t size) override {
    if (device >= 1 && device <= devices.size() && size == sizeof pose) devices[device - 1].poses.push_back(pose);
  }
  void VsyncEvent(double) override {}
  void VendorSpecificEvent(uint32_t, vr::EVREventType, const vr::VREvent_Data_t &, double) override {}
  bool IsExiting() override { return false; }
  bool PollNextEvent(vr::VREvent_t *, uint32_t) override { return false; }
  void GetRawTrackedDevicePoses(float, vr::TrackedDevicePose_t *out, uint32_t count) override {
    if (count) out[0] = hmd;
  }
  void RequestRestart(const char *, const char *, const char *, const char *) override {}
  uint32_t GetFrameTimings(vr::Compositor_FrameTiming *, uint32_t) override { return 0; }
  void SetDisplayEyeToHead(uint32_t, const vr::HmdMatrix34_t &, const vr::HmdMatrix34_t &) override {}
  void SetDisplayProjectionRaw(uint32_t, const vr::HmdRect2_t &, const vr::HmdRect2_t &) override {}
  void SetRecommendedRenderTargetSize(uint32_t, uint32_t, uint32_t) override {}
};

class FakeContext : public vr::IVRDriverContext {
 public:
  FakeServerHost host;
  FakeInput input;
  FakeProperties props;
  FakeLog log;

  void *GetGenericInterface(const char *version, vr::EVRInitError *error) override {
    if (error) *error = vr::VRInitError_None;
    if (!std::strcmp(version, vr::IVRServerDriverHost_Version)) return static_cast<vr::IVRServerDriverHost *>(&host);
    if (!std::strcmp(version, vr::IVRDriverInput_Version)) return static_cast<vr::IVRDriverInput *>(&input);
    if (!std::strcmp(version, vr::IVRProperties_Version)) return static_cast<vr::IVRProperties *>(&props);
    if (!std::strcmp(version, vr::IVRDriverLog_Version)) return static_cast<vr::IVRDriverLog *>(&log);
    if (error) *error = vr::VRInitError_Init_InterfaceNotFound;
    return nullptr;
  }
  vr::DriverHandle_t GetDriverHandle() override { return 1; }
};

// The process's driver context: the header keeps the interfaces it handed out.
FakeContext &Context() {
  static FakeContext *ctx = [] {
    auto *c = new FakeContext;
    vr::InitServerDriverContext(c);
    return c;
  }();
  return *ctx;
}

// The head in the PC's space and in the headset's space, and a left hand in the PC's space. The alignment turns the
// PC's space by -90 degrees about +y: the hand is at kHandOnHeadset with no rotation.
const V3 kHeadPc{1.0, 1.6, 2.0};
const Quat kHeadPcQ{0.70711, 0, 0.70711, 0};  // 90 degrees about +y
const V3 kHeadOnHeadset{0.5, 1.5, -1.0};      // no rotation
const V3 kHandPc{1.3, 1.2, 2.4};
const V3 kHandOnHeadset{0.1, 1.1, -0.7};

RelayHand LeftHand() {
  RelayHand h;
  h.hand = 0;
  h.p = kHandPc;
  h.q = kHeadPcQ;
  h.buttons = kRelaySystem | kRelayA | kRelayTrigger | kRelayCharging;
  h.trigger = 0.75f;
  h.grip = 0.6f;
  h.stick_x = -0.5f;
  h.stick_y = 0.25f;
  h.pad_x = 0.1f;
  h.pad_y = -0.2f;
  h.battery = 0.85f;
  return h;
}

struct Rig {
  FakeContext &ctx = Context();
  Relay relay;
  int pc = -1;  // lhsyncd's end of the connection
  uint64_t left = 1001, right = 1002;  // property containers of the devices 1 and 2

  Rig() {
    ctx.host.devices.clear();
    ctx.host.refuse = false;
    ctx.host.add_calls = 0;
    ctx.host.hmd = vr::TrackedDevicePose_t{};
    ctx.host.hmd.bPoseIsValid = true;
    for (int i = 0; i < 3; i++) {
      ctx.host.hmd.mDeviceToAbsoluteTracking.m[i][i] = 1;
      ctx.host.hmd.mDeviceToAbsoluteTracking.m[i][3] = (float)kHeadOnHeadset[i];
    }
    ctx.input.components.clear();
    ctx.props.strings.clear();
    ctx.props.ints.clear();
    ctx.props.floats.clear();
    ctx.props.bools.clear();
    ctx.log.Clear();
    Connect();
  }
  ~Rig() {
    relay.Stop();
    if (pc >= 0) close(pc);
  }

  void Connect() {
    int sv[2];
    REQUIRE(socketpair(AF_UNIX, SOCK_STREAM, 0, sv) == 0);
    if (pc >= 0) close(pc);
    pc = sv[1];
    relay.Attach(sv[0]);
  }
  void Send(const std::string &text) {
    std::string line = text + "\n";
    REQUIRE(send(pc, line.data(), line.size(), MSG_NOSIGNAL) == (ssize_t)line.size());
  }
  // Frames 6 ms apart for `seconds`, or until done() holds; lines() runs before each. true when done() held.
  bool Frames(double seconds, const std::function<void()> &lines, const std::function<bool()> &done = nullptr) {
    auto end = std::chrono::steady_clock::now() + std::chrono::duration<double>(seconds);
    while (std::chrono::steady_clock::now() < end) {
      if (lines) lines();
      std::this_thread::sleep_for(std::chrono::milliseconds(6));
      relay.RunFrame();
      if (done && done()) return true;
    }
    return false;
  }
  // The newest pose of device 1; nullptr before one.
  const vr::DriverPose_t *Pose() {
    if (ctx.host.devices.empty() || ctx.host.devices[0].poses.empty()) return nullptr;
    return &ctx.host.devices[0].poses.back();
  }
  bool Live() {
    const vr::DriverPose_t *p = Pose();
    return p && p->poseIsValid;
  }
  // Head and left hand lines until the controller is placed.
  bool GoLive() {
    return Frames(5.0, [&] {
      Send(FormatRelayHead(kHeadPc, kHeadPcQ));
      Send(FormatRelayHand(LeftHand()));
    }, [&] { return Live(); });
  }
};

}  // namespace

TEST_CASE("frame relay: no controller before a line of its hand") {
  Rig r;
  r.Frames(0.15, nullptr);
  r.Frames(0.15, [&] { r.Send(FormatRelayHead(kHeadPc, kHeadPcQ)); });
  CHECK(r.ctx.host.add_calls == 0);
  CHECK(r.ctx.host.devices.empty());
  CHECK(r.ctx.input.components.empty());
}

TEST_CASE("frame relay: the PC's lines become a controller in the headset's space") {
  Rig r;
  auto start = std::chrono::steady_clock::now();
  REQUIRE(r.GoLive());
  double took = std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
  CHECK(took >= Relay::kStillAlignS);  // the head was still for that long first

  // One controller, for the hand that has lines.
  REQUIRE(r.ctx.host.devices.size() == 1);
  CHECK(r.ctx.host.add_calls == 1);
  CHECK(r.ctx.host.devices[0].serial == "LHSYNC-RELAY-LEFT");
  CHECK(r.ctx.host.devices[0].device_class == vr::TrackedDeviceClass_Controller);
  CHECK(r.ctx.props.strings[{r.left, vr::Prop_ControllerType_String}] == "lhsync_controller");
  CHECK(r.ctx.props.strings[{r.left, vr::Prop_InputProfilePath_String}] ==
        "{lhsync_frame}/input/lhsync_controller_profile.json");
  CHECK(r.ctx.props.strings[{r.left, vr::Prop_TrackingSystemName_String}] == "lhsync");

  // Before the alignment it is there without a pose.
  CHECK_FALSE(r.ctx.host.devices[0].poses.front().poseIsValid);
  CHECK_FALSE(r.ctx.host.devices[0].poses.front().deviceIsConnected);

  // Placed: its pose in the headset's space, its hand asked for.
  const vr::DriverPose_t &p = *r.Pose();
  CHECK(p.deviceIsConnected);
  CHECK(p.result == vr::TrackingResult_Running_OK);
  for (int i = 0; i < 3; i++) CHECK(std::fabs(p.vecPosition[i] - kHandOnHeadset[i]) < 0.001);
  CHECK(std::fabs(p.qRotation.w) > 0.9999);
  CHECK(r.ctx.props.ints[{r.left, vr::Prop_ControllerRoleHint_Int32}] == vr::TrackedControllerRole_LeftHand);
  CHECK(r.ctx.props.ints[{r.left, vr::Prop_ControllerHandSelectionPriority_Int32}] == 1000);

  // Its inputs.
  FakeInput &in = r.ctx.input;
  CHECK(in.Value(r.left, "/input/system/click") == 1);
  CHECK(in.Value(r.left, "/input/a/click") == 1);
  CHECK(in.Value(r.left, "/input/b/click") == 0);
  CHECK(in.Value(r.left, "/input/trigger/click") == 1);
  CHECK(in.Value(r.left, "/input/trigger/value") == doctest::Approx(0.75));
  CHECK(in.Value(r.left, "/input/grip/value") == doctest::Approx(0.6));
  CHECK(in.Value(r.left, "/input/grip/click") == 1);
  CHECK(in.Value(r.left, "/input/thumbstick/x") == doctest::Approx(-0.5));
  CHECK(in.Value(r.left, "/input/thumbstick/y") == doctest::Approx(0.25));
  CHECK(in.Value(r.left, "/input/thumbstick/click") == 0);
  CHECK(in.Value(r.left, "/input/thumbstick/touch") == 1);
  CHECK(in.Value(r.left, "/input/trackpad/x") == doctest::Approx(0.1));
  CHECK(in.Value(r.left, "/input/trackpad/y") == doctest::Approx(-0.2));
  CHECK(in.Value(r.left, "/input/trackpad/click") == 0);
  REQUIRE(in.Find(r.left, "/pose/aim") != nullptr);
  CHECK(in.Find(r.left, "/pose/aim")->updates > 0);
  CHECK(in.Find(r.left, "/output/haptic") != nullptr);
  CHECK(r.ctx.props.floats[{r.left, vr::Prop_DeviceBatteryPercentage_Float}] == doctest::Approx(0.85));
  CHECK(r.ctx.props.bools[{r.left, vr::Prop_DeviceProvidesBatteryStatus_Bool}]);
  CHECK(r.ctx.props.bools[{r.left, vr::Prop_DeviceIsCharging_Bool}]);

  // Released by its line: no pose, no hand, inputs at rest.
  r.Send(FormatRelayRelease(0));
  REQUIRE(r.Frames(2.0, nullptr, [&] { return !r.Live(); }));
  CHECK_FALSE(r.Pose()->deviceIsConnected);
  CHECK(r.ctx.props.ints[{r.left, vr::Prop_ControllerRoleHint_Int32}] == vr::TrackedControllerRole_OptOut);
  CHECK(r.ctx.props.ints[{r.left, vr::Prop_ControllerHandSelectionPriority_Int32}] == -1000);
  CHECK(in.Value(r.left, "/input/trigger/click") == 0);
  CHECK(in.Value(r.left, "/input/trigger/value") == 0);
  CHECK(in.Value(r.left, "/input/system/click") == 0);

  // Its lines again: the same device is placed again.
  REQUIRE(r.GoLive());
  CHECK(r.ctx.host.devices.size() == 1);
  CHECK(r.ctx.host.add_calls == 1);
  CHECK(r.ctx.props.ints[{r.left, vr::Prop_ControllerRoleHint_Int32}] == vr::TrackedControllerRole_LeftHand);
}

TEST_CASE("frame relay: a click between two frames reaches the frame after it") {
  Rig r;
  REQUIRE(r.GoLive());
  RelayHand up = LeftHand();
  up.buttons = 0;
  r.Send(FormatRelayHand(up));
  REQUIRE(r.Frames(2.0, nullptr, [&] { return r.ctx.input.Value(r.left, "/input/a/click") == 0; }));

  RelayHand down = up;
  down.buttons = kRelayA;
  r.Send(FormatRelayHand(down));
  r.Send(FormatRelayHand(up));
  std::this_thread::sleep_for(std::chrono::milliseconds(150));  // the reader has both lines
  r.relay.RunFrame();
  CHECK(r.ctx.input.Value(r.left, "/input/a/click") == 1);
  r.relay.RunFrame();
  CHECK(r.ctx.input.Value(r.left, "/input/a/click") == 0);
}

TEST_CASE("frame relay: lines that are not the PC's lines are dropped") {
  Rig r;
  std::string good = FormatRelayHand(LeftHand());
  for (const char *line :
       {"X 2 0.1 0.2 0.3 1 0 0 0 0 0 0 0 0 0 0 0",          // no such hand
        "X 0 101.0000 0.2 0.3 1 0 0 0 0 0 0 0 0 0 0 0",     // more than 100 m away
        "X 0 nan 0.2 0.3 1 0 0 0 0 0 0 0 0 0 0 0",          // not a number
        "X 0 1e3 0.2 0.3 1 0 0 0 0 0 0 0 0 0 0 0",          // an exponent
        "X 0 0.1 0.2 0.3 0 0 0 0 0 0 0 0 0 0 0 0",          // no rotation
        "X 0 0.1 0.2 0.3 1 0 0 0 4294967296 0 0 0 0 0 0 0", // buttons out of range
        "X 0 0.1 0.2 0.3 1 0 0 0 0 0 0 0 0 0 0",            // a field short
        "X 0 0.1 0.2 0.3 1 0 0 0 0 0 0 0 0 0 0 0 0",        // a field more
        "X  0 0.1 0.2 0.3 1 0 0 0 0 0 0 0 0 0 0 0",         // two spaces
        "X 0 0.1 0.2 0.3 1 0 0 0 0 0 0 0 0 0 0 0 ",         // a space at the end
        "X", "x 0", "D 2", "D", "M 0 0 0 0 0 0 0", "Q 1 2", ""})
    r.Send(line);
  r.Send(std::string(6000, 'X'));  // longer than the reader's buffer
  r.Frames(0.25, [&] { r.Send(FormatRelayHead(kHeadPc, kHeadPcQ)); });
  CHECK(r.ctx.host.add_calls == 0);

  // The line after them is read.
  r.Send(good);
  CHECK(r.Frames(2.0, nullptr, [&] { return r.ctx.host.devices.size() == 1; }));
}

TEST_CASE("frame relay: lhsyncd leaving releases the controller, its next connection places it again") {
  Rig r;
  REQUIRE(r.GoLive());
  close(r.pc);
  r.pc = -1;
  REQUIRE(r.Frames(2.0, nullptr, [&] { return !r.Live(); }));
  CHECK(r.ctx.log.Has("lhsyncd left"));
  CHECK(r.ctx.props.ints[{r.left, vr::Prop_ControllerRoleHint_Int32}] == vr::TrackedControllerRole_OptOut);

  r.Connect();
  REQUIRE(r.GoLive());
  CHECK(r.ctx.host.devices.size() == 1);
  for (int i = 0; i < 3; i++) CHECK(std::fabs(r.Pose()->vecPosition[i] - kHandOnHeadset[i]) < 0.001);
}

TEST_CASE("frame relay: each hand is its own device") {
  Rig r;
  RelayHand right = LeftHand();
  right.hand = 1;
  right.p = kHeadPc;  // at the head: at the headset's head
  auto lines = [&] {
    r.Send(FormatRelayHead(kHeadPc, kHeadPcQ));
    r.Send(FormatRelayHand(LeftHand()));
    r.Send(FormatRelayHand(right));
  };
  REQUIRE(r.Frames(5.0, lines, [&] {
    return r.ctx.host.devices.size() == 2 && !r.ctx.host.devices[1].poses.empty() &&
           r.ctx.host.devices[1].poses.back().poseIsValid;
  }));
  CHECK(r.ctx.host.devices[0].serial == "LHSYNC-RELAY-LEFT");
  CHECK(r.ctx.host.devices[1].serial == "LHSYNC-RELAY-RIGHT");
  CHECK(r.ctx.props.ints[{r.right, vr::Prop_ControllerRoleHint_Int32}] == vr::TrackedControllerRole_RightHand);
  const vr::DriverPose_t &p = r.ctx.host.devices[1].poses.back();
  for (int i = 0; i < 3; i++) CHECK(std::fabs(p.vecPosition[i] - kHeadOnHeadset[i]) < 0.001);

  // The left hand's release leaves the right hand.
  r.Send(FormatRelayRelease(0));
  REQUIRE(r.Frames(2.0, [&] { r.Send(FormatRelayHand(right)); }, [&] { return !r.Live(); }));
  CHECK(r.ctx.host.devices[1].poses.back().poseIsValid);
}

TEST_CASE("frame relay: a refused device is not added again at once") {
  Rig r;
  r.ctx.host.refuse = true;
  r.Frames(0.3, [&] {
    r.Send(FormatRelayHead(kHeadPc, kHeadPcQ));
    r.Send(FormatRelayHand(LeftHand()));
  });
  CHECK(r.ctx.host.add_calls == 1);
  CHECK(r.ctx.host.devices.empty());
}
