#include "hosts/monado/monado_host.h"

#include <chrono>
#include <cmath>
#include <thread>

#include "core/util/files.h"
#include "platform/clock.h"
#include "tests/unit/monado/fakes.h"
#include "tests/unit/monado/test_files.h"
#include "third_party/doctest/doctest.h"

using namespace lhsync;
using namespace lhsync::monado;
using namespace lhsync::monado_test;

namespace {

Quat AxisAngle(V3 axis, double deg) {
  double n = norm(axis), h = deg / 2 / kDeg;
  return Quat{std::cos(h), axis.x / n * std::sin(h), axis.y / n * std::sin(h), axis.z / n * std::sin(h)};
}

void CheckPose(V3 p, const Quat &q, const Rigid &want, double eps = 2e-5) {
  CHECK(norm(p - want.p) < eps);
  CHECK(QuatDeg(Normalized(q), Normalized(want.q)) < 0.01);
}

// A host connected to rt with its session running: Step(t0) connects, Step(t0 + 0.004) begins the session.
void Connect(MonadoHost &h, double t0) {
  h.Step(t0);
  h.Step(t0 + 0.004);
}

Transform X(const Quat &q, V3 t) {
  Transform x;
  x.active = true;
  x.q = q;
  x.t = t;
  return x;
}

size_t Sets(const std::shared_ptr<FakeRuntime> &rt) {
  std::lock_guard<std::mutex> g(rt->m);
  return rt->sets.size();
}

Rigid OriginOffset(const std::shared_ptr<FakeRuntime> &rt, size_t o) {
  std::lock_guard<std::mutex> g(rt->m);
  return rt->origins[o].offset;
}

template <class F>
bool WaitFor(F f, double s) {
  double until = platform::MonotonicSeconds() + s;
  while (!f()) {
    if (platform::MonotonicSeconds() > until) return false;
    std::this_thread::sleep_for(std::chrono::milliseconds(2));
  }
  return true;
}

}  // namespace

TEST_CASE("monado host: HMD and devices from libmonado and the xdev list") {
  auto rt = StandardRuntime();
  EventLog ev;
  MonadoHost h(FakeOptions(rt, &ev));
  CHECK(!h.Hmd().present);
  CHECK(h.Devices().empty());
  h.Step(10);
  HmdInfo hmd = h.Hmd();
  CHECK(hmd.present);
  CHECK(!hmd.lighthouse_tracked);
  CHECK(hmd.model == "Streamed HMD");
  CHECK(hmd.serial == "HMD-0001");
  CHECK(hmd.streamer == "wivrn");
  auto devs = h.Devices();
  REQUIRE(devs.size() == 2);
  CHECK(devs[0].serial == "LHR-00000001");
  CHECK(devs[1].serial == "LHR-00000002");
  CHECK(devs[0].receiver.empty());
  CHECK(devs[0].id != devs[1].id);
  CHECK(ev.Count("monado.connected") == 1);

  // A new device list keeps the ids of known serials.
  {
    std::lock_guard<std::mutex> g(rt->m);
    rt->xdevs.erase(rt->xdevs.begin() + 1);
    rt->generation++;
  }
  h.Step(11.5);
  auto again = h.Devices();
  REQUIRE(again.size() == 1);
  CHECK(again[0].serial == "LHR-00000002");
  CHECK(again[0].id == devs[1].id);
}

TEST_CASE("monado host: lighthouse_tracked HMD") {
  SUBCASE("HMD on the lighthouse devices' origin") {
    auto rt = StandardRuntime();
    rt->mnd_devices[0].origin = 1;
    MonadoHost h(FakeOptions(rt, nullptr));
    h.Step(1);
    CHECK(h.Hmd().lighthouse_tracked);
  }
  SUBCASE("HMD with a lighthouse serial") {
    auto rt = StandardRuntime();
    rt->mnd_devices[0].serial = "LHR-00000009";
    rt->xdevs[0].serial = "LHR-00000009";
    MonadoHost h(FakeOptions(rt, nullptr));
    h.Step(1);
    CHECK(h.Hmd().lighthouse_tracked);
    for (const HostDevice &d : h.Devices()) CHECK(d.serial != "LHR-00000009");
  }
}

