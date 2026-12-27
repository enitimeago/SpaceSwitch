// SPDX-License-Identifier: AGPL-3.0-only
// The LHSync camera engine (LHSyncCameras.cpp) with LHSync's real service and alignment engine, over fake SteamVR
// properties and a fake headset module on loopback. LHSync's simulator makes what the module's cameras see and how
// the devices move, in real time. How the engine shares the poses with Lighthouse calibration is up to the adapter:
// see CameraAdapterTest.
#include "LHSyncCameras.h"
#include "core/engine/headset_state.h"
#include "core/engine/settings.h"
#include "core/link/protocol.h"
#include "core/util/device_id.h"
#include "core/util/files.h"
#include "platform/clock.h"
#include "platform/process.h"
#include "service/headset_registry.h"
#include "third_party/doctest/doctest.h"
#include "tools/fake_headset/fake_headset.h"
#include "tools/sim/sim.h"
#include <cmath>
#include <filesystem>
#include <map>

using namespace qlhs;
using lhsync::Quat;
using lhsync::V3;
using lhsync::fakeheadset::FakeHeadset;
using lhsync::platform::MonotonicSeconds;

namespace {
const uint32_t Headset = 0, Tracker = 3, Station1 = 7, Station2 = 8;

struct FakeProps : lhsync::DeviceProps {
  struct Device { int deviceClass; std::string system, serial, model, actual; };
  std::map<uint32_t, Device> devices;
  bool Exists(uint32_t id) override { return devices.count(id) != 0; }
  std::string String(uint32_t id, vr::ETrackedDeviceProperty prop) override {
    if (!Exists(id)) return "";
    const auto& d = devices[id];
    switch (prop) {
      case vr::Prop_TrackingSystemName_String: return d.system;
      case vr::Prop_ActualTrackingSystemName_String: return d.actual;
      case vr::Prop_SerialNumber_String: return d.serial;
      case vr::Prop_ModelNumber_String: return d.model;
      case vr::Prop_ModeLabel_String: return id == Station1 ? "1" : id == Station2 ? "2" : "";
      default: return "";
    }
  }
  bool Int32(uint32_t id, vr::ETrackedDeviceProperty prop, int32_t* out) override {
    if (!Exists(id) || prop != vr::Prop_DeviceClass_Int32) return false;
    *out = devices[id].deviceClass;
    return true;
  }
  bool Float(uint32_t, vr::ETrackedDeviceProperty, float*) override { return false; }
  bool Bool(uint32_t, vr::ETrackedDeviceProperty, bool*) override { return false; }
  uint64_t Container(uint32_t id) override { return id + 1; }
};
const FakeProps::Device Frame{vr::TrackedDeviceClass_HMD, "cv", "FRAME-1", "Steam Frame", "vrlink"};
const FakeProps::Device QuestPro{vr::TrackedDeviceClass_HMD, "oculus", "QUEST-1", "Meta Quest Pro", "oculus_virtualdesktop"};
const FakeProps::Device Quest3{vr::TrackedDeviceClass_HMD, "oculus", "QUEST-2", "Meta Quest 3", "oculus_virtualdesktop"};
const FakeProps::Device Placeholder{vr::TrackedDeviceClass_HMD, "vrlink", "NONE", "Disconnected VRLink Headset", ""};
const FakeProps::Device Wired{vr::TrackedDeviceClass_HMD, "somecable", "WIRED-1", "Some Cable Headset", ""};

struct Session {
  FakeHeadset module;
  FakeProps props;
  std::atomic<bool> blocked{false};
  std::string dir;
  std::unique_ptr<LHSyncCameras> cameras;

