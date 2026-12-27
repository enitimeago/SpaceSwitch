#include <algorithm>
#include <cmath>
#include <cstring>
#include <limits>
#include <random>

#include "hosts/steamvr/steamvr_host.h"
#include "third_party/doctest/doctest.h"
#include "tests/unit/steamvr/fakes.h"

using namespace lhsync;
using namespace lhsync::test;

namespace {

void OriginalPose(void *, uint32_t, const vr::DriverPose_t &, uint32_t) {}
void *g_vtable[4] = {nullptr, (void *)&OriginalPose, nullptr, nullptr};
FakeDriverHost g_host{g_vtable};

// Reference arithmetic of the transform.
namespace ref {
vr::HmdQuaternion_t Mul(const vr::HmdQuaternion_t &a, const vr::HmdQuaternion_t &b) {
  return {a.w * b.w - a.x * b.x - a.y * b.y - a.z * b.z, a.w * b.x + a.x * b.w + a.y * b.z - a.z * b.y,
          a.w * b.y - a.x * b.z + a.y * b.w + a.z * b.x, a.w * b.z + a.x * b.y - a.y * b.x + a.z * b.w};
}
void Rotate(const vr::HmdQuaternion_t &q, const double v[3], double out[3]) {
  double ux = q.x, uy = q.y, uz = q.z;
  double cx = uy * v[2] - uz * v[1], cy = uz * v[0] - ux * v[2], cz = ux * v[1] - uy * v[0];
  double dx = uy * cz - uz * cy, dy = uz * cx - ux * cz, dz = ux * cy - uy * cx;
  out[0] = v[0] + 2 * (q.w * cx + dx);
  out[1] = v[1] + 2 * (q.w * cy + dy);
  out[2] = v[2] + 2 * (q.w * cz + dz);
}
void RawPose(const vr::DriverPose_t &p, double pos[3], vr::HmdQuaternion_t &q) {
  double head[3], loc[3], raw[3];
  Rotate(p.qRotation, p.vecDriverFromHeadTranslation, head);
  for (int i = 0; i < 3; i++) loc[i] = p.vecPosition[i] + head[i];
  Rotate(p.qWorldFromDriverRotation, loc, raw);
  for (int i = 0; i < 3; i++) pos[i] = raw[i] + p.vecWorldFromDriverTranslation[i];
  q = Mul(Mul(p.qWorldFromDriverRotation, p.qRotation), p.qDriverFromHeadRotation);
}
void Prepend(const Quat &xq0, const double xt[3], vr::DriverPose_t &p) {
  vr::HmdQuaternion_t xq{xq0.w, xq0.x, xq0.y, xq0.z};
  double wt[3];
  Rotate(xq, p.vecWorldFromDriverTranslation, wt);
  p.qWorldFromDriverRotation = Mul(xq, p.qWorldFromDriverRotation);
  for (int i = 0; i < 3; i++) p.vecWorldFromDriverTranslation[i] = wt[i] + xt[i];
}
}  // namespace ref

vr::HmdQuaternion_t RandomQuat(std::mt19937_64 &rng) {
  std::normal_distribution<double> n(0, 1);
  double w = n(rng), x = n(rng), y = n(rng), z = n(rng), s = std::sqrt(w * w + x * x + y * y + z * z);
  return {w / s, x / s, y / s, z / s};
}

vr::DriverPose_t RandomPose(std::mt19937_64 &rng) {
  std::uniform_real_distribution<double> u(-5, 5);
  vr::DriverPose_t p = MakePose();
  p.qRotation = RandomQuat(rng);
  p.qWorldFromDriverRotation = RandomQuat(rng);
  p.qDriverFromHeadRotation = RandomQuat(rng);
  for (int i = 0; i < 3; i++) {
    p.vecPosition[i] = u(rng);
    p.vecWorldFromDriverTranslation[i] = u(rng);
    p.vecDriverFromHeadTranslation[i] = u(rng) * 0.1;
  }
  return p;
}

// HMD 0, station 1 (2.0, channel 5), tracker 2, station 3 (1.0), other 4.
struct Rig {
  FakeProps props;
  FakeRuntime runtime;
  FakePoseSink sink;
  RecordingEvents events;
  Devices devices{props};
  SteamVrHost host{devices, runtime, &events};

