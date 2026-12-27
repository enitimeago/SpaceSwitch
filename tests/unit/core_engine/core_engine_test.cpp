#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <random>
#include <string>
#include <vector>

#include "core/engine/engine.h"
#include "core/engine/probe.h"
#include "core/engine/record_lines.h"
#include "core/engine/recorder.h"
#include "core/engine/settings.h"
#include "core/rig/rig.h"
#include "core/util/files.h"
#include "third_party/doctest/doctest.h"

using namespace lhsync;
namespace fs = std::filesystem;

namespace {

struct Sink : EventSink {
  std::vector<std::string> lines;
  std::vector<std::string> codes;
  void OnEvent(const Event &e) override {
    lines.push_back(FormatEvent(e));
    codes.push_back(e.code);
  }
};

std::string TempDir(const char *name) {
  fs::path dir = fs::temp_directory_path() / "lhsync_core_engine_test" / name;
  fs::remove_all(dir);
  fs::create_directories(dir);
  return dir.string();
}

std::string QuestPayload() {
  std::string text;
  REQUIRE(ReadFile(std::string(LHSYNC_SOURCE_DIR) + "/headsets/quest/tests/payload.json", text));
  return text;
}

StationSnapshot TwoStations(bool settled) {
  StationSnapshot s;
  s.settled = settled;
  StationPose a, b;
  a.serial = "LHB-00000001";
  a.p = {-2, 2.4, -2};
  a.channel = 1;
  a.generation = Generation::V2;
  b.serial = "LHB-00000002";
  b.p = {2, 2.3, 2};
  b.R = Ry(3.14159265358979323846);
  b.channel = 2;
  b.generation = Generation::V2;
  s.stations = {a, b};
  return s;
}

bool Has(const Sink &sink, const std::string &line) {
  for (const std::string &l : sink.lines)
    if (l.rfind(line, 0) == 0) return true;
  return false;
}

int UsedCamera() {
  CameraRig rig;
  RigTraits traits;
  REQUIRE(ParseRig(QuestPayload(), rig, traits, nullptr));
  for (int i = 0; i < kMaxCam; i++)
    if (rig.Used(i)) return i;
  return -1;
}

CameraFrame Frame(int64_t t_us) {
  CameraFrame f;
  f.cam = 0;
  f.t_us = t_us;
  f.nblobs = 0;
  return f;
}

}  // namespace

TEST_CASE("engine: state order") {
  Sink sink;
  Engine::Config cfg;
  cfg.data_dir = TempDir("state");
  Engine e(cfg, sink);
  CHECK(e.GetStatus(1).state == EngineState::NoCameras);
  e.SetPaused(true);
  CHECK(e.GetStatus(1).state == EngineState::Paused);
  CHECK(e.GetStatus(1).paused);
  e.SetPaused(false);

  std::string err;
  REQUIRE_MESSAGE(e.SetRig(QuestPayload(), &err), err);
  e.OnCameraFrame(10, Frame(5000000));
  EngineStatus s = e.GetStatus(10.5);
  CHECK(s.state == EngineState::NoStations);
  CHECK(s.cameras_used == 2);
  CHECK(s.frame_age_s == doctest::Approx(0.5));

  e.SetStations(TwoStations(false));
  s = e.GetStatus(10.5);
  CHECK(s.state == EngineState::Settling);
  CHECK(s.stations_listed == 2);
  CHECK(!s.settled);

  // One station placed, the other seen but not placed yet; then the other gone.
  StationSnapshot one = TwoStations(false);
  one.stations.pop_back();
  one.placing = 1;
  e.SetStations(one);
  CHECK(e.GetStatus(10.5).state == EngineState::Settling);
  one.placing = 0;
  e.SetStations(one);
  CHECK(e.GetStatus(10.5).state == EngineState::NoStations);

  e.SetStations(TwoStations(true));
  e.Tick(10.5);
  s = e.GetStatus(10.5);
  CHECK(s.state == EngineState::Acquiring);
  CHECK(!s.has);
  CHECK(!s.locked);
  REQUIRE(s.stations.size() == 2);
  CHECK(s.stations[0].serial == "LHB-00000001");
  CHECK(s.stations[0].generation == Generation::V2);
  CHECK(s.stations[1].channel == 2);

  e.SetPaused(true);
  CHECK(e.GetStatus(10.5).state == EngineState::Paused);  // Paused comes before every other state
  e.SetPaused(false);

  CHECK(e.GetStatus(13).state == EngineState::NoCameras);  // 3 s without a camera frame

  e.OnBodyPose(1, 12.9, V3{0, 1, 0});
  CHECK(e.GetStatus(13).tracked_devices == 1);
  CHECK(e.GetStatus(15.5).tracked_devices == 0);

  bool anchor_event = false;
  for (const std::string &c : sink.codes) anchor_event |= c == "room.anchor_set";
  CHECK(anchor_event);
}