  // payload: the module's camera calibration.
  explicit Session(const std::string& name, const FakeProps::Device& headset, const std::string& payload = "",
                   double otherHeadsetRetry = 60) {
    lhsync::fakeheadset::FakeHeadsetConfig config;
    config.model = "Steam Frame";
    config.part = "2.0.1";
    config.payload = payload;
    std::string error;
    REQUIRE_MESSAGE(module.Start(config, &error), error);
    props.devices[Headset] = headset;
    const auto id = name + "-" + std::to_string(lhsync::platform::CurrentPid());
    dir = (std::filesystem::temp_directory_path() / "spaceswitch_lhsync_test" / id).string();
    lhsync::ServiceOptions options;
    options.data_dir = dir;
    options.endpoint_name = "SpaceSwitchCamerasTest-" + id;
    options.discovery_targets = {"127.0.0.1:" + std::to_string(module.udp_port())};
    options.link_udp_port = module.udp_port();
    options.link_reply_window_s = 0.3;
    options.openhouse_room = options.builtin_imu = false;
    cameras = std::make_unique<LHSyncCameras>(props, [this] { return blocked.load(); }, [](const std::string& s) { MESSAGE(s); });
    REQUIRE_MESSAGE(cameras->Run(options, {{"192.0.2.1"}, false, false, false, otherHeadsetRetry}, &error), error);
  }
  ~Session() {
    cameras.reset();
    std::error_code ec;
    std::filesystem::remove_all(dir, ec);
  }
  // As the adapter does.
  bool Align(uint32_t id, vr::DriverPose_t& pose) {
    std::lock_guard<std::recursive_mutex> l(cameras->Mutex());
    return cameras->AlignPose(id, pose);
  }
  bool Until(double seconds, const std::function<bool()>& done) {
    for (const double end = MonotonicSeconds() + seconds; MonotonicSeconds() < end; lhsync::platform::SleepMs(5)) {
      cameras->RunFrame();
      if (done()) return true;
    }
    return false;
  }
  bool Connected() { return cameras->State().connecting; }
};

TEST_CASE("SteamVR's settings are only for the first start, and LHSync stays on") {
  Session s("settings", Frame);
  lhsync::Settings saved;
  REQUIRE(lhsync::LoadSettings(s.dir, saved, nullptr));
  CHECK(saved.hosts == std::vector<std::string>{"192.0.2.1"});
  CHECK(!saved.level_with_imu);
  s.cameras->Shutdown();

  saved.hosts = {"192.0.2.2"};
  saved.level_with_imu = true;
  saved.enabled = saved.hide_unplaced = false;
  REQUIRE(lhsync::SaveSettings(s.dir, saved, nullptr));
  lhsync::ServiceOptions options;
  options.data_dir = s.dir;
  options.endpoint_name = "SpaceSwitchCamerasTest-again-" + std::to_string(lhsync::platform::CurrentPid());
  options.openhouse_room = options.builtin_imu = false;
  LHSyncCameras again(s.props, [] { return true; }, [](const std::string&) {});
  REQUIRE(again.Run(options, {{"192.0.2.1"}, false, true, false}, nullptr));
  REQUIRE(lhsync::LoadSettings(s.dir, saved, nullptr));
  CHECK(saved.hosts == std::vector<std::string>{"192.0.2.2"});
  CHECK(saved.level_with_imu);
  CHECK(!saved.record_sessions);
  CHECK(saved.enabled);
  CHECK(saved.hide_unplaced);
}

Quat Conj(Quat q) { return {q.w, -q.x, -q.y, -q.z}; }
V3 Turn(const Quat& q, V3 v) { return ToM3(q) * v; }
vr::HmdQuaternion_t ToVr(const Quat& q) { return {q.w, q.x, q.y, q.z}; }
void ToVr(V3 v, double out[3]) { out[0] = v.x; out[1] = v.y; out[2] = v.z; }

// A pose that is at p, q once SteamVR has applied its two offsets, neither of which is trivial.
const Quat World = lhsync::ToQuat(lhsync::FromRotVec({0.2, -1.1, 0.3})), FromHead = lhsync::ToQuat(lhsync::FromRotVec({-0.4, 0.1, 0.9}));
const V3 WorldAt{1.5, -0.3, 0.7}, HeadAt{0.02, 0.05, -0.1};
vr::DriverPose_t MakePose(V3 p, const Quat& q) {
  vr::DriverPose_t pose{};
  const Quat device = Conj(World) * q * Conj(FromHead);
  pose.qWorldFromDriverRotation = ToVr(World);
  ToVr(WorldAt, pose.vecWorldFromDriverTranslation);
  pose.qDriverFromHeadRotation = ToVr(FromHead);
  ToVr(HeadAt, pose.vecDriverFromHeadTranslation);
  pose.qRotation = ToVr(device);
  ToVr(Turn(Conj(World), p - WorldAt) - Turn(device, HeadAt), pose.vecPosition);
  pose.result = vr::TrackingResult_Running_OK;
  pose.poseIsValid = pose.deviceIsConnected = true;
  return pose;
}
// Where SteamVR puts the device.
V3 Place(const vr::DriverPose_t& pose) {
  auto q = [](const vr::HmdQuaternion_t& v) { return Quat{v.w, v.x, v.y, v.z}; };
  auto v = [](const double* a) { return V3{a[0], a[1], a[2]}; };
  return Turn(q(pose.qWorldFromDriverRotation), v(pose.vecPosition) + Turn(q(pose.qRotation), v(pose.vecDriverFromHeadTranslation))) +
    v(pose.vecWorldFromDriverTranslation);
}
bool Same(const vr::DriverPose_t& a, const vr::DriverPose_t& b) { return !std::memcmp(&a, &b, sizeof a); }
}

