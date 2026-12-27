// History of the raw head pose (headset space) with interpolation and pose-break detection. Thread-safe.
#pragma once
#include <atomic>
#include <cstdint>
#include <mutex>
#include <vector>

#include "core/math/mat.h"
#include "core/math/quat.h"
#include "core/math/vec.h"

#include "core/track/constants.h"

namespace lhsync {

struct PoseSample {
  double t;  // s, PC clock
  Quat q;
  V3 p;  // m
};

// A break of the pose stream: across it the headset space may have moved.
struct PoseBreak {
  double t = 0;       // s, time of the first pose after the break
  double gap_s = 0;   // s, time between the poses either side
  double dist_m = 0;  // m, distance between them
  double deg = 0;     // deg, rotation between them
  double dy_m = 0;    // m, height change across the break
  Quat qa, qb;        // the poses either side
  V3 pa, pb;          // m
};

// Break rules. A jump: from one pose to the next the rotation exceeds 5 deg + 500 deg/s * dt or the distance exceeds
// 0.05 m + 3 m/s * dt.
class PoseHistory {
 public:
  static constexpr int N = kPosesKept;
  static constexpr double kBrkSettle = kBreakSettle, kBrkSpan = kBreakSpan, kBrkSlack = kBreakSlack,
                          kBrkStall = kBreakStall, kBrkBefore = kBreakBefore;

  PoseHistory() : ring_(N) {}
  // A pose at time t; ignored unless t is after the newest pose.
  void Add(double t, const Quat &q, V3 p);
  // Pose at t interpolated between the two poses around it (slerp, linear) when they lie within 0.05 s; false before
  // the oldest pose and from the newest one on.
  bool At(double t, M3 &R, V3 &p) const;
  bool AtQ(double t, Quat &q, V3 &p) const;
  // Every pose (at most 512 sampled) of [t - span, t] lies within rot deg and pos m of the one at t.
  bool Still(double t, double span = 2.0, double rot = 0.1, double pos = 0.002) const;
  // Rotation speed (deg/s) between t - span and t.
  bool Speed(double t, double &w, double span = 0.08) const;
  // Newest pose position and time.
  bool Latest(V3 &p, double *t = nullptr) const;
  // Number of breaks so far, and the last one.
  int brk_id() const { return brk_id_; }
  PoseBreak last_break() const {
    std::lock_guard<std::mutex> g(m_);
    return brk_;
  }
  void Clear() {
    std::lock_guard<std::mutex> g(m_);
    i_ = 0;
    pend_ = 0;
  }

 private:
  std::vector<PoseSample> ring_;
  uint64_t i_ = 0;
  mutable std::mutex m_;
  std::atomic<int> brk_id_{0};
  PoseBreak brk_;
  uint64_t pend_ = 0;  // index of the first pose after an undecided jump; 0: none
  bool Find(double t, uint64_t &i) const;  // newest index with time <= t (m_ held)
  bool Back(const PoseSample &s) const;
  void Settle();
  void Break(const PoseSample &a, const PoseSample &b);
};

}  // namespace lhsync
