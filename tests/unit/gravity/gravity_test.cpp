#include <algorithm>
#include <cmath>
#include <filesystem>
#include <functional>
#include <map>
#include <random>
#include <string>
#include <vector>

#include "core/gravity/gravity_filter.h"
#include "core/gravity/imu.h"
#include "core/math/mat.h"
#include "core/math/quat.h"
#include "core/util/device_id.h"
#include "core/util/files.h"
#include "core/util/json.h"
#include "third_party/doctest/doctest.h"

using namespace lhsync;

namespace {

constexpr double kG = 9.80665;

struct Events : EventSink {
  std::vector<std::string> codes;
  void OnEvent(const Event &e) override { codes.push_back(e.code); }
  int Count(const std::string &code) const {
    int n = 0;
    for (auto &c : codes) n += c == code;
    return n;
  }
};

struct TempDir {
  std::filesystem::path path;
  TempDir() {
    std::random_device rd;
    path = std::filesystem::temp_directory_path() / ("lhsync-gravity-" + std::to_string(rd()) + std::to_string(rd()));
    std::filesystem::create_directories(path);
  }
  ~TempDir() {
    std::error_code ec;
    std::filesystem::remove_all(path, ec);
  }
  std::string Dir() const { return path.string(); }
  std::string File(const char *name) const { return (path / name).string(); }
};

Quat AxisAngle(V3 axis, double rad) {
  double n = norm(axis), s = std::sin(rad / 2);
  return {std::cos(rad / 2), axis.x / n * s, axis.y / n * s, axis.z / n * s};
}

// Direction of up in lighthouse space for a space tilted by tz_deg about z: Tilt(0, tz) turns it onto +y.
V3 UpFor(double tz_deg) {
  double a = tz_deg / kDeg;
  return {std::sin(a), std::cos(a), 0};
}

// A simulated device: IMU at 1000 samples/s on its own receiver, poses at 250 /s.
struct SimDevice {
  int id;
  std::string serial, receiver;
  std::function<Quat(double)> orientation;
};

void Feed(GravityFilter &f, const SimDevice &d, double t0, double t1, V3 up) {
  for (long long k = (long long)std::llround(t0 * 1000); k < (long long)std::llround(t1 * 1000); k++) {
    double t = k / 1000.0;
    Quat q = d.orientation(t);
    M3 R = ToM3(q);
    V3 a = T(R) * (up * kG);
    ImuSample s;
    s.arrival = t + 0.003;
    s.tick = (uint32_t)(int64_t)std::llround(1000.0 * 48e6 + t * 48e6);
    for (int i = 0; i < 3; i++) s.acc[i] = (int16_t)std::lround(a[i] / kG * 4096);
    f.OnImu(d.receiver, s);
    if (k % 4 == 0) f.OnPose(d.id, t, V3{0, 1, 0}, q);
  }
}

ImuCalibration IdentityCalibration() { return ImuCalibration(); }

GravityRef Ref(const char *key) {
  GravityRef r;
  r.ok = true;
  r.key = key;
  return r;
}

// Runs devices for [0, seconds) with Process every 0.25 s and Step every 1 s.
void Run(GravityFilter &f, const std::vector<SimDevice> &devs, double seconds, V3 up, const char *key = "room") {
  bool on = false;
  M3 tilt;
  for (double t = 0; t < seconds; t += 0.25) {
    for (auto &d : devs) Feed(f, d, t, t + 0.25, up);
    if (std::fmod(t, 1.0) == 0) f.Step(t, Ref(key), on, tilt);
    f.Process(t + 0.25);
  }
}

// The devices of the W lines with the given mark.
std::vector<std::string> WindowDevices(const std::vector<std::string> &lines, const std::string &mark = "used") {
  std::vector<std::string> out;
  for (auto &l : lines)
    if (l.rfind("W ", 0) == 0 && l.size() > mark.size() && l.compare(l.size() - mark.size() - 1, std::string::npos,
                                                                       " " + mark) == 0)
      out.push_back(l.substr(2, l.find(' ', 2) - 2));
  return out;
}

}  // namespace