TEST_CASE("which headsets the cameras can be used with") {
  auto fit = [](const char* system, const char* actual, const char* model, bool any = false) {
    return FitHeadset({system, actual, model, "", "", ""}, any);
  };
  CHECK(fit("cv", "vrlink", "Steam Frame") == HeadsetFit::Supported);
  CHECK(fit("cv", "vrlink", "Deckard MP") == HeadsetFit::Supported);
  CHECK(fit("oculus", "", "Meta Quest Pro") == HeadsetFit::Supported);
  CHECK(fit("oculus", "oculus_virtualdesktop", "Some Newer Headset") == HeadsetFit::Supported);
  CHECK(fit("alvr_server", "", "Whatever It Emulates") == HeadsetFit::Supported);
  CHECK(fit("vrlink", "", "Disconnected VRLink Headset") == HeadsetFit::Unsupported);
  CHECK(fit("vrlink", "", "Some Other Headset", true) == HeadsetFit::Supported);
  CHECK(fit("somecable", "", "Some Cable Headset") == HeadsetFit::Wired);
  CHECK(fit("lighthouse", "", "Index", true) == HeadsetFit::Wired);
}

TEST_CASE("which headset's cameras may be used with it") {
  auto model = [](const char* system, const char* actual, const char* name, bool any = false) {
    return RequiredModel({system, actual, name, "", "", ""}, any);
  };
  CHECK(model("cv", "vrlink", "Steam Frame") == "Steam Frame");
  CHECK(model("cv", "vrlink", "Deckard MP") == "Steam Frame");
  CHECK(model("oculus", "", "Meta Quest 3") == "Quest 3");
  CHECK(model("oculus", "", "Meta Quest 3S") == "Quest 3S");
  CHECK(model("oculus", "oculus_virtualdesktop", "Meta Quest Pro") == "Quest Pro");
  // These names don't tell.
  CHECK(model("oculus", "oculus_virtualdesktop", "Meta Quest 3") == "");
  CHECK(model("alvr_server", "", "Meta Quest Pro") == "");
  CHECK(model("cv", "vrlink", "Steam Frame", true) == "");
}

// The Steam Frame has been aligned here before, so LHSync has an alignment for it as soon as it is linked.
void AlignedBefore(Session& s) {
  s.props.devices[Tracker] = {vr::TrackedDeviceClass_GenericTracker, "lighthouse", "LHR-00000001", "Tracker", ""};
  s.props.devices[Station1] = {vr::TrackedDeviceClass_TrackingReference, "lighthouse", "LHB-00000001", "Station", ""};
  s.props.devices[Station2] = {vr::TrackedDeviceClass_TrackingReference, "lighthouse", "LHB-00000002", "Station", ""};
  lhsync::HeadsetState state;
  for (const auto& [id, serial, at] : {std::tuple{Station1, "LHB-00000001", V3{-2.4, 2.3, -2.4}}, {Station2, "LHB-00000002", V3{2.4, 2.0, 2.1}}}) {
    auto pose = MakePose(at, {1, 0, 0, 0});
    s.Align(id, pose);
    state.stations[lhsync::DeviceId(serial)] = at + V3{1, 0, 2};
  }
  const auto key = lhsync::HeadsetKey("Steam Frame", lhsync::DeviceId(lhsync::fakeheadset::FakeHeadsetConfig().serial));
  REQUIRE(lhsync::SaveHeadsetState(lhsync::HeadsetStatePath(s.dir, key), state, false));
}