TEST_CASE("monado host: pose arithmetic") {
  auto rt = StandardRuntime();
  Rigid stage{AxisAngle({0, 1, 0}, 30), {0.1, 0.0, 0.2}};
  Rigid lh{AxisAngle({0.2, 1, 0.1}, -20), {1.0, 0.5, -2.0}};
  Rigid head_loc{AxisAngle({1, 0, 0}, 10), {0.3, 1.6, -0.4}};
  Rigid dev_loc{AxisAngle({0, 0, 1}, 45), {-0.5, 1.0, 0.7}};
  rt->stage = stage;
  rt->origins[1].offset = lh;
  rt->xdevs[0].pose = head_loc;
  rt->xdevs[1].pose = dev_loc;
  rt->xdevs[2].tracked = false;
  // The fake hands out float values; the expected poses use the same values.
  stage = FromMnd(ToMnd(stage));
  lh = FromMnd(ToMnd(lh));

  MonadoHost h(FakeOptions(rt, nullptr));
  PoseLog log;
  std::string err;
  REQUIRE(h.Start(&log, &err));
  Connect(h, 100);
  auto poses = log.poses();
  REQUIRE(poses.size() == 2);  // the untracked device gives none

  Rigid head_global = stage * head_loc;
  CHECK(poses[0].device == -1);
  CHECK(poses[0].t == doctest::Approx(100.004));
  CheckPose(poses[0].p, poses[0].q, head_global);

  Rigid raw = Inverse(lh) * (stage * dev_loc);
  CHECK(poses[1].device == h.Devices()[0].id);
  CHECK(poses[1].t == doctest::Approx(100.004));
  CheckPose(poses[1].p, poses[1].q, raw);

  // The XrTime of the poll time: CLOCK_MONOTONIC ns + the fake's offset.
  {
    std::lock_guard<std::mutex> g(rt->m);
    CHECK(std::llabs(rt->last_locate_time - (int64_t)(100.004 * 1e9) - 5000) < 1000);
  }

  // An offset written by Apply is used for the raw poses from then on.
  Transform x = X(AxisAngle({0, 1, 0}, 15), {0.2, 0, -0.3});
  h.Apply(x, false);
  log.Clear();
  h.Step(100.008);
  poses = log.poses();
  REQUIRE(poses.size() == 2);
  Rigid xr = FromMnd(ToMnd(Rigid{x.q, x.t}));
  CheckPose(poses[1].p, poses[1].q, Inverse(xr) * (stage * dev_loc));
  h.Stop();
}

// For the accelerometers: which dongle and slot a device is on, and its own pose rather than its grip's.
TEST_CASE("monado host: a playspace mover drags and resets the stage") {
  auto rt = StandardRuntime();
  const Rigid head{AxisAngle({1, 0, 0}, 10), {0.3, 1.6, -0.4}}, dev{AxisAngle({0, 0, 1}, 45), {-0.5, 1.0, 0.7}};
  const Rigid lh = FromMnd(ToMnd(Rigid{AxisAngle({0, 1, 0}, -20), {1.0, 0.5, -2.0}}));
  rt->origins[1].offset = lh;
  rt->xdevs[2].tracked = false;
  // Nobody moves: what the runtime says of them changes with the stage alone. (m held)
  auto move = [&](const Rigid &to) {
    rt->stage = FromMnd(ToMnd(to));
    rt->xdevs[0].pose = Inverse(rt->stage) * head;
    rt->xdevs[1].pose = Inverse(rt->stage) * dev;
  };
  move(Rigid());
  MonadoHost h(FakeOptions(rt, nullptr));
  PoseLog log;
  std::string err;
  REQUIRE(h.Start(&log, &err));
  Connect(h, 100);
  auto still = [&] {
    auto poses = log.poses();
    for (const auto &p : poses) CheckPose(p.p, p.q, p.device == -1 ? head : Inverse(lh) * dev);
    log.Clear();
    return poses.size();
  };
  CHECK(still() == 2);
  double t = 100.004;
  // A move between every two polls, then a reset.
  for (int i = 1; i <= 50; i++) {
    {
      std::lock_guard<std::mutex> g(rt->m);
      move(i < 50 ? Rigid{AxisAngle({0, 1, 0}, i * 2), {0.02 * i, -0.01 * i, 0.03 * i}} : Rigid());
    }
    h.Step(t += 0.004);
    CHECK(still() == 2);
  }
  // One in the middle of a poll: before the second device is located.
  int calls = 0;
  {
    std::lock_guard<std::mutex> g(rt->m);
    rt->before_locate = [&] {
      if (++calls == 2) move(Rigid{AxisAngle({0, 1, 0}, 30), {0.35, 0, 0}});
    };
  }
  h.Step(t += 0.004);
  CHECK(still() == 2);
  CHECK(calls > 3);
  // One that never holds still: no poses rather than wrong ones.
  {
    std::lock_guard<std::mutex> g(rt->m);
    rt->before_locate = [&] { move(Rigid{Quat{1, 0, 0, 0}, {0.01 * ++calls, 0, 0}}); };
  }
  h.Step(t += 0.004);
  CHECK(still() == 0);
  {
    std::lock_guard<std::mutex> g(rt->m);
    rt->before_locate = nullptr;
  }
  h.Step(t += 0.004);
  CHECK(still() == 2);
  h.Stop();
}