TEST_CASE("engine: state names") {
  CHECK(std::string(EngineStateName(EngineState::Paused)) == "paused");
  CHECK(std::string(EngineStateName(EngineState::NoCameras)) == "no_cameras");
  CHECK(std::string(EngineStateName(EngineState::NoStations)) == "no_stations");
  CHECK(std::string(EngineStateName(EngineState::Settling)) == "settling");
  CHECK(std::string(EngineStateName(EngineState::Acquiring)) == "acquiring");
  CHECK(std::string(EngineStateName(EngineState::Aligned)) == "aligned");
  CHECK(std::string(HeadMotionName(HeadMotion::Frozen)) == "frozen");
  CHECK(std::string(LevelSourceName(LevelSource::Imu)) == "imu");
}

TEST_CASE("engine: an empty data folder keeps no file") {
  Sink sink;
  Engine::Config cfg;
  cfg.data_dir = "";
  Engine e(cfg, sink);
  CHECK(e.SetRig(QuestPayload(), nullptr));
  e.SetStations(TwoStations(true));
  e.Tick(1);
  e.Realign();
  CHECK(!FileExists("stations.json"));
  CHECK(!FileExists("state.json"));
}

TEST_CASE("engine: rejected rig") {
  Sink sink;
  Engine e(Engine::Config(), sink);
  std::string err;
  CHECK(!e.SetRig("{\"kind\": \"unknown\"}", &err));
  CHECK(!err.empty());
}

TEST_CASE("settings: defaults and round trip") {
  Settings d;
  CHECK(SettingsJson(d) ==
        "{\"version\":1,\"enabled\":true,\"hosts\":[],\"level_with_imu\":true,\"hide_unplaced\":true,"
        "\"record_sessions\":false,\"show_window_on_start\":true,\"check_updates\":true,"
        "\"controller_relay\":false}");
  std::string dir = TempDir("settings");
  Settings s;
  CHECK(LoadSettings(dir, s, nullptr));  // absent file: defaults
  CHECK(SettingsJson(s) == SettingsJson(d));
  s.enabled = false;
  s.hosts = {"192.168.1.30", "192.168.1.31"};
  s.record_sessions = true;
  s.check_updates = false;
  REQUIRE(SaveSettings(dir, s, nullptr));
  CHECK(!FileExists(JoinPath(dir, "settings.json.tmp")));
  Settings back;
  REQUIRE(LoadSettings(dir, back, nullptr));
  CHECK(SettingsJson(back) == SettingsJson(s));
}

TEST_CASE("settings: invalid file") {
  std::string dir = TempDir("settings_invalid");
  std::string path = JoinPath(dir, "settings.json");
  REQUIRE(WriteFileAtomic(path, "{\n  \"enabled\": false,\n  \"hosts\": [\n}\n"));
  Sink sink;
  Settings s;
  s.enabled = false;
  CHECK(!LoadSettings(dir, s, &sink));
  CHECK(s.enabled);  // defaults
  REQUIRE(sink.lines.size() == 1);
  CHECK(sink.lines[0] == "file.invalid path=settings.json line=4");
  CHECK(FileExists(path));  // left in place
  REQUIRE(SaveSettings(dir, s, &sink));
  CHECK(FileExists(InvalidPath(path)));
  Settings back;
  CHECK(LoadSettings(dir, back, &sink));
  // A folder that cannot be written.
  sink.lines.clear();
  CHECK_FALSE(SaveSettings(JoinPath(dir, "gone"), s, &sink));
  REQUIRE(sink.lines.size() == 1);
  CHECK(sink.lines[0].rfind("settings.not_saved", 0) == 0);
}

