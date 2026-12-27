#include <cmath>
#include <cstdio>
#include <filesystem>
#include <string>
#include <vector>

#include "core/rig/rig.h"
#include "core/room/station.h"
#include "core/util/files.h"
#include "third_party/doctest/doctest.h"
#include "tools/sim/scenario.h"
#include "tools/sim/sim.h"

using namespace lhsync;
using namespace lhsync::sim;
namespace fs = std::filesystem;

namespace {

std::string RigText(const char *name) {
  std::string text;
  REQUIRE(ReadFile(std::string(LHSYNC_SOURCE_DIR) + "/tests/rigs/" + name, text));
  return text;
}

std::string TempPath(const char *name) {
  fs::path dir = fs::temp_directory_path() / "lhsync_sim_test";
  fs::create_directories(dir);
  return (dir / name).string();
}

// Two stations; noise off unless a test sets it.
std::string TwoStations(const std::string &extra = "") {
  return R"({ "name": "unit", "rig": "unused", "duration_s": 20,
    "alignment": {"yaw_deg": 30, "t_m": [0.5, 0.0, -0.3]},
    "stations": [
      {"serial": "LHB-00000001", "p_m": [-2.0, 2.2, -2.0], "aim_m": [0, 1, 0], "channel": 1},
      {"serial": "LHB-00000002", "p_m": [2.0, 2.2, 2.0], "aim_m": [0, 1, 0], "channel": 2}],
    "noise": {"pixel_sd_px": 0, "rotor_visible": 1, "placement_sd_m": 0, "placement_sd_deg": 0})" +
         extra + "}";
}

Simulator &Make(Simulator &sim, const std::string &scenario_text, const char *rig) {
  Scenario sc;
  std::string err;
  REQUIRE_MESSAGE(ParseScenario(scenario_text, sc, &err), err);
  REQUIRE_MESSAGE(sim.Init(sc, RigText(rig), &err), err);
  return sim;
}

std::string ReadAll(const std::string &path) {
  std::string text;
  REQUIRE(ReadFile(path, text));
  return text;
}

}  // namespace

TEST_CASE("a station in view gives a spot at the pixel the lens model gives") {
  for (const char *rig : {"quest_like.json", "frame_like.json"}) {
    Simulator sim;
    Make(sim, TwoStations(), rig);
    int found = 0;
    for (double t = 0.5; t < 20 && found < 20; t += 0.37) {
      HeadPose h = sim.Head(t);
      for (int cam : sim.Cameras()) {
        for (size_t k = 0; k < 2; k++) {
          double px, py;
          if (!sim.StationPixel(k, cam, h, px, py)) continue;
          const RigCamera &c = sim.rig().cams[cam];
          V3 st = k == 0 ? V3{-2.0, 2.2, -2.0} : V3{2.0, 2.2, 2.0};
          V3 o = h.p + h.R * c.t;
          V3 u = st - o;
          V3 dc = T(h.R * c.R) * (u * (1 / norm(u)));
          double lx = 0, ly = 0;
          REQUIRE(c.lens.Project(dc, lx, ly));
          CHECK(px == doctest::Approx(c.lens.cx + (lx - c.lens.cx) / c.ir_scale).epsilon(1e-12));
          CHECK(py == doctest::Approx(c.lens.cy + (ly - c.lens.cy) / c.ir_scale).epsilon(1e-12));
          // The engine's ray through that pixel points at the station.
          V3 ro, rd;
          REQUIRE(sim.rig().Ray(cam, px, py, ro, rd));
          V3 want = T(h.R) * (u * (1 / norm(u)));
          CHECK(norm(rd - want) < 1e-6);
          // The frame line holds the spot at that pixel (x10 = (px + 0.5) * 10).
          CameraFrame f = sim.MakeShortFrame(cam, t);
          bool spot = false;
          for (const Spot &s : f.spots)
            spot = spot || (s.x10 == (int)std::lround((px + 0.5) * 10) && s.y10 == (int)std::lround((py + 0.5) * 10));
          CHECK(spot);
          found++;
        }
      }
    }
    CHECK(found >= 5);
  }
}

TEST_CASE("a station behind the camera gives no spot") {
  Simulator sim;
  Make(sim, TwoStations(), "quest_like.json");
  int cam = sim.Cameras()[0];
  const RigCamera &c = sim.rig().cams[cam];
  // Head placed so that station 0 lies straight behind the camera.
  HeadPose h;
  h.R = M3();
  V3 axis = h.R * c.R.col(2);
  h.p = V3{-2.0, 2.2, -2.0} + axis * 1.5 - h.R * c.t;
  double px, py;
  CHECK_FALSE(sim.StationPixel(0, cam, h, px, py));
}

