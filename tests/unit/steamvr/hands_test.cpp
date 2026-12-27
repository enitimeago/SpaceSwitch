// The hand controllers of the SteamVR host: Devices' hand, container and battery; SteamVrHost's input capture, Hands
// and the relay_restart warning. Containers of the cases: 1000 + device index (FakeProps), device indices of their own.
#include <algorithm>

#include "core/link/protocol.h"
#include "third_party/doctest/doctest.h"
#include "tests/unit/steamvr/fakes.h"

using namespace lhsync;
using lhsync::test::FakeDriverInput;
using lhsync::test::FakeProps;
using lhsync::test::FakeRuntime;

namespace {

void AddController(FakeProps &props, uint32_t index, int32_t role, const char *serial) {
  props.Add(index, "lighthouse", vr::TrackedDeviceClass_Controller, serial, "Controller");
  props.devices[index].ints[vr::Prop_ControllerRoleHint_Int32] = role;
}

// The method behind slot 1 of the fake IVRServerDriverHost.
void NoPose(void *, uint32_t, const vr::DriverPose_t &, uint32_t) {}

bool Has(const std::vector<std::string> &list, const std::string &s) {
  return std::find(list.begin(), list.end(), s) != list.end();
}

}  // namespace

TEST_CASE("devices: the hand, the container and the battery of lighthouse controllers") {
  FakeProps props;
  props.Add(0, "streamer", vr::TrackedDeviceClass_HMD, "HMD-00000001");
  AddController(props, 20, vr::TrackedControllerRole_RightHand, "LHR-00000001");
  AddController(props, 21, vr::TrackedControllerRole_LeftHand, "LHR-00000002");
  AddController(props, 22, vr::TrackedControllerRole_LeftHand, "LHR-00000003");  // a second left
  props.Add(23, "lighthouse", vr::TrackedDeviceClass_GenericTracker, "LHR-00000004");
  props.devices[23].ints[vr::Prop_ControllerRoleHint_Int32] = vr::TrackedControllerRole_RightHand;  // a tracker
  props.Add(24, "streamer", vr::TrackedDeviceClass_Controller, "CTL-00000001");
  props.devices[24].ints[vr::Prop_ControllerRoleHint_Int32] = vr::TrackedControllerRole_RightHand;  // not lighthouse
  props.Add(25, "lighthouse", vr::TrackedDeviceClass_Controller, "LHR-00000005");                   // no hand
  props.devices[20].floats[vr::Prop_DeviceBatteryPercentage_Float] = 0.75f;
  props.devices[20].bools[vr::Prop_DeviceIsCharging_Bool] = true;

  Devices d(props);
  d.Scan();
  CHECK(d.hand_of(20) == -1);  // not read before ReadControllers(true)
  CHECK(d.container(20) == 0);
  CHECK(d.battery(20) == -1);
  d.ReadControllers(true);
  d.Scan();
  CHECK(d.hand_of(20) == 1);
  CHECK(d.hand_of(21) == 0);
  CHECK(d.hand_of(22) == 0);
  CHECK(d.hand_of(23) == -1);  // a tracker
  CHECK(d.hand_of(24) == -1);  // not lighthouse
  CHECK(d.hand_of(25) == -1);  // no hand yet
  CHECK(d.hand_of(0) == -1);
  CHECK(d.container(20) == 1020);
  CHECK(d.container(21) == 1021);
  CHECK(d.container(23) == 0);  // read for controllers only
  CHECK(d.battery(20) == doctest::Approx(0.75f));
  CHECK(d.charging(20));
  CHECK(d.battery(21) == -1);
  CHECK_FALSE(d.charging(21));

  // The hand arrives after the device.
  props.devices[25].ints[vr::Prop_ControllerRoleHint_Int32] = vr::TrackedControllerRole_RightHand;
  props.devices[20].ints[vr::Prop_ControllerRoleHint_Int32] = vr::TrackedControllerRole_OptOut;
  d.Scan();
  CHECK(d.hand_of(25) == 1);
  CHECK(d.hand_of(20) == -1);
}