  Rig() {
    props.Add(0, "streamer", vr::TrackedDeviceClass_HMD, "HMD-00000001", "Headset");
    props.Add(1, "lighthouse", vr::TrackedDeviceClass_TrackingReference, "LHB-00000001", "Valve SR Imp", "5");
    props.Add(2, "lighthouse", vr::TrackedDeviceClass_GenericTracker, "LHR-00000001", "Tracker");
    props.Add(3, "lighthouse", vr::TrackedDeviceClass_TrackingReference, "LHB-00000002", "HTC V2-XD/XE", "1");
    props.Add(4, "streamer", vr::TrackedDeviceClass_Controller, "CTL-00000001");
    devices.Scan();
    runtime.driver_host = &g_host;
  }
  void Start() {
    std::string error;
    REQUIRE(host.Start(&sink, &error));
  }
};

bool SamePose(const vr::DriverPose_t &a, const vr::DriverPose_t &b) { return std::memcmp(&a, &b, sizeof a) == 0; }

}  // namespace

TEST_CASE("OnPose: HMD pose passed on with now + poseTimeOffset") {
  Rig r;
  r.Start();
  std::mt19937_64 rng(1);
  vr::DriverPose_t p = RandomPose(rng);
  p.poseTimeOffset = 0.012;
  vr::DriverPose_t before = p;
  CHECK_FALSE(r.host.OnPose(0, p));
  CHECK(SamePose(p, before));
  REQUIRE(r.sink.head.size() == 1);
  CHECK(r.sink.head[0].t == doctest::Approx(1000.012).epsilon(1e-12));
  double pos[3];
  vr::HmdQuaternion_t q;
  ref::RawPose(before, pos, q);
  CHECK(std::fabs(r.sink.head[0].p.x - pos[0]) < 1e-12);
  CHECK(std::fabs(r.sink.head[0].p.y - pos[1]) < 1e-12);
  CHECK(std::fabs(r.sink.head[0].p.z - pos[2]) < 1e-12);
  CHECK(std::fabs(r.sink.head[0].q.w - q.w) < 1e-12);
  CHECK(std::fabs(r.sink.head[0].q.z - q.z) < 1e-12);
  CHECK(r.sink.device.empty());

  // An active transform does not move the HMD.
  Transform x;
  x.active = true;
  x.t = V3{1, 2, 3};
  r.host.Apply(x, true);
  vr::DriverPose_t p2 = before;
  CHECK_FALSE(r.host.OnPose(0, p2));
  CHECK(SamePose(p2, before));

  // Invalid HMD pose: not passed on.
  p2.poseIsValid = false;
  r.host.OnPose(0, p2);
  CHECK(r.sink.head.size() == 2);
}

TEST_CASE("OnPose: station pose stored only when valid, connected, Running_OK, finite, unit quaternion") {
  std::mt19937_64 rng(2);
  vr::DriverPose_t good = RandomPose(rng);
  struct Case {
    const char *name;
    void (*spoil)(vr::DriverPose_t &);
    bool stored;
  };
  const Case cases[] = {
      {"good", [](vr::DriverPose_t &) {}, true},
      {"invalid", [](vr::DriverPose_t &p) { p.poseIsValid = false; }, false},
      {"disconnected", [](vr::DriverPose_t &p) { p.deviceIsConnected = false; }, false},
      {"out of range", [](vr::DriverPose_t &p) { p.result = vr::TrackingResult_Running_OutOfRange; }, false},
      {"calibrating", [](vr::DriverPose_t &p) { p.result = vr::TrackingResult_Calibrating_InProgress; }, false},
      {"nan", [](vr::DriverPose_t &p) { p.vecPosition[1] = std::numeric_limits<double>::quiet_NaN(); }, false},
      {"inf", [](vr::DriverPose_t &p) { p.vecWorldFromDriverTranslation[2] = std::numeric_limits<double>::infinity(); },
       false},
      {"not unit", [](vr::DriverPose_t &p) { p.qRotation = {2, 0, 0, 0}; }, false},
      {"zero", [](vr::DriverPose_t &p) { p.qWorldFromDriverRotation = {0, 0, 0, 0}; }, false},
  };
  for (const Case &c : cases) {
    CAPTURE(c.name);
    Rig r;
    r.Start();
    vr::DriverPose_t p = good;
    c.spoil(p);
    vr::DriverPose_t before = p;
    CHECK_FALSE(r.host.OnPose(1, p));  // no transform, station: unchanged
    CHECK(SamePose(p, before));
    StationSnapshot s;
    CHECK(r.host.Stations(s) == c.stored);
    CHECK(r.sink.device.empty());
    if (!c.stored) continue;
    REQUIRE(s.stations.size() == 1);
    CHECK(s.origin == StationOrigin::Runtime);
    CHECK_FALSE(s.held);
    CHECK(s.settled);
    CHECK(s.epoch == 0);
    CHECK(s.room.empty());
    CHECK(s.stations[0].serial == "LHB-00000001");
    CHECK(s.stations[0].channel == 5);
    CHECK(s.stations[0].generation == Generation::V2);
    double pos[3];
    vr::HmdQuaternion_t q;
    ref::RawPose(good, pos, q);
    CHECK(std::fabs(s.stations[0].p.x - pos[0]) < 1e-12);
    CHECK(std::fabs(s.stations[0].p.y - pos[1]) < 1e-12);
    CHECK(std::fabs(s.stations[0].p.z - pos[2]) < 1e-12);
    M3 R = ToM3(Quat{q.w, q.x, q.y, q.z});
    for (int i = 0; i < 3; i++)
      for (int j = 0; j < 3; j++) CHECK(std::fabs(s.stations[0].R.m[i][j] - R.m[i][j]) < 1e-12);
  }
}