TEST_CASE("short-frame cadence follows the rig") {
  {
    Simulator sim;
    Make(sim, TwoStations(), "quest_like.json");
    CHECK(sim.ShortPeriod() == doctest::Approx(0.08));
    std::vector<double> s, l;
    sim.FrameTimes(sim.Cameras()[0], 1.0, 11.0, s, l);
    REQUIRE(s.size() >= 124);
    for (size_t i = 1; i < s.size(); i++) CHECK(s[i] - s[i - 1] == doctest::Approx(0.08).epsilon(1e-4));
    CHECK(l.size() >= 2 * s.size() - 2);
    // long, short, long on a 4-slot grid: the longs lie a quarter period before and after each short frame
    for (double t : s) {
      bool before = false, after = false;
      for (double u : l) {
        before = before || std::fabs(u - (t - 0.02)) < 1e-6;
        after = after || std::fabs(u - (t + 0.02)) < 1e-6;
      }
      if (t - 0.02 >= 1.0) CHECK(before);
      if (t + 0.02 < 11.0) CHECK(after);
    }
  }
  {
    Simulator sim;
    Make(sim, TwoStations(), "frame_like.json");
    CHECK(sim.ShortPeriod() == doctest::Approx(1.0 / 30));
    std::vector<double> s, l;
    sim.FrameTimes(sim.Cameras()[0], 1.0, 11.0, s, l);
    CHECK(l.empty());
    CHECK(s.size() >= 299);
  }
}

TEST_CASE("rotor timing follows the channel's period") {
  Simulator sim;
  Make(sim, TwoStations(R"(, "cadence": {"short_period_s": 0.08})"), "quest_like.json");
  // rotor_visible 1 in TwoStations: every phase sees the station
  for (double t = 0; t < 1; t += 0.001) CHECK(sim.RotorSees(0, t));
  Simulator half;
  std::string text = TwoStations();
  text.replace(text.find("\"rotor_visible\": 1"), 18, "\"rotor_visible\": 0.5");
  Make(half, text, "quest_like.json");
  for (size_t k = 0; k < 2; k++) {
    double tau = RotorPeriod((int)k + 1);
    int seen = 0, n = 0, same = 0;
    for (double t = 0.0001; t < 10; t += 0.00037) {
      n++;
      seen += half.RotorSees(k, t);
      same += half.RotorSees(k, t) == half.RotorSees(k, t + 7 * tau);
    }
    CHECK(seen / (double)n == doctest::Approx(0.5).epsilon(0.02));
    CHECK(same >= n - 2);
  }
  CHECK(RotorPeriod(1) != RotorPeriod(2));
}

TEST_CASE("two runs give equal metrics and equal recordings") {
  std::string text = TwoStations();
  text.replace(text.find("\"pixel_sd_px\": 0"), 16, "\"pixel_sd_px\": 0.2");
  std::string a = TempPath("a.lhrec"), b = TempPath("b.lhrec");
  std::string ma, mb;
  for (int run = 0; run < 2; run++) {
    Simulator sim;
    Make(sim, text, "quest_like.json");
    RunOptions opt;
    opt.out_path = run == 0 ? a : b;
    Metrics m;
    std::string err;
    REQUIRE_MESSAGE(sim.Run(opt, m, &err), err);
    CHECK(m.frames > 0);
    (run == 0 ? ma : mb) = MetricsJson("unit", 1, m);
  }
  CHECK(ma == mb);
  std::string ra = ReadAll(a), rb = ReadAll(b);
  CHECK(ra.size() > 1000);
  CHECK(ra == rb);
}

TEST_CASE("a station reported 15 cm off: under 15 s more than 10 cm off") {
  // spacing_15cm on the frame-like rig: the place step runs every kPlaceEveryFirst s until its first measurement.
  std::string text = R"({"name":"spacing_15cm","rig":"frame_like.json","duration_s":300,"alignment":{"yaw_deg":37.0,"t_m":[-2.3,0.0,-2.5]},
    "stations":[{"serial":"LHB-00000001","p_m":[-2.4,2.3,-2.4],"aim_m":[0.0,1.0,0.0],"channel":1},
                {"serial":"LHB-00000002","p_m":[2.4,2.0,2.1],"aim_m":[0.0,1.0,0.0],"channel":2}],
    "report_errors":[{"stations":["LHB-00000002"],"p_m":[0.109317,-0.006832,0.102485]}]})";
  Simulator sim;
  Make(sim, text, "frame_like.json");
  RunOptions opt;
  Metrics m;
  std::string err;
  REQUIRE_MESSAGE(sim.Run(opt, m, &err), err);
  CHECK(m.first_lock_s < 60);
  CHECK(m.off_10cm_s < 15);
}