TEST_CASE("a saved alignment is used at once, and kept when the headset sleeps") {
  Session s("saved", Frame);
  AlignedBefore(s);
  CHECK(s.Until(10, [&] { return s.cameras->State().holding; }));
  s.module.Stop();
  CHECK(s.Until(15, [&] { return !s.Connected(); }));
  CHECK(!s.Until(1, [&] { return !s.cameras->State().holding; }));
}

TEST_CASE("a Steam Frame left awake isn't used for a Quest Pro") {
  Session s("other", QuestPro, "", 3);
  AlignedBefore(s);
  bool claimed = false, touched = false;
  const auto watch = [&] {
    auto pose = MakePose({1, 1, 1}, {1, 0, 0, 0});
    touched = touched || s.Align(Tracker, pose);
    const auto state = s.cameras->State();
    claimed = claimed || state.connecting || state.hiding || state.holding;
  };
  CHECK(s.Until(10, [&] { watch(); return s.module.connected(); }));
  CHECK(s.Until(2, [&] { watch(); return !s.module.connected(); }));
  CHECK(s.Until(15, [&] { watch(); return s.module.connections() >= 2; }));
  // It goes to sleep, as the Camera tab suggests.
  s.module.Stop();
  s.Until(3, [&] { watch(); return false; });
  CHECK(!claimed);
  CHECK(!touched);
  CHECK(s.cameras->State().availability == alignment::CameraAvailability::Available);
}

// Blocked, LHSync's worker never calls Apply, so the test can, one tick at a time.
struct ByHand : Session {
  using List = std::vector<std::string>;
  lhsync::Transform ours, theirs;
  explicit ByHand(const std::string& name) : Session(name, QuestPro, "", -20) {  // -20: the warning is over at once
    blocked = true;
    props.devices[Tracker] = {vr::TrackedDeviceClass_GenericTracker, "lighthouse", "LHR-00000001", "Tracker", ""};
    ours.active = theirs.active = true;
    ours.t = {1, 0, 0};
    theirs.t = {5, 0, 0};
    Until(1, [] { return false; });
    std::string bound;
    REQUIRE(cameras->BoundHeadset(bound));
    Answered("Quest Pro");
    Tick(ours, true);
    Tick(ours, true);
    REQUIRE(Offset() == doctest::Approx(1));
    REQUIRE(Host().Warnings().empty());
    Tick(ours, false);
  }
  lhsync::Host& Host() { return (lhsync::Host&)*cameras; }  // a private base, which only this cast reaches
  void Tick(const lhsync::Transform& x, bool linked) { Host().Apply(x, linked); }
  std::string File() { return dir + "/headsets.json"; }
  void Answered(const std::string& model) {
    lhsync::HeadsetRegistry registry;
    registry.Load(File(), nullptr);
    lhsync::RegistryEntry entry;
    entry.id = lhsync::DeviceId(model);
    entry.model = model;
    entry.address = model == "Quest Pro" ? "192.0.2.3" : "192.0.2.4";
    entry.last_used = lhsync::platform::WallSeconds();
    registry.Remember(entry);
    REQUIRE(registry.Save());
  }
  void Unreadable() { std::filesystem::remove(File()); }
  // How far the tracker is moved. 0 if it isn't.
  double Offset() {
    auto pose = MakePose({1, 1, 1}, {1, 0, 0, 0});
    Align(Tracker, pose);
    return Place(pose).x - 1;
  }
};

