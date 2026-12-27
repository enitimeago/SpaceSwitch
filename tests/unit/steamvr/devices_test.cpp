#include "third_party/doctest/doctest.h"
#include "tests/unit/steamvr/fakes.h"

using namespace lhsync;
using lhsync::test::FakeProps;

TEST_CASE("devices: station generation from the model number") {
  CHECK(StationGeneration("HTC V2-XD/XE") == Generation::V1);
  CHECK(StationGeneration("HTC V2-XD") == Generation::V1);
  CHECK(StationGeneration("Valve SR Imp") == Generation::V2);
  CHECK(StationGeneration("") == Generation::V2);
}

TEST_CASE("devices: channel from the mode label") {
  for (int c = 1; c <= 16; c++) CHECK(StationChannel(std::to_string(c)) == c);
  CHECK(StationChannel("0") == 0);
  CHECK(StationChannel("17") == 0);
  CHECK(StationChannel("") == 0);
  CHECK(StationChannel("a") == 0);
  CHECK(StationChannel("1a") == 0);
  CHECK(StationChannel("-1") == 0);
  CHECK(StationChannel("123") == 0);
}

TEST_CASE("devices: kinds, generation and channel") {
  FakeProps props;
  props.Add(0, "streamer", vr::TrackedDeviceClass_HMD, "HMD-00000001", "Headset");
  props.devices[0].strings[vr::Prop_ManufacturerName_String] = "Maker";
  props.devices[0].strings[vr::Prop_ActualTrackingSystemName_String] = "streamer_actual";
  props.Add(1, "lighthouse", vr::TrackedDeviceClass_TrackingReference, "LHB-00000001", "Valve SR Imp", "3");
  props.Add(2, "lighthouse", vr::TrackedDeviceClass_TrackingReference, "LHB-00000002", "HTC V2-XD/XE", "2");
  props.Add(3, "lighthouse", vr::TrackedDeviceClass_GenericTracker, "LHR-00000001", "Tracker");
  props.devices[3].strings[vr::Prop_ConnectedWirelessDongle_String] = "LHR-00000009";
  props.Add(4, "lighthouse", vr::TrackedDeviceClass_Controller, "LHR-00000002", "Controller");
  props.Add(5, "streamer", vr::TrackedDeviceClass_Controller, "CTL-00000001");
  props.Add(6, "", vr::TrackedDeviceClass_Controller, "CTL-00000002");  // no tracking system yet
  props.Add(7, "other", vr::TrackedDeviceClass_HMD, "HMD-00000002");     // second HMD

  Devices d(props);
  d.Scan();
  CHECK(d.kind(0) == DeviceKind::Hmd);
  CHECK(d.kind(1) == DeviceKind::Station);
  CHECK(d.kind(2) == DeviceKind::Station);
  CHECK(d.kind(3) == DeviceKind::Tracked);
  CHECK(d.kind(4) == DeviceKind::Tracked);
  CHECK(d.kind(5) == DeviceKind::Other);
  CHECK(d.kind(6) == DeviceKind::Unknown);
  CHECK(d.kind(7) == DeviceKind::Other);
  CHECK(d.kind(8) == DeviceKind::Unknown);
  CHECK(d.kind(64) == DeviceKind::Unknown);
  CHECK(d.hmd_index() == 0);

  CHECK(d.generation(1) == Generation::V2);
  CHECK(d.channel(1) == 3);
  CHECK(d.generation(2) == Generation::V1);
  CHECK(d.channel(2) == 0);  // 1.0 station: no channel

  CHECK(d.receiver(3) == "LHR-00000009");
  auto tracked = d.Tracked();
  REQUIRE(tracked.size() == 2);
  CHECK(tracked[0].id == 3);
  CHECK(tracked[0].serial == "LHR-00000001");
  CHECK(tracked[0].receiver == "LHR-00000009");
  CHECK(tracked[1].id == 4);
  CHECK(tracked[1].receiver == "");

  HmdInfo h = d.Hmd();
  CHECK(h.present);
  CHECK_FALSE(h.lighthouse_tracked);
  CHECK(h.model == "Headset Maker");
  CHECK(h.serial == "HMD-00000001");
  CHECK(h.streamer == "streamer_actual");

  // The tracking system name arrives later: the device is read at the next scan.
  props.devices[6].strings[vr::Prop_TrackingSystemName_String] = "lighthouse";
  d.Scan();
  CHECK(d.kind(6) == DeviceKind::Tracked);

  // Channel and receiver are read again; kind and strings are not.
  props.devices[1].strings[vr::Prop_ModeLabel_String] = "14";
  props.devices[1].strings[vr::Prop_SerialNumber_String] = "LHB-00000003";
  props.devices[1].ints[vr::Prop_DeviceClass_Int32] = vr::TrackedDeviceClass_Controller;
  props.devices[3].strings[vr::Prop_ConnectedWirelessDongle_String] = "LHR-00000008";
  props.devices[0].strings[vr::Prop_ModelNumber_String] = "Changed";
  d.Scan();
  CHECK(d.channel(1) == 14);
  CHECK(d.info(1).serial == "LHB-00000001");
  CHECK(d.kind(1) == DeviceKind::Station);
  CHECK(d.receiver(3) == "LHR-00000008");
  CHECK(d.Hmd().model == "Headset Maker");
}

TEST_CASE("devices: streamer falls back to the tracking system name") {
  FakeProps props;
  props.Add(0, "streamer", vr::TrackedDeviceClass_HMD, "HMD-00000001", "Headset");
  Devices d(props);
  d.Scan();
  CHECK(d.Hmd().streamer == "streamer");
  CHECK(d.Hmd().model == "Headset");
}

TEST_CASE("devices: lighthouse-tracked HMD") {
  FakeProps props;
  props.Add(0, "lighthouse", vr::TrackedDeviceClass_HMD, "LHR-00000003", "Lighthouse HMD");
  Devices d(props);
  CHECK_FALSE(d.Hmd().present);
  d.Scan();
  CHECK(d.kind(0) == DeviceKind::Hmd);
  HmdInfo h = d.Hmd();
  CHECK(h.present);
  CHECK(h.lighthouse_tracked);
  CHECK(d.Tracked().empty());
}

TEST_CASE("devices: Frame scans every 45th call") {
  FakeProps props;
  Devices d(props);
  d.Frame();  // call 1 scans
  props.Add(0, "lighthouse", vr::TrackedDeviceClass_GenericTracker, "LHR-00000001");
  for (int i = 0; i < 44; i++) d.Frame();
  CHECK(d.kind(0) == DeviceKind::Unknown);
  d.Frame();  // call 46
  CHECK(d.kind(0) == DeviceKind::Tracked);
}
