// Checks of a parsed rig shared by tests/unit/core_rig and the headset modules' tests
// (headsets/<id>/tests/rig_test.cpp).
#pragma once
#include <cmath>
#include <cstring>
#include <string>

#include "core/rig/registry.h"
#include "core/rig/rig.h"
#include "core/util/files.h"
#include "third_party/doctest/doctest.h"

namespace lhsync {
namespace rig_checks {

// The text of headsets/<id>/tests/<name>.
inline std::string Fixture(const char *id, const char *name = "payload.json") {
  std::string text;
  REQUIRE(ReadFile(std::string(LHSYNC_SOURCE_DIR) + "/headsets/" + id + "/tests/" + name, text));
  return text;
}

inline bool Same(double a, double b) { return std::memcmp(&a, &b, sizeof a) == 0; }

inline void CheckSameRig(const CameraRig &a, const CameraRig &b) {
  CHECK(a.model == b.model);
  CHECK(a.codename == b.codename);
  for (int i = 0; i < kMaxCam; i++) {
    const RigCamera &x = a.cams[i], &y = b.cams[i];
    CHECK(x.valid == y.valid);
    if (!x.valid) continue;
    CHECK(x.use == y.use);
    CHECK(x.w == y.w);
    CHECK(x.h == y.h);
    CHECK(Same(x.ir_scale, y.ir_scale));
    CHECK(x.lens.model == y.lens.model);
    CHECK(Same(x.lens.fx, y.lens.fx));
    CHECK(Same(x.lens.fy, y.lens.fy));
    CHECK(Same(x.lens.cx, y.lens.cx));
    CHECK(Same(x.lens.cy, y.lens.cy));
    for (int j = 0; j < 6; j++) CHECK(Same(x.lens.k[j], y.lens.k[j]));
    for (int j = 0; j < 2; j++) CHECK(Same(x.lens.p[j], y.lens.p[j]));
    for (int r = 0; r < 3; r++) {
      CHECK(Same(x.t[r], y.t[r]));
      for (int c = 0; c < 3; c++) CHECK(Same(x.R.m[r][c], y.R.m[r][c]));
    }
  }
}

inline void CheckSameTraits(const RigTraits &a, const RigTraits &b) {
  CHECK(a.exact_time == b.exact_time);
  CHECK(a.dim_dots == b.dim_dots);
  CHECK(a.blob_px_max == b.blob_px_max);
  REQUIRE(a.grid_periods_s.size() == b.grid_periods_s.size());
  for (size_t i = 0; i < a.grid_periods_s.size(); i++) CHECK(Same(a.grid_periods_s[i], b.grid_periods_s[i]));
}

inline void CheckLhsyncRoundTrip(const CameraRig &rig, const RigTraits &traits) {
  std::string text = WriteLhsyncRig(rig, traits);
  CameraRig back;
  RigTraits tb;
  std::string err, id;
  REQUIRE_MESSAGE(ParseRig(text, back, tb, &err, &id), err);
  CHECK(id == "lhsync_rig");
  CheckSameRig(rig, back);
  CheckSameTraits(traits, tb);
  CHECK(WriteLhsyncRig(back, tb) == text);
}

// Project then Unproject over the image area; the unit ray comes back within 1e-9.
inline void CheckRoundTrip(const Lens &l) {
  for (double ax = -0.9; ax <= 0.9; ax += 0.15)
    for (double ay = -0.7; ay <= 0.7; ay += 0.14) {
      V3 d{std::tan(ax), std::tan(ay), 1};
      d = d * (1 / norm(d));
      double px = 0, py = 0;
      REQUIRE(l.Project(d, px, py));
      V3 back;
      REQUIRE(l.Unproject(px, py, back));
      CHECK(norm(back - d) < 1e-9);
    }
}

}  // namespace rig_checks
}  // namespace lhsync
