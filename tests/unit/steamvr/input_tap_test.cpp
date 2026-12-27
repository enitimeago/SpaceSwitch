// InputTap against objects with the first four methods of IVRDriverInput. The tap's table lasts for the process: each
// case uses containers of its own.
#include <atomic>
#include <chrono>
#include <thread>
#include <vector>

#include "hosts/steamvr/input_tap.h"
#include "third_party/doctest/doctest.h"
#include "tests/unit/steamvr/fakes.h"

using namespace lhsync;
using lhsync::test::FakeDriverInput;

namespace {

bool Holds(FakeDriverInput &in, int slot, void *f) { return *(void *volatile *)&in.vtable()[slot] == f; }

bool Original(FakeDriverInput &in) {
  for (int i = 0; i < 4; i++)
    if (!Holds(in, i, FakeDriverInput::Original(i))) return false;
  return true;
}

}  // namespace

TEST_CASE("input_tap: Install changes the four slots of each vtable; Remove restores them") {
  FakeDriverInput a, b;
  InputTap tap;
  void *objects[3] = {a.object(), nullptr, b.object()};
  CHECK_FALSE(tap.Install(nullptr, 0));
  CHECK_FALSE(tap.reason().empty());
  void *none[2] = {nullptr, nullptr};
  CHECK_FALSE(tap.Install(none, 2));
  CHECK(Original(a));

  REQUIRE(tap.Install(objects, 3));
  CHECK(tap.installed());
  CHECK(tap.reason().empty());
  for (int i = 0; i < 4; i++) {
    CHECK_FALSE(Holds(a, i, FakeDriverInput::Original(i)));
    CHECK_FALSE(Holds(b, i, FakeDriverInput::Original(i)));
    CHECK(a.vtable()[i] != b.vtable()[i]);  // each vtable has detours of its own
  }
  InputTap other;
  CHECK_FALSE(other.Install(objects, 3));
  CHECK_FALSE(other.reason().empty());
  CHECK_FALSE(tap.Install(objects, 3));
  CHECK(tap.installed());

  tap.Remove();
  CHECK_FALSE(tap.installed());
  CHECK(tap.reason().empty());
  CHECK(Original(a));
  CHECK(Original(b));

  // Two objects of one vtable count once.
  void *twice[2] = {a.object(), a.object()};
  REQUIRE(tap.Install(twice, 2));
  CHECK_FALSE(Original(a));
  CHECK(Original(b));
  tap.Remove();
  CHECK(Original(a));
}

TEST_CASE("input_tap: components created while installed are kept and read; every call reaches the method") {
  FakeDriverInput in;
  InputTap tap;
  void *objects[1] = {in.object()};
  const uint64_t hand = 7001, other = 7002;
  uint64_t early = in.CreateBoolean(hand, "/input/a/click");  // before Install: not kept
  REQUIRE(tap.Install(objects, 1));
  uint64_t creates = FakeDriverInput::creates, updates = FakeDriverInput::updates, tap_updates = InputTap::updates();
  int kept = InputTap::components();

  CHECK_FALSE(InputTap::Read(hand, nullptr));
  uint64_t system = in.CreateBoolean(hand, "/input/system/click");
  uint64_t trigger = in.CreateScalar(hand, "/input/trigger/value");
  uint64_t force = in.CreateScalar(hand, "/input/trackpad/force");
  uint64_t finger = in.CreateScalar(hand, "/input/finger/index");  // not a path of the tap
  uint64_t refused = in.CreateBoolean(hand, "/fail/click");
  uint64_t b_other = in.CreateBoolean(other, "/input/b/click");
  CHECK(system != 0);
  CHECK(refused == 0);
  CHECK(FakeDriverInput::creates == creates + 6);
  CHECK(InputTap::components() == kept + 4);

  InputTap::Values v;
  REQUIRE(InputTap::Read(hand, &v));
  CHECK(v.Has(InputTap::kSystemClick));
  CHECK(v.Has(InputTap::kTriggerValue));
  CHECK(v.Has(InputTap::kTrackpadForce));
  CHECK_FALSE(v.Has(InputTap::kAClick));
  CHECK_FALSE(v.Has(InputTap::kBClick));
  CHECK(v.v[InputTap::kSystemClick] == 0);

  in.UpdateBoolean(system, true);
  in.UpdateScalar(trigger, 0.625f);
  in.UpdateScalar(force, 0.25f);
  in.UpdateScalar(finger, 0.9f);
  in.UpdateBoolean(early, true);
  in.UpdateBoolean(b_other, true);
  CHECK(FakeDriverInput::updates == updates + 6);
  CHECK(FakeDriverInput::last_handle == b_other);
  CHECK(InputTap::updates() == tap_updates + 6);
  REQUIRE(InputTap::Read(hand, &v));
  CHECK(v.v[InputTap::kSystemClick] == 1);
  CHECK(v.v[InputTap::kTriggerValue] == doctest::Approx(0.625f));
  CHECK(v.v[InputTap::kTrackpadForce] == doctest::Approx(0.25f));
  CHECK(v.v[InputTap::kAClick] == 0);
  in.UpdateBoolean(system, false);
  REQUIRE(InputTap::Read(hand, &v));
  CHECK(v.v[InputTap::kSystemClick] == 0);
  REQUIRE(InputTap::Read(other, &v));
  CHECK(v.have == (1u << InputTap::kBClick));
  CHECK(v.v[InputTap::kBClick] == 1);

  // A component created again with another handle: the newer one is read.
  uint64_t trigger2 = in.CreateScalar(hand, "/input/trigger/value");
  CHECK(trigger2 != trigger);
  in.UpdateScalar(trigger2, 0.125f);
  REQUIRE(InputTap::Read(hand, &v));
  CHECK(v.v[InputTap::kTriggerValue] == doctest::Approx(0.125f));

  // After Remove the table keeps its values; creates and updates are not read.
  tap.Remove();
  kept = InputTap::components();
  in.UpdateScalar(trigger2, 1.f);
  in.CreateBoolean(hand, "/input/a/click");
  CHECK(FakeDriverInput::last_value == 1.f);
  CHECK(InputTap::components() == kept);
  REQUIRE(InputTap::Read(hand, &v));
  CHECK(v.v[InputTap::kTriggerValue] == doctest::Approx(0.125f));
  CHECK_FALSE(v.Has(InputTap::kAClick));
}

