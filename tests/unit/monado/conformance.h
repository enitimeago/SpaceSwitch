// Host conformance checks (doctest).
#pragma once
#include <atomic>
#include <chrono>
#include <cmath>
#include <functional>
#include <set>
#include <string>
#include <thread>

#include "platform/clock.h"
#include "service/host.h"
#include "third_party/doctest/doctest.h"

namespace lhsync {
namespace conformance {

struct Hooks {
  // true when the runtime is unchanged since the host was made (no transform written). Empty: not checked.
  std::function<bool()> runtime_unchanged;
  // s to wait for poses after Start.
  double pose_wait_s = 2;
};

// Counts sink calls; after `closed` is set, any call is a violation.
class CountingSink : public HostPoseSink {
 public:
  std::atomic<int> head{0}, device{0}, after_stop{0}, bad{0};
  std::atomic<bool> closed{false};
  std::atomic<double> last_t{-1e300};

  void OnHeadPose(double t, const Quat &q, V3 p) override {
    if (closed.load()) after_stop++;
    double qn = std::sqrt(q.w * q.w + q.x * q.x + q.y * q.y + q.z * q.z);
    double now = platform::MonotonicSeconds();
    if (!std::isfinite(p.x + p.y + p.z) || std::fabs(qn - 1) > 1e-3 || std::fabs(t - now) > 1 || t < last_t.load())
      bad++;
    last_t.store(t);
    head++;
  }
  void OnDevicePose(int, double t, V3 p, const Quat &) override {
    if (closed.load()) after_stop++;
    if (!std::isfinite(p.x + p.y + p.z) || !std::isfinite(t)) bad++;
    device++;
  }
};

inline bool SnakeCase(const std::string &s) {
  if (s.empty()) return false;
  for (char c : s)
    if (!((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_')) return false;
  return true;
}

// f returns within 50 ms.
template <class F>
bool Quick(F f) {
  double t0 = platform::MonotonicSeconds();
  f();
  return platform::MonotonicSeconds() - t0 < 0.05;
}

inline void CheckHostConformance(Host &h, const Hooks &hooks) {
  std::string name = h.name(), title = h.title();
  CHECK(SnakeCase(name));
  CHECK(!title.empty());
  CHECK(name == h.name());

  CHECK(Quick([&] { h.Hmd(); }));
  CHECK(Quick([&] { h.Devices(); }));
  StationSnapshot snap;
  CHECK(Quick([&] { h.Stations(snap); }));
  CHECK(Quick([&] { h.Warnings(); }));
  CHECK(Quick([&] { h.Stats(); }));

  // Before Start: Stop without Start has no effect.
  h.Stop();

  Transform none;
  h.Apply(none, false);
  if (hooks.runtime_unchanged) CHECK(hooks.runtime_unchanged());

  CountingSink sink;
  std::string err;
  bool ok = h.Start(&sink, &err);
  CHECK((ok || !err.empty()));
  REQUIRE(ok);
  CHECK(h.Start(&sink, &err));  // Start twice
  double until = platform::MonotonicSeconds() + hooks.pose_wait_s;
  while (sink.head.load() == 0 && platform::MonotonicSeconds() < until)
    std::this_thread::sleep_for(std::chrono::milliseconds(5));
  CHECK(sink.head.load() > 0);
  CHECK(sink.bad.load() == 0);
  h.Stop();
  sink.closed.store(true);
  std::this_thread::sleep_for(std::chrono::milliseconds(50));
  CHECK(sink.after_stop.load() == 0);
  h.Stop();  // Stop twice

  std::vector<HostDevice> a = h.Devices(), b = h.Devices();
  std::set<int> ids;
  for (const HostDevice &d : a) {
    CHECK(!d.serial.empty());
    CHECK(ids.insert(d.id).second);
    for (const HostDevice &e : b)
      if (e.serial == d.serial) CHECK(e.id == d.id);
  }

  StationSnapshot s;
  if (h.Stations(s)) {
    CHECK(s.origin == StationOrigin::Runtime);
    CHECK(!s.held);
    CHECK(s.settled);
    CHECK(s.epoch == 0);
    CHECK(s.room.empty());
    for (const StationPose &p : s.stations) {
      CHECK(!p.serial.empty());
      CHECK(std::isfinite(p.p.x + p.p.y + p.p.z));
      M3 rr = T(p.R) * p.R;
      for (int i = 0; i < 3; i++)
        for (int j = 0; j < 3; j++) CHECK(std::fabs(rr.m[i][j] - (i == j ? 1 : 0)) < 1e-6);
      CHECK((p.channel >= 0 && p.channel <= 16));
    }
  }

  HostStats st = h.Stats();
  if (!st.section.empty()) {
    CHECK(SnakeCase(st.section));
    std::set<std::string> keys;
    for (auto &f : st.flags) CHECK(keys.insert(f.first).second);
    for (auto &n : st.numbers) {
      CHECK(keys.insert(n.first).second);
      CHECK(std::isfinite(n.second));
    }
  }

  std::set<std::string> codes;
  for (const std::string &w : h.Warnings()) {
    CHECK(SnakeCase(w));
    CHECK(codes.insert(w).second);
  }
}

}  // namespace conformance
}  // namespace lhsync
