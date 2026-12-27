#include <cmath>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <random>
#include <string>
#include <vector>

#include "core/math/quat.h"
#include "platform/clock.h"
#include "platform/process.h"
#include "service/stations/openhouse_room.h"
#include "service/stations/station_source.h"
#include "third_party/doctest/doctest.h"
#include "tools/fake_room/room_writer.h"

using namespace lhsync;
using fake_room::RoomWriter;
using fake_room::ScriptStation;
using fake_room::ScriptStep;

namespace {

constexpr double kPi = 3.14159265358979323846;
// A pid above every pid limit of Windows and Linux.
constexpr int64_t kDeadPid = 2147480000;

std::string UniqueName() {
  std::random_device rd;
  return "lhsync-test-room-" + std::to_string((long long)platform::CurrentPid()) + "-" + std::to_string(rd() % 1000000u);
}

ScriptStation Station(const char *serial, double x, double y, double z) {
  ScriptStation s;
  s.serial = serial;
  s.p[0] = x;
  s.p[1] = y;
  s.p[2] = z;
  return s;
}

// Rotation of deg about +y as w x y z.
void TurnY(ScriptStation &s, double deg) {
  double h = deg * kPi / 360;
  s.q[0] = std::cos(h);
  s.q[1] = 0;
  s.q[2] = std::sin(h);
  s.q[3] = 0;
}

struct Room {
  RoomWriter writer;
  std::string name = UniqueName();
  std::unique_ptr<StationSource> source;
  ScriptStep step;
  int64_t pid = (int64_t)platform::CurrentPid();
  double t0 = std::floor(platform::MonotonicSeconds());  // whole seconds: t0 + t is exact for whole t

  Room() {
    std::string error;
    REQUIRE_MESSAGE(writer.Create(name, &error), error);
    source = MakeOpenHouseRoomSource(name);
    step.room = "room-a";
    step.settled = 1;
    step.stations = {Station("LHB-00000001", 1, 2, 3), Station("LHB-00000002", -1, 2, 3)};
  }
  // Writes step with beat at time t (s after t0) and reads at the same time.
  bool ReadAt(double t, StationSnapshot &out, double beat_age = 0) {
    writer.Write(fake_room::RoomOf(step, t0 + t - beat_age, pid));
    return source->Read(t0 + t, out);
  }
};

}  // namespace

TEST_CASE("openhouse_room: a consistent read") {
  Room r;
  TurnY(r.step.stations[1], 90);
  StationSnapshot s;
  REQUIRE(r.ReadAt(0, s));
  CHECK(s.origin == StationOrigin::OpenHouse);
  CHECK(s.held);
  CHECK(s.room == "room-a");
  CHECK_FALSE(s.settled);
  REQUIRE(s.stations.size() == 2);
  CHECK(s.stations[0].serial == "LHB-00000001");
  CHECK(s.stations[0].p.x == 1);
  CHECK(s.stations[0].p.y == 2);
  CHECK(s.stations[0].p.z == 3);
  CHECK(s.stations[0].channel == 0);
  CHECK(s.stations[0].generation == Generation::Unknown);
  CHECK(s.stations[0].R.m[0][0] == doctest::Approx(1));
  // 90 deg about +y: x axis to -z.
  CHECK(s.stations[1].R.m[2][0] == doctest::Approx(-1));
  CHECK(s.stations[1].R.m[0][2] == doctest::Approx(1));
}

TEST_CASE("openhouse_room: a torn write (odd seq) is read again") {
  openhouse_room mem;
  std::memset(&mem, 0, sizeof mem);
  mem.magic = OPENHOUSE_ROOM_MAGIC;
  mem.seq = 7;
  mem.epoch = 1;
  openhouse_room out;
  int calls = 0;
  bool ok = ReadRoomSeqlock(&mem, sizeof mem, &out, kRoomReadTries, [&](int k) {
    calls = k;
    mem.epoch = 2;
    mem.seq = 8;
  });
  CHECK(ok);
  CHECK(calls == 1);
  CHECK(out.epoch == 2);
  CHECK(out.seq == 8);

  mem.seq = 9;
  int tries = 0;
  CHECK_FALSE(ReadRoomSeqlock(&mem, sizeof mem, &out, 5, [&](int k) { tries = k; }));
  CHECK(tries == 5);
  CHECK_FALSE(ReadRoomSeqlock(&mem, sizeof mem - 1, &out));
}

