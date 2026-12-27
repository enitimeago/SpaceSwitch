#include "core/time/clock_sync.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <vector>

#include "core/time/constants.h"

namespace lhsync {

void ClockSync::AddArrival(double pc, double hs) {
  double d = pc - hs;
  long long k = (long long)std::floor(hs / kClockBin);
  auto it = env_.find(k);
  if (it == env_.end() || d < it->second.d) {
    env_[k] = {hs, d, 0};
    dirty_ = true;
  }
}

void ClockSync::AddPing(double pc_send, double pc_recv, double hs) {
  double rtt = pc_recv - pc_send, d = (pc_send + pc_recv) / 2 - hs;
  if (rtt < 0 || rtt > kRttMax) return;
  long long k = (long long)std::floor(hs / kClockBin);
  auto it = env_.find(k);
  if (it == env_.end() || rtt < it->second.rtt) {
    env_[k] = {hs, d, rtt};
    dirty_ = true;
  }
  rtt_ = rtt_ <= 0 ? rtt : 0.9 * rtt_ + 0.1 * rtt;
}

void ClockSync::Fit() {
  dirty_ = false;
  while (env_.size() > kClockBins) env_.erase(env_.begin());
  if (env_.empty()) return;
  // Bins whose round trip exceeds kRttGate times the median round trip of the kept bins are left out of the line, with
  // kRttGateBins or more kept bins, a median over 0 and kClockLineBins or more bins left.
  double cut = std::numeric_limits<double>::infinity();
  if (env_.size() >= kRttGateBins) {
    std::vector<double> r;
    for (auto &kv : env_) r.push_back(kv.second.rtt);
    std::nth_element(r.begin(), r.begin() + r.size() / 2, r.end());
    double m = r[r.size() / 2];
    size_t left = 0;
    for (auto &kv : env_) left += kv.second.rtt <= kRttGate * m;
    if (m > 0 && left >= kClockLineBins) cut = kRttGate * m;
  }
  std::vector<double> x, y;
  for (auto &kv : env_) {
    if (kv.second.rtt > cut) continue;
    x.push_back(kv.second.hs);
    y.push_back(kv.second.d);
  }
  x0_ = x.back();
  if (x.size() >= kClockLineBins) {
    double n = (double)x.size(), sx = 0, sy = 0, sxx = 0, sxy = 0;
    for (size_t i = 0; i < x.size(); i++) {
      double u = x[i] - x0_;
      sx += u;
      sy += y[i];
      sxx += u * u;
      sxy += u * y[i];
    }
    double den = n * sxx - sx * sx;
    a_ = den != 0 ? (n * sxy - sx * sy) / den : 0;
    b_ = (sy - a_ * sx) / n;
  } else {
    a_ = 0;
    b_ = *std::min_element(y.begin(), y.end());
  }
  has_ = true;
}

bool ClockSync::Map(double hs, double &pc) {
  if (dirty_) Fit();
  if (!has_) return false;
  pc = hs + a_ * (hs - x0_) + b_;
  return true;
}

}  // namespace lhsync
