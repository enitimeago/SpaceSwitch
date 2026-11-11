// SPDX-License-Identifier: AGPL-3.0-only
#pragma once
#include <atomic>
namespace qlhs {
static_assert(std::atomic<bool>::is_always_lock_free, "Loader fence needs lock-free atomic stores");
// Loader notification may wait here only for bounded memory copies / atomic stores.
// Never hold this gate across locks, allocation, logging, or loader APIs.
class ExternalLoadFence {
  std::atomic_flag busy = ATOMIC_FLAG_INIT;
  std::atomic<bool> stopped{false};
public:
  void Lock() noexcept { while (busy.test_and_set(std::memory_order_acquire)) {} }
  void Unlock() noexcept { busy.clear(std::memory_order_release); }
  bool Stopped() const noexcept { return stopped.load(std::memory_order_acquire); }
  template<class Disable> void Stop(Disable disable) noexcept {
    Lock(); stopped.store(true, std::memory_order_release); disable(); Unlock();
  }
  template<class Commit> bool CommitIfRunning(Commit commit) noexcept {
    Lock();
    bool run = !Stopped();
    if (run) commit();
    Unlock(); return run;
  }
};
extern ExternalLoadFence externalFence;
}
