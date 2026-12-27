#include "core/gravity/gravity_filter.h"

#include <algorithm>
#include <cmath>
#include <utility>

#include "core/gravity/constants.h"
#include "core/util/device_id.h"
#include "core/util/files.h"
#include "core/util/json.h"
#include "core/util/strings.h"

namespace lhsync {

using namespace gravity;

namespace {

V3 Unit(V3 v) { return v * (1 / norm(v)); }

// n x n (row-major) inverse by Gauss-Jordan; false when singular.
bool Invert(std::vector<double> &A, int n) {
  std::vector<double> I(n * n, 0);
  for (int i = 0; i < n; i++) I[i * n + i] = 1;
  for (int c = 0; c < n; c++) {
    int p = c;
    for (int r = c + 1; r < n; r++)
      if (std::fabs(A[r * n + c]) > std::fabs(A[p * n + c])) p = r;
    if (std::fabs(A[p * n + c]) < 1e-300) return false;
    for (int j = 0; j < n; j++) { std::swap(A[p * n + j], A[c * n + j]); std::swap(I[p * n + j], I[c * n + j]); }
    double d = A[c * n + c];
    for (int j = 0; j < n; j++) { A[c * n + j] /= d; I[c * n + j] /= d; }
    for (int r = 0; r < n; r++) {
      if (r == c) continue;
      double f = A[r * n + c];
      if (f == 0) continue;
      for (int j = 0; j < n; j++) { A[r * n + j] -= f * A[c * n + j]; I[r * n + j] -= f * I[c * n + j]; }
    }
  }
  A.swap(I);
  return true;
}

// The tilt Tilt(tx, tz) that turns direction u onto +y.
void TiltOf(V3 u, double &tx, double &tz) {
  u = Unit(u);
  double th = std::acos(std::max(-1.0, std::min(1.0, u.y))), h = std::hypot(u.x, u.z);
  tx = tz = 0;
  if (h > 1e-15) { tx = -th * u.z / h; tz = th * u.x / h; }
}

// Linear interpolation in a series sorted by t; i carries the position between calls with rising x.
double Interp(const std::vector<double> &t, const std::vector<double> &v, double x, size_t &i) {
  while (i + 1 < t.size() && t[i + 1] <= x) i++;
  if (i + 1 >= t.size()) return v.back();
  if (x <= t[i]) return v[i];
  return v[i] + (v[i + 1] - v[i]) * (x - t[i]) / (t[i + 1] - t[i]);
}

const char *StateName(int state) {
  switch (state) {
    case 0: return "applied";
    case 1: return "spread";
    case 2: return "tilt_limit";
    case 3: return "g_off";
  }
  return "none";
}

}  // namespace

GravityFilter::GravityFilter(std::string data_dir, EventSink *events) : dir_(std::move(data_dir)), events_(events) {
  Load();
}

void GravityFilter::Emit(double t, const char *code, std::vector<Field> fields) {
  if (events_) events_->OnEvent(Event{t, code, std::move(fields)});
}

void GravityFilter::SetDevice(int id, const std::string &serial, const std::string &source) {
  std::lock_guard<std::mutex> g(m_);
  dev_in_[id] = {serial, source};
}

void GravityFilter::OnPose(int id, double t, V3 p, const Quat &q) {
  if (!enabled_) return;
  std::lock_guard<std::mutex> g(m_);
  if (!dev_in_.count(id)) return;
  double &last = pose_last_[id];
  if (t - last < kPoseStep) return;
  last = t;
  pose_in_[id].push_back({t, p, q});
}

void GravityFilter::OnImu(const std::string &source, const ImuSample &x) {
  ImuS s{x.arrival,
         (int64_t)x.tick,
         {(float)x.acc[0], (float)x.acc[1], (float)x.acc[2]},
         {(float)x.gyro[0], (float)x.gyro[1], (float)x.gyro[2]}};
  std::lock_guard<std::mutex> l(m_);
  imu_in_[source].push_back(s);
}

bool GravityFilter::LoadCalibration(Dev &d, double now) {
  ImuCalibration c;
  if (calib_ && calib_(d.serial, d.receiver, &c)) {
    d.bias = c.bias;
    d.scale = c.scale;
    d.head_imu = c.head_imu;
    d.r_head = c.r_head;
    d.cfg = 1;
    return true;
  }
  d.cfg = -1;
  Emit(now, "gravity.no_calibration", {FStr("device", d.id)});
  return false;
}

// A sample in order: its tick unwrapped, and the clock bins (arrival - device time, least per bin).
void GravityFilter::Ingest(Rx &r, const ImuS &s0) {
  ImuS s = s0;
  uint32_t u = (uint32_t)s.tick;
  if (r.last < 0) s.tick = u;
  else {
    int64_t d = (int32_t)(u - (uint32_t)r.last);
    if (d <= 0 && d > -480000) return;  // repeated or out of order (within 10 ms)
    if (d < 0 || d > 480000000) {        // clock restart, or more than 10 s without samples
      int ep = r.epoch + 1;
      r = Rx();
      r.epoch = ep;
      s.tick = u;
    } else {
      s.tick = r.last + d;
    }
  }
  r.last = s.tick;
  r.s.push_back(s);
  double dv = s.tick / 48e6, off = s.arr - dv;
  if (r.bins.empty() || std::floor(r.bins.back().dev / kBin) != std::floor(dv / kBin)) r.bins.push_back({dv, off, 1});
  else {
    Bin &b = r.bins.back();
    b.n++;
    if (off < b.off) { b.off = off; b.dev = dv; }
  }
  while (r.bins.size() > kBins) r.bins.pop_front();
}

// Device time -> service clock: a line through the bins' least delays.
void GravityFilter::MapClock(Rx &r) {
  std::vector<const Bin *> b;
  for (const Bin &x : r.bins)
    if (x.n >= kMinBinSamples) b.push_back(&x);
  r.mapped = b.size() >= 2;
  if (!r.mapped) return;
  r.ref = b.front()->dev;
  if (b.size() < 3) {
    r.a = std::min(b[0]->off, b[1]->off);
    r.b = 0;
  } else {
    double sx = 0, sy = 0, sxx = 0, sxy = 0, n = (double)b.size();
    for (const Bin *x : b) {
      double X = x->dev - r.ref;
      sx += X; sy += x->off; sxx += X * X; sxy += X * x->off;
    }
    double den = n * sxx - sx * sx;
    r.b = den > 0 ? (n * sxy - sx * sy) / den : 0;
    r.a = (sy - r.b * sx) / n;
  }
  if (r.s.size() > 100) r.rate = (r.s.size() - 1) / ((r.s.back().tick - r.s.front().tick) / 48e6);
}

bool GravityFilter::PoseAt(const Dev &d, double t, Quat &q, V3 &p) const {
  auto it = std::upper_bound(d.poses.begin(), d.poses.end(), t, [](double x, const PoseS &s) { return x < s.t; });
  if (it == d.poses.begin() || it == d.poses.end()) return false;
  const PoseS &b = *it, &a = *(it - 1);
  if (b.t - a.t > kMaxPoseGap) return false;
  double s = (t - a.t) / (b.t - a.t);
  q = Slerp(a.q, b.q, s);
  p = a.p + (b.p - a.p) * s;
  return true;
}

// The IMU's velocity at t: derivative of a quadratic through its places (from the poses) within kVelHalf.
bool GravityFilter::VelAt(const Dev &d, double t, V3 &v) const {
  auto lo = std::lower_bound(d.poses.begin(), d.poses.end(), t - kVelHalf,
                             [](const PoseS &s, double x) { return s.t < x; });
  double S[9] = {0}, B[3][3] = {{0}};
  int n = 0;
  double umin = 1, umax = -1;
  for (auto it = lo; it != d.poses.end() && it->t <= t + kVelHalf; ++it) {
    double u = it->t - t, f[3] = {1, u, u * u};
    V3 p = it->p + ToM3(it->q) * d.r_head;
    for (int i = 0; i < 3; i++) {
      for (int j = 0; j < 3; j++) S[i * 3 + j] += f[i] * f[j];
      for (int k = 0; k < 3; k++) B[k][i] += f[i] * p[k];
    }
    umin = std::min(umin, u);
    umax = std::max(umax, u);
    n++;
  }
  if (n < 5 || umin > -0.4 * kVelHalf || umax < 0.4 * kVelHalf) return false;
  std::vector<double> A(S, S + 9);
  if (!Invert(A, 3)) return false;
  for (int k = 0; k < 3; k++) v[k] = A[3] * B[k][0] + A[4] * B[k][1] + A[5] * B[k][2];
  return true;
}

// The IMU clock against the pose clock: correlation of the gyro speed with the turning rate of the orientations over
// the last kLagSpan s, best lag within +-kMaxLag.
void GravityFilter::FindLag(Dev &d, const Rx &r, double now) {
  d.next_lag = now + (d.has_lag ? kLagEvery : kLagFirstEvery);
  if (d.poses.size() < 100 || r.s.size() < 100) return;
  double end = std::min(ImuTime(r, r.s.back()), d.poses.back().t) - kMaxLag - 0.05;
  double start = std::max({end - kLagSpan, ImuTime(r, r.s.front()), d.poses.front().t}) + kMaxLag + 0.05;
  if (end - start < 8) return;
  std::vector<double> tw, w, ti, gi;
  for (size_t k = 0; k + 3 < d.poses.size(); k++) {
    const PoseS &a = d.poses[k], &b = d.poses[k + 3];
    if (b.t < start - 0.2 || a.t > end + 0.2 || b.t - a.t > kMaxPoseGap) continue;
    tw.push_back(0.5 * (a.t + b.t));
    w.push_back(QuatDeg(a.q, b.q) / kDeg / (b.t - a.t));
  }
  for (const ImuS &s : r.s) {
    ti.push_back(ImuTime(r, s));
    gi.push_back(std::sqrt(s.g[0] * s.g[0] + s.g[1] * s.g[1] + s.g[2] * s.g[2]));
  }
  if (tw.size() < 100) return;
  const double step = 0.002;
  size_t n = (size_t)((end - start) / step), i = 0;
  std::vector<double> x(n);
  double mx = 0;
  for (size_t k = 0; k < n; k++) mx += x[k] = Interp(tw, w, start + k * step, i);
  mx /= n;
  double sx = 0;
  for (double &v : x) { v -= mx; sx += v * v; }
  if (std::sqrt(sx / n) < kMinTurn) return;
  std::vector<double> cs;
  for (double L = -kMaxLag; L <= kMaxLag + 1e-9; L += kLagStep) {
    std::vector<double> y(n);
    double my = 0;
    i = 0;
    for (size_t k = 0; k < n; k++) my += y[k] = Interp(ti, gi, start + k * step - L, i);
    my /= n;
    double sxy = 0, syy = 0;
    for (size_t k = 0; k < n; k++) { double e = y[k] - my; sxy += x[k] * e; syy += e * e; }
    cs.push_back(sxy / std::sqrt(sx * syy + 1e-30));
  }
  size_t k = std::max_element(cs.begin(), cs.end()) - cs.begin();
  double L = -kMaxLag + k * kLagStep;
  if (k > 0 && k + 1 < cs.size()) {
    double den = cs[k - 1] - 2 * cs[k] + cs[k + 1];
    if (den < 0) L += 0.5 * (cs[k - 1] - cs[k + 1]) / den * kLagStep;
  }
  if (cs[k] < kMinCorr) return;
  if (!d.has_lag || std::fabs(L - d.lag) > 0.005) d.lag = L;
  else d.lag += 0.3 * (L - d.lag);
  if (!d.has_lag) {  // the buffered moving windows are taken again
    d.redo = d.next;
    d.next = -1;
  }
  if (!d.has_lag && !d.said) {
    d.said = true;
    Emit(now, "gravity.imu",
         {FStr("device", d.id), FNum("rate_hz", r.rate, 0), FNum("counts_per_g", d.cpg, 0),
          FNum("lag_ms", d.lag * 1000, 1)});
  }
  d.has_lag = true;
}

// Whole windows of samples and poses, reference frame: y = sum R a dt - (v(t1) - v(t0)), T, M = sum R dt.
void GravityFilter::Windows(Dev &d, const Rx &r, const GravityRef &ref) {
  if (r.s.size() < 3 || d.poses.size() < 10) return;
  std::vector<double> ti(r.s.size());
  for (size_t k = 0; k < r.s.size(); k++) ti[k] = ImuTime(r, r.s[k]) + d.lag;
  double first = std::max(ti.front(), d.poses.front().t) + 0.1, avail = std::min(ti.back(), d.poses.back().t) - 0.1;
  if (d.next < first) d.next = first;
  size_t want = (size_t)std::max(20.0, 0.6 * r.rate * kWin);
  while (d.next + kWin <= avail) {
    double w0 = d.next, w1 = w0 + kWin;
    d.next = w1;
    size_t i0 = std::lower_bound(ti.begin(), ti.end(), w0) - ti.begin();
    size_t i1 = std::lower_bound(ti.begin(), ti.end(), w1) - ti.begin();
    if (i0 < 1 || i1 >= ti.size() || i1 - i0 < want) continue;
    bool ok = true;
    for (size_t i = i0; i <= i1 && ok; i++) ok = ti[i] - ti[i - 1] <= kMaxImuGap;
    if (!ok) continue;
    auto pa = std::lower_bound(d.poses.begin(), d.poses.end(), w0 - 0.04,
                               [](const PoseS &s, double x) { return s.t < x; });
    if (pa == d.poses.begin()) continue;
    double spin = 0, last_t = (pa - 1)->t;
    Quat last_q = (pa - 1)->q;
    for (auto it = pa; ok && it != d.poses.end() && last_t <= w1 + 0.04; ++it) {
      ok = it->t - last_t <= kMaxPoseGap;
      if (it->t > w0 && it->t < w1) spin += QuatDeg(last_q, it->q) / kDeg;
      last_t = it->t;
      last_q = it->q;
    }
    if (!ok || last_t <= w1 + 0.04) continue;
    bool still = spin / kWin <= kStill;
    if (!d.has_lag && !still) continue;
    if (w0 < d.redo && still) continue;  // taken before the clock was known
    V3 S, y, va, vb;
    M3 M;
    for (int a = 0; a < 3; a++) M.m[a][a] = 0;
    double Tw = 0;
    for (size_t i = i0; i < i1 && ok; i++) {
      double dt = 0.5 * (ti[i + 1] - ti[i - 1]);
      Quat q;
      V3 p;
      ok = PoseAt(d, ti[i], q, p);
      M3 R = ToM3(q) * d.head_imu;  // lighthouse space <- IMU
      V3 a;
      for (int k = 0; k < 3; k++) a[k] = (r.s[i].a[k] * (kG / d.cpg) - d.bias[k]) * d.scale[k];
      S += R * a * dt;
      for (int u = 0; u < 3; u++)
        for (int v = 0; v < 3; v++) M.m[u][v] += R.m[u][v] * dt;
      Tw += dt;
    }
    double ta = ti[i0] - 0.5 * (ti[i0] - ti[i0 - 1]), tb = ti[i1 - 1] + 0.5 * (ti[i1] - ti[i1 - 1]);
    if (!ok || !VelAt(d, ta, va) || !VelAt(d, tb, vb)) continue;
    y = S - (vb - va);
    AddWindow(GravityWindow{d.id, ref.C * y, Tw, ref.C * M, spin / Tw, w0});
  }
}

void GravityFilter::SetFrameKey(const std::string &key, double now) {
  if (nwin_) Emit(now, "gravity.restart", {FInt("windows", nwin_)});
  kx_.clear();
  kP_.clear();
  slot_.clear();
  born_.clear();
  mv_.clear();
  kt_ = -1;
  noise0_ = noise1_ = 1;
  nwin_ = 0;
  t_first_ = 1e300;
  t_last_ = -1e300;
  key_ = key;
  held_ = false;
  settle_since_ = -1;
  {
    std::lock_guard<std::mutex> g(m_);
    fit_ = Fit();
    applying_ = false;
    fit_seq_++;
  }
  if (rec_) rec_(now, "K " + key);
}

void GravityFilter::Process(double now) {
  std::map<int, std::pair<std::string, std::string>> din;
  std::map<int, std::vector<PoseS>> pin;
  std::map<std::string, std::vector<ImuS>> iin;
  GravityRef ref;
  {
    std::lock_guard<std::mutex> g(m_);
    din = dev_in_;
    pin.swap(pose_in_);
    iin.swap(imu_in_);
    ref = ref_;
  }
  if (ref.ok && ref.key != key_) SetFrameKey(ref.key, now);
  if (!enabled_) {
    dev_.clear();
    rx_.clear();
    std::lock_guard<std::mutex> g(m_);
    wanted_.clear();
    return;
  }
  // devices, calibrations, and sources shared by two devices (their samples cannot be told apart)
  std::map<std::string, int> per;
  for (auto &kv : din) {
    Dev &d = dev_[kv.first];
    if (d.serial != kv.second.first) d = Dev();
    d.serial = kv.second.first;
    d.id = DeviceId(d.serial);
    const std::string &src = kv.second.second;
    if (d.receiver != src) {
      d.receiver = src;
      d.has_lag = false;
      d.next = -1;
      d.cfg = 0;  // calibration looked up again for the new source
    }
    if (!d.receiver.empty()) per[d.receiver]++;
  }
  std::set<std::string> want;
  for (auto &kv : dev_) {
    Dev &d = kv.second;
    bool shared = !d.receiver.empty() && per[d.receiver] > 1;
    if (shared && !d.shared)
      Emit(now, "gravity.receiver_shared", {FStr("device", d.id), FStr("receiver", DeviceId(d.receiver))});
    d.shared = shared;
    if (d.receiver.empty() || d.shared) continue;
    if (d.cfg == 0) LoadCalibration(d, now);
    if (d.cfg == 1) want.insert(d.receiver);
  }
  {
    std::lock_guard<std::mutex> g(m_);
    wanted_ = want;
  }
  for (auto &kv : iin) {
    Rx &r = rx_[kv.first];
    for (const ImuS &s : kv.second) Ingest(r, s);
    while (!r.s.empty() && r.s.front().arr < r.s.back().arr - kKeepS) r.s.pop_front();
    MapClock(r);
  }
  for (auto &kv : pin) {
    auto it = dev_.find(kv.first);
    if (it == dev_.end()) continue;
    Dev &d = it->second;
    for (const PoseS &p : kv.second)
      if (d.poses.empty() || p.t > d.poses.back().t) d.poses.push_back(p);
    while (!d.poses.empty() && d.poses.front().t < d.poses.back().t - kKeepS) d.poses.pop_front();
  }
  for (auto &kv : dev_) {
    Dev &d = kv.second;
    if (d.cfg != 1 || d.shared || d.receiver.empty()) continue;
    auto rit = rx_.find(d.receiver);
    if (rit == rx_.end() || !rit->second.mapped) continue;
    const Rx &r = rit->second;
    if (d.epoch != r.epoch) { d.epoch = r.epoch; d.has_lag = false; d.next = -1; }
    if (d.cpg == 0 && r.s.size() >= 2000) {  // counts per g: median |a| of the tenth of samples with least turning
      std::vector<std::pair<double, double>> ga;
      for (const ImuS &s : r.s)
        ga.push_back({std::hypot(s.g[0], s.g[1], s.g[2]), std::hypot(s.a[0], s.a[1], s.a[2])});
      std::sort(ga.begin(), ga.end());
      std::vector<double> am;
      for (size_t k = 0; k < ga.size() / 10; k++) am.push_back(ga[k].second);
      std::nth_element(am.begin(), am.begin() + am.size() / 2, am.end());
      double m = am[am.size() / 2];
      for (double c : {2048.0, 4096.0, 8192.0, 16384.0})
        if (std::fabs(m / c - 1) < 0.1) d.cpg = c;
    }
    if (!d.cpg) continue;
    if (now >= d.next_lag) FindLag(d, r, now);
    if (ref.ok && ref.key == key_) Windows(d, r, ref);
  }
  FitIfDue(now);
  if (dirty_ && now - last_save_ >= kSaveEvery) Save(now);
}

void GravityFilter::FitIfDue(double now) {
  if (new_wins_ && now >= next_fit_) {
    next_fit_ = now + kFitEvery;
    new_wins_ = false;
    Report(now);
  }
}

void GravityFilter::Flush(double now) {
  if (dirty_) Save(now);
}

std::set<std::string> GravityFilter::WantedSources() const {
  std::lock_guard<std::mutex> g(m_);
  return wanted_;
}

GravityFit GravityFilter::LastFit() const {
  std::lock_guard<std::mutex> g(m_);
  return last_fit_;
}

// A device's offset enters the filter from gravity.json (spread at least kSigOffKept), else at 0; its tilt error at 0.
int GravityFilter::Slot(const std::string &dev, double t) {
  auto it = slot_.find(dev);
  if (it != slot_.end()) return it->second;
  if (kx_.empty()) {
    kx_ = {0, kG, 0};
    kP_.assign(9, 0);
    kP_[0] = kP_[8] = kSigGx * kSigGx;
    kP_[4] = kSigG * kSigG;
  }
  int n = (int)kx_.size(), m = n + 5;
  std::vector<double> P(m * m, 0);
  for (int r = 0; r < n; r++)
    for (int c = 0; c < n; c++) P[r * m + c] = kP_[r * n + c];
  auto s = prior_.find(dev);
  double sd = s != prior_.end() ? std::max(s->second.sd, kSigOffKept) : kSigOffNew;
  for (int a = 0; a < 3; a++) {
    kx_.push_back(s != prior_.end() ? s->second.o[a] : 0);
    P[(n + a) * m + n + a] = sd * sd;
  }
  for (int a = 0; a < 2; a++) {  // tilt error (x, z)
    kx_.push_back(0);
    P[(n + 3 + a) * m + n + 3 + a] = kSigTilt * kSigTilt;
  }
  kP_.swap(P);
  slot_[dev] = n;
  born_[dev] = t;
  return n;
}

// Kalman update with one window: y = G T + M o + T b + noise.
const char *GravityFilter::TakeWindow(const GravityWindow &w) {
  Seen &seen = seen_[w.dev];
  if (seen.last > -1e299 && w.t - seen.last >= kWakeGap) seen.skip = w.t + kWakeSkip;
  seen.last = std::max(seen.last, w.t);
  if (w.t < seen.skip) return "wake";
  int o = Slot(w.dev, w.t), n = (int)kx_.size();
  double *P = kP_.data();
  if (kt_ >= 0 && w.t > kt_) {
    double dt = w.t - kt_;
    for (int a = 0; a < 3; a++) P[a * n + a] += kQG * dt;
    double fade = std::exp(-dt / kTauTilt);
    for (auto &kv : slot_) {
      double q = w.t - born_[kv.first] < kWarm ? kQWarm : kQ;
      int s = kv.second;
      for (int a = 0; a < 3; a++) P[(s + a) * n + s + a] += q * dt;
      for (int i = s + 3; i < s + 5; i++) {  // tilt error: decays to 0
        kx_[i] *= fade;
        for (int c = 0; c < n; c++) { P[i * n + c] *= fade; P[c * n + i] *= fade; }
        P[i * n + i] += kSigTilt * kSigTilt * (1 - fade * fade);
      }
    }
  }
  kt_ = std::max(kt_, w.t);
  V3 G{kx_[0], kx_[1], kx_[2]}, od{kx_[o], kx_[o + 1], kx_[o + 2]};
  V3 e = w.y - G * w.T - w.M * od - V3{kx_[o + 3], 0, kx_[o + 4]} * w.T;
  // P H^T with H = [T I | M at o | T on x and z at o + 3]; H P H^T
  std::vector<double> PH(n * 3), S(9), Si;
  for (int r = 0; r < n; r++)
    for (int c = 0; c < 3; c++) {
      double v = P[r * n + c] * w.T;
      for (int j = 0; j < 3; j++) v += P[r * n + o + j] * w.M.m[c][j];
      if (c != 1) v += P[r * n + o + 3 + c / 2] * w.T;
      PH[r * 3 + c] = v;
    }
  for (int c = 0; c < 3; c++)
    for (int d = 0; d < 3; d++) {
      double v = w.T * PH[c * 3 + d];
      for (int j = 0; j < 3; j++) v += w.M.m[c][j] * PH[(o + j) * 3 + d];
      if (c != 1) v += w.T * PH[(o + 3 + c / 2) * 3 + d];
      S[c * 3 + d] = v;
    }
  auto nis = [&](double R) {  // e^T (S + R I)^-1 e; the inverse stays in Si
    Si = S;
    for (int c = 0; c < 3; c++) Si[c * 4] += R;
    if (!Invert(Si, 3)) return -1.0;
    double s = 0;
    for (int c = 0; c < 3; c++)
      for (int d = 0; d < 3; d++) s += e[c] * Si[c * 3 + d] * e[d];
    return s;
  };
  double r0 = kNoise0 * noise0_, r1 = kNoiseSpin * w.spin * w.spin * noise1_, R = r0 + r1, q = nis(R);
  if (q < 0) return "singular";
  double &sc = r0 >= r1 ? noise0_ : noise1_;
  sc = std::max(0.01, std::min(20.0, sc * std::exp(0.02 * (std::min(q / 3, 5.0) - 1))));
  if (q > kNisDrop) return "outlier";
  if (q > kNisRobust && (q = nis(R * q / kNisRobust)) < 0) return "singular";
  std::vector<double> K(n * 3);
  for (int r = 0; r < n; r++)
    for (int c = 0; c < 3; c++) {
      double v = 0;
      for (int d = 0; d < 3; d++) v += PH[r * 3 + d] * Si[d * 3 + c];
      K[r * 3 + c] = v;
    }
  for (int r = 0; r < n; r++) kx_[r] += K[r * 3] * e[0] + K[r * 3 + 1] * e[1] + K[r * 3 + 2] * e[2];
  for (int r = 0; r < n; r++)
    for (int c = 0; c < n; c++)
      P[r * n + c] -= K[r * 3] * PH[c * 3] + K[r * 3 + 1] * PH[c * 3 + 1] + K[r * 3 + 2] * PH[c * 3 + 2];
  for (int r = 0; r < n; r++)
    for (int c = r + 1; c < n; c++) P[r * n + c] = P[c * n + r] = 0.5 * (P[r * n + c] + P[c * n + r]);
  nwin_++;
  t_first_ = std::min(t_first_, w.t);
  t_last_ = std::max(t_last_, w.t + kWin);
  if (w.spin > kMovingSpin) mv_.insert(std::llround(w.t / kWin));
  new_wins_ = true;
  return "used";
}

void GravityFilter::AddWindow(const GravityWindow &w) {
  const char *mark = TakeWindow(w);
  if (!rec_) return;
  std::string s = "W " + w.dev;
  for (double v : {w.T, w.spin, w.y.x, w.y.y, w.y.z}) s += " " + JNumber(v);
  for (int r = 0; r < 3; r++)
    for (int c = 0; c < 3; c++) s += " " + JNumber(w.M.m[r][c]);
  rec_(w.t, s + " " + mark);
}

void GravityFilter::Report(double now) {
  int n = (int)kx_.size();
  if (n < 8) return;
  Fit f;
  f.G = {kx_[0], kx_[1], kx_[2]};
  double g = norm(f.G);
  TiltOf(f.G, f.tx, f.tz);
  f.sd = std::sqrt(std::max(kP_[0], kP_[2 * n + 2])) / g * kDeg;
  f.devs = (int)slot_.size();
  f.moving = mv_.size() * kWin;
  std::string when = time_text_ ? time_text_() : std::string();
  for (auto &kv : slot_) {
    int o = kv.second;
    double v = std::max({kP_[o * n + o], kP_[(o + 1) * n + o + 1], kP_[(o + 2) * n + o + 2]});
    f.off[kv.first] = {{kx_[o], kx_[o + 1], kx_[o + 2]}, std::sqrt(v), when};
  }
  f.ok = true;
  double deg = std::hypot(f.tx, f.tz) * kDeg;
  double slack = applying_ ? kStopFactor : 1;
  int state = f.sd > kApplySd * slack && deg * slack < kApplySds * f.sd ? 1
              : deg > kMaxTilt                                          ? 2
              : std::fabs(g / kG - 1) > kMaxGErr                        ? 3
                                                                        : 0;
  if (rec_) rec_(now, Fmt("I gravity %.5f %.5f %.4f %.4f %d %d", f.tx * kDeg, f.tz * kDeg, f.sd, g, f.devs, state));
  if (held_ && state == 0) {
    double off = std::hypot(f.tx - held_tx_, f.tz - held_tz_) * kDeg;
    if (off > std::max(kReleaseDeg, kReleaseSds * f.sd)) {
      held_ = false;
      settle_since_ = now;  // the fit is applied from now on, and held again kHoldAfter later
      Emit(now, "gravity.released", {FNum("tilt_deg", deg, 2), FNum("held_deg", std::hypot(held_tx_, held_tz_) * kDeg, 2),
                                     FNum("off_deg", off, 2), FNum("sd_deg", f.sd, 2)});
    }
  }
  if (!held_) {
    if (state != 0) settle_since_ = -1;
    else if (settle_since_ < 0) settle_since_ = now;
    if (state == 0 && now - settle_since_ >= kHoldAfter && f.sd <= kHoldSd) {
      held_ = true;
      held_tx_ = f.tx;
      held_tz_ = f.tz;
      Emit(now, "gravity.held", {FNum("tilt_deg", deg, 2), FNum("sd_deg", f.sd, 2)});
    }
  }
  {
    std::lock_guard<std::mutex> l(m_);
    fit_ = f;
    fit_.ok = held_ || state == 0;
    if (held_) { fit_.tx = held_tx_; fit_.tz = held_tz_; }
    fit_.key = key_;
    applying_ = fit_.ok;
    fit_seq_++;
    last_fit_.ok = fit_.ok;
    last_fit_.tx = fit_.tx;
    last_fit_.tz = fit_.tz;
    last_fit_.sd = f.sd;
    last_fit_.g = g;
    last_fit_.devs = f.devs;
    last_fit_.state = state;
    last_fit_.held = held_;
  }
  for (auto &kv : f.off)
    if (kv.second.sd <= kKeepSd) {
      auto s = saved_.find(kv.first);
      if (s == saved_.end() || kv.second.sd < kOffsetBetter * s->second.sd ||
          norm(kv.second.o - s->second.o) > kOffsetMove) {
        saved_[kv.first] = kv.second;
        dirty_ = true;
      }
    }
  bool moved = std::hypot(f.tx - said_tx_, f.tz - said_tz_) * kDeg >= 0.05;
  if (state == said_state_ && !(state == 0 && moved && now - last_log_ >= 60)) return;
  said_state_ = state;
  said_tx_ = f.tx;
  said_tz_ = f.tz;
  last_log_ = now;
  std::vector<Field> fields = {FInt("devices", f.devs),     FNum("span_s", t_last_ - t_first_, 0),
                               FNum("moving_s", f.moving, 0), FNum("tilt_deg", deg, 2),
                               FNum("sd_deg", f.sd, 2),       FNum("g_ms2", g, 2),
                               FStr("state", StateName(state)), FBool("held", held_)};
  if (held_) fields.push_back(FNum("held_deg", std::hypot(held_tx_, held_tz_) * kDeg, 2));
  Emit(now, "gravity.fit", std::move(fields));
}

void GravityFilter::Load() {
  if (dir_.empty()) return;
  std::string path = JoinPath(dir_, "gravity.json"), text;
  if (!ReadFile(path, text)) return;
  JVal root;
  int line = 0;
  const JVal *offs = nullptr;
  if (!JParse(text, root, &line) || !(offs = root.get("offsets")) || offs->t != JVal::Obj) {
    invalid_file_ = true;
    Emit(0, "file.invalid", {FStr("path", "gravity.json"), FInt("line", line)});
    return;
  }
  for (auto &kv : offs->o) {
    const JVal *o = kv.second.get("o"), *sd = kv.second.get("sd"), *wh = kv.second.get("when");
    if (!o || !sd || sd->t != JVal::Num) continue;
    auto v = o->nums();
    if (v.size() != 3) continue;
    prior_[kv.first] = {{v[0], v[1], v[2]}, sd->n, wh && wh->t == JVal::Str ? wh->s : ""};
  }
  saved_ = prior_;
}

void GravityFilter::Save(double now) {
  last_save_ = now;
  dirty_ = false;
  if (dir_.empty()) return;
  std::string s = "{\n \"version\": 1,\n \"offsets\": {";
  bool first = true;
  for (auto &kv : saved_) {
    const GravityOffset &o = kv.second;
    s += Fmt("%s\n  %s: {\"o\": [%.5f, %.5f, %.5f], \"sd\": %.5f, \"when\": %s}", first ? "" : ",",
             JQuote(kv.first).c_str(), o.o.x, o.o.y, o.o.z, o.sd, JQuote(o.when).c_str());
    first = false;
  }
  s += "\n }\n}\n";
  std::string path = JoinPath(dir_, "gravity.json");
  if (invalid_file_) {
    RenameInvalid(path);
    invalid_file_ = false;
  }
  WriteFileAtomic(path, s);
}

bool GravityFilter::Step(double now, const GravityRef &ref, bool &on, M3 &tilt) {
  {
    std::lock_guard<std::mutex> g(m_);
    ref_ = ref;
    if (fit_seq_ != seen_seq_) {
      seen_seq_ = fit_seq_;
      good_ = fit_.ok;
      tx_ = fit_.tx;
      tz_ = fit_.tz;
      fit_key_ = fit_.key;
    }
  }
  bool want = enabled_ && ref.ok && ref.key == fit_key_;
  bool now_on = want && good_;
  if (!now_on) {
    if (!on_) return false;
    on_ = false;
    on = false;
    tilt = M3();
    Emit(now, "gravity.off", {});
    return true;
  }
  if (!on_) applied_ = ToQuat(ref.turn);  // starts from the frame's present turn
  Quat target = ToQuat(Tilt(tx_, tz_));
  double d = QuatDeg(applied_, target) / kDeg;
  if (on_ && d < 1e-7) return false;
  double step = std::max(kSlew, kEase * d);
  applied_ = d > step ? Slerp(applied_, target, step / d) : target;
  on_ = on = true;
  tilt = ToM3(applied_);
  return true;
}

}  // namespace lhsync
