// SeqBuffer: N doubles with one writer and any number of readers; readers take no lock (seqlock).
#pragma once
#include <atomic>
#include <cstdint>
#include <cstring>
#include <thread>

namespace lhsync {

template <int N>
class SeqBuffer {
 public:
  // One writer at a time.
  void Write(const double (&v)[N]) {
    uint64_t s = seq_.load(std::memory_order_relaxed);
    seq_.store(s + 1, std::memory_order_relaxed);  // odd: write in progress
    std::atomic_thread_fence(std::memory_order_release);
    for (int i = 0; i < N; i++) {
      uint64_t b;
      std::memcpy(&b, &v[i], sizeof b);
      data_[i].store(b, std::memory_order_relaxed);
    }
    seq_.store(s + 2, std::memory_order_release);
  }

  // false: nothing written yet (out unchanged).
  bool Read(double (&out)[N]) const {
    for (int spins = 0;; spins++) {
      uint64_t s0 = seq_.load(std::memory_order_acquire);
      if (s0 == 0) return false;
      if (s0 & 1) {
        if (spins > 64) std::this_thread::yield();
        continue;
      }
      double tmp[N];
      for (int i = 0; i < N; i++) {
        uint64_t b = data_[i].load(std::memory_order_relaxed);
        std::memcpy(&tmp[i], &b, sizeof b);
      }
      std::atomic_thread_fence(std::memory_order_acquire);
      if (seq_.load(std::memory_order_relaxed) == s0) {
        for (int i = 0; i < N; i++) out[i] = tmp[i];
        return true;
      }
      if (spins > 64) std::this_thread::yield();
    }
  }

  // true once Write has been called.
  bool written() const { return seq_.load(std::memory_order_acquire) != 0; }

 private:
  std::atomic<uint64_t> seq_{0};
  std::atomic<uint64_t> data_[N] = {};
};

}  // namespace lhsync