TEST_CASE("another headset's alignment is never used, and stays protected") {
  ByHand s("race");
  // LHSync has loaded it, but hasn't reported the link yet.
  s.Tick(s.theirs, false);
  CHECK(s.Offset() == doctest::Approx(1));
  s.Answered("Steam Frame");
  s.Tick(s.theirs, true);
  CHECK(s.Offset() == doctest::Approx(1));
  s.Tick(s.theirs, true);
  CHECK(s.Offset() == doctest::Approx(0));
  CHECK(s.Host().Warnings() == ByHand::List{"other_alignment"});
  s.Tick(s.theirs, false);
  s.Tick(s.theirs, false);
  CHECK(s.Offset() == doctest::Approx(0));
  CHECK(s.Host().Warnings() == ByHand::List{"other_alignment"});
  // The link is reported, but LHSync hasn't loaded its alignment yet.
  s.Answered("Quest Pro");
  s.Tick(s.theirs, true);
  CHECK(s.Offset() == doctest::Approx(0));
  s.Tick(s.ours, true);
  CHECK(s.Offset() == doctest::Approx(1));
  CHECK(s.Host().Warnings().empty());
}

TEST_CASE("a link that was too short to be reported") {
  ByHand s("short");
  SUBCASE("to another headset") {
    s.Answered("Steam Frame");
    SUBCASE("its alignment comes at once") {}
    SUBCASE("ours is dropped first") { s.Tick({}, false); }
    for (int i = 0; i < 3; ++i) {
      s.Tick(s.theirs, false);
      CHECK(s.Offset() == doctest::Approx(0));
    }
    CHECK(s.Host().Warnings() == ByHand::List{"other_alignment"});
  }
  SUBCASE("to ours, reported once") {
    s.Answered("Quest Pro");
    s.Tick(s.ours, true);
    s.Tick(s.ours, false);
    CHECK(s.Offset() == doctest::Approx(1));
    CHECK(s.Host().Warnings().empty());
  }
  SUBCASE("there was none, and ours changes, as when SteamVR is recentered") {
    s.ours.t = {2, 0, 0};
    s.Tick(s.ours, false);
    s.Tick(s.ours, false);
    CHECK(s.Offset() == doctest::Approx(2));
    CHECK(s.Host().Warnings().empty());
  }
}

TEST_CASE("a headset that can't be told yet has to wait") {
  ByHand s("unread");
  s.Unreadable();
  s.Tick(s.theirs, true);
  CHECK(s.Offset() == doctest::Approx(1));
  CHECK(!s.Connected());
  CHECK(s.Host().Warnings() == ByHand::List{"other_alignment"});
  SUBCASE("it is another one") {
    s.Answered("Steam Frame");
    s.Tick(s.theirs, true);
    CHECK(s.Offset() == doctest::Approx(0));
  }
  SUBCASE("the link ends first") {
    s.Tick(s.theirs, false);
    s.Tick(s.theirs, false);
    CHECK(s.Offset() == doctest::Approx(0));
    CHECK(s.Host().Warnings() == ByHand::List{"other_alignment"});
  }
  SUBCASE("there is no telling") {
    s.Until(1.2, [] { return false; });
    s.Tick(s.ours, true);
    CHECK(s.Offset() == doctest::Approx(1));
    CHECK(s.cameras->State().holding);
    CHECK(s.Host().Warnings().empty());
  }
}

TEST_CASE("Virtual Desktop's Quest 3 can be any headset") {
  Session s("any", Quest3);
  CHECK(s.Until(10, [&] { return s.Connected(); }));
}

TEST_CASE("nothing changes halfway through a pose") {
  Session s("halfway", Frame);
  {
    std::lock_guard<std::recursive_mutex> pose(s.cameras->Mutex());
    REQUIRE(s.Until(10, [&] { return s.module.connected(); }));
    CHECK(!s.Until(1, [&] { return s.Connected(); }));
  }
  CHECK(s.Until(10, [&] { return s.Connected(); }));
}