TEST_CASE("OnPose: 1.0 station has no channel; raw poses at install are stored") {
  Rig r;
  r.runtime.raw.resize(8);
  vr::TrackedDevicePose_t &t = r.runtime.raw[3];
  t.bPoseIsValid = true;
  t.bDeviceIsConnected = true;
  t.eTrackingResult = vr::TrackingResult_Running_OK;
  // 90 degrees about +y, at (1, 2, 3).
  double m[3][4] = {{0, 0, 1, 1}, {0, 1, 0, 2}, {-1, 0, 0, 3}};
  for (int i = 0; i < 3; i++)
    for (int j = 0; j < 4; j++) t.mDeviceToAbsoluteTracking.m[i][j] = (float)m[i][j];
  r.runtime.raw[1] = t;
  r.runtime.raw[1].bPoseIsValid = false;  // not stored
  r.Start();
  StationSnapshot s;
  REQUIRE(r.host.Stations(s));
  REQUIRE(s.stations.size() == 1);
  CHECK(s.stations[0].serial == "LHB-00000002");
  CHECK(s.stations[0].generation == Generation::V1);
  CHECK(s.stations[0].channel == 0);
  CHECK(s.stations[0].p.x == doctest::Approx(1));
  CHECK(s.stations[0].p.z == doctest::Approx(3));
  CHECK(s.stations[0].R.m[0][2] == doctest::Approx(1));
  CHECK(s.stations[0].R.m[2][0] == doctest::Approx(-1));
}

TEST_CASE("OnPose: tracked device pose passed to the sink") {
  Rig r;
  r.Start();
  std::mt19937_64 rng(3);
  vr::DriverPose_t p = RandomPose(rng);
  p.poseTimeOffset = -0.004;
  vr::DriverPose_t before = p;
  CHECK_FALSE(r.host.OnPose(2, p));
  CHECK(SamePose(p, before));
  REQUIRE(r.sink.device.size() == 1);
  CHECK(r.sink.device[0].device == 2);
  CHECK(r.sink.device[0].t == doctest::Approx(999.996).epsilon(1e-12));
  double pos[3];
  vr::HmdQuaternion_t q;
  ref::RawPose(before, pos, q);
  CHECK(std::fabs(r.sink.device[0].p.x - pos[0]) < 1e-12);
  CHECK(std::fabs(r.sink.device[0].q.x - q.x) < 1e-12);
  CHECK(r.sink.head.empty());

  // Not Running_OK or not valid: not passed on.
  p.result = vr::TrackingResult_Running_OutOfRange;
  r.host.OnPose(2, p);
  p = before;
  p.poseIsValid = false;
  r.host.OnPose(2, p);
  CHECK(r.sink.device.size() == 1);

  // Another tracking system: nothing.
  p = before;
  CHECK_FALSE(r.host.OnPose(4, p));
  CHECK(SamePose(p, before));
  CHECK(r.sink.device.size() == 1);
}

