#include <cmath>
#include <cstring>
#include <deque>
#include <random>

#include "core/time/clock_sync.h"
#include "core/time/frame_grid.h"
#include "third_party/doctest/doctest.h"

using namespace lhsync;

namespace {

const double kP50 = 3 / 37.5, kP60 = 3 / 45.0;

// Feeds detection times of short frames with period P from t0 for dur s: grid point plus a poll lag of 1..5 ms.
struct Feed {
  std::mt19937 rng{7};
  int reported = 0;
  double Run(FrameGrid &g, int cam, double t0, double dur, double P, bool check = true) {
    std::uniform_real_distribution<double> lag(0.001, 0.005);
    for (double t = t0; t < t0 + dur; t += P) {
      double l = lag(rng), out;
      if (g.Lag(cam, t + l, out) && check) {
        reported++;
        CHECK(out >= -0.001);
        CHECK(out <= 0.006);
      }
    }
    return g.period(cam);
  }
};

}  // namespace

TEST_CASE("clock: round trips") {
  ClockSync c;
  double pc = 0;
  CHECK(!c.Map(10, pc));
  // PC = headset + 100 s + 20 ppm drift; round trips of 2 ms, every 10th one 0.5 ms.
  auto pc_of = [](double hs) { return hs + 100 + 2e-5 * hs; };
  for (int i = 0; i < 400; i++) {
    double hs = 1000 + i * 0.25;
    double rtt = i % 10 == 0 ? 0.0005 : 0.002;
    double send = pc_of(hs) - rtt / 2, recv = pc_of(hs) + rtt / 2;
    c.AddPing(send + (i % 10 == 0 ? 0 : 0.0007), recv, hs);  // long round trips carry an asymmetric delay
  }
  REQUIRE(c.Map(1050, pc));
  CHECK(std::fabs(pc - pc_of(1050)) < 1e-6);
  CHECK(c.rtt() > 0.0005);
  CHECK(c.rtt() < 0.002);
  c.AddPing(5, 7, 2000);  // a round trip over 1 s is dropped
  REQUIRE(c.Map(1050, pc));
  CHECK(std::fabs(pc - pc_of(1050)) < 1e-6);
  c.Clear();
  CHECK(!c.Map(1050, pc));
  CHECK(c.rtt() == 0);
}

TEST_CASE("clock: one or two bins take the smallest offset") {
  ClockSync c;
  c.AddPing(100.000, 100.004, 50.0);
  c.AddPing(100.010, 100.012, 51.0);  // same 10 s bin, shorter round trip: replaces the first
  double pc = 0;
  REQUIRE(c.Map(52.0, pc));
  CHECK(std::fabs(pc - (52.0 + 49.011)) < 1e-9);
}

TEST_CASE("clock: a stalled round trip in the newest bin is left out of the line") {
  // 3 ms round trips, symmetric, one per 10 s bin for 12 bins; then the first round trip of the next bin stalls 60 ms
  // on the way back.
  ClockSync c;
  auto pc_of = [](double hs) { return hs + 100 + 2e-5 * hs; };
  for (int i = 0; i < 12; i++) {
    double hs = 1000 + i * 10;
    c.AddPing(pc_of(hs) - 0.0015, pc_of(hs) + 0.0015, hs);
  }
  double hs = 1120;
  c.AddPing(pc_of(hs) - 0.0015, pc_of(hs) + 0.0615, hs);
  double pc = 0;
  REQUIRE(c.Map(hs, pc));
  CHECK(std::fabs(pc - pc_of(hs)) < 1e-6);
  // Five bins: no gate, the stalled bin enters the line.
  ClockSync s;
  for (int i = 0; i < 4; i++) {
    double h = 1000 + i * 10;
    s.AddPing(pc_of(h) - 0.0015, pc_of(h) + 0.0015, h);
  }
  s.AddPing(pc_of(1040) - 0.0015, pc_of(1040) + 0.0615, 1040);
  REQUIRE(s.Map(1040, pc));
  CHECK(std::fabs(pc - pc_of(1040)) > 0.01);
}

TEST_CASE("clock: arrival envelope") {
  ClockSync c;
  std::mt19937 rng(3);
  std::uniform_real_distribution<double> delay(0.002, 0.050);
  for (int i = 0; i < 2000; i++) {
    double hs = 10 + i * 0.1;
    c.AddArrival(hs + 5 + delay(rng), hs);
  }
  double pc = 0;
  REQUIRE(c.Map(150, pc));
  CHECK(pc - 150 > 5.0);
  CHECK(pc - 150 < 5.004);
}

TEST_CASE("frame grid: period list at 37.5 fps") {
  FrameGrid g({kP50, kP60});
  Feed f;
  double p = f.Run(g, 2, 100, 12, kP50);
  CHECK(std::memcmp(&p, &kP50, sizeof p) == 0);
  CHECK(f.reported > 100);
}

TEST_CASE("frame grid: period list at 45 fps") {
  FrameGrid g({kP50, kP60});
  Feed f;
  double p = f.Run(g, 0, 100, 12, kP60);
  CHECK(std::memcmp(&p, &kP60, sizeof p) == 0);
  CHECK(g.period(1) == 0);
}

TEST_CASE("frame grid: learned period") {
  const double P = 0.0731;
  FrameGrid g;
  Feed f;
  double p = f.Run(g, 0, 100, 40, P);
  CHECK(std::fabs(p - P) < 2e-5);
  CHECK(f.reported > 0);
}

TEST_CASE("frame grid: listed periods that do not fold are learned") {
  const double P = 0.0731;
  FrameGrid g({kP50, kP60});
  Feed f;
  double p = f.Run(g, 0, 100, 40, P);
  CHECK(std::fabs(p - P) < 2e-5);
}

TEST_CASE("frame grid: rate switch") {
  FrameGrid g;
  Feed f;
  double p1 = f.Run(g, 0, 100, 40, kP50);
  CHECK(std::fabs(p1 - kP50) < 2e-5);
  // The old period stays in use until the refit that follows the switch (at most kWindow later).
  f.Run(g, 0, 140, 25, kP60, false);
  double p2 = f.Run(g, 0, 165, 15, kP60);
  CHECK(std::fabs(p2 - kP60) < 2e-5);
}

TEST_CASE("frame grid: fold spread") {
  std::deque<double> h;
  for (int i = 0; i < 100; i++) h.push_back(i * 0.08 + 0.001 * (i % 3));
  CHECK(FrameGrid::FoldSpread(h, 0.08) <= 0.0021);
  CHECK(FrameGrid::FoldSpread(h, 0.0731) > 0.04);
  CHECK(FrameGrid::Learn(h, 0) == doctest::Approx(0.08).epsilon(1e-4));
}