TEST_CASE("monado host: an Index controller on a Doorman dongle") {
  TempDir dir;
  const std::string file = dir.path() + "/devices.json";
  REQUIRE(WriteFileAtomic(file, "{\"LHR-00000001\": \"OHDG-AB12/3\", \"LHR-00000009\": \"OHDG-AB12/4\", \"x\": 1}"));
  const Rigid device{AxisAngle({1, 2, 3}, 40), {0.5, 1.2, -0.3}};
  for (const char *side : {"Left", "Right"}) {
    auto rt = StandardRuntime();
    const std::string name = std::string("Valve Knuckles ") + side;
    rt->mnd_devices[1].name = rt->xdevs[1].name = name;
    // As Monado has it: 15.392 deg about x, and slightly about y and z, mirrored.
    const double m = side[0] == 'R' ? -1 : 1;
    const Rigid grip{AxisAngle({0, 0, 1}, 0.303 * m) * AxisAngle({0, 1, 0}, -2.071 * m) * AxisAngle({1, 0, 0}, 15.392), {0, -0.015, 0.13}};
    rt->xdevs[1].pose = device * grip;
    rt->xdevs[2].pose = device;
    EventLog ev;
    PoseLog log;
    auto o = FakeOptions(rt, &ev);
    o.driver_receivers = file;
    MonadoHost h(o);
    REQUIRE(h.Start(&log, nullptr));
    Connect(h, 100);
    auto devs = h.Devices();
    REQUIRE(devs.size() == 2);
    CHECK(devs[0].receiver == "OHDG-AB12/3");
    CHECK(devs[1].receiver.empty());
    int seen = 0;
    for (const auto &p : log.poses())
      if (p.device >= 0) CheckPose(p.p, p.q, device), seen++;
    CHECK(seen == 2);
  }
}