TEST_CASE("settings: set") {
  Settings s;
  std::string err;
  JVal v;
  REQUIRE(JParse("false", v));
  CHECK(SetSetting(s, "level_with_imu", v, &err));
  CHECK(!s.level_with_imu);
  CHECK(!SetSetting(s, "hosts", v, &err));
  CHECK(err.find("hosts") != std::string::npos);
  CHECK(!SetSetting(s, "colour", v, &err));
  REQUIRE(JParse("[\"192.168.1.40\"]", v));
  CHECK(SetSetting(s, "hosts", v, &err));
  REQUIRE(s.hosts.size() == 1);
  REQUIRE(JParse("[1]", v));
  CHECK(!SetSetting(s, "hosts", v, &err));
  CHECK(s.hosts.size() == 1);
}

TEST_CASE("recorder: memory, file and dump") {
  std::string dir = TempDir("recorder");
  Recorder r(10, 1 << 20);
  r.SetMeta(0, "{\"lhsync\":\"2.0.0\"}");
  r.SetRig(0, "{\"kind\":\"lhsync_rig\"}");
  for (int i = 0; i < 30; i++) r.Write(i, "P " + std::to_string(i));
  std::string path = JoinPath(dir, "dump.lhrec");
  std::string err;
  REQUIRE(r.Dump(path, &err));
  std::string text;
  REQUIRE(ReadFile(path, text));
  CHECK(text.rfind("LHSYNC-RECORDING 2\n0 M {\"lhsync\":\"2.0.0\"}\n0 C 21 lhsync_rig\n{\"kind\":\"lhsync_rig\"}\n", 0) == 0);
  CHECK(text.find("19000000000 P 19\n") != std::string::npos);
  CHECK(text.find("18000000000 P 18\n") == std::string::npos);  // older than 10 s before the newest line
  CHECK(!r.recording());
  std::string live = JoinPath(dir, "live.lhrec");
  REQUIRE(r.Open(live, &err));
  CHECK(r.recording());
  CHECK(r.path() == live);
  r.Write(30.5, "Q 1 2 3");
  r.Close();
  REQUIRE(ReadFile(live, text));
  CHECK(text.find("30500000000 Q 1 2 3\n") != std::string::npos);
  CHECK(!r.Open(JoinPath(dir, "missing/x.lhrec"), &err));
  CHECK(!err.empty());
}

TEST_CASE("engine rule: unsettled stations, spots counted and not used") {
  Sink sink;
  Engine e(Engine::Config(), sink);
  REQUIRE(e.SetRig(QuestPayload(), nullptr));
  e.SetStations(TwoStations(false));
  CameraFrame f = Frame(5000000);
  f.cam = UsedCamera();
  f.spots = {{3200, 2400, 4, 255}, {1200, 800, 3, 255}};
  f.nblobs = 2;
  e.OnCameraFrame(10, f);
  std::string summary = e.SpotSummary();
  CHECK(summary.find(" spots=2 ") != std::string::npos);
  CHECK(summary.find(" unsettled=2") != std::string::npos);
  CHECK(summary.find(" used=0 ") != std::string::npos);
  CHECK(e.GetStatus(10).state == EngineState::Settling);
}

TEST_CASE("engine rule: an epoch change drops older sightings when a station lies 5 cm from its place at the last") {
  Sink sink;
  Engine e(Engine::Config(), sink);
  StationSnapshot s = TwoStations(true);
  e.SetStations(s);
  e.Tick(1);
  CHECK(!Has(sink, "station.epoch"));
  s.epoch = 7;
  s.stations[1].p.x += 0.02;
  e.SetStations(s);
  e.Tick(2.5);
  CHECK(Has(sink, "station.epoch epoch=7 moved_mm=20.0 sightings_dropped=false"));
  // The place at the last epoch counts, not the place at the last step.
  s.stations[1].p.x += 0.02;
  e.SetStations(s);
  e.Tick(4);
  s.epoch = 8;
  s.stations[1].p.x += 0.02;
  e.SetStations(s);
  e.Tick(5.5);
  CHECK(Has(sink, "station.epoch epoch=8 moved_mm=40.0 sightings_dropped=false"));
  s.epoch = 9;
  s.stations[0].p.z -= 0.06;
  e.SetStations(s);
  e.Tick(7);
  CHECK(Has(sink, "station.epoch epoch=9 moved_mm=60.0 sightings_dropped=true"));
  // Another set of stations: dropped, no distance.
  StationPose c = s.stations[1];
  c.serial = "LHB-00000003";
  c.p = {0, 2.4, 3};
  s.stations.push_back(c);
  s.epoch = 10;
  e.SetStations(s);
  e.Tick(8.5);
  CHECK(Has(sink, "station.epoch epoch=10 sightings_dropped=true"));
}

