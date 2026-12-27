// headset_state, record_lines and recorder.
#ifdef __linux__
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

#include <atomic>
#include <chrono>
#include <filesystem>
#include <string>
#include <thread>
#include <vector>

#include "core/engine/headset_state.h"
#include "core/engine/record_lines.h"
#include "core/engine/recorder.h"
#include "core/util/files.h"
#include "core/util/strings.h"
#include "third_party/doctest/doctest.h"

using namespace lhsync;
namespace fs = std::filesystem;

namespace {

std::string Dir(const char *name) {
  fs::path dir = fs::temp_directory_path() / "lhsync_record_test" / name;
  fs::remove_all(dir);
  fs::create_directories(dir);
  return dir.string();
}

size_t Count(const std::string &text, const std::string &what) {
  size_t n = 0;
  for (size_t p = text.find(what); p != std::string::npos; p = text.find(what, p + 1)) n++;
  return n;
}

}  // namespace

TEST_CASE("headset state: key") {
  CHECK(HeadsetKey("Quest Pro", "1a2b3c4d") == "Quest-Pro-1a2b3c4d");
  CHECK(HeadsetKey("  Steam  Frame!! ", "") == "Steam-Frame");
  CHECK(HeadsetKey("", "00000001") == "headset-00000001");
  CHECK(HeadsetKey(std::string(40, 'a'), "") == std::string(32, 'a'));
  CHECK(HeadsetStatePath("", "k").empty());
  CHECK(HeadsetStatePath("d", "k") == "d/headsets/k/state.json");
}

TEST_CASE("headset state: round trip and invalid file") {
  std::string dir = Dir("state");
  std::string path = HeadsetStatePath(dir, "Model-00000001");
  HeadsetState s;
  s.stations["LHB-00000001"] = {1.25, 2.5, -0.125};
  s.alignment = {0.1, 1, 2, 3};
  s.pose_delay_s["replay"] = 0.0185;
  REQUIRE(SaveHeadsetState(path, s, false));
  CHECK(!FileExists(path + ".tmp"));
  HeadsetState back;
  int line = 0;
  REQUIRE(LoadHeadsetState(path, back, &line) == StateLoad::Ok);
  CHECK(HeadsetStateText(back) == HeadsetStateText(s));
  CHECK(back.stations["LHB-00000001"].z == -0.125);
  CHECK(back.pose_delay_s["replay"] == 0.0185);

  REQUIRE(WriteFileAtomic(path, "{\n \"stations\": {\n"));
  CHECK(LoadHeadsetState(path, back, &line) == StateLoad::Invalid);
  CHECK(line >= 2);
  CHECK(back.stations.empty());
  REQUIRE(SaveHeadsetState(path, s, true));
  CHECK(FileExists(InvalidPath(path)));
  CHECK(LoadHeadsetState(JoinPath(dir, "none.json"), back, &line) == StateLoad::Missing);
}

TEST_CASE("record lines: round trip") {
  Quat q{0.9238795325112867, 0.1, -0.3826834323650898, 1e-17};
  V3 p{1.0 / 3, -2.5e-9, 1e10};
  Quat q2;
  V3 p2;
  std::string line = PoseLine(q, p);
  REQUIRE(line.rfind("P ", 0) == 0);
  REQUIRE(ParsePoseLine(line.c_str() + 2, q2, p2));
  CHECK(q2.w == q.w);
  CHECK(q2.z == q.z);
  CHECK(p2.x == p.x);
  CHECK(p2.y == p.y);
  CHECK(!ParsePoseLine("1 2 3", q2, p2));

  int dev;
  V3 raw;
  REQUIRE(ParseBodyLine(BodyLine(7, p).c_str() + 2, dev, raw));
  CHECK(dev == 7);
  CHECK(raw.x == p.x);

  double a, b, h;
  REQUIRE(ParseClockLine(ClockLine(1.1, 2.2, 3.000000001).c_str() + 2, a, b, h));
  CHECK(h == 3.000000001);

  double t;
  REQUIRE(ParseTickLine(TickLine(7694.700000000001).c_str() + 2, t));
  CHECK(t == 7694.700000000001);

  StationSnapshot s;
  s.origin = StationOrigin::OpenHouse;
  s.held = true;
  s.settled = false;
  s.epoch = 12345678901234ull;
  s.room = "my room";
  StationPose st;
  st.serial = "LHB-00000001";
  st.channel = 3;
  st.generation = Generation::V2;
  st.p = {0.1, 2.2, -3.3};
  st.R = Ry(0.3);
  s.stations = {st, st};
  s.stations[1].serial = "LHB-00000002";
  s.stations[1].generation = Generation::V1;
  StationSnapshot back;
  line = StationsLine(s);
  REQUIRE(ParseStationsLine(line.c_str() + 2, back));
  CHECK(StationsLine(back) == line);
  CHECK(back.room == "my room");
  CHECK(back.epoch == s.epoch);
  CHECK(back.stations[1].generation == Generation::V1);
  CHECK(back.stations[0].R.m[0][2] == st.R.m[0][2]);
  StationSnapshot empty;
  REQUIRE(ParseStationsLine(StationsLine(empty).c_str() + 2, back));
  CHECK(back.stations.empty());
  CHECK(back.room.empty());
  CHECK(!ParseStationsLine("runtime 0 1 0 - 2 LHB-1 0 v2 1 2 3", back));
}