TEST_CASE("monado host: Apply") {
  auto rt = StandardRuntime();
  Rigid found{AxisAngle({0, 1, 0}, 5), {0.01, 0, 0.02}};
  rt->origins[1].offset = found;
  found = FromMnd(ToMnd(found));
  EventLog ev;
  MonadoHost h(FakeOptions(rt, &ev));
  PoseLog log;
  REQUIRE(h.Start(&log, nullptr));
  Connect(h, 1);

  SUBCASE("inactive before any active transform writes nothing") {
    h.Apply(Transform(), false);
    CHECK(Sets(rt) == 0);
  }

  SUBCASE("first write, thresholds, restore") {
    Quat q = AxisAngle({0, 1, 0}, 10);
    V3 t{0.5, 0, 1};
    h.Apply(X(q, t), false);
    REQUIRE(Sets(rt) == 1);
    CHECK(rt->sets[0].first == 1);  // the origin of the lighthouse devices; origin 0 holds none
    CHECK(!Moved(OriginOffset(rt, 1), Rigid{q, t}, 1e-6, 1e-4));
    CHECK(OriginOffset(rt, 0).p.x == 0);
    CHECK(ev.Count("monado.origin_offset_set") == 1);

    h.Apply(X(q, t + V3{0.0001, 0, 0}), false);  // 0.1 mm
    CHECK(Sets(rt) == 1);
    h.Apply(X(q, t + V3{0.0003, 0, 0}), false);  // 0.3 mm
    CHECK(Sets(rt) == 2);
    Quat q2 = AxisAngle({0, 1, 0}, 10.005);
    h.Apply(X(q2, t + V3{0.0003, 0, 0}), false);  // 0.005 deg
    CHECK(Sets(rt) == 2);
    Quat q3 = AxisAngle({0, 1, 0}, 10.02);
    h.Apply(X(q3, t + V3{0.0003, 0, 0}), false);  // 0.02 deg
    CHECK(Sets(rt) == 3);

    HostStats st = h.Stats();
    CHECK(st.section == "origin");
    bool found_writes = false;
    for (auto &n : st.numbers)
      if (n.first == "offset_writes") found_writes = n.second == 3;
    CHECK(found_writes);

    h.Apply(Transform(), false);  // inactive: the offset found at start comes back
    CHECK(Sets(rt) == 4);
    CHECK(!Moved(OriginOffset(rt, 1), found, 1e-6, 1e-4));
    CHECK(ev.Count("monado.origin_offset_restored") == 1);
    h.Apply(Transform(), false);
    CHECK(Sets(rt) == 4);

    h.Apply(X(q, t), false);
    CHECK(Sets(rt) == 5);
    h.Stop();  // Stop restores
    CHECK(Sets(rt) == 6);
    CHECK(!Moved(OriginOffset(rt, 1), found, 1e-6, 1e-4));
  }

  SUBCASE("an offset changed by another program") {
    Quat q = AxisAngle({0, 1, 0}, 10);
    V3 t{0.5, 0, 1};
    h.Apply(X(q, t), false);
    REQUIRE(Sets(rt) == 1);
    {
      std::lock_guard<std::mutex> g(rt->m);
      rt->origins[1].offset.p.x += 0.0003;  // 0.3 mm: below the limit
    }
    h.Apply(X(q, t), false);
    CHECK(Sets(rt) == 1);
    CHECK(h.Warnings().empty());
    {
      std::lock_guard<std::mutex> g(rt->m);
      rt->origins[1].offset.p.x += 0.001;  // 1.3 mm
    }
    h.Apply(X(q, t), false);
    CHECK(Sets(rt) == 2);
    CHECK(!Moved(OriginOffset(rt, 1), Rigid{q, t}, 1e-6, 1e-4));
    auto w = h.Warnings();
    REQUIRE(w.size() == 1);
    CHECK(w[0] == "origin_offset_changed");
    CHECK(ev.Count("monado.origin_offset_changed") == 1);
    {
      std::lock_guard<std::mutex> g(rt->m);
      rt->origins[1].offset.q = AxisAngle({0, 1, 0}, 10.1);  // 0.1 deg
    }
    h.Apply(X(q, t), false);
    CHECK(Sets(rt) == 3);
    CHECK(h.Warnings().size() == 1);
  }

  SUBCASE("a failed write is tried again at the next tick") {
    {
      std::lock_guard<std::mutex> g(rt->m);
      rt->set_fails = true;
    }
    h.Apply(X(Quat(), {0.1, 0, 0}), false);
    CHECK(ev.Count("monado.origin_offset_failed") == 1);
    {
      std::lock_guard<std::mutex> g(rt->m);
      rt->set_fails = false;
    }
    h.Apply(X(Quat(), {0.1, 0, 0}), false);
    CHECK(Sets(rt) == 1);
  }
}

TEST_CASE("monado host: session loss and a new session after 3 s") {
  auto rt = StandardRuntime();
  EventLog ev;
  MonadoHost h(FakeOptions(rt, &ev));
  Connect(h, 10);
  CHECK(h.Hmd().present);
  {
    std::lock_guard<std::mutex> g(rt->m);
    rt->states.push_back(XR_SESSION_STATE_EXITING);
  }
  h.Step(10.1);
  CHECK(ev.Count("monado.session_lost") == 1);
  CHECK(!h.Hmd().present);
  CHECK(h.Devices().empty());
  {
    std::lock_guard<std::mutex> g(rt->m);
    CHECK(rt->instances == 0);
    CHECK(rt->sessions == 0);
    CHECK(!rt->connected);
    CHECK(rt->create_calls == 1);
    rt->states.push_back(XR_SESSION_STATE_READY);
  }
  h.Step(12.0);
  h.Step(13.0);
  {
    std::lock_guard<std::mutex> g(rt->m);
    CHECK(rt->create_calls == 1);
  }
  h.Step(13.2);
  {
    std::lock_guard<std::mutex> g(rt->m);
    CHECK(rt->create_calls == 2);
    CHECK(rt->instances == 1);
  }
  CHECK(h.Hmd().present);
  CHECK(ev.Count("monado.connected") == 2);

  // Instance loss ends the session as well.
  {
    std::lock_guard<std::mutex> g(rt->m);
    rt->instance_loss = true;
  }
  h.Step(14);
  CHECK(ev.Count("monado.session_lost") == 2);
  CHECK(!h.Hmd().present);
}

