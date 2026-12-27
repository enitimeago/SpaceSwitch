#include <cmath>

#include "core/track/pose_history.h"
#include "third_party/doctest/doctest.h"

using namespace lhsync;

namespace {

Quat Yaw(double deg) {
  double h = deg / 57.29577951308232 / 2;
  return {std::cos(h), 0, std::sin(h), 0};
}

// 100 Hz poses from t0 to t1: yaw at w deg/s, position moving along x at v m/s from x0.
void Walk(PoseHistory &h, double t0, double t1, double w, double v, double x0, double y = 1.6) {
  for (double t = t0; t < t1 - 1e-9; t += 0.01) h.Add(t, Yaw(w * (t - t0)), V3{x0 + v * (t - t0), y, 0});
}

}  // namespace

TEST_CASE("interpolation, speed, stillness") {
  PoseHistory h;
  Walk(h, 10, 13, 0, 0, 0);
  Walk(h, 13, 15, 40, 0.5, 0);
  M3 R;
  V3 p;
  REQUIRE(h.At(14.005, R, p));
  CHECK(p.x == doctest::Approx(0.5025));
  double w;
  REQUIRE(h.Speed(14.0, w));
  CHECK(w == doctest::Approx(40).epsilon(1e-3));
  CHECK(h.Still(12.9));
  CHECK(!h.Still(14.5));
  CHECK(!h.At(9.0, R, p));    // before the oldest pose
  CHECK(!h.At(20.0, R, p));   // after the newest pose
  V3 last;
  double tl;
  REQUIRE(h.Latest(last, &tl));
  CHECK(tl == doctest::Approx(14.99));
  CHECK(h.brk_id() == 0);
}

TEST_CASE("jump: a lasting move of the headset space is a break") {
  PoseHistory h;
  Walk(h, 10, 12, 0, 0, 0);
  Walk(h, 12, 13, 0, 0, 1.0, 1.8);  // 1 m sideways and 0.2 m up from one pose to the next, then still
  CHECK(h.brk_id() == 1);
  PoseBreak b = h.last_break();
  CHECK(b.t == doctest::Approx(12.0));
  CHECK(b.gap_s == doctest::Approx(0.01));
  CHECK(b.dist_m == doctest::Approx(std::hypot(1.0, 0.2)));
  CHECK(b.dy_m == doctest::Approx(0.2));
}

TEST_CASE("glitch: poses that come back are dropped") {
  PoseHistory h;
  Walk(h, 10, 12, 0, 0, 0);
  h.Add(12.0, Yaw(0), V3{3, 1.6, 0});  // one pose 3 m off
  Walk(h, 12.01, 13, 0, 0, 0);
  CHECK(h.brk_id() == 0);
  M3 R;
  V3 p;
  REQUIRE(h.At(12.0, R, p));
  CHECK(p.x == doctest::Approx(0.0));
}

TEST_CASE("fast head motion is no break") {
  PoseHistory h;
  // Turning at 300 deg/s; at 11 s the yaw steps 15 deg further and the turn goes on from there.
  for (double t = 10; t < 12 - 1e-9; t += 0.01) h.Add(t, Yaw(300 * (t - 10) + (t > 11 - 1e-9 ? 15 : 0)), V3{0, 1.6, 0});
  CHECK(h.brk_id() == 0);
}

TEST_CASE("stall: a gap over 1 s is a break") {
  PoseHistory h;
  Walk(h, 10, 11, 0, 0, 0);
  Walk(h, 12.5, 13, 0, 0, 0);
  CHECK(h.brk_id() == 1);
  CHECK(h.last_break().gap_s == doctest::Approx(1.51));
  M3 R;
  V3 p;
  CHECK(!h.At(12.0, R, p));  // no interpolation across more than 0.05 s
}

TEST_CASE("poses out of order are ignored") {
  PoseHistory h;
  h.Add(10.0, Yaw(0), V3{0, 0, 0});
  h.Add(10.01, Yaw(0), V3{1, 0, 0});
  h.Add(10.005, Yaw(0), V3{5, 0, 0});
  V3 p;
  double t;
  REQUIRE(h.Latest(p, &t));
  CHECK(t == 10.01);
  h.Clear();
  CHECK(!h.Latest(p));
}
