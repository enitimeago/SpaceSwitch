#ifdef __linux__
#include <sys/stat.h>
#include <unistd.h>
#endif

#include <cmath>
#include <filesystem>
#include <string>
#include <vector>

#include "core/math/quat.h"
#include "core/room/reference_frame.h"
#include "core/room/room_file.h"
#include "core/room/station.h"
#include "core/util/files.h"
#include "third_party/doctest/doctest.h"

using namespace lhsync;
namespace fs = std::filesystem;

namespace {

std::string TempPath(const char *name) {
  fs::path dir = fs::temp_directory_path() / "lhsync_core_room_test";
  fs::create_directories(dir);
  fs::path p = dir / name;
  fs::remove(p);
  fs::remove(fs::path(p.string() + ".invalid"));
  return p.string();
}

RoomFile Sample() {
  RoomFile f;
  f.loaded = true;
  f.origin = "steamvr";
  f.room = "";
  f.anchor = "LHB-00000001";
  f.anchor_p = {1.25, 2.4, -0.75};
  f.anchor_R = Ry(0.3);
  f.level = Tilt(0.01, -0.02);
  f.level_n = 7;
  f.ref["LHB-00000002"] = {V3{-2.0, 2.3, 1.5}, Ry(2.0)};
  f.ref["LHB-00000003"] = {V3{0.5, 2.1, 3.0}, Ry(-1.0) * Tilt(0.1, 0)};
  f.place["LHB-00000002"] = {3.912, -0.105, 0.012, 0.008};
  return f;
}

double MaxDiff(const M3 &a, const M3 &b) {
  double m = 0;
  for (int i = 0; i < 3; i++)
    for (int j = 0; j < 3; j++) m = std::max(m, std::fabs(a.m[i][j] - b.m[i][j]));
  return m;
}

}  // namespace

TEST_CASE("room file: round trip") {
  std::string path = TempPath("room.json");
  RoomFile a = Sample();
  REQUIRE(a.Save(path));
  RoomFile b;
  REQUIRE(b.Load(path) == RoomFile::LoadResult::Ok);
  CHECK(b.loaded);
  CHECK(b.origin == "steamvr");
  CHECK(b.anchor == a.anchor);
  CHECK(b.anchor_p.x == a.anchor_p.x);
  CHECK(MaxDiff(b.anchor_R, a.anchor_R) < 1e-15);
  CHECK(MaxDiff(b.level, a.level) < 1e-15);
  CHECK(b.level_n == 7);
  REQUIRE(b.ref.size() == 2);
  CHECK(b.ref["LHB-00000003"].first.z == 3.0);
  REQUIRE(b.place.count("LHB-00000002"));
  CHECK(b.place["LHB-00000002"].d == 3.912);
  CHECK(b.place["LHB-00000002"].sd_h == 0.008);
  CHECK(MaxDiff(b.ref["LHB-00000003"].second, a.ref["LHB-00000003"].second) < 1e-15);
}

TEST_CASE("room file: missing and invalid files") {
  std::string path = TempPath("room_invalid.json");
  RoomFile f;
  CHECK(f.Load(path) == RoomFile::LoadResult::Missing);
  CHECK(!f.loaded);
  REQUIRE(WriteFileAtomic(path, "{\n  \"anchor\": \"LHB-00000001\",\n  \"anchor_p\": [1, 2\n}\n"));
  int line = 0;
  CHECK(f.Load(path, &line) == RoomFile::LoadResult::Invalid);
  CHECK(line == 4);
  CHECK(!f.loaded);
  CHECK(FileExists(path));  // left in place
  REQUIRE(f.Save(path));  // the save after an invalid load renames the invalid file first
  CHECK(FileExists(InvalidPath(path)));
  RoomFile g;
  CHECK(g.Load(path) == RoomFile::LoadResult::Ok);

  std::string path2 = TempPath("room_noanchor.json");
  REQUIRE(WriteFileAtomic(path2, "{\"anchor_p\": [1, 2, 3], \"anchor_q\": [1, 0, 0, 0]}"));
  CHECK(g.Load(path2) == RoomFile::LoadResult::Invalid);
}

#ifdef __linux__
TEST_CASE("room file: one that cannot be read is kept") {
  if (geteuid() == 0) return;  // (root reads it)
  std::string path = TempPath("room_unreadable.json");
  RoomFile a;
  a.loaded = true;
  a.anchor = "LHB-00000001";
  REQUIRE(a.Save(path));
  std::string before, kept;
  REQUIRE(ReadFile(path, before));
  chmod(path.c_str(), 0);
  RoomFile f;
  CHECK(f.Load(path) == RoomFile::LoadResult::Invalid);
  f.loaded = true;
  f.anchor = "LHB-00000002";
  REQUIRE(f.Save(path));
  chmod(InvalidPath(path).c_str(), 0600);
  REQUIRE(ReadFile(InvalidPath(path), kept));
  CHECK(kept == before);
}
#endif