TEST_CASE("record lines: the engine configuration of the M record") {
  Engine::Config c;
  c.learn_timing = false;
  c.arrival_clock = true;
  c.learn_grid = true;
  c.per_headset_state = false;
  JsonWriter w;
  w.BeginObject().Key("streamer").Str("x");
  WriteEngineConfig(w, c);
  w.EndObject();
  JVal meta;
  REQUIRE(JParse(w.str(), meta));
  Engine::Config back;
  REQUIRE(ReadEngineConfig(meta, back));
  CHECK(back.learn_timing == false);
  CHECK(back.arrival_clock == true);
  CHECK(back.learn_grid == true);
  CHECK(back.per_headset_state == false);
  JVal none;
  REQUIRE(JParse("{\"streamer\":\"x\"}", none));
  Engine::Config same;
  CHECK(!ReadEngineConfig(none, same));
  CHECK(same.learn_timing == Engine::Config().learn_timing);
}

TEST_CASE("record lines: commands") {
  M3 tilt = Ry(0.0123);
  tilt.m[1][2] = 1.0 / 3;
  std::string g = GravityCommandLine(true, tilt);
  REQUIRE(g.rfind("X gravity 1 ", 0) == 0);
  CommandLineData c;
  REQUIRE(ParseCommandLine(g.c_str() + 2, c));
  CHECK(c.kind == CommandLineData::Gravity);
  CHECK(c.on);
  for (int r = 0; r < 3; r++)
    for (int k = 0; k < 3; k++) CHECK(c.tilt.m[r][k] == tilt.m[r][k]);
  REQUIRE(ParseCommandLine(PauseCommandLine(true).c_str() + 2, c));
  CHECK(c.kind == CommandLineData::Pause);
  CHECK(c.on);
  REQUIRE(ParseCommandLine(PauseCommandLine(false).c_str() + 2, c));
  CHECK(!c.on);
  REQUIRE(ParseCommandLine(RealignCommandLine().c_str() + 2, c));
  CHECK(c.kind == CommandLineData::Realign);
  REQUIRE(ParseCommandLine(ResetRoomCommandLine().c_str() + 2, c));
  CHECK(c.kind == CommandLineData::ResetRoom);
  CHECK(!ParseCommandLine("gravity 1 2 3", c));
  CHECK(!ParseCommandLine("realign now", c));
  CHECK(!ParseCommandLine("jump", c));
}

TEST_CASE("recorder: the keep time and the byte limit") {
  Recorder r(600, 1 << 20);
  for (int i = 0; i <= 1200; i++) r.Write(i, "T " + std::to_string(i));
  std::string dir = Dir("limits");
  std::string path = JoinPath(dir, "a.lhrec"), text;
  REQUIRE(r.Dump(path, nullptr));
  REQUIRE(ReadFile(path, text));
  CHECK(text.find("600000000000 T 600\n") != std::string::npos);
  CHECK(text.find("599000000000 T 599\n") == std::string::npos);  // over 600 s before the newest line

  Recorder small(600, 4096);
  std::string pad(90, 'x');
  for (int i = 0; i < 1000; i++) small.Write(i * 0.001, "E pad " + pad);
  path = JoinPath(dir, "b.lhrec");
  REQUIRE(small.Dump(path, nullptr));
  REQUIRE(ReadFile(path, text));
  CHECK(text.size() <= 4096 + 64);
  CHECK(Count(text, "E pad") >= 30);
  CHECK(text.find(" E pad " + pad + "\n") != std::string::npos);
}