TEST_CASE("calibration from a lighthouse config") {
  ImuCalibration c;
  CHECK(!ParseImuCalibration("{}", &c));
  CHECK(!ParseImuCalibration("not json", &c));
  const char *cfg =
      "{\"imu\":{\"plus_x\":[1,0,0],\"plus_z\":[0,0,1],\"position\":[0.01,0.02,0.03],"
      "\"acc_bias\":[0.1,0.2,0.3],\"acc_scale\":[1.01,0.99,1.0]},"
      "\"head\":{\"plus_x\":[0,0,-1],\"plus_z\":[1,0,0],\"position\":[0,0,0]}}";
  REQUIRE(ParseImuCalibration(cfg, &c));
  CHECK(c.bias.y == doctest::Approx(0.2));
  CHECK(c.scale.x == doctest::Approx(1.01));
  // head axes: X = -z, Z = +x, Y = Z x X = +y; head <- IMU = T(Rth)
  CHECK(c.head_imu.m[0][2] == doctest::Approx(-1));
  CHECK(c.head_imu.m[2][0] == doctest::Approx(1));
  CHECK(c.r_head.x == doctest::Approx(-0.03));
  CHECK(c.r_head.z == doctest::Approx(0.01));
}

TEST_CASE("a still device in three orientations gives the gravity direction") {
  Events ev;
  GravityFilter f("", &ev);
  f.SetCalibration([](const std::string &, const std::string &, ImuCalibration *c) {
    *c = IdentityCalibration();
    return true;
  });
  std::vector<std::string> lines;
  f.SetRecord([&](double, const std::string &l) { lines.push_back(l); });
  SimDevice d{1, "LHR-00000001", "LHR-00000009", [](double t) {
                return t < 120 ? Quat() : t < 240 ? AxisAngle({1, 0, 0}, 1.5) : AxisAngle({0, 0, 1}, -1.2);
              }};
  f.SetDevice(d.id, d.serial, d.receiver);
  Run(f, {d}, 360, UpFor(1.0));
  GravityFit fit = f.LastFit();
  CHECK(fit.devs == 1);
  CHECK(fit.g == doctest::Approx(kG).epsilon(0.005));
  CHECK(std::fabs(fit.tz * kDeg - 1.0) < 0.05);
  CHECK(std::fabs(fit.tx * kDeg) < 0.05);
  auto devs = WindowDevices(lines);
  CHECK(devs.size() > 300);
  for (auto &id : devs) CHECK(id == DeviceId(d.serial));
  CHECK(ev.Count("gravity.no_calibration") == 0);
}

TEST_CASE("a turning device without a known clock gives no windows") {
  GravityFilter f("", nullptr);
  f.SetCalibration([](const std::string &, const std::string &, ImuCalibration *c) {
    *c = IdentityCalibration();
    return true;
  });
  std::vector<std::string> lines;
  f.SetRecord([&](double, const std::string &l) { lines.push_back(l); });
  SimDevice still{1, "LHR-00000001", "LHR-00000009", [](double) { return Quat(); }};
  SimDevice turning{2, "LHR-00000002", "LHR-00000008", [](double t) { return AxisAngle({0, 1, 0}, 1.0 * t); }};
  f.SetDevice(still.id, still.serial, still.receiver);
  f.SetDevice(turning.id, turning.serial, turning.receiver);
  Run(f, {still, turning}, 60, UpFor(0));
  auto devs = WindowDevices(lines);
  CHECK(!devs.empty());
  for (auto &id : devs) CHECK(id == DeviceId(still.serial));
  CHECK(f.LastFit().devs == 1);
}

TEST_CASE("no calibration: device not used") {
  Events ev;
  GravityFilter f("", &ev);
  f.SetDevice(1, "LHR-00000001", "LHR-00000009");
  f.Process(1);
  CHECK(ev.Count("gravity.no_calibration") == 1);
  CHECK(f.WantedSources().empty());
}