TEST_CASE("monado host: a written offset is restored when the session ends") {
  auto rt = StandardRuntime();
  MonadoHost h(FakeOptions(rt, nullptr));
  REQUIRE(h.Start(nullptr, nullptr));
  Connect(h, 1);
  h.Apply(X(Quat(), {0.3, 0, 0}), false);
  REQUIRE(Sets(rt) == 1);
  {
    std::lock_guard<std::mutex> g(rt->m);
    rt->states.push_back(XR_SESSION_STATE_LOSS_PENDING);
  }
  h.Step(2);
  CHECK(Sets(rt) == 2);
  CHECK(norm(OriginOffset(rt, 1).p) < 1e-9);
}

TEST_CASE("monado host: no runtime") {
  auto rt = StandardRuntime();
  EventLog ev;
  MonadoHostOptions o = FakeOptions(rt, &ev);
  int opens = 0;
  bool available = false;
  o.open_xr = [&](std::string *error) -> std::unique_ptr<XrApi> {
    opens++;
    if (!available) {
      *error = "no OpenXR loader";
      return nullptr;
    }
    return std::unique_ptr<XrApi>(new FakeXrApi(rt));
  };
  MonadoHost h(o);
  h.Step(0);
  h.Step(1);
  h.Step(2.9);
  CHECK(opens == 1);
  h.Step(3);
  CHECK(opens == 2);
  CHECK(ev.Count("monado.no_runtime") == 1);
  CHECK(!h.Hmd().present);
  available = true;
  h.Step(6);
  CHECK(opens == 3);
  CHECK(ev.Count("monado.connected") == 1);
  CHECK(h.Hmd().present);
}

TEST_CASE("monado host: a failing xrCreateInstance is tried again every 3 s") {
  auto rt = StandardRuntime();
  rt->create_result = XR_ERROR_RUNTIME_UNAVAILABLE;
  EventLog ev;
  MonadoHost h(FakeOptions(rt, &ev));
  for (double t = 0; t < 10; t += 0.1) h.Step(t);
  std::lock_guard<std::mutex> g(rt->m);
  CHECK(rt->create_calls == 4);  // 0, 3, 6, 9 s
  CHECK(ev.Count("monado.no_runtime") == 1);
}

TEST_CASE("monado host: a blocking xrCreateInstance") {
  auto rt = StandardRuntime();
  rt->create_blocks = true;
  EventLog ev;
  {
    MonadoHost h(FakeOptions(rt, &ev, true));
    CHECK(!h.Hmd().present);  // starts the runtime thread
    REQUIRE(WaitFor(
        [&] {
          std::lock_guard<std::mutex> g(rt->m);
          return rt->create_inside;
        },
        2));
    CHECK(h.blocked());
    double t0 = platform::MonotonicSeconds();
    CHECK(!h.Hmd().present);
    CHECK(h.Devices().empty());
    PoseLog log;
    CHECK(h.Start(&log, nullptr));
    h.Stop();
    h.Close();
    CHECK(platform::MonotonicSeconds() - t0 < 0.2);
    CHECK(h.blocked());
  }
  rt->Release();
  REQUIRE(WaitFor(
      [&] {
        std::lock_guard<std::mutex> g(rt->m);
        return !rt->create_inside && rt->instances == 0 && rt->create_calls == 1;
      },
      2));
  std::this_thread::sleep_for(std::chrono::milliseconds(50));
  std::lock_guard<std::mutex> g(rt->m);
  CHECK(rt->instances == 0);
  CHECK(rt->sessions == 0);
  CHECK(ev.Count("monado.connected") == 0);
}