TEST_CASE("recorder: a dump and a file start in the states set before them") {
  Recorder r(600, 1 << 20);
  r.WriteState(0, "gravity", "X gravity 1 a");
  r.WriteState(10, "gravity", "X gravity 1 b");  // the state at the start of the kept lines
  r.WriteState(20, "pause", "X pause 1");
  for (int i = 100; i <= 1000; i++) {
    r.Write(i, "T " + std::to_string(i));
    if (i == 900) r.WriteState(900, "gravity", "X gravity 1 c");  // kept: replayed in its place
  }
  std::string dir = Dir("states");
  std::string path = JoinPath(dir, "a.lhrec"), text;
  REQUIRE(r.Dump(path, nullptr));
  REQUIRE(ReadFile(path, text));
  size_t first = text.find("400000000000 T 400\n");
  REQUIRE(first != std::string::npos);
  CHECK(text.find("400000000000 X gravity 1 b\n") < first);
  CHECK(text.find("400000000000 X pause 1\n") < first);
  CHECK(text.find("X gravity 1 a") == std::string::npos);
  CHECK(text.find("900000000000 X gravity 1 c\n") > first);
  CHECK(Count(text, "X gravity") == 2);
  // a file opened now starts with the newest state of each key
  std::string live = JoinPath(dir, "live.lhrec");
  REQUIRE(r.Open(live, nullptr));
  r.Write(1001, "T 1001");
  r.Close();
  REQUIRE(ReadFile(live, text));
  CHECK(text.find("1000000000000 X gravity 1 c\n") < text.find("T 1001"));
  CHECK(text.find("1000000000000 X pause 1\n") < text.find("T 1001"));
  CHECK(Count(text, "X gravity") == 1);
}

TEST_CASE("recorder: Dump while 4 threads write") {
  std::string dir = Dir("threads");
  Recorder r(600, 64u << 20);
  std::string live = JoinPath(dir, "live.lhrec");
  REQUIRE(r.Open(live, nullptr));
  std::vector<std::thread> th;
  for (int k = 0; k < 4; k++)
    th.emplace_back([&r, k] {
      for (int i = 0; i < 5000; i++) r.Write(i * 0.001, Fmt("B %d %d", k, i));
    });
  int dumps = 0;
  for (int d = 0; d < 5; d++) dumps += r.Dump(JoinPath(dir, Fmt("d%d.lhrec", d)), nullptr);
  for (auto &t : th) t.join();
  r.Close();
  CHECK(dumps == 5);
  std::string text;
  REQUIRE(ReadFile(live, text));
  CHECK(Count(text, "\n") == 20001);  // header and 20000 lines
  REQUIRE(ReadFile(JoinPath(dir, "d4.lhrec"), text));
  CHECK(text.rfind("LHSYNC-RECORDING 2\n", 0) == 0);
  for (size_t p = text.find('\n'); p + 1 < text.size(); p = text.find('\n', p + 1)) {
    size_t e = text.find('\n', p + 1);
    REQUIRE(e != std::string::npos);  // every kept line is whole
    std::string l = text.substr(p + 1, e - p - 1);
    CHECK(l.find(" B ") != std::string::npos);
  }
}

#ifdef __linux__
TEST_CASE("recorder: lines are taken while a dump waits for the disk") {
  // A pipe that nobody reads yet stands for the slow disk.
  std::string path = JoinPath(Dir("slow"), "pipe");
  REQUIRE(mkfifo(path.c_str(), 0600) == 0);
  int fd = open(path.c_str(), O_RDONLY | O_NONBLOCK);
  REQUIRE(fd >= 0);
  Recorder r(600, 64u << 20);
  const std::string pad(1000, 'x');
  for (int i = 0; i < 5000; i++) r.Write(i * 0.001, "B " + pad);
  bool dumped = false;
  std::thread dump([&] { dumped = r.Dump(path, nullptr); });
  std::this_thread::sleep_for(std::chrono::milliseconds(200));
  std::atomic<bool> taken{false};
  std::thread pose([&] {
    r.Write(6, "P late");
    taken = true;
  });
  std::this_thread::sleep_for(std::chrono::milliseconds(200));
  CHECK(taken);
  std::string text;
  char b[65536];
  for (ssize_t n; (n = read(fd, b, sizeof b)) != 0;) {
    if (n > 0) text.append(b, (size_t)n);
    else std::this_thread::sleep_for(std::chrono::milliseconds(1));
  }
  dump.join();
  pose.join();
  close(fd);
  CHECK(dumped);
  CHECK(Count(text, " B ") == 5000);
  CHECK(text.find("P late") == std::string::npos);  // the dump ends where it began
}
#endif