TEST_CASE("two devices sharing one receiver") {
  Events ev;
  GravityFilter f("", &ev);
  f.SetCalibration([](const std::string &, const std::string &, ImuCalibration *c) {
    *c = IdentityCalibration();
    return true;
  });
  std::vector<std::string> lines;
  f.SetRecord([&](double, const std::string &l) { lines.push_back(l); });
  SimDevice a{1, "LHR-00000001", "LHR-00000009", [](double) { return Quat(); }};
  SimDevice b{2, "LHR-00000002", "LHR-00000009", [](double) { return AxisAngle({1, 0, 0}, 0.5); }};
  f.SetDevice(a.id, a.serial, a.receiver);
  f.SetDevice(b.id, b.serial, b.receiver);
  Run(f, {a}, 30, UpFor(0));
  CHECK(ev.Count("gravity.receiver_shared") == 2);
  CHECK(f.WantedSources().empty());
  CHECK(WindowDevices(lines).empty());
  // b moves to a receiver of its own: both are used
  f.SetDevice(b.id, b.serial, "LHR-00000008");
  f.Process(31);
  auto want = f.WantedSources();
  CHECK(want.size() == 2);
  CHECK(want.count("LHR-00000009") == 1);
  CHECK(want.count("LHR-00000008") == 1);
  CHECK(ev.Count("gravity.receiver_shared") == 2);
}

namespace {

// Windows of still devices in rotating orientations: y = G T + M o, M = R T.
GravityWindow MakeWindow(const std::string &dev, double t, V3 G, V3 o, std::mt19937 &rng) {
  std::uniform_real_distribution<double> u(-3.14159, 3.14159);
  Quat q = AxisAngle({u(rng), u(rng), u(rng)}, u(rng));
  M3 R = ToM3(q);
  GravityWindow w;
  w.dev = dev;
  w.T = 1.0;
  w.M = R;
  w.y = G * w.T + R * o;
  w.spin = 0;
  w.t = t;
  return w;
}

}  // namespace

TEST_CASE("hold rule: a settled tilt is held until the fit leaves it or the reference frame changes") {
  Events ev;
  GravityFilter f("", &ev);
  std::mt19937 rng(1);
  const char *devs[3] = {"0000000a", "0000000b", "0000000c"};
  V3 o[3] = {{0.05, -0.03, 0.02}, {-0.04, 0.02, 0.06}, {0.01, 0.05, -0.05}};
  V3 G0 = UpFor(0.5) * kG, Gnear = UpFor(0.6) * kG, G1 = UpFor(2.0) * kG;
  bool on = false;
  M3 tilt;
  double settled = -1, held_at = -1;
  f.Step(0, Ref("room"), on, tilt);
  f.Process(0);
  int t = 0;
  for (; t < 3000 && held_at < 0; t++) {
    f.Step(t, Ref("room"), on, tilt);
    for (int k = 0; k < 3; k++) f.AddWindow(MakeWindow(devs[k], t, G0, o[k], rng));
    f.Process(t + 0.5);
    GravityFit fit = f.LastFit();
    if (fit.state == 0 && settled < 0) settled = t + 0.5;
    if (fit.state != 0 && !fit.held) settled = -1;
    if (fit.held) held_at = t + 0.5;
  }
  REQUIRE(held_at > 0);
  CHECK(settled > 0);
  CHECK(held_at - settled >= 1200);
  CHECK(ev.Count("gravity.held") == 1);
  GravityFit held = f.LastFit();
  CHECK(std::fabs(held.tz * kDeg - 0.5) < 0.05);
  // the windows now say 0.6 deg, within kReleaseDeg of the held tilt: the applied tilt stays at the held one
  for (int end = t + 600; t < end; t++) {
    f.Step(t, Ref("room"), on, tilt);
    for (int k = 0; k < 3; k++) f.AddWindow(MakeWindow(devs[k], t, Gnear, o[k], rng));
    f.Process(t + 0.5);
  }
  GravityFit near = f.LastFit();
  CHECK(near.held);
  CHECK(near.tz == held.tz);
  CHECK(near.tx == held.tx);
  for (int k = 0; k < 20; k++) f.Step(t + k, Ref("room"), on, tilt);
  CHECK(on);
  CHECK(std::fabs(TiltDeg(tilt) - std::hypot(held.tx, held.tz) * kDeg) < 1e-5);
  CHECK(ev.Count("gravity.released") == 0);
  t += 20;
  // the windows now say 2 deg: the reference frame turned; the hold is let go and the applied tilt follows the fit
  for (int end = t + 600; t < end; t++) {
    f.Step(t, Ref("room"), on, tilt);
    for (int k = 0; k < 3; k++) f.AddWindow(MakeWindow(devs[k], t, G1, o[k], rng));
    f.Process(t + 0.5);
  }
  GravityFit after = f.LastFit();
  CHECK(!after.held);
  CHECK(ev.Count("gravity.released") == 1);
  CHECK(after.tz * kDeg > 1.0);  // on its way to 2 deg
  for (int k = 0; k < 20; k++) f.Step(t + k, Ref("room"), on, tilt);
  CHECK(on);
  CHECK(std::fabs(TiltDeg(tilt) - std::hypot(after.tx, after.tz) * kDeg) < 1e-5);
  // another reference frame: the fit starts over and the tilt is no longer applied
  CHECK(f.Step(t + 20, Ref("other"), on, tilt));
  CHECK(!on);
  f.Process(t + 21);
  CHECK(ev.Count("gravity.restart") == 1);
  // windows after a gap of 21 s: left out for kWakeSkip
  for (int k = 21; k < 46; k++)
    for (int d = 0; d < 3; d++) f.AddWindow(MakeWindow(devs[d], t + k, G1, o[d], rng));
  f.FitIfDue(t + 50);
  CHECK(!f.LastFit().held);
}