TEST_CASE("engine rule: a station of a held room stands at the mean of its source's places") {
  Sink sink;
  Engine e(Engine::Config(), sink);
  EngineCore *core = EngineProbe::Last();
  REQUIRE(core);
  // The solver's place of station 1 (reference frame).
  auto placed = [&]() {
    std::vector<std::string> keys;
    std::vector<V3> S, Z;
    EngineProbe::solver(*core).Stations(keys, S, Z);
    REQUIRE(keys.size() == 2);
    REQUIRE(keys[0] == "LHB-00000001");
    return S[0];
  };
  StationSnapshot s = TwoStations(true);
  s.origin = StationOrigin::OpenHouse;
  s.held = true;
  const V3 p0 = s.stations[0].p;
  double t = 1;
  // 200 steps with the source's place 10 mm either side of p0.
  for (int i = 0; i < 200; i++, t += 1) {
    s.stations[0].p = p0 + V3{i % 2 ? 0.01 : -0.01, 0, 0};
    e.SetStations(s);
    e.Tick(t);
  }
  CHECK(norm(placed() - p0) < 0.001);
  CHECK(norm(s.stations[0].p - p0) > 0.009);
  // Unsettled places leave the mean as it is.
  s.settled = false;
  s.stations[0].p = p0 + V3{0, 0.04, 0};
  e.SetStations(s);
  e.Tick(t);
  t += 1;
  CHECK(norm(placed() - p0) < 0.001);
  s.settled = true;
  // 30 mm off: the mean follows slowly; 60 steps in a row 20 mm or more off start the mean again there.
  const V3 p1 = p0 + V3{0.03, 0, 0};
  s.stations[0].p = p1;
  for (int i = 0; i < 59; i++, t += 1) {
    e.SetStations(s);
    e.Tick(t);
  }
  CHECK(!Has(sink, "room.steady_restart"));
  CHECK(norm(placed() - p0) < 0.01);
  e.SetStations(s);
  e.Tick(t);
  t += 1;
  CHECK(Has(sink, "room.steady_restart station=LHB-00000001"));
  CHECK(sink.lines.back().find("off_steps=60 sightings_dropped=false") != std::string::npos);
  CHECK(norm(placed() - p1) < 1e-9);
  // 60 mm off: at once, and the sightings before are dropped.
  s.stations[0].p = p1 + V3{0, 0, -0.06};
  e.SetStations(s);
  e.Tick(t);
  t += 1;
  CHECK(sink.lines.back().find("off_steps=1 sightings_dropped=true") != std::string::npos);
  CHECK(norm(placed() - s.stations[0].p) < 1e-9);
  // A fitted room: the source's place as it is.
  s.held = false;
  s.stations[0].p = p1 + V3{0.01, 0, -0.06};
  e.SetStations(s);
  e.Tick(t);
  CHECK(norm(placed() - s.stations[0].p) < 1e-6);
}

TEST_CASE("engine rule: one position per device per 0.1 s is kept and recorded") {
  Sink sink;
  Engine e(Engine::Config(), sink);
  Recorder r(60, 1 << 20);
  e.SetRecorder(&r);
  for (int i = 0; i <= 350; i++) {
    e.OnBodyPose(3, 10 + i * 0.001, V3{0.1, 1, 0.2});
    if (i % 2 == 0) e.OnBodyPose(4, 10 + i * 0.001, V3{0.3, 1, 0.2});
  }
  e.SetRecorder(nullptr);
  std::string path = JoinPath(TempDir("body_lines"), "d.lhrec"), text;
  REQUIRE(r.Dump(path, nullptr));
  REQUIRE(ReadFile(path, text));
  int n3 = 0, n4 = 0;
  for (size_t at = text.find(" B "); at != std::string::npos; at = text.find(" B ", at + 1))
    (text[at + 3] == '3' ? n3 : n4)++;
  CHECK(n3 == 4);
  CHECK(n4 == 4);
  CHECK(e.GetStatus(10.4).tracked_devices == 2);
}

