#include "core/track/pose_history.h"

#include <algorithm>
#include <cmath>

namespace lhsync {

namespace {

bool PoseJump(const PoseSample &a, const PoseSample &b, bool *rot = nullptr, bool *pos = nullptr) {
  double dt = b.t - a.t;
  bool r = QuatDeg(a.q, b.q) > 5.0 + 500.0 * dt, p = norm(b.p - a.p) > 0.05 + 3.0 * dt;
  if (rot) *rot = r;
  if (pos) *pos = p;
  return r || p;
}

}  // namespace

void PoseHistory::Add(double t, const Quat &q, V3 p) {
  std::lock_guard<std::mutex> g(m_);
  PoseSample s{t, q, p};
  if (i_) {
    const PoseSample &l = ring_[(i_ - 1) % N];
    if (t - l.t <= 0) return;
    if (t - l.t > 1.0) {
      pend_ = 0;
      Break(l, s);
    } else if (pend_) {
      if (Back(s)) {
        i_ = pend_;
        pend_ = 0;
      }
    } else if (PoseJump(l, s)) {
      pend_ = i_;
    }
  }
  ring_[i_ % N] = s;
  i_++;
  if (pend_ && t - ring_[pend_ % N].t >= kBrkSettle) Settle();
}

void PoseHistory::Break(const PoseSample &a, const PoseSample &b) {
  brk_.t = b.t;
  brk_.gap_s = b.t - a.t;
  brk_.dist_m = norm(b.p - a.p);
  brk_.deg = QuatDeg(a.q, b.q);
  brk_.dy_m = b.p.y - a.p.y;
  brk_.qa = a.q;
  brk_.qb = b.q;
  brk_.pa = a.p;
  brk_.pb = b.p;
  brk_id_++;
}

bool PoseHistory::Back(const PoseSample &s) const {
  const PoseSample &a = ring_[(pend_ - 1) % N], &c = ring_[pend_ % N];
  bool jr, jp;
  PoseJump(a, c, &jr, &jp);
  double da = QuatDeg(a.q, c.q), dp = norm(c.p - a.p);
  uint64_t lo = i_ > (uint64_t)N ? i_ - N : 0;
  for (uint64_t k = pend_; k-- > lo;) {
    const PoseSample &b = ring_[k % N];
    if (b.t < a.t - kBrkSlack) break;
    if (!PoseJump(b, s) && (!jr || QuatDeg(b.q, s.q) < 0.5 * da) && (!jp || norm(s.p - b.p) < 0.5 * dp)) return true;
  }
  return false;
}

void PoseHistory::Settle() {
  uint64_t lo = i_ > (uint64_t)N ? i_ - N : 0, ia = pend_ - 1, ic = pend_;
  pend_ = 0;
  const PoseSample &a = ring_[ia % N], &c = ring_[ic % N];
  double dt = c.t - a.t, da = QuatDeg(a.q, c.q), dp = norm(c.p - a.p);
  // Fastest rotation (w, deg/s) and motion (v, m/s) over kBrkSpan before and after the jump.
  double w = 0, v = 0;
  auto speed = [&](uint64_t i, uint64_t j) {
    const PoseSample &x = ring_[i % N], &y = ring_[j % N];
    double d = std::max(1e-3, y.t - x.t);
    w = std::max(w, QuatDeg(x.q, y.q) / d);
    v = std::max(v, norm(y.p - x.p) / d);
  };
  uint64_t ib, id;
  ib = Find(a.t - kBrkSpan, ib) ? ib + 1 : lo;
  if (ib < ia) speed(ib, ia);
  else if (ia > lo) speed(ia - 1, ia);
  id = Find(c.t + kBrkSpan, id) ? std::min(id + 1, i_ - 1) : i_ - 1;
  speed(ic, std::max(id, ic + 1));
  bool moving = da <= 5.0 + w * (dt + kBrkSlack) && dp <= 0.05 + v * (dt + kBrkSlack);
  double span = 0;  // s, from the pose before the oldest gap over kBrkStall within kBrkBefore
  for (uint64_t k = ic; k > lo && ring_[k % N].t >= c.t - kBrkBefore; k--) {
    const PoseSample &y = ring_[k % N], &x = ring_[(k - 1) % N];
    if (y.t - x.t > kBrkStall) span = c.t - x.t;
  }
  bool stale = span > 0 && da <= 5.0 + 800.0 * span && dp <= 0.05 + 2.0 * span;
  if (!moving && !stale) Break(a, c);
}

bool PoseHistory::Find(double t, uint64_t &idx) const {
  if (!i_) return false;
  uint64_t lo = i_ > (uint64_t)N ? i_ - N : 0, hi = i_;  // valid [lo, hi)
  if (ring_[lo % N].t > t) return false;
  while (hi - lo > 1) {
    uint64_t mid = lo + (hi - lo) / 2;
    if (ring_[mid % N].t <= t) lo = mid;
    else hi = mid;
  }
  idx = lo;
  return true;
}

bool PoseHistory::AtQ(double t, Quat &q, V3 &p) const {
  std::lock_guard<std::mutex> g(m_);
  uint64_t i;
  if (!Find(t, i) || i == i_ - 1) return false;
  const PoseSample &a = ring_[i % N], &b = ring_[(i + 1) % N];
  if (b.t - a.t > 0.05) return false;
  double s = (t - a.t) / (b.t - a.t);
  q = Slerp(a.q, b.q, s);
  p = a.p + (b.p - a.p) * s;
  return true;
}

bool PoseHistory::At(double t, M3 &R, V3 &p) const {
  Quat q;
  if (!AtQ(t, q, p)) return false;
  R = ToM3(q);
  return true;
}

bool PoseHistory::Still(double t, double span, double rot, double pos) const {
  std::lock_guard<std::mutex> g(m_);
  uint64_t hi;
  if (!Find(t, hi)) return true;
  uint64_t lo;
  if (!Find(t - span, lo)) lo = i_ > (uint64_t)N ? i_ - N : 0;
  else if (ring_[lo % N].t < t - span) lo++;
  if (hi < lo || hi - lo + 1 < 10 || ring_[lo % N].t > t - 0.9 * span) return true;
  const PoseSample &l = ring_[hi % N];
  uint64_t stride = std::max<uint64_t>(1, (hi - lo + 1) / 512);
  for (uint64_t i = lo; i <= hi; i += stride) {
    const PoseSample &s = ring_[i % N];
    if (QuatDeg(s.q, l.q) >= rot || norm(s.p - l.p) >= pos) return false;
  }
  return true;
}

bool PoseHistory::Speed(double t, double &w, double span) const {
  Quat a, b;
  V3 pa, pb;
  if (!AtQ(t - span, a, pa) || !AtQ(t, b, pb)) return false;
  w = QuatDeg(a, b) / span;
  return true;
}

bool PoseHistory::Latest(V3 &p, double *t) const {
  std::lock_guard<std::mutex> g(m_);
  if (!i_) return false;
  p = ring_[(i_ - 1) % N].p;
  if (t) *t = ring_[(i_ - 1) % N].t;
  return true;
}

}  // namespace lhsync