TEST_CASE("OnPose: transform prepended when active, as the reference on 10,000 random poses") {
  Rig r;
  r.Start();
  std::mt19937_64 rng(4);
  std::uniform_real_distribution<double> u(-3, 3);
  double worst = 0;
  for (int i = 0; i < 10000; i++) {
    vr::HmdQuaternion_t xq = RandomQuat(rng);
    Transform x;
    x.active = true;
    x.q = Quat{xq.w, xq.x, xq.y, xq.z};
    x.t = V3{u(rng), u(rng), u(rng)};
    double xt[3] = {x.t.x, x.t.y, x.t.z};
    r.host.Apply(x, i % 2 == 0);
    vr::DriverPose_t p = RandomPose(rng);
    vr::DriverPose_t e = p;
    ref::Prepend(x.q, xt, e);
    uint32_t device = i % 2 ? 1 : 2;  // stations are moved as well
    REQUIRE(r.host.OnPose(device, p));
    const double a[7] = {p.qWorldFromDriverRotation.w, p.qWorldFromDriverRotation.x, p.qWorldFromDriverRotation.y,
                         p.qWorldFromDriverRotation.z, p.vecWorldFromDriverTranslation[0],
                         p.vecWorldFromDriverTranslation[1], p.vecWorldFromDriverTranslation[2]};
    const double b[7] = {e.qWorldFromDriverRotation.w, e.qWorldFromDriverRotation.x, e.qWorldFromDriverRotation.y,
                         e.qWorldFromDriverRotation.z, e.vecWorldFromDriverTranslation[0],
                         e.vecWorldFromDriverTranslation[1], e.vecWorldFromDriverTranslation[2]};
    for (int k = 0; k < 7; k++) worst = std::max(worst, std::fabs(a[k] - b[k]));
    // The rest of the pose is untouched.
    CHECK(p.poseIsValid);
    CHECK(p.vecPosition[0] == e.vecPosition[0]);
    CHECK(p.qRotation.w == e.qRotation.w);
  }
  CHECK(worst < 1e-12);
  HostStats st = r.host.Stats();
  CHECK(st.section == "tap");
  double moved = -1;
  for (auto &n : st.numbers)
    if (n.first == "moved") moved = n.second;
  CHECK(moved == 10000);
}

TEST_CASE("OnPose: hidden for the first 20 s when not active and hide_unplaced is set") {
  Rig r;
  r.Start();
  std::mt19937_64 rng(5);
  vr::DriverPose_t good = RandomPose(rng);
  Transform none;

  // hide_unplaced not set: passed on unchanged.
  r.host.Apply(none, false);
  vr::DriverPose_t p = good;
  CHECK_FALSE(r.host.OnPose(2, p));
  CHECK(SamePose(p, good));

  r.host.Apply(none, true);
  p = good;
  CHECK(r.host.OnPose(2, p));
  CHECK_FALSE(p.poseIsValid);
  CHECK(p.result == vr::TrackingResult_Running_OutOfRange);

  // Base stations are never hidden.
  p = good;
  CHECK_FALSE(r.host.OnPose(1, p));
  CHECK(SamePose(p, good));
  CHECK_FALSE(r.host.OnPose(3, p));

  r.runtime.now += 19.9;
  p = good;
  CHECK(r.host.OnPose(2, p));
  CHECK_FALSE(p.poseIsValid);

  r.runtime.now += 0.2;  // 20.1 s after the first hidden pose
  p = good;
  CHECK_FALSE(r.host.OnPose(2, p));
  CHECK(SamePose(p, good));

  // An active transform restarts the window.
  Transform x;
  x.active = true;
  r.host.Apply(x, true);
  r.host.Apply(none, true);
  p = good;
  CHECK(r.host.OnPose(2, p));
  CHECK_FALSE(p.poseIsValid);
}

TEST_CASE("steamvr host: warnings, stats, start and stop") {
  {
    Rig r;
    r.runtime.change_setting = true;
    r.runtime.space_calibrator = true;
    r.host.Init();
    auto w = r.host.Warnings();
    REQUIRE(w.size() == 2);
    CHECK(w[0] == "restart_steamvr");
    CHECK(w[1] == "space_calibrator_loaded");
    REQUIRE(!r.events.lines.empty());
    CHECK(r.events.lines[0] == "steamvr.setting_changed key=steamvr.activateMultipleDrivers value=true");
  }
  {
    Rig r;
    r.host.Init();
    CHECK(r.host.Warnings().empty());
    CHECK_FALSE(r.host.tap_installed());
    HostStats st = r.host.Stats();
    CHECK(st.section == "tap");
    REQUIRE(st.flags.size() == 1);
    CHECK(st.flags[0].first == "installed");
    CHECK_FALSE(st.flags[0].second);
    r.Start();
    CHECK(r.host.tap_installed());
    CHECK(r.host.Stats().flags[0].second);
    CHECK(g_vtable[1] != (void *)&OriginalPose);
    r.host.Stop();
    CHECK_FALSE(r.host.tap_installed());
    CHECK(g_vtable[1] == (void *)&OriginalPose);
  }
  {
    Rig r;
    r.runtime.driver_host = nullptr;
    std::string error;
    CHECK_FALSE(r.host.Start(&r.sink, &error));
    CHECK_FALSE(error.empty());
  }
}