TEST_CASE("engine rule: a room change against room.json resets the room") {
  Sink sink;
  Engine::Config cfg;
  cfg.data_dir = TempDir("room_change");
  Engine e(cfg, sink);
  StationSnapshot s = TwoStations(true);
  s.origin = StationOrigin::OpenHouse;
  s.held = true;
  s.room = "room-a";
  e.SetStations(s);
  e.Tick(1);
  std::string text;
  REQUIRE(ReadFile(JoinPath(cfg.data_dir, "room.json"), text));
  CHECK(text.find("openhouse") != std::string::npos);
  CHECK(text.find("room-a") != std::string::npos);
  s.room = "room-b";
  e.SetStations(s);
  e.Tick(2.5);
  CHECK(Has(sink, "room.changed room=room-b room_file=room-a"));
  CHECK(Has(sink, "engine.reset_room"));
  REQUIRE(ReadFile(JoinPath(cfg.data_dir, "room.json"), text));
  CHECK(text.find("room-b") != std::string::npos);
}

TEST_CASE("engine rule: the frame follows a held room that its driver levels") {
  for (int count : {2, 3}) {
    CAPTURE(count);
    Sink sink;
    Engine e(Engine::Config(), sink);
    EngineCore *core = EngineProbe::Last();
    REQUIRE(core);
    StationSnapshot s = TwoStations(true);
    s.origin = StationOrigin::OpenHouse;
    s.held = true;
    if (count == 3) {
      StationPose c = s.stations[1];
      c.serial = "LHB-00000003";
      c.p = {2, 2.2, -2};
      s.stations.push_back(c);
    }
    e.SetStations(s);
    e.Tick(1);
    std::vector<std::string> keys;
    std::vector<V3> S0, S1, Z;
    EngineProbe::solver(*core).Stations(keys, S0, Z);
    REQUIRE((int)S0.size() == count);
    // 45 steps of 0.2 deg about the first station, which stays in its place.
    const StationSnapshot start = s;
    const V3 pivot = start.stations[0].p;
    M3 turn;
    s.settled = false;
    for (int i = 1; i <= 45; i++) {
      turn = Tilt(0.2 * i / kDeg, 0);
      for (size_t k = 0; k < s.stations.size(); k++) {
        s.stations[k].p = turn * (start.stations[k].p - pivot) + pivot;
        s.stations[k].R = turn * start.stations[k].R;
      }
      e.SetStations(s);
      e.Tick(1 + i);
    }
    s.settled = true;
    e.SetStations(s);
    e.Tick(47);
    CHECK(TiltDeg(turn) == doctest::Approx(9.0));
    EngineProbe::solver(*core).Stations(keys, S1, Z);
    REQUIRE(S1.size() == S0.size());
    for (size_t k = 0; k < S0.size(); k++) CHECK(norm(S1[k] - S0[k]) < 1e-6);
    M3 C, now;
    std::string key;
    REQUIRE(e.GravityFrame(C, now, key));
    CHECK(RotDeg(C * turn) < 1e-4);
  }
}