TEST_CASE("openhouse_room: magic, version, beat and pid") {
  StationSnapshot s;
  SUBCASE("wrong magic") {
    Room r;
    r.step.magic = OPENHOUSE_ROOM_MAGIC + 1;
    CHECK_FALSE(r.ReadAt(0, s));
  }
  SUBCASE("wrong version") {
    Room r;
    r.step.version = OPENHOUSE_ROOM_VERSION + 1;
    CHECK_FALSE(r.ReadAt(0, s));
  }
  SUBCASE("stale beat") {
    Room r;
    CHECK(r.ReadAt(0, s, 1.9));
    CHECK_FALSE(r.ReadAt(1, s, 2.0));
    CHECK_FALSE(r.ReadAt(2, s, 5.0));
    CHECK(r.ReadAt(3, s, 0));
  }
  SUBCASE("beat 0: the driver closed the room") {
    Room r;
    r.writer.Write(fake_room::RoomOf(r.step, 0, r.pid));
    CHECK_FALSE(r.source->Read(1.0, s));
  }
  SUBCASE("dead pid") {
    Room r;
    r.pid = kDeadPid;
    CHECK_FALSE(r.ReadAt(0, s));
    r.pid = (int64_t)platform::CurrentPid();
    CHECK(r.ReadAt(0, s));
  }
  SUBCASE("no mapping") {
    auto src = MakeOpenHouseRoomSource(UniqueName());
    CHECK_FALSE(src->Read(platform::MonotonicSeconds(), s));
  }
}

TEST_CASE("openhouse_room: visible, placed and the sigma limit") {
  Room r;
  r.step.stations = {Station("LHB-00000001", 0, 0, 0), Station("LHB-00000002", 1, 0, 0),
                     Station("LHB-00000003", 2, 0, 0), Station("LHB-00000004", 3, 0, 0),
                     Station("LHB-00000005", 4, 0, 0)};
  r.step.stations[0].sigma = 0.025;
  r.step.stations[1].sigma = 0.0251;
  r.step.stations[2].visible = false;
  r.step.stations[3].placed = false;
  r.step.stations[4].sigma = 0;
  StationSnapshot s;
  REQUIRE(r.ReadAt(0, s));
  REQUIRE(s.stations.size() == 2);
  CHECK(s.stations[0].serial == "LHB-00000001");
  CHECK(s.stations[1].serial == "LHB-00000005");
  CHECK(s.placing == 2);  // 2: sigma over the limit, 4: not placed; 3 is not seen
}

TEST_CASE("openhouse_room: epoch rises over 1 cm or 0.3 deg") {
  struct Case {
    double dx, deg;
    bool rises;
  };
  const Case cases[] = {{0.011, 0, true}, {0.009, 0, false}, {0, 0.31, true}, {0, 0.29, false}};
  for (const Case &c : cases) {
    CAPTURE(c.dx);
    CAPTURE(c.deg);
    Room r;
    StationSnapshot s;
    REQUIRE(r.ReadAt(0, s));
    uint64_t e0 = s.epoch;
    r.step.stations[0].p[0] += c.dx;
    if (c.deg) TurnY(r.step.stations[0], c.deg);
    REQUIRE(r.ReadAt(0.1, s));
    CHECK((s.epoch > e0) == c.rises);
  }
}

TEST_CASE("openhouse_room: settled after 3 s without a move and with 2 stations") {
  Room r;
  StationSnapshot s;
  REQUIRE(r.ReadAt(0, s));
  CHECK_FALSE(s.settled);
  REQUIRE(r.ReadAt(2.9, s));
  CHECK_FALSE(s.settled);
  REQUIRE(r.ReadAt(3.0, s));
  CHECK(s.settled);
  uint64_t e = s.epoch;
  r.step.stations[1].p[1] += 0.05;
  REQUIRE(r.ReadAt(4.0, s));
  CHECK_FALSE(s.settled);
  CHECK(s.epoch == e + 1);
  REQUIRE(r.ReadAt(6.9, s));
  CHECK_FALSE(s.settled);
  REQUIRE(r.ReadAt(7.0, s));
  CHECK(s.settled);
  CHECK(s.epoch == e + 1);

  SUBCASE("one station: not settled") {
    r.step.stations.pop_back();
    REQUIRE(r.ReadAt(20, s));
    CHECK(s.stations.size() == 1);
    CHECK_FALSE(s.settled);
  }
}