TEST_CASE("fit turn") {
  std::vector<V3> a = {{0, 2, 0}, {4, 2.3, 0}, {0, 2.1, 4}, {4, 1.9, 4}};
  M3 truth = Ry(0.7) * Tilt(0.02, 0.01);
  V3 shift{1, 0.5, -2};
  std::vector<V3> b;
  for (V3 p : a) b.push_back(truth * p + shift);
  std::vector<char> use(a.size(), 1);
  M3 R;
  V3 ca, cb;
  double miss = FitTurn(a, b, use, M3(), R, ca, cb);
  CHECK(miss < 1e-12);
  CHECK(MaxDiff(R, truth) < 1e-12);

  // Two stations: a turn about +y on top of prev's tilt.
  std::vector<V3> a2 = {a[0], a[1]}, b2 = {b[0], b[1]};
  std::vector<char> use2(2, 1);
  FitTurn(a2, b2, use2, Tilt(0.02, 0.01), R, ca, cb);
  CHECK(std::fabs(TiltDeg(R) - TiltDeg(truth)) < 1e-9);
}

TEST_CASE("reference frame: anchor pins the frame") {
  RoomFile f;
  f.loaded = true;
  f.anchor = "LHB-00000001";
  f.anchor_p = {1, 2.5, -1};
  f.anchor_R = Ry(0.4);
  std::vector<ReferenceFrame::Change> seen;
  ReferenceFrame fr(f, [&](const ReferenceFrame::Change &c) { seen.push_back(c); });
  StationMap raw;
  M3 turn = Ry(0.02);  // lighthouse space turned by 1.15 deg since the anchor was pinned
  raw["LHB-00000001"] = {V3{3, 2.5, 1}, turn * f.anchor_R};
  fr.Update(raw);
  CHECK(fr.ok() == 1);
  REQUIRE(seen.size() == 1);
  CHECK(seen[0].kind == ReferenceFrame::Change::kTurned);
  CHECK(seen[0].ok);
  CHECK(seen[0].deg == doctest::Approx(0.02 * 57.29577951308232));
  V3 p;
  M3 R;
  fr.Apply(raw["LHB-00000001"].first, raw["LHB-00000001"].second, p, R);
  CHECK(norm(p - f.anchor_p) < 1e-12);
  CHECK(MaxDiff(R, f.anchor_R) < 1e-12);
  fr.Update(raw);
  CHECK(seen.size() == 1);  // unchanged: no notice

  raw["LHB-00000001"].second = Ry(0.2) * f.anchor_R;  // 11 deg: rejected
  fr.Update(raw);
  CHECK(fr.ok() == 0);
  REQUIRE(seen.size() == 2);
  CHECK(!seen[1].ok);
}

TEST_CASE("reference frame: layout leaves out a moved station") {
  RoomFile f;
  f.loaded = true;
  f.anchor = "LHB-00000001";
  f.anchor_p = {0, 2, 0};
  std::vector<std::pair<std::string, V3>> st = {
      {"LHB-00000001", {0, 2, 0}}, {"LHB-00000002", {4, 2.3, 0}}, {"LHB-00000003", {0, 2.1, 4}}, {"LHB-00000004", {4, 1.9, 4}}};
  for (auto &s : st) f.ref[s.first] = {s.second, M3()};
  std::vector<ReferenceFrame::Change> seen;
  ReferenceFrame fr(f, [&](const ReferenceFrame::Change &c) { seen.push_back(c); });
  CHECK(fr.layout());
  StationMap raw;
  M3 turn = Ry(0.5);
  for (auto &s : st) raw[s.first] = {turn * s.second + V3{1, 0, 1}, turn};
  raw["LHB-00000004"].first = raw["LHB-00000004"].first + V3{0.6, 0, 0};  // moved 0.6 m
  fr.Update(raw);
  CHECK(fr.ok() == 1);
  CHECK(fr.left() == "LHB-00000004");
  CHECK(fr.miss() < 1e-9);
  bool left_notice = false;
  for (auto &c : seen) left_notice |= c.kind == ReferenceFrame::Change::kLeftOut && c.station == "LHB-00000004";
  CHECK(left_notice);
  V3 p;
  M3 R;
  fr.Unlevelled(raw["LHB-00000002"].first, raw["LHB-00000002"].second, p, R);
  CHECK(norm(p - V3{4, 2.3, 0}) < 1e-9);
}

TEST_CASE("rotor periods") {
  CHECK(RotorPeriod(1) == 959000 / 48e6);
  CHECK(RotorPeriod(16) == 887000 / 48e6);
  CHECK(RotorPeriod(0) == 0);
  CHECK(RotorPeriod(17) == 0);
}
