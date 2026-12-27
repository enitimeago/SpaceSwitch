#include <atomic>
#include <chrono>
#include <thread>
#include <vector>

#include "hosts/steamvr/pose_tap.h"
#include "third_party/doctest/doctest.h"
#include "tests/unit/steamvr/fakes.h"

using namespace lhsync;
using lhsync::test::FakeDriverHost;
using lhsync::test::PoseFn;

namespace {

std::atomic<uint64_t> g_original_calls{0};
std::atomic<uint32_t> g_last_device{0};
std::atomic<uint32_t> g_last_size{0};
std::atomic<double> g_last_x{0};

void Original(void *self, uint32_t device, const vr::DriverPose_t &pose, uint32_t size) {
  (void)self;
  g_original_calls.fetch_add(1);
  g_last_device = device;
  g_last_size = size;
  g_last_x = pose.vecPosition[0];
}

void *g_vtable[4] = {nullptr, (void *)&Original, nullptr, nullptr};
FakeDriverHost g_host{g_vtable};

void CallSlot(uint32_t device, const vr::DriverPose_t &pose, uint32_t size = sizeof(vr::DriverPose_t)) {
  PoseFn f = (PoseFn) * (void *volatile *)&g_host.vtable[1];
  f(&g_host, device, pose, size);
}

// Sets vecPosition[0] to 42 and returns true for device 3; returns false for other devices.
struct TestSink : PoseTap::Sink {
  std::atomic<uint64_t> calls{0};
  bool OnPose(uint32_t device, vr::DriverPose_t &pose) override {
    calls.fetch_add(1);
    if (device != 3) return false;
    pose.vecPosition[0] = 42;
    return true;
  }
};

vr::DriverPose_t PoseX(double x) {
  vr::DriverPose_t p{};
  p.vecPosition[0] = x;
  return p;
}

}  // namespace

TEST_CASE("pose_tap: detour receives calls and forwards to the original") {
  PoseTap tap;
  TestSink sink;
  REQUIRE(tap.Install(&g_host, &sink));
  CHECK(tap.installed());
  CHECK(g_vtable[1] != (void *)&Original);
  uint64_t calls0 = tap.calls();

  uint64_t o = g_original_calls;
  CallSlot(3, PoseX(1));
  CHECK(sink.calls == 1);
  CHECK(g_original_calls == o + 1);
  CHECK(g_last_device == 3);
  CHECK(g_last_x == 42);  // changed pose forwarded

  CallSlot(5, PoseX(7));
  CHECK(sink.calls == 2);
  CHECK(g_original_calls == o + 2);
  CHECK(g_last_x == 7);  // unchanged pose forwarded
  CHECK(tap.calls() == calls0 + 2);

  tap.Remove();
  CHECK_FALSE(tap.installed());
  CHECK(g_vtable[1] == (void *)&Original);
  CHECK(tap.reason().empty());
}

TEST_CASE("pose_tap: another struct size or a device index of 64 or more reaches the original unchanged") {
  PoseTap tap;
  TestSink sink;
  REQUIRE(tap.Install(&g_host, &sink));
  uint64_t o = g_original_calls;

  CallSlot(3, PoseX(5), sizeof(vr::DriverPose_t) - 8);
  CHECK(sink.calls == 0);
  CHECK(g_original_calls == o + 1);
  CHECK(g_last_x == 5);
  CHECK(g_last_size == sizeof(vr::DriverPose_t) - 8);

  CallSlot(64, PoseX(6));
  CHECK(sink.calls == 0);
  CHECK(g_last_device == 64);
  CHECK(g_last_x == 6);

  CallSlot(1000, PoseX(8));
  CHECK(sink.calls == 0);
  CHECK(g_last_x == 8);
  CHECK(g_original_calls == o + 3);

  tap.Remove();
  CHECK(g_vtable[1] == (void *)&Original);
}

TEST_CASE("pose_tap: a second Install fails with a reason") {
  PoseTap tap, other;
  TestSink sink;
  REQUIRE(tap.Install(&g_host, &sink));
  CHECK_FALSE(tap.Install(&g_host, &sink));
  CHECK_FALSE(tap.reason().empty());
  CHECK(tap.installed());
  CHECK_FALSE(other.Install(&g_host, &sink));
  CHECK_FALSE(other.reason().empty());
  CHECK_FALSE(other.installed());
  tap.Remove();
  CHECK(g_vtable[1] == (void *)&Original);

  CHECK_FALSE(other.Install(nullptr, &sink));
  CHECK_FALSE(other.reason().empty());
  CHECK_FALSE(other.Install(&g_host, nullptr));
  CHECK_FALSE(other.reason().empty());
  CHECK(g_vtable[1] == (void *)&Original);
}

TEST_CASE("pose_tap: calls from 4 threads during install and removal") {
  TestSink sink;
  std::atomic<bool> run{true};
  std::atomic<uint64_t> made{0};
  uint64_t o = g_original_calls;
  std::vector<std::thread> threads;
  for (int k = 0; k < 4; k++)
    threads.emplace_back([&, k] {
      vr::DriverPose_t p = PoseX(1);
      while (run.load()) {
        CallSlot((uint32_t)(k + 2), p);  // device 3 is changed by the sink
        made.fetch_add(1);
      }
    });
  PoseTap tap;
  for (int i = 0; i < 300; i++) {
    REQUIRE(tap.Install(&g_host, &sink));
    std::this_thread::sleep_for(std::chrono::microseconds(200));
    tap.Remove();
    REQUIRE(g_vtable[1] == (void *)&Original);
  }
  // No sink call starts after Remove.
  uint64_t after = sink.calls;
  std::this_thread::sleep_for(std::chrono::milliseconds(20));
  CHECK(sink.calls == after);
  run = false;
  for (auto &t : threads) t.join();
  CHECK(made > 0);
  CHECK(sink.calls > 0);
  CHECK(g_original_calls - o == made);  // every call reached the original once
}

namespace {
PoseFn g_other_next = nullptr;
std::atomic<uint64_t> g_other_calls{0};
void OtherParty(void *self, uint32_t device, const vr::DriverPose_t &pose, uint32_t size) {
  g_other_calls.fetch_add(1);
  g_other_next(self, device, pose, size);
}
}  // namespace

// This case leaves the detour chained behind another party's slot for the rest of the process: it runs last.
TEST_CASE("pose_tap: Remove leaves a slot another party changed") {
  PoseTap tap;
  TestSink sink;
  REQUIRE(tap.Install(&g_host, &sink));
  g_other_next = (PoseFn)g_vtable[1];
  g_vtable[1] = (void *)&OtherParty;
  tap.Remove();
  CHECK_FALSE(tap.installed());
  CHECK(g_vtable[1] == (void *)&OtherParty);
  CHECK_FALSE(tap.reason().empty());

  uint64_t o = g_original_calls;
  CallSlot(3, PoseX(9));
  CHECK(g_other_calls == 1);
  CHECK(g_original_calls == o + 1);
  CHECK(g_last_x == 9);  // passed on unchanged
  CHECK(sink.calls == 0);

  CHECK_FALSE(tap.Install(&g_host, &sink));
  CHECK_FALSE(tap.reason().empty());
  g_vtable[1] = (void *)&Original;
}
