// headsets/common/short_frame.h on synthetic sequences.
#include <cstdint>
#include <cstdio>
#include <map>
#include <string>
#include <vector>

#include "headsets/common/short_frame.h"
#include "third_party/doctest/doctest.h"

namespace {

constexpr int kWarmup = 12;  // frames per camera before the classifier is compared

struct Frame {
  int cam;
  uint64_t t_ns;
  int mean10;
  bool is_short;
};

uint32_t Next(uint32_t &s) {
  s = s * 1664525u + 1013904223u;
  return s >> 8;
}

// Quest cycle: long, short, long on a 4-slot grid of period 3 / fps; found-time jitter up to 0.5 ms, means +-2 %.
std::vector<Frame> Cycle(double fps, int long_mean, int short_mean, int cycles, uint32_t seed) {
  std::vector<Frame> out;
  double period_ns = 3e9 / fps, slot = period_ns / 4;
  double extra = fps < 40 ? 1e6 : 0;  // 37.5 frames/s: gaps 20, 21, 39 ms; 45 frames/s: 16.7, 16.7, 33.3 ms
  uint32_t s = seed;
  uint64_t base = 5000000000ull;
  for (int c = 0; c < cycles; c++) {
    double t0 = base + c * period_ns;
    double times[3] = {t0, t0 + slot, t0 + 2 * slot + extra};
    for (int j = 0; j < 3; j++) {
      double jitter = ((int)(Next(s) % 1001) - 500) * 1000.0;
      int m = j == 1 ? short_mean : long_mean;
      m += (int)(m * (((int)(Next(s) % 41) - 20) / 1000.0));
      out.push_back({2, (uint64_t)(times[j] + jitter), m, j == 1});
    }
  }
  return out;
}

// Compares the classifier with the expected marks after kWarmup frames per camera. Returns the disagreements.
int Disagreements(const std::vector<Frame> &frames, int *compared) {
  std::map<int, sf_state> st;
  std::map<int, int> seen;
  int bad = 0;
  *compared = 0;
  for (const Frame &f : frames) {
    sf_state &s = st[f.cam];
    int got = short_frame(&s, f.t_ns, f.mean10);
    if (seen[f.cam]++ < kWarmup) continue;
    ++*compared;
    if ((got != 0) != f.is_short) bad++;
  }
  return bad;
}

}  // namespace

TEST_CASE("short_frame: the frame number counts every frame") {
  sf_state s{};
  for (int i = 0; i < 5; i++) short_frame(&s, 1000000000ull + i * 20000000ull, 1000);
  CHECK(s.k == 5);
  CHECK(s.nft == 5);
}

TEST_CASE("short_frame: three-frame cycle") {
  struct Case {
    const char *name;
    double fps;
    int long_mean, short_mean;
  } cases[] = {
      {"37.5 frames/s, dim", 37.5, 1050, 320},
      {"45 frames/s, dim", 45.0, 1050, 320},
      {"37.5 frames/s, lit", 37.5, 106, 138},
      {"45 frames/s, lit", 45.0, 106, 138},
      {"37.5 frames/s, lit, short as bright as long x 1.2", 37.5, 300, 360},
  };
  for (const Case &c : cases) {
    CAPTURE(c.name);
    int compared = 0;
    CHECK(Disagreements(Cycle(c.fps, c.long_mean, c.short_mean, 400, 7u), &compared) == 0);
    CHECK(compared == 1200 - kWarmup);
  }
}

TEST_CASE("short_frame: dim frames are short from the third frame on") {
  std::vector<Frame> f = Cycle(37.5, 1050, 320, 10, 3u);
  sf_state s{};
  for (size_t i = 0; i < f.size(); i++) {
    int got = short_frame(&s, f[i].t_ns, f[i].mean10);
    if (i >= 2) CHECK((got != 0) == f[i].is_short);
  }
}

TEST_CASE("short_frame: a pause of 200 ms restarts the found-time history") {
  sf_state s{};
  for (int i = 0; i < 10; i++) short_frame(&s, 1000000000ull + i * 20000000ull, 1000);
  CHECK(s.nft == 10);
  short_frame(&s, 1000000000ull + 9 * 20000000ull + SF_PAUSE_NS, 1000);
  CHECK(s.nft == 1);
  CHECK(s.phn == 0);
}