TEST_CASE("monado host: runtime thread") {
  auto rt = StandardRuntime();
  EventLog ev;
  MonadoHost h(FakeOptions(rt, &ev, true));
  PoseLog log;
  REQUIRE(h.Start(&log, nullptr));
  REQUIRE(WaitFor([&] { return log.poses().size() >= 30; }, 3));
  CHECK(h.Hmd().present);
  h.Stop();
  size_t n = log.poses().size();
  std::this_thread::sleep_for(std::chrono::milliseconds(30));
  CHECK(log.poses().size() == n);
  h.Close();
}

TEST_CASE("monado host: Stations from lighthousedb.json") {
  auto rt = StandardRuntime();
  MonadoHostOptions o = FakeOptions(rt, nullptr);
  double now = 0;
  o.clock = [&] { return now; };
  SUBCASE("file") {
    o.lighthousedb_path = Fixture("lighthousedb_tie.json");
    MonadoHost h(o);
    StationSnapshot s;
    REQUIRE(h.Stations(s));
    CHECK(s.stations.size() == 2);
    CHECK(s.origin == StationOrigin::Runtime);
    CHECK(!s.held);
    CHECK(s.settled);
    CHECK(s.epoch == 0);
    CHECK(s.room.empty());
  }
  SUBCASE("no file") {
    o.lighthousedb_path = Fixture("absent.json");
    MonadoHost h(o);
    StationSnapshot s;
    CHECK(!h.Stations(s));
  }
}

TEST_CASE("monado host: StartApp") {
  auto rt = StandardRuntime();
  EventLog ev;
  MonadoHostOptions o = FakeOptions(rt, &ev);
  o.app_path = Fixture("absent-app");
  SUBCASE("no display") {
    o.has_display = [] { return false; };
    MonadoHost h(o);
    h.StartApp();
    CHECK(ev.Count("monado.app_start result=no_display") == 1);
  }
  SUBCASE("app missing") {
    o.has_display = [] { return true; };
    MonadoHost h(o);
    h.StartApp();
    CHECK(ev.Count("monado.app_start result=missing") == 1);
  }
}

TEST_CASE("monado host: Stats") {
  auto rt = StandardRuntime();
  MonadoHost h(FakeOptions(rt, nullptr));
  HostStats s = h.Stats();
  CHECK(s.section == "origin");
  REQUIRE(s.flags.size() == 1);
  CHECK(s.flags[0].first == "session");
  CHECK(!s.flags[0].second);
  Connect(h, 1);
  s = h.Stats();
  CHECK(s.flags[0].second);
  bool origins = false;
  for (auto &n : s.numbers)
    if (n.first == "origins") origins = n.second == 1;
  CHECK(origins);
}

TEST_CASE("monado host: WiVRn's headset leaves and comes back") {
  auto rt = StandardRuntime();
  EventLog ev;
  PoseLog poses;
  MonadoHost h(FakeOptions(rt, &ev));
  REQUIRE(h.Start(&poses, nullptr));
  Connect(h, 10);
  h.Apply(X(Quat(), {1, 0, 0}), false);
  auto move = [&](double x) {
    std::lock_guard<std::mutex> g(rt->m);
    rt->xdevs[0].pose.p.x = x;
  };
  auto sessions = [&] {
    std::lock_guard<std::mutex> g(rt->m);
    return rt->sessions;
  };
  double t = 10.1;
  for (; t < 40; t += 0.1) move(t * 0.001), h.Step(t);
  CHECK(ev.Count("monado.headset_away") == 0);
  // It stays where it is: WiVRn waits for it as long as there are sessions.
  for (; t < 60; t += 0.1) h.Step(t);
  CHECK(ev.Count("monado.headset_away") == 1);
  CHECK(h.connected());
  int without = 0, all = 0;
  poses.Clear();
  for (; t < 90; t += 0.1) {
    {
      std::lock_guard<std::mutex> g(rt->m);
      if (!rt->sessions && rt->states.empty()) rt->states.push_back(XR_SESSION_STATE_READY);
    }
    h.Step(t);
    all++, without += sessions() == 0;
  }
  CHECK(without > all / 2);
  CHECK(ev.Count("monado.headset_away") == 1);
  CHECK(ev.Count("monado.connected") == 1);
  CHECK(ev.Count("monado.devices") == 1);  // the sessions that look for it say nothing
  for (const PoseLog::Pose &p : poses.poses()) CHECK(p.device != -1);
  CHECK(std::fabs(OriginOffset(rt, 1).p.x - 1) < 1e-6);  // the alignment stays
  // Back.
  for (; t < 100; t += 0.1) {
    move(t * 0.001);
    {
      std::lock_guard<std::mutex> g(rt->m);
      if (!rt->sessions && rt->states.empty()) rt->states.push_back(XR_SESSION_STATE_READY);
    }
    h.Step(t);
  }
  CHECK(ev.Count("monado.headset_back") == 1);
  CHECK(sessions() == 1);
  CHECK(h.Hmd().present);
  // Away again, and WiVRn ends.
  for (; t < 120; t += 0.1) h.Step(t);
  CHECK(ev.Count("monado.headset_away") == 2);
  {
    std::lock_guard<std::mutex> g(rt->m);
    rt->create_result = XR_ERROR_RUNTIME_UNAVAILABLE;
  }
  for (; t < 130; t += 0.1) h.Step(t);
  CHECK_FALSE(h.connected());
  CHECK(h.Devices().empty());
}