TEST_CASE("a wired headset never reaches for a headset module") {
  Session s("wired", Wired);
  CHECK(!s.Until(2, [&] { return s.module.discovery_requests() > 0; }));
  const auto state = s.cameras->State();
  CHECK(state.running);
  CHECK(!state.connecting);
  CHECK(state.availability == alignment::CameraAvailability::WiredHeadset);
  std::string bound;
  CHECK(s.cameras->BoundHeadset(bound));
  CHECK(bound == "WIRED-1");
  auto pose = MakePose({1, 1, 1}, {1, 0, 0, 0});
  const auto before = pose;
  CHECK(!s.Align(Tracker, pose));
  CHECK(Same(pose, before));
}

TEST_CASE("Steam Link's placeholder gives way to the real headset") {
  Session s("placeholder", Placeholder);
  std::string bound;
  CHECK(!s.Until(1.5, [&] { return s.module.discovery_requests() > 0; }));
  CHECK(s.cameras->State().availability == alignment::CameraAvailability::UnsupportedHeadset);
  CHECK(!s.cameras->BoundHeadset(bound));
  s.props.devices[Headset] = Frame;
  CHECK(s.Until(10, [&] { return s.Connected(); }));
  CHECK(s.cameras->State().availability == alignment::CameraAvailability::Available);
  CHECK(s.cameras->BoundHeadset(bound));
  CHECK(bound == "FRAME-1");
}

TEST_CASE("blocked: the link is dropped, and comes back") {
  Session s("blocked", Frame);
  REQUIRE(s.Until(10, [&] { return s.Connected(); }));
  s.blocked = true;
  CHECK(s.Until(5, [&] { return !s.Connected() && !s.module.connected(); }));
  s.blocked = false;
  CHECK(s.Until(10, [&] { return s.Connected(); }));
  s.cameras->Shutdown();
  CHECK(!s.cameras->State().running);
}