TEST_CASE("openhouse_room: the room's settled flag and epoch") {
  Room r;
  StationSnapshot s;
  r.step.settled = 0;
  REQUIRE(r.ReadAt(0, s));
  REQUIRE(r.ReadAt(10, s));
  CHECK_FALSE(s.settled);  // still for 10 s, but OpenHouse is not settled
  uint64_t e = s.epoch;
  r.step.settled = 1;
  REQUIRE(r.ReadAt(11, s));
  CHECK(s.settled);
  CHECK(s.epoch == e);
  r.step.epoch = 1;  // a new settled room without a move above our thresholds
  REQUIRE(r.ReadAt(12, s));
  CHECK(s.epoch == e + 1);
  CHECK(s.settled);
  REQUIRE(r.ReadAt(13, s));
  CHECK(s.epoch == e + 1);
}

TEST_CASE("openhouse_room: the room id changes") {
  Room r;
  StationSnapshot s;
  REQUIRE(r.ReadAt(0, s));
  REQUIRE(r.ReadAt(5, s));
  CHECK(s.room == "room-a");
  CHECK(s.settled);
  r.step.room = "room-b";
  REQUIRE(r.ReadAt(6, s));
  CHECK(s.room == "room-b");
  CHECK_FALSE(s.settled);
  REQUIRE(r.ReadAt(9, s));
  CHECK(s.settled);
}

TEST_CASE("fake_room: script parsing") {
  fake_room::Script sc;
  std::string error;
  REQUIRE(fake_room::ParseScript(
      R"({"steps":[{"t":0,"room":"r1","stations":[{"serial":"LHB-00000001","p":[1,2,3],"sigma":0.01}]},)"
      R"({"t":1,"beat":false},{"t":2,"room":"r2","stations":[]}]})",
      &sc, &error));
  REQUIRE(sc.steps.size() == 3);
  CHECK(sc.end == 3);
  CHECK(sc.steps[1].room == "r1");
  CHECK(sc.steps[1].stations.size() == 1);
  CHECK_FALSE(sc.steps[1].beat);
  CHECK_FALSE(sc.steps[2].beat);
  CHECK(sc.steps[2].stations.empty());
  CHECK(sc.steps[0].stations[0].p[2] == 3);
  CHECK_FALSE(fake_room::ParseScript(R"({"steps":[{"t":2},{"t":1}]})", &sc, &error));
  CHECK_FALSE(fake_room::ParseScript(R"({"steps":[]})", &sc, &error));
  CHECK_FALSE(fake_room::ParseScript("{", &sc, &error));
}

#ifdef LHSYNC_FAKE_ROOM_EXE
TEST_CASE("fake_room: a script's steps arrive in order in another process") {
  std::random_device rd;
  std::filesystem::path script =
      std::filesystem::temp_directory_path() / ("lhsync-test-room-" + std::to_string(rd()) + ".json");
  {
    std::ofstream f(script, std::ios::binary);
    f << R"({"end":2.5,"steps":[)"
         R"({"t":0,"room":"step-1","stations":[{"serial":"LHB-00000001","p":[0,2,0]},)"
         R"({"serial":"LHB-00000002","p":[3,2,0]}]},)"
         R"({"t":0.6,"room":"step-2"},)"
         R"({"t":1.2,"room":"step-3","stations":[{"serial":"LHB-00000001","p":[0,2,0]}]}]})";
  }
  std::string name = UniqueName();
  platform::Pid pid = 0;
  std::string error;
  REQUIRE_MESSAGE(platform::StartDetached(LHSYNC_FAKE_ROOM_EXE, {script.string(), name}, "", &pid, &error), error);
  auto src = MakeOpenHouseRoomSource(name);
  std::vector<std::string> rooms;
  std::vector<size_t> counts;
  double end = platform::MonotonicSeconds() + 10;
  while (platform::MonotonicSeconds() < end) {
    StationSnapshot s;
    if (src->Read(platform::MonotonicSeconds(), s) && (rooms.empty() || rooms.back() != s.room)) {
      rooms.push_back(s.room);
      counts.push_back(s.stations.size());
      if (s.room == "step-3") break;
    }
    platform::SleepMs(5);
  }
  CHECK(rooms == std::vector<std::string>{"step-1", "step-2", "step-3"});
  CHECK(counts == std::vector<size_t>{2, 2, 1});
  CHECK(platform::WaitProcessExit(pid, 10));
  StationSnapshot s;
  CHECK_FALSE(src->Read(platform::MonotonicSeconds(), s));
  std::error_code ec;
  std::filesystem::remove(script, ec);
}
#endif