TEST_CASE("engine rule: the frame follows the change all stations of a held room share") {
  // Each station has its own noise at every step: 1 mm and 0.02 deg, times noise.
  struct Case { const char *name; M3 turn; V3 about; int steps; double noise; bool hidden, own; };
  const Case cases[] = {
      {"levelled slowly about the floor", Tilt(1.0 / kDeg, 0.3 / kDeg), {0.5, 0, 0.3}, 500, 1, false, false},
      {"levelled fast", Tilt(4.0 / kDeg, 0), {0.5, 0, 0.3}, 4, 1, false, false},
      {"turned about the vertical", Ry(5.0 / kDeg), {0.5, 0, 0.3}, 100, 1, false, false},
      {"still", M3(), {}, 600, 1, false, false},
      {"a station placed again by 6 cm and 0.3 deg meanwhile", Tilt(1.0 / kDeg, 0), {-2, 2.4, -2}, 600, 0.3, false, true},
      {"the first station out of sight half of the time", Tilt(1.0 / kDeg, 0), {-2, 2.4, -2}, 600, 0.3, true, false}};
  const V3 more[] = {{2, 2.2, -2}, {-2.2, 2.5, 2}, {0, 2.6, 2.8}};
  for (const Case &c : cases)
    for (size_t count : {2, 3, 5}) {
      CAPTURE(c.name);
      CAPTURE(count);
      std::mt19937 rng(1);
      std::normal_distribution<double> N;
      Sink sink;
      Engine e(Engine::Config(), sink);
      StationSnapshot s = TwoStations(true);
      s.origin = StationOrigin::OpenHouse;
      s.held = true;
      while (s.stations.size() < count) {
        StationPose p = s.stations[1];
        p.serial = "LHB-0000000" + std::to_string(s.stations.size() + 1);
        p.p = more[s.stations.size() - 2];
        s.stations.push_back(p);
      }
      const StationSnapshot start = s;
      e.SetStations(s);
      e.Tick(1);
      const V3 whole = RotVec(c.turn);
      M3 turn;
      for (int i = 1; i <= c.steps; i++) {
        turn = FromRotVec(whole * (double(i) / c.steps));
        const double own = c.own ? 1 - std::exp(-i / 120.0) : 0;
        s.stations.clear();
        for (size_t k = 0; k < count; k++) {
          if (k == 0 && c.hidden && (i / 100) % 2) continue;
          StationPose p = start.stations[k];
          V3 off = V3{N(rng), N(rng), N(rng)} * (0.001 * c.noise);
          M3 R = Tilt(N(rng) * 0.02 * c.noise / kDeg, N(rng) * 0.02 * c.noise / kDeg);
          if (k + 1 == count) {
            off = off + V3{0.05, 0.02, -0.03} * own;
            R = Tilt(0.3 * own / kDeg, 0) * R;
          }
          p.p = turn * (p.p + off - c.about) + c.about;
          p.R = turn * R * p.R;
          s.stations.push_back(p);
        }
        e.SetStations(s);
        e.Tick(1 + i);
      }
      M3 C, now;
      std::string key;
      REQUIRE(e.GravityFrame(C, now, key));
      CHECK(RotDeg(C * turn) < 0.06);
    }
}

TEST_CASE("engine rule: another room drops the stations and the gravity frame of the one before") {
  Sink sink;
  Engine e(Engine::Config(), sink);
  EngineCore *core = EngineProbe::Last();
  REQUIRE(core);
  StationSnapshot s = TwoStations(true);
  s.origin = StationOrigin::OpenHouse;
  s.held = true;
  s.room = "room-a";
  e.SetStations(s);
  e.Tick(1);
  M3 C, turn;
  std::string key_a, key_b;
  REQUIRE(e.GravityFrame(C, turn, key_a));
  // The new room starts at the same anchor (the station nearest the origin), and the other station is gone.
  s.room = "room-b";
  s.stations.erase(s.stations.begin());
  e.SetStations(s);
  e.Tick(2);
  std::vector<std::string> keys;
  std::vector<V3> S, Z;
  EngineProbe::solver(*core).Stations(keys, S, Z);
  CHECK(keys == std::vector<std::string>{"LHB-00000002"});
  REQUIRE(e.GravityFrame(C, turn, key_b));
  CHECK(key_a != key_b);
}

TEST_CASE("engine: Realign keeps the pose delays and drops the saved stations") {
  Sink sink;
  Engine::Config cfg;
  cfg.data_dir = TempDir("realign");
  cfg.per_headset_state = false;
  std::string path = JoinPath(cfg.data_dir, "state.json");
  REQUIRE(WriteFileAtomic(path,
                          "{\"version\": 1, \"stations\": {\"LHB-00000001\": [-1.5, 2.4, -2], \"LHB-00000002\": "
                          "[2.5, 2.3, 2]}, \"alignment\": [0, 0.5, 0, 0], \"pose_delay_s\": {\"replay\": 0.0125}}"));
  Engine e(cfg, sink);
  e.SetStreamer("replay");
  CHECK(Has(sink, "timing.restored streamer=replay pose_delay_ms=12.5"));
  e.SetStations(TwoStations(true));
  e.Tick(1);
  REQUIRE(Has(sink, "align.seeded "));
  CHECK(e.GetStatus(1).has);
  CHECK(e.GetStatus(1).t.x == doctest::Approx(0.5));
  e.Realign();
  CHECK(Has(sink, "engine.realign had_alignment=true refuse_near_m=0.3 refuse_s=600"));
  EngineStatus st = e.GetStatus(1);
  CHECK(!st.has);
  CHECK(st.pose_delay_ms == doctest::Approx(12.5));
  std::string text;
  REQUIRE(ReadFile(path, text));
  CHECK(text.find("LHB-00000001") == std::string::npos);
  CHECK(text.find("0.0125") != std::string::npos);
}