TEST_CASE("monado host: WiVRn starts again while its headset is away") {
  auto rt = StandardRuntime();
  EventLog ev;
  MonadoHost h(FakeOptions(rt, &ev));
  Connect(h, 10);
  const Transform x = X(Quat(), {1, 0, 0});
  h.Apply(x, false);
  double t = 10.1;
  for (; t < 30; t += 0.1) h.Step(t);
  REQUIRE(ev.Count("monado.headset_away") == 1);
  REQUIRE(std::fabs(OriginOffset(rt, 1).p.x - 1) < 1e-6);
  // The WiVRn that runs now is another one: the offset written went with the first.
  {
    std::lock_guard<std::mutex> g(rt->m);
    rt->ended = true;
    rt->origins[1].offset = Rigid();
  }
  for (; t < 45; t += 0.1) {
    {
      std::lock_guard<std::mutex> g(rt->m);
      if (!rt->sessions && rt->states.empty()) rt->states.push_back(XR_SESSION_STATE_READY);
    }
    h.Step(t);
    h.Apply(x, false);
  }
  CHECK(h.connected());
  CHECK(ev.Count("monado.connected") == 2);
  CHECK(std::fabs(OriginOffset(rt, 1).p.x - 1) < 1e-6);
  std::lock_guard<std::mutex> g(rt->m);
  CHECK(rt->connects == 2);
}

TEST_CASE("monado host: the wait for WiVRn does not count as a still headset") {
  auto rt = StandardRuntime();
  EventLog ev;
  double clock = 10;
  MonadoHostOptions o = FakeOptions(rt, &ev);
  o.clock = [&] { return clock; };
  rt->on_create = [&] { clock += 20; };  // WiVRn answers when a headset connects
  MonadoHost h(std::move(o));
  for (int i = 0; i < 20; i++, clock += 0.1) h.Step(clock);
  CHECK(h.connected());
  CHECK(ev.Count("monado.headset_away") == 0);
}

TEST_CASE("monado host: only WiVRn's still headset counts as away") {
  auto rt = StandardRuntime();
  EventLog ev;
  MonadoHostOptions o = FakeOptions(rt, &ev);
  o.runtime_texts = [] { return std::vector<std::string>{"Another runtime"}; };
  MonadoHost h(std::move(o));
  Connect(h, 10);
  for (double t = 10.1; t < 60; t += 0.1) h.Step(t);
  CHECK(ev.Count("monado.headset_away") == 0);
}

TEST_CASE("monado host: the receivers the driver link notes") {
  TempDir dir;
  std::string file = dir.path() + "/r.json";
  REQUIRE(WriteFileAtomic(file, "{\"LHR-00000001\": \"OHDG-1/0\"}\n"));
  MonadoHostOptions o = FakeOptions(StandardRuntime(), nullptr);
  o.driver_receivers = file;
  MonadoHost h(std::move(o));
  Connect(h, 10);
  std::vector<HostDevice> d = h.Devices();
  REQUIRE(d.size() == 2);
  CHECK(d[0].receiver == "OHDG-1/0");
  CHECK(d[1].receiver.empty());
}