TEST_CASE("a simulated session aligns") {
  std::string rig, error;
  REQUIRE(lhsync::ReadFile("tests/rigs/frame_like.json", rig));
  lhsync::sim::Scenario scenario;
  REQUIRE_MESSAGE(lhsync::sim::ParseScenario(R"({"name": "live", "rig": "frame_like", "seed": 1, "duration_s": 300,
    "alignment": {"yaw_deg": 37.0, "t_m": [-2.3, 0.0, -2.5]},
    "stations": [{"serial": "LHB-00000001", "p_m": [-2.4, 2.3, -2.4], "aim_m": [0, 1, 0], "channel": 1},
                 {"serial": "LHB-00000002", "p_m": [2.4, 2.0, 2.1], "aim_m": [0, 1, 0], "channel": 2}]})", scenario, &error), error);
  lhsync::sim::Simulator sim;
  REQUIRE_MESSAGE(sim.Init(scenario, rig, &error), error);

  Session s("aligns", Frame, rig);
  s.props.devices[Tracker] = {vr::TrackedDeviceClass_GenericTracker, "lighthouse", "LHR-00000001", "Tracker", ""};
  s.props.devices[Station1] = {vr::TrackedDeviceClass_TrackingReference, "lighthouse", "LHB-00000001", "Station", ""};
  s.props.devices[Station2] = {vr::TrackedDeviceClass_TrackingReference, "lighthouse", "LHB-00000002", "Station", ""};

  // Base stations report once, before anything has looked at the devices: one to the cameras, one before they started.
  const Quat level{1, 0, 0, 0};
  vr::DriverPose_t station1{};
  V3 station1At;
  for (const auto& station : sim.Snapshot(0).stations) {
    auto pose = MakePose(station.p, lhsync::ToQuat(station.R));
    if (station.channel == 1) { station1 = pose; station1At = station.p; }
    if (station.channel == 1) CHECK(!s.Align(Station1, pose));
    else {
      std::vector<vr::TrackedDevicePose_t> raw(vr::k_unMaxTrackedDeviceCount);
      auto& seen = raw[Station2];
      for (int r = 0; r < 3; r++) {
        for (int c = 0; c < 3; c++) seen.mDeviceToAbsoluteTracking.m[r][c] = static_cast<float>(station.R.m[r][c]);
      }
      seen.mDeviceToAbsoluteTracking.m[0][3] = static_cast<float>(station.p.x);
      seen.mDeviceToAbsoluteTracking.m[1][3] = static_cast<float>(station.p.y);
      seen.mDeviceToAbsoluteTracking.m[2][3] = static_cast<float>(station.p.z);
      seen.eTrackingResult = vr::TrackingResult_Running_OK;
      seen.bPoseIsValid = seen.bDeviceIsConnected = true;
      s.cameras->StoreRawPoses(raw.data(), vr::k_unMaxTrackedDeviceCount);
    }
  }
  REQUIRE(s.Until(10, [&] { return s.Connected(); }));
  {
    auto tracker = MakePose({0, 1, 0}, level), station = station1;
    const auto before = station;
    CHECK(s.Align(Tracker, tracker));
    CHECK(!tracker.poseIsValid);
    CHECK(!s.Align(Station1, station));
    CHECK(Same(station, before));
    const auto state = s.cameras->State();
    CHECK(state.hiding);
    CHECK(!state.holding);
  }

  // The fake module's clock runs 1000 s ahead of this one.
  const double start = MonotonicSeconds();
  const double poseDelay = scenario.noise.pose_delay_s;
  double before = 0, nextPose = 0, worst = 0;
  int compared = 0;
  unsigned sequence = 0;
  bool headsetTouched = false;
  double alignedAt = -1;
  auto step = [&] {
    const double t = MonotonicSeconds() - start;
    if (t >= nextPose) {
      nextPose = t + 1.0 / 90;
      const auto head = sim.Head(t + poseDelay);
      auto pose = MakePose(head.p, lhsync::ToQuat(head.R));
      const auto sent = pose;
      headsetTouched = headsetTouched || s.Align(Headset, pose) || !Same(pose, sent);
      // Worn at the waist. World is the headset's space, as nothing recenters it.
      const V3 waist = sim.Head(t).p + V3{0, -0.75, 0.1};
      auto worn = MakePose(sim.TrueAlignment(t).Inverse().Apply(waist), level);
      if (s.Align(Tracker, worn) && worn.poseIsValid) {
        if (alignedAt < 0) alignedAt = t;
        // It slides into place at first.
        if (t > alignedAt + 5) { worst = std::max(worst, norm(Place(worn) - waist)); compared++; }
      }
    }
    for (const int camera : sim.Cameras()) {
      std::vector<double> shorts, longs;
      sim.FrameTimes(camera, before, t, shorts, longs);
      for (const double at : shorts) {
        auto frame = sim.MakeShortFrame(camera, at);
        frame.seq = ++sequence;
        frame.t_us = static_cast<int64_t>((start + at + 1000) * 1e6);
        std::string line = lhsync::FormatFrame(frame);
        while (!line.empty() && line.back() == '\n') line.pop_back();
        s.module.Send(line);
      }
    }
    before = t;
    return alignedAt >= 0 && t > alignedAt + 8;
  };
  if (!s.Until(30, step)) {
    std::string log;
    lhsync::ReadFile(s.dir + "/lhsync.log", log);
    FAIL("no alignment. LHSync's log:\n" << log);
  }
  INFO("aligned after " << alignedAt << " s, then off by at most " << worst * 100 << " cm");
  CHECK(alignedAt > 0);
  CHECK(compared > 100);
  CHECK(worst < 0.05);
  CHECK(!headsetTouched);
  MESSAGE("aligned after " << alignedAt << " s, then off by at most " << worst * 100 << " cm");
  CHECK(s.cameras->State().holding);

  // The stations move with the trackers.
  auto station = station1;
  CHECK(s.Align(Station1, station));
  CHECK(norm(Place(station) - sim.TrueAlignment(20).Apply(station1At)) < 0.08);

  // The module goes away: the alignment stays.
  s.module.Stop();
  CHECK(s.Until(15, [&] { return !s.Connected(); }));
  CHECK(s.cameras->State().holding);
  auto held = MakePose({0, 1, 0}, level);
  CHECK(s.Align(Tracker, held));
  CHECK(held.poseIsValid);

  s.cameras->Shutdown();
  auto after = MakePose({0, 1, 0}, level);
  const auto untouched = after;
  CHECK(!s.Align(Tracker, after));
  CHECK(Same(after, untouched));
}
