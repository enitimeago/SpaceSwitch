#include <atomic>
#include <chrono>
#include <cmath>
#include <thread>
#include <vector>

#include "hosts/steamvr/transform_slot.h"
#include "third_party/doctest/doctest.h"

using namespace lhsync;

namespace {

// The value written as number k: every field is a function of k.
Transform Value(int64_t k) {
  Transform x;
  double d = (double)k;
  x.active = k % 2 == 1;
  x.q = Quat{d, d + 0.25, d + 0.5, d + 0.75};
  x.t = V3{-d, 2 * d, 3 * d};
  return x;
}
bool Hide(int64_t k) { return k % 3 == 0; }

// k of a read value; -1 when the fields do not belong to one written value.
int64_t Check(const TransformSlot::Value &v) {
  int64_t k = (int64_t)v.x.q.w;
  if ((double)k != v.x.q.w) return -1;
  Transform e = Value(k);
  bool same = v.x.active == e.active && v.x.q.x == e.q.x && v.x.q.y == e.q.y && v.x.q.z == e.q.z &&
              v.x.t.x == e.t.x && v.x.t.y == e.t.y && v.x.t.z == e.t.z && v.hide == Hide(k);
  return same ? k : -1;
}

void RunWriterAndReaders(int writes, std::chrono::microseconds period) {
  TransformSlot slot;
  slot.Write(Value(0), Hide(0));
  std::atomic<bool> run{true};
  std::atomic<int64_t> bad{0}, reads{0}, backwards{0};
  std::vector<std::thread> readers;
  for (int r = 0; r < 4; r++)
    readers.emplace_back([&] {
      int64_t last = 0;
      while (run.load()) {
        int64_t k = Check(slot.Read());
        if (k < 0) bad.fetch_add(1);
        else if (k < last) backwards.fetch_add(1);
        else last = k;
        reads.fetch_add(1);
      }
    });
  for (int k = 1; k <= writes; k++) {
    slot.Write(Value(k), Hide(k));
    if (period.count() > 0) std::this_thread::sleep_for(period);
  }
  run = false;
  for (auto &t : readers) t.join();
  CHECK(bad == 0);
  CHECK(backwards == 0);
  CHECK(reads > 0);
  CHECK(Check(slot.Read()) == writes);
}

}  // namespace

TEST_CASE("transform_slot: before the first write") {
  TransformSlot slot;
  TransformSlot::Value v = slot.Read();
  CHECK_FALSE(v.x.active);
  CHECK_FALSE(v.hide);
  CHECK(v.x.q.w == 1);
}

TEST_CASE("transform_slot: writer at 20 Hz and 4 readers") { RunWriterAndReaders(40, std::chrono::milliseconds(50)); }

TEST_CASE("transform_slot: writer without pause and 4 readers") {
  RunWriterAndReaders(200000, std::chrono::microseconds(0));
}