TEST_CASE("steamvr host: of two controllers of one hand, the one with the newest tracked pose is the hand's") {
  FakeProps props;
  props.Add(0, "streamer", vr::TrackedDeviceClass_HMD, "HMD-00000001");
  AddController(props, 40, vr::TrackedControllerRole_LeftHand, "LHR-00000001");
  AddController(props, 41, vr::TrackedControllerRole_LeftHand, "LHR-00000002");
  Devices devices(props);
  devices.Scan();
  FakeRuntime rt;
  SteamVrHost host(devices, rt, nullptr);
  FakeDriverInput in;
  rt.driver_inputs = {in.object()};
  lhsync::test::FakePoseSink sink;
  void *vtable[4] = {nullptr, (void *)&NoPose, nullptr, nullptr};
  lhsync::test::FakeDriverHost driver_host{vtable};
  rt.driver_host = &driver_host;
  std::string error;
  REQUIRE(host.SetInputCapture(true, &error));
  devices.Scan();
  in.CreateScalar(1040, "/input/trigger/value");
  in.CreateScalar(1041, "/input/trigger/value");
  HostHand hands[2];
  host.Hands(hands);
  CHECK(hands[0].device == 40);  // no pose yet: the first
  CHECK(hands[1].device == -1);

  vr::DriverPose_t pose = lhsync::test::MakePose();
  REQUIRE(host.Start(&sink, &error));
  rt.now = 2000;
  host.OnPose(41, pose);
  host.Hands(hands);
  CHECK(hands[0].device == 41);
  rt.now = 2001;
  host.OnPose(40, pose);
  host.Hands(hands);
  CHECK(hands[0].device == 40);
  // While the hand's controller posts tracked poses, the other one does not take the hand.
  rt.now = 2001.5;
  host.OnPose(41, pose);
  host.Hands(hands);
  CHECK(hands[0].device == 40);
  rt.now = 2001.9;
  host.OnPose(40, pose);
  rt.now = 2002.4;
  host.OnPose(41, pose);
  host.Hands(hands);
  CHECK(hands[0].device == 40);
  // Its poses end: kHandKeepS after its last one the other controller is the hand's.
  rt.now = 2003.0;
  host.OnPose(41, pose);
  host.Hands(hands);
  CHECK(hands[0].device == 41);
  pose.poseIsValid = false;  // a pose that is not tracked does not count
  rt.now = 2004.5;
  host.OnPose(40, pose);
  host.Hands(hands);
  CHECK(hands[0].device == 41);
  host.Stop();
  REQUIRE(host.SetInputCapture(false, &error));
}