TEST_CASE("two stations facing each other, no worn device: no time on the mirrored alignment") {
  // two_stations_facing on the frame-like rig: the mirror tie waits for the rotor check, which takes the right fit.
  std::string text = R"({"name":"two_stations_facing","rig":"frame_like.json","duration_s":300,"alignment":{"yaw_deg":37.0,"t_m":[-2.4,0.0,-0.1]},
    "stations":[{"serial":"LHB-00000001","p_m":[-2.5,2.2,0.0],"aim_m":[0.0,1.0,0.0],"channel":1},
                {"serial":"LHB-00000002","p_m":[2.5,2.2,0.0],"aim_m":[0.0,1.0,0.0],"channel":2}]})";
  Simulator sim;
  Make(sim, text, "frame_like.json");
  RunOptions opt;
  Metrics m;
  std::string err;
  REQUIRE_MESSAGE(sim.Run(opt, m, &err), err);
  CHECK(m.first_lock_s < 20);
  CHECK(m.off_10cm_s == 0);
  CHECK(m.max_error_after_lock_cm < 10);
}

TEST_CASE("stations that fit one another's places when turned: no time on a turned alignment") {
  // Without a device the tie waits for the rotor check; without channels, for the devices worn.
  const std::string square[] = {"-2.4,2.2,-2.4", "2.4,2.2,-2.4", "2.4,2.2,2.4", "-2.4,2.2,2.4"};
  const std::string triangle[] = {"-2.4,2.2,-1.4", "2.4,2.2,-1.4", "0.0,2.2,2.757"};
  std::vector<std::string> places(square, square + 4);
  std::string worn, tilt;
  bool channels = true;
  double most_cm = 50;
  SUBCASE("a square, no worn device") {}
  SUBCASE("a triangle, no worn device") { places.assign(triangle, triangle + 3); }
  SUBCASE("a square, worn devices, no channels") {
    channels = false;
    worn = R"(,"worn":[{"device":1,"offset_m":[0.0,-0.75,0.1],"rate_hz":10},{"device":2,"offset_m":[0.25,-0.45,-0.35],"rate_hz":10}])";
  }
  SUBCASE("a square tilted 8 deg, worn devices: their motion rules out the turned fits the tilt favours") {
    worn = R"(,"worn":[{"device":1,"offset_m":[0.0,-0.75,0.1],"rate_hz":10}])";
    tilt = R"(,"tilt_deg":8.0,"tilt_axis_deg":30.0)";
    most_cm = 150;  // the tilt alone, until the cameras level the room
  }
  for (int seed = 1; seed <= 4; seed++) {
    CAPTURE(seed);
    std::string text = R"({"name":"turned","rig":"frame_like.json","duration_s":60,"seed":)" + std::to_string(seed) +
                       R"(,"alignment":{"yaw_deg":37.0,"t_m":[-2.3,0.0,-2.5])" + tilt + R"(},"stations":[)";
    for (size_t i = 0; i < places.size(); i++) {
      const std::string n = std::to_string(i + 1);
      text += (i ? "," : "") + std::string(R"({"serial":"LHB-0000000)") + n + R"(","p_m":[)" + places[i] +
              R"(],"aim_m":[0.0,1.0,0.0])" + (channels ? ",\"channel\":" + n : "") + "}";
    }
    text += "]" + worn + "}";
    Simulator sim;
    Make(sim, text, "frame_like.json");
    RunOptions opt;
    Metrics m;
    std::string err;
    REQUIRE_MESSAGE(sim.Run(opt, m, &err), err);
    CHECK(m.first_lock_s < (tilt.empty() ? 20 : 40));
    CHECK(m.max_error_after_lock_cm < most_cm);
  }
}

TEST_CASE("scenario validation names the unknown key") {
  Scenario sc;
  std::string err;
  std::string text = TwoStations(R"(, "bogus": 1)");
  CHECK_FALSE(ParseScenario(text, sc, &err));
  CHECK(err == "unknown key \"bogus\" in scenario");
  text = TwoStations();
  text.replace(text.find("\"channel\": 1"), 12, "\"channel\": 1, \"colour\": 2");
  CHECK_FALSE(ParseScenario(text, sc, &err));
  CHECK(err == "unknown key \"colour\" in stations[0]");
  text = TwoStations(R"(, "noise_floor": {})");
  CHECK_FALSE(ParseScenario(text, sc, &err));
  CHECK(err.find("noise_floor") != std::string::npos);
  CHECK_FALSE(ParseScenario(R"({"name": "x", "rig": "r"})", sc, &err));
  CHECK(err == "scenario.stations is required");
  CHECK_FALSE(ParseScenario(TwoStations(R"(, "imu": [{"device": 3}])"), sc, &err));
  CHECK(err == "imu[0].device is not a device of worn");
  CHECK_FALSE(ParseScenario(TwoStations(R"(, "worn": [{"device": 3}], "imu": [{"device": 3, "gain": 1}])"), sc, &err));
  CHECK(err == "unknown key \"gain\" in imu[0]");
  CHECK(ParseScenario(TwoStations(R"(, "worn": [{"device": 3}], "imu": [{"device": 3}])"), sc, &err));
  CHECK(ParseScenario(TwoStations(), sc, &err));
}
