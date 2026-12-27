#include "hosts/steamvr/pose_tap.h"

#include <atomic>
#include <thread>

#include "hosts/steamvr/vtable_slot.h"
#include "platform/clock.h"

namespace lhsync {

namespace {

using PoseFn = void (*)(void *self, uint32_t device, const vr::DriverPose_t &pose, uint32_t size);

// Process-wide state of the tap: the detour reaches it without an object.
struct TapState {
  std::atomic<bool> taken{false};      // an Install holds the tap
  std::atomic<bool> chained{false};    // the detour stays in a slot another party changed after Install
  std::atomic<PoseFn> original{nullptr};
  std::atomic<void **> slot{nullptr};
  std::atomic<PoseTap::Sink *> sink{nullptr};
  std::atomic<int> inflight{0};        // detour calls between the sink load and the end of OnPose
  std::atomic<uint64_t> calls{0};
  std::atomic<uint64_t> timed{0};      // measured OnPose calls
  std::atomic<uint64_t> timed_ns{0};   // their total duration
};

TapState g_tap;

void Detour(void *self, uint32_t device, const vr::DriverPose_t &pose, uint32_t size) {
  uint64_t n = g_tap.calls.fetch_add(1, std::memory_order_relaxed);
  PoseFn original = g_tap.original.load(std::memory_order_acquire);
  if (size != sizeof(vr::DriverPose_t) || device >= vr::k_unMaxTrackedDeviceCount) {
    original(self, device, pose, size);
    return;
  }
  g_tap.inflight.fetch_add(1, std::memory_order_seq_cst);
  PoseTap::Sink *sink = g_tap.sink.load(std::memory_order_seq_cst);
  if (!sink) {
    g_tap.inflight.fetch_sub(1, std::memory_order_seq_cst);
    original(self, device, pose, size);
    return;
  }
  vr::DriverPose_t copy = pose;
  bool changed;
  if ((n & 255) == 0) {
    int64_t t0 = platform::MonotonicNanoseconds();
    changed = sink->OnPose(device, copy);
    int64_t dt = platform::MonotonicNanoseconds() - t0;
    g_tap.timed_ns.fetch_add((uint64_t)(dt > 0 ? dt : 0), std::memory_order_relaxed);
    g_tap.timed.fetch_add(1, std::memory_order_relaxed);
  } else {
    changed = sink->OnPose(device, copy);
  }
  g_tap.inflight.fetch_sub(1, std::memory_order_seq_cst);
  original(self, device, changed ? copy : pose, size);
}

}  // namespace

PoseTap::~PoseTap() { Remove(); }

bool PoseTap::Install(void *host_interface, Sink *sink) {
  if (owner_) {
    reason_ = "installed already";
    return false;
  }
  if (!host_interface) {
    reason_ = "no IVRServerDriverHost_006 interface";
    return false;
  }
  if (!sink) {
    reason_ = "no sink";
    return false;
  }
  if (g_tap.chained.load()) {
    reason_ = "the detour stays in a slot another party changed";
    return false;
  }
  bool expected = false;
  if (!g_tap.taken.compare_exchange_strong(expected, true)) {
    reason_ = "another tap is installed in this process";
    return false;
  }
  void **slot = &(*(void ***)host_interface)[1];
  void *current = *(void *volatile *)slot;
  if (current == (void *)&Detour) {
    g_tap.taken.store(false);
    reason_ = "slot holds the detour already";
    return false;
  }
  std::string error;
  if (!PinModule((void *)&Detour, &error)) {
    g_tap.taken.store(false);
    reason_ = error;
    return false;
  }
  g_tap.original.store((PoseFn)current, std::memory_order_release);
  g_tap.sink.store(sink, std::memory_order_seq_cst);
  if (!ExchangeSlot(slot, current, (void *)&Detour, &error)) {
    g_tap.sink.store(nullptr, std::memory_order_seq_cst);
    g_tap.taken.store(false);
    reason_ = error;
    return false;
  }
  g_tap.slot.store(slot);
  owner_ = true;
  reason_.clear();
  return true;
}

void PoseTap::Remove() {
  if (!owner_) return;
  void **slot = g_tap.slot.load();
  std::string error;
  bool restored = *(void *volatile *)slot == (void *)&Detour &&
                  ExchangeSlot(slot, (void *)&Detour, (void *)g_tap.original.load(), &error);
  g_tap.sink.store(nullptr, std::memory_order_seq_cst);
  while (g_tap.inflight.load(std::memory_order_seq_cst) != 0) std::this_thread::yield();
  if (restored) {
    reason_.clear();
  } else {
    g_tap.chained.store(true);
    reason_ = "slot changed by another party; the detour passes calls on unchanged";
  }
  g_tap.slot.store(nullptr);
  g_tap.taken.store(false);
  owner_ = false;
}

bool PoseTap::installed() const { return owner_; }

uint64_t PoseTap::calls() const { return g_tap.calls.load(std::memory_order_relaxed); }

double PoseTap::ns_per_call() const {
  uint64_t n = g_tap.timed.load(std::memory_order_relaxed);
  return n ? (double)g_tap.timed_ns.load(std::memory_order_relaxed) / (double)n : 0;
}

}  // namespace lhsync