TEST_CASE("input_tap: every path of the tap") {
  FakeDriverInput in;
  InputTap tap;
  void *objects[1] = {in.object()};
  REQUIRE(tap.Install(objects, 1));
  const uint64_t c = 7010;
  for (int f = 0; f < InputTap::kFieldCount; f++) {
    uint64_t h = in.CreateScalar(c, InputTap::FieldPath((InputTap::Field)f));
    in.UpdateScalar(h, 0.01f * (float)(f + 1));
  }
  InputTap::Values v;
  REQUIRE(InputTap::Read(c, &v));
  CHECK(v.have == (1u << InputTap::kFieldCount) - 1);
  for (int f = 0; f < InputTap::kFieldCount; f++) CHECK(v.v[f] == doctest::Approx(0.01f * (float)(f + 1)));
  tap.Remove();
}

TEST_CASE("input_tap: calls from 4 threads during install and removal") {
  FakeDriverInput in;
  void *objects[1] = {in.object()};
  std::atomic<bool> run{true};
  std::atomic<uint64_t> made{0};
  uint64_t updates = FakeDriverInput::updates;
  std::vector<std::thread> threads;
  for (int k = 0; k < 4; k++)
    threads.emplace_back([&, k] {
      uint64_t h = in.CreateScalar(7020 + (uint64_t)k, "/input/trigger/value");
      while (run.load()) {
        in.UpdateScalar(h, 0.5f);
        made.fetch_add(1);
      }
    });
  InputTap tap;
  for (int i = 0; i < 300; i++) {
    REQUIRE(tap.Install(objects, 1));
    std::this_thread::sleep_for(std::chrono::microseconds(200));
    tap.Remove();
    REQUIRE(Original(in));
  }
  run = false;
  for (auto &t : threads) t.join();
  CHECK(made > 0);
  CHECK(FakeDriverInput::updates - updates == made);  // every call reached the method once
}

namespace {
using UpdateBoolFn = vr::EVRInputError (*)(void *, vr::VRInputComponentHandle_t, bool, double);
UpdateBoolFn g_other_next = nullptr;
std::atomic<uint64_t> g_other_calls{0};
vr::EVRInputError OtherParty(void *self, vr::VRInputComponentHandle_t handle, bool value, double offset) {
  g_other_calls.fetch_add(1);
  return g_other_next(self, handle, value, offset);
}
}  // namespace

// This case leaves a detour behind another party's slot for the rest of the process: it runs last.
TEST_CASE("input_tap: Remove leaves a slot another party changed") {
  FakeDriverInput in;
  InputTap tap;
  void *objects[1] = {in.object()};
  REQUIRE(tap.Install(objects, 1));
  uint64_t h = in.CreateBoolean(7030, "/input/a/click");
  g_other_next = (UpdateBoolFn)in.vtable()[1];
  in.vtable()[1] = (void *)&OtherParty;
  tap.Remove();
  CHECK_FALSE(tap.installed());
  CHECK_FALSE(tap.reason().empty());
  CHECK(Holds(in, 1, (void *)&OtherParty));
  for (int i : {0, 2, 3}) CHECK(Holds(in, i, FakeDriverInput::Original(i)));

  uint64_t updates = FakeDriverInput::updates;
  in.UpdateBoolean(h, true);
  CHECK(g_other_calls == 1);
  CHECK(FakeDriverInput::updates == updates + 1);  // passed on to the method
  InputTap::Values v;
  REQUIRE(InputTap::Read(7030, &v));
  CHECK(v.v[InputTap::kAClick] == 0);  // not read after Remove

  CHECK_FALSE(tap.Install(objects, 1));
  CHECK_FALSE(tap.reason().empty());
  in.vtable()[1] = FakeDriverInput::Original(1);
}