TEST_CASE("a device back after a gap is left out for kWakeSkip") {
  Events ev;
  GravityFilter f("", &ev);
  std::vector<std::string> lines;
  f.SetRecord([&](double, const std::string &l) { lines.push_back(l); });
  std::mt19937 rng(3);
  const char *devs[3] = {"0000000a", "0000000b", "0000000c"};
  V3 o[3] = {{0.05, -0.03, 0.02}, {-0.04, 0.02, 0.06}, {0.01, 0.05, -0.05}};
  V3 G = UpFor(0.5) * kG, off = UpFor(4.5) * kG;
  int t = 0;
  for (; t < 300; t++) {
    for (int k = 0; k < 3; k++) f.AddWindow(MakeWindow(devs[k], t, G, o[k], rng));
    f.FitIfDue(t + 0.5);
  }
  double before = f.LastFit().tz * kDeg;
  CHECK(std::fabs(before - 0.5) < 0.05);
  // c is gone for 15 s, then comes back with windows 4 deg off for 20 s (taken, they pull the level 0.46 deg), then
  // right again
  for (int end = t + 15; t < end; t++) {
    for (int k = 0; k < 2; k++) f.AddWindow(MakeWindow(devs[k], t, G, o[k], rng));
    f.FitIfDue(t + 0.5);
  }
  lines.clear();
  for (int end = t + 20; t < end; t++) {
    for (int k = 0; k < 2; k++) f.AddWindow(MakeWindow(devs[k], t, G, o[k], rng));
    f.AddWindow(MakeWindow(devs[2], t, off, o[2], rng));
    f.FitIfDue(t + 0.5);
  }
  std::vector<std::string> d = WindowDevices(lines);
  CHECK(std::count(d.begin(), d.end(), "0000000c") == 0);
  CHECK(std::count(d.begin(), d.end(), "0000000a") == 20);
  std::vector<std::string> woke = WindowDevices(lines, "wake");
  CHECK(std::count(woke.begin(), woke.end(), "0000000c") == 20);
  CHECK(std::fabs(f.LastFit().tz * kDeg - before) < 0.02);
  lines.clear();
  for (int end = t + 10; t < end; t++) {
    for (int k = 0; k < 3; k++) f.AddWindow(MakeWindow(devs[k], t, G, o[k], rng));
    f.FitIfDue(t + 0.5);
  }
  d = WindowDevices(lines);
  CHECK(std::count(d.begin(), d.end(), "0000000c") == 10);
}

