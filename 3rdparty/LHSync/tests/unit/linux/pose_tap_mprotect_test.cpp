// PoseTap on Linux with the vtable in a read-only page: the slot exchange goes through mprotect and the page is
// read-only again afterwards.
#include <sys/mman.h>
#include <unistd.h>

#include <atomic>
#include <cstdio>
#include <cstring>
#include <string>

#include "hosts/steamvr/pose_tap.h"
#include "third_party/doctest/doctest.h"

using namespace lhsync;

namespace {

using PoseFn = void (*)(void *self, uint32_t device, const vr::DriverPose_t &pose, uint32_t size);

std::atomic<uint64_t> g_original_calls{0};
std::atomic<double> g_last_x{0};

void Original(void *, uint32_t, const vr::DriverPose_t &pose, uint32_t) {
  g_original_calls.fetch_add(1);
  g_last_x = pose.vecPosition[0];
}

// An object whose first word points at a 4-slot vtable in its own page, mapped read-only.
struct ReadOnlyHost {
  void **vtable = nullptr;
  void *object[1] = {nullptr};
  size_t page = 0;

  ReadOnlyHost() {
    page = (size_t)sysconf(_SC_PAGESIZE);
    void *p = mmap(nullptr, page, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    REQUIRE(p != MAP_FAILED);
    vtable = static_cast<void **>(p);
    vtable[0] = nullptr;
    vtable[1] = (void *)&Original;
    vtable[2] = vtable[3] = nullptr;
    REQUIRE(mprotect(p, page, PROT_READ) == 0);
    object[0] = vtable;
  }
  ~ReadOnlyHost() { munmap(vtable, page); }

  void *Interface() { return object; }
  void *Slot() const { return *(void *volatile *)&vtable[1]; }
  void Call(uint32_t device, double x) {
    vr::DriverPose_t p{};
    p.vecPosition[0] = x;
    ((PoseFn)Slot())(object, device, p, sizeof(vr::DriverPose_t));
  }
  // Writes the slot as another party would: page writable, store, page read-only.
  void SetSlot(void *fn) {
    REQUIRE(mprotect(vtable, page, PROT_READ | PROT_WRITE) == 0);
    vtable[1] = fn;
    REQUIRE(mprotect(vtable, page, PROT_READ) == 0);
  }
};

// The permission text ("r--p", "rw-p") of the mapping that holds addr, from /proc/self/maps.
std::string Perms(const void *addr) {
  FILE *f = std::fopen("/proc/self/maps", "r");
  REQUIRE(f);
  char line[512];
  std::string out;
  while (std::fgets(line, sizeof line, f)) {
    unsigned long lo = 0, hi = 0;
    char perms[5] = {0};
    if (std::sscanf(line, "%lx-%lx %4s", &lo, &hi, perms) != 3) continue;
    if ((unsigned long)addr >= lo && (unsigned long)addr < hi) {
      out = perms;
      break;
    }
  }
  std::fclose(f);
  return out;
}

struct Sink : PoseTap::Sink {
  std::atomic<uint64_t> calls{0};
  bool OnPose(uint32_t device, vr::DriverPose_t &pose) override {
    calls.fetch_add(1);
    if (device != 3) return false;
    pose.vecPosition[0] = 42;
    return true;
  }
};

}  // namespace

TEST_CASE("pose_tap (Linux): install and removal on a read-only page") {
  ReadOnlyHost host;
  CHECK(Perms(host.vtable) == "r--p");
  PoseTap tap;
  Sink sink;
  REQUIRE(tap.Install(host.Interface(), &sink));
  CHECK(tap.installed());
  CHECK(host.Slot() != (void *)&Original);
  CHECK(Perms(host.vtable) == "r--p");

  uint64_t o = g_original_calls;
  host.Call(3, 1);
  CHECK(sink.calls == 1);
  CHECK(g_original_calls == o + 1);
  CHECK(g_last_x == 42);
  host.Call(5, 7);
  CHECK(g_last_x == 7);

  tap.Remove();
  CHECK_FALSE(tap.installed());
  CHECK(tap.reason().empty());
  CHECK(host.Slot() == (void *)&Original);
  CHECK(Perms(host.vtable) == "r--p");
  host.Call(3, 9);
  CHECK(g_last_x == 9);
  CHECK(sink.calls == 2);
}

TEST_CASE("pose_tap (Linux): a writable page stays writable") {
  ReadOnlyHost host;
  REQUIRE(mprotect(host.vtable, host.page, PROT_READ | PROT_WRITE) == 0);
  PoseTap tap;
  Sink sink;
  REQUIRE(tap.Install(host.Interface(), &sink));
  CHECK(Perms(host.vtable) == "rw-p");
  tap.Remove();
  CHECK(host.Slot() == (void *)&Original);
  CHECK(Perms(host.vtable) == "rw-p");
}

TEST_CASE("pose_tap (Linux): install and removal 200 times") {
  ReadOnlyHost host;
  PoseTap tap;
  Sink sink;
  for (int i = 0; i < 200; i++) {
    REQUIRE(tap.Install(host.Interface(), &sink));
    host.Call(3, 1);
    tap.Remove();
    REQUIRE(host.Slot() == (void *)&Original);
  }
  CHECK(sink.calls == 200);
  CHECK(Perms(host.vtable) == "r--p");
}

namespace {
PoseFn g_other_next = nullptr;
std::atomic<uint64_t> g_other_calls{0};
void OtherParty(void *self, uint32_t device, const vr::DriverPose_t &pose, uint32_t size) {
  g_other_calls.fetch_add(1);
  g_other_next(self, device, pose, size);
}
}  // namespace

// Leaves the detour chained behind another party's slot for the rest of the process: it runs last.
TEST_CASE("pose_tap (Linux): a slot another party changed stays as that party set it") {
  ReadOnlyHost host;
  PoseTap tap;
  Sink sink;
  REQUIRE(tap.Install(host.Interface(), &sink));
  g_other_next = (PoseFn)host.Slot();
  host.SetSlot((void *)&OtherParty);
  tap.Remove();
  CHECK_FALSE(tap.installed());
  CHECK_FALSE(tap.reason().empty());
  CHECK(host.Slot() == (void *)&OtherParty);
  CHECK(Perms(host.vtable) == "r--p");

  uint64_t o = g_original_calls, s = sink.calls;
  host.Call(3, 11);
  CHECK(g_other_calls == 1);
  CHECK(g_original_calls == o + 1);
  CHECK(g_last_x == 11);  // passed on unchanged
  CHECK(sink.calls == s);

  CHECK_FALSE(tap.Install(host.Interface(), &sink));
  CHECK_FALSE(tap.reason().empty());
}
