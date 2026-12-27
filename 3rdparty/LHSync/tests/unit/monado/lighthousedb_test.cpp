#include "hosts/monado/lighthousedb.h"

#include <cmath>
#include <string>
#include <vector>

#include "core/util/files.h"
#include "tests/unit/monado/test_files.h"
#include "third_party/doctest/doctest.h"

using namespace lhsync;
using namespace lhsync::monado;
using namespace lhsync::monado_test;

namespace {

M3 Mat(double a00, double a01, double a02, double a10, double a11, double a12, double a20, double a21, double a22) {
  M3 r;
  r.m[0][0] = a00; r.m[0][1] = a01; r.m[0][2] = a02;
  r.m[1][0] = a10; r.m[1][1] = a11; r.m[1][2] = a12;
  r.m[2][0] = a20; r.m[2][1] = a21; r.m[2][2] = a22;
  return r;
}

// Rx(-pitch) * Rz(-roll) for pitch 0.1 rad, roll -0.05 rad.
M3 FixtureTilt() {
  double a = -0.1, b = 0.05;
  M3 rx = Mat(1, 0, 0, 0, std::cos(a), -std::sin(a), 0, std::sin(a), std::cos(a));
  M3 rz = Mat(std::cos(b), -std::sin(b), 0, std::sin(b), std::cos(b), 0, 0, 0, 1);
  return rx * rz;
}

void CheckV(V3 a, V3 b) {
  CHECK(a.x == doctest::Approx(b.x).epsilon(1e-9));
  CHECK(a.y == doctest::Approx(b.y).epsilon(1e-9));
  CHECK(a.z == doctest::Approx(b.z).epsilon(1e-9));
}

void CheckM(const M3 &a, const M3 &b) {
  for (int i = 0; i < 3; i++)
    for (int j = 0; j < 3; j++) CHECK(std::fabs(a.m[i][j] - b.m[i][j]) < 1e-9);
}

std::string Text(const std::string &fixture) {
  std::string t;
  REQUIRE(ReadFile(Fixture(fixture), t));
  return t;
}

const StationPose *Find(const std::vector<StationPose> &v, const std::string &serial) {
  for (const StationPose &s : v)
    if (s.serial == serial) return &s;
  return nullptr;
}

}  // namespace

TEST_CASE("lighthousedb: a tie of station counts goes to the highest id") {
  std::vector<StationPose> st;
  REQUIRE(ParseLighthouseDb(Text("lighthousedb_tie.json"), &st));
  // Universe 200 (number id) over "100" (string id); station 6 has target_serial_number 5 and is skipped.
  REQUIRE(st.size() == 2);
  CHECK(Find(st, "LHB-00000001") != nullptr);
  CHECK(Find(st, "LHB-00000002") != nullptr);
  CHECK(Find(st, "LHB-00000006") == nullptr);
}

TEST_CASE("lighthousedb: the universe with the most stations wins over a higher id") {
  std::vector<StationPose> st;
  REQUIRE(ParseLighthouseDb(Text("lighthousedb_most.json"), &st));
  REQUIRE(st.size() == 2);
  CHECK(Find(st, "LHB-00000009") == nullptr);
}

TEST_CASE("lighthousedb: pose from target_pose, turned by the tilt") {
  std::vector<StationPose> st;
  REQUIRE(ParseLighthouseDb(Text("lighthousedb_tie.json"), &st));
  M3 tilt = FixtureTilt();
  const StationPose *a = Find(st, "LHB-00000001");
  REQUIRE(a);
  // Identity rotation, t = (1, 2, 3): station at (-1, -2, -3), axes identity.
  CheckV(a->p, tilt * V3{-1, -2, -3});
  CheckM(a->R, tilt);
  const StationPose *b = Find(st, "LHB-00000002");
  REQUIRE(b);
  // 90 deg about +y, t = (1, 0, 0): Ru^T = [[0,0,-1],[0,1,0],[1,0,0]], station at -Ru^T t = (0, 0, -1).
  M3 rs = Mat(0, 0, -1, 0, 1, 0, 1, 0, 0);
  CheckV(b->p, tilt * V3{0, 0, -1});
  CheckM(b->R, tilt * rs);
}