namespace {

// Windows until a kept offset exists, then gravity.json is written.
void FitOffsets(GravityFilter &f, double &t) {
  std::mt19937 rng(2);
  const char *devs[2] = {"0000000a", "0000000b"};
  V3 o[2] = {{0.05, -0.03, 0.02}, {-0.04, 0.02, 0.06}};
  for (int end = (int)t + 900; t < end; t++) {
    for (int k = 0; k < 2; k++) f.AddWindow(MakeWindow(devs[k], t, V3{0, kG, 0}, o[k], rng));
    f.FitIfDue(t + 0.5);
  }
  f.Flush(t);
}

}  // namespace

TEST_CASE("offsets file round trip") {
  TempDir dir;
  double t = 0;
  std::map<std::string, GravityOffset> kept;
  {
    GravityFilter f(dir.Dir(), nullptr);
    f.SetTimeText([] { return std::string("T0"); });
    FitOffsets(f, t);
    kept = f.KeptOffsets();
  }
  REQUIRE(kept.size() == 2);
  CHECK(kept["0000000a"].o.x == doctest::Approx(0.05).epsilon(0.2));
  std::string text;
  REQUIRE(ReadFile(dir.File("gravity.json"), text));
  JVal root;
  REQUIRE(JParse(text, root));
  CHECK(root.get("version")->num() == 1);
  REQUIRE(root.get("offsets"));
  CHECK(root.get("offsets")->get("0000000a"));
  CHECK(root.get("offsets")->get("0000000a")->get("when")->s == "T0");

  GravityFilter g(dir.Dir(), nullptr);
  auto loaded = g.KeptOffsets();
  REQUIRE(loaded.size() == 2);
  for (auto &kv : kept) {
    const GravityOffset &a = kv.second, &b = loaded[kv.first];
    CHECK(std::fabs(a.o.x - b.o.x) <= 5e-6);
    CHECK(std::fabs(a.o.y - b.o.y) <= 5e-6);
    CHECK(std::fabs(a.o.z - b.o.z) <= 5e-6);
    CHECK(std::fabs(a.sd - b.sd) <= 5e-6);
    CHECK(b.when == "T0");
  }
}

TEST_CASE("invalid offsets file") {
  TempDir dir;
  REQUIRE(WriteFileAtomic(dir.File("gravity.json"), "{\"offsets\": [1, 2"));
  Events ev;
  GravityFilter f(dir.Dir(), &ev);
  CHECK(ev.Count("file.invalid") == 1);
  CHECK(f.KeptOffsets().empty());
  std::string text;
  CHECK(ReadFile(dir.File("gravity.json"), text));
  CHECK(text == "{\"offsets\": [1, 2");
  double t = 0;
  FitOffsets(f, t);
  REQUIRE(ReadFile(dir.File("gravity.json.invalid"), text));
  CHECK(text == "{\"offsets\": [1, 2");
  REQUIRE(ReadFile(dir.File("gravity.json"), text));
  JVal root;
  CHECK(JParse(text, root));
  CHECK(root.get("offsets")->o.size() == 2);
}

TEST_CASE("switched off: no calibration lookups, no events, no wanted sources") {
  int lookups = 0;
  std::vector<std::string> events;
  struct Sink : EventSink {
    std::vector<std::string> *out;
    void OnEvent(const Event &e) override { out->push_back(e.code); }
  } sink;
  sink.out = &events;
  GravityFilter f("", &sink);
  f.SetCalibration([&](const std::string &, const std::string &, ImuCalibration *) { return ++lookups < 0; });
  f.SetDevice(1, "LHR-00000001", "rx1");
  f.SetEnabled(false);
  for (int i = 0; i < 40; i++) f.Process(i * 0.25);
  CHECK(lookups == 0);
  CHECK(events.empty());
  CHECK(f.WantedSources().empty());
  f.SetEnabled(true);
  for (int i = 40; i < 80; i++) f.Process(i * 0.25);
  CHECK(lookups > 0);
}