TEST_CASE("engine: the gravity filter levels a frame of four stations") {
  Sink sink;
  Engine::Config cfg;
  cfg.data_dir = "";
  Engine e(cfg, sink);
  StationSnapshot s = TwoStations(true);
  StationPose c = s.stations[0], d = s.stations[1];
  c.serial = "LHB-00000003";
  c.p = {2, 2.2, -2};
  c.channel = 3;
  d.serial = "LHB-00000004";
  d.p = {-2, 2.2, 2};
  d.channel = 4;
  s.stations.push_back(c);
  s.stations.push_back(d);
  e.SetStations(s);
  e.Tick(1);
  M3 C, turn;
  std::string key;
  CHECK(e.GravityFrame(C, turn, key));
  CHECK(!key.empty());
}

TEST_CASE("engine: pose delay before one is learned") {
  Sink sink;
  Engine::Config cfg;
  cfg.data_dir = "";
  cfg.per_headset_state = false;
  Engine e(cfg, sink);
  e.SetStreamer("replay");
  CHECK(e.GetStatus(1).pose_delay_ms == doctest::Approx(15.0));
  Engine::Config arrival = cfg;
  arrival.arrival_clock = true;
  Engine a(arrival, sink);
  CHECK(a.GetStatus(1).pose_delay_ms == doctest::Approx(20.0));
}

TEST_CASE("engine: invalid state.json and room.json") {
  Sink sink;
  Engine::Config cfg;
  cfg.data_dir = TempDir("invalid_files");
  cfg.per_headset_state = false;
  REQUIRE(WriteFileAtomic(JoinPath(cfg.data_dir, "state.json"), "{\n \"stations\": [\n"));
  REQUIRE(WriteFileAtomic(JoinPath(cfg.data_dir, "room.json"), "{\"anchor\": 3}"));
  Engine e(cfg, sink);
  CHECK(Has(sink, "file.invalid path=room.json line=1"));
  CHECK(Has(sink, "file.invalid path=state.json line="));
  e.SetStations(TwoStations(true));
  e.Tick(1);
  CHECK(FileExists(JoinPath(cfg.data_dir, "room.json.invalid")));
  CHECK(FileExists(JoinPath(cfg.data_dir, "room.json")));
}

TEST_CASE("engine: input times are the times of the recording's stamps") {
  std::string dir = TempDir("stamp_times");
  Sink sink;
  Engine::Config cfg;
  cfg.data_dir = "";
  Engine e(cfg, sink);
  EngineCore *core = EngineProbe::Last();
  REQUIRE(core);
  Recorder r(1e9, (size_t)1 << 20);
  std::string path = JoinPath(dir, "r.lhrec"), err;
  REQUIRE(r.Open(path, &err));
  e.SetRecorder(&r);
  const double t_in = 1000.0 + 1.0 / 90 + 0.3e-9;  // not a whole ns
  e.OnHeadPose(t_in, Quat{1, 0, 0, 0}, V3{0, 1.6, 0});
  e.SetRecorder(nullptr);
  r.Close();
  V3 p;
  double t_kept = 0;
  REQUIRE(EngineProbe::poses(*core).Latest(p, &t_kept));
  std::string text;
  REQUIRE(ReadFile(path, text));
  size_t at = text.find(" P ");
  REQUIRE(at != std::string::npos);
  size_t begin = text.rfind('\n', at) + 1;
  double t_stamp = std::atoll(text.c_str() + begin) / 1e9;  // as lhsync_replay reads a stamp
  CHECK(t_kept == t_stamp);
  CHECK(t_kept == StampTime(t_in));
  CHECK(t_kept != t_in);
}