TEST_CASE("lighthousedb: channels from dynamic_states") {
  std::vector<StationPose> st;
  REQUIRE(ParseLighthouseDb(Text("lighthousedb_tie.json"), &st));
  const StationPose *a = Find(st, "LHB-00000001");
  const StationPose *b = Find(st, "LHB-00000002");
  REQUIRE(a);
  REQUIRE(b);
  CHECK(a->channel == 3);
  CHECK(a->generation == Generation::V2);
  CHECK(b->channel == 7);  // sobChannel 0 is skipped
  CHECK(b->generation == Generation::V2);
  std::vector<StationPose> most;
  REQUIRE(ParseLighthouseDb(Text("lighthousedb_most.json"), &most));
  for (const StationPose &s : most) {
    CHECK(s.channel == 0);
    CHECK(s.generation == Generation::Unknown);
  }
}

TEST_CASE("lighthousedb: a file with no universe and a malformed file") {
  std::vector<StationPose> st(1);
  REQUIRE(ParseLighthouseDb(Text("lighthousedb_no_universe.json"), &st));
  CHECK(st.empty());
  std::string err;
  std::vector<StationPose> keep(1);
  CHECK(!ParseLighthouseDb(Text("lighthousedb_malformed.json"), &keep, &err));
  CHECK(!err.empty());
  CHECK(keep.size() == 1);
}

TEST_CASE("lighthousedb: the file is read again when it changes") {
  TempDir dir;
  REQUIRE(!dir.path().empty());
  std::string path = dir.path() + "/lighthousedb.json";
  LighthouseDbFile f(path);
  std::vector<StationPose> st;
  CHECK(!f.Read(0, &st));  // no file

  REQUIRE(WriteFileAtomic(path, Text("lighthousedb_most.json")));
  CHECK(!f.Read(1, &st));  // within kCheckEveryS of the last check
  REQUIRE(f.Read(2, &st));
  CHECK(st.size() == 2);
  CHECK(f.parses() == 1);
  REQUIRE(f.Read(4, &st));  // unchanged: not parsed again
  CHECK(f.parses() == 1);

  REQUIRE(WriteFileAtomic(path, Text("lighthousedb_tie.json")));
  REQUIRE(f.Read(6, &st));
  CHECK(f.parses() == 2);
  CHECK(Find(st, "LHB-00000001")->channel == 3);

  REQUIRE(WriteFileAtomic(path, Text("lighthousedb_malformed.json")));
  REQUIRE(f.Read(8, &st));  // not JSON: the last stations stay
  CHECK(f.failures() == 1);
  CHECK(st.size() == 2);

  REQUIRE(WriteFileAtomic(path, Text("lighthousedb_no_universe.json")));
  CHECK(!f.Read(10, &st));  // no universe: no stations

  REQUIRE(WriteFileAtomic(path, Text("lighthousedb_most.json")));
  REQUIRE(f.Read(12, &st));
  REQUIRE(std::remove(path.c_str()) == 0);
  CHECK(!f.Read(14, &st));  // removed
}

TEST_CASE("lighthousedb: level once the room's tilt is measured") {
  std::vector<StationPose> st;
  bool level = false;
  std::string text = Text("lighthousedb_tie.json");
  REQUIRE(ParseLighthouseDb(text, &st, nullptr, &level));
  CHECK(level);
  for (size_t at = 0; (at = text.find("\"tilt\"", at)) != std::string::npos;) text.replace(at, 6, "\"tlit\"");
  REQUIRE(ParseLighthouseDb(text, &st, nullptr, &level));
  CHECK_FALSE(level);
}