TEST_CASE("steamvr host: input capture, the hands and their inputs") {
  FakeProps props;
  props.Add(0, "streamer", vr::TrackedDeviceClass_HMD, "HMD-00000001");
  AddController(props, 30, vr::TrackedControllerRole_LeftHand, "LHR-00000001");
  AddController(props, 31, vr::TrackedControllerRole_RightHand, "LHR-00000002");
  props.devices[31].floats[vr::Prop_DeviceBatteryPercentage_Float] = 0.5f;
  props.devices[31].bools[vr::Prop_DeviceIsCharging_Bool] = true;
  Devices devices(props);
  devices.Scan();
  FakeRuntime rt;
  lhsync::test::RecordingEvents events;
  SteamVrHost host(devices, rt, &events);
  FakeDriverInput in;

  HostHand hands[2];
  host.Hands(hands);
  CHECK(hands[0].device == -1);  // no capture: no hands
  CHECK_FALSE(Has(host.Warnings(), "relay_restart"));

  // No interface: the capture fails with the runtime's reason and changes nothing.
  std::string error;
  CHECK_FALSE(host.SetInputCapture(true, &error));
  CHECK(error == rt.driver_inputs_error);
  CHECK_FALSE(host.input_tap_installed());
  CHECK(host.SetInputCapture(false, &error));

  uint64_t early = in.CreateScalar(1030, "/input/trigger/value");  // the left controller starts before the capture
  rt.driver_inputs = {in.object()};
  REQUIRE(host.SetInputCapture(true, &error));
  CHECK(host.input_tap_installed());
  CHECK(host.SetInputCapture(true, &error));  // again: no change
  REQUIRE(events.lines.size() == 1);
  CHECK(events.lines[0].rfind("steamvr.input_tap_installed interfaces=1", 0) == 0);
  host.Hands(hands);
  CHECK(hands[0].device == -1);  // the controllers are read at the scan after the capture starts
  devices.Scan();

  // The right controller starts after it.
  uint64_t system = in.CreateBoolean(1031, "/input/system/click");
  uint64_t a = in.CreateBoolean(1031, "/input/a/click");
  uint64_t b = in.CreateBoolean(1031, "/input/b/click");
  uint64_t trigger = in.CreateScalar(1031, "/input/trigger/value");
  uint64_t trigger_click = in.CreateBoolean(1031, "/input/trigger/click");
  uint64_t grip_force = in.CreateScalar(1031, "/input/grip/force");
  uint64_t stick_x = in.CreateScalar(1031, "/input/thumbstick/x");
  uint64_t stick_y = in.CreateScalar(1031, "/input/thumbstick/y");
  uint64_t stick_click = in.CreateBoolean(1031, "/input/thumbstick/click");
  uint64_t pad_x = in.CreateScalar(1031, "/input/trackpad/x");
  uint64_t pad_y = in.CreateScalar(1031, "/input/trackpad/y");
  uint64_t pad_force = in.CreateScalar(1031, "/input/trackpad/force");
  uint64_t pad_touch = in.CreateBoolean(1031, "/input/trackpad/touch");

  host.Hands(hands);
  CHECK(hands[0].device == 30);
  CHECK_FALSE(hands[0].inputs);  // created before the capture
  CHECK(hands[1].device == 31);
  CHECK(hands[1].inputs);
  CHECK(hands[1].buttons == kRelayCharging);
  CHECK(hands[1].battery == doctest::Approx(0.5f));
  CHECK(Has(host.Warnings(), "relay_restart"));  // the left controller

  in.UpdateScalar(early, 1.f);
  in.UpdateBoolean(system, true);
  in.UpdateBoolean(a, true);
  in.UpdateBoolean(trigger_click, true);
  in.UpdateScalar(trigger, 0.875f);
  in.UpdateScalar(grip_force, 0.5f);
  in.UpdateScalar(stick_x, -0.25f);
  in.UpdateScalar(stick_y, 0.75f);
  in.UpdateScalar(pad_x, 0.125f);
  in.UpdateScalar(pad_y, -0.5f);
  in.UpdateBoolean(pad_touch, true);
  host.Hands(hands);
  CHECK_FALSE(hands[0].inputs);
  CHECK(hands[0].trigger == 0);
  CHECK(hands[1].buttons == (kRelaySystem | kRelayA | kRelayTrigger | kRelayTrackpadTouch | kRelayCharging));
  CHECK(hands[1].trigger == doctest::Approx(0.875f));
  CHECK(hands[1].grip == doctest::Approx(0.5f));  // the force: the controller has no grip value
  CHECK(hands[1].stick_x == doctest::Approx(-0.25f));
  CHECK(hands[1].stick_y == doctest::Approx(0.75f));
  CHECK(hands[1].pad_x == doctest::Approx(0.125f));
  CHECK(hands[1].pad_y == doctest::Approx(-0.5f));

  in.UpdateBoolean(system, false);
  in.UpdateBoolean(a, false);
  in.UpdateBoolean(b, true);
  in.UpdateBoolean(stick_click, true);
  in.UpdateBoolean(trigger_click, false);
  in.UpdateBoolean(pad_touch, false);
  uint64_t grip_value = in.CreateScalar(1031, "/input/grip/value");
  in.UpdateScalar(grip_value, 0.25f);
  host.Hands(hands);
  CHECK(hands[1].buttons == (kRelayB | kRelayThumbstick | kRelayCharging));
  CHECK(hands[1].grip == doctest::Approx(0.25f));  // the value once the controller has one

  // The trackpad click from the force: down from 0.65 on, up at 0.25 or less after 0.15 s.
  in.UpdateScalar(pad_force, 0.6f);
  host.Hands(hands);
  CHECK((hands[1].buttons & kRelayTrackpad) == 0u);
  in.UpdateScalar(pad_force, 0.7f);
  host.Hands(hands);
  CHECK((hands[1].buttons & kRelayTrackpad) != 0u);
  in.UpdateScalar(pad_force, 0.1f);
  rt.now += 0.1;
  host.Hands(hands);
  CHECK((hands[1].buttons & kRelayTrackpad) != 0u);  // held for 0.15 s
  rt.now += 0.1;
  host.Hands(hands);
  CHECK((hands[1].buttons & kRelayTrackpad) == 0u);
  in.UpdateScalar(pad_force, 0.5f);
  host.Hands(hands);
  CHECK((hands[1].buttons & kRelayTrackpad) == 0u);  // below 0.65
  uint64_t pad_click = in.CreateBoolean(1031, "/input/trackpad/click");
  in.UpdateBoolean(pad_click, true);
  host.Hands(hands);
  CHECK((hands[1].buttons & kRelayTrackpad) != 0u);  // a click component counts too

  // The left controller is switched off and on: its components are created again.
  uint64_t trigger_left = in.CreateScalar(1030, "/input/trigger/value");
  in.UpdateScalar(trigger_left, 0.375f);
  host.Hands(hands);
  CHECK(hands[0].inputs);
  CHECK(hands[0].trigger == doctest::Approx(0.375f));
  CHECK_FALSE(Has(host.Warnings(), "relay_restart"));

  HostStats st = host.Stats();
  bool flag = false;
  for (auto &f : st.flags) flag = flag || (f.first == "input" && f.second);
  CHECK(flag);

  REQUIRE(host.SetInputCapture(false, &error));
  CHECK_FALSE(host.input_tap_installed());
  CHECK(events.lines.back().rfind("steamvr.input_tap_removed components=", 0) == 0);
  CHECK(events.lines.back().find(" updates=") != std::string::npos);
  host.Hands(hands);
  CHECK(hands[1].device == -1);
  CHECK_FALSE(Has(host.Warnings(), "relay_restart"));
  for (int i = 0; i < 4; i++) CHECK(in.vtable()[i] == FakeDriverInput::Original(i));
}
